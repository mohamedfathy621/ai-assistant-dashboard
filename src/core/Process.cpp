#include "core/Process.h"

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <memory>
#include <string_view>
#include <thread>

namespace core {
namespace {

struct HandleCloser {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<HANDLE, HandleCloser>;

struct Pipe {
    Handle read;
    Handle write;

    Pipe()
    {
        SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE readEnd = nullptr, writeEnd = nullptr;
        if (!CreatePipe(&readEnd, &writeEnd, &inheritable, 0))
            throw std::runtime_error("Windows could not create a pipe.");
        read.reset(readEnd);
        write.reset(writeEnd);
    }
};

// Limits what a new process inherits to the given handles. Otherwise two
// programs started at the same time would hold each other's pipes open.
class InheritList {
public:
    explicit InheritList(std::vector<HANDLE> handles) : m_handles(std::move(handles))
    {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        m_buffer.resize(size);
        if (!InitializeProcThreadAttributeList(get(), 1, 0, &size))
            throw std::runtime_error("Windows could not prepare the program.");
        UpdateProcThreadAttribute(get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, m_handles.data(),
                                  m_handles.size() * sizeof(HANDLE), nullptr, nullptr);
    }
    ~InheritList() { DeleteProcThreadAttributeList(get()); }
    InheritList(const InheritList &) = delete;
    InheritList &operator=(const InheritList &) = delete;

    LPPROC_THREAD_ATTRIBUTE_LIST get() { return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_buffer.data()); }

private:
    std::vector<HANDLE> m_handles;
    std::vector<char> m_buffer;
};

// Quotes an argument the way Windows programs split their command line.
void appendArgument(std::wstring &line, const std::wstring &argument)
{
    if (!line.empty())
        line += L' ';
    line += L'"';
    std::size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        line.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        line += c;
    }
    line.append(backslashes * 2, L'\\');
    line += L'"';
}

std::wstring environmentWithout(const std::vector<std::wstring> &removed)
{
    std::wstring block;
    wchar_t *const all = GetEnvironmentStringsW();
    for (const wchar_t *entry = all; *entry; entry += std::wcslen(entry) + 1) {
        const std::wstring_view text = entry;
        const std::wstring name(text.substr(0, text.find(L'=', 1)));
        const bool hide = std::any_of(removed.begin(), removed.end(), [&](const std::wstring &other) {
            return _wcsicmp(name.c_str(), other.c_str()) == 0;
        });
        if (!hide)
            block.append(text).push_back(L'\0');
    }
    FreeEnvironmentStringsW(all);
    block.push_back(L'\0');
    return block;
}

void readAll(HANDLE pipe, std::string &out, const ProcessOptions &options, bool error)
{
    char buffer[4096];
    DWORD count = 0;
    std::size_t lineStart = 0;
    const auto report = [&](std::size_t end) {
        std::string line = out.substr(lineStart, end - lineStart);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        options.onLine(line, error);
    };
    while (ReadFile(pipe, buffer, sizeof buffer, &count, nullptr) && count > 0) {
        out.append(buffer, count);
        if (!options.onLine)
            continue;
        for (std::size_t end = out.find('\n', lineStart); end != std::string::npos; end = out.find('\n', lineStart)) {
            report(end);
            lineStart = end + 1;
        }
    }
    if (options.onLine && lineStart < out.size())
        report(out.size());
}

void writeAll(Handle pipe, std::string_view text)
{
    DWORD count = 0;
    while (!text.empty() &&
           WriteFile(pipe.get(), text.data(), static_cast<DWORD>(std::min<std::size_t>(text.size(), 65536)), &count,
                     nullptr))
        text.remove_prefix(count);
}

} // namespace

ProcessResult runProcess(const std::filesystem::path &program, const std::vector<std::wstring> &arguments,
                         const ProcessOptions &options, std::stop_token stop)
{
    if (stop.stop_requested())
        throw Cancelled();

    std::wstring commandLine;
    appendArgument(commandLine, program.wstring());
    for (const std::wstring &argument : arguments)
        appendArgument(commandLine, argument);
    if (!options.rawArguments.empty())
        commandLine += L" " + options.rawArguments;
    std::wstring environment = environmentWithout(options.removedVariables);

    const Handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof limits);

    Pipe input, output, error;
    // Our own ends must not be inherited, or the pipes would never close.
    SetHandleInformation(input.write.get(), HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(output.read.get(), HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(error.read.get(), HANDLE_FLAG_INHERIT, 0);
    InheritList inherited({input.read.get(), output.write.get(), error.write.get()});

    STARTUPINFOEXW startup{};
    DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
    if (options.ownConsole) {
        startup.StartupInfo.cb = sizeof(STARTUPINFOW);
        flags |= CREATE_NEW_CONSOLE;
    } else {
        startup.StartupInfo.cb = sizeof(STARTUPINFOEXW);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = input.read.get();
        startup.StartupInfo.hStdOutput = output.write.get();
        startup.StartupInfo.hStdError = error.write.get();
        startup.lpAttributeList = inherited.get();
        flags |= CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
    }

    PROCESS_INFORMATION info{};
    if (!CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, !options.ownConsole, flags,
                        environment.data(), options.folder.empty() ? nullptr : options.folder.c_str(),
                        &startup.StartupInfo, &info))
        throw std::runtime_error("The program could not be started (Windows error " + std::to_string(GetLastError()) +
                                 ").");
    const Handle process(info.hProcess);
    const Handle thread(info.hThread);
    if (!options.ownConsole)
        AssignProcessToJobObject(job.get(), process.get());
    ResumeThread(thread.get());

    input.read.reset();
    output.write.reset();
    error.write.reset();

    const Handle stopEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    const std::stop_callback onStop(stop, [&] { SetEvent(stopEvent.get()); });

    ProcessResult result;
    DWORD waited = WAIT_FAILED;
    {
        std::jthread writer, outputReader, errorReader;
        if (!options.ownConsole) {
            writer = std::jthread([&] { writeAll(std::move(input.write), options.input); });
            outputReader = std::jthread([&] { readAll(output.read.get(), result.output, options, false); });
            errorReader = std::jthread([&] { readAll(error.read.get(), result.error, options, true); });
        }
        const HANDLE events[] = {process.get(), stopEvent.get()};
        waited = WaitForMultipleObjects(2, events, FALSE,
                                        options.timeout.count() > 0 ? static_cast<DWORD>(options.timeout.count())
                                                                    : INFINITE);
        // Also ends leftover child programs, which would keep the pipes open.
        TerminateJobObject(job.get(), 1);
        if (waited != WAIT_OBJECT_0) {
            TerminateProcess(process.get(), 1);
            WaitForSingleObject(process.get(), 5000);
        }
    }
    if (waited == WAIT_OBJECT_0 + 1)
        throw Cancelled();
    if (waited == WAIT_TIMEOUT)
        throw std::runtime_error("The program took too long to answer.");
    if (waited != WAIT_OBJECT_0)
        throw std::runtime_error("Windows could not wait for the program.");
    GetExitCodeProcess(process.get(), &result.exitCode);
    return result;
}

} // namespace core
