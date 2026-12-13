#pragma once

#include "core/Agent.h"
#include "core/Benchmarks.h"
#include "core/Project.h"

#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// Options for the frontend of a full stack project made by the app.
//
// A frontend can start from a template repository. Using one takes three
// steps, so that the agent's part can be shown and stopped:
//   1. applyTemplate: the app clones it, drops its history and starts a new one
//   2. TemplateWriter: the agent reads it and writes AGENTS.md's Template section
//   3. commitTemplate: the app makes the first commit
// All three run git or the agent: call them from a worker thread.

// The template a frontend started from, as its project.json records it.
struct TemplateInfo {
    std::string source; // the URL or folder given
    std::string commit; // the template's commit that was used
};
std::optional<TemplateInfo> templateOf(const Project &frontend);

// Files and folders in the frontend that the app did not make, which using a
// template deletes: all but .git, .ai-dashboard and AGENTS.md. Sorted.
std::vector<std::string> ownFiles(const Project &frontend);

struct ClonedTemplate {
    std::string commit;
    std::string agents; // the template's own AGENTS.md, if it had one
};
// Clones the template, deletes the frontend's own files and history, puts the
// template's files in, without its .git, .ai-dashboard and AGENTS.md, and
// starts a new repository. The frontend's AGENTS.md and settings are kept.
// Throws std::runtime_error, with nothing in the frontend changed, if the
// template cannot be cloned.
ClonedTemplate applyTemplate(const Project &frontend, const std::string &source, std::stop_token stop);

// Asks an agent to read the template now in the frontend and write what
// agents need to know about it: what it is, how to run it, its layout and its
// components. The agent reads the frontend's files only, and cannot change
// them or run commands.
class TemplateWriter {
public:
    TemplateWriter(Agent &agent, Project frontend, std::string model = {});
    // templateAgents: the template's own AGENTS.md, merged in. Returns the
    // section's text, with headings of level 3 or smaller. Throws AgentError.
    std::string write(const std::string &templateAgents, std::stop_token stop);

private:
    Agent &m_agent;
    Project m_frontend;
    std::string m_model;
};

// The text under AGENTS.md's "## Template" heading, or empty.
std::string templateNotesOf(const std::string &agents);
// AGENTS.md with its Template section replaced, or added before the Summary,
// and the rule to use the template's components first.
std::string withTemplateNotes(const std::string &agents, const std::string &notes);
// Writes them into the frontend's AGENTS.md.
void saveTemplateNotes(const Project &frontend, const std::string &notes);

// Commits everything as the frontend's first commit, and records the template.
// Returns the commit's id.
std::string commitTemplate(const Project &frontend, const std::string &source, const std::string &templateCommit,
                           std::stop_token stop);

// The backend versions already built into the frontend, oldest first.
std::vector<Version> builtVersions(const Project &frontend);
void markBuilt(const Project &frontend, const Version &version);

} // namespace core
