#include "core/Frontend.h"

#include "core/FullStack.h"
#include "core/Git.h"
#include "core/TextFile.h"

#include <windows.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <set>
#include <sstream>
#include <stdexcept>

using Json = nlohmann::json;
namespace fs = std::filesystem;

namespace core {
namespace {

const char *const kRule = "- This frontend started from a template, described under Template below. Build on its "
                          "components first: use and extend them, and create a new component only when none of "
                          "them fits, saying why.";

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["templateNotes"],
"properties":{"templateNotes":{"type":"string"}}})";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string utf8(const fs::path &path)
{
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

Json readJson(const fs::path &file)
{
    std::error_code ec;
    if (!fs::exists(file, ec))
        return Json::object();
    try {
        auto json = Json::parse(readTextFile(file), nullptr, false);
        return json.is_object() ? json : Json::object();
    } catch (const std::exception &) {
        return Json::object();
    }
}

void writeJson(const fs::path &file, const Json &json)
{
    writeTextFile(file, json.dump(2) + "\n");
}

// Git makes its objects read-only, which remove_all cannot delete on Windows.
void removeAll(const fs::path &path)
{
    std::error_code ec;
    if (!fs::exists(path, ec))
        return;
    for (auto it = fs::recursive_directory_iterator(path, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
        SetFileAttributesW(it->path().c_str(), FILE_ATTRIBUTE_NORMAL);
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::remove_all(path);
}

bool appMade(const std::string &name)
{
    return name == ".git" || name == ".ai-dashboard" || name == "AGENTS.md";
}

// Where a "## heading" section's text starts and ends, after its heading line.
std::optional<std::pair<std::size_t, std::size_t>> sectionSpan(const std::string &agents, const std::string &heading)
{
    std::size_t line = std::string::npos;
    for (std::size_t at = 0; at < agents.size();) {
        const std::size_t end = std::min(agents.find('\n', at), agents.size());
        if (trimmed(agents.substr(at, end - at)) == heading) {
            line = end;
            break;
        }
        at = end + 1;
    }
    if (line == std::string::npos)
        return std::nullopt;
    const std::size_t start = std::min(line + 1, agents.size());
    std::size_t next = agents.find("\n## ", line);
    next = next == std::string::npos ? agents.size() : next + 1;
    return std::make_pair(start, next);
}

// Headings of level 1 and 2 become level 3, so that the text stays inside its
// section. Code blocks are left as they are.
std::string withSmallHeadings(const std::string &text)
{
    std::istringstream lines(text);
    std::string line, result;
    bool code = false;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (trimmed(line).starts_with("```") || trimmed(line).starts_with("~~~"))
            code = !code;
        if (!code && (line.starts_with("# ") || line.starts_with("## ")))
            line = "### " + line.substr(line.find(' ') + 1);
        result += line + "\n";
    }
    return trimmed(result);
}

} // namespace

std::optional<TemplateInfo> templateOf(const Project &frontend)
{
    const Json json = readJson(frontend.settingsFile());
    const auto found = json.find("frontendTemplate");
    if (found == json.end() || !found->is_object() || !found->contains("source") || !(*found)["source"].is_string())
        return std::nullopt;
    TemplateInfo info{(*found)["source"].get<std::string>(), {}};
    if (found->contains("commit") && (*found)["commit"].is_string())
        info.commit = (*found)["commit"].get<std::string>();
    return info;
}

std::vector<std::string> ownFiles(const Project &frontend)
{
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(frontend.root(), ec)) {
        const std::string name = utf8(entry.path().filename());
        if (!appMade(name))
            names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

ClonedTemplate applyTemplate(const Project &frontend, const std::string &source, std::stop_token stop)
{
    if (trimmed(source).empty())
        throw std::runtime_error("Give the template's git URL or folder.");
    frontend.requireFolder();
    const Git git(frontend.root());
    if (!git.installed())
        throw std::runtime_error("Git is not installed. Install it from https://git-scm.com and try again.");

    // Cloned next to nothing else, so that a failure changes nothing.
    static std::atomic<int> counter = 0;
    const fs::path clone = fs::temp_directory_path() / ("dashboard-template-" + std::to_string(GetCurrentProcessId()) +
                                                        "-" + std::to_string(++counter));
    removeAll(clone);
    ClonedTemplate cloned;
    try {
        git.clone(trimmed(source), clone, stop);
        cloned.commit = Git(clone).head(stop);
        std::error_code ec;
        if (fs::is_regular_file(clone / "AGENTS.md", ec))
            cloned.agents = readTextFile(clone / "AGENTS.md");
    } catch (const std::exception &error) {
        removeAll(clone);
        throw std::runtime_error(std::string("The template could not be cloned. ") + error.what());
    }

    try {
        // The frontend's own files and history go; its AGENTS.md and settings stay.
        for (const std::string &name : ownFiles(frontend))
            removeAll(frontend.root() / fs::path(std::u8string(name.begin(), name.end())));
        removeAll(frontend.root() / ".git");
        for (const auto &entry : fs::directory_iterator(clone)) {
            if (appMade(utf8(entry.path().filename())))
                continue;
            fs::copy(entry.path(), frontend.root() / entry.path().filename(),
                     fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        }
        git.init(stop);
    } catch (...) {
        removeAll(clone);
        throw;
    }
    removeAll(clone);
    return cloned;
}

TemplateWriter::TemplateWriter(Agent &agent, Project frontend, std::string model)
    : m_agent(agent), m_frontend(std::move(frontend)), m_model(std::move(model))
{
}

std::string TemplateWriter::write(const std::string &templateAgents, std::stop_token stop)
{
    std::string prompt =
        "The current folder is a frontend project that was just started from a template repository. Read and "
        "search its files to describe the template for the developers and agents who will build on it. Do not "
        "change, create or delete any files, do not run commands, and do not read files outside the current folder: "
        "only reply.\n\n"
        "Rules:\n"
        "- Say what the template is: its framework, language, styling and main libraries, with their versions.\n"
        "- Say how to install, run, build and test it, with the exact commands from its files.\n"
        "- Describe its layout: which folders hold pages or screens, components, styles, state, API calls and "
        "assets.\n"
        "- List its reusable components, each with its path and what it is for, so that new screens are built from "
        "them instead of new ones.\n"
        "- Note its conventions, such as naming, file structure, routing and how it calls an API.\n"
        "- Describe only the template, not the project it is now part of: AGENTS.md already has the project and "
        "the rules for agents.\n"
        "- Describe the template as it is, from its files. Be short and exact: Markdown lists and code spans, no "
        "introduction. Use headings of level 3 or smaller only.\n";
    if (const std::string own = trimmed(templateAgents); !own.empty())
        prompt += "- The template came with the AGENTS.md below, for agents. Keep its guidance that still holds, "
                  "merged into your text.\n\n<template-agents-file>\n" +
                  own + "\n</template-agents-file>\n";
    prompt += "\nReply with templateNotes: the text, in Markdown.\n";

    const AgentReply reply = m_agent.ask({prompt, kSchema, "", m_frontend.root(), true, m_model}, stop);
    std::string notes;
    try {
        notes = withSmallHeadings(Json::parse(reply.json).at("templateNotes").get<std::string>());
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    if (notes.empty())
        throw AgentError("The agent did not describe the template. Please try again.");
    return notes;
}

std::string templateNotesOf(const std::string &agents)
{
    const auto span = sectionSpan(agents, "## Template");
    return span ? trimmed(agents.substr(span->first, span->second - span->first)) : std::string();
}

std::string withTemplateNotes(const std::string &agents, const std::string &notes)
{
    std::string result = agents;
    // The Template section: replaced, or added before the Summary.
    const std::string body = "\n" + trimmed(notes) + "\n";
    if (const auto span = sectionSpan(result, "## Template")) {
        const bool more = span->second < result.size();
        result = result.substr(0, span->first) + body + (more ? "\n" : "") + result.substr(span->second);
    } else if (const auto summary = sectionSpan(result, "## Summary")) {
        const std::size_t heading = result.rfind("## Summary", summary->first);
        result = result.substr(0, heading) + "## Template\n" + body + "\n" + result.substr(heading);
    } else {
        result = trimmed(result) + "\n\n## Template\n" + body;
    }

    // The rule, at the end of the rules.
    if (result.find(kRule) == std::string::npos) {
        if (const auto rules = sectionSpan(result, "## Rules for agents")) {
            std::size_t end = rules->second;
            while (end > rules->first && (result[end - 1] == '\n' || result[end - 1] == ' '))
                --end;
            result.insert(end, std::string("\n") + kRule);
        } else {
            result = trimmed(result) + "\n\n## Rules for agents\n\n" + kRule + "\n";
        }
    }
    return result;
}

void saveTemplateNotes(const Project &frontend, const std::string &notes)
{
    const fs::path file = agentsFile(frontend.root());
    std::error_code ec;
    const std::string agents = fs::exists(file, ec) ? readTextFile(file) : std::string();
    writeTextFile(file, withTemplateNotes(agents, notes));
}

std::string commitTemplate(const Project &frontend, const std::string &source, const std::string &templateCommit,
                           std::stop_token stop)
{
    // Recorded first, so that the commit holds it.
    Json json = readJson(frontend.settingsFile());
    json["frontendTemplate"] = {{"source", trimmed(source)}, {"commit", templateCommit}};
    writeJson(frontend.settingsFile(), json);
    return Git(frontend.root()).commitAll("Initiate frontend repo from " + trimmed(source), stop);
}

std::vector<Version> builtVersions(const Project &frontend)
{
    const Json json = readJson(frontend.settingsFile());
    std::set<Version> versions;
    const auto found = json.find("builtFromBackend");
    if (found != json.end() && found->is_array()) {
        for (const Json &item : *found) {
            if (item.is_string()) {
                if (const auto version = Version::parse(item.get<std::string>()))
                    versions.insert(*version);
            }
        }
    }
    return {versions.begin(), versions.end()};
}

void markBuilt(const Project &frontend, const Version &version)
{
    auto versions = builtVersions(frontend);
    if (std::find(versions.begin(), versions.end(), version) == versions.end())
        versions.push_back(version);
    std::sort(versions.begin(), versions.end());
    Json list = Json::array();
    for (const Version &each : versions)
        list.push_back(each.toString());
    Json json = readJson(frontend.settingsFile());
    json["builtFromBackend"] = list;
    writeJson(frontend.settingsFile(), json);
}

} // namespace core
