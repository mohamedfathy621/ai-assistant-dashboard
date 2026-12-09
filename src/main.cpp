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

        const std::filesystem::path config = wxStandardPaths::Get().GetUserConfigDir().ToStdWstring();
        auto *frame = new MainFrame(config / "AI Assistant Dashboard" / "session.txt", m_agent);
        frame->Show();
        frame->RestoreSession();
        return true;
    }

private:
    core::ClaudeCode m_agent; // the only place that chooses a provider
};

wxIMPLEMENT_APP(DashboardApp);
