#include "check.h"
#include "core/AgentLog.h"
#include "core/Benchmarks.h"
#include "core/Diagrams.h"
#include "core/OpenApi.h"
#include "core/Schema.h"
#include "core/Plans.h"
#include "core/Project.h"
#include "core/Session.h"
#include "core/Settings.h"
#include "core/TextFile.h"

#include <windows.h>

#include <fstream>
#include <functional>
#include <stdexcept>

namespace fs = std::filesystem;
using core::Project;
using core::Version;

namespace {

const std::string kArabic = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7"; // "marhaba"

void writeBytes(const fs::path &file, const std::string &bytes)
{
    retried([&] {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << bytes;
        out.close();
        if (!out)
            throw std::runtime_error("could not write the test file");
    });
}

bool throws(const std::function<void()> &action)
{
    try {
        action();
    } catch (const std::runtime_error &) {
        return true;
    }
    return false;
}

void testVersions()
{
    CHECK(Version::parse("V-0.0.1") == (Version{0, 0, 1}));
    CHECK(Version::parse("v1.2.3") == (Version{1, 2, 3}));
    CHECK(Version::parse("1.0.10") == (Version{1, 0, 10}));
    for (const char *bad : {"", "V-", "1.2", "1.2.3.4", "1.-2.3", "1.2.x", "../1.0.0", "1.0.0 ", "99999999999.0.0"})
        CHECK(!Version::parse(bad));
    CHECK((Version{1, 0, 2}) < (Version{1, 0, 10}));
    CHECK((Version{0, 0, 2}).toString() == "V-0.0.2");
}

void testTextFiles(const fs::path &dir)
{
    const fs::path file = dir / "input.txt";
    writeBytes(file, "a\r\nb\rc\n");
    CHECK(core::readTextFile(file) == "a\nb\nc\n");
    writeBytes(file, "\xEF\xBB\xBF" + kArabic);
    CHECK(core::readTextFile(file) == kArabic);
    writeBytes(file, std::string("\xFF\xFE\x45\x06\x0D\x00\x0A\x00", 8));
    CHECK(core::readTextFile(file) == "\xD9\x85\n");
    writeBytes(file, std::string("\xFE\xFF\x06\x45", 4));
    CHECK(core::readTextFile(file) == "\xD9\x85");
    writeBytes(file, "");
    CHECK(core::readTextFile(file).empty());
    writeBytes(file, std::string("PK\0\1", 4));
    CHECK(throws([&] { core::readTextFile(file); }));
    writeBytes(file, std::string(5 * 1024 * 1024 + 1, 'x'));
    CHECK(throws([&] { core::readTextFile(file); }));
    CHECK(throws([&] { core::readTextFile(dir / "missing.txt"); }));
}

void testProject(const fs::path &dir)
{
    const fs::path root = dir / L"\x0645\x0634\x0631\x0648\x0639"; // Arabic folder name
    fs::create_directories(root);
    const Project project(root);

    CHECK(project.name() == root.filename().wstring());
    CHECK(Project(root / "").name() == project.name());
    CHECK(Project("H:\\").name() == L"H:\\");
    CHECK(project.isSameFolder(root / "." / ""));
    CHECK(!project.isSameFolder(dir));
    CHECK(!project.isSameFolder(dir / "missing"));

    // Looking at a project must not create anything in it.
    CHECK(project.versions().empty());
    CHECK(!project.versionControl());
    CHECK(project.loadInstructions({0, 0, 1}).empty());
    CHECK(fs::is_empty(root));

    // Plans, in their own folder, do not count as versions.
    core::writeTextFile(root / ".ai-dashboard" / "plans" / "V-0.0.3" / "plan.md", "# Plan");
    CHECK(project.versions().empty());

    project.saveInstructions({0, 0, 10}, "ten");
    project.saveInstructions({0, 0, 2}, "old");
    project.saveInstructions({0, 0, 2}, kArabic);
    CHECK(fs::exists(root / ".ai-dashboard" / "instructions" / "V-0.0.2.md"));
    CHECK(project.loadInstructions({0, 0, 2}) == kArabic);
    CHECK(project.loadInstructions({0, 0, 10}) == "ten");

    const fs::path folder = root / ".ai-dashboard" / "instructions";
    writeBytes(folder / "notes.md", "x");
    writeBytes(folder / "0.0.3.md", "x");
    writeBytes(folder / L"\x0645.md", "x");
    CHECK((project.versions() == std::vector<Version>{{0, 0, 2}, {0, 0, 10}}));

    // The project's own settings keep what they do not know about.
    core::writeTextFile(project.settingsFile(), R"({"other": 1})");
    CHECK(!project.versionControl());
    project.setVersionControl(true);
    CHECK(project.versionControl());
    CHECK(core::readTextFile(project.settingsFile()).find("\"other\": 1") != std::string::npos);
    project.setVersionControl(false);
    CHECK(!project.versionControl());
    core::writeTextFile(project.settingsFile(), "not json");
    CHECK(!project.versionControl());
    project.setVersionControl(true); // starts again
    CHECK(project.versionControl());

    // A failed save keeps the old text and leaves no temporary file behind.
    const fs::path saved = project.instructionsFile({0, 0, 2});
    SetFileAttributesW(saved.c_str(), FILE_ATTRIBUTE_READONLY);
    CHECK(throws([&] { project.saveInstructions({0, 0, 2}, "new"); }));
    SetFileAttributesW(saved.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK(project.loadInstructions({0, 0, 2}) == kArabic);
    CHECK(!fs::exists(saved.wstring() + L".tmp"));

    const Project gone(dir / "gone");
    CHECK(throws([&] { gone.saveInstructions({0, 0, 1}, "x"); }));
    CHECK(!fs::exists(gone.root()));
}

void testSession(const fs::path &dir)
{
    const fs::path file = dir / "settings" / "session.txt";
    CHECK(core::loadSession(file).folders.empty());

    const core::Session session{{dir / "one", dir / L"\x0645\x0634\x0631\x0648\x0639 two"}, 1};
    core::saveSession(file, session);
    CHECK(core::loadSession(file).folders == session.folders);
    CHECK(core::loadSession(file).active == 1);

    core::saveSession(file, {});
    CHECK(core::loadSession(file).folders.empty());

    writeBytes(file, "nonsense");
    CHECK(core::loadSession(file).folders.empty());
    writeBytes(file, "7\nC:\\a\n");
    CHECK(core::loadSession(file).active == 0);
}

void testChecks()
{
    using core::Check;
    core::Benchmark benchmark{"Login", {}};
    benchmark.set(Check::Merged, true);
    benchmark.set(Check::Reviewed, true);
    CHECK(!benchmark.reviewed && !benchmark.merged);
    for (const Check check : {Check::Done, Check::Reviewed, Check::Merged}) {
        CHECK(benchmark.canChange(check));
        benchmark.set(check, true);
        CHECK(benchmark.has(check));
    }
    core::BenchmarkTable table;
    CHECK(!table.allMet());
    table.benchmarks = {benchmark};
    CHECK(table.allMet());
    benchmark.set(Check::Done, false);
    CHECK(!benchmark.reviewed && !benchmark.merged);
    table.benchmarks.push_back(benchmark);
    CHECK(!table.allMet());
    CHECK(table.checksMade() == 3 && table.checksTotal() == 6);

    // Done waits for every metric to be met.
    core::Benchmark measured{"Shop", {{"Lists products"}, {"Takes payment", true}}};
    CHECK(!measured.metricsMet() && !measured.canChange(Check::Done));
    measured.set(Check::Done, true);
    CHECK(!measured.done);
    measured.setMet(0, true);
    CHECK(measured.metricsMet() && measured.canChange(Check::Done));
    measured.set(Check::Done, true);
    measured.set(Check::Reviewed, true);
    measured.set(Check::Merged, true);
    CHECK(measured.merged);
    // A metric that is no longer met clears every check.
    measured.setMet(1, false);
    CHECK(!measured.done && !measured.reviewed && !measured.merged);
    CHECK(!measured.metrics.at(1).met && measured.metrics.at(0).met);
    measured.setMet(5, true); // no such metric
    CHECK(measured.metrics.size() == 2);
}

core::BenchmarkTable withoutIds(core::BenchmarkTable table)
{
    for (core::Benchmark &benchmark : table.benchmarks)
        benchmark.id.clear();
    return table;
}

void testBenchmarkFile(const fs::path &dir)
{
    const fs::path root = dir / "benchmarks";
    fs::create_directories(root);
    const Project project(root);
    const fs::path path = project.benchmarksFile();

    core::BenchmarkFile file(project);
    CHECK(file.error().empty());
    CHECK(file.versions().empty());
    CHECK(fs::is_empty(root));

    const core::BenchmarkTable first{true, {{kArabic, {{"All \"tests\" pass", true}}, true, true, true}}};
    const core::BenchmarkTable second{false, {{"b", {}, true, false, false}, {"c", {{"m", true}, {"n"}}}}};
    file.save({0, 0, 2}, second);
    file.save({0, 0, 1}, first);
    const core::BenchmarkFile reread(project);
    CHECK((reread.versions() == std::vector<Version>{{0, 0, 1}, {0, 0, 2}}));
    CHECK(withoutIds(reread.table({0, 0, 1})) == first);
    CHECK(withoutIds(reread.table({0, 0, 2})) == second);
    // Saving gives each benchmark an id, unique in the file, that stays.
    {
        const auto a = reread.table({0, 0, 1}).benchmarks;
        const auto b = reread.table({0, 0, 2}).benchmarks;
        CHECK(a.at(0).id.starts_with("b-") && a.at(0).id.size() == 10);
        CHECK(a.at(0).id != b.at(0).id && b.at(0).id != b.at(1).id);
        auto moved = reread.table({0, 0, 2});
        std::swap(moved.benchmarks.at(0), moved.benchmarks.at(1));
        moved.benchmarks.at(0).title = "c edited";
        moved.benchmarks.push_back({"new", {}});
        file.save({0, 0, 2}, moved);
        const auto after = core::BenchmarkFile(project).table({0, 0, 2}).benchmarks;
        CHECK(after.at(0).id == b.at(1).id && after.at(1).id == b.at(0).id);
        CHECK(!after.at(2).id.empty() && after.at(2).id != a.at(0).id && after.at(2).id != b.at(0).id);
        file.save({0, 0, 2}, second);
    }
    CHECK(core::readTextFile(path).find("\"currentVersion\": \"V-0.0.2\"") != std::string::npos);

    // Changes by another program are noticed, never overwritten.
    const std::string edited = R"({"note": "keep me", "versions": {
        "V-0.0.1": {"done": true, "extra": 5, "benchmarks": [{"title": "x", "merged": true}]}}})";
    writeBytes(path, edited);
    bool changed = false;
    try {
        file.save({0, 0, 1}, first);
    } catch (const core::ChangedOnDisk &) {
        changed = true;
    }
    CHECK(changed);
    CHECK(core::readTextFile(path) == edited);
    CHECK(file.refresh());
    CHECK(!file.refresh());
    // Out-of-order checks, and "done" without every check, are not accepted.
    CHECK(!file.table({0, 0, 1}).done);
    CHECK(!file.table({0, 0, 1}).benchmarks.at(0).merged);
    // Fields this app does not know survive a save.
    file.save({0, 0, 1}, first);
    CHECK(core::readTextFile(path).find("keep me") != std::string::npos);
    CHECK(core::readTextFile(path).find("\"extra\": 5") != std::string::npos);

    // Version 1.0.2 kept one metric as text; it becomes one metric, not met.
    // Metrics may also be plain text. Done needs every metric to be met.
    writeBytes(path, R"({"versions": {"V-0.0.1": {"benchmarks": [
        {"title": "old", "metric": "It works", "done": true},
        {"title": "new", "metrics": ["Plain", {"text": "Met", "met": true}], "done": true},
        {"title": "met", "metrics": [{"text": "Yes", "met": true}], "done": true}]}}})");
    CHECK(file.refresh());
    {
        const auto rows = file.table({0, 0, 1}).benchmarks;
        CHECK(rows.size() == 3);
        const auto &old = rows.at(0).metrics;
        CHECK(old.size() == 1 && old.at(0).text == "It works" && !old.at(0).met && !rows.at(0).done);
        const auto &mixed = rows.at(1).metrics;
        CHECK(mixed.size() == 2 && mixed.at(0).text == "Plain" && !mixed.at(0).met);
        CHECK(mixed.at(1).text == "Met" && mixed.at(1).met && !rows.at(1).done);
        CHECK(rows.at(2).done);
    }
    file.save({0, 0, 1}, first);
    CHECK(core::readTextFile(path).find("\"metric\":") == std::string::npos);
    CHECK(core::readTextFile(path).find("\"metrics\": [") != std::string::npos);
    writeBytes(path, edited);
    CHECK(file.refresh());

    // A damaged file is reported and left alone, and can be repaired.
    const char *const damaged[] = {"", "{", "[]", R"({"versions": []})", R"({"versions": {"one": {}}})",
                            R"({"versions": {"V-0.0.1": {"benchmarks": [{}]}}})",
                            R"({"versions": {"V-0.0.1": {"benchmarks": [{"title": "x", "done": "yes"}]}}})",
                            R"({"versions": {"V-0.0.1": 5}})",
                            R"({"versions": {"V-0.0.1": {"benchmarks": [{"title": "x", "metrics": "m"}]}}})",
                            R"({"versions": {"V-0.0.1": {"benchmarks": [{"title": "x", "metrics": [{"met": true}]}]}}})",
                            R"({"versions": {"V-0.0.1": {"benchmarks": [{"title": "x", "metrics": [5]}]}}})"};
    for (const char *bad : damaged) {
        writeBytes(path, bad);
        CHECK(file.refresh());
        CHECK(!file.error().empty());
        CHECK(throws([&] { file.save({0, 0, 1}, first); }));
        CHECK(core::readTextFile(path) == bad);
    }
    writeBytes(path, edited);
    CHECK(file.refresh());
    CHECK(file.error().empty());

    // Benchmarks from earlier versions, or written by hand, get ids when read,
    // the same ones each time, written back to the file. A copied id is replaced.
    const std::string noIds = R"({"versions": {"V-0.0.1": {"benchmarks": [
        {"title": "one"}, {"title": "two", "id": "b-mine"}, {"title": "copy", "id": "b-mine"}]}}})";
    writeBytes(path, noIds);
    CHECK(file.refresh());
    const auto rows = file.table({0, 0, 1}).benchmarks;
    CHECK(!rows.at(0).id.empty() && rows.at(1).id == "b-mine");
    CHECK(!rows.at(2).id.empty() && rows.at(2).id != "b-mine" && rows.at(2).id != rows.at(0).id);
    const std::string written = core::readTextFile(path);
    CHECK(written.find("\"id\": \"" + rows.at(0).id + "\"") != std::string::npos);
    CHECK(written.find("\"id\": \"" + rows.at(2).id + "\"") != std::string::npos);
    CHECK(!file.refresh());
    writeBytes(path, noIds);
    CHECK(core::BenchmarkFile(project).table({0, 0, 1}).benchmarks == rows);
}

