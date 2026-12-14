#include "core/FullStack.h"

#include "core/Git.h"
#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace core {
namespace {

constexpr std::size_t kMaxContext = 20000;
const char *const kNotWritten = "Not written yet.";

fs::path utf8Path(const std::string &text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return c < 128 ? static_cast<char>(std::tolower(c)) : static_cast<char>(c);
    });
    return text;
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

std::string text(const Json &json, const char *key)
{
    const auto found = json.find(key);
    return found != json.end() && found->is_string() ? found->get<std::string>() : std::string();
}

// Folder names that come from the settings must stay plain names.
bool plainName(const std::string &name)
{
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == std::string::npos;
}

// Cut to about the limit, at the start of a character.
std::string capped(std::string text)
{
    if (text.size() <= kMaxContext)
        return text;
    std::size_t end = kMaxContext;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
        --end;
    text.resize(end);
    return text + "\n[The rest of this file was left out: it is longer than " + std::to_string(kMaxContext) +
           " characters.]";
}

std::string fileBlock(const fs::path &file, const std::string &part, const std::string &shownPath, bool own,
                      std::string *names)
{
    std::string content;
    std::error_code ec;
    try {
        content = fs::exists(file, ec) ? capped(readTextFile(file)) : "(This file is missing.)";
    } catch (const std::exception &) {
        content = "(This file could not be read.)";
    }
    if (names)
        *names += (names->empty() ? "" : ", ") + shownPath;
    return "<agents-file part=\"" + part + "\" path=\"" + shownPath + "\"" + (own ? " this-project=\"yes\"" : "") +
           ">\n" + trimmed(content) + "\n</agents-file>\n";
}

} // namespace

std::string partName(Part part)
{
    return part == Part::Frontend ? "Frontend" : "Backend";
}

std::string partFolder(const std::string &title, Part part)
{
    std::string slug;
    for (const char c : trimmed(title)) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u >= 128 || std::isalnum(u))
            slug += u < 128 ? static_cast<char>(std::tolower(u)) : c;
        else if (!slug.empty() && slug.back() != '-')
            slug += '-';
    }
    while (!slug.empty() && slug.back() == '-')
        slug.pop_back();
    if (slug.empty())
        slug = "project";
    return slug + "-" + lower(partName(part));
}

std::optional<std::string> titleProblem(const std::string &title)
{
    const std::string name = trimmed(title);
    if (name.empty())
        return "Please type a title.";
    if (name.size() > 100)
        return "Please use a shorter title.";
    for (const char c : name) {
        if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
            return "A title cannot contain any of these: < > : \" / \\ | ? *";
    }
    if (name.back() == '.')
        return "A title cannot end with a dot.";
    const std::string upper = [&] {
        std::string result = name.substr(0, name.find('.'));
        std::transform(result.begin(), result.end(), result.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return result;
    }();
    static const std::array<const char *, 4> reserved = {"CON", "PRN", "AUX", "NUL"};
    const bool numbered = upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) &&
                          upper[3] >= '1' && upper[3] <= '9';
    if (numbered || std::find(reserved.begin(), reserved.end(), upper) != reserved.end())
        return "That name is reserved by Windows. Please choose another title.";
    return std::nullopt;
}

fs::path createFullStack(const fs::path &parent, const std::string &title, std::string &gitProblem)
{
    gitProblem.clear();
    if (const auto problem = titleProblem(title))
        throw std::runtime_error(*problem);
    const std::string name = trimmed(title);
    std::error_code ec;
    if (!fs::is_directory(parent, ec))
        throw std::runtime_error("The folder to create the project in does not exist.");
    const fs::path root = parent / utf8Path(name);
    if (fs::exists(root, ec) || ec)
        throw std::runtime_error("A folder named \"" + name +
                                 "\" already exists there. A full stack project is always created as a new folder: "
                                 "choose another title or place.");

    const std::string frontend = partFolder(name, Part::Frontend);
    const std::string backend = partFolder(name, Part::Backend);
    fs::create_directories(root / ".ai-dashboard");
    writeJson(Project(root).settingsFile(),
              Json{{"fullStack", {{"title", name}, {"frontend", frontend}, {"backend", backend}}}});
    for (const Part part : {Part::Frontend, Part::Backend}) {
        const std::string folder = part == Part::Frontend ? frontend : backend;
        const std::string other = part == Part::Frontend ? backend : frontend;
        const fs::path path = root / utf8Path(folder);
        fs::create_directories(path / ".ai-dashboard");
        writeTextFile(agentsFile(path), agentsTemplate(name, part, other));
        writeJson(Project(path).settingsFile(),
                  Json{{"fullStackPart", {{"title", name}, {"part", lower(partName(part))}, {"other", other}}}});
    }

    // A repository in each part, with commits turned on.
    const Git probe(root);
    if (!probe.installed()) {
        gitProblem = "Git is not installed, so the parts have no repositories yet. Install it from "
                     "https://git-scm.com, then turn on Commit with git in each part.";
        return root;
    }
    for (const std::string &folder : {frontend, backend}) {
        const Project part(root / utf8Path(folder));
        try {
            Git(part.root()).init({});
            part.setVersionControl(true);
        } catch (const std::exception &error) {
            gitProblem = std::string("The git repositories could not all be created. ") + error.what();
        }
    }
    return root;
}

