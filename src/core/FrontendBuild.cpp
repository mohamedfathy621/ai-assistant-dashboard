#include "core/FrontendBuild.h"

#include "core/BackendDocs.h"
#include "core/Frontend.h"
#include "core/FullStack.h"
#include "core/Git.h"
#include "core/OpenApi.h"
#include "core/PlanGenerator.h"
#include "core/Plans.h"
#include "core/Process.h"

#include <nlohmann/json.hpp>

#include <algorithm>

using Json = nlohmann::json;

namespace core {
namespace {

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["uiBenchmarks"],
"properties":{"uiBenchmarks":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["title","metrics"],
"properties":{"title":{"type":"string"},"metrics":{"type":"array","items":{"type":"string"}}}}}}})";

// The backend's OpenAPI document as it was in the version: its snapshot, or
// the latest before it. Empty if there is none.
std::string apiOf(const Project &backend, const Version &version)
{
    if (auto text = readSnapshot(backend, BackendDoc::OpenApi, version))
        return *text;
    if (const auto previous = previousSnapshot(backend, BackendDoc::OpenApi, version))
        return readSnapshot(backend, BackendDoc::OpenApi, *previous).value_or("");
    return {};
}

// "GET /api/books: List the books", one per line.
std::string endpointList(const std::string &api)
{
    std::string list;
    try {
        for (const Endpoint &endpoint : parseOpenApi(api).endpoints)
            list += "- " + endpoint.method + " " + endpoint.path +
                    (endpoint.summary.empty() ? "" : ": " + endpoint.summary) + "\n";
    } catch (const OpenApiError &) {
    }
    return list;
}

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
            metrics.push_back(metric.text);
        list.push_back({{"title", benchmark.title}, {"metrics", std::move(metrics)}});
    }
    return list.dump(1);
}

std::string plural(std::size_t count, const std::string &word)
{
    return std::to_string(count) + " " + word + (count == 1 ? "" : "s");
}

} // namespace

std::vector<BackendVersion> backendVersions(const Project &backend)
{
    BenchmarkFile file(backend);
    if (!file.error().empty())
        throw std::runtime_error("The backend's benchmarks could not be read. " + file.error());
    std::vector<BackendVersion> versions;
    for (const Version &version : file.versions()) {
        const BenchmarkTable table = file.table(version);
        std::string instructions;
        try {
            instructions = backend.loadInstructions(version);
        } catch (const std::exception &) {
            // without them
        }
        versions.push_back({version, table.done, instructions, table.benchmarks});
    }
    std::sort(versions.begin(), versions.end(),
              [](const BackendVersion &a, const BackendVersion &b) { return a.version < b.version; });
    return versions;
}

std::string describe(const VersionBuild &build)
{
    using Outcome = VersionBuild::Outcome;
    std::size_t implemented = 0;
    for (const ImplementStep &step : build.steps)
        implemented += step.outcome == ImplementStep::Outcome::Implemented;
    switch (build.outcome) {
    case Outcome::Built:
        return "Built: " + plural(implemented, "benchmark") + " implemented";
    case Outcome::NotFinished:
        return "Not finished: " + std::to_string(implemented) + " of " + plural(build.steps.size(), "benchmark") +
               " implemented";
    case Outcome::Stopped:
        return "Stopped";
    case Outcome::Skipped:
        return "Skipped: " + build.problem;
    default:
        return "Failed: " + build.problem;
    }
}

FrontendBuilder::FrontendBuilder(Agent &agent, Project frontend, Project backend, BuildOptions options)
    : m_agent(agent), m_frontend(std::move(frontend)), m_backend(std::move(backend)), m_options(std::move(options))
{
}

void FrontendBuilder::report(const std::string &text) const
{
    if (AgentLog *log = m_agent.log())
        log->write(LogKind::Info, text);
}

std::vector<VersionBuild> FrontendBuilder::run(const std::vector<Version> &versions, std::stop_token stop)
{
    std::vector<VersionBuild> builds;
    const auto backend = backendVersions(m_backend);
    for (const BackendVersion &each : backend) {
        if (std::find(versions.begin(), versions.end(), each.version) == versions.end())
            continue;
        if (stop.stop_requested()) {
            builds.push_back({each.version, VersionBuild::Outcome::Stopped});
            break;
        }
        builds.push_back(build(each, stop));
        const auto outcome = builds.back().outcome;
        if (outcome != VersionBuild::Outcome::Built && outcome != VersionBuild::Outcome::Skipped)
            break;
    }
    return builds;
}

