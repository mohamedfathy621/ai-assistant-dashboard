#pragma once

#include "core/Settings.h"
#include "ui/WorkDialog.h"

#include <wx/aui/auibook.h>
#include <wx/frame.h>
#include <wx/panel.h>

#include <filesystem>
#include <functional>
#include <vector>

namespace core {
class Agent;
class AgentLog;
}
class AgentBar;
class LogPanel;
class PlansPanel;
class ProjectPage;
class wxButton;
class wxSplitterWindow;
class wxToggleButton;

// While an agent works, only the agent log stays usable, with a way to stop it.
class MainFrame : public wxFrame, public WorkObserver
{
public:
    // The open folders are remembered in sessionFile, and the other choices in
    // settingsFile. agents must not be empty. The log must outlive the window.
    MainFrame(std::filesystem::path sessionFile, std::vector<core::Agent *> agents,
              std::filesystem::path settingsFile, core::AgentLog &log);
    ~MainFrame() override;

    void RestoreSession();
    // Opens one tab per folder. A folder that is already open is selected instead.
    // The root of a full stack project opens with a tab for each of its parts.
    void OpenFolders(const std::vector<std::filesystem::path> &folders);

    wxAuiNotebook *GetTabs() const { return m_tabs; }
    AgentBar *GetAgentBar() const { return m_agentBar; }
    LogPanel *GetLogPanel() const { return m_logPanel; }
    bool IsLogShown() const;
    // Shows or hides the agent log on the left, and remembers that.
    void ShowLog(bool show);
    PlansPanel *GetPlansPanel() const { return m_plansPanel; }
    bool ArePlansShown() const;
    // Shows or hides the current project's plans on the right, and remembers that.
    void ShowPlans(bool show);
    ProjectPage *GetPage(std::size_t index) const;
    ProjectPage *GetCurrentPage() const;

    void WorkStarted(std::function<void()> stop) override;
    void WorkEnded() override;

private:
    // Enables everything but the agent log, which stays usable.
    void EnableAllButLog(bool enable);
    void CreateMenus();
    // Returns the folders that do not exist.
    std::vector<std::filesystem::path> AddTabs(const std::vector<std::filesystem::path> &folders);
    void ReportMissing(const std::vector<std::filesystem::path> &missing);
    void ChooseFolders();
    // Asks for a title and creates a new full stack project, then opens it.
    void NewFullStack();
    void CloseCurrentTab();
    void OnTabClosed();
    void OnCloseWindow(wxCloseEvent &event);
    // Shows either the tabs or, when nothing is open, the welcome screen.
    void UpdateView();
    void SaveSession();

    std::filesystem::path m_sessionFile;
    core::SettingsFile m_settings;
    wxButton *m_openButton = nullptr;
    wxButton *m_newFullStackButton = nullptr;
    wxToggleButton *m_logButton = nullptr;
    wxToggleButton *m_plansButton = nullptr;
    std::function<void()> m_stopWork; // set while an agent works
    bool m_closeAfterWork = false;
    wxSplitterWindow *m_split = nullptr;
    LogPanel *m_logPanel = nullptr;
    wxPanel *m_main = nullptr;
    wxSplitterWindow *m_plansSplit = nullptr; // the projects, and the plans on the right
    wxPanel *m_projects = nullptr;
    PlansPanel *m_plansPanel = nullptr;
    wxPanel *m_welcome = nullptr;
    wxAuiNotebook *m_tabs = nullptr;
    AgentBar *m_agentBar = nullptr;
};