void testReplacingPlanBenchmarks()
{
    // Plan A has x1, x2, x3; plan B shares x3.
    core::BenchmarkTable table{false, {{"x1", {{"one", true}}, true}, {"y", {{"other"}}}, {"x2", {{"two"}, {"2b"}}},
                                       {"x3", {{"three"}}}}};
    for (std::size_t i = 0; i < table.benchmarks.size(); ++i)
        table.benchmarks[i].id = "b-" + std::to_string(i);
    core::Plan a{{1, 0, 0}, "a", "A", false, {}, {}, 0, "", ""};
    core::linkOnly(a, {table.benchmarks.at(0), table.benchmarks.at(2), table.benchmarks.at(3)});
    core::Plan b{{1, 0, 0}, "b", "B", false, {core::snapshot(table.benchmarks.at(3))}, {}, 0, "", ""};

    // Nothing missing.
    CHECK(core::missingOf(a, table).empty());
    // x2 deleted: put back as the plan saved it, with its id, not met.
    auto deleted = table;
    deleted.benchmarks.erase(deleted.benchmarks.begin() + 2);
    const auto missing = core::missingOf(a, deleted);
    CHECK(missing.size() == 1 && missing.at(0).id == "b-2" && missing.at(0).title == "x2");
    CHECK(missing.at(0).metrics.size() == 2 && missing.at(0).metrics.at(1).text == "2b" && !missing.at(0).metrics.at(0).met);
    deleted.benchmarks.insert(deleted.benchmarks.end(), missing.begin(), missing.end());
    CHECK(core::checkPlan(a, deleted).upToDate());

    // Replacing: x1 and x2 go, x3 stays for B; y is not A's.
    const auto replacement = core::replacementOf(a, table, {a, b});
    CHECK(replacement.removed.size() == 2 && replacement.removed.at(0).title == "x1" &&
          replacement.removed.at(1).title == "x2");
    CHECK(replacement.kept.size() == 1 && replacement.kept.at(0).title == "x3");
    auto replaced = table;
    const std::vector<core::Benchmark> added = {{"n1", {{"new"}}}, {"n2", {}}};
    CHECK(core::replaceBenchmarks(replaced, replacement.removed, added) == 0); // where x1 was
    CHECK(replaced.benchmarks.size() == 4 && replaced.benchmarks.at(0).title == "n1" &&
          replaced.benchmarks.at(1).title == "n2" && replaced.benchmarks.at(2).title == "y" &&
          replaced.benchmarks.at(3).title == "x3" && replaced.benchmarks.at(3).id == "b-3");
    replaced.benchmarks.at(0).id = "b-n1";
    replaced.benchmarks.at(1).id = "b-n2";
    core::linkOnly(a, {replaced.benchmarks.at(0), replaced.benchmarks.at(1)});
    CHECK(core::checkPlan(a, replaced).upToDate() && core::benchmarksOf(a, replaced).size() == 2);
    CHECK(core::checkPlan(b, replaced).upToDate()); // B's link is untouched
    // Nothing to remove: added at the end.
    auto empty = table;
    CHECK(core::replaceBenchmarks(empty, {}, added) == 4 && empty.benchmarks.size() == 6);

    // A plan for every benchmark replaces every one not linked elsewhere.
    core::Plan all{{1, 0, 0}, "all", "All", true, {}, {}, 0, "", ""};
    core::acceptChanges(all, table);
    const auto everything = core::replacementOf(all, table, {all, b});
    CHECK(everything.removed.size() == 3 && everything.kept.size() == 1);
    core::linkOnly(all, {table.benchmarks.at(1)});
    CHECK(!all.allBenchmarks && all.benchmarks.size() == 1);
}