ProjectType projectType(const Project &project)
{
    if (fullStackOf(project))
        return ProjectType::FullStackRoot;
    if (const auto part = partOf(project))
        return part->part == Part::Frontend ? ProjectType::Frontend : ProjectType::Backend;
    return ProjectType::Plain;
}

std::string typeName(ProjectType type)
{
    switch (type) {
    case ProjectType::FullStackRoot:
        return "Full stack";
    case ProjectType::Frontend:
        return "Frontend";
    case ProjectType::Backend:
        return "Backend";
    default:
        return {};
    }
}

std::optional<FullStack> fullStackOf(const Project &project)
{
    const Json json = readJson(project.settingsFile());
    const auto found = json.find("fullStack");
    if (found == json.end() || !found->is_object())
        return std::nullopt;
    FullStack stack{text(*found, "title"), text(*found, "frontend"), text(*found, "backend")};
    if (!plainName(stack.frontend) || !plainName(stack.backend))
        return std::nullopt;
    return stack;
}

std::optional<PartOf> partOf(const Project &project)
{
    const Json json = readJson(project.settingsFile());
    const auto found = json.find("fullStackPart");
    if (found == json.end() || !found->is_object())
        return std::nullopt;
    const std::string part = text(*found, "part");
    PartOf result{text(*found, "title"), part == "backend" ? Part::Backend : Part::Frontend, text(*found, "other")};
    if ((part != "frontend" && part != "backend") || !plainName(result.other))
        return std::nullopt;
    return result;
}

fs::path partPath(const Project &root, const FullStack &stack, Part part)
{
    return root.root() / utf8Path(part == Part::Frontend ? stack.frontend : stack.backend);
}

fs::path agentsFile(const fs::path &folder)
{
    return folder / "AGENTS.md";
}

std::string agentsTemplate(const std::string &title, Part part, const std::string &otherFolder)
{
    const std::string self = lower(partName(part));
    const std::string other = lower(partName(part == Part::Frontend ? Part::Backend : Part::Frontend));
    return "# " + title + ": " + partName(part) + "\n\n" +
           "This folder is the " + self + " of the full stack project \"" + title + "\". The " + other +
           " is a separate project in `../" + otherFolder + "`.\n\n" +
           "## Rules for agents\n\n" +
           "- Work on the " + self + " changes only the files in this folder. Do not change the " + other +
           ": if the " + self + " needs something from it, say so instead.\n" +
           "- What you need to know about the " + other + " is in the summary in `../" + otherFolder +
           "/AGENTS.md`. Rely on it instead of reading the " + other + "'s files.\n" +
           "- When you change something the " + other + " relies on, such as an API or a data model, update the "
           "summary below.\n\n" +
           "## Summary\n\n" +
           "<!-- What the " + other + " needs to know about the " + self +
           ": what it does, its API or interfaces, data models and conventions. Keep it short. -->\n\n" +
           kNotWritten + "\n";
}

namespace {

// Where the summary's text starts and ends, after its heading line.
std::optional<std::pair<std::size_t, std::size_t>> summarySpan(const std::string &agents)
{
    std::size_t heading = std::string::npos;
    for (std::size_t at = 0; at < agents.size();) {
        const std::size_t end = std::min(agents.find('\n', at), agents.size());
        if (trimmed(agents.substr(at, end - at)) == "## Summary") {
            heading = end;
            break;
        }
        at = end + 1;
    }
    if (heading == std::string::npos)
        return std::nullopt;
    const std::size_t start = std::min(heading + 1, agents.size());
    std::size_t next = agents.find("\n## ", heading);
    next = next == std::string::npos ? agents.size() : next + 1;
    return std::make_pair(start, next);
}

std::string withoutComments(std::string text)
{
    for (std::size_t open; (open = text.find("<!--")) != std::string::npos;) {
        const std::size_t close = text.find("-->", open);
        text.erase(open, close == std::string::npos ? std::string::npos : close + 3 - open);
    }
    return text;
}

} // namespace

std::string summaryOf(const std::string &agents)
{
    const auto span = summarySpan(agents);
    if (!span)
        return {};
    const std::string summary = trimmed(withoutComments(agents.substr(span->first, span->second - span->first)));
    return summary == kNotWritten ? std::string() : summary;
}

