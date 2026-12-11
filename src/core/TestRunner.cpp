#include "core/TestRunner.h"

#include "core/CommandLineAgent.h"
#include "core/Process.h"
#include "core/TestWriter.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <system_error>

namespace fs = std::filesystem;

namespace core {
namespace {

fs::path commandProcessor()
{
    wchar_t folder[MAX_PATH] = {};
    const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    return length > 0 && length < MAX_PATH ? fs::path(folder) / L"cmd.exe" : fs::path(L"cmd.exe");
}

std::wstring wide(const std::string &text)
{
    const std::u8string utf8(text.begin(), text.end());
    return fs::path(utf8).wstring();
}

bool isUtf8(const std::string &text)
{
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr,
                               0) > 0 ||
           text.empty();
}

// Console programs often print in the console's code page rather than UTF-8.
std::string asUtf8(const std::string &line)
{
    if (isUtf8(line))
        return line;
    const int size = MultiByteToWideChar(CP_OEMCP, 0, line.data(), static_cast<int>(line.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_OEMCP, 0, line.data(), static_cast<int>(line.size()), wide.data(), size);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, utf8.data(), bytes, nullptr, nullptr);
    return utf8;
}

void write(AgentLog *log, LogKind kind, const std::string &text)
{
    if (log)
        log->write(kind, text);
}

} // namespace

std::vector<TestResult> runTests(const Project &project, const Plan &plan, AgentLog *log, std::stop_token stop,
                                 std::chrono::milliseconds timeout)
{
    project.requireFolder();
    std::vector<TestResult> results;
    for (const PlanTest &test : plan.tests) {
        if (stop.stop_requested())
            throw Cancelled();
        TestResult result{test};
        const auto path = safeTestPath(test.file);
        std::error_code ec;
        if (!path || !fs::is_regular_file(project.root() / fs::path(std::u8string(path->begin(), path->end())), ec)) {
            result.outcome = TestResult::Outcome::Missing;
            result.problem = "The file " + test.file + " is missing.";
            write(log, LogKind::Error, result.problem + " Its test was not run.");
            results.push_back(std::move(result));
            continue;
        }
        if (test.command.empty() || test.command.find_first_of("\r\n") != std::string::npos) {
            result.problem = "It has no command to run.";
            write(log, LogKind::Error, test.file + ": " + result.problem);
            results.push_back(std::move(result));
            continue;
        }

        write(log, LogKind::Info, "Running " + test.file + ": " + test.command);
        ProcessOptions options;
        options.folder = project.root();
        options.timeout = timeout;
        // cmd.exe reads the rest of its command line as it is.
        options.rawArguments = L"/d /s /c \"" + wide(test.command) + L"\"";
        options.onLine = [log](const std::string &line, bool) { write(log, LogKind::Raw, asUtf8(line)); };
        const auto begin = std::chrono::steady_clock::now();
        try {
            const ProcessResult run = runProcess(commandProcessor(), {}, options, stop);
            result.exitCode = run.exitCode;
            result.outcome = run.exitCode == 0 ? TestResult::Outcome::Passed : TestResult::Outcome::Failed;
        } catch (const Cancelled &) {
            write(log, LogKind::Info, "Stopped.");
            throw;
        } catch (const std::runtime_error &error) {
            result.outcome = TestResult::Outcome::Failed;
            result.problem = error.what();
        }
        const std::string time = cli::duration(std::chrono::steady_clock::now() - begin);
        if (result.outcome == TestResult::Outcome::Passed)
            write(log, LogKind::Info, test.file + " passed in " + time + ".");
        else if (!result.problem.empty())
            write(log, LogKind::Error, test.file + " failed: " + result.problem);
        else
            write(log, LogKind::Error,
                  test.file + " failed, with exit code " + std::to_string(result.exitCode) + ", in " + time + ".");
        results.push_back(std::move(result));
    }
    return results;
}

std::vector<MetricChange> applyResults(BenchmarkTable &table, const std::vector<TestResult> &results)
{
    // Every test that checks a metric must pass for it to be met.
    std::map<std::pair<std::string, std::string>, bool> found;
    for (const TestResult &result : results) {
        if (result.outcome != TestResult::Outcome::Passed && result.outcome != TestResult::Outcome::Failed)
            continue;
        for (const MetricRef &ref : result.test.metrics) {
            const auto key = std::make_pair(ref.benchmark, ref.metric);
            const bool passed = result.outcome == TestResult::Outcome::Passed;
            const auto at = found.find(key);
            found[key] = (at == found.end() ? true : at->second) && passed;
        }
    }
    std::vector<MetricChange> changes;
    for (Benchmark &benchmark : table.benchmarks) {
        for (std::size_t i = 0; i < benchmark.metrics.size(); ++i) {
            const auto at = found.find({benchmark.id, benchmark.metrics[i].text});
            if (at == found.end())
                continue;
            if (!table.done) // its benchmarks are locked
                benchmark.setMet(i, at->second);
            changes.push_back({benchmark.title, benchmark.metrics[i].text, at->second});
        }
    }
    return changes;
}

} // namespace core
