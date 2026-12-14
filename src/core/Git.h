#pragma once

#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// Git failed; the message says why, in words the user understands.
struct GitError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Version control for a project folder, through the git program the user has
// installed. Everything is limited to the folder, even when it is part of a
// larger repository. Nothing is ever pushed, and history is never rewritten.
//
// All functions except find() and installed() run git: call them from a worker
// thread. They throw Cancelled when stopped and GitError when git fails.
class Git {
public:
    explicit Git(std::filesystem::path folder, std::filesystem::path program = find());

    // git.exe on PATH or where its installer puts it; empty if there is none.
    static std::filesystem::path find();
    bool installed() const { return !m_program.empty(); }

    bool isRepository(std::stop_token stop) const;
    void init(std::stop_token stop) const;
    // Clones the latest commit of a repository, a URL or a folder, into a new
    // folder, without its submodules. Never asks for a password.
    void clone(const std::string &source, const std::filesystem::path &into, std::stop_token stop) const;
    // Changes not yet committed, one line each as "git status" shows them.
    std::vector<std::string> changes(std::stop_token stop) const;
    // The latest commit's id, or empty before the first commit.
    std::string head(std::stop_token stop) const;
    // How many commits were made after the one given; all of them for empty.
    int commitsSince(const std::string &commit, std::stop_token stop) const;
    // Commits every change in the folder. Returns the new commit's id, or empty
    // if there was nothing to commit.
    std::string commitAll(const std::string &message, std::stop_token stop) const;
    // Commits only these files, given relative to the folder, leaving other
    // changes as they are. Returns the new commit's id, or empty if they had
    // no changes.
    std::string commitFiles(const std::vector<std::string> &files, const std::string &message,
                            std::stop_token stop) const;

    enum class TagResult {
        Tagged,
        AlreadyThere, // the tag was already on the latest commit
        Elsewhere,    // a tag of that name is on another commit; it is not moved
        NoCommits,
    };
    // Tags the latest commit.
    TagResult tag(const std::string &name, std::stop_token stop) const;

    // What to tell the user about git's error output.
    static std::string problemText(const std::string &error);

private:
    struct Output {
        unsigned long exitCode = 0;
        std::string text;
    };
    // Throws GitError if git does not exit with 0, unless asked not to.
    Output run(const std::vector<std::wstring> &arguments, std::stop_token stop, bool mustSucceed = true,
               const std::string &input = {}, std::chrono::milliseconds timeout = std::chrono::minutes(2)) const;

    std::filesystem::path m_folder;
    std::filesystem::path m_program;
};

} // namespace core
