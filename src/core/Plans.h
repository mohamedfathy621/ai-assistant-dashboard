#pragma once

#include "core/Benchmarks.h"
#include "core/Project.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace core {

// What a plan knew of one benchmark when it was written or last accepted.
struct PlannedBenchmark {
    std::string id;
    std::string title;
    std::vector<std::string> metrics;

    bool operator==(const PlannedBenchmark &) const = default;
};

PlannedBenchmark snapshot(const Benchmark &benchmark);

// One metric of one benchmark, by the benchmark's id and the metric's text.
struct MetricRef {
    std::string benchmark;
    std::string metric;

    bool operator==(const MetricRef &) const = default;
};

// A test written for a plan: a file in the project, the command that runs it,
// and the metrics that it shows are met when it passes.
struct PlanTest {
    std::string file; // relative to the project folder, with forward slashes
    std::string command;
    std::vector<MetricRef> metrics;

    bool operator==(const PlanTest &) const = default;
};

// A plan of action for some of a version's benchmarks.
struct Plan {
    Version version;
    std::string id; // its file name, unique within the version; empty until saved
    std::string title;
    bool allBenchmarks = true; // written for every benchmark of the version
    std::vector<PlannedBenchmark> benchmarks;
    std::vector<PlanTest> tests;
    long long created = 0; // milliseconds since 1970, set when first saved
    std::string text{};  // Markdown
    std::string error{}; // why its details could not be read, or empty

    bool operator==(const Plan &) const = default;
};

// How a planned benchmark compares with the benchmark table now.
enum class LinkState { Same, Edited, Missing };

struct PlanLink {
    PlannedBenchmark planned;
    LinkState state = LinkState::Same;
    std::optional<Benchmark> current; // unless missing
};

struct PlanCheck {
    std::vector<PlanLink> links;
    // Benchmarks added since, for a plan written for every benchmark.
    std::vector<Benchmark> added;

    bool upToDate() const;
    // "Up to date", or such as "1 benchmark edited, 2 missing, 1 new".
    std::string summary() const;
};

// What changed in a benchmark since the plan was written, a line each, such as
// "Metric added: Takes payment". Empty if nothing did.
std::vector<std::string> changesOf(const PlannedBenchmark &planned, const Benchmark &current);

// Compares a plan with its version's benchmarks, by id. No agent is needed.
PlanCheck checkPlan(const Plan &plan, const BenchmarkTable &table);
// The benchmarks the plan is for, as they are now: all of the version's, or
// those it links to that still exist.
std::vector<Benchmark> benchmarksOf(const Plan &plan, const BenchmarkTable &table);
// Makes the plan agree with the benchmarks as they are now: edited ones are
// taken as they are, missing ones dropped, and added ones included.
void acceptChanges(Plan &plan, const BenchmarkTable &table);

// The plans of a project:
//   <folder>/.ai-dashboard/plans/V-0.0.1/<id>.md     the plan, which agents can read
//   <folder>/.ai-dashboard/plans/V-0.0.1/<id>.json   what it was written for
// Methods throw std::runtime_error on failure.
class PlanStore {
public:
    explicit PlanStore(const Project &project);

    // Moves plans saved by version 1.0.4 and earlier, one per version in
    // plans/V-0.0.1.md, into their version's folder, as a plan for all the
    // benchmarks the version has now.
    void migrate(const BenchmarkFile &benchmarks) const;
    // Newest version first, then oldest plan first.
    std::vector<Plan> plans() const;
    std::vector<Plan> plans(const Version &version) const;
    std::optional<Plan> load(const Version &version, const std::string &id) const;
    // Gives a new plan an id made from its title.
    void save(Plan &plan) const;
    void remove(const Plan &plan) const;

    std::filesystem::path textFile(const Plan &plan) const;
    std::filesystem::path detailsFile(const Plan &plan) const;

private:
    std::filesystem::path folder(const Version &version) const;
    Plan read(const Version &version, const std::filesystem::path &text) const;

    const Project &m_project;
};

} // namespace core
