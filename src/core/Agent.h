#pragma once

#include "core/AgentLog.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

enum class AgentState {
    NotInstalled,
    Outdated, // installed, but too old to be used; install() updates it
    SignedOut,
    Ready,
    Problem, // installed, but not working; see AgentStatus::detail
};

struct AgentStatus {
    AgentState state = AgentState::NotInstalled;
    std::string detail;
};

struct AgentModel {
    std::string id;   // what the agent is given
    std::string name; // what the user sees
};

// One limit of the user's plan, such as the 5-hour session or the week.
struct UsageLimit {
    std::string name; // what the user sees
    double used = 0;  // the share of the limit used, from 0 to 1
    std::optional<std::chrono::system_clock::time_point> resetsAt;
};

struct AgentRequest {
    std::string prompt;
    std::string schema;       // JSON Schema that the reply must follow
    std::string conversation; // from an earlier reply to continue it, or empty
    std::filesystem::path folder;
    // Lets the agent read files in the folder. It can never run commands. Must
    // stay the same for the whole conversation.
    bool allowReading = false;
    std::string model; // a model id, or empty for the agent's own default
    // Lets the agent change files and run commands as well, to implement a
    // plan. Commands run with the user's own permissions, so they are not kept
    // inside the folder. Pushing is refused. Implies allowReading.
    bool allowWorking = false;
    // Ends the work with an error if it takes longer; 0 for no limit.
    std::chrono::milliseconds timeLimit{0};
};

struct AgentReply {
    std::string json;
    std::string conversation;
};

// Something went wrong that the user should be told about, in UTF-8.
struct AgentError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// An AI agent. The app works without one, and only knows agents through this
// interface, so another provider is added by writing another implementation.
//
// All functions except the descriptions may take long: call them from a worker
// thread. They throw Cancelled when stopped and std::runtime_error on failure.
// While they work, they report what happens to the log, if there is one.
class Agent {
public:
    virtual ~Agent() = default;

    // Never changes: it is saved to remember the user's choice.
    virtual std::string id() const = 0;
    virtual std::string name() const = 0;
    // What installing and signing in do, shown before the user agrees.
    virtual std::string installNotice() const = 0;
    virtual std::string signInNotice() const = 0;
    // What allowing it to read the project's files means.
    virtual std::string readingNotice() const = 0;
    // What letting it implement a plan means: changing files, running commands.
    virtual std::string workingNotice() const = 0;

    virtual AgentStatus status(std::stop_token stop) = 0;
    // Installs the agent, or updates it if it is outdated.
    virtual void install(std::stop_token stop) = 0;
    virtual void signIn(std::stop_token stop) = 0;
    virtual void signOut(std::stop_token stop) = 0;
    // The models the user can choose from, besides the agent's own default.
    virtual std::vector<AgentModel> models(std::stop_token stop) = 0;
    // How much of the plan's limits is used, most important first. Checking
    // uses none of the plan, and writes nothing to the log.
    virtual std::vector<UsageLimit> usage(std::stop_token stop) = 0;
    virtual AgentReply ask(const AgentRequest &request, std::stop_token stop) = 0;

    // The log outlives the agent's work; nullptr for none.
    void setLog(AgentLog *log) { m_log = log; }
    AgentLog *log() const { return m_log; }

protected:
    void report(LogKind kind, std::string text) const
    {
        if (m_log)
            m_log->write(kind, std::move(text));
    }

private:
    AgentLog *m_log = nullptr;
};

} // namespace core
