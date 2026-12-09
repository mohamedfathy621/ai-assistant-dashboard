#include "core/ClaudeCode.h"

#include "core/Process.h"
#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <system_error>

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace core {
namespace {

// With these set, Claude Code would bill an API key instead of the user's plan.
const std::vector<std::wstring> kApiKeyVariables = {L"ANTHROPIC_API_KEY", L"ANTHROPIC_AUTH_TOKEN"};

std::wstring variable(const wchar_t *name)
{
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0)
        return {};
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), size));
    return value;
}

bool isFile(const fs::path &file)
{
    std::error_code ec;
    return fs::is_regular_file(file, ec);
}

fs::path findClaude()
{
    // The official installer's location first: a running app does not see the
    // PATH change that the installer makes.
    const fs::path home = variable(L"USERPROFILE");
    if (!home.empty() && isFile(home / ".local" / "bin" / "claude.exe"))
        return home / ".local" / "bin" / "claude.exe";

    const std::wstring path = variable(L"PATH");
    for (std::size_t start = 0; start < path.size();) {
        const std::size_t end = std::min(path.find(L';', start), path.size());
        const fs::path folder = path.substr(start, end - start);
        start = end + 1;
        // Store apps put shortcuts in WindowsApps: a claude.exe there would be
        // the desktop app, not Claude Code.
        if (!folder.is_absolute() || folder.wstring().find(L"WindowsApps") != std::wstring::npos)
            continue;
        // npm adds a script to PATH and keeps the program itself further down.
        for (const fs::path &file :
             {folder / "claude.exe", folder / "node_modules" / "@anthropic-ai" / "claude-code" / "bin" / "claude.exe"}) {
            if (isFile(file))
                return file;
        }
    }
    return {};
}

ClaudeCode::Setup officialSetup()
{
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    return {findClaude,
            fs::path(system) / "WindowsPowerShell" / "v1.0" / "powershell.exe",
            {L"-NoProfile", L"-NonInteractive", L"-ExecutionPolicy", L"Bypass", L"-Command",
             L"$ErrorActionPreference = 'Stop'; [Net.ServicePointManager]::SecurityProtocol = 'Tls12'; "
             L"Invoke-RestMethod https://claude.ai/install.ps1 | Invoke-Expression"}};
}

std::string readable(const std::string &bytes)
{
    std::string text;
    try {
        text = decodeText(bytes);
    } catch (const std::runtime_error &) {
        return {};
    }
    const auto first = text.find_first_not_of(" \n\t");
    if (first == std::string::npos)
        return {};
    text = text.substr(first, text.find_last_not_of(" \n\t") - first + 1);
    if (text.size() > 600) {
        std::size_t cut = 600;
        while ((text[cut] & 0xC0) == 0x80) // do not split a character
            --cut;
        text = text.substr(0, cut) + "...";
    }
    return text;
}

std::string failureText(const ProcessResult &result)
{
    for (const std::string &text : {readable(result.error), readable(result.output)}) {
        if (!text.empty())
            return text;
    }
    return "It stopped with code " + std::to_string(result.exitCode) + ".";
}

std::string textField(const Json &json, const char *name)
{
    const auto field = json.find(name);
    return field != json.end() && field->is_string() ? field->get<std::string>() : std::string();
}

// Claude reports problems such as no login, no internet or a used-up plan here.
[[noreturn]] void throwReported(const Json &json)
{
    const auto status = json.find("api_error_status");
    const int code = status != json.end() && status->is_number_integer() ? status->get<int>() : 0;
    if (textField(json, "api_error") == "no_credential" || code == 401)
        throw AgentError("Claude Code is not signed in, or the sign-in has expired.");
    const std::string message = readable(textField(json, "result"));
    throw AgentError(message.empty() ? "Claude Code reported an unknown problem." : "Claude Code says: " + message);
}

} // namespace

ClaudeCode::ClaudeCode() : ClaudeCode(officialSetup()) {}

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
            return {AgentState::Problem, failureText(result)};
        return {json["loggedIn"].get<bool>() ? AgentState::Ready : AgentState::SignedOut, ""};
    } catch (const Cancelled &) {
        throw;
    } catch (const std::runtime_error &error) {
        return {AgentState::Problem, error.what()};
    }
}

void ClaudeCode::install(std::stop_token stop)
{
    const ProcessResult result = runProcess(m_setup.installer, m_setup.installerArguments, {}, stop);
    if (result.exitCode != 0)
        throw AgentError("Claude Code was not installed. " + failureText(result));
    if (m_setup.find().empty())
        throw AgentError("The installer finished, but Claude Code was not found.");
}

void ClaudeCode::signIn(std::stop_token stop)
{
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.ownConsole = true;
    runProcess(requireProgram(), {L"auth", L"login", L"--claudeai"}, options, stop);
    const AgentStatus now = status(stop);
    if (now.state != AgentState::Ready)
        throw AgentError("The sign-in was not completed. " + now.detail);
}

AgentReply ClaudeCode::ask(const AgentRequest &request, std::stop_token stop)
{
    const fs::path program = requireProgram();

    ProcessOptions options;
    options.input = request.prompt;
    options.removedVariables = kApiKeyVariables;
    options.folder = request.folder;
    if (!request.allowReading) {
        // Start outside the project, so that nothing about it is picked up.
        options.folder = fs::temp_directory_path() / "ai-assistant-dashboard";
        fs::create_directories(options.folder);
    }

    const std::wstring schema(request.schema.begin(), request.schema.end()); // plain ASCII
    std::vector<std::wstring> arguments = {
        L"--print", L"--output-format", L"json", L"--json-schema", schema,
        // Ignore the project's own hooks, plugins, servers and settings, which
        // could run programs, and keep file access inside the folder.
        L"--safe-mode", L"--restricted", L"--strict-mcp-config",
        L"--permission-mode", L"dontAsk", L"--permission-prompts", L"none",
        L"--tools", request.allowReading ? L"Read,Glob,Grep" : L""};
    if (!request.conversation.empty()) {
        arguments.push_back(L"--resume");
        arguments.emplace_back(request.conversation.begin(), request.conversation.end());
    }

    const ProcessResult result = runProcess(program, arguments, options, stop);
    const Json json = Json::parse(result.output, nullptr, false);
    if (!json.is_object()) {
        if (result.error.find("unknown option") != std::string::npos)
            throw AgentError("This version of Claude Code is too old. Run \"claude update\" in a terminal and try again.");
        throw AgentError("Claude Code did not answer. " + failureText(result));
    }
    if (json.contains("is_error") && json["is_error"] == true)
        throwReported(json);
    const std::string conversation = textField(json, "session_id");
    if (!json.contains("structured_output") || conversation.empty())
        throw AgentError("Claude Code's answer could not be used. Please try again.");
    return {json["structured_output"].dump(), conversation};
}

} // namespace core
