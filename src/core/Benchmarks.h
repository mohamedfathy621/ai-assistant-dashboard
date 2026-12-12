#pragma once

#include "core/Project.h"

#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace core {

// The checks are made in this order.
enum class Check { Done, Reviewed, Merged };

// One way to tell that a benchmark has been met.
struct Metric {
    std::string text;
    bool met = false;

    bool operator==(const Metric &) const = default;
};

struct Benchmark {
    std::string title;
    std::vector<Metric> metrics; // may be empty
    bool done = false;
    bool reviewed = false;
    bool merged = false;
    // Stays the same when the benchmark is edited or moved, so that plans can
    // find it. Empty until it is first saved, which gives it one.
    std::string id{};

    bool operator==(const Benchmark &) const = default;

    // True if every metric is met, or there are none.
    bool metricsMet() const;
    bool has(Check check) const;
    // False while an earlier check is still missing, and Done also waits for
    // every metric to be met. A check that is made can always be cleared.
    bool canChange(Check check) const;
    // Clearing a check also clears the ones after it.
    void set(Check check, bool value);
    // A metric that is no longer met also clears Done and the checks after it.
    void setMet(std::size_t metric, bool value);
};

// The benchmark table of one version.
struct BenchmarkTable {
    bool done = false; // the version as a whole was marked as done
    std::vector<Benchmark> benchmarks;

    bool operator==(const BenchmarkTable &) const = default;

    std::size_t checksMade() const;
    std::size_t checksTotal() const { return benchmarks.size() * 3; }
    // True if there are benchmarks and every check is made.
    bool allMet() const;
};

// Thrown instead of overwriting changes made by another program.
struct ChangedOnDisk : std::runtime_error {
    ChangedOnDisk();
};

// <project>/.ai-dashboard/benchmarks.json, which agents may also edit.
class BenchmarkFile {
public:
    explicit BenchmarkFile(const Project &project);
    ~BenchmarkFile();

    const Project &project() const { return m_project; }

    // Reads the file again. Returns true if anything changed.
    bool refresh();
    // Why the file could not be read, or empty. It is never overwritten then.
    const std::string &error() const { return m_error; }

    // Versions in the file, oldest first. Benchmarks read from it always have
    // ids: those that had none get one, which is written back if possible.
    std::vector<Version> versions() const;
    // An empty table if the version is not in the file.
    BenchmarkTable table(const Version &version) const;
    // Benchmarks without an id get a new one. Throws std::runtime_error if
    // nothing was written.
    void save(const Version &version, const BenchmarkTable &table);

private:
    struct Document;

    std::optional<std::string> readDisk() const;
    void writeIds();

    const Project &m_project;
    std::optional<std::string> m_text; // file contents; nullopt if there is no file
    std::unique_ptr<Document> m_document;
    std::map<Version, BenchmarkTable> m_tables;
    std::string m_error;
};

} // namespace core