VersionBuild FrontendBuilder::build(const BackendVersion &backend, std::stop_token stop)
{
    VersionBuild result{backend.version};
    const std::string name = backend.version.toString();
    if (!backend.done) {
        result.outcome = VersionBuild::Outcome::Skipped;
        result.problem = "not done in the backend";
        return result;
    }
    BenchmarkFile file(m_frontend);
    if (!file.error().empty()) {
        result.problem = "the frontend's benchmarks could not be read. " + file.error();
        return result;
    }
    const auto built = builtVersions(m_frontend);
    if (std::find(built.begin(), built.end(), backend.version) != built.end()) {
        result.outcome = VersionBuild::Outcome::Skipped;
        result.problem = "already built";
        return result;
    }
    if (file.table(backend.version).done) {
        result.outcome = VersionBuild::Outcome::Skipped;
        result.problem = "already done in the frontend";
        return result;
    }

    try {
        // 1. Benchmarks for the screens this version's features need.
        report("Building the frontend for the backend's " + name + ": writing its benchmarks.");
        BenchmarkTable table = file.table(backend.version);
        const auto written = writeBenchmarks(backend, table.benchmarks, stop);
        result.benchmarks = written.size();
        if (!written.empty()) {
            table.benchmarks.insert(table.benchmarks.end(), written.begin(), written.end());
            file.save(backend.version, table);
            file.refresh();
            table = file.table(backend.version); // with their ids
        }
        if (table.benchmarks.empty()) {
            result.problem = "the agent wrote no benchmarks for it";
            return result;
        }

        // 2. The version's instructions, if it has none yet.
        std::string instructions = m_frontend.loadInstructions(backend.version);
        if (trimmed(instructions).empty()) {
            instructions = "Build the frontend for the features of the backend's " + name +
                           ", as its benchmarks describe.\n\n"
                           "No one is there to look at the screen, there is no browser and the backend is not "
                           "running. Check each metric by running commands, such as tests you write in the "
                           "frontend's folder, against a stand-in that answers as the backend's API does in its "
                           "AGENTS.md, not by calling the backend.\n";
            if (const std::string own = trimmed(backend.instructions); !own.empty())
                instructions += "\nThe backend's instructions for " + name + ":\n\n" + own + "\n";
            if (const std::string list = endpointList(apiOf(m_backend, backend.version)); !list.empty())
                instructions += "\nThe backend's endpoints, from its OpenAPI document:\n\n" + list;
            m_frontend.saveInstructions(backend.version, instructions);
        }

        // 3. A plan, with no one to answer questions.
        report("Building the frontend for the backend's " + name + ": writing a plan.");
        PlanGenerator planner(m_agent, m_frontend.root(), true, m_options.model);
        PlanProposal proposal = planner.start(instructions, table.benchmarks, stop);
        for (int round = 0; round < 3 && !proposal.questions.empty(); ++round) {
            std::vector<Answer> answers;
            for (const std::string &question : proposal.questions)
                answers.push_back({question, ""}); // left to the agent
            proposal = planner.answer(answers, stop);
        }
        if (trimmed(proposal.plan).empty()) {
            result.problem = "the agent wrote no plan for it";
            return result;
        }
        Plan plan{backend.version, "", proposal.title.empty() ? "Frontend for the backend's " + name : proposal.title,
                  true, {}, {}, 0, proposal.plan, ""};
        acceptChanges(plan, table);
        PlanStore(m_frontend).save(plan);
        result.planTitle = plan.title;

        // 4. Implemented, as Implement does.
        report("Building the frontend for the backend's " + name + ": implementing \"" + plan.title + "\".");
        ImplementOptions options{instructions, m_options.model, m_options.commit, m_options.timeLimit};
        result.steps = Implementer(m_agent, m_frontend, plan, options).run(stop);
        file.refresh();
        const bool stopped = std::any_of(result.steps.begin(), result.steps.end(), [](const ImplementStep &step) {
            return step.outcome == ImplementStep::Outcome::Stopped;
        });
        if (stopped) {
            result.outcome = VersionBuild::Outcome::Stopped;
        } else if (benchmarksToImplement(plan, file.table(backend.version)).empty()) {
            result.outcome = VersionBuild::Outcome::Built;
            markBuilt(m_frontend, backend.version);
            // Recorded in a commit too, so that the next work starts with nothing to commit.
            if (m_options.commit) {
                try {
                    Git(m_frontend.root()).commitAll("Build the frontend for the backend's " + name, stop);
                } catch (const GitError &error) {
                    result.problem = std::string("The build was not recorded in a commit. ") + error.what();
                }
            }
        } else {
            result.outcome = VersionBuild::Outcome::NotFinished;
            for (const ImplementStep &step : result.steps) {
                if (!step.problem.empty())
                    result.problem = step.problem;
            }
        }
    } catch (const Cancelled &) {
        result.outcome = VersionBuild::Outcome::Stopped;
    } catch (const std::exception &error) {
        result.outcome = VersionBuild::Outcome::Failed;
        result.problem = error.what();
    }
    report("The frontend for the backend's " + name + ": " + describe(result) + ".");
    return result;
}

