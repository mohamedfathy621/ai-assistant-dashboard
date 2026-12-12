#pragma once

#include "core/Agent.h"
#include "core/CommandLineAgent.h"

namespace core {

// Claude Code, through its official command-line program. Users install it and
// sign in with their own plan in its own window: this app never sees, stores or
// passes on login details.
class ClaudeCode : public Agent {
public:
    using Setup = cli::Setup;

    ClaudeCode(); // the real program and its official installer
    explicit ClaudeCode(Setup setup);

    std::string id() const override { return "claude-code"; }
    std::string name() const override { return "Claude Code"; }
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
