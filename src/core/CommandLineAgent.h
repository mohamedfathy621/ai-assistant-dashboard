#pragma once

#include "core/Process.h"

#include <filesystem>
#include <functional>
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

// Program output that can be shown to the user, shortened; "" if there is none.
std::string readable(const std::string &bytes);
// The best description of a failed run.
std::string failureText(const ProcessResult &result);

} // namespace core::cli
