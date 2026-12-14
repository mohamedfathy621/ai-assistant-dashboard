#include "core/Git.h"

#include "core/CommandLineAgent.h"
#include "core/Process.h"

#include <chrono>
#include <sstream>

namespace fs = std::filesystem;

namespace core {
namespace {

std::wstring wide(const std::string &text)
{
    const std::u8string utf8(text.begin(), text.end());
    return fs::path(utf8).wstring();
}

std::string trimmed(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    return text;
}

bool mentions(const std::string &text, const char *part)
{
    return text.find(part) != std::string::npos;
}

} // namespace

Git::Git(fs::path folder, fs::path program) : m_folder(std::move(folder)), m_program(std::move(program)) {}

fs::path Git::find()
{
    const fs::path onPath = cli::findOnPath({"git.exe"});
    if (!onPath.empty())
        return onPath;
    for (const wchar_t *variable : {L"ProgramFiles", L"ProgramW6432", L"LOCALAPPDATA"}) {
        const fs::path base = cli::variable(variable);
        if (base.empty())
            continue;
        for (const fs::path &place : {base / "Git" / "cmd" / "git.exe", base / "Programs" / "Git" / "cmd" / "git.exe"})
            if (cli::isFile(place))
                return place;
    }
    return {};
}

std::string Git::problemText(const std::string &error)
{
    if (mentions(error, "Please tell me who you are") || mentions(error, "empty ident name") ||
        mentions(error, "unable to auto-detect email address"))
        return "Git does not know your name and email yet. Set them with \"git config --global user.name\" and "
               "\"git config --global user.email\" in a terminal, then try again.";
    if (mentions(error, "index.lock"))
        return "Git is busy with another command in this project, or one ended without finishing. If no other git "
               "program is running, delete .git\\index.lock and try again.";
    if (mentions(error, "dubious ownership"))
        return "Git does not trust this folder because another user owns it. It says how to allow it:\n" +
               trimmed(error);
    std::string text = trimmed(error);
    if (text.empty())
        return "Git failed without saying why.";
    return "Git failed: " + text;
}

Git::Output Git::run(const std::vector<std::wstring> &arguments, std::stop_token stop, bool mustSucceed,
                     const std::string &input, std::chrono::milliseconds timeout) const
{
    if (m_program.empty())
        throw GitError("Git is not installed. Install it from https://git-scm.com and try again.");
    ProcessOptions options;
    options.folder = m_folder;
    options.input = input;
    options.timeout = timeout;
    // Plain output: paths as they are, and no pager or prompts for passwords.
    std::vector<std::wstring> all = {L"-c", L"core.quotepath=false", L"--no-pager"};
    all.insert(all.end(), arguments.begin(), arguments.end());
    ProcessResult result;
    try {
        result = runProcess(m_program, all, options, stop);
    } catch (const Cancelled &) {
        throw;
    } catch (const std::exception &e) {
        throw GitError(std::string("Git could not be run: ") + e.what());
    }
    if (mustSucceed && result.exitCode != 0)
        throw GitError(problemText(result.error.empty() ? result.output : result.error));
    return {result.exitCode, result.output};
}

bool Git::isRepository(std::stop_token stop) const
{
    const Output output = run({L"rev-parse", L"--is-inside-work-tree"}, stop, false);
    return output.exitCode == 0 && trimmed(output.text) == "true";
}

void Git::init(std::stop_token stop) const
{
    run({L"init", L"--quiet"}, stop);
}

void Git::clone(const std::string &source, const std::filesystem::path &into, std::stop_token stop) const
{
    // A local folder is cloned as a URL, so that --depth applies to it too.
    std::wstring from = wide(source);
    std::error_code ec;
    const std::filesystem::path local(std::u8string(source.begin(), source.end()));
    if (!source.empty() && std::filesystem::is_directory(local, ec))
        from = L"file:///" + std::filesystem::absolute(local).generic_wstring();
    run({L"-c", L"credential.interactive=never", L"clone", L"--depth", L"1", L"--quiet", L"--", from,
         into.wstring()},
        stop, true, {}, std::chrono::minutes(10));
}

std::vector<std::string> Git::changes(std::stop_token stop) const
{
    const Output output = run({L"status", L"--porcelain", L"--untracked-files=all", L"--", L"."}, stop);
    std::vector<std::string> lines;
    std::istringstream stream(output.text);
    for (std::string line; std::getline(stream, line);) {
        line = trimmed(line);
        if (!line.empty())
            lines.push_back(line);
    }
    return lines;
}

std::string Git::head(std::stop_token stop) const
{
    const Output output = run({L"rev-parse", L"--verify", L"--quiet", L"HEAD"}, stop, false);
    return output.exitCode == 0 ? trimmed(output.text) : std::string();
}

int Git::commitsSince(const std::string &commit, std::stop_token stop) const
{
    if (head(stop).empty())
        return 0;
    const Output output =
        run({L"rev-list", L"--count", commit.empty() ? std::wstring(L"HEAD") : wide(commit) + L"..HEAD"}, stop);
    try {
        return std::stoi(trimmed(output.text));
    } catch (const std::exception &) {
        return 0;
    }
}

std::string Git::commitAll(const std::string &message, std::stop_token stop) const
{
    run({L"add", L"--all", L"--", L"."}, stop);
    // Exits with 1 when something is staged.
    if (run({L"diff", L"--cached", L"--quiet", L"--", L"."}, stop, false).exitCode == 0)
        return {};
    // The message goes in on standard input, so any language survives. Only
    // this folder is committed, even if other changes were staged elsewhere.
    run({L"commit", L"--quiet", L"--file=-", L"--", L"."}, stop, true, message);
    return head(stop);
}

std::string Git::commitFiles(const std::vector<std::string> &files, const std::string &message,
                             std::stop_token stop) const
{
    std::vector<std::wstring> paths;
    for (const std::string &file : files)
        paths.push_back(wide(file));
    const auto with = [&](std::vector<std::wstring> arguments) {
        arguments.push_back(L"--");
        arguments.insert(arguments.end(), paths.begin(), paths.end());
        return arguments;
    };
    run(with({L"add", L"--all"}), stop);
    if (run(with({L"diff", L"--cached", L"--quiet"}), stop, false).exitCode == 0)
        return {};
    run(with({L"commit", L"--quiet", L"--file=-"}), stop, true, message);
    return head(stop);
}

Git::TagResult Git::tag(const std::string &name, std::stop_token stop) const
{
    const std::string latest = head(stop);
    if (latest.empty())
        return TagResult::NoCommits;
    const Output existing = run({L"rev-parse", L"--verify", L"--quiet", wide("refs/tags/" + name + "^{commit}")}, stop,
                                false);
    if (existing.exitCode == 0)
        return trimmed(existing.text) == latest ? TagResult::AlreadyThere : TagResult::Elsewhere;
    run({L"tag", wide(name)}, stop);
    return TagResult::Tagged;
}

} // namespace core
