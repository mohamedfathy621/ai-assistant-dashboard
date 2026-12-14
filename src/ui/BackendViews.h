#pragma once

#include "core/Project.h"

#include <wx/defs.h>

class AgentBar;
class wxWindow;

// The windows for a full stack project's backend: its database schema, its
// OpenAPI document and its diagrams. Each returns true if files changed.

// Window names, for the tests.
inline constexpr const char *kSchemaViewName = "schema-view";
inline constexpr const char *kApiDocsViewName = "api-docs-view";
inline constexpr const char *kDiagramsName = "diagrams";
// What the windows' buttons end them with.
inline constexpr int kUpdateDocId = wxID_HIGHEST + 20;
inline constexpr int kDescribeArchitectureId = wxID_HIGHEST + 21;
inline constexpr int kSaveDiagramId = wxID_HIGHEST + 22;

// Shows the schema of any version that has one, and what changed since the
// version before. Update Schema lets the agent read it from the code again,
// for the current version, which must not be done.
bool ShowSchema(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, const core::Version &current);
// The same for the OpenAPI document, which the agent first initializes.
bool ShowApiDocs(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, const core::Version &current);
// Lets the user save the ERD of a schema version, or the architecture of the
// whole full stack project, as Mermaid or a PNG image. project: the root or
// either part.
bool ShowDiagrams(wxWindow *parent, AgentBar &agentBar, const core::Project &project);