std::string withAgentsRule(const std::string &agents, const std::string &rule)
{
    if (agents.find(rule) != std::string::npos)
        return agents;
    std::string result = agents;
    // The rules section's heading line, and where the next section starts.
    std::size_t start = std::string::npos;
    for (std::size_t at = 0; at < result.size();) {
        const std::size_t end = std::min(result.find('\n', at), result.size());
        if (trimmed(result.substr(at, end - at)) == "## Rules for agents") {
            start = end;
            break;
        }
        at = end + 1;
    }
    if (start == std::string::npos)
        return trimmed(result) + "\n\n## Rules for agents\n\n" + rule + "\n";
    std::size_t end = result.find("\n## ", start);
    end = end == std::string::npos ? result.size() : end + 1;
    while (end > start && (result[end - 1] == '\n' || result[end - 1] == ' '))
        --end;
    result.insert(end, "\n" + rule);
    if (result.back() != '\n')
        result += "\n";
    return result;
}

std::string withSummary(const std::string &agents, const std::string &summary)
{
    const std::string body = trimmed(summary).empty() ? kNotWritten : trimmed(summary);
    const auto span = summarySpan(agents);
    if (!span)
        return trimmed(agents) + "\n\n## Summary\n\n" + body + "\n";
    // Keep the comment that explains what belongs there.
    const std::string old = agents.substr(span->first, span->second - span->first);
    std::string comment;
    if (const std::size_t open = old.find("<!--"), close = old.find("-->"); open != std::string::npos &&
                                                                          close != std::string::npos && close > open)
        comment = old.substr(open, close + 3 - open) + "\n\n";
    const bool more = span->second < agents.size();
    return agents.substr(0, span->first) + "\n" + comment + body + "\n" + (more ? "\n" : "") +
           agents.substr(span->second);
}

std::optional<SummaryUpdate> summaryUpdate(const Project &part)
{
    const Json json = readJson(part.settingsFile());
    const auto found = json.find("summaryUpdated");
    if (found == json.end() || !found->is_number_integer())
        return std::nullopt;
    return SummaryUpdate{std::chrono::system_clock::time_point(std::chrono::milliseconds(found->get<long long>())),
                         text(json, "summaryCommit")};
}

void saveSummary(const Project &part, const std::string &summary, const std::string &commit)
{
    part.requireFolder();
    const fs::path file = agentsFile(part.root());
    std::error_code ec;
    const std::string agents = fs::exists(file, ec) ? readTextFile(file) : std::string();
    writeTextFile(file, withSummary(agents, summary));
    Json json = readJson(part.settingsFile());
    json["summaryUpdated"] = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
    json["summaryCommit"] = commit;
    writeJson(part.settingsFile(), json);
}

std::string withSharedContext(const std::string &prompt, const fs::path &folder, AgentLog *log)
{
    std::string names;
    const std::string context = sharedContext(folder, &names);
    if (context.empty())
        return prompt;
    if (log)
        log->write(LogKind::Info, "Shared with the agent, from the full stack project: " + names + ".");
    return context + "\n" + prompt;
}

std::string sharedContext(const fs::path &folder, std::string *names)
{
    const Project project(folder);
    if (const auto part = partOf(project)) {
        const std::string self = lower(partName(part->part));
        const Part otherPart = part->part == Part::Frontend ? Part::Backend : Part::Frontend;
        const std::string other = lower(partName(otherPart));
        // One after the other, so that the names come in this order.
        const std::string own = fileBlock(agentsFile(folder), self, "AGENTS.md", true, names);
        const std::string theirs = fileBlock(agentsFile(folder.parent_path() / utf8Path(part->other)), other,
                                             "../" + part->other + "/AGENTS.md", false, names);
        return "<full-stack-project>\nThis project is the " + self + " of the full stack project \"" + part->title +
               "\". The " + other + " is a separate project in ../" + part->other + ". Do not read or change the " +
               other + "'s files: rely on its AGENTS.md below. Any change you make belongs in this " + self +
               " only.\n\n" + own + "\n" + theirs + "</full-stack-project>\n";
    }
    if (const auto stack = fullStackOf(project)) {
        const std::string frontend = fileBlock(agentsFile(partPath(project, *stack, Part::Frontend)), "frontend",
                                               stack->frontend + "/AGENTS.md", false, names);
        const std::string backend = fileBlock(agentsFile(partPath(project, *stack, Part::Backend)), "backend",
                                              stack->backend + "/AGENTS.md", false, names);
        return "<full-stack-project>\nThis folder is the root of the full stack project \"" + stack->title +
               "\": the frontend is in " + stack->frontend + "/ and the backend in " + stack->backend +
               "/, each a project of its own with an AGENTS.md:\n\n" + frontend + "\n" + backend +
               "</full-stack-project>\n";
    }
    return {};
}

} // namespace core
