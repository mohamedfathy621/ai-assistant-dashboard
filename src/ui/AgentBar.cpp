#include "ui/AgentBar.h"

#include "core/Process.h"
#include "core/TextFile.h"
#include "ui/WorkDialog.h"

#include <wx/choice.h>
#include <wx/wx.h>

#include <stdexcept>

using core::AgentState;

AgentBar::AgentBar(wxWindow *parent, std::vector<core::Agent *> agents, std::filesystem::path choiceFile)
    : wxPanel(parent), m_agents(std::move(agents)), m_choiceFile(std::move(choiceFile))
{
    // The agent chosen last time; the first one if none was, or it is gone.
    try {
        std::string saved = core::readTextFile(m_choiceFile);
        saved.erase(saved.find_last_not_of(" \n") + 1);
        for (std::size_t i = 0; i < m_agents.size(); ++i) {
            if (saved == m_agents[i]->id())
                m_current = i;
        }
    } catch (const std::runtime_error &) {
    }

    auto *title = new wxStaticText(this, wxID_ANY, "Agent:");
    m_choice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0, nullptr, 0, wxDefaultValidator,
                            "agent-choice");
    for (const core::Agent *agent : m_agents)
        m_choice->Append(wxString::FromUTF8(agent->name()));
    m_choice->SetSelection(static_cast<int>(m_current));
    m_choice->SetToolTip("The agent to use. Only one is used at a time.");
    m_label = new wxStaticText(this, wxID_ANY, "");
    m_button = new wxButton(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                            "agent-action");
    m_button->Hide();

    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->AddStretchSpacer();
    sizer->Add(title, wxSizerFlags().CenterVertical());
    sizer->Add(m_choice, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(6)));
    sizer->Add(m_label, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(10)));
    sizer->Add(m_button, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(8)));
    SetSizer(sizer);

    m_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent &event) { SelectAgent(event.GetSelection()); });
    m_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (m_status.state == AgentState::Ready)
            SignOut();
        else
            EnsureReady();
    });
}

void AgentBar::SelectAgent(std::size_t index)
{
    if (index >= m_agents.size() || index == m_current)
        return;
    // End a check of the previous agent; its result no longer matters.
    m_thread = {};
    ++m_generation;
    m_checking = false;

    m_current = index;
    m_choice->SetSelection(static_cast<int>(index));
    m_status = {};
    m_checked = {};
    m_label->SetLabel("");
    m_button->Hide();
    Layout();
    try {
        core::writeTextFile(m_choiceFile, GetAgent().id() + "\n");
    } catch (const std::runtime_error &) {
        // Only the choice for next time is lost.
    }
    CheckAgent();
}

void AgentBar::CheckAgent()
{
    const auto now = std::chrono::steady_clock::now();
    const auto pause = m_status.state == AgentState::Ready ? std::chrono::seconds(60) : std::chrono::seconds(2);
    if (m_checking || (m_checked.time_since_epoch().count() != 0 && now - m_checked < pause))
        return;

    m_checking = true;
    const unsigned generation = m_generation;
    core::Agent &agent = GetAgent();
    m_thread = std::jthread([this, &agent, generation](std::stop_token stop) {
        core::AgentStatus status;
        try {
            status = agent.status(stop);
        } catch (const core::Cancelled &) {
            return; // the window is closing, or another agent was chosen
        } catch (const std::exception &error) {
            status = {AgentState::Problem, error.what()};
        }
        CallAfter([this, status, generation] {
            if (generation != m_generation)
                return;
            m_checking = false;
            SetStatus(status);
        });
    });
}

bool AgentBar::EnsureReady()
{
    const wxString name = wxString::FromUTF8(GetAgent().name());
    while (true) {
        core::AgentStatus status;
        try {
            if (!RunWithProgress(this, name, "Checking " + name + "...",
                                 [&](std::stop_token stop) { status = GetAgent().status(stop); }))
                return false;
        } catch (const std::runtime_error &error) {
            status = {AgentState::Problem, error.what()};
        }
        SetStatus(status);

        switch (status.state) {
        case AgentState::Ready:
            return true;
        case AgentState::NotInstalled:
        case AgentState::Outdated:
            if (!Install(status.state == AgentState::Outdated))
                return false;
            break;
        case AgentState::SignedOut:
            if (!SignIn())
                return false;
            break;
        case AgentState::Problem:
            wxMessageDialog(this, name + " is installed but not working.\n\n" + wxString::FromUTF8(status.detail), name,
                            wxOK | wxICON_ERROR)
                .ShowModal();
            return false;
        }
    }
}

