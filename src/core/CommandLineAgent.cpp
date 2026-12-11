#include "core/CommandLineAgent.h"

#include "core/TextFile.h"

#include <windows.h>

#include <algorithm>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace core::cli {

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

fs::path findOnPath(const std::vector<fs::path> &candidates)
{
    const std::wstring path = variable(L"PATH");
    for (std::size_t start = 0; start < path.size();) {
        const std::size_t end = std::min(path.find(L';', start), path.size());
        const fs::path folder = path.substr(start, end - start);
        start = end + 1;
        if (!folder.is_absolute() || folder.wstring().find(L"WindowsApps") != std::wstring::npos)
            continue;
        for (const fs::path &candidate : candidates) {
            if (isFile(folder / candidate))
                return folder / candidate;
        }
    }
    return {};
}

Setup powerShellInstaller(std::function<fs::path()> find, const std::wstring &url)
{
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    return {std::move(find),
            fs::path(system) / "WindowsPowerShell" / "v1.0" / "powershell.exe",
            {L"-NoProfile", L"-NonInteractive", L"-ExecutionPolicy", L"Bypass", L"-Command",
             L"$ErrorActionPreference = 'Stop'; [Net.ServicePointManager]::SecurityProtocol = 'Tls12'; "
             L"Invoke-RestMethod " + url + L" | Invoke-Expression"}};
}

fs::path emptyFolder()
{
    const fs::path folder = fs::temp_directory_path() / "ai-assistant-dashboard";
    fs::create_directories(folder);
    return folder;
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

ProcessResult runReported(AgentLog *log, const fs::path &program, const std::vector<std::wstring> &arguments,
                          ProcessOptions options, std::stop_token stop,
                          std::function<void(const std::string &line)> onOutputLine)
{
    options.onLine = [log, onOutputLine](const std::string &line, bool error) {
        if (log && !line.empty()) {
            try {
                // Installers print in the console's code page, not UTF-8.
                log->write(LogKind::Raw, decodeText(line));
            } catch (const std::runtime_error &) {
                log->write(LogKind::Raw, "(a line that is not text)");
            }
        }
        if (!error && onOutputLine)
            onOutputLine(line);
    };
    return runProcess(program, arguments, options, stop);
}

std::string startText(const std::string &agent, const AgentRequest &request, const fs::path &folder)
{
    const std::u8string where = folder.u8string();
    return agent + (request.conversation.empty() ? " started" : " continued the conversation") + ", with " +
           (request.model.empty() ? "its default model" : "model " + request.model) + ", " +
           (request.allowReading ? "reading the project" : "without the project's files") + ", in " +
           std::string(where.begin(), where.end());
}

std::string duration(std::chrono::steady_clock::duration time)
{
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time).count();
    if (seconds < 60)
        return std::to_string(seconds) + (seconds == 1 ? " second" : " seconds");
    const auto minutes = seconds / 60;
    return std::to_string(minutes) + (minutes == 1 ? " minute " : " minutes ") + std::to_string(seconds % 60) +
           (seconds % 60 == 1 ? " second" : " seconds");
}

} // namespace core::cli
