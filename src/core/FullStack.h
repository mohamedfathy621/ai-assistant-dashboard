#pragma once

#include "core/AgentLog.h"
#include "core/Project.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>

namespace core {

// A full stack project is a folder with two parts inside, each a project of
// its own with its own git repository:
//   <folder>/                         the root, with its own tab for work on both
//   <folder>/<title>-frontend/        the frontend
//   <folder>/<title>-backend/         the backend
// Each part has an AGENTS.md: how agents should work in it, where the other
// part is, and a summary of the part for the other one. Agents that work on a
// part get both parts' AGENTS.md, instead of reading the other part's files.

enum class Part { Frontend, Backend };

// What the root's .ai-dashboard/project.json says.
struct FullStack {
    std::string title;
    std::string frontend; // folder names, inside the root
    std::string backend;
};

// What a part's .ai-dashboard/project.json says.
struct PartOf {
    std::string title; // the full stack project's
    Part part = Part::Frontend;
    std::string other; // the other part's folder name, next to this one
};

// "Frontend" or "Backend".
std::string partName(Part part);
// The folder name of a part, from the project's title: "My Shop" gives
// "my-shop-frontend". Letters of any language are kept.
std::string partFolder(const std::string &title, Part part);
// Why the title cannot be used as a folder name, or nullopt if it can.
std::optional<std::string> titleProblem(const std::string &title);

// Creates <parent>/<title> with both parts, their AGENTS.md, and a git
// repository in each part with commits turned on. Throws std::runtime_error if
// the title cannot be used or the folder exists. Git is set up only if it is
// installed; otherwise gitProblem says why, and the folders are made anyway.
std::filesystem::path createFullStack(const std::filesystem::path &parent, const std::string &title,
                                      std::string &gitProblem);

// What a project is, from its own .ai-dashboard/project.json only, so that it
// is known even if the other parts were moved or deleted.
enum class ProjectType { Plain, FullStackRoot, Frontend, Backend };
ProjectType projectType(const Project &project);
// "Full stack", "Frontend" or "Backend"; empty for a plain project.
std::string typeName(ProjectType type);

// nullopt if the project is not the root of a full stack project.
std::optional<FullStack> fullStackOf(const Project &project);
// nullopt if the project is not a part of a full stack project.
std::optional<PartOf> partOf(const Project &project);
// The parts' folders of a root.
std::filesystem::path partPath(const Project &root, const FullStack &stack, Part part);

std::filesystem::path agentsFile(const std::filesystem::path &folder);
// A new part's AGENTS.md.
std::string agentsTemplate(const std::string &title, Part part, const std::string &otherFolder);
// The text under its "## Summary" heading, without the comment that explains
// it; empty if it has none or says it is not written yet.
std::string summaryOf(const std::string &agents);
// The file with its summary replaced, or added at the end if it has none.
std::string withSummary(const std::string &agents, const std::string &summary);

// The file with the rule added as the last line of "## Rules for agents",
// which is made if it is missing. Unchanged if the rule is there already.
std::string withAgentsRule(const std::string &agents, const std::string &rule);

// When the summary in a part's AGENTS.md was last written by the app, and the
// latest commit then, if any.
struct SummaryUpdate {
    std::chrono::system_clock::time_point when;
    std::string commit;
};
std::optional<SummaryUpdate> summaryUpdate(const Project &part);
// Writes the summary into the part's AGENTS.md and remembers when.
void saveSummary(const Project &part, const std::string &summary, const std::string &commit);

// What agents working in this folder should know about the full stack project
// it belongs to: each part's AGENTS.md, marked as this part or the other one.
// Empty for a folder that is not a full stack project or a part of one. Each
// file is cut to about 20,000 characters. names lists the files included, for
// the log.
std::string sharedContext(const std::filesystem::path &folder, std::string *names = nullptr);
// The first message of a conversation with an agent working in the folder:
// the shared context, if any, then the prompt. Logs which files were included.
std::string withSharedContext(const std::string &prompt, const std::filesystem::path &folder, AgentLog *log);

} // namespace core
