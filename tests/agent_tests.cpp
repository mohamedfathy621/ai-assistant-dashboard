#include "check.h"
#include "core/Antigravity.h"
#include "core/BackendDocs.h"
#include "core/Diagrams.h"
#include "core/OpenApi.h"
#include "core/Schema.h"
#include "core/BenchmarkGenerator.h"
#include "core/ClaudeCode.h"
#include "core/CommandLineAgent.h"
#include "core/PlanGenerator.h"
#include "core/Plans.h"
#include "core/Process.h"
#include "core/Evaluator.h"
#include "core/Frontend.h"
#include "core/FrontendBuild.h"
#include "core/FullStack.h"
#include "core/SummaryWriter.h"
#include "core/Git.h"
#include "core/Implementer.h"
#include "core/TestRunner.h"
#include "core/TestWriter.h"
#include "core/TextFile.h"

#include <windows.h>

#include <cmath>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;
using core::AgentState;

namespace {

// The message of the std::runtime_error that the action throws, or "".
std::string errorOf(const std::function<void()> &action)
{
    try {
        action();
    } catch (const std::runtime_error &error) {
        return error.what();
    }
    return "";
}

bool contains(const std::string &text, const std::string &part)
{
    return text.find(part) != std::string::npos;
}

core::AgentLog g_log;

// Everything of one kind in the log, a line each.
std::string logged(core::LogKind kind)
{
    std::string text;
    for (const core::LogEntry &entry : g_log.entries()) {
        if (entry.kind == kind)
            text += entry.text + "\n";
    }
    return text;
}

// Runs the action, cancels it after a moment and checks that it ends quickly.
bool cancels(const std::function<void(std::stop_token)> &action)
{
    bool cancelled = false;
    const auto begin = std::chrono::steady_clock::now();
    std::jthread thread([&](std::stop_token stop) {
        try {
            action(stop);
        } catch (const core::Cancelled &) {
            cancelled = true;
        }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    thread.request_stop();
    thread.join();
    return cancelled && std::chrono::steady_clock::now() - begin < std::chrono::seconds(10);
}

void testTimes()
{
    using namespace std::chrono;
    using core::cli::parseTime;
    CHECK(parseTime("2026-12-18T03:11:19Z") == sys_days(2026y / 12 / 18) + 3h + 11min + 19s);
    CHECK(parseTime("2026-12-18T03:11:19") == sys_days(2026y / 12 / 18) + 3h + 11min + 19s);
    CHECK(parseTime("2026-12-18T03:11:19.5+02:00") == sys_days(2026y / 12 / 18) + 1h + 11min + 19s); // fractions of a second are dropped
    CHECK(parseTime("2026-12-31T23:30:00-01:00") == sys_days(2027y / 1 / 1) + 30min);
    CHECK(!parseTime("") && !parseTime("soon") && !parseTime("2026-12-18") && !parseTime("2026-12-18T03:11:19Zx"));
}

void testProcess(const fs::path &program)
{
    // Arguments and text arrive unchanged.
    const std::vector<std::wstring> arguments = {L"echo", L"", L"a b", L"{\"x\": \"y\\\\\"}", L"end\\", L"\x0645"};
    const std::string large(3 * 1024 * 1024, 'x');
    core::ProcessOptions options;
    options.input = large;
    const auto result = core::runProcess(program, arguments, options, {});
    CHECK(result.output == "[echo][][a b][{\"x\": \"y\\\\\"}][end\\][\xD9\x85]|" + large);
    CHECK(result.error == "to stderr");
    CHECK(result.exitCode == 7);

    SetEnvironmentVariableW(L"DASHBOARD_TEST", L"1");
    CHECK(core::runProcess(program, {L"variable", L"DASHBOARD_TEST"}, {}, {}).output == "set");
    options = {};
    options.removedVariables = {L"dashboard_test"};
    CHECK(core::runProcess(program, {L"variable", L"DASHBOARD_TEST"}, options, {}).output == "missing");

    // Neither a child program that stays behind nor a hanging one blocks us.
    options = {};
    options.timeout = std::chrono::seconds(20);
    CHECK(core::runProcess(program, {L"child"}, options, {}).exitCode == 0);
    CHECK(cancels([&](std::stop_token stop) { core::runProcess(program, {L"child", L"wait"}, {}, stop); }));
    options.timeout = std::chrono::milliseconds(300);
    CHECK(contains(errorOf([&] { core::runProcess(program, {L"sleep"}, options, {}); }), "too long"));
    CHECK(contains(errorOf([&] { core::runProcess("C:\\missing.exe", {}, {}, {}); }), "could not be started"));

    // Each line is passed on as it comes, without its ending.
    std::mutex mutex;
    std::vector<std::string> out, err;
    options = {};
    options.onLine = [&](const std::string &line, bool error) {
        std::lock_guard lock(mutex);
        (error ? err : out).push_back(line);
    };
    const auto lines = core::runProcess(program, {L"lines"}, options, {});
    CHECK((out == std::vector<std::string>{"one", "two", "three"}));
    CHECK((err == std::vector<std::string>{"warning"}));
    CHECK(lines.output == "one\r\ntwo\nthree");
}

void testSetup(const fs::path &fake, const fs::path &dir)
{
    const fs::path program = dir / "installed here" / "claude.exe";
    const auto find = [program] { return fs::exists(program) ? program : fs::path(); };

    core::ClaudeCode failing({find, fake, {L"install"}});
    CHECK(failing.status({}).state == AgentState::NotInstalled);
    CHECK(contains(errorOf([&] { failing.install({}); }), "Failed to get latest version"));
    CHECK(contains(errorOf([&] { failing.ask({}, {}); }), "not installed"));

    core::ClaudeCode claude({find, fake, {L"install", program.wstring()}});
    claude.install({});
    CHECK(claude.status({}).state == AgentState::SignedOut);
    core::writeTextFile(program.parent_path() / "mode.txt", "refuse-login");
    CHECK(contains(errorOf([&] { claude.signIn({}); }), "not completed"));
    core::writeTextFile(program.parent_path() / "mode.txt", "signed-out");
    claude.signIn({});
    CHECK(claude.status({}).state == AgentState::Ready);

    core::writeTextFile(program.parent_path() / "mode.txt", "stuck");
    CHECK(contains(errorOf([&] { claude.signOut({}); }), "still signed in"));
    core::writeTextFile(program.parent_path() / "mode.txt", "ready");
    claude.signOut({});
    CHECK(claude.status({}).state == AgentState::SignedOut);

    core::writeTextFile(program.parent_path() / "mode.txt", "broken");
    CHECK(claude.status({}).state == AgentState::Problem);
    CHECK(contains(claude.status({}).detail, "Something is wrong"));
}

void testAntigravitySetup(const fs::path &fake, const fs::path &dir)
{
    const fs::path program = dir / "agy installed here" / "agy.exe";
    const fs::path mode = program.parent_path() / "mode.txt";
    const auto find = [program] { return fs::exists(program) ? program : fs::path(); };

    core::Antigravity failing({find, fake, {L"install"}});
    CHECK(failing.status({}).state == AgentState::NotInstalled);
    CHECK(contains(errorOf([&] { failing.install({}); }), "Download failed"));
    CHECK(contains(errorOf([&] { failing.ask({}, {}); }), "not installed"));
    CHECK(contains(errorOf([&] { failing.signOut({}); }), "not installed"));

    core::Antigravity agy({find, fake, {L"install", program.wstring()}});
    agy.install({});
    CHECK(agy.status({}).state == AgentState::SignedOut);
    core::writeTextFile(mode, "refuse-login");
    CHECK(contains(errorOf([&] { agy.signIn({}); }), "not completed"));
    core::writeTextFile(mode, "signed-out");
    agy.signIn({});
    CHECK(agy.status({}).state == AgentState::Ready);

    // Signing out.
    core::writeTextFile(mode, "stuck");
    CHECK(contains(errorOf([&] { agy.signOut({}); }), "still signed in"));
    core::writeTextFile(mode, "ready");
    agy.signOut({});
    CHECK(agy.status({}).state == AgentState::SignedOut);

    // A version without the sign-in commands is updated by installing again.
    core::writeTextFile(mode, "old");
    const auto old = agy.status({});
    CHECK(old.state == AgentState::Outdated);
    CHECK(contains(old.detail, "1.1.13") && contains(old.detail, "1.5.28"));
    agy.install({});
    CHECK(agy.status({}).state == AgentState::SignedOut);

    core::writeTextFile(mode, "broken");
    CHECK(agy.status({}).state == AgentState::Problem);
    CHECK(contains(agy.status({}).detail, "Something is wrong"));
    core::writeTextFile(mode, "no-version");
    CHECK(agy.status({}).state == AgentState::Problem);

    // An API key would be billed instead of the user's plan, so it is hidden.
    core::writeTextFile(mode, "ready");
    SetEnvironmentVariableW(L"GEMINI_API_KEY", L"key");
    CHECK(agy.status({}).state == AgentState::Ready);
    SetEnvironmentVariableW(L"GEMINI_API_KEY", nullptr);
}

void testGenerating(const fs::path &fake, const fs::path &dir)
{
    const fs::path mode = fake.parent_path() / "mode.txt";
    const fs::path calls = fake.parent_path() / "calls.txt";
    const fs::path project = dir / L"my \x0645 project";
    fs::create_directories(project);
    core::ClaudeCode claude({[fake] { return fake; }, fake, {}});
    claude.setLog(&g_log);

    // The models of the user's plan, by their full ids, from the "initialize" answer.
    core::writeTextFile(mode, "ready");
    const auto models = claude.models({});
    CHECK(models.size() == 4); // not "default", and "opus" only once
    CHECK(models.at(0).id == "claude-test-opus-9" && models.at(0).name == "Opus 9");
    CHECK(models.at(1).id == "claude-test-sonnet-9" && models.at(2).id == "claude-test-opus-9[1m]");
    CHECK(models.at(3).id == "claude-test-old" && models.at(3).name == "Old model");
    core::writeTextFile(mode, "refuse-init");
    CHECK(contains(errorOf([&] { claude.models({}); }), "could not list its models. Not logged in"));
    core::writeTextFile(mode, "old");
    CHECK(contains(errorOf([&] { claude.models({}); }), "too old"));

    // The plan's usage, from "/usage", which uses none of the plan and is not saved.
    using namespace std::chrono;
    const fs::path usageCalls = fake.parent_path() / "usage-calls.txt";
    core::writeTextFile(mode, "ready");
    g_log.clear();
    const auto limits = claude.usage({});
    CHECK(limits.size() == 3);
    CHECK(limits.at(0).name == "5-hour session" && limits.at(0).used == 0.07);
    CHECK(limits.at(0).resetsAt == sys_days(2026y / 12 / 11) + 21h + 50min);
    CHECK(limits.at(1).name == "Weekly" && limits.at(1).used == 0.09);
    CHECK(limits.at(1).resetsAt == sys_days(2026y / 12 / 17) + 18h);
    CHECK(limits.at(2).name == "Weekly (Opus)" && limits.at(2).used == 1.0 && !limits.at(2).resetsAt);
    CHECK(g_log.entries().empty());
    const std::string usageLog = core::readTextFile(usageCalls);
    CHECK(contains(usageLog, "[--no-session-persistence]") && contains(usageLog, "[--tools] []"));
    CHECK(!contains(usageLog, "my "));
    core::writeTextFile(mode, "no-usage");
    CHECK(contains(errorOf([&] { claude.usage({}); }), "could not get the plan's usage"));
    core::writeTextFile(mode, "old");
    CHECK(contains(errorOf([&] { claude.usage({}); }), "too old to report usage"));

    // Questions, answers, then feedback, all in one conversation.
    core::writeTextFile(mode, "questions");
    core::BenchmarkGenerator closed(claude, project, false);
    auto proposal = closed.start("Build \"a shop\"", {{"Existing one", {{"m"}}}}, {});
    CHECK(proposal.questions.size() == 2 && proposal.benchmarks.empty());
    proposal = closed.answer({{"Who will use the app?", "Students"}, {"Which languages?", " "}}, {});
    CHECK(proposal.questions.empty() && proposal.benchmarks.size() == 2);
    CHECK(proposal.benchmarks.at(0).metrics.size() == 2 && proposal.benchmarks.at(1).metrics.size() == 1);
    CHECK(proposal.benchmarks.at(0).metrics.at(1).text == "A wrong password shows an error");
    CHECK(!proposal.benchmarks.at(0).metrics.at(0).met);
    proposal = closed.revise("Split it", {proposal.benchmarks.at(0)}, {});
    CHECK(proposal.benchmarks.at(0).title == "Revised benchmark");

    std::string log = core::readTextFile(calls);
    CHECK(contains(log, "\"metrics\"") && contains(log, "\"m\""));
    CHECK(contains(log, "Build \"a shop\"") && contains(log, "Existing one"));
    CHECK(contains(log, "Answer: Students") && contains(log, "you decide"));
    CHECK(contains(log, "Split it") && contains(log, "Users can sign in"));
    CHECK(contains(log, "[--resume] [session-1]"));
    CHECK(contains(log, "[--safe-mode] [--restricted] [--strict-mcp-config]"));
    CHECK(contains(log, "[--output-format] [stream-json] [--verbose]"));
    CHECK(!contains(log, "--model")); // the default model

    // The log shows the work as it happens, readable and raw.
    const std::string info = logged(core::LogKind::Info);
    CHECK(contains(info, "Claude Code started, with its default model, without the project's files"));
    CHECK(contains(info, "Claude Code continued the conversation"));
    CHECK(contains(info, "Model: claude-test-model") && contains(info, "Claude Code finished in"));
    CHECK(contains(logged(core::LogKind::Agent), "Looking at the project."));
    CHECK(contains(logged(core::LogKind::Tool), "Read: C:\\project\\README.md"));
    CHECK(contains(logged(core::LogKind::Raw), R"("type":"tool_result")"));
    g_log.clear();
    // Without permission, the agent has no tools and does not see the folder.
    CHECK(contains(log, "[--tools] []") && !contains(log, "[Read,Glob,Grep]") && !contains(log, "--allowedTools"));
    CHECK(!contains(log, "my "));

    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::BenchmarkGenerator open(claude, project, true, "sonnet");
    CHECK(open.start("x", {}, {}).benchmarks.size() == 2);
    log = core::readTextFile(calls);
    CHECK(contains(log, "[--tools] [Read,Glob,Grep]"));
    // In dontAsk mode the tools must be allowed too, or they are refused.
    CHECK(contains(log, "[--allowedTools] [Read,Glob,Grep]"));
    CHECK(contains(log, "[--model] [sonnet]"));
    CHECK(contains(logged(core::LogKind::Info), "with model sonnet, reading the project"));
    const std::u8string name = project.filename().u8string();
    CHECK(contains(log, std::string(name.begin(), name.end()) + "\n"));
    CHECK(fs::is_empty(project));

    // Implementing: it may change files and run commands, but not commit or push.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::AgentRequest working{"Implement it", "{}", "", project, false, ""};
    working.allowWorking = true;
    claude.ask(working, {});
    log = core::readTextFile(calls);
    CHECK(contains(log, "[--tools] [Read,Glob,Grep,Edit,Write,NotebookEdit,Bash,PowerShell]"));
    CHECK(contains(log, "[--allowedTools] [Read,Glob,Grep,Edit,Write,NotebookEdit,Bash,PowerShell]"));
    CHECK(contains(log, "[--disallowedTools] [Bash(git commit:*)] [Bash(git push:*)] [PowerShell(git commit:*)] "
                        "[PowerShell(git push:*)] [Edit(./.ai-dashboard/**)]"));
    CHECK(contains(log, "[--permission-mode] [dontAsk]") && contains(log, "[--restricted]"));
    CHECK(contains(log, std::string(name.begin(), name.end()) + "\n"));
    CHECK(contains(logged(core::LogKind::Info), "changing the project and running commands"));
    CHECK(contains(claude.workingNotice(), "your own permissions"));
    // A short folder name, as in C:\USERS\MOHAME~1, reaches it in full.
    {
        const fs::path full = core::cli::fullPath(project);
        CHECK(full.wstring().find(L'~') == std::wstring::npos);
        wchar_t shortName[MAX_PATH] = L"";
        const DWORD length = GetShortPathNameW(project.wstring().c_str(), shortName, MAX_PATH);
        CHECK(length > 0 && length < MAX_PATH);
        CHECK(core::cli::fullPath(shortName) == full);
        CHECK(core::cli::fullPath(project / "missing") == project / "missing");
        retried([&] { fs::remove(calls); });
        working.folder = shortName;
        claude.ask(working, {});
        const std::u8string expected = full.u8string();
        CHECK(contains(core::readTextFile(calls), "folder: " + std::string(expected.begin(), expected.end()) + "\n"));
        working.folder = project;
    }

    // Benchmarks for a plan's work, with the instructions for context.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::BenchmarkGenerator fromPlan(claude, project, false);
    CHECK(fromPlan.fromPlan("Build \"a shop\"", "# Plan\n1. Add a cart.", {{"Existing one", {{"m"}}}}, {})
              .benchmarks.size() == 2);
    log = core::readTextFile(calls);
    CHECK(contains(log, "plan of action") && contains(log, "the benchmarks are for the plan's work only"));
    CHECK(contains(log, "<plan>\n# Plan\n1. Add a cart.\n</plan>") && contains(log, "Build \"a shop\""));
    CHECK(contains(log, "Cover everything the plan asks for") && contains(log, "Existing one"));
    CHECK(!contains(log, "Cover everything the instructions ask for"));
    core::writeTextFile(mode, "no-benchmarks");
    CHECK(contains(errorOf([&] { fromPlan.fromPlan("x", "# Plan", {}, {}); }), "may already cover the plan's work"));
    CHECK(contains(errorOf([&] { fromPlan.start("x", {}, {}); }), "more detailed instructions"));

    // A plan of action: questions, answers, then changes, in one conversation.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "questions");
    core::PlanGenerator planner(claude, project, true, "sonnet");
    const std::vector<core::Benchmark> benchmarks = {{"Shop", {{"Lists products", true}, {"Takes payment"}}, false}};
    auto plan = planner.start("Build \"a shop\"", benchmarks, {});
    CHECK(plan.questions.size() == 1 && plan.plan.empty());
    plan = planner.answer({{"Which database should it use?", "SQLite"}}, {});
    CHECK(plan.questions.empty() && plan.plan == "# Plan\n\n1. Build the sign-in page.\n2. List the products.\n");
    CHECK(plan.title == "Shop first");
    plan = planner.revise("Shorter", "# My edited plan", {});
    CHECK(plan.plan == "# Revised plan\n\nAs you asked.\n" && plan.title.empty()); // a title is optional
    log = core::readTextFile(calls);
    CHECK(contains(log, "\"title\"") && contains(log, "short title"));
    CHECK(!contains(log, "only some of the version's benchmarks"));
    CHECK(contains(log, "plan of action") && contains(log, "Build \"a shop\""));
    CHECK(contains(log, "\"Takes payment\"") && contains(log, "\"met\": true"));
    CHECK(contains(log, "cannot edit or create any files: only reply with the plan"));
    CHECK(contains(log, "Answer: SQLite") && contains(log, "# My edited plan") && contains(log, "Shorter"));
    CHECK(contains(log, "[--resume] [session-1]") && contains(log, "[--model] [sonnet]"));
    CHECK(contains(log, "[--tools] [Read,Glob,Grep]"));
    core::writeTextFile(mode, "empty-plan");
    CHECK(contains(errorOf([&] { planner.start("x", benchmarks, {}); }), "did not write a plan"));

    // A plan for some of the version's benchmarks says so.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::PlanGenerator some(claude, project, false);
    some.setSomeBenchmarks(true);
    CHECK(some.start("x", benchmarks, {}).title == "Shop first");
    CHECK(contains(core::readTextFile(calls), "only some of the version's benchmarks"));

    // Changes to a saved plan start a new conversation with everything it needs.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    CHECK(planner.improve("Build \"a shop\"", benchmarks, "# Saved plan", "More tests", {}).plan.starts_with("# Revised"));
    log = core::readTextFile(calls);
    CHECK(contains(log, "plan of action") && contains(log, "A plan was written earlier"));
    CHECK(contains(log, "# Saved plan") && contains(log, "More tests") && contains(log, "Takes payment"));
    CHECK(!contains(log, "--resume"));
    CHECK(fs::is_empty(project));

    const std::pair<const char *, const char *> problems[] = {
        {"signed-out", "not signed in"}, {"limit", "resets 3pm"},           {"offline", "internet connection"},
        {"old", "too old"},              {"garbage", "did not answer. Hello!"}, {"unstructured", "could not be used"}};
    for (const auto &[name, message] : problems) {
        core::writeTextFile(mode, name);
        CHECK(contains(errorOf([&] { open.start("x", {}, {}); }), message));
    }
    core::writeTextFile(mode, "slow");
    CHECK(cancels([&](std::stop_token stop) { open.start("x", {}, stop); }));
}

void testAntigravityGenerating(const fs::path &fake, const fs::path &dir)
{
    const fs::path mode = fake.parent_path() / "mode.txt";
    const fs::path calls = fake.parent_path() / "calls.txt";
    const fs::path project = dir / L"agy \x0645 project";
    fs::create_directories(project);
    core::Antigravity agy({[fake] { return fake; }, fake, {}});
    agy.setLog(&g_log);
    g_log.clear();
    SetEnvironmentVariableW(L"GEMINI_API_KEY", L"key");

    // The models of the user's plan, from "agy models".
    core::writeTextFile(mode, "ready");
    const auto models = agy.models({});
    CHECK(models.size() == 2);
    CHECK(models.at(0).id == "agy-fast" && models.at(0).name == "Agy Fast (Low)");
    CHECK(models.at(1).id == "agy-deep");
    core::writeTextFile(mode, "signed-out");
    CHECK(contains(errorOf([&] { agy.models({}); }), "not signed in"));

    // The plan's quota, from "agy usage".
    using namespace std::chrono;
    core::writeTextFile(mode, "ready");
    const auto limits = agy.usage({});
    CHECK(limits.size() == 2);
    CHECK(limits.at(0).name == "Weekly (Gemini Models)" && limits.at(0).used == 0.25);
    CHECK(limits.at(0).resetsAt == sys_days(2026y / 12 / 18) + 3h + 11min + 19s);
    CHECK(limits.at(1).name == "Daily (Gemini Models)" && std::abs(limits.at(1).used - 0.9) < 1e-9);
    CHECK(!limits.at(1).resetsAt);
    core::writeTextFile(mode, "signed-out");
    CHECK(contains(errorOf([&] { agy.usage({}); }), "could not report its usage"));
    core::writeTextFile(mode, "no-usage");
    CHECK(contains(errorOf([&] { agy.usage({}); }), "no usage limits"));

    // Questions, answers, then feedback, all in one conversation.
    core::writeTextFile(mode, "questions");
    core::BenchmarkGenerator closed(agy, project, false);
    auto proposal = closed.start("Build \"a shop\" \xD9\x85", {{"Existing one", {{"m"}}}}, {});
    CHECK(proposal.questions.size() == 2 && proposal.benchmarks.empty());
    proposal = closed.answer({{"Who will use the app?", "Students"}, {"Which languages?", " "}}, {});
    CHECK(proposal.questions.empty() && proposal.benchmarks.size() == 2);
    CHECK(proposal.benchmarks.at(1).title == "\xD8\xB5\xD9\x81\xD8\xAD\xD8\xA9 \xD8\xA7\xD9\x84\xD9\x85\xD9\x86\xD8\xAA\xD8\xAC\xD8\xA7\xD8\xAA");
    proposal = closed.revise("Split it", {proposal.benchmarks.at(0)}, {});
    CHECK(proposal.benchmarks.at(0).title == "Revised benchmark");

    std::string log = core::readTextFile(calls);
    CHECK(contains(log, "Build \"a shop\" \xD9\x85") && contains(log, "Existing one"));
    CHECK(contains(log, "Answer: Students") && contains(log, "you decide"));
    CHECK(contains(log, "Split it") && contains(log, "Users can sign in"));
    CHECK(contains(log, "[--conversation] [conversation-1]"));
    CHECK(contains(log, "[--input-format] [stream-json] [--output-format] [stream-json] [--disable-slash-commands]"));
    CHECK(contains(log, "api key: no") && !contains(log, "api key: yes"));
    // Without permission, it may not even read, and does not see the folder.
    CHECK(contains(log, "\"toolPermission\":\"strict\"") && !contains(log, "request-review"));
    CHECK(contains(log, "\"deny\":[\"command(*)\",\"mcp(*)\"]"));
    CHECK(!contains(log, "agy "));
    CHECK(!contains(log, "--mode") && !contains(log, "--dangerously") && !contains(log, "--model"));

    // The log shows the work as it happens, readable and raw.
    const std::string info = logged(core::LogKind::Info);
    CHECK(contains(info, "Google Antigravity started, with its default model, without the project's files"));
    CHECK(contains(info, "Model: agy-test-model") && contains(info, "Google Antigravity finished in"));
    CHECK(contains(logged(core::LogKind::Agent), "Looking at the project."));
    CHECK(contains(logged(core::LogKind::Tool), "read_file: C:\\project\\README.md"));
    CHECK(contains(logged(core::LogKind::Raw), R"("event":"init")"));

    // With permission, it works in the project and is told not to change files.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::BenchmarkGenerator open(agy, project, true, "agy-deep");
    CHECK(open.start("x", {}, {}).benchmarks.size() == 2);
    log = core::readTextFile(calls);
    CHECK(contains(log, "[--model] [agy-deep]"));
    CHECK(contains(log, "\"toolPermission\":\"request-review\""));
    CHECK(contains(log, "\"deny\":[\"command(*)\",\"mcp(*)\"]"));
    CHECK(contains(log, "You cannot edit or create any files"));
    const std::u8string name = project.filename().u8string();
    CHECK(contains(log, std::string(name.begin(), name.end()) + "\n"));
    CHECK(fs::is_empty(project));

    // Implementing: it changes files without asking and runs commands, but not
    // pushes or commits.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::AgentRequest working{"Implement it", "{}", "", project, false, ""};
    working.allowWorking = true;
    agy.ask(working, {});
    const std::string workingLog = core::readTextFile(calls);
    CHECK(contains(workingLog, "[--mode] [accept-edits]"));
    CHECK(contains(workingLog, "\"allow\":[\"command(*)\"]"));
    CHECK(contains(workingLog, "\"deny\":[\"mcp(*)\",\"command(git push)\",\"command(git commit)\"]"));
    CHECK(contains(workingLog, std::string(name.begin(), name.end()) + "\n"));
    CHECK(!contains(workingLog, "--dangerously"));
    CHECK(contains(logged(core::LogKind::Info), "changing the project and running commands"));

    // A plan of action, with the same permissions.
    core::PlanGenerator planner(agy, project, true, "agy-deep");
    CHECK(planner.start("x", {{"Shop", {{"Lists products"}}}}, {}).plan.starts_with("# Plan\n"));
    CHECK(planner.revise("Shorter", "# Plan", {}).plan.starts_with("# Revised plan"));
    log = core::readTextFile(calls);
    CHECK(contains(log, "only reply with the plan") && contains(log, "Lists products"));
    CHECK(contains(log, "\"deny\":[\"command(*)\",\"mcp(*)\"]"));
    CHECK(fs::is_empty(project));
    SetEnvironmentVariableW(L"GEMINI_API_KEY", nullptr);

    const std::pair<const char *, const char *> problems[] = {
        {"expired", "not signed in"},      {"quota", "resets 3pm"},
        {"garbage", "did not answer. Hello!"}, {"unstructured", "could not be used"},
        {"denied", "not allowed to (write_file)"}};
    for (const auto &[name, message] : problems) {
        core::writeTextFile(mode, name);
        CHECK(contains(errorOf([&] { open.start("x", {}, {}); }), message));
    }
    core::writeTextFile(mode, "slow");
    CHECK(cancels([&](std::stop_token stop) { open.start("x", {}, stop); }));
}

void testTestPaths()
{
    using core::safeTestPath;
    CHECK(safeTestPath("tests/test_a.py") == "tests/test_a.py");
    CHECK(safeTestPath("tests\\unit\\a_test.cpp") == "tests/unit/a_test.cpp");
    CHECK(safeTestPath("./a.py") == "a.py");
    CHECK(safeTestPath("\xD8\xA7/a.py") == "\xD8\xA7/a.py");
    const char *const bad[] = {"", "/etc/x", "C:/x.py", "C:x.py", "../x.py", "tests/../../x.py", "tests/./x.py",
                               "tests//x.py", "tests/", ".ai-dashboard/x.py", ".GIT/hooks/pre-commit", "a?.py",
                               "a.py.", "\\\\server\\share\\x.py"};
    for (const char *path : bad)
        CHECK(!safeTestPath(path));
}

void testWritingTests(const fs::path &fake, const fs::path &dir)
{
    const fs::path mode = fake.parent_path() / "mode.txt";
    const fs::path calls = fake.parent_path() / "calls.txt";
    const fs::path project = dir / L"tests \x0645 project";
    fs::create_directories(project);
    core::ClaudeCode claude({[fake] { return fake; }, fake, {}});
    std::vector<core::Benchmark> benchmarks = {{"Shop", {{"Lists products"}, {"Takes payment"}}},
                                               {"Sign in", {{"Works", true}}}};
    benchmarks.at(0).id = "b-shop";
    benchmarks.at(1).id = "b-sign";
    core::Plan plan{{1, 0, 0}, "", "Shop", true, {}, {{"tests/old_test.py", "python tests/old_test.py", {}}},
                    0, "# Plan\n1. Build the shop.", ""};

    // Questions, then test files: only safe paths, and only real metrics, once.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "questions");
    core::TestWriter writer(claude, project, true, "sonnet");
    auto proposal = writer.start("Build \"a shop\"", plan, benchmarks, {});
    CHECK(proposal.questions.size() == 1 && proposal.files.empty());
    proposal = writer.answer({{"Which test framework?", "pytest"}}, {});
    CHECK(proposal.questions.empty() && proposal.files.size() == 2);
    const core::TestFile shop = proposal.files.at(0);
    CHECK(shop.test.file == "tests/test_shop.py" && shop.test.command == "python -m pytest tests/test_shop.py");
    CHECK(shop.content == "def test_list():\n    assert True\n");
    CHECK((shop.test.metrics == std::vector<core::MetricRef>{{"b-shop", "Lists products"}}));
    const core::TestFile signIn = proposal.files.at(1);
    CHECK(signIn.test.file == "tests/sign_in_test.py" && signIn.test.metrics.size() == 1);
    CHECK(contains(proposal.notes, "Payment needs a person") && contains(proposal.notes, "..\\outside.py"));
    proposal = writer.revise("Fewer", {});
    CHECK(proposal.files.size() == 1 && proposal.files.at(0).test.file == "tests/revised_test.py");

    std::string log = core::readTextFile(calls);
    CHECK(contains(log, "automated tests") && contains(log, "\"id\": \"b-shop\"") && contains(log, "Takes payment"));
    CHECK(contains(log, "<plan>\n# Plan\n1. Build the shop.\n</plan>") && contains(log, "Build \"a shop\""));
    CHECK(contains(log, "tests/old_test.py (python tests/old_test.py)")); // not repeated
    CHECK(contains(log, "You cannot edit or create any files") && contains(log, "[--tools] [Read,Glob,Grep]"));
    CHECK(contains(log, "Answer: pytest") && contains(log, "Fewer") && contains(log, "[--resume] [session-1]"));
    CHECK(fs::is_empty(project));

    core::writeTextFile(mode, "no-tests");
    CHECK(contains(errorOf([&] { writer.start("x", plan, benchmarks, {}); }), "Only a person can check these"));

    // Writing: new files only, all or none, added to the plan's tests.
    core::writeTextFile(mode, "ready");
    proposal = writer.start("x", plan, benchmarks, {});
    {
        // The plan must be saved for its tests to be kept.
        const core::Project where(project);
        core::PlanStore(where).save(plan);
        core::writeTextFile(project / "tests" / "sign_in_test.py", "mine");
        CHECK(contains(errorOf([&] { core::writeTests(where, plan, proposal.files); }), "already exists"));
        CHECK(!fs::exists(project / "tests" / "test_shop.py") && plan.tests.size() == 1);
        CHECK(core::readTextFile(project / "tests" / "sign_in_test.py") == "mine");
        core::writeTests(where, plan, {proposal.files.at(0)});
        CHECK(core::readTextFile(project / "tests" / "test_shop.py") == proposal.files.at(0).content);
        CHECK(plan.tests.size() == 2 && plan.tests.at(1) == proposal.files.at(0).test);
        CHECK(core::PlanStore(where).load(plan.version, plan.id)->tests == plan.tests);
        CHECK(contains(errorOf([&] { core::writeTests(where, plan, {proposal.files.at(0)}); }), "already exists"));
    }
}

void testGit(const fs::path &dir)
{
    const fs::path program = core::Git::find();
    CHECK(!program.empty()); // these tests need git
    if (program.empty())
        return;
    const fs::path root = dir / L"git \x0645 repo";
    fs::create_directories(root);
    const core::Git git(root);
    CHECK(git.installed());
    CHECK(!git.isRepository({}));
    git.init({});
    CHECK(git.isRepository({}));
    CHECK(git.head({}).empty() && git.commitsSince("", {}) == 0);
    CHECK(git.tag("V-1.0.0", {}) == core::Git::TagResult::NoCommits);
    const auto config = [&](const wchar_t *key, const wchar_t *value) {
        core::runProcess(program, {L"-C", root.wstring(), L"config", key, value}, {}, {});
    };
    config(L"user.name", L"Test");
    config(L"user.email", L"test@example.com");
    config(L"commit.gpgsign", L"false");

    core::writeTextFile(root / L"a \x0645.txt", "a");
    auto changes = git.changes({});
    CHECK(changes.size() == 1 && contains(changes.at(0), "?? ") && contains(changes.at(0), "a \xD9\x85.txt"));
    const std::string message = "Add \xD9\x85\n\nCo-Authored-By: Someone <x@example.com>";
    const std::string first = git.commitAll(message, {});
    CHECK(!first.empty() && git.head({}) == first);
    CHECK(git.changes({}).empty());
    CHECK(git.commitAll("Nothing", {}).empty()); // nothing changed
    const auto logged = core::runProcess(program, {L"-C", root.wstring(), L"log", L"-1", L"--format=%B"}, {}, {});
    CHECK(contains(logged.output, message));

    CHECK(git.tag("V-1.0.0", {}) == core::Git::TagResult::Tagged);
    CHECK(git.tag("V-1.0.0", {}) == core::Git::TagResult::AlreadyThere);
    core::writeTextFile(root / "b.txt", "b");
    const std::string second = git.commitAll("Add b", {});
    CHECK(!second.empty() && second != first);
    CHECK(git.tag("V-1.0.0", {}) == core::Git::TagResult::Elsewhere); // not moved
    CHECK(git.commitsSince(first, {}) == 1 && git.commitsSince("", {}) == 2);

    // A project inside a larger repository: only its own folder counts.
    fs::create_directories(root / "inner");
    core::writeTextFile(root / "inner" / "c.txt", "c");
    core::writeTextFile(root / "outer.txt", "o");
    const core::Git inner(root / "inner");
    CHECK(inner.isRepository({}));
    changes = inner.changes({});
    CHECK(changes.size() == 1 && contains(changes.at(0), "c.txt"));
    CHECK(!inner.commitAll("Add c", {}).empty());
    CHECK(inner.changes({}).empty());
    changes = git.changes({});
    CHECK(changes.size() == 1 && contains(changes.at(0), "outer.txt")); // left alone

    // Problems in words the user understands.
    CHECK(contains(core::Git::problemText("Author identity unknown\n*** Please tell me who you are."),
                   "git config --global user.name"));
    CHECK(contains(core::Git::problemText("fatal: Unable to create 'x/.git/index.lock': File exists."), "busy"));
    CHECK(core::Git::problemText("fatal: bad thing\n") == "Git failed: fatal: bad thing");
    const core::Git none(root, fs::path());
    CHECK(!none.installed());
    CHECK(contains(errorOf([&] { none.head({}); }), "Git is not installed"));
}

// An agent run in the tests' own process, whose work is a function: it can
// change files as a real agent would.
class ScriptedAgent : public core::Agent
{
public:
    std::deque<std::function<std::string(const core::AgentRequest &)>> work; // returns the reply's JSON
    std::vector<core::AgentRequest> requests;

    std::string id() const override { return "scripted"; }
    std::string name() const override { return "Scripted"; }
    std::string installNotice() const override { return {}; }
    std::string signInNotice() const override { return {}; }
    std::string readingNotice() const override { return {}; }
    std::string workingNotice() const override { return {}; }
    core::AgentStatus status(std::stop_token) override { return {core::AgentState::Ready, {}}; }
    void install(std::stop_token) override {}
    void signIn(std::stop_token) override {}
    void signOut(std::stop_token) override {}
    std::vector<core::AgentModel> models(std::stop_token) override { return {}; }
    std::vector<core::UsageLimit> usage(std::stop_token) override { return {}; }
    core::AgentReply ask(const core::AgentRequest &request, std::stop_token) override
    {
        requests.push_back(request);
        CHECK(!work.empty());
        if (work.empty())
            throw core::AgentError("No more work.");
        const auto next = std::move(work.front());
        work.pop_front();
        return {next(request), "conversation-" + std::to_string(requests.size())};
    }
};

std::string implemented(const std::string &metrics, const std::string &problem = "")
{
    return R"({"summary":"Did the work.","problem":")" + problem + R"(","metrics":)" + metrics + "}";
}

void testImplementing(const fs::path &dir)
{
    const fs::path program = core::Git::find();
    if (program.empty())
        return; // testGit says so
    const fs::path root = dir / L"implement \x0645";
    fs::create_directories(root / "tests");
    const auto gitRun = [&](std::vector<std::wstring> arguments) {
        arguments.insert(arguments.begin(), {L"-C", root.wstring()});
        return core::runProcess(program, arguments, {}, {}).output;
    };
    const core::Git git(root);
    git.init({});
    gitRun({L"config", L"user.name", L"Test"});
    gitRun({L"config", L"user.email", L"test@example.com"});
    gitRun({L"config", L"commit.gpgsign", L"false"});

    const core::Project project(root);
    core::BenchmarkFile file(project);
    file.save({1, 0, 0}, {false, {{"Shop", {{"Lists products"}, {"Shows prices"}}},
                                 {"Sign in", {{"Works", true}}},
                                 {"Cart", {{"Adds items"}}},
                                 {"Pay", {{"Takes cards"}}},
                                 {"Ship", {{"Sends parcels"}}}}});
    auto table = file.table({1, 0, 0});
    core::Plan plan{{1, 0, 0}, "", "Shop plan", true, {}, {}, 0, "# Plan\n1. Build the shop.", ""};
    core::acceptChanges(plan, table);
    plan.tests = {{"tests/cart.cmd", "if exist cart.txt (exit 0) else (exit 1)", {{table.benchmarks.at(2).id, "Adds items"}}}};
    core::writeTextFile(root / "tests" / "cart.cmd", "rem");
    core::PlanStore(project).save(plan);
    CHECK(git.commitAll("Start", {}).size() > 0);

    // Only benchmarks with a metric not yet met.
    auto todo = core::benchmarksToImplement(plan, table);
    CHECK(todo.size() == 4 && todo.at(0).title == "Shop" && todo.at(1).title == "Cart");

    core::AgentLog log;
    ScriptedAgent agent;
    agent.setLog(&log);
    // Shop: done, but it also meddles with the app's files.
    agent.work.push_back([&](const core::AgentRequest &) {
        core::writeTextFile(root / "shop.txt", "shop");
        core::writeTextFile(project.benchmarksFile(), "{}");
        core::writeTextFile(root / ".ai-dashboard" / "extra.txt", "x");
        return implemented(R"([{"metric":"Lists products","met":true,"how":"ran it"},)"
                           R"({"metric":"Shows prices","met":true,"how":"looked"}])");
    });
    // Cart: says it is not met, but the plan's test passes; and it commits itself.
    agent.work.push_back([&](const core::AgentRequest &) {
        core::writeTextFile(root / "cart.txt", "cart");
        core::writeTextFile(root / "own.txt", "own");
        gitRun({L"add", L"own.txt"});
        gitRun({L"commit", L"-q", L"-m", L"Agent's own"});
        return implemented(R"([{"metric":"Adds items","met":false,"how":"not sure"}])");
    });
    // Pay: not finished, so the work stops there and Ship is not started.
    agent.work.push_back([&](const core::AgentRequest &) {
        core::writeTextFile(root / "pay.txt", "half");
        return implemented(R"([{"metric":"Takes cards","met":false,"how":"no card reader"}])", "No card reader.");
    });

    core::ImplementOptions options{"Build a shop.", "agent-model", true, std::chrono::minutes(5)};
    auto steps = core::Implementer(agent, project, plan, options).run({});
    using Outcome = core::ImplementStep::Outcome;
    CHECK(steps.size() == 3 && agent.work.empty());
    CHECK(steps.at(0).outcome == Outcome::Implemented && !steps.at(0).commit.empty());
    CHECK(steps.at(0).appFilesRestored && steps.at(0).summary == "Did the work.");
    CHECK(steps.at(0).metrics.size() == 2 && steps.at(0).metrics.at(0).how == "ran it");
    CHECK(steps.at(1).outcome == Outcome::Implemented && steps.at(1).agentCommits == 1);
    CHECK(steps.at(1).metrics.at(0).met && steps.at(1).metrics.at(0).how == "the tests passed");
    CHECK(steps.at(1).tests.size() == 1 && steps.at(1).tests.at(0).outcome == core::TestResult::Outcome::Passed);
    CHECK(steps.at(2).outcome == Outcome::NotFinished && steps.at(2).commit.empty());
    CHECK(steps.at(2).problem == "No card reader.");
    CHECK(core::describe(steps.at(2)) == "Not finished: 0 of 1 metrics met");
    CHECK(core::describe(steps.at(0)).starts_with("Implemented, committed as "));

    // The app's files were put back, then the metrics marked; never Done.
    CHECK(!fs::exists(root / ".ai-dashboard" / "extra.txt"));
    file.refresh();
    table = file.table({1, 0, 0});
    CHECK(table.benchmarks.size() == 5 && table.benchmarks.at(0).metricsMet() && table.benchmarks.at(2).metricsMet());
    CHECK(!table.benchmarks.at(3).metricsMet() && !table.benchmarks.at(0).done);
    CHECK(contains(gitRun({L"log", L"--format=%s"}), "Implement Cart\nAgent's own\nImplement Shop\nStart"));
    CHECK(contains(gitRun({L"log", L"-1", L"--format=%B", steps.at(0).commit.size() ? std::wstring(L"HEAD~2") : L"HEAD"}),
                   "Did the work.\n\nPlan: Shop plan"));
    // The unfinished work is left for the user, uncommitted.
    const auto changes = git.changes({});
    CHECK(changes.size() == 1); // pay.txt: its metric stayed as it was
    CHECK(std::any_of(changes.begin(), changes.end(), [](const std::string &line) { return contains(line, "pay.txt"); }));

    // One conversation; the first prompt has the plan and rules, then only the next benchmark.
    CHECK(agent.requests.size() == 3);
    const auto &first = agent.requests.at(0);
    CHECK(first.allowWorking && first.timeLimit == std::chrono::minutes(5) && first.model == "agent-model");
    CHECK(first.conversation.empty() && agent.requests.at(1).conversation == "conversation-1");
    CHECK(contains(first.prompt, "Do not commit, push") && contains(first.prompt, ".ai-dashboard"));
    CHECK(contains(first.prompt, "already met:\n- Sign in\n"));
    CHECK(contains(first.prompt, "<plan>\n# Plan\n1. Build the shop.\n</plan>"));
    CHECK(contains(first.prompt, "<instructions>\nBuild a shop.\n</instructions>"));
    CHECK(contains(first.prompt, "\"title\": \"Shop\"") && !contains(first.prompt, "tests/cart.cmd"));
    CHECK(!contains(agent.requests.at(1).prompt, "<plan>") && contains(agent.requests.at(1).prompt, "next one"));
    CHECK(contains(agent.requests.at(1).prompt, "- tests/cart.cmd: if exist cart.txt"));
    std::string errors;
    for (const core::LogEntry &entry : log.entries())
        if (entry.kind == core::LogKind::Error)
            errors += entry.text + "\n";
    CHECK(contains(errors, ".ai-dashboard; they were put back") && contains(errors, "commits of its own"));

    // Problems and stopping end the work, with the app's files put back.
    git.commitAll("Pay so far", {});
    plan.benchmarks.clear();
    plan.allBenchmarks = true;
    agent.requests.clear();
    agent.work.push_back([&](const core::AgentRequest &) -> std::string {
        core::writeTextFile(project.benchmarksFile(), "{}");
        throw core::AgentError("The agent broke.");
    });
    options.commit = false;
    steps = core::Implementer(agent, project, plan, options).run({});
    CHECK(steps.size() == 1 && steps.at(0).outcome == Outcome::Failed && steps.at(0).problem == "The agent broke.");
    CHECK(steps.at(0).appFilesRestored && core::describe(steps.at(0)) == "Failed");
    agent.work.push_back([&](const core::AgentRequest &) -> std::string { throw core::Cancelled(); });
    steps = core::Implementer(agent, project, plan, options).run({});
    CHECK(steps.size() == 1 && steps.at(0).outcome == Outcome::Stopped);
    agent.work.push_back([&](const core::AgentRequest &) -> std::string { return "not json"; });
    steps = core::Implementer(agent, project, plan, options).run({});
    CHECK(steps.size() == 1 && contains(steps.at(0).problem, "could not be used"));
    file.refresh();
    CHECK(file.error().empty() && file.table({1, 0, 0}).benchmarks.size() == 5);
    CHECK(git.changes({}).empty()); // nothing was committed or left behind

    // Without commits, an implemented benchmark is still marked, not committed.
    agent.work.push_back([&](const core::AgentRequest &) {
        return implemented(R"([{"metric":"Takes cards","met":true,"how":"ok"}])");
    });
    agent.work.push_back([&](const core::AgentRequest &) {
        return implemented(R"([{"metric":"Something else","met":true,"how":"ok"}])");
    });
    steps = core::Implementer(agent, project, plan, options).run({});
    CHECK(steps.size() == 2 && steps.at(0).outcome == Outcome::Implemented && steps.at(0).commit.empty());
    CHECK(steps.at(1).outcome == Outcome::NotFinished);
    CHECK(steps.at(1).metrics.at(0).how == "not reported by the agent");
    CHECK(git.changes({}).size() == 1); // the metrics marked
    CHECK(core::describe(steps.at(0)) == "Implemented");

    // A done version cannot be implemented.
    file.refresh();
    table = file.table({1, 0, 0});
    for (core::Benchmark &benchmark : table.benchmarks)
        for (std::size_t i = 0; i < benchmark.metrics.size(); ++i)
            benchmark.setMet(i, true);
    for (core::Benchmark &benchmark : table.benchmarks)
        benchmark.done = benchmark.reviewed = benchmark.merged = true;
    table.done = true;
    file.save({1, 0, 0}, table);
    CHECK(contains(errorOf([&] { core::Implementer(agent, project, plan, options).run({}); }), "version is done"));
}

void testEvaluating(const fs::path &claudeProgram, const fs::path &agyProgram, const fs::path &dir)
{
    const fs::path project = dir / L"evaluate \x0645";
    fs::create_directories(project);
    std::vector<core::Benchmark> benchmarks = {{"Shop", {{"Lists products"}, {"Shows prices", true}}},
                                               {"Sign in", {{"Works", true}}}};
    benchmarks.at(0).id = "b-shop";
    benchmarks.at(1).id = "b-sign";
    core::Plan plan{{1, 0, 0}, "", "Shop", true, {}, {}, 0, "# Plan\n1. Build the shop.", ""};
    using Agent = std::pair<core::Agent *, fs::path>;
    core::ClaudeCode claude({[claudeProgram] { return claudeProgram; }, claudeProgram, {}});
    core::Antigravity agy({[agyProgram] { return agyProgram; }, agyProgram, {}});
    const Agent agents[] = {{&claude, claudeProgram}, {&agy, agyProgram}};
    for (const auto &[agent, program] : agents) {
        const fs::path calls = program.parent_path() / "calls.txt";
        retried([&] { fs::remove(calls); });
        core::writeTextFile(program.parent_path() / "mode.txt", "ready");
        const auto evaluation =
            core::Evaluator(*agent, project, "a-model").evaluate("Build \"a shop\"", plan, benchmarks, {});
        // Only real metrics, once each, in the benchmarks' order; none for Shows prices.
        CHECK(evaluation.verdicts.size() == 2);
        CHECK(evaluation.verdicts.at(0).benchmark == "b-shop" && evaluation.verdicts.at(0).metric == "Lists products");
        CHECK(evaluation.verdicts.at(0).met && evaluation.verdicts.at(0).reason == "shop.py lists them.");
        CHECK(evaluation.verdicts.at(1).metric == "Works" && !evaluation.verdicts.at(1).met);
        CHECK(evaluation.notes == "Payment needs a person to check.");
        const std::string log = core::readTextFile(calls);
        CHECK(contains(log, "Do not change, create or delete any files") && contains(log, "\"id\": \"b-shop\""));
        CHECK(contains(log, "\"Shows prices\"") && !contains(log, "\"met\": true")); // judged afresh
        CHECK(contains(log, "<plan>\n# Plan\n1. Build the shop.\n</plan>") && contains(log, "Build \"a shop\""));
        CHECK(contains(log, "[--model] [a-model]"));
        const std::u8string name = project.filename().u8string();
        CHECK(contains(log, std::string(name.begin(), name.end()) + "\n")); // it reads the project
        // Reading only: no editing tools, no commands.
        CHECK(!contains(log, "Edit") && !contains(log, "accept-edits") && !contains(log, "command(*)\"]}"));
    }
    CHECK(contains(core::readTextFile(claudeProgram.parent_path() / "calls.txt"), "[--tools] [Read,Glob,Grep]"));
    CHECK(contains(core::readTextFile(agyProgram.parent_path() / "calls.txt"), "request-review"));
    core::writeTextFile(claudeProgram.parent_path() / "mode.txt", "no-verdicts");
    CHECK(contains(errorOf([&] { core::Evaluator(claude, project).evaluate("", plan, benchmarks, {}); }),
                   "did not judge any of the plan's metrics. Only a person can check these."));
    core::writeTextFile(claudeProgram.parent_path() / "mode.txt", "ready");
    CHECK(fs::is_empty(project));

    // Applying them: only real changes, which clear checks when no longer met.
    core::BenchmarkTable table{false, benchmarks};
    table.benchmarks.at(1).done = true;
    const std::vector<core::Verdict> verdicts = {{"b-shop", "Lists products", true}, {"b-shop", "Shows prices", true},
                                                 {"b-sign", "Works", false}, {"b-gone", "x", true}};
    CHECK(core::applyVerdicts(table, verdicts) == 2);
    CHECK(table.benchmarks.at(0).metrics.at(0).met && !table.benchmarks.at(1).metrics.at(0).met);
    CHECK(!table.benchmarks.at(1).done);
    table.done = true;
    const std::vector<core::Verdict> again = {{"b-sign", "Works", true}};
    CHECK(core::applyVerdicts(table, again) == 0 && !table.benchmarks.at(1).metrics.at(0).met);
}

void testFullStack(const fs::path &dir)
{
    // Folder names from the title, in any language.
    CHECK(core::partFolder("My Shop", core::Part::Frontend) == "my-shop-frontend");
    CHECK(core::partFolder("  Shop_2 -- API! ", core::Part::Backend) == "shop-2-api-backend");
    CHECK(core::partFolder("\xD9\x85\xD8\xAA\xD8\xAC\xD8\xB1 One", core::Part::Frontend) ==
          "\xD9\x85\xD8\xAA\xD8\xAC\xD8\xB1-one-frontend");
    CHECK(core::partFolder("!!!", core::Part::Backend) == "project-backend");
    CHECK(core::titleProblem("My Shop") == std::nullopt);
    CHECK(core::titleProblem("  ").has_value() && core::titleProblem("a/b").has_value());
    CHECK(core::titleProblem("shop.").has_value() && core::titleProblem("con").has_value());
    CHECK(core::titleProblem("COM1.txt").has_value() && !core::titleProblem("Console").has_value());

    // Creating: the root, both parts with AGENTS.md and their own repositories.
    const fs::path parent = dir / L"full \x0645 stack";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, " My Shop ", gitProblem);
    CHECK(root == parent / "My Shop" && gitProblem.empty());
    const core::Project rootProject(root);
    const auto stack = core::fullStackOf(rootProject);
    CHECK(stack && stack->title == "My Shop" && stack->frontend == "my-shop-frontend" &&
          stack->backend == "my-shop-backend");
    CHECK(!core::partOf(rootProject) && !rootProject.versionControl());
    CHECK(!core::Git(root).isRepository({})); // only the parts are repositories
    const fs::path front = core::partPath(rootProject, *stack, core::Part::Frontend);
    const fs::path back = core::partPath(rootProject, *stack, core::Part::Backend);
    CHECK(front == root / "my-shop-frontend" && back == root / "my-shop-backend");
    for (const fs::path &part : {front, back}) {
        CHECK(fs::exists(part / ".git") && core::Project(part).versionControl());
        CHECK(!core::fullStackOf(core::Project(part)));
    }
    const auto frontPart = core::partOf(core::Project(front));
    CHECK(frontPart && frontPart->part == core::Part::Frontend && frontPart->other == "my-shop-backend" &&
          frontPart->title == "My Shop");
    CHECK(core::partOf(core::Project(back))->part == core::Part::Backend);
    CHECK(core::projectType(rootProject) == core::ProjectType::FullStackRoot);
    CHECK(core::projectType(core::Project(front)) == core::ProjectType::Frontend);
    CHECK(core::projectType(core::Project(back)) == core::ProjectType::Backend);
    CHECK(core::projectType(core::Project(parent)) == core::ProjectType::Plain);
    CHECK(core::typeName(core::ProjectType::Frontend) == "Frontend" && core::typeName(core::ProjectType::Plain).empty());
    const std::string agents = core::readTextFile(core::agentsFile(front));
    CHECK(agents.starts_with("# My Shop: Frontend\n"));
    CHECK(contains(agents, "The backend is a separate project in `../my-shop-backend`"));
    CHECK(contains(agents, "changes only the files in this folder. Do not change the backend"));
    CHECK(contains(agents, "## Summary") && core::summaryOf(agents).empty());
    // Always a new folder.
    CHECK(contains(errorOf([&] { core::createFullStack(parent, "My Shop", gitProblem); }), "already exists"));
    CHECK(contains(errorOf([&] { core::createFullStack(parent, "a|b", gitProblem); }), "cannot contain"));
    CHECK(contains(errorOf([&] { core::createFullStack(parent / "missing", "X", gitProblem); }), "does not exist"));

    // The summary: replaced in place, keeping the comment and what follows.
    std::string edited = core::withSummary(agents, "The frontend shows **products**.\n");
    CHECK(core::summaryOf(edited) == "The frontend shows **products**.");
    CHECK(contains(edited, "<!-- What the backend needs to know") && contains(edited, "## Rules for agents"));
    edited = core::withSummary(edited + "\n## Later\n\nKept.\n", "Second.");
    CHECK(core::summaryOf(edited) == "Second." && contains(edited, "## Later\n\nKept.\n"));
    CHECK(core::summaryOf(core::withSummary("# Mine\n", "Added.")) == "Added.");
    CHECK(core::summaryOf(core::withSummary(agents, " ")).empty());

    CHECK(!core::summaryUpdate(core::Project(back)));
    core::saveSummary(core::Project(back), "GET /products returns the list.", "abc123");
    const auto update = core::summaryUpdate(core::Project(back));
    CHECK(update && update->commit == "abc123" &&
          std::chrono::system_clock::now() - update->when < std::chrono::minutes(1));
    CHECK(core::summaryOf(core::readTextFile(core::agentsFile(back))) == "GET /products returns the list.");
    CHECK(core::Project(back).versionControl()); // other settings kept

    // What agents get: both parts' AGENTS.md, this part's marked.
    std::string names;
    const std::string context = core::sharedContext(front, &names);
    CHECK(contains(context, "This project is the frontend of the full stack project \"My Shop\""));
    CHECK(contains(context, "Do not read or change the backend's files"));
    CHECK(contains(context, "<agents-file part=\"frontend\" path=\"AGENTS.md\" this-project=\"yes\">\n# My Shop: Frontend"));
    CHECK(contains(context, "<agents-file part=\"backend\" path=\"../my-shop-backend/AGENTS.md\">"));
    CHECK(contains(context, "GET /products returns the list."));
    CHECK(names == "AGENTS.md, ../my-shop-backend/AGENTS.md");
    const std::string atRoot = core::sharedContext(root);
    CHECK(contains(atRoot, "root of the full stack project \"My Shop\"") &&
          contains(atRoot, "path=\"my-shop-frontend/AGENTS.md\"") && contains(atRoot, "GET /products"));
    CHECK(core::sharedContext(parent).empty());
    // Long files are cut; a missing one says so.
    core::writeTextFile(core::agentsFile(back), std::string(30000, 'x'));
    CHECK(contains(core::sharedContext(front), "was left out") && core::sharedContext(front).size() < 25000);
    fs::remove(core::agentsFile(back));
    CHECK(contains(core::sharedContext(front), "(This file is missing.)"));
}

void testSharedContext(const fs::path &fake, const fs::path &dir)
{
    const fs::path mode = fake.parent_path() / "mode.txt";
    const fs::path calls = fake.parent_path() / "calls.txt";
    const fs::path parent = dir / "shared-context";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, "Shop", gitProblem);
    const fs::path front = root / "shop-frontend";
    core::saveSummary(core::Project(root / "shop-backend"), "GET /products lists them.", "");
    core::AgentLog log;
    core::ClaudeCode claude({[fake] { return fake; }, fake, {}});
    claude.setLog(&log);
    const auto sentOnce = [&] {
        const std::string sent = core::readTextFile(calls);
        const auto first = sent.find("<full-stack-project>");
        return first != std::string::npos && sent.find("<full-stack-project>", first + 1) == std::string::npos &&
               contains(sent, "GET /products lists them.") && contains(sent, "this-project=\"yes\"");
    };
    std::vector<core::Benchmark> benchmarks = {{"Shop", {{"Lists products"}}}};
    benchmarks.at(0).id = "b-shop";
    const core::Plan plan{{1, 0, 0}, "", "P", true, {}, {}, 0, "# Plan", ""};

    // In the first message of each kind of work only, with or without reading.
    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "questions");
    core::BenchmarkGenerator generator(claude, front, false);
    generator.start("x", {}, {});
    generator.answer({{"Who will use the app?", "Me"}}, {});
    CHECK(sentOnce());
    core::writeTextFile(mode, "ready");
    retried([&] { fs::remove(calls); });
    core::PlanGenerator(claude, front, true).start("x", benchmarks, {});
    CHECK(sentOnce());
    retried([&] { fs::remove(calls); });
    core::TestWriter(claude, front, false).start("x", plan, benchmarks, {});
    CHECK(sentOnce());
    retried([&] { fs::remove(calls); });
    try {
        core::Evaluator(claude, front).evaluate("x", plan, benchmarks, {});
    } catch (const core::AgentError &) {
        // the stand-in's verdicts are for other benchmarks
    }
    CHECK(sentOnce());
    CHECK(std::any_of(log.entries().begin(), log.entries().end(), [](const core::LogEntry &entry) {
        return entry.text == "Shared with the agent, from the full stack project: AGENTS.md, ../shop-backend/AGENTS.md.";
    }));
    // The root gets both parts; a plain project gets nothing.
    retried([&] { fs::remove(calls); });
    core::PlanGenerator(claude, root, false).start("x", benchmarks, {});
    CHECK(contains(core::readTextFile(calls), "root of the full stack project \"Shop\""));
    retried([&] { fs::remove(calls); });
    core::PlanGenerator(claude, parent, false).start("x", benchmarks, {});
    CHECK(!contains(core::readTextFile(calls), "<full-stack-project>"));

