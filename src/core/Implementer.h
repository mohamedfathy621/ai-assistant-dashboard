#pragma once

#include "core/Agent.h"
#include "core/Benchmarks.h"
#include "core/Plans.h"
#include "core/Project.h"
#include "core/TestRunner.h"

#include <chrono>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// The benchmarks of a plan, as they are now, that still have a metric not met,
// in the order of the table. A plan with none left cannot be implemented.
std::vector<Benchmark> benchmarksToImplement(const Plan &plan, const BenchmarkTable &table);

// A metric of the benchmark being implemented, as it was found in the end.
struct MetricCheck {
    std::string metric;
    bool met = false;
    std::string how; // how it was found: by the tests, or as the agent says
};

// What became of one benchmark.
struct ImplementStep {
    enum class Outcome {
        Implemented, // every metric met
        NotFinished, // the agent finished, but not every metric is met
        Failed,      // the agent or the app ran into a problem
        Stopped,     // the user stopped it
    };

    Benchmark benchmark; // as it was before
    Outcome outcome = Outcome::Failed;
    std::string summary{};             // what the agent says it did
    std::vector<MetricCheck> metrics{}; // the benchmark's metrics as found
    std::vector<TestResult> tests{};    // the plan's tests for this benchmark
    std::string commit{};               // the commit made for it, if any
    std::string problem{};
    int agentCommits = 0;      // commits the agent made itself, against its instructions
    bool appFilesRestored = false; // the agent changed .ai-dashboard, and it was put back
};

struct ImplementOptions {
    std::string instructions;  // the version's, for context
    std::string model;         // a model id, or empty for the agent's own default
    bool commit = false;       // commit each benchmark that is implemented
    std::chrono::milliseconds timeLimit = std::chrono::minutes(30); // for the agent, per benchmark
    std::chrono::milliseconds testTimeLimit = std::chrono::minutes(10); // per test
};

// Has an agent implement a plan, one benchmark at a time, in one conversation.
// The agent changes the project's files and runs commands. After each
// benchmark, the app puts back its own files if the agent changed them, runs
// the plan's tests for that benchmark, and marks its metrics: by the tests
// where there are any, else as the agent reports. A benchmark with every
// metric met is implemented, and committed if asked; otherwise the work stops
// there, and its changes are left for the user, uncommitted. Done is never
// marked: that is for the user.
//
// Before starting with commits, the caller makes sure there are no changes
// that are not committed, so that commits hold only the agent's work.
class Implementer {
public:
    Implementer(Agent &agent, Project project, Plan plan, ImplementOptions options);

    // Call from a worker thread. Stopping ends the current benchmark as Stopped.
    // Problems end up in the steps; only failing to read the benchmarks throws.
    std::vector<ImplementStep> run(std::stop_token stop);

private:
    ImplementStep implement(const Benchmark &benchmark, const std::vector<Benchmark> &met, bool first,
                            std::stop_token stop);
    void snapshotDocs() const;

    Agent &m_agent;
    Project m_project;
    Plan m_plan;
    ImplementOptions m_options;
    std::string m_conversation;
};

// One line for the user, such as "Implemented and committed".
std::string describe(const ImplementStep &step);

} // namespace core
