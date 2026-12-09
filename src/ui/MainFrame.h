#pragma once

#include <wx/aui/auibook.h>
#include <wx/frame.h>
#include <wx/panel.h>

#include <filesystem>
#include <vector>

class ProjectPage;

class MainFrame : public wxFrame
{
public:
    // The open folders are remembered in sessionFile.
    explicit MainFrame(std::filesystem::path sessionFile);

    void RestoreSession();
    // Opens one tab per folder. A folder that is already open is selected instead.
    void OpenFolders(const std::vector<std::filesystem::path> &folders);

    wxAuiNotebook *GetTabs() const { return m_tabs; }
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
    wxPanel *m_welcome = nullptr;
    wxAuiNotebook *m_tabs = nullptr;
};
