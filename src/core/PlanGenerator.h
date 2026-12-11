#pragma once

#include "core/Agent.h"
#include "core/BenchmarkGenerator.h"
#include "core/Benchmarks.h"

#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// What the agent came back with: questions, or else the plan as Markdown.
struct PlanProposal {
    std::vector<std::string> questions;
    std::string plan;
};

// One conversation with an agent that writes a plan of action: the steps an
// agent will follow later to meet a version's benchmarks. Works with any agent.
// If a step throws, it can be tried again.
class PlanGenerator {
public:
    // model: a model id, or empty for the agent's own default.
    PlanGenerator(Agent &agent, std::filesystem::path folder, bool allowReading, std::string model = {});

    PlanProposal start(const std::string &instructions, const std::vector<Benchmark> &benchmarks, std::stop_token stop);
    PlanProposal answer(const std::vector<Answer> &answers, std::stop_token stop);
    // plan: the plan as it stands, which the user may have edited.
    PlanProposal revise(const std::string &feedback, const std::string &plan, std::stop_token stop);
    // Starts a new conversation about a plan written earlier, such as a saved one.
    PlanProposal improve(const std::string &instructions, const std::vector<Benchmark> &benchmarks,
                         const std::string &plan, const std::string &feedback, std::stop_token stop);

private:
    // Starts a new conversation: the task, the benchmarks and the instructions.
    std::string task(const std::string &instructions, const std::vector<Benchmark> &benchmarks);
    PlanProposal ask(const std::string &prompt, std::stop_token stop);

    Agent &m_agent;
    std::filesystem::path m_folder;
    bool m_allowReading;
    std::string m_model;
    std::string m_conversation;
    int m_questionRounds = 0;
};

} // namespace core
