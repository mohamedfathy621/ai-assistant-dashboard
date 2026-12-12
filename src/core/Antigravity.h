#pragma once

#include "core/Agent.h"
#include "core/CommandLineAgent.h"

namespace core {

// Google Antigravity, through its official command-line program (agy). Users
// install it and sign in with their own Google account in its own window: this
// app never sees, stores or passes on login details.
//
// Antigravity has no switch that keeps it from changing files, as Claude Code
// has. Without permission to read, it runs in an empty folder and is refused
// even reading. With permission, it works in the project folder, every request
// to change a file is refused because nobody can approve it, and the prompt
// tells it not to try. It can never run commands or use MCP servers.
class Antigravity : public Agent {
public:
    using Setup = cli::Setup;

    Antigravity(); // the real program and its official installer
    explicit Antigravity(Setup setup);

    std::string id() const override { return "antigravity"; }
    std::string name() const override { return "Google Antigravity"; }
    std::string installNotice() const override;
    std::string signInNotice() const override;
    std::string readingNotice() const override;
    std::string workingNotice() const override;

    AgentStatus status(std::stop_token stop) override;
    void install(std::stop_token stop) override;
    void signIn(std::stop_token stop) override;
    void signOut(std::stop_token stop) override;
    std::vector<AgentModel> models(std::stop_token stop) override;
    std::vector<UsageLimit> usage(std::stop_token stop) override;
    AgentReply ask(const AgentRequest &request, std::stop_token stop) override;

private:
    std::filesystem::path requireProgram() const;

    Setup m_setup;
};

} // namespace core
