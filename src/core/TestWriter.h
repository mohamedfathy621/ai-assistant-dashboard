#pragma once

#include "core/Agent.h"
#include "core/BenchmarkGenerator.h"
#include "core/Plans.h"

#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// A test file the agent wrote for a plan, not yet saved.
struct TestFile {
    PlanTest test; // where it goes, how to run it, and which metrics it checks
    std::string content;
};

// What the agent came back with: questions, or else test files, with notes such
// as which metrics cannot be tested automatically.
struct TestProposal {
    std::vector<std::string> questions;
    std::vector<TestFile> files;
    std::string notes;
};

// A test file's path as the agent gave it, made relative to the project with
// forward slashes, or nullopt if it would be outside the project or in the
// dashboard's own folder.
std::optional<std::string> safeTestPath(const std::string &file);

// One conversation with an agent that writes test files for a plan's success
// metrics. The agent cannot change any files: the user reviews the files, and
// writeTests saves them. Works with any agent. If a step throws, it can be
// tried again.
class TestWriter {
public:
    // model: a model id, or empty for the agent's own default.
    TestWriter(Agent &agent, std::filesystem::path folder, bool allowReading, std::string model = {});

    // benchmarks: those the plan is for, as they are now, with their ids.
    TestProposal start(const std::string &instructions, const Plan &plan, const std::vector<Benchmark> &benchmarks,
                       std::stop_token stop);
    TestProposal answer(const std::vector<Answer> &answers, std::stop_token stop);
    TestProposal revise(const std::string &feedback, std::stop_token stop);

private:
    TestProposal ask(const std::string &prompt, std::stop_token stop);

    Agent &m_agent;
    std::filesystem::path m_folder;
    bool m_allowReading;
    std::string m_model;
    std::string m_conversation;
    int m_questionRounds = 0;
    std::vector<Benchmark> m_benchmarks; // to check the metrics the tests name
};

// Saves the files, which must not exist yet, in the project, and adds them to
// the plan's tests, which is saved too. Throws std::runtime_error, after writing
// none of them if any already exists.
void writeTests(const Project &project, Plan &plan, const std::vector<TestFile> &files);

} // namespace core