bool AgentBar::Install(bool update)
{
    const wxString name = wxString::FromUTF8(GetAgent().name());
    if (update)
        return RunStep("Update " + name,
                       name + " needs to be updated to work with this app. " + wxString::FromUTF8(m_status.detail) +
                           "\n\n" + wxString::FromUTF8(GetAgent().installNotice()),
                       "Update", "Downloading and installing the latest " + name + ". This can take a few minutes.",
                       &core::Agent::install);
    return RunStep("Install " + name,
                   name + " is not installed. It is only needed for agent features such as generating benchmarks.\n\n" +
                       wxString::FromUTF8(GetAgent().installNotice()),
                   "Install", "Downloading and installing " + name + ". This can take a few minutes.",
                   &core::Agent::install);
}

bool AgentBar::SignIn()
{
    const wxString name = wxString::FromUTF8(GetAgent().name());
    return RunStep("Sign in to " + name, wxString::FromUTF8(GetAgent().signInNotice()), "Sign In",
                   "Waiting for you to sign in, in the " + name + " window and your browser.", &core::Agent::signIn);
}

bool AgentBar::SignOut()
{
    const wxString name = wxString::FromUTF8(GetAgent().name());
    wxMessageDialog dialog(this,
                           "Sign out of " + name + " on this computer? You can sign in again at any time.\n\n"
                           "This also signs it out for any other program that uses it.",
                           "Sign out of " + name, wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    dialog.SetYesNoLabels("Sign Out", "Cancel");
    if (dialog.ShowModal() != wxID_YES)
        return false;

    bool done = false;
    try {
        done = RunWithProgress(this, "Sign out of " + name, "Signing out of " + name + "...",
                               [&](std::stop_token stop) { GetAgent().signOut(stop); });
    } catch (const std::runtime_error &error) {
        wxMessageDialog(this, wxString::FromUTF8(error.what()), "Sign out of " + name, wxOK | wxICON_ERROR).ShowModal();
    }
    // Whatever happened, show the state it is in now.
    m_checked = {};
    if (done)
        SetStatus({AgentState::SignedOut, ""});
    else
        CheckAgent();
    return done;
}

bool AgentBar::RunStep(const wxString &title, const wxString &question, const wxString &action,
                       const wxString &progress, void (core::Agent::*step)(std::stop_token))
{
    wxString text = question;
    wxString button = action;
    while (true) {
        wxMessageDialog dialog(this, text, title, wxYES_NO | wxICON_INFORMATION);
        dialog.SetYesNoLabels(button, "Not Now");
        if (dialog.ShowModal() != wxID_YES)
            return false;
        try {
            core::Agent &agent = GetAgent();
            return RunWithProgress(this, title, progress, [&](std::stop_token stop) { (agent.*step)(stop); });
        } catch (const std::runtime_error &error) {
            text = wxString::FromUTF8(error.what());
            button = "Try Again";
        }
    }
}

void AgentBar::SetStatus(const core::AgentStatus &status)
{
    m_status = status;
    m_checked = std::chrono::steady_clock::now();

    wxString state, action;
    switch (status.state) {
    case AgentState::Ready:
        state = "Ready";
        action = "Sign Out...";
        break;
    case AgentState::NotInstalled:
        state = "Not installed (optional)";
        action = "Install...";
        break;
    case AgentState::Outdated:
        state = "Needs an update";
        action = "Update...";
        break;
    case AgentState::SignedOut:
        state = "Not signed in";
        action = "Sign In...";
        break;
    case AgentState::Problem:
        state = "Not working";
        action = "Details...";
        break;
    }
    m_label->SetLabel(state);
    m_button->SetLabel(action);
    m_button->Show(!action.empty());
    Layout();
    GetParent()->Layout();
}
