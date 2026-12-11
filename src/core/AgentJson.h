#pragma once

// For the agent implementations only: it needs the JSON library, which the rest
// of the app does not see.

#include <nlohmann/json.hpp>

#include <string>

namespace core::cli {

using Json = nlohmann::json;

// The field's text, or "" if it is missing or not text.
inline std::string textField(const Json &json, const char *name)
{
    if (!json.is_object())
        return {};
    const auto field = json.find(name);
    return field != json.end() && field->is_string() ? field->get<std::string>() : std::string();
}

// "Read: C:\project\README.md" for the log: the tool and what it works on.
inline std::string toolText(const std::string &tool, const Json &input)
{
    for (const char *name : {"file_path", "Path", "path", "pattern", "Pattern", "query", "Query", "command",
                             "CommandLine", "url", "Url"}) {
        if (const std::string value = textField(input, name); !value.empty())
            return tool + ": " + value;
    }
    return tool;
}

} // namespace core::cli
