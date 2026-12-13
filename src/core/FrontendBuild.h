#pragma once

#include "core/Agent.h"
#include "core/Benchmarks.h"
#include "core/Implementer.h"
#include "core/Project.h"

#include <chrono>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// A version of the backend, as its files say.
struct BackendVersion {
    Version version;
    bool done = false;
    std::string instructions;
    std::vector<Benchmark> benchmarks;
};
// Oldest first.
std::vector<BackendVersion> backendVersions(const Project &backend);

// What became of one version.
struct VersionBuild {
    enum class Outcome {
        Built,       // every benchmark implemented
        NotFinished, // implemented, but not every metric is met
        Failed,
        Stopped,
        Skipped, // already done in the frontend, or not done in the backend
    };
    Version version;
    Outcome outcome = Outcome::Failed;
    std::size_t benchmarks = 0; // written by the agent
    std::string planTitle{};
    std::vector<ImplementStep> steps{};
    std::string problem{};
};
// One line for the user, such as "Built: 3 benchmarks implemented".
std::string describe(const VersionBuild &build);

struct BuildOptions {
    std::string model;   // a model id, or empty for the agent's own default
    bool commit = false; // commit each benchmark that is implemented
    std::chrono::milliseconds timeLimit = std::chrono::minutes(30); // for the agent, per benchmark
};

// Builds a frontend from its backend's versions, in one go: for each version,
// oldest first, the agent writes the frontend's benchmarks for the screens the
// backend's features need, into the frontend version of the same number, then
// a plan, then implements it. Nothing waits for the user. The work stops at the
// first version that is not built. The agent knows the backend from its
// AGENTS.md and the backend's benchmarks and instructions, never its code.
//
// As for Implementer, the caller makes sure that there are no changes that are
// not committed before starting with commits.
class FrontendBuilder {
public:
    FrontendBuilder(Agent &agent, Project frontend, Project backend, BuildOptions options);
    // versions: those to build; only those done in the backend are. Call from a
    // worker thread.
    std::vector<VersionBuild> run(const std::vector<Version> &versions, std::stop_token stop);

private:
    VersionBuild build(const BackendVersion &backend, std::stop_token stop);
    std::vector<Benchmark> writeBenchmarks(const BackendVersion &backend, const std::vector<Benchmark> &existing,
                                           std::stop_token stop);
    void report(const std::string &text) const;

    Agent &m_agent;
    Project m_frontend;
    Project m_backend;
    BuildOptions m_options;
};

} // namespace core
