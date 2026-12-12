#pragma once

#include <compare>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

// A version such as "V-0.0.1".
struct Version {
    int major = 0;
    int minor = 0;
    int patch = 1;

    auto operator<=>(const Version &) const = default;

    std::string toString() const;
    // Accepts "V-0.0.1", "v0.0.1" and "0.0.1".
    static std::optional<Version> parse(std::string_view text);
};

// A project folder and the data the dashboard keeps inside it:
//   <folder>/.ai-dashboard/instructions/V-0.0.1.md
//   <folder>/.ai-dashboard/benchmarks.json
//   <folder>/.ai-dashboard/plans/V-0.0.1/   (see PlanStore)
//   <folder>/.ai-dashboard/project.json     the project's own settings
class Project {
public:
    explicit Project(std::filesystem::path root);

    const std::filesystem::path &root() const { return m_root; }
    // Folder name, or the whole path for a drive such as "H:\".
    std::wstring name() const;
    bool isSameFolder(const std::filesystem::path &other) const;

    // Throws std::runtime_error if the folder was moved or deleted, so that
    // saving never recreates it.
    void requireFolder() const;

    std::filesystem::path benchmarksFile() const;
    std::filesystem::path instructionsFile(const Version &version) const;
    // Versions that have saved instructions, oldest first.
    std::vector<Version> versions() const;
    // Empty if nothing has been saved. Throws std::runtime_error on failure.
    std::string loadInstructions(const Version &version) const;
    void saveInstructions(const Version &version, std::string_view text) const;

    std::filesystem::path settingsFile() const;
    // Whether the agent's work is committed with git. Off if it was never
    // turned on or the settings cannot be read.
    bool versionControl() const;
    // Keeps any other settings in the file. Throws std::runtime_error on failure.
    void setVersionControl(bool on) const;

private:
    std::filesystem::path m_root;
};

} // namespace core
