#include "core/TestWriter.h"

#include "core/FullStack.h"

#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace core {
namespace {

constexpr int kMaxQuestionRounds = 3;

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["questions","tests","notes"],
"properties":{
"questions":{"type":"array","items":{"type":"string"}},
"notes":{"type":"string"},
"tests":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["file","content","command","metrics"],
"properties":{
"file":{"type":"string"},
"content":{"type":"string"},
"command":{"type":"string"},
"metrics":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["benchmark","metric"],
"properties":{"benchmark":{"type":"string"},"metric":{"type":"string"}}}}}}}}})";

const char *const kTask =
    R"(You write automated tests for a plan of action in a software project: tests that check the success metrics of the plan's benchmarks. Do not carry out the plan, and do not write the code the plan asks for.

For each test file give:
- file: its path inside the project folder, such as tests/test_cart.py, with forward slashes. It must be a new file: never one that exists.
- content: the whole file.
- command: one command, run from the project folder, that runs only this file and exits with code 0 only when every test in it passes. It must not install anything, change files outside the test's own temporary files, or need the internet.
- metrics: the success metrics this file checks, each by its benchmark's id and the metric's exact text. Passing the file must show that each of them is met.

Rules:
- Use the language, test framework and layout the project already uses where you can tell; otherwise choose the simplest common one for the project.
- Tests may fail now: they check the work the plan will do.
- Leave out metrics that only a person can check, and say which in the notes, with anything the user needs to know, such as what must be installed. Keep the notes short.
- Write in the language of the plan.
- If something important is missing or unclear, reply with up to 5 short questions and no tests. Each question must make sense on its own, because the user sees them one at a time.
- Otherwise reply with the tests and an empty list of questions.
)";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string listOf(const std::vector<Benchmark> &benchmarks)
{
    Json list = Json::array();
    for (const Benchmark &benchmark : benchmarks) {
        Json metrics = Json::array();
        for (const Metric &metric : benchmark.metrics)
            metrics.push_back({{"metric", metric.text}, {"met", metric.met}});
        list.push_back({{"id", benchmark.id}, {"title", benchmark.title}, {"metrics", std::move(metrics)}});
    }
    return list.dump(1);
}

bool hasMetric(const std::vector<Benchmark> &benchmarks, const MetricRef &ref)
{
    return std::any_of(benchmarks.begin(), benchmarks.end(), [&](const Benchmark &benchmark) {
        return benchmark.id == ref.benchmark &&
               std::any_of(benchmark.metrics.begin(), benchmark.metrics.end(),
                           [&](const Metric &metric) { return metric.text == ref.metric; });
    });
}

TestProposal parse(const std::string &text, const std::vector<Benchmark> &benchmarks)
{
    TestProposal proposal;
    std::vector<std::string> leftOut;
    try {
        const Json json = Json::parse(text);
        for (const Json &item : json.at("questions")) {
            if (const std::string question = trimmed(item.get<std::string>()); !question.empty())
                proposal.questions.push_back(question);
        }
        proposal.notes = trimmed(json.value("notes", std::string()));
        for (const Json &item : json.at("tests")) {
            TestFile file;
            const std::string path = trimmed(item.at("file").get<std::string>());
            const auto safe = safeTestPath(path);
            file.content = item.at("content").get<std::string>();
            file.test.command = trimmed(item.at("command").get<std::string>());
            if (!safe || file.content.empty() || file.test.command.empty() ||
                file.test.command.find_first_of("\r\n") != std::string::npos) {
                leftOut.push_back(path.empty() ? "a test without a file name" : path);
                continue;
            }
            file.test.file = *safe;
            for (const Json &metric : item.at("metrics")) {
                const MetricRef ref{metric.at("benchmark").get<std::string>(),
                                    trimmed(metric.at("metric").get<std::string>())};
                if (hasMetric(benchmarks, ref) &&
                    std::find(file.test.metrics.begin(), file.test.metrics.end(), ref) == file.test.metrics.end())
                    file.test.metrics.push_back(ref);
            }
            const bool repeated = std::any_of(proposal.files.begin(), proposal.files.end(),
                                              [&](const TestFile &other) { return other.test.file == file.test.file; });
            if (repeated) {
                leftOut.push_back(path);
                continue;
            }
            proposal.files.push_back(std::move(file));
        }
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    if (!leftOut.empty()) {
        std::string note = "Left out, as they could not be used:";
        for (const std::string &path : leftOut)
            note += " " + path;
        proposal.notes += (proposal.notes.empty() ? "" : "\n") + note + ".";
    }
    if (!proposal.questions.empty())
        proposal.files.clear();
    else if (proposal.files.empty())
        throw AgentError("The agent did not write any tests. " +
                         (proposal.notes.empty() ? std::string("Try again, or allow it to read the project.")
                                                 : proposal.notes));
    return proposal;
}

} // namespace

