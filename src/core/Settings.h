#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>

namespace core {

// The user's choices that are not about a project.
struct Settings {
    std::string agent;                         // the chosen agent's id, or "" for the first
    std::map<std::string, std::string> models; // agent id -> model id; missing for the default
    bool logOpen = false;                      // whether the agent log is shown
    bool plansOpen = false;                    // whether the plans are shown
};

// Settings kept in a JSON file. A missing or damaged file gives the defaults.
class SettingsFile {
public:
    explicit SettingsFile(std::filesystem::path file);

    const Settings &get() const { return m_settings; }
    // Changes the settings and saves them. Returns false if they could not be
    // saved; they still apply until the app closes.
    bool change(const std::function<void(Settings &)> &edit);

private:
    std::filesystem::path m_file;
    Settings m_settings;
};

} // namespace core
