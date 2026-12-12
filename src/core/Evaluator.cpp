#include "core/Evaluator.h"

#include "core/FullStack.h"

#include <nlohmann/json.hpp>

#include <algorithm>

using Json = nlohmann::json;

namespace core {
namespace {

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["verdicts","notes"],
"properties":{
"notes":{"type":"string"},
"verdicts":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["benchmark","metric","met","reason"],
"properties":{"benchmark":{"type":"string"},"metric":{"type":"string"},"met":{"type":"boolean"},
"reason":{"type":"string"}}}}}})";

const char *const kTask =
    R"(You check which success metrics of a plan's benchmarks a software project meets as it is now. Read and search the project's files in the current folder to decide. Do not change, create or delete any files, and do not run commands: only reply.

For every metric of every benchmark below, reply with:
- benchmark: the benchmark's id.
- metric: the metric's exact text.
- met: true only if the project as it is now clearly meets it.
- reason: one or two sentences on what you found, naming the files.

Rules:
- Judge each metric on its own, from the project's files, not from the plan: the plan says what should be done, not what was done.
- If you cannot tell, for example because only running the program would show it, say it is not met and explain why in the reason.
- notes: anything else the user should know, such as metrics only a person can check. Keep them short, or leave them empty.
- Write in the language of the plan.
)";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string listOf(const std::vector<Benchmark> &benchmarks)
{
    // Without whether they are marked met, so that the agent judges for itself.
    Json list = Json::array();
    for (const Benchmark &benchmark : benchmarks) {
        Json metrics = Json::array();
        for (const Metric &metric : benchmark.metrics)
            metrics.push_back(metric.text);
        list.push_back({{"id", benchmark.id}, {"title", benchmark.title}, {"metrics", std::move(metrics)}});
    }
    return list.dump(1);
}

} // namespace

Evaluator::Evaluator(Agent &agent, std::filesystem::path folder, std::string model)
    : m_agent(agent), m_folder(std::move(folder)), m_model(std::move(model))
{
}

Evaluation Evaluator::evaluate(const std::string &instructions, const Plan &plan,
                               const std::vector<Benchmark> &benchmarks, std::stop_token stop)
{
    std::string prompt = kTask;
    prompt += "\nBenchmarks:\n" + listOf(benchmarks);
    prompt += "\n\n<plan>\n" + trimmed(plan.text) + "\n</plan>\n";
    if (const std::string context = trimmed(instructions); !context.empty())
        prompt += "\n<instructions>\n" + context + "\n</instructions>\n";

    const AgentReply reply =
        m_agent.ask({withSharedContext(prompt, m_folder, m_agent.log()), kSchema, "", m_folder, true, m_model}, stop);
    std::vector<Verdict> found;
    Evaluation evaluation;
    try {
        const Json json = Json::parse(reply.json);
        evaluation.notes = trimmed(json.at("notes").get<std::string>());
        for (const Json &item : json.at("verdicts"))
            found.push_back({item.at("benchmark").get<std::string>(), trimmed(item.at("metric").get<std::string>()),
                             item.at("met").get<bool>(), trimmed(item.at("reason").get<std::string>())});
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    // In the benchmarks' order; the first verdict for a metric counts.
    for (const Benchmark &benchmark : benchmarks) {
        for (const Metric &metric : benchmark.metrics) {
            const auto verdict = std::find_if(found.begin(), found.end(), [&](const Verdict &item) {
                return item.benchmark == benchmark.id && item.metric == trimmed(metric.text);
            });
            if (verdict != found.end())
                evaluation.verdicts.push_back({benchmark.id, metric.text, verdict->met, verdict->reason});
        }
    }
    if (evaluation.verdicts.empty())
        throw AgentError("The agent did not judge any of the plan's metrics. " +
                         (evaluation.notes.empty() ? std::string("Please try again.") : evaluation.notes));
    return evaluation;
}

std::size_t applyVerdicts(BenchmarkTable &table, const std::vector<Verdict> &verdicts)
{
    if (table.done)
        return 0;
    std::size_t changed = 0;
    for (const Verdict &verdict : verdicts) {
        for (Benchmark &benchmark : table.benchmarks) {
            if (benchmark.id != verdict.benchmark)
                continue;
            for (std::size_t i = 0; i < benchmark.metrics.size(); ++i) {
                if (benchmark.metrics[i].text != verdict.metric || benchmark.metrics[i].met == verdict.met)
                    continue;
                benchmark.setMet(i, verdict.met);
                ++changed;
            }
        }
    }
    return changed;
}

} // namespace core