std::optional<std::string> safeTestPath(const std::string &file)
{
    std::string path = file;
    std::replace(path.begin(), path.end(), '\\', '/');
    while (path.starts_with("./"))
        path.erase(0, 2);
    if (path.empty() || path.front() == '/' || path.find(':') != std::string::npos || path.back() == '/')
        return std::nullopt;
    // Each part must be a plain name: no "..", ".", empty parts or the like.
    std::size_t at = 0;
    bool first = true;
    while (at <= path.size()) {
        const std::size_t end = std::min(path.find('/', at), path.size());
        const std::string part = path.substr(at, end - at);
        if (part.empty() || part == "." || part == ".." || part.find_first_of("<>\"|?*") != std::string::npos ||
            part.back() == '.' || part.back() == ' ')
            return std::nullopt;
        std::string lower = part;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
        if (first && (lower == ".ai-dashboard" || lower == ".git"))
            return std::nullopt;
        first = false;
        at = end + 1;
    }
    return path;
}

TestWriter::TestWriter(Agent &agent, std::filesystem::path folder, bool allowReading, std::string model)
    : m_agent(agent), m_folder(std::move(folder)), m_allowReading(allowReading), m_model(std::move(model))
{
}

TestProposal TestWriter::start(const std::string &instructions, const Plan &plan,
                               const std::vector<Benchmark> &benchmarks, std::stop_token stop)
{
    m_conversation.clear();
    m_questionRounds = 0;
    m_benchmarks = benchmarks;
    std::string prompt = kTask;
    prompt += m_allowReading ? "- Read the project's files in the current folder as you need, to fit the tests to the "
                               "project and to make sure each file is new. You cannot edit or create any files: only "
                               "reply with the tests.\n"
                             : "- You cannot see the project's files. Choose paths that are unlikely to exist, such "
                               "as names that include the plan's subject.\n";
    if (!plan.tests.empty()) {
        prompt += "- These tests were written for the plan before; do not repeat them:\n";
        for (const PlanTest &test : plan.tests)
            prompt += "  - " + test.file + " (" + test.command + ")\n";
    }
    prompt += "\nBenchmarks:\n" + listOf(benchmarks);
    prompt += "\n\n<plan>\n" + trimmed(plan.text) + "\n</plan>\n";
    if (const std::string context = trimmed(instructions); !context.empty())
        prompt += "\n<instructions>\n" + context + "\n</instructions>\n";
    return ask(prompt, stop);
}

TestProposal TestWriter::answer(const std::vector<Answer> &answers, std::stop_token stop)
{
    std::string prompt = "The user's answers:\n";
    for (const Answer &item : answers) {
        const std::string text = trimmed(item.answer);
        prompt += "\nQuestion: " + item.question + "\nAnswer: " + (text.empty() ? "(no preference, you decide)" : text) +
                  "\n";
    }
    prompt += m_questionRounds >= kMaxQuestionRounds
                  ? "\nDo not ask more questions. Reply with the tests, making sensible choices where needed.\n"
                  : "\nReply with the tests, or ask again only if something essential is still unclear.\n";
    return ask(prompt, stop);
}

TestProposal TestWriter::revise(const std::string &feedback, std::stop_token stop)
{
    std::string prompt = "The user reviewed your tests and wants changes.\n";
    if (const std::string text = trimmed(feedback); !text.empty())
        prompt += "\n<feedback>\n" + text + "\n</feedback>\n";
    prompt += "\nReply with the complete new list of tests, keeping those that need no change as they are.\n";
    return ask(prompt, stop);
}

TestProposal TestWriter::ask(const std::string &prompt, std::stop_token stop)
{
    const std::string sent = m_conversation.empty() ? withSharedContext(prompt, m_folder, m_agent.log()) : prompt;
    const AgentReply reply = m_agent.ask({sent, kSchema, m_conversation, m_folder, m_allowReading, m_model}, stop);
    TestProposal proposal = parse(reply.json, m_benchmarks);
    m_conversation = reply.conversation;
    if (!proposal.questions.empty())
        ++m_questionRounds;
    return proposal;
}

void writeTests(const Project &project, Plan &plan, const std::vector<TestFile> &files)
{
    project.requireFolder();
    // Check them all first, so that nothing is half done.
    for (const TestFile &file : files) {
        const auto safe = safeTestPath(file.test.file);
        if (!safe)
            throw std::runtime_error(file.test.file + " is not inside the project.");
        std::error_code ec;
        if (fs::exists(project.root() / fs::path(std::u8string(safe->begin(), safe->end())), ec) || ec)
            throw std::runtime_error(*safe + " already exists, and is never overwritten.");
    }
    Plan updated = plan;
    for (const TestFile &file : files) {
        const std::string &path = file.test.file;
        writeTextFile(project.root() / fs::path(std::u8string(path.begin(), path.end())), file.content);
        std::erase_if(updated.tests, [&](const PlanTest &test) { return test.file == path; });
        updated.tests.push_back(file.test);
    }
    PlanStore(project).save(updated);
    plan = updated;
}

} // namespace core
