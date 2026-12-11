#pragma once

#include "core/Agent.h"

#include <wx/panel.h>

#include <chrono>
#include <thread>
#include <vector>

namespace core {
class SettingsFile;
}
class wxButton;
class wxChoice;
class wxStaticText;

// Lets the user choose which agent to use and its model, shows whether it can be
// used, and sets it up or signs out if the user wants to. Only the chosen agent
// is checked or used. The rest of the app works without an agent.
class AgentBar : public wxPanel
{
public:
    // The choices are remembered in settings. agents must not be empty.
    AgentBar(wxWindow *parent, std::vector<core::Agent *> agents, core::SettingsFile &settings);

    core::Agent &GetAgent() const { return *m_agents[m_current]; }
    core::AgentState GetState() const { return m_status.state; }
    std::size_t GetChoice() const { return m_current; }
    // The chosen agent's model id, or "" for its default.
    std::string GetModel() const;

    // Switches to another agent and remembers the choice.
    void SelectAgent(std::size_t index);
    // Sets the chosen agent's model and remembers it; "" for its default.
    void SelectModel(const std::string &model);
    // Checks the agent in the background, unless that was done moments ago.
    void CheckAgent();
    // Offers to install, update or sign in to the agent if needed. Returns
    // whether it is ready to use.
    bool EnsureReady();
    // Asks first. Returns whether the agent was signed out.
    bool SignOut();
    // Called when another agent is chosen or the chosen one's state changes.
    void SetOnChange(std::function<void()> onChange) { m_onChange = std::move(onChange); }
    // Writes to the log, if there is one.
    void Report(core::LogKind kind, const std::string &text) const;

private:
    bool Install(bool update);
    bool SignIn();
    // Asks first, then runs the step. Returns false if it did not succeed.
    bool RunStep(const wxString &title, const wxString &question, const wxString &action, const wxString &progress,
                 void (core::Agent::*step)(std::stop_token));
    void SetStatus(const core::AgentStatus &status);
    // Gets the agent's models in the background, once it is ready.
    void FetchModels();
    void UpdateModelList();
    void OnModelChosen(int item);

    std::vector<core::Agent *> m_agents;
    std::function<void()> m_onChange;
    core::SettingsFile &m_settings;
    std::size_t m_current = 0;
    core::AgentStatus m_status;
    std::chrono::steady_clock::time_point m_checked{};
    bool m_checking = false;
    unsigned m_generation = 0; // checks for an earlier choice are ignored
    std::vector<std::vector<core::AgentModel>> m_models; // per agent
    std::vector<bool> m_modelsFetched;                   // per agent
    bool m_fetching = false;
    std::vector<std::string> m_listedModels; // the model ids in the list, after Default

    wxChoice *m_choice = nullptr;
    wxChoice *m_modelChoice = nullptr;
    wxStaticText *m_label = nullptr;
    wxButton *m_button = nullptr;
    // Last, so that they end before what they use.
    std::jthread m_thread;
    std::jthread m_modelThread;
};
