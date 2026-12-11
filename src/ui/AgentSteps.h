#pragma once

#include "core/Agent.h"
#include "core/BenchmarkGenerator.h"

#include <wx/string.h>

#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

class AgentBar;
class wxWindow;

// What the windows in which an agent works for the user have in common.

// Tells the user what the agent will do and receive, and asks whether it may
// read the project's files. allowReading holds the user's last choice. Returns
// false if the user cancels.
bool AskToStart(wxWindow *parent, const core::Agent &agent, const wxString &title, const wxString &text,
                const wxString &button, bool &allowReading);

// Asks the agent's questions one at a time. Returns nothing if the user cancels.
std::optional<std::vector<core::Answer>> AskAnswers(wxWindow *parent, const wxString &agent,
                                                    const std::vector<std::string> &questions);

// Runs the agent's work behind a progress window that can cancel it. Failures
// are logged, and the user can try again. Returns false if the work was
// cancelled or the user gave up.
bool RunAgentWork(wxWindow *parent, AgentBar &agentBar, const wxString &title, const wxString &message,
                  const std::function<void(std::stop_token)> &work);
