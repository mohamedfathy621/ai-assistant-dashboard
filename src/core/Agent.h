#pragma once

#include <filesystem>
#include <stdexcept>
#include <stop_token>
#include <string>

namespace core {

enum class AgentState {
    NotInstalled,
    SignedOut,
    Ready,
    Problem, // installed, but not working; see AgentStatus::detail
};

struct AgentStatus {
    AgentState state = AgentState::NotInstalled;
    std::string detail;
};

struct AgentRequest {
    std::string prompt;
    std::string schema;       // JSON Schema that the reply must follow
    std::string conversation; // from an earlier reply to continue it, or empty
    std::filesystem::path folder;
    // Lets the agent read files in the folder. It can never change files or run
    // commands. Must stay the same for the whole conversation.
    bool allowReading = false;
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
class Agent {
public:
    virtual ~Agent() = default;

    virtual std::string name() const = 0;
    // What installing and signing in do, shown before the user agrees.
    virtual std::string installNotice() const = 0;
    virtual std::string signInNotice() const = 0;

    virtual AgentStatus status(std::stop_token stop) = 0;
    virtual void install(std::stop_token stop) = 0;
    virtual void signIn(std::stop_token stop) = 0;
    virtual AgentReply ask(const AgentRequest &request, std::stop_token stop) = 0;
};

} // namespace core
