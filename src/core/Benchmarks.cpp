#include "core/Benchmarks.h"

#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <system_error>

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace core {
namespace {

BenchmarkTable parseTable(const Json &json)
{
    BenchmarkTable table;
    if (json.contains("benchmarks")) {
        const Json &list = json.at("benchmarks");
        if (!list.is_array())
            throw std::runtime_error("\"benchmarks\" must be a list.");
        for (const Json &item : list) {
            Benchmark benchmark;
            benchmark.title = item.at("title").get<std::string>();
            if (item.contains("metrics")) {
                const Json &metrics = item.at("metrics");
                if (!metrics.is_array())
                    throw std::runtime_error("\"metrics\" must be a list.");
                for (const Json &metric : metrics) {
                    if (metric.is_string())
                        benchmark.metrics.push_back({metric.get<std::string>()});
                    else
                        benchmark.metrics.push_back({metric.at("text").get<std::string>(), metric.value("met", false)});
                }
            } else if (const std::string metric = item.value("metric", std::string()); !metric.empty()) {
                // Version 1.0.2 and earlier kept one metric as text.
                benchmark.metrics.push_back({metric});
            }
            // Keep the order of the checks even if the file was edited by hand.
            benchmark.done = item.value("done", false) && benchmark.metricsMet();
            benchmark.reviewed = benchmark.done && item.value("reviewed", false);
            benchmark.merged = benchmark.reviewed && item.value("merged", false);
            table.benchmarks.push_back(std::move(benchmark));
        }
    }
    table.done = json.value("done", false) && table.allMet();
    return table;
}

std::map<Version, BenchmarkTable> parseTables(const Json &json)
{
    if (!json.is_object())
        throw std::runtime_error("It must contain a JSON object.");
    std::map<Version, BenchmarkTable> tables;
    if (!json.contains("versions"))
        return tables;
    const Json &versions = json.at("versions");
    if (!versions.is_object())
        throw std::runtime_error("\"versions\" must be an object.");
    for (const auto &[name, value] : versions.items()) {
        const auto version = Version::parse(name);
        if (!version || version->toString() != name)
            throw std::runtime_error("\"" + name + "\" is not a version such as V-0.0.1.");
        tables[*version] = parseTable(value);
    }
    return tables;
}

} // namespace

// The whole file, so that fields this app does not know survive a save.
struct BenchmarkFile::Document {
    Json json = Json::object();
};

bool Benchmark::metricsMet() const
{
    return std::all_of(metrics.begin(), metrics.end(), [](const Metric &metric) { return metric.met; });
}

bool Benchmark::has(Check check) const
{
    switch (check) {
    case Check::Done:
        return done;
    case Check::Reviewed:
        return reviewed;
    case Check::Merged:
        return merged;
    }
    return false;
}

bool Benchmark::canChange(Check check) const
{
    if (has(check))
        return true;
    switch (check) {
    case Check::Done:
        return metricsMet();
    case Check::Reviewed:
        return done;
    case Check::Merged:
        return reviewed;
    }
    return false;
}

void Benchmark::set(Check check, bool value)
{
    if (!canChange(check))
        return;
    switch (check) {
    case Check::Done:
        done = value;
        break;
    case Check::Reviewed:
        reviewed = value;
        break;
    case Check::Merged:
        merged = value;
        break;
    }
    reviewed = reviewed && done;
    merged = merged && reviewed;
}

void Benchmark::setMet(std::size_t metric, bool value)
{
    if (metric >= metrics.size())
        return;
    metrics[metric].met = value;
    if (!value)
        set(Check::Done, false);
}

std::string metricsText(const std::vector<Metric> &metrics)
{
    std::string text;
    for (const Metric &metric : metrics)
        text += (text.empty() ? "" : "\n") + metric.text;
    return text;
}

std::vector<Metric> metricsFromText(const std::string &text, const std::vector<Metric> &before)
{
    std::vector<Metric> metrics;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string line = text.substr(start, end - start);
        const auto first = line.find_first_not_of(" \t\r");
        line = first == std::string::npos ? "" : line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
        if (!line.empty()) {
            const auto old = std::find_if(before.begin(), before.end(), [&](const Metric &m) { return m.text == line; });
            metrics.push_back({line, old != before.end() && old->met});
        }
        start = end + 1;
    }
    return metrics;
}

std::size_t BenchmarkTable::checksMade() const
{
    std::size_t count = 0;
    for (const Benchmark &benchmark : benchmarks)
        count += benchmark.done + benchmark.reviewed + benchmark.merged;
    return count;
}

bool BenchmarkTable::allMet() const
{
    return !benchmarks.empty() && checksMade() == checksTotal();
}

ChangedOnDisk::ChangedOnDisk()
    : std::runtime_error("The benchmarks were changed outside this app, so the table was reloaded. "
                         "Please make your change again.")
{
}

BenchmarkFile::BenchmarkFile(const Project &project) : m_project(project), m_document(std::make_unique<Document>())
{
    refresh();
}

BenchmarkFile::~BenchmarkFile() = default;

std::optional<std::string> BenchmarkFile::readDisk() const
{
    std::error_code ec;
    if (!fs::exists(m_project.benchmarksFile(), ec) && !ec)
        return std::nullopt;
    return readTextFile(m_project.benchmarksFile());
}

bool BenchmarkFile::refresh()
{
    const std::string oldError = m_error;
    const auto oldText = m_text;
    try {
        const auto text = readDisk();
        if (text == m_text && m_error.empty())
            return false;
        m_text = text;
        Json json = text ? Json::parse(*text) : Json::object();
        m_tables = parseTables(json);
        m_document->json = std::move(json);
        m_error.clear();
    } catch (const std::exception &error) { // includes the JSON library's errors
        m_tables.clear();
        m_error = std::string("benchmarks.json could not be read. ") + error.what();
    }
    return m_error != oldError || m_text != oldText;
}

std::vector<Version> BenchmarkFile::versions() const
{
    std::vector<Version> result;
    for (const auto &entry : m_tables)
        result.push_back(entry.first);
    return result;
}

BenchmarkTable BenchmarkFile::table(const Version &version) const
{
    const auto found = m_tables.find(version);
    return found == m_tables.end() ? BenchmarkTable{} : found->second;
}

void BenchmarkFile::save(const Version &version, const BenchmarkTable &table)
{
    m_project.requireFolder();
    if (!m_error.empty())
        throw std::runtime_error(m_error);
    if (readDisk() != m_text)
        throw ChangedOnDisk();

    auto tables = m_tables;
    tables[version] = table;

    Json list = Json::array();
    for (const Benchmark &benchmark : table.benchmarks) {
        Json metrics = Json::array();
        for (const Metric &metric : benchmark.metrics)
            metrics.push_back({{"text", metric.text}, {"met", metric.met}});
        list.push_back({{"title", benchmark.title},
                        {"metrics", std::move(metrics)},
                        {"done", benchmark.done},
                        {"reviewed", benchmark.reviewed},
                        {"merged", benchmark.merged}});
    }
    Json json = m_document->json;
    json["currentVersion"] = tables.rbegin()->first.toString();
    Json &entry = json["versions"][version.toString()];
    entry["done"] = table.done;
    entry["benchmarks"] = std::move(list);

    const std::string text = json.dump(2) + "\n";
    writeTextFile(m_project.benchmarksFile(), text);
    m_text = text;
    m_document->json = std::move(json);
    m_tables = std::move(tables);
}

} // namespace core
