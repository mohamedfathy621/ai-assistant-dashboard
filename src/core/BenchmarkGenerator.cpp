#include "core/BenchmarkGenerator.h"

#include "core/FullStack.h"

#include <nlohmann/json.hpp>

using Json = nlohmann::json;

namespace core {
namespace {

constexpr int kMaxQuestionRounds = 3;

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["questions","benchmarks"],
"properties":{
"questions":{"type":"array","items":{"type":"string"}},
"benchmarks":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["title","metrics"],
"properties":{"title":{"type":"string"},"metrics":{"type":"array","items":{"type":"string"}}}}}}})";

const char *const kFromInstructions =
    "You turn the instructions for one version of a software project into benchmarks: a short list of results that "
    "show when the version is finished. Do not carry out the instructions.";

const char *const kFromPlan =
    "You turn a plan of action for one version of a software project into benchmarks: a short list of results that "
    "show when the work the plan sets out is finished. Do not carry out the plan. The version's instructions are "
    "given for context; the benchmarks are for the plan's work only.";

const char *const kTask =
    R"(

Each benchmark has:
- title: one result, in a few plain words
- metrics: the success metrics, usually 1 to 4. Each is one separate thing a person can check to tell that the benchmark is met, as specifically as the instructions allow. The benchmark counts as met only when every metric is.

Rules:
- Cover everything the SOURCE asks for, and add nothing it does not ask for.
- Keep each benchmark separate and checkable on its own. Most versions need 3 to 12.
- Do not repeat the existing benchmarks.
- Write in the language of the SOURCE.
- If something important is missing or unclear, and different answers would lead to different benchmarks, reply with up to 5 short questions and an empty list of benchmarks. Each question must make sense on its own, because the user sees them one at a time.
- Otherwise reply with the benchmarks and an empty list of questions.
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
            metrics.push_back(metric.text);
        list.push_back({{"title", benchmark.title}, {"metrics", std::move(metrics)}});
    }
    return list.dump(1);
}

Proposal parse(const std::string &text, bool fromPlan)
{
    Proposal proposal;
    try {
        const Json json = Json::parse(text);
        for (const Json &item : json.at("questions")) {
            if (const std::string question = trimmed(item.get<std::string>()); !question.empty())
                proposal.questions.push_back(question);
        }
        for (const Json &item : json.at("benchmarks")) {
            Benchmark benchmark;
            benchmark.title = trimmed(item.at("title").get<std::string>());
            for (const Json &metric : item.at("metrics")) {
                if (const std::string text = trimmed(metric.get<std::string>()); !text.empty())
                    benchmark.metrics.push_back({text});
            }
            if (!benchmark.title.empty())
                proposal.benchmarks.push_back(std::move(benchmark));
        }
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    if (proposal.questions.empty() && proposal.benchmarks.empty())
        throw AgentError(fromPlan ? "The agent suggested no new benchmarks: the existing ones may already cover "
                                    "the plan's work."
                                  : "The agent did not suggest any benchmarks. Try giving more detailed instructions.");
    return proposal;
}

} // namespace

BenchmarkGenerator::BenchmarkGenerator(Agent &agent, std::filesystem::path folder, bool allowReading,
                                       std::string model)
    : m_agent(agent), m_folder(std::move(folder)), m_allowReading(allowReading), m_model(std::move(model))
{
}

std::string BenchmarkGenerator::task(const std::string &intro, const std::string &source,
                                     const std::vector<Benchmark> &existing)
{
    m_conversation.clear();
    m_questionRounds = 0;
    std::string rules = kTask;
    for (std::size_t at = rules.find("SOURCE"); at != std::string::npos; at = rules.find("SOURCE", at))
        rules.replace(at, 6, source);
    std::string prompt = intro + rules;
    prompt += m_allowReading ? "- You may read the project's files in the current folder, but only if you need them to "
                               "write better benchmarks. You cannot edit or create any files: only reply with the "
                               "benchmarks.\n"
                             : "- You cannot see the project's files. Work from what you are given.\n";
    prompt += "\nExisting benchmarks:\n" + listOf(existing);
    return prompt;
}

Proposal BenchmarkGenerator::start(const std::string &instructions, const std::vector<Benchmark> &existing,
                                   std::stop_token stop)
{
    m_fromPlan = false;
    std::string prompt = task(kFromInstructions, "instructions", existing);
    prompt += "\n\n<instructions>\n" + instructions + "\n</instructions>\n";
    return ask(prompt, stop);
}

Proposal BenchmarkGenerator::fromPlan(const std::string &instructions, const std::string &plan,
                                      const std::vector<Benchmark> &existing, std::stop_token stop)
{
    m_fromPlan = true;
    std::string prompt = task(kFromPlan, "plan", existing);
    prompt += "\n\n<plan>\n" + trimmed(plan) + "\n</plan>\n";
    if (const std::string context = trimmed(instructions); !context.empty())
        prompt += "\n<instructions>\n" + context + "\n</instructions>\n";
    return ask(prompt, stop);
}

Proposal BenchmarkGenerator::answer(const std::vector<Answer> &answers, std::stop_token stop)
{
    std::string prompt = "The user's answers:\n";
    for (const Answer &item : answers) {
        const std::string text = trimmed(item.answer);
        prompt += "\nQuestion: " + item.question + "\nAnswer: " + (text.empty() ? "(no preference, you decide)" : text) +
                  "\n";
    }
    prompt += m_questionRounds >= kMaxQuestionRounds
                  ? "\nDo not ask more questions. Reply with the benchmarks, making sensible choices where needed.\n"
                  : "\nReply with the benchmarks, or ask again only if something essential is still unclear.\n";
    return ask(prompt, stop);
}

Proposal BenchmarkGenerator::revise(const std::string &feedback, const std::vector<Benchmark> &rejected,
                                    std::stop_token stop)
{
    std::string prompt = "The user reviewed your benchmarks and wants changes.\n";
    if (!rejected.empty())
        prompt += "\nLeave these out:\n" + listOf(rejected) + "\n";
    if (const std::string text = trimmed(feedback); !text.empty())
        prompt += "\n<feedback>\n" + text + "\n</feedback>\n";
    prompt += "\nReply with the complete new list, keeping the benchmarks that need no change as they are.\n";
    return ask(prompt, stop);
}

Proposal BenchmarkGenerator::ask(const std::string &prompt, std::stop_token stop)
{
    const std::string sent = m_conversation.empty() ? withSharedContext(prompt, m_folder, m_agent.log()) : prompt;
    const AgentReply reply = m_agent.ask({sent, kSchema, m_conversation, m_folder, m_allowReading, m_model}, stop);
    Proposal proposal = parse(reply.json, m_fromPlan);
    m_conversation = reply.conversation;
    if (!proposal.questions.empty())
        ++m_questionRounds;
    return proposal;
}

} // namespace core