void testPlans(const fs::path &dir)
{
    const fs::path root = dir / "plans";
    fs::create_directories(root);
    const Project project(root);
    core::BenchmarkFile file(project);
    file.save({1, 0, 0}, {false, {{"Shop", {{"Lists products"}, {"Takes payment"}}}, {"Sign in", {{"Works"}}}}});
    const core::BenchmarkTable table = file.table({1, 0, 0});
    const core::PlanStore store(project);

    // Looking does not create anything.
    CHECK(store.plans().empty() && store.plans({1, 0, 0}).empty() && !store.load({1, 0, 0}, "x"));
    CHECK(!fs::exists(root / ".ai-dashboard" / "plans"));

    // Several plans per version, each with the benchmarks it was written for.
    core::Plan all{{1, 0, 0}, "", "Shop & sign-in", true, {}, {}, 0, "# Plan\n" + std::string(kArabic), ""};
    core::acceptChanges(all, table);
    CHECK(all.benchmarks.size() == 2 && all.benchmarks.at(0).id == table.benchmarks.at(0).id);
    CHECK((all.benchmarks.at(0).metrics == std::vector<std::string>{"Lists products", "Takes payment"}));
    store.save(all);
    CHECK(all.id == "shop-sign-in" && all.created > 0);
    CHECK(fs::exists(root / ".ai-dashboard" / "plans" / "V-1.0.0" / "shop-sign-in.md"));
    CHECK(core::readTextFile(store.textFile(all)) == all.text); // agents read it as it is
    core::Plan some{{1, 0, 0}, "", kArabic, false, {core::snapshot(table.benchmarks.at(1))}, {}, 0, "# Sign in", ""};
    some.tests = {{"tests/sign_in_test.py", "python -m pytest tests/sign_in_test.py",
                   {{table.benchmarks.at(1).id, "Works"}}}};
    store.save(some);
    CHECK(some.id == "plan");
    core::Plan same = some;
    same.id.clear();
    store.save(same);
    CHECK(same.id == "plan-2");
    core::Plan older{{0, 9, 0}, "", "Old", true, {}, {}, 0, "# Old", ""};
    store.save(older);

    const auto plans = store.plans();
    CHECK(plans.size() == 4);
    CHECK(plans.at(0) == all && plans.at(1) == some && plans.at(2) == same && plans.at(3) == older);
    CHECK(store.plans({0, 9, 0}).size() == 1);
    CHECK(store.load({1, 0, 0}, "plan") == some);

    // Changes to the benchmarks are found by id, without an agent.
    CHECK(core::checkPlan(all, table).upToDate());
    CHECK(core::checkPlan(all, table).summary() == "Up to date");
    auto changed = table;
    changed.benchmarks.at(0).metrics.at(1).text = "Takes card payment";
    changed.benchmarks.at(0).done = false; // checks are not edits
    changed.benchmarks.at(1).metrics.at(0).met = true;
    std::swap(changed.benchmarks.at(0), changed.benchmarks.at(1)); // nor is moving
    CHECK(core::checkPlan(some, changed).upToDate());
    auto check = core::checkPlan(all, changed);
    CHECK(!check.upToDate() && check.summary() == "1 benchmark edited");
    CHECK(check.links.at(0).state == core::LinkState::Edited);
    CHECK(check.links.at(0).current->metrics.at(1).text == "Takes card payment");
    CHECK(check.links.at(1).state == core::LinkState::Same);
    CHECK((core::changesOf(check.links.at(0).planned, *check.links.at(0).current) ==
           std::vector<std::string>{"Metric removed: Takes payment", "Metric added: Takes card payment"}));
    {
        core::Benchmark renamed = table.benchmarks.at(0);
        renamed.title = "Store";
        std::swap(renamed.metrics.at(0), renamed.metrics.at(1));
        CHECK((core::changesOf(core::snapshot(table.benchmarks.at(0)), renamed) ==
               std::vector<std::string>{"Title was: Shop"}));
        renamed.title = "Shop";
        CHECK((core::changesOf(core::snapshot(table.benchmarks.at(0)), renamed) ==
               std::vector<std::string>{"Metrics reordered"}));
        CHECK(core::changesOf(core::snapshot(table.benchmarks.at(0)), table.benchmarks.at(0)).empty());
    }
    changed.benchmarks.erase(changed.benchmarks.begin()); // Sign in
    changed.benchmarks.push_back({"New one", {}});
    changed.benchmarks.back().id = "b-new";
    check = core::checkPlan(all, changed);
    CHECK(check.summary() == "1 benchmark edited, 1 missing, 1 new");
    CHECK(check.links.at(1).state == core::LinkState::Missing && !check.links.at(1).current);
    CHECK(check.added.size() == 1 && check.added.at(0).title == "New one");
    CHECK(core::benchmarksOf(all, changed).size() == 2);
    CHECK(core::benchmarksOf(some, table).size() == 1 && core::benchmarksOf(some, table).at(0).title == "Sign in");
    CHECK(core::benchmarksOf(some, changed).empty());
    // A plan for some benchmarks does not count new ones.
    check = core::checkPlan(some, changed);
    CHECK(check.summary() == "1 benchmark missing" && check.added.empty());

    // Accepting the changes makes the plan current again.
    core::acceptChanges(all, changed);
    CHECK(core::checkPlan(all, changed).upToDate() && all.benchmarks.size() == 2);
    core::acceptChanges(some, changed);
    CHECK(some.benchmarks.empty());
    store.save(all);
    CHECK(store.load({1, 0, 0}, all.id) == all);

    // Deleting removes both files.
    store.remove(same);
    CHECK(!fs::exists(store.textFile(same)) && !fs::exists(store.detailsFile(same)));
    CHECK(store.plans({1, 0, 0}).size() == 2);

    // A plan written by hand is for every benchmark; damaged details are reported.
    const fs::path folder = root / ".ai-dashboard" / "plans" / "V-1.0.0";
    writeBytes(folder / "by-hand.md", "# Mine\r\n\r\nSteps.");
    const auto byHand = store.load({1, 0, 0}, "by-hand");
    CHECK(byHand && byHand->title == "Mine" && byHand->allBenchmarks && byHand->error.empty());
    CHECK(core::checkPlan(*byHand, table).summary() == "2 new benchmarks");
    writeBytes(folder / "by-hand.json", "{");
    CHECK(!store.load({1, 0, 0}, "by-hand")->error.empty());
    writeBytes(folder / "by-hand.json", R"({"benchmarks": [{"title": "no id"}]})");
    CHECK(!store.load({1, 0, 0}, "by-hand")->error.empty());

    // Plans saved by version 1.0.4 and earlier, one per version, are moved into
    // the version's folder, for the benchmarks the version has then.
    writeBytes(root / ".ai-dashboard" / "plans" / "V-1.0.0.md", "# The old plan\n");
    writeBytes(root / ".ai-dashboard" / "plans" / "notes.md", "not a plan");
    store.migrate(file);
    CHECK(!fs::exists(root / ".ai-dashboard" / "plans" / "V-1.0.0.md"));
    CHECK(fs::exists(root / ".ai-dashboard" / "plans" / "notes.md"));
    const auto migrated = store.load({1, 0, 0}, "the-old-plan");
    CHECK(migrated && migrated->text == "# The old plan\n" && migrated->allBenchmarks);
    CHECK(migrated->created > 0 && core::checkPlan(*migrated, table).upToDate());
}

} // namespace

