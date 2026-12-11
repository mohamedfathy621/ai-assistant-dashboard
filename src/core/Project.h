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
//   <folder>/.ai-dashboard/plans/V-0.0.1.md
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

    // The plan of action for a version, as Markdown.
    std::filesystem::path planFile(const Version &version) const;
    bool hasPlan(const Version &version) const;
    // Empty if there is no plan. Throws std::runtime_error on failure.
    std::string loadPlan(const Version &version) const;
    void savePlan(const Version &version, std::string_view text) const;

private:
    std::filesystem::path m_root;
};

} // namespace core
