#include "core/Plans.h"

#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>
#include <system_error>
#include <tuple>

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace core {
namespace {

std::string plural(std::size_t count, const char *one, const char *many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

// "Shop & sign-in" -> "shop-sign-in"; "plan" if nothing is left.
std::string slug(const std::string &title)
{
    std::string id;
    for (const char c : title) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 128 && std::isalnum(u))
            id += static_cast<char>(std::tolower(u));
        else if (!id.empty() && id.back() != '-')
            id += '-';
        if (id.size() >= 40)
            break;
    }
    while (!id.empty() && id.back() == '-')
        id.pop_back();
    return id.empty() ? "plan" : id;
}

// The first "# " heading, for a plan that has no details.
std::string headingOf(const std::string &text)
{
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.starts_with("# ") && line.size() > 2)
            return line.substr(2);
        at = end + 1;
    }
    return {};
}

Json toJson(const Plan &plan)
{
    Json benchmarks = Json::array();
    for (const PlannedBenchmark &benchmark : plan.benchmarks)
        benchmarks.push_back({{"id", benchmark.id}, {"title", benchmark.title}, {"metrics", benchmark.metrics}});
    Json tests = Json::array();
    for (const PlanTest &test : plan.tests) {
        Json metrics = Json::array();
        for (const MetricRef &metric : test.metrics)
            metrics.push_back({{"benchmark", metric.benchmark}, {"metric", metric.metric}});
        tests.push_back({{"file", test.file}, {"command", test.command}, {"metrics", std::move(metrics)}});
    }
    return {{"title", plan.title},
            {"created", plan.created},
            {"allBenchmarks", plan.allBenchmarks},
            {"benchmarks", std::move(benchmarks)},
            {"tests", std::move(tests)}};
}

void fromJson(const Json &json, Plan &plan)
{
    if (!json.is_object())
        throw std::runtime_error("It must contain a JSON object.");
    plan.title = json.value("title", plan.title);
    plan.created = json.value("created", 0LL);
    plan.allBenchmarks = json.value("allBenchmarks", true);
    for (const Json &item : json.value("benchmarks", Json::array())) {
        PlannedBenchmark benchmark;
        benchmark.id = item.at("id").get<std::string>();
        benchmark.title = item.value("title", std::string());
        benchmark.metrics = item.value("metrics", std::vector<std::string>());
        plan.benchmarks.push_back(std::move(benchmark));
    }
    for (const Json &item : json.value("tests", Json::array())) {
        PlanTest test;
        test.file = item.at("file").get<std::string>();
        test.command = item.at("command").get<std::string>();
        for (const Json &metric : item.value("metrics", Json::array()))
            test.metrics.push_back({metric.at("benchmark").get<std::string>(), metric.at("metric").get<std::string>()});
        plan.tests.push_back(std::move(test));
    }
}

} // namespace

PlannedBenchmark snapshot(const Benchmark &benchmark)
{
    PlannedBenchmark planned{benchmark.id, benchmark.title, {}};
    for (const Metric &metric : benchmark.metrics)
        planned.metrics.push_back(metric.text);
    return planned;
}

std::vector<std::string> changesOf(const PlannedBenchmark &planned, const Benchmark &current)
{
    std::vector<std::string> changes;
    if (planned.title != current.title)
        changes.push_back("Title was: " + planned.title);
    std::vector<std::string> now;
    for (const Metric &metric : current.metrics)
        now.push_back(metric.text);
    for (const std::string &metric : planned.metrics) {
        if (std::find(now.begin(), now.end(), metric) == now.end())
            changes.push_back("Metric removed: " + metric);
    }
    for (const std::string &metric : now) {
        if (std::find(planned.metrics.begin(), planned.metrics.end(), metric) == planned.metrics.end())
            changes.push_back("Metric added: " + metric);
    }
    if (changes.empty() && now != planned.metrics)
        changes.push_back("Metrics reordered");
    return changes;
}

bool PlanCheck::upToDate() const
{
    return added.empty() &&
           std::all_of(links.begin(), links.end(), [](const PlanLink &link) { return link.state == LinkState::Same; });
}

std::string PlanCheck::summary() const
{
    std::size_t edited = 0, missing = 0;
    for (const PlanLink &link : links) {
        edited += link.state == LinkState::Edited;
        missing += link.state == LinkState::Missing;
    }
    std::vector<std::string> parts;
    if (edited)
        parts.push_back(plural(edited, "benchmark", "benchmarks") + " edited");
    if (missing)
        parts.push_back(parts.empty() ? plural(missing, "benchmark", "benchmarks") + " missing"
                                      : std::to_string(missing) + " missing");
    if (!added.empty())
        parts.push_back(parts.empty() ? plural(added.size(), "new benchmark", "new benchmarks")
                                      : std::to_string(added.size()) + " new");
    if (parts.empty())
        return "Up to date";
    std::string text = parts[0];
    for (std::size_t i = 1; i < parts.size(); ++i)
        text += ", " + parts[i];
    return text;
}

