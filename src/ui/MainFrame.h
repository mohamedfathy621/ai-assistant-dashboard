#pragma once

#include "core/Settings.h"

#include <wx/aui/auibook.h>
#include <wx/frame.h>
#include <wx/panel.h>

#include <filesystem>
#include <vector>

namespace core {
class Agent;
class AgentLog;
}
class AgentBar;
class LogPanel;
class ProjectPage;
class wxSplitterWindow;
class wxToggleButton;

class MainFrame : public wxFrame
{
public:
    // The open folders are remembered in sessionFile, and the other choices in
    // settingsFile. agents must not be empty. The log must outlive the window.
    MainFrame(std::filesystem::path sessionFile, std::vector<core::Agent *> agents,
              std::filesystem::path settingsFile, core::AgentLog &log);

    void RestoreSession();
    // Opens one tab per folder. A folder that is already open is selected instead.
    void OpenFolders(const std::vector<std::filesystem::path> &folders);

    wxAuiNotebook *GetTabs() const { return m_tabs; }
    AgentBar *GetAgentBar() const { return m_agentBar; }
    LogPanel *GetLogPanel() const { return m_logPanel; }
    bool IsLogShown() const;
    // Shows or hides the agent log on the left, and remembers that.
    void ShowLog(bool show);
    ProjectPage *GetPage(std::size_t index) const;
    ProjectPage *GetCurrentPage() const;

private:
    void CreateMenus();
    // Returns the folders that do not exist.
    std::vector<std::filesystem::path> AddTabs(const std::vector<std::filesystem::path> &folders);
    void ReportMissing(const std::vector<std::filesystem::path> &missing);
    void ChooseFolders();
    void CloseCurrentTab();
    void OnTabClosed();
    void OnCloseWindow(wxCloseEvent &event);
    // Shows either the tabs or, when nothing is open, the welcome screen.
    void UpdateView();
    void SaveSession();

    std::filesystem::path m_sessionFile;
    core::SettingsFile m_settings;
    wxToggleButton *m_logButton = nullptr;
    wxSplitterWindow *m_split = nullptr;
    LogPanel *m_logPanel = nullptr;
    wxPanel *m_main = nullptr;
    wxPanel *m_welcome = nullptr;
    wxAuiNotebook *m_tabs = nullptr;
    AgentBar *m_agentBar = nullptr;
};
