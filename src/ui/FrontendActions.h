#pragma once

#include "core/Project.h"

#include <wx/string.h>

#include <filesystem>

class AgentBar;
class wxWindow;

// The window that lists the backend's versions to build, for tests.
inline constexpr const char *kBuildFromBackendName = "build-from-backend";

// Starts the frontend from a template repository: asks for it if source is
// empty, warns about the files and history it replaces, then clones it, lets
// the agent describe it in AGENTS.md, and makes the first commit. Returns true
// if the frontend's files changed.
bool UseTemplate(wxWindow *parent, AgentBar &agentBar, const core::Project &frontend, wxString source);

// Lets the user choose which of the backend's done versions to build, then
// has the agent build the frontend for them in one go, and reports what became
// of each. Returns true if any work was done.
bool BuildFromBackend(wxWindow *parent, AgentBar &agentBar, const core::Project &frontend,
                      const std::filesystem::path &backend);