PlanCheck checkPlan(const Plan &plan, const BenchmarkTable &table)
{
    PlanCheck check;
    std::set<std::string> planned;
    for (const PlannedBenchmark &benchmark : plan.benchmarks) {
        planned.insert(benchmark.id);
        PlanLink link{benchmark, LinkState::Missing, std::nullopt};
        const auto found = std::find_if(table.benchmarks.begin(), table.benchmarks.end(),
                                        [&](const Benchmark &current) { return current.id == benchmark.id; });
        if (found != table.benchmarks.end()) {
            link.current = *found;
            link.state = snapshot(*found) == benchmark ? LinkState::Same : LinkState::Edited;
        }
        check.links.push_back(std::move(link));
    }
    if (plan.allBenchmarks) {
        for (const Benchmark &benchmark : table.benchmarks) {
            if (!planned.contains(benchmark.id))
                check.added.push_back(benchmark);
        }
    }
    return check;
}

std::vector<Benchmark> benchmarksOf(const Plan &plan, const BenchmarkTable &table)
{
    if (plan.allBenchmarks)
        return table.benchmarks;
    std::vector<Benchmark> result;
    for (const Benchmark &benchmark : table.benchmarks) {
        if (std::any_of(plan.benchmarks.begin(), plan.benchmarks.end(),
                        [&](const PlannedBenchmark &planned) { return planned.id == benchmark.id; }))
            result.push_back(benchmark);
    }
    return result;
}

void acceptChanges(Plan &plan, const BenchmarkTable &table)
{
    const PlanCheck check = checkPlan(plan, table);
    plan.benchmarks.clear();
    if (plan.allBenchmarks) {
        for (const Benchmark &benchmark : table.benchmarks)
            plan.benchmarks.push_back(snapshot(benchmark));
        return;
    }
    for (const PlanLink &link : check.links) {
        if (link.current)
            plan.benchmarks.push_back(snapshot(*link.current));
    }
}

std::vector<Benchmark> missingOf(const Plan &plan, const BenchmarkTable &table)
{
    std::vector<Benchmark> missing;
    for (const PlanLink &link : checkPlan(plan, table).links) {
        if (link.state != LinkState::Missing)
            continue;
        Benchmark benchmark{link.planned.title, {}};
        benchmark.id = link.planned.id;
        for (const std::string &metric : link.planned.metrics)
            benchmark.metrics.push_back({metric});
        missing.push_back(std::move(benchmark));
    }
    return missing;
}

Replacement replacementOf(const Plan &plan, const BenchmarkTable &table, const std::vector<Plan> &plans)
{
    std::set<std::string> elsewhere;
    for (const Plan &other : plans) {
        if (other.version == plan.version && other.id == plan.id)
            continue;
        for (const PlannedBenchmark &planned : other.benchmarks)
            elsewhere.insert(planned.id);
    }
    Replacement replacement;
    for (const Benchmark &benchmark : benchmarksOf(plan, table))
        (elsewhere.contains(benchmark.id) ? replacement.kept : replacement.removed).push_back(benchmark);
    return replacement;
}

std::size_t replaceBenchmarks(BenchmarkTable &table, const std::vector<Benchmark> &removed,
                              const std::vector<Benchmark> &added)
{
    std::set<std::string> ids;
    for (const Benchmark &benchmark : removed)
        ids.insert(benchmark.id);
    std::size_t at = table.benchmarks.size();
    std::vector<Benchmark> rows;
    for (const Benchmark &benchmark : table.benchmarks) {
        if (!benchmark.id.empty() && ids.contains(benchmark.id)) {
            at = std::min(at, rows.size());
            continue;
        }
        rows.push_back(benchmark);
    }
    at = std::min(at, rows.size());
    rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(at), added.begin(), added.end());
    table.benchmarks = std::move(rows);
    return at;
}

void linkOnly(Plan &plan, const std::vector<Benchmark> &benchmarks)
{
    plan.allBenchmarks = false;
    plan.benchmarks.clear();
    for (const Benchmark &benchmark : benchmarks)
        plan.benchmarks.push_back(snapshot(benchmark));
}

PlanStore::PlanStore(const Project &project) : m_project(project)
{
}

