#pragma once

#include "core/Agent.h"
#include "core/Benchmarks.h"
#include "core/Plans.h"

#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// The agent's judgement of one success metric.
struct Verdict {
    std::string benchmark; // its id
    std::string metric;    // its exact text
    bool met = false;
    std::string reason{}; // what the agent found
};

struct Evaluation {
    // Only for metrics of the benchmarks given, each at most once, in their order.
    std::vector<Verdict> verdicts;
    std::string notes{}; // such as metrics only a person can check
};

// Asks an agent which success metrics of a plan's benchmarks the project meets
// as it is now. The agent reads the project's files, but cannot change them
// or run commands. Works with any agent.
class Evaluator {
public:
    // model: a model id, or empty for the agent's own default.
    Evaluator(Agent &agent, std::filesystem::path folder, std::string model = {});

    // benchmarks: those the plan is for, as they are now, with their ids.
    // Throws AgentError if the agent judged none of their metrics.
    Evaluation evaluate(const std::string &instructions, const Plan &plan, const std::vector<Benchmark> &benchmarks,
                        std::stop_token stop);

private:
    Agent &m_agent;
    std::filesystem::path m_folder;
    std::string m_model;
};

// Marks the metrics the verdicts are for as met or not, found by benchmark id
// and metric text; a metric no longer met clears its benchmark's checks. Does
// nothing to a version that is done. Returns how many metrics changed.
std::size_t applyVerdicts(BenchmarkTable &table, const std::vector<Verdict> &verdicts);

} // namespace core
