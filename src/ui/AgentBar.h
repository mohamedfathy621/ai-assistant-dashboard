#pragma once

#include "core/Agent.h"

#include <wx/panel.h>

#include <chrono>
#include <filesystem>
#include <thread>
#include <vector>

class wxButton;
class wxChoice;
class wxStaticText;

// Lets the user choose which agent to use, shows whether it can be used, and
// sets it up or signs out if the user wants to. Only the chosen agent is checked
// or used. The rest of the app works without an agent.
class AgentBar : public wxPanel
{
public:
    // The choice is remembered in choiceFile. agents must not be empty.
    AgentBar(wxWindow *parent, std::vector<core::Agent *> agents, std::filesystem::path choiceFile);

    core::Agent &GetAgent() const { return *m_agents[m_current]; }
    core::AgentState GetState() const { return m_status.state; }
    std::size_t GetChoice() const { return m_current; }

    // Switches to another agent and remembers the choice.
    void SelectAgent(std::size_t index);
    // Checks the agent in the background, unless that was done moments ago.
    void CheckAgent();
    // Offers to install, update or sign in to the agent if needed. Returns
    // whether it is ready to use.
    bool EnsureReady();
    // Asks first. Returns whether the agent was signed out.
    bool SignOut();

private:
    bool Install(bool update);
    bool SignIn();
    // Asks first, then runs the step. Returns false if it did not succeed.
    bool RunStep(const wxString &title, const wxString &question, const wxString &action, const wxString &progress,
                 void (core::Agent::*step)(std::stop_token));
    void SetStatus(const core::AgentStatus &status);

    std::vector<core::Agent *> m_agents;
    std::filesystem::path m_choiceFile;
    std::size_t m_current = 0;
    core::AgentStatus m_status;
    std::chrono::steady_clock::time_point m_checked{};
    bool m_checking = false;
    unsigned m_generation = 0; // checks for an earlier choice are ignored

    wxChoice *m_choice = nullptr;
    wxStaticText *m_label = nullptr;
    wxButton *m_button = nullptr;
    std::jthread m_thread; // last, so that it ends before what it uses
};
