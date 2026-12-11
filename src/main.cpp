#include "core/AgentLog.h"
#include "core/Antigravity.h"
#include "core/ClaudeCode.h"
#include "ui/MainFrame.h"

#include <wx/stdpaths.h>
#include <wx/wx.h>

class DashboardApp : public wxApp
{
public:
    bool OnInit() override
    {
        if (!wxApp::OnInit())
            return false;
        SetAppName("AI Assistant Dashboard");
        SetAppearance(Appearance::Dark);

        m_claude.setLog(&m_log);
        m_antigravity.setLog(&m_log);
        const std::filesystem::path config =
            std::filesystem::path(wxStandardPaths::Get().GetUserConfigDir().ToStdWstring()) / "AI Assistant Dashboard";
        auto *frame =
            new MainFrame(config / "session.txt", {&m_claude, &m_antigravity}, config / "settings.json", m_log);
        frame->Show();
        frame->RestoreSession();
        return true;
    }

private:
    // Declared first, so that it outlives the agents that write to it.
    core::AgentLog m_log;
    // The providers the user can choose from; only the chosen one is used.
    core::ClaudeCode m_claude;
    core::Antigravity m_antigravity;
};

wxIMPLEMENT_APP(DashboardApp);