void testSettings(const fs::path &dir)
{
    const fs::path folder = dir / "settings";
    fs::create_directories(folder);
    const fs::path file = folder / "settings.json";

    // Nothing saved yet: the defaults, or the agent that version 1.0.1 kept.
    CHECK(core::SettingsFile(file).get().agent.empty());
    CHECK(!core::SettingsFile(file).get().logOpen);
    writeBytes(folder / "agent.txt", "antigravity\n");
    CHECK(core::SettingsFile(file).get().agent == "antigravity");

    core::SettingsFile settings(file);
    CHECK(settings.change([](core::Settings &s) {
        s.models["claude-code"] = "opus";
        s.models["antigravity"] = "gemini \xD9\x85";
        s.models["empty"] = "";
        s.logOpen = true;
    }));
    const core::Settings loaded = core::SettingsFile(file).get();
    CHECK(loaded.agent == "antigravity");
    CHECK(loaded.models.size() == 2 && loaded.models.at("claude-code") == "opus");
    CHECK(loaded.models.at("antigravity") == "gemini \xD9\x85");
    CHECK(loaded.logOpen);

    // A saved file wins over agent.txt; a damaged one gives the defaults.
    writeBytes(folder / "agent.txt", "claude-code\n");
    CHECK(core::SettingsFile(file).get().agent == "antigravity");
    writeBytes(file, "{not json");
    CHECK(core::SettingsFile(file).get().models.empty());
}

