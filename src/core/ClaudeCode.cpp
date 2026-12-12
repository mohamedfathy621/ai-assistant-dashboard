#include "core/ClaudeCode.h"

#include "core/AgentJson.h"
#include "core/Process.h"

#include <algorithm>
#include <sstream>

namespace fs = std::filesystem;
using core::cli::Json;
using core::cli::textField;

namespace core {
namespace {

// With these set, Claude Code would bill an API key instead of the user's plan.
const std::vector<std::wstring> kApiKeyVariables = {L"ANTHROPIC_API_KEY", L"ANTHROPIC_AUTH_TOKEN"};

fs::path findClaude()
{
    // The official installer's location first: a running app does not see the
    // PATH change that the installer makes.
    const fs::path home = cli::variable(L"USERPROFILE");
    if (!home.empty() && cli::isFile(home / ".local" / "bin" / "claude.exe"))
        return home / ".local" / "bin" / "claude.exe";
    // npm adds a script to PATH and keeps the program itself further down.
    return cli::findOnPath(
        {"claude.exe", fs::path("node_modules") / "@anthropic-ai" / "claude-code" / "bin" / "claude.exe"});
}

// Claude reports problems such as no login, no internet or a used-up plan here.
[[noreturn]] void throwReported(const Json &json)
{
    const auto status = json.find("api_error_status");
    const int code = status != json.end() && status->is_number_integer() ? status->get<int>() : 0;
    if (textField(json, "api_error") == "no_credential" || code == 401)
        throw AgentError("Claude Code is not signed in, or the sign-in has expired.");
    const std::string message = cli::readable(textField(json, "result"));
    throw AgentError(message.empty() ? "Claude Code reported an unknown problem." : "Claude Code says: " + message);
}

// What Claude says and does in one of its messages.
void reportMessage(const Json &event, const std::function<void(LogKind, std::string)> &report)
{
    const auto message = event.find("message");
    if (message == event.end() || !message->is_object() || !message->contains("content") ||
        !(*message)["content"].is_array())
        return;
    for (const Json &part : (*message)["content"]) {
        const std::string type = textField(part, "type");
        if (type == "text" && !cli::readable(textField(part, "text")).empty())
            report(LogKind::Agent, textField(part, "text"));
        else if (type == "tool_use" && part.contains("input"))
            report(LogKind::Tool, cli::toolText(textField(part, "name"), part["input"]));
    }
}

} // namespace

ClaudeCode::ClaudeCode() : ClaudeCode(cli::powerShellInstaller(findClaude, L"https://claude.ai/install.ps1")) {}

ClaudeCode::ClaudeCode(Setup setup) : m_setup(std::move(setup)) {}

std::string ClaudeCode::installNotice() const
{
    return "This downloads Claude Code from Anthropic (claude.ai) and installs it for your Windows user. "
           "It is a separate program with its own terms, and needs a Claude account.";
}

std::string ClaudeCode::signInNotice() const
{
    return "Claude Code will open its own window and your browser. Sign in there with your Claude account. "
           "This app does not see your login details.";
}

std::string ClaudeCode::readingNotice() const
{
    return "Only if needed. What it reads is sent to Anthropic. It cannot change files or run commands.";
}

std::string ClaudeCode::workingNotice() const
{
    return "Claude Code reads and changes files in the project and runs commands, which run with your own "
           "permissions and can reach outside the project. It is refused committing and pushing with git.";
}

fs::path ClaudeCode::requireProgram() const
{
    const fs::path program = m_setup.find();
    if (program.empty())
        throw AgentError("Claude Code is not installed.");
    return program;
}

AgentStatus ClaudeCode::status(std::stop_token stop)
{
    const fs::path program = m_setup.find();
    if (program.empty())
        return {AgentState::NotInstalled, ""};

    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.timeout = std::chrono::seconds(30);
    try {
        const ProcessResult result = runProcess(program, {L"auth", L"status", L"--json"}, options, stop);
        const Json json = Json::parse(result.output, nullptr, false);
        if (!json.is_object() || !json.contains("loggedIn") || !json["loggedIn"].is_boolean())
            return {AgentState::Problem, cli::failureText(result)};
        return {json["loggedIn"].get<bool>() ? AgentState::Ready : AgentState::SignedOut, ""};
    } catch (const Cancelled &) {
        throw;
    } catch (const std::runtime_error &error) {
        return {AgentState::Problem, error.what()};
    }
}

void ClaudeCode::install(std::stop_token stop)
{
    report(LogKind::Info, "Installing Claude Code...");
    const ProcessResult result = cli::runReported(log(), m_setup.installer, m_setup.installerArguments, {}, stop);
    if (result.exitCode != 0)
        throw AgentError("Claude Code was not installed. " + cli::failureText(result));
    if (m_setup.find().empty())
        throw AgentError("The installer finished, but Claude Code was not found.");
    report(LogKind::Info, "Claude Code is installed.");
}

void ClaudeCode::signIn(std::stop_token stop)
{
    report(LogKind::Info, "Opened the Claude Code sign-in window.");
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.ownConsole = true;
    runProcess(requireProgram(), {L"auth", L"login", L"--claudeai"}, options, stop);
    const AgentStatus now = status(stop);
    if (now.state != AgentState::Ready)
        throw AgentError("The sign-in was not completed. " + now.detail);
    report(LogKind::Info, "Signed in to Claude Code.");
}

void ClaudeCode::signOut(std::stop_token stop)
{
    report(LogKind::Info, "Signing out of Claude Code...");
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.timeout = std::chrono::seconds(60);
    const ProcessResult result = cli::runReported(log(), requireProgram(), {L"auth", L"logout"}, options, stop);
    if (status(stop).state == AgentState::Ready)
        throw AgentError("Claude Code is still signed in. " + cli::failureText(result));
    report(LogKind::Info, "Signed out of Claude Code.");
}

std::vector<AgentModel> ClaudeCode::models(std::stop_token stop)
{
    // Claude Code tells the program that starts it which models the user's plan
    // offers, in its answer to the "initialize" request. No prompt is sent, so
    // this uses none of the plan.
    ProcessOptions options;
    options.input = R"({"type":"control_request","request_id":"models","request":{"subtype":"initialize"}})" "\n";
    options.removedVariables = kApiKeyVariables;
    options.folder = cli::emptyFolder();
    options.timeout = std::chrono::seconds(60);
    const std::vector<std::wstring> arguments = {
        L"--print", L"--input-format", L"stream-json", L"--output-format", L"stream-json", L"--verbose",
        L"--safe-mode", L"--restricted", L"--strict-mcp-config",
        L"--permission-mode", L"dontAsk", L"--permission-prompts", L"none", L"--tools", L""};

    Json answer;
    const ProcessResult run = cli::runReported(log(), requireProgram(), arguments, options, stop, [&](const std::string &line) {
        const Json event = Json::parse(line, nullptr, false);
        if (answer.is_null() && textField(event, "type") == "control_response" && event.contains("response") &&
            event["response"].is_object())
            answer = event["response"];
    });

    if (!answer.is_object()) {
        if (run.error.find("unknown option") != std::string::npos)
            throw AgentError("This version of Claude Code is too old to list its models. "
                             "Run \"claude update\" in a terminal and try again.");
        throw AgentError("Claude Code could not list its models. " + cli::failureText(run));
    }
    if (textField(answer, "subtype") != "success")
        throw AgentError("Claude Code could not list its models. " + cli::readable(textField(answer, "error")));

    std::vector<AgentModel> models;
    const auto list = answer.find("response");
    if (list != answer.end() && list->is_object() && list->contains("models") && (*list)["models"].is_array()) {
        for (const Json &model : (*list)["models"]) {
            const std::string value = textField(model, "value");
            // The app has its own Default.
            if (value.empty() || value == "default")
                continue;
            // The full model id, such as claude-sonnet-5-5 for the "sonnet" alias.
            const std::string resolved = textField(model, "resolvedModel");
            const std::string id = resolved.empty() ? value : resolved;
            const std::string shown = textField(model, "displayName");
            const bool listed = std::any_of(models.begin(), models.end(), [&](const auto &m) { return m.id == id; });
            if (!listed)
                models.push_back({id, shown.empty() ? id : shown});
        }
    }
    if (models.empty())
        throw AgentError("Claude Code listed no models.");
    return models;
}

std::vector<UsageLimit> ClaudeCode::usage(std::stop_token stop)
{
    // Claude Code answers "/usage" itself, without asking the model, so this
    // uses none of the plan. The answer carries a usage report.
    ProcessOptions options;
    options.input = "/usage";
    options.removedVariables = kApiKeyVariables;
    options.folder = cli::emptyFolder();
    options.timeout = std::chrono::seconds(60);
    const std::vector<std::wstring> arguments = {
        L"--print", L"--output-format", L"stream-json", L"--verbose", L"--no-session-persistence",
        L"--safe-mode", L"--strict-mcp-config", L"--tools", L""};
    const ProcessResult run = runProcess(requireProgram(), arguments, options, stop);

    Json limits;
    bool reported = false;
    std::istringstream lines(run.output);
    std::string line;
    while (std::getline(lines, line)) {
        const Json event = Json::parse(line, nullptr, false);
        if (!event.is_object() || !event.contains("usage_report"))
            continue;
        reported = true;
        const Json &report = event["usage_report"];
        if (report.is_object() && report.contains("rate_limits") && report["rate_limits"].is_object())
            limits = report["rate_limits"].value("limits", Json());
    }
    if (!reported) {
        if (run.error.find("unknown option") != std::string::npos)
            throw AgentError("This version of Claude Code is too old to report usage. "
                             "Run \"claude update\" in a terminal and try again.");
        throw AgentError("Claude Code did not report the plan's usage. " + cli::failureText(run));
    }
    if (!limits.is_array() || limits.empty())
        throw AgentError("Claude Code could not get the plan's usage. Signing in again may help.");

    std::vector<UsageLimit> result;
    for (const Json &limit : limits) {
        if (!limit.is_object() || !limit.contains("percent") || !limit["percent"].is_number())
            continue;
        const std::string kind = textField(limit, "kind");
        std::string name = kind == "session"           ? "5-hour session"
                           : kind.starts_with("weekly") ? "Weekly"
                                                        : textField(limit, "group");
        // A limit for one model, such as a weekly limit for Opus.
        if (limit.contains("scope") && limit["scope"].is_object()) {
            for (const char *part : {"model", "surface"}) {
                const auto scope = limit["scope"].find(part);
                if (scope != limit["scope"].end() && scope->is_object() && !textField(*scope, "display_name").empty())
                    name += " (" + textField(*scope, "display_name") + ")";
            }
        }
        if (name.empty())
            name = kind.empty() ? "Limit" : kind;
        result.push_back({name, std::clamp(limit["percent"].get<double>() / 100.0, 0.0, 1.0),
                          cli::parseTime(textField(limit, "resets_at"))});
    }
    if (result.empty())
        throw AgentError("Claude Code could not get the plan's usage. Signing in again may help.");
    return result;
}

AgentReply ClaudeCode::ask(const AgentRequest &request, std::stop_token stop)
{
    const fs::path program = requireProgram();

    ProcessOptions options;
    options.input = request.prompt;
    options.removedVariables = kApiKeyVariables;
    options.folder = cli::fullPath(request.folder);
    options.timeout = request.timeLimit;
    const bool reading = request.allowReading || request.allowWorking;
    if (!reading) {
        // Start outside the project, so that nothing about it is picked up.
        options.folder = cli::emptyFolder();
    }

    const auto wide = [](const std::string &ascii) { return std::wstring(ascii.begin(), ascii.end()); };
    std::vector<std::wstring> arguments = {
        // Events as they happen, so that the log can show the work.
        L"--print", L"--output-format", L"stream-json", L"--verbose", L"--json-schema", wide(request.schema),
        // Ignore the project's own hooks, plugins, servers and settings, which
        // could run programs, and keep file access inside the folder.
        L"--safe-mode", L"--restricted", L"--strict-mcp-config",
        L"--permission-mode", L"dontAsk", L"--permission-prompts", L"none"};
    const std::wstring tools = request.allowWorking ? L"Read,Glob,Grep,Edit,Write,NotebookEdit,Bash,PowerShell"
                               : reading            ? L"Read,Glob,Grep"
                                                    : L"";
    arguments.insert(arguments.end(), {L"--tools", tools});
    // In dontAsk mode a tool is refused unless it is allowed as well.
    if (reading)
        arguments.insert(arguments.end(), {L"--allowedTools", tools});
    // The app makes the commits, and nothing is pushed. The app's own files are
    // for the app to change: this keeps the file tools away from them, and the
    // app puts them back if a command changes them.
    if (request.allowWorking)
        arguments.insert(arguments.end(),
                         {L"--disallowedTools", L"Bash(git commit:*)", L"Bash(git push:*)", L"PowerShell(git commit:*)",
                          L"PowerShell(git push:*)", L"Edit(./.ai-dashboard/**)"});
    if (!request.model.empty()) {
        arguments.push_back(L"--model");
        arguments.push_back(wide(request.model));
    }
    if (!request.conversation.empty()) {
        arguments.push_back(L"--resume");
        arguments.push_back(wide(request.conversation));
    }

    report(LogKind::Info, cli::startText(name(), request, options.folder));
    const auto begin = std::chrono::steady_clock::now();
    Json result;
    const ProcessResult run = cli::runReported(log(), program, arguments, options, stop, [&](const std::string &line) {
        const Json event = Json::parse(line, nullptr, false);
        if (!event.is_object())
            return;
        const std::string type = textField(event, "type");
        if (type == "result")
            result = event;
        else if (type == "system" && textField(event, "subtype") == "init" && !textField(event, "model").empty())
            report(LogKind::Info, "Model: " + textField(event, "model"));
        else if (type == "assistant")
            reportMessage(event, [this](LogKind kind, std::string text) { report(kind, std::move(text)); });
    });

    if (!result.is_object()) {
        if (run.error.find("unknown option") != std::string::npos)
            throw AgentError("This version of Claude Code is too old. Run \"claude update\" in a terminal and try again.");
        throw AgentError("Claude Code did not answer. " + cli::failureText(run));
    }
    if (result.contains("is_error") && result["is_error"] == true)
        throwReported(result);
    const std::string conversation = textField(result, "session_id");
    if (!result.contains("structured_output") || conversation.empty())
        throw AgentError("Claude Code's answer could not be used. Please try again.");
    report(LogKind::Info, "Claude Code finished in " + cli::duration(std::chrono::steady_clock::now() - begin) + ".");
    return {result["structured_output"].dump(), conversation};
}

} // namespace core
