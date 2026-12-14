#include "core/Implementer.h"

#include "core/BackendDocs.h"
#include "core/FullStack.h"
#include "core/Git.h"
#include "core/Process.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <system_error>

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace core {
namespace {

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["summary","metrics","problem"],
"properties":{
"summary":{"type":"string"},
"problem":{"type":"string"},
"metrics":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["metric","met","how"],
"properties":{"metric":{"type":"string"},"met":{"type":"boolean"},"how":{"type":"string"}}}}}})";

const char *const kTask =
    R"(You are implementing a plan of action in a software project, one benchmark at a time. The current folder is the project: read and change its files and run commands there as you need.

Rules:
- Work only on the benchmark you are given, following the plan. Others come later or are already met: keep them working.
- Do not commit, push or otherwise change the git history: the app commits your work after each benchmark.
- Do not change anything in the .ai-dashboard folder. It belongs to the app, and changes there are undone.
- Keep your changes inside the project folder. Do not change system settings or install anything outside the project unless the plan says so.
- Check each success metric yourself where you can, for example by running the project's tests. Say a metric is met only if you checked it, or it is plainly true from the code.
- Do not ask questions. Where something is unclear, make a sensible choice and say so in the summary.
- When you are done, or cannot go further, reply with:
  - summary: what you changed, in a few sentences.
  - metrics: every metric of the benchmark, with its exact text, whether it is met now, and how you know.
  - problem: what kept you from meeting a metric, or empty.
- Write in the language of the plan.
)";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string minutes(std::chrono::milliseconds time)
{
    const auto count = std::chrono::duration_cast<std::chrono::minutes>(time).count();
    return std::to_string(count) + (count == 1 ? " minute" : " minutes");
}

// The app's own files, to put back if the agent changes them.
using Snapshot = std::map<fs::path, std::string>;

fs::path appFolder(const Project &project)
{
    return project.root() / ".ai-dashboard";
}

std::string readBytes(const fs::path &file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
        throw std::runtime_error("A file of the app could not be read.");
    return {std::istreambuf_iterator<char>(in), {}};
}

Snapshot snapshotOf(const Project &project)
{
    Snapshot files;
    std::error_code ec;
    fs::recursive_directory_iterator it(appFolder(project), ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_regular_file(ec))
            files[fs::relative(it->path(), appFolder(project), ec)] = readBytes(it->path());
    }
    return files;
}

// Returns true if anything had to be put back.
bool restore(const Project &project, const Snapshot &before)
{
    bool changed = false;
    const Snapshot now = snapshotOf(project);
    for (const auto &[path, bytes] : now) {
        if (!before.contains(path)) {
            std::error_code ec;
            fs::remove(appFolder(project) / path, ec);
            changed = true;
        }
    }
    for (const auto &[path, bytes] : before) {
        const auto found = now.find(path);
        if (found != now.end() && found->second == bytes)
            continue;
        const fs::path file = appFolder(project) / path;
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << bytes;
        if (!out.flush())
            throw std::runtime_error("The app's own files were changed by the agent and could not be put back.");
        changed = true;
    }
    return changed;
}

std::string describeBenchmark(const Benchmark &benchmark)
{
    Json metrics = Json::array();
    for (const Metric &metric : benchmark.metrics)
        metrics.push_back({{"metric", metric.text}, {"met", metric.met}});
    return Json{{"id", benchmark.id}, {"title", benchmark.title}, {"metrics", std::move(metrics)}}.dump(1);
}

struct Reply {
    std::string summary;
    std::string problem;
    std::vector<MetricCheck> metrics;
};

Reply parse(const std::string &text)
{
    Reply reply;
    try {
        const Json json = Json::parse(text);
        reply.summary = trimmed(json.at("summary").get<std::string>());
        reply.problem = trimmed(json.at("problem").get<std::string>());
        for (const Json &item : json.at("metrics"))
            reply.metrics.push_back({trimmed(item.at("metric").get<std::string>()), item.at("met").get<bool>(),
                                     trimmed(item.at("how").get<std::string>())});
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used.");
    }
    return reply;
}

} // namespace

std::vector<Benchmark> benchmarksToImplement(const Plan &plan, const BenchmarkTable &table)
{
    std::vector<Benchmark> left = benchmarksOf(plan, table);
    std::erase_if(left, [](const Benchmark &benchmark) { return benchmark.metricsMet(); });
    return left;
}

Implementer::Implementer(Agent &agent, Project project, Plan plan, ImplementOptions options)
    : m_agent(agent), m_project(std::move(project)), m_plan(std::move(plan)), m_options(std::move(options))
{
}