    // Implementing: in the first message, with the rule to change this part only.
    ScriptedAgent agent;
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"summary":"","problem":"","metrics":[{"metric":"Works","met":true,"how":"x"}]})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"summary":"","problem":"","metrics":[{"metric":"Also","met":true,"how":"x"}]})");
    });
    const core::Project project(front);
    core::BenchmarkFile file(project);
    file.save({1, 0, 0}, {false, {{"One", {{"Works"}}}, {"Two", {{"Also"}}}}});
    core::Plan all{{1, 0, 0}, "", "All", true, {}, {}, 0, "# All", ""};
    core::ImplementOptions options{"", "", false};
    const auto steps = core::Implementer(agent, project, all, options).run({});
    CHECK(steps.size() == 2 && agent.requests.size() == 2);
    CHECK(contains(agent.requests.at(0).prompt, "Any change you make belongs in this frontend only."));
    CHECK(!contains(agent.requests.at(1).prompt, "<full-stack-project>"));
}

void testWritingSummaries(const fs::path &claudeProgram, const fs::path &agyProgram, const fs::path &dir)
{
    const fs::path parent = dir / L"summary \x0645";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, "Shop", gitProblem);
    const core::Project back(root / "shop-backend");
    core::ClaudeCode claude({[claudeProgram] { return claudeProgram; }, claudeProgram, {}});
    core::Antigravity agy({[agyProgram] { return agyProgram; }, agyProgram, {}});
    using Agent = std::pair<core::Agent *, fs::path>;
    const Agent agents[] = {{&claude, claudeProgram}, {&agy, agyProgram}};
    for (const auto &[agent, program] : agents) {
        const fs::path calls = program.parent_path() / "calls.txt";
        retried([&] { fs::remove(calls); });
        core::writeTextFile(program.parent_path() / "mode.txt", "ready");
        const std::string summary = core::SummaryWriter(*agent, back, "a-model").write("Mention \"auth\"", {});
        // Headings kept inside the section, except in code.
        CHECK(summary == "### API\n\n- `GET /products` lists them.\n\n```\n## not a heading\n```\n### Running\n\n`npm start`");
        const std::string log = core::readTextFile(calls);
        CHECK(contains(log, "The current folder is the backend of the full stack project \"Shop\""));
        CHECK(contains(log, "every endpoint") && contains(log, "Do not change, create or delete any files"));
        CHECK(contains(log, "<user-request>\nMention \"auth\"\n</user-request>") && !contains(log, "<current-summary>"));
        CHECK(!contains(log, "<full-stack-project>")); // this part only
        CHECK(contains(log, "[--model] [a-model]") && contains(log, "shop-backend\n"));
        CHECK(!contains(log, "accept-edits") && !contains(log, "command(*)\"]}"));
    }
    // Updating: the current summary is kept in mind; the frontend's rules differ.
    core::saveSummary(back, "GET /old", "");
    const fs::path calls = claudeProgram.parent_path() / "calls.txt";
    retried([&] { fs::remove(calls); });
    core::SummaryWriter(claude, back).write("", {});
    CHECK(contains(core::readTextFile(calls), "<current-summary>\nGET /old\n</current-summary>"));
    retried([&] { fs::remove(calls); });
    core::SummaryWriter(claude, core::Project(root / "shop-frontend")).write("", {});
    CHECK(contains(core::readTextFile(calls), "each request it makes"));
    core::writeTextFile(claudeProgram.parent_path() / "mode.txt", "no-summary");
    CHECK(contains(errorOf([&] { core::SummaryWriter(claude, back).write("", {}); }), "did not write a summary"));
    core::writeTextFile(claudeProgram.parent_path() / "mode.txt", "ready");
    CHECK(contains(errorOf([&] { core::SummaryWriter(claude, core::Project(root)).write("", {}); }),
                   "not a part of a full stack project"));
    CHECK(core::summaryOf(core::readTextFile(core::agentsFile(back.root()))) == "GET /old"); // not saved by it
}

