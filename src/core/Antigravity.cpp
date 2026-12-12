#include "core/Antigravity.h"

#include "core/AgentJson.h"
#include "core/Process.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <sstream>

namespace fs = std::filesystem;
using core::cli::Json;
using core::cli::textField;

namespace core {
namespace {

// With these set, Antigravity would bill an API key or a Google Cloud project
// instead of the user's own plan.
const std::vector<std::wstring> kApiKeyVariables = {L"GEMINI_API_KEY", L"GOOGLE_API_KEY", L"AGY_ADC_AUTH"};

// Settings for this run only; the user's own settings file is not changed.
// "Default" agent mode asks before changing files, and a run without a window
// refuses whatever it would ask about. The deny rules win over any commands the
// user has allowed for their own work. Without permission to read, "strict"
// refuses reading too.
const char *const kReadingSettings =
    R"json({"agentMode":"","toolPermission":"request-review","permissions":{"deny":["command(*)","mcp(*)"]}})json";
const char *const kClosedSettings =
    R"json({"agentMode":"","toolPermission":"strict","permissions":{"deny":["command(*)","mcp(*)"]}})json";
// To implement a plan: with --mode accept-edits it changes files without
// asking, and the allow rule lets it run commands. The app makes the commits
// and nothing is pushed; the "git push" rule holds, but tests showed that
// "git commit" rules do not, so the agent is also told not to commit.
const char *const kWorkingSettings =
    R"json({"agentMode":"","toolPermission":"request-review","permissions":{"allow":["command(*)"],"deny":["mcp(*)","command(git push)","command(git commit)"]}})json";

using VersionNumber = std::array<int, 3>;
// The first with "agy login --status" and "agy logout".
constexpr VersionNumber kMinimumVersion = {1, 5, 28};

std::string toString(const VersionNumber &version)
{
    return std::to_string(version[0]) + "." + std::to_string(version[1]) + "." + std::to_string(version[2]);
}

fs::path findAgy()
{
    // The official installer's location first: a running app does not see the
    // PATH change that the installer makes.
    const fs::path local = cli::variable(L"LOCALAPPDATA");
    if (!local.empty() && cli::isFile(local / "agy" / "bin" / "agy.exe"))
        return local / "agy" / "bin" / "agy.exe";
    return cli::findOnPath({"agy.exe"});
}

// The first "a.b.c" in the text, or nothing.
std::optional<VersionNumber> versionIn(const std::string &text)
{
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(text[i])) ||
            (i > 0 && std::isdigit(static_cast<unsigned char>(text[i - 1]))))
            continue;
        std::istringstream in(text.substr(i));
        VersionNumber version{};
        char dot1 = 0, dot2 = 0;
        if (in >> version[0] >> dot1 >> version[1] >> dot2 >> version[2] && dot1 == '.' && dot2 == '.')
            return version;
    }
    return std::nullopt;
}

bool mentions(std::string text, std::initializer_list<const char *> words)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return std::any_of(words.begin(), words.end(), [&](const char *word) { return text.find(word) != std::string::npos; });
}

// The last "result" event of a stream-json run, or null.
Json resultOf(const std::string &output)
{
    Json result;
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
        const Json event = Json::parse(line, nullptr, false);
        if (event.is_object() && textField(event, "event") == "result" && event.contains("result") &&
            event["result"].is_object())
            result = event["result"];
    }
    return result;
}

// Antigravity reports problems such as no sign-in, no internet or a used-up plan
// in the result's error.
[[noreturn]] void throwReported(const Json &result, const ProcessResult &run)
{
    std::string message = cli::readable(textField(result, "error"));
    if (message.empty())
        message = cli::failureText(run);
    if (mentions(message, {"sign in", "signed in", "log in", "login", "unauthenticated", "authentication",
                           "credential"}))
        throw AgentError("Google Antigravity is not signed in, or the sign-in has expired.");
    throw AgentError("Google Antigravity says: " + message);
}

// What Antigravity says and does, from one of the events it prints as it works.
void reportEvent(const Json &event, const std::function<void(LogKind, std::string)> &report)
{
    const std::string kind = textField(event, "event");
    if (kind == "init" && !textField(event["init"], "model").empty()) {
        report(LogKind::Info, "Model: " + textField(event["init"], "model"));
        return;
    }
    if (kind != "step_update" || !event["step_update"].is_object())
        return;
    const Json &step = event["step_update"];
    const std::string type = textField(step, "step_type");
    const std::string state = textField(step, "state");
    if (type == "tool" && state == "ACTIVE")
        report(LogKind::Tool, cli::toolText(textField(step, "tool_name"),
                                            step.contains("tool_info") ? step["tool_info"].value("parameters", Json())
                                                                       : Json()));
    else if (type == "agent_response" && !cli::readable(textField(step, "text_delta")).empty())
        report(LogKind::Agent, textField(step, "text_delta"));
    else if (state != "ACTIVE" && state != "DONE" && !state.empty())
        report(LogKind::Error, "A step ended as " + state + (type.empty() ? "" : " (" + type + ")") + ".");
}

} // namespace

