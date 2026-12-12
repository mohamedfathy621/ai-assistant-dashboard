#include "core/PlanGenerator.h"

#include "core/FullStack.h"

#include <nlohmann/json.hpp>

using Json = nlohmann::json;

namespace core {
namespace {

constexpr int kMaxQuestionRounds = 3;

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["questions","title","plan"],
"properties":{
"questions":{"type":"array","items":{"type":"string"}},
"title":{"type":"string"},
"plan":{"type":"string"}}})";

const char *const kTask =
    R"(You write a plan of action for one version of a software project: the steps that an agent will follow later to implement the version's benchmarks, so that every success metric is met. Do not carry out the plan.

The plan is Markdown:
- Start with a short summary of the approach.
- Then numbered steps, in the order to do them. For each step say what to do, which parts or files of the project it involves where you can tell, and which benchmarks it serves.
- End with how to check each benchmark's success metrics.

Rules:
- Cover every benchmark and every success metric, and add no work they do not need.
- Benchmarks that are done, and metrics that are met, need no more work.
- Name files by their path inside the project folder, such as src/main.cpp, as plain text rather than links.
- Write in the language of the instructions.
- Give the plan a short title of a few words that says what it covers, without the version number.
- If something important is missing or unclear, and different answers would lead to a different plan, reply with up to 5 short questions and an empty title and plan. Each question must make sense on its own, because the user sees them one at a time.
- Otherwise reply with the plan and an empty list of questions.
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
        list.push_back({{"title", benchmark.title}, {"done", benchmark.done}, {"metrics", std::move(metrics)}});
    }
    return list.dump(1);
}

PlanProposal parse(const std::string &text)
{
    PlanProposal proposal;
    try {
        const Json json = Json::parse(text);
        for (const Json &item : json.at("questions")) {
            if (const std::string question = trimmed(item.get<std::string>()); !question.empty())
                proposal.questions.push_back(question);
        }
        proposal.plan = trimmed(json.at("plan").get<std::string>());
        proposal.title = trimmed(json.value("title", std::string()));
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    if (proposal.questions.empty() && proposal.plan.empty())
        throw AgentError("The agent did not write a plan. Try giving more detailed instructions.");
    if (!proposal.questions.empty()) {
        proposal.plan.clear();
        proposal.title.clear();
    }
    else
        proposal.plan += "\n";
    return proposal;
}

} // namespace

PlanGenerator::PlanGenerator(Agent &agent, std::filesystem::path folder, bool allowReading, std::string model)
    : m_agent(agent), m_folder(std::move(folder)), m_allowReading(allowReading), m_model(std::move(model))
{
}

std::string PlanGenerator::task(const std::string &instructions, const std::vector<Benchmark> &benchmarks)
{
    m_conversation.clear();
    m_questionRounds = 0;
    std::string prompt = kTask;
    prompt += m_allowReading ? "- You may read the project's files in the current folder, but only if you need them to "
                               "write a better plan. You cannot edit or create any files: only reply with the plan.\n"
                             : "- You cannot see the project's files. Work from the instructions and benchmarks alone.\n";
    if (m_someBenchmarks)
        prompt += "- The user chose only some of the version's benchmarks for this plan; the others are planned "
                  "separately. Plan for these benchmarks alone.\n";
    prompt += "\nBenchmarks:\n" + listOf(benchmarks);
    prompt += "\n\n<instructions>\n" + instructions + "\n</instructions>\n";
    return prompt;
}

PlanProposal PlanGenerator::start(const std::string &instructions, const std::vector<Benchmark> &benchmarks,
                                  std::stop_token stop)
{
    return ask(task(instructions, benchmarks), stop);
}

PlanProposal PlanGenerator::improve(const std::string &instructions, const std::vector<Benchmark> &benchmarks,
                                    const std::string &plan, const std::string &feedback, std::stop_token stop)
{
    std::string prompt = task(instructions, benchmarks);
    prompt += "\nA plan was written earlier, and the user wants changes to it:\n\n<plan>\n" + trimmed(plan) +
              "\n</plan>\n";
    if (const std::string text = trimmed(feedback); !text.empty())
        prompt += "\n<feedback>\n" + text + "\n</feedback>\n";
    prompt += "\nReply with the complete new plan, keeping the parts that need no change as they are.\n";
    return ask(prompt, stop);
}

PlanProposal PlanGenerator::answer(const std::vector<Answer> &answers, std::stop_token stop)
{
    std::string prompt = "The user's answers:\n";
    for (const Answer &item : answers) {
        const std::string text = trimmed(item.answer);
        prompt += "\nQuestion: " + item.question + "\nAnswer: " + (text.empty() ? "(no preference, you decide)" : text) +
                  "\n";
    }
    prompt += m_questionRounds >= kMaxQuestionRounds
                  ? "\nDo not ask more questions. Reply with the plan, making sensible choices where needed.\n"
                  : "\nReply with the plan, or ask again only if something essential is still unclear.\n";
    return ask(prompt, stop);
}

PlanProposal PlanGenerator::revise(const std::string &feedback, const std::string &plan, std::stop_token stop)
{
    std::string prompt = "The user reviewed your plan and wants changes. This is the plan as it stands now, "
                         "including any changes the user made to it:\n\n<plan>\n" +
                         trimmed(plan) + "\n</plan>\n";
    if (const std::string text = trimmed(feedback); !text.empty())
        prompt += "\n<feedback>\n" + text + "\n</feedback>\n";
    prompt += "\nReply with the complete new plan, keeping the parts that need no change as they are.\n";
    return ask(prompt, stop);
}

PlanProposal PlanGenerator::ask(const std::string &prompt, std::stop_token stop)
{
    const std::string sent = m_conversation.empty() ? withSharedContext(prompt, m_folder, m_agent.log()) : prompt;
    const AgentReply reply = m_agent.ask({sent, kSchema, m_conversation, m_folder, m_allowReading, m_model}, stop);
    PlanProposal proposal = parse(reply.json);
    m_conversation = reply.conversation;
    if (!proposal.questions.empty())
        ++m_questionRounds;
    return proposal;
}

} // namespace core