void configureGit(const fs::path &folder)
{
    const fs::path program = core::Git::find();
    for (const auto &[key, value] : {std::pair{L"user.name", L"Test"}, std::pair{L"user.email", L"test@example.com"},
                                     std::pair{L"commit.gpgsign", L"false"}})
        core::runProcess(program, {L"-C", folder.wstring(), L"config", key, value}, {}, {});
}

void testFrontendTemplate(const fs::path &dir)
{
    if (core::Git::find().empty())
        return;
    // A template repository with two commits and its own AGENTS.md.
    const fs::path source = dir / L"template \x0645";
    fs::create_directories(source / "src" / "components");
    const core::Git templateGit(source);
    templateGit.init({});
    configureGit(source);
    core::writeTextFile(source / "package.json", "{\"name\":\"tpl\"}");
    templateGit.commitAll("First", {});
    core::writeTextFile(source / "src" / "components" / "Button.jsx", "export default function Button() {}");
    core::writeTextFile(source / "AGENTS.md", "# Template\n\nUse pnpm.\n");
    const std::string templateCommit = templateGit.commitAll("Second", {});

    const fs::path parent = dir / "template-stack";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, "Shop", gitProblem);
    const core::Project front(root / "shop-frontend");
    core::writeTextFile(front.root() / "old.txt", "mine");
    CHECK((core::ownFiles(front) == std::vector<std::string>{"old.txt"}));
    CHECK(!core::templateOf(front));

    // A template that cannot be cloned changes nothing.
    CHECK(contains(errorOf([&] { core::applyTemplate(front, (dir / "no-such-template").string(), {}); }),
                   "could not be cloned"));
    CHECK(fs::exists(front.root() / "old.txt") && fs::exists(front.root() / ".git"));
    CHECK(contains(errorOf([&] { core::applyTemplate(front, " ", {}); }), "Give the template"));

    // 1. Cloned without its history; the frontend's own files go, its AGENTS.md and settings stay.
    const std::string ourAgents = core::readTextFile(core::agentsFile(front.root()));
    const auto cloned = core::applyTemplate(front, source.string(), {});
    CHECK(cloned.commit == templateCommit && contains(cloned.agents, "Use pnpm."));
    CHECK(!fs::exists(front.root() / "old.txt"));
    CHECK(fs::exists(front.root() / "src" / "components" / "Button.jsx") && fs::exists(front.root() / "package.json"));
    CHECK(core::readTextFile(core::agentsFile(front.root())) == ourAgents);
    CHECK(core::partOf(front) && front.versionControl());
    const core::Git git(front.root());
    CHECK(git.isRepository({}) && git.head({}).empty()); // a new history, not yet committed
    CHECK((core::ownFiles(front) == std::vector<std::string>{"package.json", "src"}));

    // 2. The agent describes it, merging the template's AGENTS.md.
    ScriptedAgent agent;
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"templateNotes":"# Stack\n\nReact.\n\n## Components\n\n- `src/components/Button.jsx`"})");
    });
    const std::string notes = core::TemplateWriter(agent, front, "m").write(cloned.agents, {});
    CHECK(notes == "### Stack\n\nReact.\n\n### Components\n\n- `src/components/Button.jsx`");
    const core::AgentRequest &request = agent.requests.at(0);
    CHECK(request.allowReading && !request.allowWorking && request.folder == front.root() && request.model == "m");
    CHECK(contains(request.prompt, "<template-agents-file>\n# Template\n\nUse pnpm.\n</template-agents-file>"));
    CHECK(contains(request.prompt, "reusable components"));
    agent.work.push_back([](const core::AgentRequest &) { return std::string(R"({"templateNotes":" "})"); });
    CHECK(contains(errorOf([&] { core::TemplateWriter(agent, front).write("", {}); }), "did not describe"));

    core::saveTemplateNotes(front, notes);
    std::string agents = core::readTextFile(core::agentsFile(front.root()));
    CHECK(core::templateNotesOf(agents) == notes);
    CHECK(agents.find("## Template") < agents.find("## Summary") && agents.find("## Rules for agents") < agents.find("## Template"));
    CHECK(contains(agents, "Build on its components first"));
    const auto rule = agents.find("Build on its components first");
    CHECK(rule > agents.find("## Rules for agents") && rule < agents.find("## Template"));
    core::saveTemplateNotes(front, "Second notes.");
    agents = core::readTextFile(core::agentsFile(front.root()));
    CHECK(core::templateNotesOf(agents) == "Second notes." && !contains(agents, "React."));
    CHECK(agents.find("Build on its components first") == agents.rfind("Build on its components first"));
    CHECK(core::summaryOf(agents).empty() && contains(agents, "## Summary"));
    CHECK(contains(core::sharedContext(front.root()), "Build on its components first")); // every agent gets it

    // 3. The first commit, after AGENTS.md is written.
    configureGit(front.root());
    const std::string first = core::commitTemplate(front, source.string(), cloned.commit, {});
    CHECK(!first.empty() && git.head({}) == first && git.commitsSince("", {}) == 1 && git.changes({}).empty());
    const auto info = core::templateOf(front);
    CHECK(info && info->source == source.string() && info->commit == templateCommit);
    const fs::path program = core::Git::find();
    CHECK(contains(core::runProcess(program, {L"-C", front.root().wstring(), L"log", L"--format=%s"}, {}, {}).output,
                   "Initiate frontend repo from " + source.string()));

    // Built versions are remembered, in order, once each.
    CHECK(core::builtVersions(front).empty());
    core::markBuilt(front, {1, 1, 0});
    core::markBuilt(front, {1, 0, 0});
    core::markBuilt(front, {1, 1, 0});
    CHECK((core::builtVersions(front) == std::vector<core::Version>{{1, 0, 0}, {1, 1, 0}}));
    CHECK(core::templateOf(front)); // other settings kept
}