Antigravity::Antigravity()
    : Antigravity(cli::powerShellInstaller(findAgy, L"https://antigravity.google/cli/install.ps1"))
{
}

Antigravity::Antigravity(Setup setup) : m_setup(std::move(setup)) {}

std::string Antigravity::installNotice() const
{
    return "This downloads Antigravity CLI from Google (antigravity.google) and installs it for your Windows user. "
           "It is a separate program with its own terms, and needs a Google account.";
}

std::string Antigravity::signInNotice() const
{
    return "Google Antigravity will open its own window and your browser. Sign in there with your Google account. "
           "This app does not see your login details.";
}

std::string Antigravity::readingNotice() const
{
    return "Only if needed. What it reads is sent to Google. It is told not to change files, and cannot run commands. "
           "Antigravity hooks that the project itself sets up do run.";
}

std::string Antigravity::workingNotice() const
{
    return "Google Antigravity reads and changes files in the project and runs commands, which run with your own "
           "permissions and can reach outside the project. It is refused pushing with git, and told not to commit. "
           "Antigravity hooks that the project itself sets up do run.";
}

fs::path Antigravity::requireProgram() const
{
    const fs::path program = m_setup.find();
    if (program.empty())
        throw AgentError("Google Antigravity is not installed.");
    return program;
}

AgentStatus Antigravity::status(std::stop_token stop)
{
    const fs::path program = m_setup.find();
    if (program.empty())
        return {AgentState::NotInstalled, ""};

    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.timeout = std::chrono::seconds(30);
    try {
        const ProcessResult version = runProcess(program, {L"--version"}, options, stop);
        const auto number = versionIn(version.output);
        if (version.exitCode != 0 || !number)
            return {AgentState::Problem, cli::failureText(version)};
        if (*number < kMinimumVersion)
            return {AgentState::Outdated, "Version " + toString(*number) + " is installed. This app needs " +
                                              toString(kMinimumVersion) + " or newer."};

        const ProcessResult login = runProcess(program, {L"login", L"--status"}, options, stop);
        if (login.exitCode == 0)
            return {AgentState::Ready, ""};
        if (login.exitCode == 1)
            return {AgentState::SignedOut, ""};
        return {AgentState::Problem, cli::failureText(login)};
    } catch (const Cancelled &) {
        throw;
    } catch (const std::runtime_error &error) {
        return {AgentState::Problem, error.what()};
    }
}

void Antigravity::install(std::stop_token stop)
{
    report(LogKind::Info, "Installing Google Antigravity...");
    const ProcessResult result = cli::runReported(log(), m_setup.installer, m_setup.installerArguments, {}, stop);
    if (result.exitCode != 0)
        throw AgentError("Google Antigravity was not installed. " + cli::failureText(result));
    const AgentStatus now = status(stop);
    if (now.state == AgentState::NotInstalled)
        throw AgentError("The installer finished, but Google Antigravity was not found.");
    if (now.state == AgentState::Outdated)
        throw AgentError("The installer finished, but Google Antigravity is still too old. " + now.detail);
    report(LogKind::Info, "Google Antigravity is installed.");
}

void Antigravity::signIn(std::stop_token stop)
{
    report(LogKind::Info, "Opened the Google Antigravity sign-in window.");
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.ownConsole = true;
    runProcess(requireProgram(), {L"login"}, options, stop);
    const AgentStatus now = status(stop);
    if (now.state != AgentState::Ready)
        throw AgentError("The sign-in was not completed. " + now.detail);
    report(LogKind::Info, "Signed in to Google Antigravity.");
}

void Antigravity::signOut(std::stop_token stop)
{
    report(LogKind::Info, "Signing out of Google Antigravity...");
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.timeout = std::chrono::seconds(60);
    const ProcessResult result = cli::runReported(log(), requireProgram(), {L"logout"}, options, stop);
    if (status(stop).state == AgentState::Ready)
        throw AgentError("Google Antigravity is still signed in. " + cli::failureText(result));
    report(LogKind::Info, "Signed out of Google Antigravity.");
}

std::vector<AgentModel> Antigravity::models(std::stop_token stop)
{
    // "agy models" lists the models of the user's plan, one per line: the id, a
    // tab, and the name. It needs a sign-in, and starts no conversation.
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.timeout = std::chrono::seconds(60);
    const ProcessResult result = runProcess(requireProgram(), {L"models"}, options, stop);
    if (result.exitCode != 0)
        throw AgentError("Google Antigravity could not list its models. " + cli::failureText(result));

    std::vector<AgentModel> models;
    std::istringstream lines(result.output);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const auto tab = line.find('\t');
        if (tab == std::string::npos || tab == 0 || line.find(' ') < tab)
            continue; // not a model, such as "Fetching available models..."
        models.push_back({line.substr(0, tab), line.substr(tab + 1)});
    }
    if (models.empty())
        throw AgentError("Google Antigravity listed no models. " + cli::failureText(result));
    return models;
}