fs::path PlanStore::folder(const Version &version) const
{
    return m_project.root() / ".ai-dashboard" / "plans" / version.toString();
}

fs::path PlanStore::textFile(const Plan &plan) const
{
    return folder(plan.version) / (plan.id + ".md");
}

fs::path PlanStore::detailsFile(const Plan &plan) const
{
    return folder(plan.version) / (plan.id + ".json");
}

void PlanStore::migrate(const BenchmarkFile &benchmarks) const
{
    const fs::path plans = m_project.root() / ".ai-dashboard" / "plans";
    std::error_code ec;
    if (!fs::is_directory(plans, ec))
        return;
    for (const fs::directory_entry &entry : fs::directory_iterator(plans, ec)) {
        const fs::path old = entry.path();
        if (!entry.is_regular_file(ec) || old.extension() != ".md")
            continue;
        const auto version = Version::parse(old.stem().string());
        if (!version || version->toString() != old.stem().string())
            continue;
        Plan plan;
        plan.version = *version;
        plan.text = readTextFile(old);
        plan.title = headingOf(plan.text);
        if (plan.title.empty())
            plan.title = "Plan";
        acceptChanges(plan, benchmarks.table(*version));
        plan.created = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::clock_cast<std::chrono::system_clock>(fs::last_write_time(old))
                               .time_since_epoch())
                           .count();
        save(plan);
        fs::remove(old);
    }
}

Plan PlanStore::read(const Version &version, const fs::path &text) const
{
    Plan plan;
    plan.version = version;
    plan.id = text.stem().string();
    plan.text = readTextFile(text);
    plan.title = headingOf(plan.text);
    if (plan.title.empty())
        plan.title = plan.id;
    const fs::path details = text.parent_path() / (plan.id + ".json");
    std::error_code ec;
    if (!fs::exists(details, ec)) // written by hand: for every benchmark
        return plan;
    try {
        fromJson(Json::parse(readTextFile(details)), plan);
    } catch (const std::exception &problem) { // includes the JSON library's errors
        plan.benchmarks.clear();
        plan.tests.clear();
        plan.error = plan.id + ".json could not be read. " + problem.what();
    }
    return plan;
}

std::vector<Plan> PlanStore::plans(const Version &version) const
{
    std::vector<Plan> result;
    std::error_code ec;
    for (const fs::directory_entry &entry : fs::directory_iterator(folder(version), ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ".md")
            result.push_back(read(version, entry.path()));
    }
    std::sort(result.begin(), result.end(),
              [](const Plan &a, const Plan &b) { return std::tie(a.created, a.id) < std::tie(b.created, b.id); });
    return result;
}

std::vector<Plan> PlanStore::plans() const
{
    std::vector<Version> versions;
    std::error_code ec;
    for (const fs::directory_entry &entry :
         fs::directory_iterator(m_project.root() / ".ai-dashboard" / "plans", ec)) {
        const std::string name = entry.path().filename().string();
        const auto version = Version::parse(name);
        if (entry.is_directory(ec) && version && version->toString() == name)
            versions.push_back(*version);
    }
    std::sort(versions.rbegin(), versions.rend());
    std::vector<Plan> result;
    for (const Version &version : versions) {
        for (Plan &plan : plans(version))
            result.push_back(std::move(plan));
    }
    return result;
}

std::optional<Plan> PlanStore::load(const Version &version, const std::string &id) const
{
    const fs::path text = folder(version) / (id + ".md");
    std::error_code ec;
    if (id.empty() || !fs::is_regular_file(text, ec))
        return std::nullopt;
    return read(version, text);
}

void PlanStore::save(Plan &plan) const
{
    m_project.requireFolder();
    if (plan.id.empty()) {
        const std::string base = slug(plan.title);
        std::error_code ec;
        plan.id = base;
        for (int n = 2; fs::exists(textFile(plan), ec) || fs::exists(detailsFile(plan), ec); ++n)
            plan.id = base + "-" + std::to_string(n);
    }
    if (plan.created == 0) {
        // Later than the others, so that the order holds even for quick saves.
        plan.created = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
        for (const Plan &other : plans(plan.version))
            plan.created = std::max(plan.created, other.created + 1);
    }
    writeTextFile(textFile(plan), plan.text);
    writeTextFile(detailsFile(plan), toJson(plan).dump(2) + "\n");
    plan.error.clear();
}

void PlanStore::remove(const Plan &plan) const
{
    std::error_code ec;
    fs::remove(textFile(plan), ec);
    if (ec)
        throw std::runtime_error("The plan could not be deleted. " + ec.message());
    fs::remove(detailsFile(plan), ec);
}

} // namespace core