void testFrontendBuild(const fs::path &dir)
{
    const fs::path parent = dir / "build-stack";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, "Shop", gitProblem);
    const core::Project front(root / "shop-frontend"), back(root / "shop-backend");
    front.setVersionControl(false);
    {
        core::BenchmarkFile file(back);
        file.save({1, 1, 0}, {true, {{"Orders API", {{"POST /orders works", true}}, true, true, true}}});
        file.save({1, 0, 0}, {true, {{"Books API", {{"GET /books lists them", true}}, true, true, true}}});
        file.save({1, 2, 0}, {false, {{"Payments", {{"Takes cards"}}}}});
        back.saveInstructions({1, 0, 0}, "Serve the books.");
    }
    const auto versions = core::backendVersions(back);
    CHECK(versions.size() == 3 && versions.at(0).version == (core::Version{1, 0, 0}) && versions.at(0).done);
    CHECK(versions.at(0).instructions == "Serve the books." && versions.at(2).version == (core::Version{1, 2, 0}));
    CHECK(!versions.at(2).done && versions.at(0).benchmarks.at(0).title == "Books API");

    ScriptedAgent agent;
    core::AgentLog log;
    agent.setLog(&log);
    // V-1.0.0: benchmarks, a plan after a question, both implemented.
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"uiBenchmarks":[{"title":"Book list","metrics":["Shows every book"," "]},)"
                           R"({"title":" ","metrics":[]},{"title":"Book page","metrics":["Shows a book"]}]})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"questions":["Which router?"],"title":"","plan":""})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"questions":[],"title":"Books UI","plan":"# Books"})");
    });
    agent.work.push_back([](const core::AgentRequest &) { return implemented(R"([{"metric":"Shows every book","met":true,"how":"x"}])"); });
    agent.work.push_back([](const core::AgentRequest &) { return implemented(R"([{"metric":"Shows a book","met":true,"how":"x"}])"); });
    // V-1.1.0: not finished, so the build stops before V-1.2.0 would be tried.
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"uiBenchmarks":[{"title":"Order form","metrics":["Places an order"]}]})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"questions":[],"title":"","plan":"# Orders"})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return implemented(R"([{"metric":"Places an order","met":false,"how":"no API"}])", "The API refused it.");
    });

    const auto builds = core::FrontendBuilder(agent, front, back, {"m", false}).run(
        {{1, 0, 0}, {1, 1, 0}, {1, 2, 0}}, {});
    CHECK(agent.work.empty());
    CHECK(builds.size() == 2);
    CHECK(builds.at(0).version == (core::Version{1, 0, 0}) && builds.at(0).outcome == core::VersionBuild::Outcome::Built);
    CHECK(builds.at(0).benchmarks == 2 && builds.at(0).planTitle == "Books UI" && builds.at(0).steps.size() == 2);
    CHECK(core::describe(builds.at(0)) == "Built: 2 benchmarks implemented");
    CHECK(builds.at(1).outcome == core::VersionBuild::Outcome::NotFinished);
    CHECK(builds.at(1).planTitle == "Frontend for the backend's V-1.1.0");
    CHECK(core::describe(builds.at(1)) == "Not finished: 0 of 1 benchmark implemented");
    // Into the frontend versions of the same numbers.
    core::BenchmarkFile file(front);
    const auto table = file.table({1, 0, 0});
    CHECK(table.benchmarks.size() == 2 && table.benchmarks.at(0).title == "Book list" &&
          table.benchmarks.at(0).metrics.size() == 1 && table.benchmarks.at(0).metricsMet() && !table.done);
    CHECK(file.table({1, 1, 0}).benchmarks.at(0).title == "Order form" && file.table({1, 2, 0}).benchmarks.empty());
    CHECK(contains(front.loadInstructions({1, 0, 0}), "backend's V-1.0.0") &&
          contains(front.loadInstructions({1, 0, 0}), "Serve the books."));
    const auto plans = core::PlanStore(front).plans();
    CHECK(plans.size() == 2 && plans.at(1).title == "Books UI" && contains(plans.at(1).text, "# Books"));
    CHECK(plans.at(1).allBenchmarks && plans.at(1).version == (core::Version{1, 0, 0}));
    CHECK((core::builtVersions(front) == std::vector<core::Version>{{1, 0, 0}}));
    // What the agent was given: the backend's benchmarks and summary, never its folder.
    const std::string &first = agent.requests.at(0).prompt;
    CHECK(contains(first, "GET /books lists them") && contains(first, "<backend-instructions>\nServe the books."));
    CHECK(contains(first, "<full-stack-project>") && agent.requests.at(0).folder == front.root());
    CHECK(agent.requests.at(0).allowReading && !agent.requests.at(0).allowWorking);
    CHECK(contains(agent.requests.at(2).prompt, "Which router?")); // answered: left to the agent
    CHECK(agent.requests.at(3).allowWorking);
    for (const core::AgentRequest &request : agent.requests)
        CHECK(request.folder == front.root());

    // Again: V-1.0.0 is skipped as built, and only done backend versions are built.
    agent.requests.clear();
    // V-1.1.0 keeps its benchmark; the agent adds none, then it is finished.
    agent.work.push_back([](const core::AgentRequest &) { return std::string(R"({"uiBenchmarks":[]})"); });
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"questions":[],"title":"Orders UI","plan":"# Orders again"})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return implemented(R"([{"metric":"Places an order","met":true,"how":"x"}])");
    });
    const auto again = core::FrontendBuilder(agent, front, back, {}).run({{1, 0, 0}, {1, 1, 0}, {1, 2, 0}}, {});
    CHECK(agent.work.empty() && again.size() == 3);
    CHECK(again.at(0).outcome == core::VersionBuild::Outcome::Skipped && again.at(0).problem == "already built");
    CHECK(again.at(1).outcome == core::VersionBuild::Outcome::Built && again.at(1).benchmarks == 0);
    CHECK(contains(agent.requests.at(0).prompt, "Order form")); // what the frontend has so far
    CHECK(again.at(2).outcome == core::VersionBuild::Outcome::Skipped && again.at(2).problem == "not done in the backend");
    CHECK((core::builtVersions(front) == std::vector<core::Version>{{1, 0, 0}, {1, 1, 0}}));
    CHECK(std::any_of(log.entries().begin(), log.entries().end(), [](const core::LogEntry &entry) {
        return entry.text == "The frontend for the backend's V-1.0.0: Built: 2 benchmarks implemented.";
    }));
}