std::vector<ImplementStep> Implementer::run(std::stop_token stop)
{
    BenchmarkFile file(m_project);
    if (!file.error().empty())
        throw std::runtime_error(file.error());
    const BenchmarkTable table = file.table(m_plan.version);
    if (table.done)
        throw std::runtime_error("The version is done, so its plans cannot be implemented.");
    const std::vector<Benchmark> todo = benchmarksToImplement(m_plan, table);
    std::vector<Benchmark> met = benchmarksOf(m_plan, table);
    std::erase_if(met, [](const Benchmark &benchmark) { return !benchmark.metricsMet(); });

    m_conversation.clear();
    std::vector<ImplementStep> steps;
    for (const Benchmark &benchmark : todo) {
        if (stop.stop_requested())
            break;
        steps.push_back(implement(benchmark, met, steps.empty(), stop));
        if (steps.back().outcome != ImplementStep::Outcome::Implemented)
            break; // what follows may need this one
        met.push_back(benchmark);
    }
    return steps;
}

ImplementStep Implementer::implement(const Benchmark &benchmark, const std::vector<Benchmark> &met, bool first,
                                     std::stop_token stop)
{
    ImplementStep step;
    step.benchmark = benchmark;
    AgentLog *log = m_agent.log();
    if (log)
        log->write(LogKind::Info, "Implementing \"" + benchmark.title + "\".");
    const Git git(m_project.root());
    std::string before;
    Snapshot appFiles;
    try {
        if (m_options.commit)
            before = git.head(stop);
        appFiles = snapshotOf(m_project);
    } catch (const Cancelled &) {
        step.outcome = ImplementStep::Outcome::Stopped;
        return step;
    } catch (const std::exception &error) {
        step.problem = error.what();
        return step;
    }

    // The plan's tests that check this benchmark.
    Plan tests = m_plan;
    std::erase_if(tests.tests, [&](const PlanTest &test) {
        return std::none_of(test.metrics.begin(), test.metrics.end(),
                            [&](const MetricRef &ref) { return ref.benchmark == benchmark.id; });
    });

    std::string prompt;
    if (first) {
        prompt = kTask;
        if (const std::string rules = docRules(m_project); !rules.empty())
            prompt += "- This is the backend of a full stack project:\n" + rules;
        if (!met.empty()) {
            prompt += "\nBenchmarks of the plan that are already met:\n";
            for (const Benchmark &done : met)
                prompt += "- " + done.title + "\n";
        }
        prompt += "\n<plan>\n" + trimmed(m_plan.text) + "\n</plan>\n";
        if (const std::string context = trimmed(m_options.instructions); !context.empty())
            prompt += "\n<instructions>\n" + context + "\n</instructions>\n";
        prompt += "\n";
    } else {
        prompt = "The app has taken your work on the last benchmark. Now go on with the next one, with the same "
                 "rules.\n\n";
    }
    prompt += "The benchmark to implement now:\n" + describeBenchmark(benchmark) + "\n";
    if (!tests.tests.empty()) {
        prompt += "\nThese tests check its metrics; the app runs them when you are done, and you can run them too:\n";
        for (const PlanTest &test : tests.tests)
            prompt += "- " + test.file + ": " + test.command + "\n";
    }

    Reply reply;
    const auto putBack = [&] {
        try {
            step.appFilesRestored = restore(m_project, appFiles);
        } catch (const std::exception &error) {
            step.problem += (step.problem.empty() ? "" : " ") + std::string(error.what());
        }
        if (step.appFilesRestored && log)
            log->write(LogKind::Error, "The agent changed the app's own files in .ai-dashboard; they were put back.");
    };
    if (m_conversation.empty())
        prompt = withSharedContext(prompt, m_project.root(), log);
    AgentRequest request{prompt, kSchema, m_conversation, m_project.root(), true, m_options.model};
    request.allowWorking = true;
    request.timeLimit = m_options.timeLimit;
    const auto started = std::chrono::steady_clock::now();
    try {
        const AgentReply answer = m_agent.ask(request, stop);
        m_conversation = answer.conversation;
        reply = parse(answer.json);
    } catch (const Cancelled &) {
        step.outcome = ImplementStep::Outcome::Stopped;
        putBack();
        return step;
    } catch (const std::exception &error) {
        const bool tooLong = m_options.timeLimit.count() > 0 &&
                             std::chrono::steady_clock::now() - started >= m_options.timeLimit;
        step.problem = tooLong ? "The agent did not finish within " + minutes(m_options.timeLimit) + "."
                               : std::string(error.what());
        putBack();
        return step;
    }
    putBack();
    step.summary = reply.summary;
    snapshotDocs();

    if (!tests.tests.empty()) {
        try {
            step.tests = runTests(m_project, tests, log, stop, m_options.testTimeLimit);
        } catch (const Cancelled &) {
            step.outcome = ImplementStep::Outcome::Stopped;
            return step;
        } catch (const std::exception &error) {
            step.problem = std::string("The tests could not be run. ") + error.what();
            return step;
        }
    }
    // Every test that checks a metric must pass for it to be met.
    std::map<std::string, bool> tested;
    for (const TestResult &result : step.tests) {
        if (result.outcome != TestResult::Outcome::Passed && result.outcome != TestResult::Outcome::Failed)
            continue;
        for (const MetricRef &ref : result.test.metrics) {
            if (ref.benchmark != benchmark.id)
                continue;
            const auto at = tested.find(ref.metric);
            tested[ref.metric] = (at == tested.end() || at->second) && result.outcome == TestResult::Outcome::Passed;
        }
    }

    // Mark the metrics in the benchmarks as they are now.
    BenchmarkFile file(m_project);
    BenchmarkTable table = file.table(m_plan.version);
    const auto row = std::find_if(table.benchmarks.begin(), table.benchmarks.end(),
                                  [&](const Benchmark &other) { return other.id == benchmark.id; });
    if (!file.error().empty() || table.done || row == table.benchmarks.end()) {
        step.problem = "The benchmark was changed or deleted meanwhile, so its metrics were not marked.";
        return step;
    }
    for (std::size_t i = 0; i < row->metrics.size(); ++i) {
        const std::string &text = row->metrics[i].text;
        MetricCheck check{text, row->metrics[i].met, "not reported by the agent"};
        if (const auto found = tested.find(text); found != tested.end()) {
            check.met = found->second;
            check.how = found->second ? "the tests passed" : "a test failed";
        } else if (const auto said = std::find_if(reply.metrics.begin(), reply.metrics.end(),
                                                  [&](const MetricCheck &item) { return item.metric == trimmed(text); });
                   said != reply.metrics.end()) {
            check.met = said->met;
            check.how = said->how.empty() ? "as the agent says" : said->how;
        }
        row->setMet(i, check.met);
        step.metrics.push_back(check);
    }
    try {
        file.save(m_plan.version, table);
    } catch (const std::exception &error) {
        step.problem = std::string("The metrics could not be saved. ") + error.what();
        return step;
    }

    if (m_options.commit) {
        try {
            step.agentCommits = git.commitsSince(before, stop);
        } catch (const std::exception &) {
        }
        if (step.agentCommits > 0 && log)
            log->write(LogKind::Error, "The agent made commits of its own.");
    }
    if (!row->metricsMet()) {
        step.outcome = ImplementStep::Outcome::NotFinished;
        step.problem = reply.problem;
        return step;
    }
    step.outcome = ImplementStep::Outcome::Implemented;
    if (m_options.commit) {
        std::string message = "Implement " + benchmark.title + "\n";
        if (!step.summary.empty())
            message += "\n" + step.summary + "\n";
        message += "\nPlan: " + m_plan.title + "\n";
        try {
            step.commit = git.commitAll(message, stop);
            if (log)
                log->write(LogKind::Info, step.commit.empty() ? "Nothing changed, so nothing was committed."
                                                              : "Committed as " + step.commit.substr(0, 7) + ".");
        } catch (const Cancelled &) {
            step.outcome = ImplementStep::Outcome::Stopped;
        } catch (const std::exception &error) {
            step.outcome = ImplementStep::Outcome::Failed;
            step.problem = std::string("Its metrics are met, but it was not committed. ") + error.what();
        }
    }
    return step;
}

