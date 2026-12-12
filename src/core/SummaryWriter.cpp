#include "core/SummaryWriter.h"

#include "core/FullStack.h"
#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <sstream>
#include <stdexcept>

using Json = nlohmann::json;

namespace core {
namespace {

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["partSummary"],
"properties":{"partSummary":{"type":"string"}}})";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string lower(std::string text)
{
    for (char &c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return text;
}

// Headings of level 1 and 2 become level 3, so that the summary stays inside
// the "## Summary" section. Code blocks are left as they are.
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

SummaryWriter::SummaryWriter(Agent &agent, Project part, std::string model)
    : m_agent(agent), m_part(std::move(part)), m_model(std::move(model))
{
}

std::string SummaryWriter::write(const std::string &request, std::stop_token stop)
{
    const auto part = partOf(m_part);
    if (!part)
        throw std::runtime_error("This project is not a part of a full stack project.");
    const std::string self = lower(partName(part->part));
    const std::string other = lower(partName(part->part == Part::Frontend ? Part::Backend : Part::Frontend));
    std::string current;
    try {
        current = summaryOf(readTextFile(agentsFile(m_part.root())));
    } catch (const std::exception &) {
        // no AGENTS.md: a summary from scratch
    }

    std::string prompt = "The current folder is the " + self + " of the full stack project \"" + part->title +
                         "\". The " + other + " is a separate project, which you cannot see.\n\n";
    prompt += "Write the summary of the " + self + " that the " + other +
              "'s developers and agents rely on instead of reading its files. Read and search the files in the "
              "current folder to write it. Do not change, create or delete any files, do not run commands, and do "
              "not read files outside the current folder: only reply.\n\n";
    prompt += "Rules:\n";
    if (part->part == Part::Backend)
        prompt += "- Say what the backend does, how to run it and where it listens, and its API: every endpoint "
                  "with its method, path, what it takes and what it returns, and how errors and sign-in work.\n";
    else
        prompt += "- Say what the frontend does, how to run it, its pages or screens, and what it needs from the "
                  "backend: each request it makes, with what it sends and what it expects back.\n";
    prompt += "- Include the data models and conventions the " + other +
              " must follow, such as names, formats and versions.\n"
              "- Describe the project as it is now, from its files, not as it should be. Leave out what does not "
              "exist yet, and say so if there is little to describe.\n"
              "- Be short and exact: Markdown lists and code spans, no introduction. Use headings of level 3 or "
              "smaller only.\n"
              "- Write in the language of the current summary, or of the user's request, or else in English.\n";
    if (!current.empty())
        prompt += "- The current summary is below. Keep what is still true, correct what changed and add what is "
                  "missing.\n\n<current-summary>\n" + current + "\n</current-summary>\n";
    if (const std::string wanted = trimmed(request); !wanted.empty())
        prompt += "\n<user-request>\n" + wanted + "\n</user-request>\n";
    prompt += "\nReply with partSummary: the summary, in Markdown.\n";

    const AgentReply reply = m_agent.ask({prompt, kSchema, "", m_part.root(), true, m_model}, stop);
    std::string summary;
    try {
        summary = withSmallHeadings(Json::parse(reply.json).at("partSummary").get<std::string>());
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    if (summary.empty())
        throw AgentError("The agent did not write a summary. Please try again.");
    return summary;
}

} // namespace core