void testBackendDocs(const fs::path &dir)
{
    using Outcome = core::SnapshotResult::Outcome;
    using core::BackendDoc;
    if (core::Git::find().empty())
        return;
    const fs::path parent = dir / "docs-stack";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, "Shop", gitProblem);
    const core::Project front(root / "shop-frontend"), back(root / "shop-backend");
    configureGit(back.root());
    core::Git(back.root()).commitAll("Start", {});
    CHECK(core::currentVersion(back) == (core::Version{0, 0, 1}));
    {
        core::BenchmarkFile file(back);
        file.save({1, 0, 0}, {true, {{"Books API", {{"GET /api/books lists them", true}}, true, true, true}}});
    }
    core::Git(back.root()).commitAll("Benchmarks", {});
    CHECK(core::currentVersion(back) == (core::Version{1, 0, 0}));
    CHECK(!core::hasDoc(back, BackendDoc::Schema) && core::snapshotVersions(back, BackendDoc::Schema).empty());
    // Agents in the backend keep the schema, and are told to start it.
    CHECK(contains(core::docRules(back), "Keep db-schema.json up to date") &&
          contains(core::docRules(back), "If there is none yet") && !contains(core::docRules(back), "openapi"));
    CHECK(core::docRules(front).empty() && core::docRules(core::Project(root)).empty());

    // The agent reads the schema.
    ScriptedAgent agent;
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"database":" SQLite ","tables":[{"name":"books","columns":[)"
                           R"({"name":"id","type":"INTEGER","primaryKey":true,"nullable":false,"unique":false,"default":"","referencesTable":"","referencesColumn":""},)"
                           R"({"name":"","type":"X","primaryKey":false,"nullable":true,"unique":false,"default":"","referencesTable":"","referencesColumn":""},)"
                           R"({"name":"author_id","type":"INTEGER","primaryKey":false,"nullable":true,"unique":false,"default":"","referencesTable":"authors","referencesColumn":"id"}]},)"
                           R"({"name":" ","columns":[]}]})");
    });
    const core::DbSchema schema = core::SchemaReader(agent, back, "m").read(std::nullopt, {});
    CHECK(schema.database == "SQLite" && schema.tables.size() == 1 && schema.tables.at(0).columns.size() == 2);
    CHECK(schema.tables.at(0).columns.at(1).references == (core::ColumnRef{"authors", "id"}));
    const core::AgentRequest &asked = agent.requests.at(0);
    CHECK(asked.folder == back.root() && asked.allowReading && !asked.allowWorking && asked.model == "m");
    CHECK(contains(asked.prompt, "<full-stack-project>") && !contains(asked.prompt, "<current-schema>"));
    agent.work.push_back([](const core::AgentRequest &) { return std::string(R"({"tables":3})"); });
    CHECK(contains(errorOf([&] { core::SchemaReader(agent, back).read(schema, {}); }), "could not be used"));
    CHECK(contains(agent.requests.at(1).prompt, "<current-schema>") && contains(agent.requests.at(1).prompt, "author_id"));

    // Saved: the file, V-1.0.0's snapshot and the rule, in a commit of their own.
    core::writeTextFile(back.root() / "notes.txt", "mine");
    const std::string commit =
        core::saveDoc(back, BackendDoc::Schema, {1, 0, 0}, core::schemaText(schema), true, {});
    CHECK(!commit.empty());
    CHECK(core::parseSchema(core::readTextFile(core::docPath(back, BackendDoc::Schema))) == schema);
    CHECK(core::readSnapshot(back, BackendDoc::Schema, {1, 0, 0}) == core::readTextFile(back.root() / "db-schema.json"));
    CHECK(contains(core::readTextFile(core::agentsFile(back.root())), core::docRule(BackendDoc::Schema)));
    CHECK((core::Git(back.root()).changes({}) == std::vector<std::string>{"?? notes.txt"}));
    CHECK(!contains(core::docRules(back), "If there is none yet"));
    CHECK(contains(errorOf([&] { core::saveDoc(back, BackendDoc::Schema, {1, 0, 0}, "{}", false, {}); }),
                   "The schema could not be used."));

    // Snapshots follow the file, per version.
    CHECK(core::takeSnapshot(back, BackendDoc::Schema, {1, 0, 0}).outcome == Outcome::Unchanged);
    CHECK(core::takeSnapshot(back, BackendDoc::OpenApi, {1, 0, 0}).outcome == Outcome::NoFile);
    core::DbSchema next = schema;
    next.tables.push_back({"authors", {{"id", "INTEGER", true, false}}});
    core::writeTextFile(core::docPath(back, BackendDoc::Schema), core::schemaText(next));
    CHECK(core::takeSnapshot(back, BackendDoc::Schema, {1, 1, 0}).outcome == Outcome::Saved);
    CHECK((core::snapshotVersions(back, BackendDoc::Schema) == std::vector<core::Version>{{1, 0, 0}, {1, 1, 0}}));
    CHECK(core::previousSnapshot(back, BackendDoc::Schema, {1, 1, 0}) == (core::Version{1, 0, 0}));
    CHECK(!core::previousSnapshot(back, BackendDoc::Schema, {1, 0, 0}));
    CHECK(core::parseSchema(*core::readSnapshot(back, BackendDoc::Schema, {1, 0, 0})) == schema); // kept
    core::writeTextFile(core::docPath(back, BackendDoc::Schema), "{ not json");
    const auto invalid = core::takeSnapshot(back, BackendDoc::Schema, {1, 1, 0});
    CHECK(invalid.outcome == Outcome::Invalid && invalid.problem == "It is not valid JSON.");
    CHECK(core::parseSchema(*core::readSnapshot(back, BackendDoc::Schema, {1, 1, 0})) == next);
    core::writeTextFile(core::docPath(back, BackendDoc::Schema), core::schemaText(next));

    // OpenAPI: written by the agent, from a fenced reply.
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"document":"```json\n{\"openapi\":\"3.1.0\",\"info\":{\"title\":\"Shop\",)"
                           R"(\"version\":\"1.0.0\"},\"paths\":{\"/api/books\":{\"get\":{\"summary\":\"List the books\"}}}}\n```"})");
    });
    const std::string api = core::OpenApiWriter(agent, back).write("", {});
    CHECK(core::parseOpenApi(api).endpoints.size() == 1 && api.starts_with("{\n  \"openapi\""));
    CHECK(!contains(agent.requests.back().prompt, "<current-document>") && !agent.requests.back().allowWorking);
    agent.work.push_back([](const core::AgentRequest &) { return std::string(R"({"document":"{\"openapi\":\"2.0\"}"})"); });
    CHECK(contains(errorOf([&] { core::OpenApiWriter(agent, back).write(api, {}); }), "OpenAPI 3 version"));
    CHECK(contains(agent.requests.back().prompt, "<current-document>\n{"));
    core::saveDoc(back, BackendDoc::OpenApi, {1, 0, 0}, api, true, {});
    CHECK(core::hasDoc(back, BackendDoc::OpenApi) && contains(core::docRules(back), "Keep openapi.json up to date"));
    CHECK(contains(core::readTextFile(core::agentsFile(back.root())), core::docRule(BackendDoc::OpenApi)));
    // The schema's change above is not part of that commit.
    CHECK(contains(core::Git(back.root()).changes({}).at(0), "db-schema.json") ||
          contains(core::Git(back.root()).changes({}).at(1), "db-schema.json"));
    core::Git(back.root()).commitAll("Schema", {});

    // An agent implementing a plan in the backend keeps them, and the app
    // saves them as the version's snapshots, in the benchmark's commit.
    back.setVersionControl(true);
    {
        core::BenchmarkFile file(back);
        file.save({1, 2, 0}, {false, {{"Orders", {{"Takes orders"}}}}});
    }
    core::Plan plan{{1, 2, 0}, "", "Orders", true, {}, {}, 0, "# Orders", ""};
    core::PlanStore(back).save(plan);
    core::Git(back.root()).commitAll("Plan", {});
    core::AgentLog log;
    const auto loggedIn = [&](core::LogKind kind) {
        std::string text;
        for (const core::LogEntry &entry : log.entries())
            if (entry.kind == kind)
                text += entry.text + "\n";
        return text;
    };
    agent.setLog(&log);
    agent.work.push_back([&](const core::AgentRequest &) {
        core::DbSchema withOrders = next;
        withOrders.tables.push_back({"orders", {{"id", "INTEGER", true, false}}});
        core::writeTextFile(back.root() / "db-schema.json", core::schemaText(withOrders));
        core::writeTextFile(back.root() / "openapi.json", "broken");
        return implemented(R"([{"metric":"Takes orders","met":true,"how":"x"}])");
    });
    const auto steps = core::Implementer(agent, back, plan, {"", "", true}).run({});
    CHECK(steps.size() == 1 && steps.at(0).outcome == core::ImplementStep::Outcome::Implemented);
    CHECK(contains(agent.requests.back().prompt, "Keep db-schema.json up to date") &&
          contains(agent.requests.back().prompt, "Keep openapi.json up to date"));
    CHECK(core::parseSchema(*core::readSnapshot(back, BackendDoc::Schema, {1, 2, 0})).tables.size() == 3);
    CHECK(!core::readSnapshot(back, BackendDoc::OpenApi, {1, 2, 0}));
    CHECK(contains(loggedIn(core::LogKind::Info), "db-schema.json changed: saved as V-1.2.0's snapshot."));
    CHECK(contains(loggedIn(core::LogKind::Error), "openapi.json could not be used"));
    CHECK(core::Git(back.root()).changes({}).empty());
    agent.setLog(nullptr);

    // The frontend build gives the agent the backend's OpenAPI as of the version.
    agent.requests.clear();
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"uiBenchmarks":[{"title":"Book list","metrics":["Shows the books"]}]})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"questions":[],"title":"","plan":"# Books"})");
    });
    agent.work.push_back([](const core::AgentRequest &) {
        return implemented(R"([{"metric":"Shows the books","met":true,"how":"x"}])");
    });
    front.setVersionControl(false);
    core::FrontendBuilder(agent, front, back, {}).run({{1, 0, 0}}, {});
    CHECK(contains(agent.requests.at(0).prompt, "<backend-openapi>") &&
          contains(agent.requests.at(0).prompt, "List the books"));
    CHECK(contains(front.loadInstructions({1, 0, 0}), "- GET /api/books: List the books"));
}

