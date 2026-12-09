#include "ui/AgentBar.h"

#include "core/Process.h"
#include "ui/WorkDialog.h"

#include <wx/wx.h>

#include <stdexcept>

using core::AgentState;

AgentBar::AgentBar(wxWindow *parent, core::Agent &agent) : wxPanel(parent), m_agent(agent)
{
    m_label = new wxStaticText(this, wxID_ANY, "");
    m_button = new wxButton(this, wxID_ANY, "");
    m_button->Hide();
    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->AddStretchSpacer();
    sizer->Add(m_label, wxSizerFlags().CenterVertical());
    sizer->Add(m_button, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(8)));
    SetSizer(sizer);
    m_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EnsureReady(); });
}

void AgentBar::CheckAgent()
{
    const auto now = std::chrono::steady_clock::now();
    const auto pause = m_status.state == AgentState::Ready ? std::chrono::seconds(60) : std::chrono::seconds(2);
    if (m_checking || (m_checked.time_since_epoch().count() != 0 && now - m_checked < pause))
        return;

    m_checking = true;
    m_thread = std::jthread([this](std::stop_token stop) {
        core::AgentStatus status;
        try {
            status = m_agent.status(stop);
        } catch (const core::Cancelled &) {
            return; // the window is closing
        } catch (const std::exception &error) {
            status = {AgentState::Problem, error.what()};
        }
        CallAfter([this, status] {
            m_checking = false;
            SetStatus(status);
        });
    });
}

bool AgentBar::EnsureReady()
{
    const wxString name = wxString::FromUTF8(m_agent.name());
    while (true) {
        core::AgentStatus status;
        try {
            if (!RunWithProgress(this, name, "Checking " + name + "...",
                                 [&](std::stop_token stop) { status = m_agent.status(stop); }))
                return false;
        } catch (const std::runtime_error &error) {
            status = {AgentState::Problem, error.what()};
        }
        SetStatus(status);

        switch (status.state) {
        case AgentState::Ready:
            return true;
        case AgentState::NotInstalled:
            if (!Install())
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

bool AgentBar::Install()
{
    const wxString name = wxString::FromUTF8(m_agent.name());
    return RunStep("Install " + name,
                   name + " is not installed. It is only needed for agent features such as generating benchmarks.\n\n" +
                       wxString::FromUTF8(m_agent.installNotice()),
                   "Install", "Downloading and installing " + name + ". This can take a few minutes.",
                   &core::Agent::install);
}

bool AgentBar::SignIn()
{
    const wxString name = wxString::FromUTF8(m_agent.name());
    return RunStep("Sign in to " + name, wxString::FromUTF8(m_agent.signInNotice()), "Sign In",
                   "Waiting for you to sign in, in the " + name + " window and your browser.", &core::Agent::signIn);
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
            return RunWithProgress(this, title, progress, [&](std::stop_token stop) { (m_agent.*step)(stop); });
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
        break;
    case AgentState::NotInstalled:
        state = "Not installed (optional)";
        action = "Install...";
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
    m_label->SetLabel(wxString::FromUTF8(m_agent.name()) + ": " + state);
    m_button->SetLabel(action);
    m_button->Show(!action.empty());
    Layout();
}
