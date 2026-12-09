#pragma once

#include "core/Agent.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace core {

// Claude Code, through its official command-line program. Users install it and
// sign in with their own plan in its own window: this app never sees, stores or
// passes on login details.
class ClaudeCode : public Agent {
public:
    struct Setup {
        // Returns the path of claude.exe, or an empty path.
        std::function<std::filesystem::path()> find;
        std::filesystem::path installer;
        std::vector<std::wstring> installerArguments;
    };

    ClaudeCode(); // the real program and its official installer
    explicit ClaudeCode(Setup setup);

    std::string name() const override { return "Claude Code"; }
    std::string installNotice() const override;
    std::string signInNotice() const override;

    AgentStatus status(std::stop_token stop) override;
    void install(std::stop_token stop) override;
    void signIn(std::stop_token stop) override;
    AgentReply ask(const AgentRequest &request, std::stop_token stop) override;

private:
    std::filesystem::path requireProgram() const;

    Setup m_setup;
};

} // namespace core