void testArchitecture(const fs::path &dir)
{
    const fs::path parent = dir / "architecture-stack";
    fs::create_directories(parent);
    std::string gitProblem;
    const fs::path root = core::createFullStack(parent, "Shop", gitProblem);
    const core::Project front(root / "shop-frontend"), back(root / "shop-backend");
    // The root, found from itself and from both parts.
    for (const core::Project &project : {core::Project(root), front, back})
        CHECK(core::fullStackRoot(project) == root);
    CHECK(!core::fullStackRoot(core::Project(parent)));
    const fs::path moved = dir / "moved-backend";
    fs::create_directories(moved / ".ai-dashboard");
    fs::copy_file(back.settingsFile(), moved / ".ai-dashboard" / "project.json");
    CHECK(!core::fullStackRoot(core::Project(moved)));

    ScriptedAgent agent;
    agent.work.push_back([](const core::AgentRequest &) {
        return std::string(R"({"nodes":[{"id":"web","label":"Web","kind":"frontend","group":"frontend","technology":""},)"
                           R"({"id":"api","label":"API","kind":"service","group":"backend","technology":"Flask"}],)"
                           R"("edges":[{"from":"web","to":"api","label":"REST"},{"from":"web","to":"x","label":""}]})");
    });
    const core::Architecture architecture = core::ArchitectureReader(agent, root, "m").read({});
    CHECK(architecture.nodes.size() == 2 && architecture.edges.size() == 1);
    const core::AgentRequest &asked = agent.requests.at(0);
    CHECK(asked.folder == root && asked.allowReading && !asked.allowWorking && asked.model == "m");
    CHECK(contains(asked.prompt, "shop-frontend/") && contains(asked.prompt, "shop-backend/"));
    agent.work.push_back([](const core::AgentRequest &) { return std::string(R"({"nodes":[],"edges":[]})"); });
    CHECK(contains(errorOf([&] { core::ArchitectureReader(agent, root).read({}); }), "no components"));
    CHECK(contains(errorOf([&] { core::ArchitectureReader(agent, back.root()).read({}); }), "not a full stack project"));

    CHECK(!core::loadArchitecture(root));
    const auto before = std::chrono::system_clock::now() - std::chrono::seconds(2);
    core::saveArchitecture(root, architecture);
    const auto saved = core::loadArchitecture(root);
    CHECK(saved && saved->architecture == architecture && saved->when >= before);
}