void testAgentLog()
{
    core::AgentLog log;
    int calls = 0;
    log.setListener([&] { ++calls; });
    log.write(core::LogKind::Info, "first");
    log.write(core::LogKind::Raw, "second");
    CHECK(calls == 2);
    CHECK(log.entries().size() == 2 && log.entries().at(1).text == "second");
    log.clear();
    CHECK(calls == 3 && log.entries().empty());
    log.setListener(nullptr);
    for (std::size_t i = 0; i <= core::AgentLog::kMaxEntries; ++i)
        log.write(core::LogKind::Raw, std::to_string(i));
    CHECK(calls == 3);
    // The oldest are dropped, so that a long run cannot use up the memory.
    CHECK(log.entries().size() <= core::AgentLog::kMaxEntries);
    CHECK(log.entries().back().text == std::to_string(core::AgentLog::kMaxEntries));
}

void testSchema()
{
    using Kind = core::SchemaChange::Kind;
    const std::string text = R"({"database":"SQLite","tables":[
        {"name":"authors","columns":[{"name":"id","type":"INTEGER","primaryKey":true}]},
        {"name":"books","columns":[{"name":"id","type":"INTEGER","primaryKey":true,"nullable":false},
            {"name":"title","type":"TEXT","nullable":false,"unique":true,"default":""},
            {"name":"price","type":"INTEGER","default":0},
            {"name":"author_id","type":"INTEGER","references":{"table":"authors","column":"id"}},
            {"name":"shelf","references":{"table":"shelves","column":"id"}}]}]})";
    const core::DbSchema schema = core::parseSchema(text);
    CHECK(schema.database == "SQLite" && schema.tables.size() == 2 && schema.tables.at(1).columns.size() == 5);
    const core::Column &id = schema.tables.at(0).columns.at(0);
    CHECK(id.primaryKey && !id.nullable && id.type == "INTEGER"); // a primary key is not null by default
    const auto &books = schema.tables.at(1).columns;
    CHECK(books.at(1).unique && !books.at(1).nullable && books.at(2).defaultValue == "0" && books.at(2).nullable);
    CHECK(books.at(3).references == (core::ColumnRef{"authors", "id"}));
    CHECK(core::describe(books.at(3)) == "INTEGER, references authors.id");
    CHECK(core::describe(books.at(0)) == "INTEGER, primary key, not null");
    // Written and read again, unchanged, with its keys in order.
    const std::string written = core::schemaText(schema);
    CHECK(core::parseSchema(written) == schema);
    CHECK(written.find("\"database\"") < written.find("\"tables\"") && written.find("\"name\"") < written.find("\"type\""));
    CHECK((core::schemaProblems(schema) ==
           std::vector<std::string>{"Column books.shelf references the table shelves, which is not in the schema."}));

    for (const char *bad : {"", "[]", R"({"tables":3})", R"({"tables":[{"columns":[]}]})",
                            R"({"tables":[{"name":"a"},{"name":"a"}]})",
                            R"({"tables":[{"name":"a","columns":[{"name":"x"},{"name":"x"}]}]})",
                            R"({"tables":[{"name":"a","columns":[{"name":"x","nullable":"no"}]}]})",
                            R"({"tables":[{"name":"a","columns":[{"name":"x","references":{"column":"y"}}]}]})"})
        CHECK(throws([&] { core::parseSchema(bad); }));
    CHECK(core::parseSchema(R"({"tables":[]})").tables.empty());

    // What changed.
    core::DbSchema after = schema;
    after.tables.erase(after.tables.begin());                     // authors removed
    after.tables.push_back({"orders", {{"id", "INTEGER", true}}}); // orders added
    auto &columns = after.tables.at(0).columns;
    columns.at(2).type = "REAL";
    columns.at(2).defaultValue.clear();
    columns.at(1).unique = false;
    columns.erase(columns.begin() + 3); // author_id
    columns.push_back({"isbn", "TEXT"});
    const auto changes = core::schemaChanges(schema, after);
    CHECK(changes.size() == 6);
    CHECK(changes.at(0) == (core::SchemaChange{Kind::TableRemoved, "authors"}));
    CHECK(changes.at(1) == (core::SchemaChange{Kind::ColumnRemoved, "books", "author_id"}));
    CHECK(core::describe(changes.at(2)) == "Column books.title: no longer unique");
    CHECK(core::describe(changes.at(3)) == "Column books.price: type INTEGER to REAL, default 0 to none");
    CHECK(core::describe(changes.at(4)) == "Column books.isbn added");
    CHECK(core::describe(changes.at(5)) == "Table orders added");
    CHECK(core::schemaChanges(schema, schema).empty());
}