// A backend's schema and OpenAPI document, as the agent left them, become the
// version's snapshots, so that the benchmark's commit holds them.
void Implementer::snapshotDocs() const
{
    if (docRules(m_project).empty())
        return;
    AgentLog *log = m_agent.log();
    for (const BackendDoc doc : {BackendDoc::Schema, BackendDoc::OpenApi}) {
        try {
            const SnapshotResult result = takeSnapshot(m_project, doc, m_plan.version);
            if (!log)
                continue;
            if (result.outcome == SnapshotResult::Outcome::Saved)
                log->write(LogKind::Info, docFileName(doc) + " changed: saved as " + m_plan.version.toString() +
                                              "'s snapshot.");
            else if (result.outcome == SnapshotResult::Outcome::Invalid)
                log->write(LogKind::Error, docFileName(doc) + " could not be used, so " + m_plan.version.toString() +
                                               "'s snapshot was not updated. " + result.problem);
        } catch (const std::exception &error) {
            if (log)
                log->write(LogKind::Error, error.what());
        }
    }
}

std::string describe(const ImplementStep &step)
{
    using Outcome = ImplementStep::Outcome;
    switch (step.outcome) {
    case Outcome::Implemented:
        return step.commit.empty() ? "Implemented" : "Implemented, committed as " + step.commit.substr(0, 7);
    case Outcome::NotFinished: {
        const auto met = std::count_if(step.metrics.begin(), step.metrics.end(),
                                       [](const MetricCheck &check) { return check.met; });
        return "Not finished: " + std::to_string(met) + " of " + std::to_string(step.metrics.size()) +
               " metrics met";
    }
    case Outcome::Stopped:
        return "Stopped";
    case Outcome::Failed:
        break;
    }
    return "Failed";
}

} // namespace core
