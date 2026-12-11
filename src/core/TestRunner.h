#pragma once

#include "core/AgentLog.h"
#include "core/Benchmarks.h"
#include "core/Plans.h"

#include <chrono>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

struct TestResult {
    enum class Outcome { Passed, Failed, Missing, NotRun };

    PlanTest test;
    Outcome outcome = Outcome::NotRun;
    unsigned long exitCode = 0;
    std::string problem{}; // why it failed or did not run, if not by its exit code
};

// Runs each of the plan's tests with its command, through cmd.exe in the project
// folder, one after another. A test whose file is missing is not run. A test
// fails when its command exits with another code than 0, or takes longer than
// the timeout. What happens is written to the log, if there is one, with each
// command's output as raw output. Throws Cancelled if the stop token ends it.
std::vector<TestResult> runTests(const Project &project, const Plan &plan, AgentLog *log, std::stop_token stop,
                                 std::chrono::milliseconds timeout = std::chrono::minutes(10));

// A metric that the tests found met or not met.
struct MetricChange {
    std::string benchmark; // its title
    std::string metric;
    bool met = false;
};

// Marks the metrics that the tests check: met if every test that checks it
// passed, not met if any failed, which also clears the benchmark's Done. Tests
// that did not run change nothing, nor do metrics that no longer exist, nor
// anything in a version that is done. Returns what the tests found, whether or
// not it was already so.
std::vector<MetricChange> applyResults(BenchmarkTable &table, const std::vector<TestResult> &results);

} // namespace core