void testOpenApi()
{
    using Kind = core::EndpointChange::Kind;
    const std::string text = R"({"openapi":"3.1.0","info":{"title":"Shop","version":"1.0.0"},"paths":{
        "/books":{"get":{"summary":"List the books"},"post":{"description":"Add a book\nwith its price"},
                  "parameters":[]},
        "/books/{id}":{"delete":{"operationId":"remove"}}}})";
    const core::OpenApiDoc doc = core::parseOpenApi(text);
    CHECK(doc.openapi == "3.1.0" && doc.title == "Shop" && doc.version == "1.0.0");
    CHECK(doc.endpoints.size() == 3);
    CHECK(doc.endpoints.at(0).method == "GET" && doc.endpoints.at(0).path == "/books" &&
          doc.endpoints.at(0).summary == "List the books");
    CHECK(doc.endpoints.at(1).method == "POST" && doc.endpoints.at(1).summary == "Add a book");
    CHECK(doc.endpoints.at(2).method == "DELETE" && doc.endpoints.at(2).path == "/books/{id}");
    // Formatted with the keys in their order.
    const std::string formatted = core::formattedJson(text);
    CHECK(formatted.find("\"openapi\"") < formatted.find("\"info\"") && formatted.find("\n  \"info\"") != std::string::npos);

    for (const char *bad : {"", "{}", R"({"openapi":"2.0","info":{"title":"a","version":"1"},"paths":{}})",
                            R"({"openapi":"3.0.3","paths":{}})", R"({"openapi":"3.0.3","info":{"title":"a"},"paths":{}})",
                            R"({"openapi":"3.0.3","info":{"title":"a","version":"1"}})",
                            R"({"openapi":"3.0.3","info":{"title":"a","version":"1"},"paths":{"books":{}}})",
                            R"({"openapi":"3.0.3","info":{"title":"a","version":"1"},"paths":{"/b":{"get":1}}})"})
        CHECK(throws([&] { core::parseOpenApi(bad); }));
    CHECK(core::parseOpenApi(R"({"openapi":"3.1.0","info":{"title":"a","version":"1"},"webhooks":{}})").endpoints.empty());

    const core::OpenApiDoc after = core::parseOpenApi(R"({"openapi":"3.1.0","info":{"title":"Shop","version":"1.1.0"},
        "paths":{"/books":{"get":{"summary":"List the books"},"post":{"summary":"Add a book"}},
                 "/orders":{"post":{"summary":"Order"}}}})");
    const auto changes = core::endpointChanges(doc, after);
    CHECK(changes.size() == 3);
    CHECK(changes.at(0) == (core::EndpointChange{Kind::Removed, "DELETE", "/books/{id}"}));
    CHECK(core::describe(changes.at(1)) == "POST /books changed");
    CHECK(core::describe(changes.at(2)) == "POST /orders added");
}

