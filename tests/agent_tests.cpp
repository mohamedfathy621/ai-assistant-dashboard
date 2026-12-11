#include "check.h"
#include "core/BenchmarkGenerator.h"
#include "core/ClaudeCode.h"
#include "core/Process.h"
#include "core/TextFile.h"

#include <windows.h>

#include <functional>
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

    core::writeTextFile(program.parent_path() / "mode.txt", "broken");
    CHECK(claude.status({}).state == AgentState::Problem);
    CHECK(contains(claude.status({}).detail, "Something is wrong"));
}

void testGenerating(const fs::path &fake, const fs::path &dir)
{
    const fs::path mode = fake.parent_path() / "mode.txt";
    const fs::path calls = fake.parent_path() / "calls.txt";
    const fs::path project = dir / L"my \x0645 project";
    fs::create_directories(project);
    core::ClaudeCode claude({[fake] { return fake; }, fake, {}});

    // Questions, answers, then feedback, all in one conversation.
    core::writeTextFile(mode, "questions");
    core::BenchmarkGenerator closed(claude, project, false);
    auto proposal = closed.start("Build \"a shop\"", {{"Existing one", "m"}}, {});
    CHECK(proposal.questions.size() == 2 && proposal.benchmarks.empty());
    proposal = closed.answer({{"Who will use the app?", "Students"}, {"Which languages?", " "}}, {});
    CHECK(proposal.questions.empty() && proposal.benchmarks.size() == 2);
    proposal = closed.revise("Split it", {proposal.benchmarks.at(0)}, {});
    CHECK(proposal.benchmarks.at(0).title == "Revised benchmark");

    std::string log = core::readTextFile(calls);
    CHECK(contains(log, "Build \"a shop\"") && contains(log, "Existing one"));
    CHECK(contains(log, "Answer: Students") && contains(log, "you decide"));
    CHECK(contains(log, "Split it") && contains(log, "Users can sign in"));
    CHECK(contains(log, "[--resume] [session-1]"));
    CHECK(contains(log, "[--safe-mode] [--restricted] [--strict-mcp-config]"));
    // Without permission, the agent has no tools and does not see the folder.
    CHECK(contains(log, "[--tools] []") && !contains(log, "[Read,Glob,Grep]"));
    CHECK(!contains(log, "my "));

    retried([&] { fs::remove(calls); });
    core::writeTextFile(mode, "ready");
    core::BenchmarkGenerator open(claude, project, true);
    CHECK(open.start("x", {}, {}).benchmarks.size() == 2);
    log = core::readTextFile(calls);
    CHECK(contains(log, "[--tools] [Read,Glob,Grep]"));
    const std::u8string name = project.filename().u8string();
    CHECK(contains(log, std::string(name.begin(), name.end()) + "\n"));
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

} // namespace

int wmain(int, wchar_t **argv)
{
    const fs::path dir = fs::temp_directory_path() / ("dashboard-agent-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir / "fake");
    const fs::path fake = dir / "fake" / "claude.exe";
    fs::copy_file(fs::absolute(argv[0]).parent_path() / "fake" / "claude.exe", fake);
    testProcess(fake);
    testSetup(fake, dir);
    testGenerating(fake, dir);
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (g_failures ? "FAILED\n" : "All agent tests passed\n");
    return g_failures ? 1 : 0;
}
