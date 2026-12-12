#include "core/Project.h"

#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace core {

std::string Version::toString() const
{
    return "V-" + std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

std::optional<Version> Version::parse(std::string_view text)
{
    if (!text.empty() && (text.front() == 'V' || text.front() == 'v')) {
        text.remove_prefix(1);
        if (!text.empty() && text.front() == '-')
            text.remove_prefix(1);
    }

    Version version;
    int *const parts[] = {&version.major, &version.minor, &version.patch};
    const char *pos = text.data();
    const char *const end = pos + text.size();
    for (int i = 0; i < 3; ++i) {
        if (i > 0 && (pos == end || *pos++ != '.'))
            return std::nullopt;
        if (pos == end || *pos < '0' || *pos > '9')
            return std::nullopt;
        const auto result = std::from_chars(pos, end, *parts[i]);
        if (result.ec != std::errc())
            return std::nullopt;
        pos = result.ptr;
    }
    if (pos != end)
        return std::nullopt;
    return version;
}

Project::Project(fs::path root) : m_root(std::move(root))
{
    // "C:\work\" has no file name, so drop the trailing separator.
    if (!m_root.has_filename() && m_root.has_relative_path())
        m_root = m_root.parent_path();
}

std::wstring Project::name() const
{
    return m_root.has_filename() ? m_root.filename().wstring() : m_root.wstring();
}

bool Project::isSameFolder(const fs::path &other) const
{
    std::error_code ec;
    return fs::equivalent(m_root, other, ec) && !ec;
}

void Project::requireFolder() const
{
    std::error_code ec;
    if (!fs::is_directory(m_root, ec))
        throw std::runtime_error("The project folder no longer exists.");
}

fs::path Project::benchmarksFile() const
{
    return m_root / ".ai-dashboard" / "benchmarks.json";
}

fs::path Project::instructionsFile(const Version &version) const
{
    return m_root / ".ai-dashboard" / "instructions" / (version.toString() + ".md");
}

std::vector<Version> Project::versions() const
{
    std::vector<Version> found;
    std::error_code ec;
    fs::directory_iterator it(m_root / ".ai-dashboard" / "instructions", ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (it->path().extension() != L".md")
            continue;
        // Compare wide strings: converting an arbitrary name to char can throw.
        const std::wstring stem = it->path().stem().wstring();
        if (!std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c < 128; }))
            continue;
        const auto version = Version::parse(std::string(stem.begin(), stem.end()));
        // Only names we would write ourselves, so every version maps to one file.
        if (version && it->path().filename() == instructionsFile(*version).filename())
            found.push_back(*version);
    }
    std::sort(found.begin(), found.end());
    return found;
}

std::string Project::loadInstructions(const Version &version) const
{
    const fs::path file = instructionsFile(version);
    std::error_code ec;
    if (!fs::exists(file, ec) && !ec)
        return {};
    return readTextFile(file);
}

void Project::saveInstructions(const Version &version, std::string_view text) const
{
    requireFolder();
    writeTextFile(instructionsFile(version), text);
}

fs::path Project::settingsFile() const
{
    return m_root / ".ai-dashboard" / "project.json";
}

namespace {

nlohmann::ordered_json readSettings(const fs::path &file)
{
    std::error_code ec;
    if (!fs::exists(file, ec))
        return nlohmann::ordered_json::object();
    auto json = nlohmann::ordered_json::parse(readTextFile(file), nullptr, false);
    return json.is_object() ? json : nlohmann::ordered_json::object();
}

} // namespace

bool Project::versionControl() const
{
    try {
        const auto json = readSettings(settingsFile());
        const auto found = json.find("versionControl");
        return found != json.end() && found->is_boolean() && found->get<bool>();
    } catch (const std::exception &) {
        return false;
    }
}

void Project::setVersionControl(bool on) const
{
    requireFolder();
    auto json = readSettings(settingsFile());
    json["versionControl"] = on;
    writeTextFile(settingsFile(), json.dump(2) + "\n");
}


} // namespace core