bool overlaps(const core::DrawnBox &a, const core::DrawnBox &b)
{
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

bool inside(const core::DrawnBox &box, double x, double y, double width, double height)
{
    return box.x >= x && box.y >= y && box.x + box.width <= x + width && box.y + box.height <= y + height;
}

// True if no line passes through a box, other than at its own two ends'
// borders, and no two labels meet.
bool tidy(const core::Drawing &drawing)
{
    for (const core::DrawnLine &line : drawing.lines)
        for (std::size_t i = 1; i < line.points.size(); ++i) {
            const core::Point a = line.points[i - 1], b = line.points[i];
            for (int step = 0; step <= 100; ++step) {
                const double x = a.x + (b.x - a.x) * step / 100, y = a.y + (b.y - a.y) * step / 100;
                for (const core::DrawnBox &box : drawing.boxes)
                    if (x > box.x + 1 && x < box.x + box.width - 1 && y > box.y + 1 && y < box.y + box.height - 1)
                        return false;
            }
        }
    for (std::size_t i = 0; i < drawing.lines.size(); ++i)
        for (std::size_t j = i + 1; j < drawing.lines.size(); ++j) {
            const core::DrawnLine &a = drawing.lines[i], &b = drawing.lines[j];
            if (a.label.empty() || b.label.empty())
                continue;
            const double aw = 8.0 * a.label.size() + 8, bw = 8.0 * b.label.size() + 8;
            if (std::abs(a.labelAt.x - b.labelAt.x) < (aw + bw) / 2 && std::abs(a.labelAt.y - b.labelAt.y) < 18)
                return false;
        }
    return true;
}

// Every character 8 pixels wide, bold ones 9, and 16 high.
core::Size measured(const std::string &text, bool bold)
{
    return {static_cast<double>(text.size()) * (bold ? 9 : 8), 16};
}

void testDiagrams()
{
    const core::DbSchema schema = core::parseSchema(R"j({"database":"SQLite","tables":[
        {"name":"books","columns":[{"name":"id","type":"INTEGER","primaryKey":true},
            {"name":"author_id","type":"INTEGER","nullable":false,"references":{"table":"authors","column":"id"}},
            {"name":"isbn","type":"VARCHAR(13, 0)","unique":true}]},
        {"name":"authors","columns":[{"name":"id","type":"INTEGER","primaryKey":true},
            {"name":"mentor_id","type":"INTEGER","references":{"table":"authors","column":"id"}}]},
        {"name":"order items","columns":[{"name":"book_id","type":"INTEGER","unique":true,
            "references":{"table":"books","column":"id"}},{"name":"x","references":{"table":"gone","column":"id"}}]}]})j");
    CHECK(core::erdMermaid(schema) == "erDiagram\n"
                                      "    books {\n"
                                      "        INTEGER id PK\n"
                                      "        INTEGER author_id FK\n"
                                      "        VARCHAR(13__0) isbn UK\n"
                                      "    }\n"
                                      "    authors {\n"
                                      "        INTEGER id PK\n"
                                      "        INTEGER mentor_id FK\n"
                                      "    }\n"
                                      "    order_items {\n"
                                      "        INTEGER book_id FK, UK\n"
                                      "        unknown x FK\n"
                                      "    }\n"
                                      "    authors ||--o{ books : \"author_id\"\n"
                                      "    authors |o--o{ authors : \"mentor_id\"\n"
                                      "    books |o--o| order_items : \"book_id\"\n");
    CHECK(core::mermaidMarkdown("Shop ERD", "erDiagram\n") == "# Shop ERD\n\n```mermaid\nerDiagram\n```\n");

    // Laid out: authors, then books, then order items, left to right.
    const core::Drawing erd = core::erdDrawing(schema, "Shop", measured);
    CHECK(erd.boxes.size() == 3 && erd.lines.size() == 3 && erd.title == "Shop" && erd.titleHeight > 0);
    CHECK(erd.boxes.at(1).x < erd.boxes.at(0).x && erd.boxes.at(0).x < erd.boxes.at(2).x);
    CHECK(erd.boxes.at(0).lines.at(2) == "isbn  VARCHAR(13, 0) UK" && erd.boxes.at(0).title == "books");
    for (std::size_t i = 0; i < erd.boxes.size(); ++i) {
        CHECK(inside(erd.boxes[i], 0, erd.titleHeight, erd.width, erd.height));
        for (std::size_t j = i + 1; j < erd.boxes.size(); ++j)
            CHECK(!overlaps(erd.boxes[i], erd.boxes[j]));
    }
    // author_id: from authors.id's row to books.author_id's row.
    const core::DrawnLine &line = erd.lines.at(0);
    CHECK(line.label == "author_id" && line.start == core::DrawnLine::End::One && line.end == core::DrawnLine::End::Many);
    const core::DrawnBox &authors = erd.boxes.at(1), &books = erd.boxes.at(0);
    CHECK(line.points.front().x == authors.x + authors.width && line.points.back().x == books.x);
    CHECK(line.points.front().y == authors.y + authors.lineHeight * 1.5);
    CHECK(line.points.back().y == books.y + books.lineHeight * 2.5);
    // mentor_id: a loop on the right of authors, inside the drawing.
    CHECK(erd.lines.at(1).points.at(1).x > authors.x + authors.width && erd.lines.at(1).points.at(1).x < erd.width);
    CHECK(tidy(erd));

    // A table goes next to the tables that reference it, and lines that share
    // a gap each have a lane of their own.
    const core::DbSchema shop = core::parseSchema(R"j({"database":"SQLite","tables":[
        {"name":"authors","columns":[{"name":"id","type":"INTEGER","primaryKey":true}]},
        {"name":"books","columns":[{"name":"id","type":"INTEGER","primaryKey":true},
            {"name":"author_id","type":"INTEGER","references":{"table":"authors","column":"id"}}]},
        {"name":"customers","columns":[{"name":"id","type":"INTEGER","primaryKey":true}]},
        {"name":"orders","columns":[{"name":"id","type":"INTEGER","primaryKey":true},
            {"name":"customer_id","type":"INTEGER","references":{"table":"customers","column":"id"}},
            {"name":"book_id","type":"INTEGER","references":{"table":"books","column":"id"}}]},
        {"name":"reviews","columns":[{"name":"author_id","type":"INTEGER","references":{"table":"authors","column":"id"}},
            {"name":"order_id","type":"INTEGER","references":{"table":"orders","column":"id"}}]}]})j");
    const core::Drawing shopErd = core::erdDrawing(shop, "Shop", measured);
    CHECK(shopErd.boxes.at(2).x == shopErd.boxes.at(1).x); // customers in the column before orders, with books
    CHECK(shopErd.lines.size() == 5 && tidy(shopErd));
    // reviews.author_id crosses two columns, so it goes around under them.
    const core::DrawnLine &around = shopErd.lines.at(3);
    CHECK(around.label == "author_id" && around.points.size() == 6);
    CHECK(around.points.at(2).y > shopErd.boxes.at(1).y + shopErd.boxes.at(1).height);
    CHECK(around.points.at(2).y < shopErd.height);
    for (std::size_t i = 0; i < shopErd.boxes.size(); ++i)
        CHECK(inside(shopErd.boxes[i], 0, shopErd.titleHeight, shopErd.width, shopErd.height));

    // The architecture: edges to nodes that are not there are left out.
    const core::Architecture architecture = core::parseArchitecture(R"({"nodes":[
        {"id":"browser","label":"Browser","kind":"client","group":"external","technology":""},
        {"id":"web","label":"Web \"app\"","kind":"frontend","group":"frontend","technology":"React 18"},
        {"id":"api","label":"API","kind":"service","group":"backend","technology":"Flask"},
        {"id":"worker","label":"Worker","kind":"service","group":"backend","technology":""},
        {"id":"db","label":"","kind":"database","group":"backend","technology":"SQLite"},
        {"id":"mail","label":"Mail","kind":"external","group":"somewhere","technology":""},
        {"id":"api","label":"Twice","kind":"service","group":"backend","technology":""}],
        "edges":[{"from":"browser","to":"web","label":"HTTPS"},{"from":"web","to":"api","label":"REST /api"},
        {"from":"api","to":"db","label":"SQL"},{"from":"api","to":"worker","label":""},
        {"from":"worker","to":"db","label":"SQL"},{"from":"worker","to":"mail","label":"SMTP"},
        {"from":"api","to":"nowhere","label":""}]})");
    CHECK(architecture.nodes.size() == 6 && architecture.edges.size() == 6);
    CHECK(architecture.nodes.at(4).label == "db" && architecture.nodes.at(5).group == "external");
    CHECK(core::parseArchitecture(core::architectureText(architecture)) == architecture);
    CHECK(throws([] { core::parseArchitecture("{}"); }));
    const std::string flow = core::architectureMermaid(architecture);
    CHECK(flow.starts_with("flowchart LR\n    subgraph frontend[\"Frontend\"]\n"));
    CHECK(flow.find("n_web[\"Web #quot;app#quot;<br/><small>React 18</small>\"]") != std::string::npos);
    CHECK(flow.find("n_db[(\"db<br/><small>SQLite</small>\")]") != std::string::npos);
    CHECK(flow.find("n_browser([\"Browser\"])") != std::string::npos && flow.find("n_mail{{\"Mail\"}}") != std::string::npos);
    CHECK(flow.find("    n_web -->|\"REST /api\"| n_api\n") != std::string::npos);
    CHECK(flow.find("    n_api --> n_worker\n") != std::string::npos);

    const core::Drawing drawing = core::architectureDrawing(architecture, "Shop", measured);
    CHECK(drawing.boxes.size() == 6 && drawing.lines.size() == 6);
    CHECK(drawing.groups.size() == 4 && drawing.groups.at(0).title == "Users" && drawing.groups.at(3).title == "External");
    const std::vector<std::size_t> groupOf{0, 1, 2, 2, 2, 3};
    for (std::size_t i = 0; i < drawing.boxes.size(); ++i) {
        const core::DrawnGroup &group = drawing.groups.at(groupOf[i]);
        CHECK(inside(drawing.boxes[i], group.x, group.y, group.width, group.height));
        for (std::size_t j = i + 1; j < drawing.boxes.size(); ++j)
            CHECK(!overlaps(drawing.boxes[i], drawing.boxes[j]));
    }
    for (std::size_t i = 0; i + 1 < drawing.groups.size(); ++i)
        CHECK(drawing.groups[i].x + drawing.groups[i].width < drawing.groups[i + 1].x);
    // In the backend, the database is to the right of the API and the worker that use it.
    CHECK(drawing.boxes.at(2).x < drawing.boxes.at(3).x && drawing.boxes.at(3).x < drawing.boxes.at(4).x);
    // Lines start and end on the boxes' borders.
    const core::DrawnLine &rest = drawing.lines.at(1);
    CHECK(rest.points.size() == 2 && rest.end == core::DrawnLine::End::Arrow && rest.label == "REST /api");
    CHECK(rest.points.at(0).x == drawing.boxes.at(1).x + drawing.boxes.at(1).width);
    CHECK(rest.points.at(1).x == drawing.boxes.at(2).x);
    CHECK(drawing.lines.at(5).dashed && !rest.dashed);
    CHECK(tidy(drawing));

    // A line that would cross another box goes around under it.
    const core::Architecture past = core::parseArchitecture(R"({"nodes":[
        {"id":"api","label":"API","kind":"service","group":"backend","technology":""},
        {"id":"db","label":"DB","kind":"database","group":"backend","technology":""},
        {"id":"mail","label":"Mail","kind":"external","group":"external","technology":""}],
        "edges":[{"from":"api","to":"db","label":"SQL"},{"from":"api","to":"mail","label":"order emails"}]})");
    const core::Drawing pastDrawing = core::architectureDrawing(past, "Shop", measured);
    CHECK(tidy(pastDrawing) && pastDrawing.lines.at(1).points.size() == 4);
    const double channel = pastDrawing.lines.at(1).points.at(1).y;
    CHECK(channel > pastDrawing.boxes.at(1).y + pastDrawing.boxes.at(1).height && channel < pastDrawing.height);
    for (const core::DrawnGroup &group : pastDrawing.groups)
        CHECK(group.y + group.height > channel);
}

int main()
{
    const fs::path dir = fs::temp_directory_path() / ("dashboard-core-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    testVersions();
    testTextFiles(dir);
    testProject(dir);
    testSession(dir);
    testChecks();
    testBenchmarkFile(dir);
    testPlans(dir);
    testReplacingPlanBenchmarks();
    testSettings(dir);
    testAgentLog();
    testSchema();
    testOpenApi();
    testDiagrams();
    retried([&] { fs::remove_all(dir); });
    std::cout << (g_failures ? "FAILED\n" : "All core tests passed\n");
    return g_failures ? 1 : 0;
}