void testRunningTests(const fs::path &dir)
{
    const fs::path root = dir / L"run \x0645 tests";
    fs::create_directories(root / "tests");
    const core::Project project(root);
    for (const char *name : {"pass.cmd", "fail.cmd", "quoted.cmd", "slow.cmd"})
        core::writeTextFile(root / "tests" / name, "rem");
    core::Plan plan;
    plan.version = {1, 0, 0};
    plan.tests = {
        {"tests/pass.cmd", "echo passing & if exist tests\\pass.cmd (exit 0) else (exit 1)", {{"b-1", "First"}, {"b-2", "Shared"}}},
        {"tests/fail.cmd", "echo failing 1>&2 & exit 3", {{"b-2", "Shared"}, {"b-2", "Only failed"}}},
        {"tests/quoted.cmd", R"(if "a b"=="a b" (exit 0) else (exit 1))", {{"b-3", "Quoted"}}},
        {"tests/gone.cmd", "exit 0", {{"b-1", "Missing file"}}},
        {"tests/slow.cmd", "ping -n 30 127.0.0.1 >nul", {{"b-3", "Slow"}}},
        {"../outside.cmd", "exit 0", {{"b-1", "Outside"}}},
    };
    core::AgentLog log;
    const auto results = core::runTests(project, plan, &log, {}, std::chrono::seconds(3));
    using Outcome = core::TestResult::Outcome;
    CHECK(results.size() == 6);
    CHECK(results.at(0).outcome == Outcome::Passed);
    CHECK(results.at(1).outcome == Outcome::Failed && results.at(1).exitCode == 3);
    CHECK(results.at(2).outcome == Outcome::Passed); // the command reaches cmd.exe as it was written
    CHECK(results.at(3).outcome == Outcome::Missing);
    CHECK(results.at(4).outcome == Outcome::Failed && !results.at(4).problem.empty()); // too slow
    CHECK(results.at(5).outcome == Outcome::Missing);
    std::string raw, info, errors;
    for (const core::LogEntry &entry : log.entries())
        (entry.kind == core::LogKind::Raw ? raw : entry.kind == core::LogKind::Error ? errors : info) += entry.text + "\n";
    CHECK(contains(raw, "passing") && contains(raw, "failing")); // in the project folder, or it would fail
    CHECK(contains(info, "Running tests/pass.cmd: echo passing") && contains(info, "tests/pass.cmd passed in"));
    CHECK(contains(errors, "tests/fail.cmd failed, with exit code 3") && contains(errors, "tests/gone.cmd is missing"));

    // Met only where every test that checks a metric passed.
    core::BenchmarkTable table{false, {{"One", {{"First"}, {"Missing file", true}, {"Other", true}}, false},
                                       {"Two", {{"Shared", true}, {"Only failed", true}}, true},
                                       {"Three", {{"Quoted"}, {"Slow", true}}}}};
    table.benchmarks.at(0).id = "b-1";
    table.benchmarks.at(1).id = "b-2";
    table.benchmarks.at(2).id = "b-3";
    const auto changes = core::applyResults(table, results);
    const auto &rows = table.benchmarks;
    CHECK(rows.at(0).metrics.at(0).met && rows.at(0).metrics.at(1).met && rows.at(0).metrics.at(2).met);
    CHECK(!rows.at(1).metrics.at(0).met && !rows.at(1).metrics.at(1).met && !rows.at(1).done);
    CHECK(rows.at(2).metrics.at(0).met && !rows.at(2).metrics.at(1).met);
    CHECK(changes.size() == 5 && changes.at(0).benchmark == "One" && changes.at(0).met);
    // A version that is done is not changed.
    core::BenchmarkTable done{true, {{"Two", {{"Shared", true}}, true, true, true}}};
    done.benchmarks.at(0).id = "b-2";
    CHECK(core::applyResults(done, results).size() == 1 && done.benchmarks.at(0).metrics.at(0).met);

    // Stopping ends the running command.
    core::Plan slow;
    slow.tests = {plan.tests.at(4)};
    CHECK(cancels([&](std::stop_token stop) { core::runTests(project, slow, nullptr, stop); }));
}

} // namespace

