#include "core/Settings.h"

#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

using Json = nlohmann::json;

namespace core {
namespace {

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

} // namespace

SettingsFile::SettingsFile(std::filesystem::path file) : m_file(std::move(file))
{
    std::string text;
    try {
        text = readTextFile(m_file);
    } catch (const std::runtime_error &) {
        // Version 1.0.1 kept only the chosen agent, in agent.txt.
        try {
            m_settings.agent = trimmed(readTextFile(m_file.parent_path() / "agent.txt"));
        } catch (const std::runtime_error &) {
        }
        return;
    }

    const Json json = Json::parse(text, nullptr, false);
    if (!json.is_object())
        return;
    if (json.contains("agent") && json["agent"].is_string())
        m_settings.agent = json["agent"].get<std::string>();
    if (json.contains("models") && json["models"].is_object()) {
        for (const auto &[agent, model] : json["models"].items()) {
            if (model.is_string() && !model.get<std::string>().empty())
                m_settings.models[agent] = model.get<std::string>();
        }
    }
    if (json.contains("logOpen") && json["logOpen"].is_boolean())
        m_settings.logOpen = json["logOpen"].get<bool>();
    if (json.contains("plansOpen") && json["plansOpen"].is_boolean())
        m_settings.plansOpen = json["plansOpen"].get<bool>();
}

bool SettingsFile::change(const std::function<void(Settings &)> &edit)
{
    edit(m_settings);
    Json models = Json::object();
    for (const auto &[agent, model] : m_settings.models) {
        if (!model.empty())
            models[agent] = model;
    }
    const Json json = {{"agent", m_settings.agent}, {"models", models}, {"logOpen", m_settings.logOpen}, {"plansOpen", m_settings.plansOpen}};
    try {
        writeTextFile(m_file, json.dump(2) + "\n");
        return true;
    } catch (const std::runtime_error &) {
        return false;
    }
}

} // namespace core
