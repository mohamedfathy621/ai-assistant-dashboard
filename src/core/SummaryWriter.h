#pragma once

#include "core/Agent.h"
#include "core/Project.h"

#include <stop_token>
#include <string>

namespace core {

// Asks an agent to write the summary in a full stack part's AGENTS.md: what
// the other part needs to know about this one. The agent reads this part's
// files only, and cannot change them or run commands. Works with any agent.
// Saving the summary is left to the caller, after the user has reviewed it.
class SummaryWriter {
public:
    // part: a part of a full stack project. model: a model id, or empty for
    // the agent's own default.
    SummaryWriter(Agent &agent, Project part, std::string model = {});

    // request: what the user wants in it, or empty. Returns the summary, in
    // Markdown, without headings above level 3. Throws AgentError if the agent
    // wrote none, and std::runtime_error if the project is not a part.
    std::string write(const std::string &request, std::stop_token stop);

private:
    Agent &m_agent;
    Project m_part;
    std::string m_model;
};

} // namespace core
