#pragma once

#include <filesystem>
#include <optional>

class wxWindow;

// The window's name, for the tests.
inline constexpr const char *kNewFullStackName = "new-full-stack";

// Asks for a title and a location, and creates a new full stack project
// there: a folder named after the title, with a frontend and a backend part,
// each with its own AGENTS.md and git repository. Tells the user if git could
// not be set up. Returns the new folder, or nullopt if nothing was created.
// location: where the folder is suggested to go.
std::optional<std::filesystem::path> NewFullStackProject(wxWindow *parent, const std::filesystem::path &location);
