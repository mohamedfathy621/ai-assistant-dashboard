#pragma once

#include <filesystem>
#include <optional>
#include <string>

class wxWindow;

// The window's name, for the tests.
inline constexpr const char *kNewFullStackName = "new-full-stack";

struct NewFullStack {
    std::filesystem::path root;
    std::string frontendTemplate; // a git URL or folder to start the frontend from, or empty
};

// Asks for a title, a location and optionally a frontend template, and creates
// a new full stack project there: a folder named after the title, with a
// frontend and a backend part, each with its own AGENTS.md and git repository.
// Tells the user if git could not be set up. The template is used by the
// caller. Returns nullopt if nothing was created. location: where the folder
// is suggested to go.
std::optional<NewFullStack> NewFullStackProject(wxWindow *parent, const std::filesystem::path &location);