int wmain(int, wchar_t **argv)
{
    const fs::path dir = fs::temp_directory_path() / ("dashboard-agent-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir / "fake");
    const fs::path fake = dir / "fake" / "claude.exe";
    fs::copy_file(fs::absolute(argv[0]).parent_path() / "fake" / "claude.exe", fake);
    testTimes();
    testTestPaths();
    testRunningTests(dir);
    testGit(dir);
    testImplementing(dir);
    testFullStack(dir);
    testFrontendTemplate(dir);
    testFrontendBuild(dir);
    testBackendDocs(dir);
    testArchitecture(dir);
    testProcess(fake);
    testSetup(fake, dir);
    testGenerating(fake, dir);
    testWritingTests(fake, dir);
    testSharedContext(fake, dir);

    fs::create_directories(dir / "fake-agy");
    const fs::path agy = dir / "fake-agy" / "agy.exe";
    fs::copy_file(fs::absolute(argv[0]).parent_path() / "fake" / "agy.exe", agy);
    testAntigravitySetup(agy, dir);
    testAntigravityGenerating(agy, dir);
    testEvaluating(fake, agy, dir);
    testWritingSummaries(fake, agy, dir);
    removeTree(dir);
    std::cout << (g_failures ? "FAILED\n" : "All agent tests passed\n");
    return g_failures ? 1 : 0;
}
