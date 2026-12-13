#pragma once

#include "core/Benchmarks.h"

#include <wx/string.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class AgentBar;
class wxWindow;

struct GenerateRequest {
    std::filesystem::path folder;
    std::string version;
    std::string instructions;
    std::vector<core::Benchmark> existing;
    // A plan of action to suggest benchmarks for, instead of the instructions.
    std::string plan{};
    std::string planTitle{};
    // The plan's benchmarks that those added replace, which are left out of
    // existing, and those that stay because another plan links to them too.
    std::vector<core::Benchmark> replacing{};
    std::vector<core::Benchmark> keeping{};
};

// The review window's note on what the new benchmarks replace, for tests.
inline constexpr const char *kReplacingNoteName = "replacing-note";

// Lets the agent suggest benchmarks: shows its questions one at a time, then the
// suggestions, which the user can select from or ask to have changed. Nothing is
// saved until the user accepts; accept then returns an error message, or "" if
// the benchmarks were saved. allowReading holds the user's last choice.
void GenerateBenchmarks(wxWindow *parent, AgentBar &agentBar, const GenerateRequest &request, bool &allowReading,
                        const std::function<wxString(const std::vector<core::Benchmark> &)> &accept);
