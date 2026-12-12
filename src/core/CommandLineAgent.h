#pragma once

#include "core/Agent.h"
#include "core/Process.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Shared by the agents that are driven through a command-line program.
namespace core::cli {

// Where the program is and how to install it. Tests replace the real ones.
struct Setup {
    // Returns the path of the program, or an empty path.
    std::function<std::filesystem::path()> find;
    std::filesystem::path installer;
    std::vector<std::wstring> installerArguments;
};

std::wstring variable(const wchar_t *name);
bool isFile(const std::filesystem::path &file);

// Looks for one of the given relative paths in each folder on PATH. Skips
// WindowsApps, where Store apps put shortcuts with the same names.
std::filesystem::path findOnPath(const std::vector<std::filesystem::path> &candidates);

// Runs "irm <url> | iex" in Windows PowerShell, the way the providers' own
// install instructions do.
Setup powerShellInstaller(std::function<std::filesystem::path()> find, const std::wstring &url);

// A folder with nothing in it, for agents that must not see the project.
std::filesystem::path emptyFolder();

// The folder's path with full names, not short ones such as "C:\USERS\MOHAME~1".
// Agents that keep their file tools inside their folder compare paths, and a
// short name would put every file in it outside. Unchanged if it cannot be found.
std::filesystem::path fullPath(const std::filesystem::path &folder);

// Program output that can be shown to the user, shortened; "" if there is none.
std::string readable(const std::string &bytes);
// The best description of a failed run.
std::string failureText(const ProcessResult &result);

// Runs the program like runProcess, and writes each line it prints to the log
// as it comes, if there is a log. Each line of standard output also goes to
// onOutputLine, if given, from another thread.
ProcessResult runReported(AgentLog *log, const std::filesystem::path &program,
                          const std::vector<std::wstring> &arguments, ProcessOptions options, std::stop_token stop,
                          std::function<void(const std::string &line)> onOutputLine = {});

// The log's first line about a request: who works where, with which model.
std::string startText(const std::string &agent, const AgentRequest &request, const std::filesystem::path &folder);

// "1 minute 5 seconds" style, for the log.
std::string duration(std::chrono::steady_clock::duration time);

// An ISO 8601 time such as 2026-12-11T21:50:00.5+00:00 or 2026-12-18T03:11:19Z.
std::optional<std::chrono::system_clock::time_point> parseTime(const std::string &text);

} // namespace core::cli