std::vector<Benchmark> FrontendBuilder::writeBenchmarks(const BackendVersion &backend,
                                                        const std::vector<Benchmark> &existing, std::stop_token stop)
{
    const std::string name = backend.version.toString();
    std::string prompt =
        "The current folder is the frontend of a full stack project. Write the frontend's benchmarks for " + name +
        ": the screens and user interface that the features the backend built in its " + name +
        " need, so that a user can use every one of them. Read the frontend's files to see what is there already. "
        "Do not change, create or delete any files, and do not run commands: only reply.\n\n"
        "Rules:\n"
        "- A benchmark is one screen or piece of the interface, with a short title.\n"
        "- Give each one to three success metrics that an agent can check by running commands in the frontend's "
        "folder, such as the frontend's tests, with no browser, no person and no backend running: where the backend "
        "is needed, against a stand-in that answers as its API does in its OpenAPI document or AGENTS.md.\n"
        "- Cover every feature of the backend's benchmarks below that a user sees or uses. Leave out what is only "
        "inside the backend.\n"
        "- Build on what the frontend already has, following its AGENTS.md: if it started from a template, use "
        "its components.\n"
        "- Leave out what the frontend's benchmarks below already cover.\n"
        "- No one is there to answer questions: decide yourself.\n"
        "- Write in the language of the backend's benchmarks.\n\n";
    prompt += "The backend's benchmarks for " + name + ":\n" + listOf(backend.benchmarks) + "\n";
    if (const std::string own = trimmed(backend.instructions); !own.empty())
        prompt += "\n<backend-instructions>\n" + own + "\n</backend-instructions>\n";
    if (const std::string api = trimmed(apiOf(m_backend, backend.version)); !api.empty())
        prompt += "\nThe backend's OpenAPI document as of " + name + ":\n<backend-openapi>\n" + api +
                  "\n</backend-openapi>\n";
    prompt += "\nThe frontend's benchmarks for " + name + " so far:\n" + listOf(existing) + "\n";
    prompt += "\nReply with uiBenchmarks: the new benchmarks.\n";

    const AgentReply reply = m_agent.ask(
        {withSharedContext(prompt, m_frontend.root(), m_agent.log()), kSchema, "", m_frontend.root(), true,
         m_options.model},
        stop);
    std::vector<Benchmark> benchmarks;
    try {
        const Json json = Json::parse(reply.json); // kept alive for the loop
        for (const Json &item : json.at("uiBenchmarks")) {
            Benchmark benchmark{trimmed(item.at("title").get<std::string>()), {}};
            for (const Json &metric : item.at("metrics")) {
                const std::string text = trimmed(metric.get<std::string>());
                if (!text.empty())
                    benchmark.metrics.push_back({text});
            }
            if (!benchmark.title.empty())
                benchmarks.push_back(std::move(benchmark));
        }
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    return benchmarks;
}

} // namespace core