std::vector<UsageLimit> Antigravity::usage(std::stop_token stop)
{
    // "agy usage" reports the plan's quota in groups of models, each with its
    // limits ("buckets"). It needs a sign-in, and starts no conversation.
    ProcessOptions options;
    options.removedVariables = kApiKeyVariables;
    options.timeout = std::chrono::seconds(60);
    const ProcessResult result = runProcess(requireProgram(), {L"usage", L"--json"}, options, stop);
    const Json json = Json::parse(result.output, nullptr, false);
    if (result.exitCode != 0 || !json.is_object())
        throw AgentError("Google Antigravity could not report its usage. " + cli::failureText(result));
    if (textField(json, "status") != "SUCCESS")
        throw AgentError("Google Antigravity could not report its usage. " +
                         cli::readable(textField(json, "error").empty() ? result.output : textField(json, "error")));

    std::vector<UsageLimit> limits;
    const Json groups = json.contains("command") && json["command"].is_object() && json["command"].contains("data") &&
                                json["command"]["data"].is_object()
                            ? json["command"]["data"].value("groups", Json())
                            : Json();
    for (const Json &group : groups.is_array() ? groups : Json::array()) {
        const Json buckets = group.is_object() ? group.value("buckets", Json()) : Json();
        for (const Json &bucket : buckets.is_array() ? buckets : Json::array()) {
            if (!bucket.is_object() || !bucket.contains("remaining_fraction") ||
                !bucket["remaining_fraction"].is_number())
                continue;
            const std::string window = textField(bucket, "window");
            std::string name = window == "weekly" ? "Weekly" : window == "daily" ? "Daily" : textField(bucket, "name");
            if (!textField(group, "name").empty())
                name += " (" + textField(group, "name") + ")";
            limits.push_back({name, std::clamp(1.0 - bucket["remaining_fraction"].get<double>(), 0.0, 1.0),
                              cli::parseTime(textField(bucket, "reset_time"))});
        }
    }
    if (limits.empty())
        throw AgentError("Google Antigravity reported no usage limits.");
    return limits;
}

AgentReply Antigravity::ask(const AgentRequest &request, std::stop_token stop)
{
    const fs::path program = requireProgram();

    // The prompt goes in as a message on standard input: instructions can be
    // longer than a command line allows.
    ProcessOptions options;
    options.input = Json{{"event", "user"}, {"message", {{"content", request.prompt}}}}.dump() + "\n";
    options.removedVariables = kApiKeyVariables;
    options.timeout = request.timeLimit;
    // Without permission, start outside the project, so that nothing about it is
    // picked up.
    const bool reading = request.allowReading || request.allowWorking;
    options.folder = reading ? cli::fullPath(request.folder) : cli::emptyFolder();

    const auto wide = [](const std::string &ascii) { return std::wstring(ascii.begin(), ascii.end()); };
    std::vector<std::wstring> arguments = {
        L"--input-format", L"stream-json", L"--output-format", L"stream-json", L"--disable-slash-commands",
        L"--settings", wide(request.allowWorking ? kWorkingSettings : reading ? kReadingSettings : kClosedSettings),
        L"--json-schema", wide(request.schema)}; // plain ASCII
    if (request.allowWorking)
        arguments.insert(arguments.end(), {L"--mode", L"accept-edits"});
    if (!request.model.empty()) {
        arguments.push_back(L"--model");
        arguments.push_back(wide(request.model));
    }
    if (!request.conversation.empty()) {
        arguments.push_back(L"--conversation");
        arguments.push_back(wide(request.conversation));
    }

    report(LogKind::Info, cli::startText(name(), request, options.folder));
    const auto begin = std::chrono::steady_clock::now();
    const ProcessResult run = cli::runReported(log(), program, arguments, options, stop, [this](const std::string &line) {
        const Json event = Json::parse(line, nullptr, false);
        if (event.is_object())
            reportEvent(event, [this](LogKind kind, std::string text) { report(kind, std::move(text)); });
    });
    const Json result = resultOf(run.output);
    if (!result.is_object()) {
        if (mentions(run.error, {"flag provided but not defined", "unknown flag"}))
            throw AgentError("This version of Google Antigravity is too old. Run \"agy update\" in a terminal and "
                             "try again.");
        throw AgentError("Google Antigravity did not answer. " + cli::failureText(run));
    }
    if (textField(result, "status") != "SUCCESS")
        throwReported(result, run);

    const auto output = result.find("structured_output");
    const std::string conversation = textField(result, "conversation_id");
    if (output == result.end() || !output->is_object() || conversation.empty()) {
        const auto denied = result.find("denied_actions");
        if (denied != result.end() && denied->is_array() && !denied->empty())
            throw AgentError("Google Antigravity tried to do something it is not allowed to (" +
                             textField(denied->front(), "action") + "), and stopped. Please try again.");
        throw AgentError("Google Antigravity's answer could not be used. Please try again.");
    }
    report(LogKind::Info,
           "Google Antigravity finished in " + cli::duration(std::chrono::steady_clock::now() - begin) + ".");
    return {output->dump(), conversation};
}

} // namespace core
