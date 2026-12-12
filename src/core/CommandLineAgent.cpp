#include "core/CommandLineAgent.h"

#include "core/TextFile.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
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

fs::path fullPath(const fs::path &folder)
{
    const std::wstring path = folder.wstring();
    const DWORD size = GetLongPathNameW(path.c_str(), nullptr, 0);
    if (size == 0)
        return folder;
    std::wstring full(size, L'\0');
    const DWORD length = GetLongPathNameW(path.c_str(), full.data(), size);
    if (length == 0 || length >= size)
        return folder;
    full.resize(length);
    return full;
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
           (request.allowWorking   ? "changing the project and running commands"
            : request.allowReading ? "reading the project"
                                   : "without the project's files") +
           ", in " +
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

std::optional<std::chrono::system_clock::time_point> parseTime(const std::string &text)
{
    using namespace std::chrono;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    int used = 0;
    if (std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &month, &day, &hour, &minute, &second, &used) !=
            6 ||
        used != 19)
        return std::nullopt;
    const year_month_day date{std::chrono::year(year), std::chrono::month(month), std::chrono::day(day)};
    if (!date.ok() || hour > 23 || minute > 59 || second > 60)
        return std::nullopt;
    std::size_t at = 19;
    if (at < text.size() && text[at] == '.') { // a fraction of a second, ignored
        ++at;
        while (at < text.size() && std::isdigit(static_cast<unsigned char>(text[at])))
            ++at;
    }
    minutes offset{0};
    const std::string zone = text.substr(at);
    if (zone == "Z" || zone.empty()) {
    } else if (int zoneHour = 0, zoneMinute = 0, count = 0;
               zone.size() == 6 && (zone[0] == '+' || zone[0] == '-') &&
               std::sscanf(zone.c_str() + 1, "%2d:%2d%n", &zoneHour, &zoneMinute, &count) == 2 && count == 5) {
        offset = hours(zoneHour) + minutes(zoneMinute);
        if (zone[0] == '-')
            offset = -offset;
    } else {
        return std::nullopt;
    }
    return system_clock::time_point(sys_days(date) + hours(hour) + minutes(minute) + seconds(second) - offset);
}

} // namespace core::cli
