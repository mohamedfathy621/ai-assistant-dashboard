#pragma once

#include "core/Agent.h"
#include "core/Benchmarks.h"

#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// What the agent came back with: questions, or else a list of benchmarks.
struct Proposal {
    std::vector<std::string> questions;
    std::vector<Benchmark> benchmarks;
};

struct Answer {
    std::string question;
    std::string answer; // empty if the user leaves it to the agent
};

// One conversation with an agent that turns instructions into benchmarks.
// Works with any agent. If a step throws, it can be tried again.
class BenchmarkGenerator {
public:
    // model: a model id, or empty for the agent's own default.
    BenchmarkGenerator(Agent &agent, std::filesystem::path folder, bool allowReading, std::string model = {});

    Proposal start(const std::string &instructions, const std::vector<Benchmark> &existing, std::stop_token stop);
    // Benchmarks for the work that a plan of action sets out, instead of for the
    // instructions as a whole.
    Proposal fromPlan(const std::string &instructions, const std::string &plan, const std::vector<Benchmark> &existing,
                      std::stop_token stop);
    Proposal answer(const std::vector<Answer> &answers, std::stop_token stop);
    // rejected: the proposed benchmarks that the user does not want.
    Proposal revise(const std::string &feedback, const std::vector<Benchmark> &rejected, std::stop_token stop);

private:
    std::string task(const std::string &intro, const std::string &source, const std::vector<Benchmark> &existing);
    Proposal ask(const std::string &prompt, std::stop_token stop);

    Agent &m_agent;
    std::filesystem::path m_folder;
    bool m_allowReading;
    std::string m_model;
    std::string m_conversation;
    int m_questionRounds = 0;
    bool m_fromPlan = false;
};

} // namespace core
