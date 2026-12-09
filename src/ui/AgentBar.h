#pragma once

#include "core/Agent.h"

#include <wx/panel.h>

#include <chrono>
#include <thread>

class wxButton;
class wxStaticText;

// Shows whether the agent can be used, and sets it up if the user wants to. The
// rest of the app works without an agent.
class AgentBar : public wxPanel
{
public:
    AgentBar(wxWindow *parent, core::Agent &agent);

    core::Agent &GetAgent() const { return m_agent; }
    core::AgentState GetState() const { return m_status.state; }

    // Checks the agent in the background, unless that was done moments ago.
    void CheckAgent();
    // Offers to install the agent and sign in if needed. Returns whether it is
    // ready to use.
    bool EnsureReady();

private:
    bool Install();
    bool SignIn();
    // Asks first, then runs the step. Returns false if it did not succeed.
    bool RunStep(const wxString &title, const wxString &question, const wxString &action, const wxString &progress,
                 void (core::Agent::*step)(std::stop_token));
    void SetStatus(const core::AgentStatus &status);

    core::Agent &m_agent;
    core::AgentStatus m_status;
    std::chrono::steady_clock::time_point m_checked{};
    bool m_checking = false;

    wxStaticText *m_label = nullptr;
    wxButton *m_button = nullptr;
    std::jthread m_thread; // last, so that it ends before what it uses
};
