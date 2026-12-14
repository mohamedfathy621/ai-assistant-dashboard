#include "ui/MainFrame.h"

#include "core/FullStack.h"
#include "core/Session.h"
#include "ui/AgentBar.h"
#include "ui/InstructionsEditor.h"
#include "ui/FullStackBar.h"
#include "ui/LogPanel.h"
#include "ui/NewFullStack.h"
#include "ui/PlansPanel.h"
#include "ui/UsagePanel.h"
#include "ui/ProjectPage.h"

#include <wx/aui/tabart.h>
#include <wx/dirdlg.h>
#include <wx/splitter.h>
#include <wx/stdpaths.h>
#include <wx/tglbtn.h>
#include <wx/wupdlock.h>
#include <wx/wx.h>

#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace {
enum { ID_CLOSE_TAB = wxID_HIGHEST + 1, ID_LOAD_FILE, ID_SHOW_LOG, ID_SHOW_PLANS, ID_NEW_FULL_STACK };
}

MainFrame::MainFrame(fs::path sessionFile, std::vector<core::Agent *> agents, fs::path settingsFile,
                     core::AgentLog &log)
    : wxFrame(nullptr, wxID_ANY, "AI Assistant Dashboard"), m_sessionFile(std::move(sessionFile)),
      m_settings(std::move(settingsFile))
{
    CreateMenus();
    CreateStatusBar();

    auto *content = new wxPanel(this);

    auto *toolbar = new wxPanel(content);
    m_openButton = new wxButton(toolbar, wxID_OPEN, "Open Folders...");
    m_newFullStackButton = new wxButton(toolbar, ID_NEW_FULL_STACK, "New Full Stack Project...", wxDefaultPosition,
                                        wxDefaultSize, 0, wxDefaultValidator, "new-full-stack-button");
    m_newFullStackButton->SetToolTip("Create a new project with a frontend and a backend (Ctrl+Shift+N)");
    m_logButton = new wxToggleButton(toolbar, wxID_ANY, "Agent Log", wxDefaultPosition, wxDefaultSize, 0,
                                     wxDefaultValidator, "log-toggle");
    m_logButton->SetToolTip("Show or hide what the agents do while they work (Ctrl+Shift+L)");
    m_plansButton = new wxToggleButton(toolbar, wxID_ANY, "Plans", wxDefaultPosition, wxDefaultSize, 0,
                                       wxDefaultValidator, "plans-toggle");
    m_plansButton->SetToolTip("Show or hide the plans saved for this project (Ctrl+Shift+P)");
    auto *toolbarSizer = new wxBoxSizer(wxHORIZONTAL);
    toolbarSizer->Add(m_openButton, wxSizerFlags().Border(wxALL, FromDIP(8)));
    toolbarSizer->Add(m_newFullStackButton, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(8)));
    toolbarSizer->Add(m_logButton, wxSizerFlags().CenterVertical());
    toolbarSizer->Add(m_plansButton, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(8)));
    m_agentBar = new AgentBar(toolbar, std::move(agents), m_settings);
    toolbarSizer->Add(m_agentBar, wxSizerFlags(1).Expand().Border(wxRIGHT, FromDIP(8)));
    toolbar->SetSizer(toolbarSizer);

    // The log on the left, the projects on the right.
    m_split = new wxSplitterWindow(content, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                   wxSP_LIVE_UPDATE | wxSP_NOBORDER | wxSP_3DSASH);
    m_split->SetMinimumPaneSize(FromDIP(160));
    m_split->SetSashGravity(0); // the log keeps its width when the window grows
    m_logPanel = new LogPanel(m_split, log, [this] { ShowLog(false); });
    // The usage shown is always that of the chosen agent.
    const auto showUsageOf = [this] {
        m_logPanel->GetUsagePanel()->SetAgent(&m_agentBar->GetAgent(),
                                              m_agentBar->GetState() == core::AgentState::Ready);
    };
    m_agentBar->SetOnChange(showUsageOf);
    showUsageOf();
    m_main = new wxPanel(m_split);
    // The projects, and the plans on the right.
    m_plansSplit = new wxSplitterWindow(m_main, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxSP_LIVE_UPDATE | wxSP_NOBORDER | wxSP_3DSASH);
    m_plansSplit->SetMinimumPaneSize(FromDIP(160));
    m_plansSplit->SetSashGravity(1); // the plans keep their width when the window grows
    m_projects = new wxPanel(m_plansSplit);
    m_plansPanel = new PlansPanel(m_plansSplit, [this] { ShowPlans(false); });

    m_welcome = new wxPanel(m_projects);
    auto *title = new wxStaticText(m_welcome, wxID_ANY, "No folders open");
    title->SetFont(title->GetFont().Scaled(1.6f).Bold());
    auto *hint = new wxStaticText(m_welcome, wxID_ANY,
                                  "Press Open Folders to begin. You can select several folders at once.\n"
                                  "To start a project with a frontend and a backend, press New Full Stack Project.",
                                  wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
    auto *welcomeSizer = new wxBoxSizer(wxVERTICAL);
    welcomeSizer->AddStretchSpacer();
    welcomeSizer->Add(title, wxSizerFlags().Center().Border(wxALL, FromDIP(6)));
    welcomeSizer->Add(hint, wxSizerFlags().Center().Border(wxALL, FromDIP(6)));
    welcomeSizer->AddStretchSpacer();
    m_welcome->SetSizer(welcomeSizer);

    m_tabs = new wxAuiNotebook(m_projects, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                               wxAUI_NB_TOP | wxAUI_NB_TAB_MOVE | wxAUI_NB_SCROLL_BUTTONS |
                                   wxAUI_NB_WINDOWLIST_BUTTON | wxAUI_NB_CLOSE_ON_ALL_TABS |
                                   wxAUI_NB_MIDDLE_CLICK_CLOSE | wxBORDER_NONE);
    m_tabs->SetArtProvider(new wxAuiFlatTabArt);

    auto *mainSizer = new wxBoxSizer(wxVERTICAL);
    mainSizer->Add(m_welcome, wxSizerFlags(1).Expand());
    mainSizer->Add(m_tabs, wxSizerFlags(1).Expand());
    m_projects->SetSizer(mainSizer);
    auto *plansSizer = new wxBoxSizer(wxVERTICAL);
    plansSizer->Add(m_plansSplit, wxSizerFlags(1).Expand());
    m_main->SetSizer(plansSizer);

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(toolbar, wxSizerFlags().Expand());
    sizer->Add(m_split, wxSizerFlags(1).Expand());
    content->SetSizer(sizer);

    Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { ChooseFolders(); }, wxID_OPEN);
    Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { NewFullStack(); }, ID_NEW_FULL_STACK);
    m_logButton->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent &event) { ShowLog(event.IsChecked()); });
    m_plansButton->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent &event) { ShowPlans(event.IsChecked()); });
    m_tabs->Bind(wxEVT_AUINOTEBOOK_PAGE_CLOSE, [this](wxAuiNotebookEvent &event) {
        if (!GetPage(event.GetSelection())->GetEditor()->ConfirmLeave())
            event.Veto();
    });
    m_tabs->Bind(wxEVT_AUINOTEBOOK_PAGE_CLOSED, [this](wxAuiNotebookEvent &) { OnTabClosed(); });
    m_tabs->Bind(wxEVT_AUINOTEBOOK_PAGE_CHANGED, [this](wxAuiNotebookEvent &event) {
        event.Skip();
        m_plansPanel->ShowPage(GetCurrentPage());
        if (auto *page = GetCurrentPage()) {
            SetStatusText(page->GetProject().root().wstring());
            page->RefreshFromDisk();
        }
    });
    // Coming back from another program, which may have changed the benchmarks or
    // set up the agent.
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent &event) {
        event.Skip();
        if (!event.GetActive() || IsBeingDeleted())
            return;
        if (IsLogShown())
            m_logPanel->GetUsagePanel()->ShowingAgain();
        if (IsWorkRunning())
            return;
        m_agentBar->CheckAgent();
        if (GetCurrentPage())
            GetCurrentPage()->RefreshFromDisk();
    });
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::OnCloseWindow, this);

    SetMinClientSize(FromDIP(wxSize(860, 480)));
    SetClientSize(FromDIP(wxSize(1100, 700)));
    Centre();
    m_split->Initialize(m_main);
    m_logPanel->Hide();
    ShowLog(m_settings.get().logOpen);
    m_plansSplit->Initialize(m_projects);
    m_plansPanel->Hide();
    ShowPlans(m_settings.get().plansOpen);
    UpdateView();
    SetWorkObserver(this);
}

MainFrame::~MainFrame()
{
    if (GetWorkObserver() == this)
        SetWorkObserver(nullptr);
}

void MainFrame::EnableAllButLog(bool enable)
{
    m_main->Enable(enable);
    m_openButton->Enable(enable);
    m_newFullStackButton->Enable(enable);
    m_agentBar->Enable(enable);
    // The File menu acts on the projects; View only shows or hides the log.
    for (wxMenuItem *item : GetMenuBar()->GetMenu(0)->GetMenuItems()) {
        if (!item->IsSeparator())
            item->Enable(enable);
    }
}

void MainFrame::WorkStarted(std::function<void()> stop)
{
    // Everything is disabled while work runs: bring back the log.
    Enable();
    EnableAllButLog(false);
    m_stopWork = std::move(stop);
    m_logPanel->SetStop([this] {
        if (m_stopWork)
            m_stopWork();
    });
}

void MainFrame::WorkEnded()
{
    m_logPanel->SetStop(nullptr);
    m_stopWork = nullptr;
    EnableAllButLog(true);
    m_logPanel->GetUsagePanel()->CheckUsage(); // the work used some of the plan
    if (m_closeAfterWork) {
        m_closeAfterWork = false;
        CallAfter([this] { Close(); });
    }
}

bool MainFrame::IsLogShown() const
{
    return m_split->IsSplit();
}

void MainFrame::ShowLog(bool show)
{
    if (show && !m_split->IsSplit()) {
        m_split->SplitVertically(m_logPanel, m_main, FromDIP(380));
        m_logPanel->GetUsagePanel()->ShowingAgain();
    }
    else if (!show && m_split->IsSplit())
        m_split->Unsplit(m_logPanel);
    m_logButton->SetValue(show);
    GetMenuBar()->Check(ID_SHOW_LOG, show);
    if (m_settings.get().logOpen != show)
        m_settings.change([show](core::Settings &settings) { settings.logOpen = show; });
}

bool MainFrame::ArePlansShown() const
{
    return m_plansSplit->IsSplit();
}

void MainFrame::ShowPlans(bool show)
{
    if (show && !m_plansSplit->IsSplit()) {
        m_plansSplit->SplitVertically(m_projects, m_plansPanel, -FromDIP(420));
        m_plansPanel->Reload();
    } else if (!show && m_plansSplit->IsSplit()) {
        m_plansSplit->Unsplit(m_plansPanel);
    }
    m_plansButton->SetValue(show);
    GetMenuBar()->Check(ID_SHOW_PLANS, show);
    if (m_settings.get().plansOpen != show)
        m_settings.change([show](core::Settings &settings) { settings.plansOpen = show; });
}

void MainFrame::CreateMenus()
{
    auto *file = new wxMenu;
    file->Append(wxID_OPEN, "&Open Folders...\tCtrl+O");
    file->Append(ID_NEW_FULL_STACK, "&New Full Stack Project...\tCtrl+Shift+N",
                 "Create a new project with a frontend and a backend, each with its own folder");
    file->AppendSeparator();
    file->Append(ID_LOAD_FILE, "&Load Instructions from File...\tCtrl+L");
    file->Append(wxID_SAVE, "&Save Instructions\tCtrl+S");
    file->AppendSeparator();
    file->Append(ID_CLOSE_TAB, "&Close Tab\tCtrl+W");
    file->AppendSeparator();
    file->Append(wxID_EXIT, "E&xit");

    auto *view = new wxMenu;
    view->AppendCheckItem(ID_SHOW_LOG, "Agent &Log\tCtrl+Shift+L", "Show what the agents do while they work");
    view->AppendCheckItem(ID_SHOW_PLANS, "&Plans\tCtrl+Shift+P", "Show the plans saved for the project");

    auto *bar = new wxMenuBar;
    bar->Append(file, "&File");
    bar->Append(view, "&View");
    SetMenuBar(bar);

    Bind(wxEVT_MENU, [this](wxCommandEvent &event) { ShowLog(event.IsChecked()); }, ID_SHOW_LOG);
    Bind(wxEVT_MENU, [this](wxCommandEvent &event) { ShowPlans(event.IsChecked()); }, ID_SHOW_PLANS);
    Bind(wxEVT_MENU, [this](wxCommandEvent &) { ChooseFolders(); }, wxID_OPEN);
    Bind(wxEVT_MENU, [this](wxCommandEvent &) { NewFullStack(); }, ID_NEW_FULL_STACK);
    Bind(wxEVT_MENU, [this](wxCommandEvent &) { GetCurrentPage()->GetEditor()->ChooseFile(); }, ID_LOAD_FILE);
    Bind(wxEVT_MENU, [this](wxCommandEvent &) { GetCurrentPage()->GetEditor()->Save(); }, wxID_SAVE);
    Bind(wxEVT_MENU, [this](wxCommandEvent &) { CloseCurrentTab(); }, ID_CLOSE_TAB);
    Bind(wxEVT_MENU, [this](wxCommandEvent &) { Close(); }, wxID_EXIT);
    const auto needsTab = [this](wxUpdateUIEvent &event) { event.Enable(GetCurrentPage() != nullptr); };
    Bind(wxEVT_UPDATE_UI, needsTab, ID_CLOSE_TAB);
    Bind(wxEVT_UPDATE_UI, needsTab, ID_LOAD_FILE);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) {
        const auto *page = GetCurrentPage();
        event.Enable(page && page->GetEditor()->IsModified());
    }, wxID_SAVE);
}

ProjectPage *MainFrame::GetPage(std::size_t index) const
{
    return static_cast<ProjectPage *>(m_tabs->GetPage(index));
}

ProjectPage *MainFrame::GetCurrentPage() const
{
    const int selection = m_tabs->GetSelection();
    return selection == wxNOT_FOUND ? nullptr : GetPage(selection);
}

void MainFrame::ChooseFolders()
{
    // Start next to the current project: related projects are usually there.
    wxString start;
    if (const auto *page = GetCurrentPage())
        start = page->GetProject().root().parent_path().wstring();
    wxDirDialog dialog(this, "Choose one or more project folders", start,
                       wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST | wxDD_MULTIPLE);
    if (dialog.ShowModal() != wxID_OK)
        return;

    wxArrayString chosen;
    dialog.GetPaths(chosen);
    std::vector<fs::path> folders;
    for (const wxString &path : chosen)
        folders.emplace_back(path.ToStdWstring());
    OpenFolders(folders);
}

void MainFrame::NewFullStack()
{
    // Next to the current project, or else in Documents.
    fs::path location;
    if (const auto *page = GetCurrentPage()) {
        location = page->GetProject().root().parent_path();
        std::error_code ec;
        if (core::fullStackOf(core::Project(location)))
            location = location.parent_path(); // not inside another full stack project
        if (!fs::is_directory(location, ec))
            location.clear();
    }
    if (location.empty())
        location = wxStandardPaths::Get().GetDocumentsDir().ToStdWstring();
    const auto created = NewFullStackProject(this, location);
    if (!created)
        return;
    OpenFolders({created->root});
    if (created->frontendTemplate.empty())
        return;
    // Started from the template, on the frontend's tab.
    const core::Project root(created->root);
    const auto stack = core::fullStackOf(root);
    if (!stack)
        return;
    const fs::path frontend = core::partPath(root, *stack, core::Part::Frontend);
    for (std::size_t i = 0; i < m_tabs->GetPageCount(); ++i) {
        if (GetPage(i)->GetProject().isSameFolder(frontend) && GetPage(i)->GetFullStackBar()) {
            m_tabs->SetSelection(i);
            GetPage(i)->GetFullStackBar()->UseTemplate(wxString::FromUTF8(created->frontendTemplate));
            break;
        }
    }
}

void MainFrame::OpenFolders(const std::vector<fs::path> &folders)
{
    std::vector<fs::path> tabs;
    for (const fs::path &folder : folders) {
        tabs.push_back(folder);
        std::error_code ec;
        if (!fs::is_directory(folder, ec))
            continue;
        const core::Project project(folder);
        if (const auto stack = core::fullStackOf(project)) {
            tabs.push_back(core::partPath(project, *stack, core::Part::Frontend));
            tabs.push_back(core::partPath(project, *stack, core::Part::Backend));
        }
    }
    const auto missing = AddTabs(tabs);
    // The last folder asked for, rather than its parts.
    if (!folders.empty()) {
        for (std::size_t i = 0; i < m_tabs->GetPageCount(); ++i) {
            if (GetPage(i)->GetProject().isSameFolder(folders.back()))
                m_tabs->SetSelection(i);
        }
    }
    SaveSession();
    ReportMissing(missing);
}

std::vector<fs::path> MainFrame::AddTabs(const std::vector<fs::path> &folders)
{
    std::vector<fs::path> missing;
    wxWindowUpdateLocker lock(this);
    for (const fs::path &folder : folders) {
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) {
            missing.push_back(folder);
            continue;
        }

        std::size_t index = 0;
        while (index < m_tabs->GetPageCount() && !GetPage(index)->GetProject().isSameFolder(folder))
            ++index;
        if (index < m_tabs->GetPageCount()) {
            m_tabs->SetSelection(index);
            continue;
        }

        core::Project project(folder);
        const wxString path = project.root().wstring();
        auto *page = new ProjectPage(m_tabs, std::move(project), *m_agentBar, [this](ProjectPage *changed) {
            const int position = m_tabs->GetPageIndex(changed);
            if (position != wxNOT_FOUND)
                m_tabs->SetPageText(position, changed->GetTitle());
        });
        // Later, so that the page is not deleted or changed while its button is pressed.
        page->SetOnOpenFolder([this](const fs::path &other) { CallAfter([this, other] { OpenFolders({other}); }); });
        page->SetOnPlansChanged([this, page] {
            if (m_plansPanel->GetPage() == page)
                m_plansPanel->Reload();
        });
        m_tabs->AddPage(page, page->GetTitle(), true);
        m_tabs->SetPageToolTip(m_tabs->GetPageCount() - 1, path);
        if (const auto type = core::projectType(page->GetProject()); type == core::ProjectType::Frontend)
            m_tabs->SetPageBitmap(m_tabs->GetPageCount() - 1, FrontendDot(this));
        else if (type == core::ProjectType::Backend)
            m_tabs->SetPageBitmap(m_tabs->GetPageCount() - 1, BackendDot(this));
    }
    UpdateView();
    return missing;
}

void MainFrame::ReportMissing(const std::vector<fs::path> &missing)
{
    if (missing.empty())
        return;
    wxString names;
    for (const fs::path &folder : missing)
        names += (names.empty() ? "" : ", ") + wxString(folder.wstring());
    SetStatusText("Folder not found: " + names);
}

void MainFrame::CloseCurrentTab()
{
    auto *page = GetCurrentPage();
    if (!page || !page->GetEditor()->ConfirmLeave())
        return;
    m_tabs->DeletePage(m_tabs->GetSelection());
    OnTabClosed();
}

void MainFrame::OnTabClosed()
{
    UpdateView();
    SaveSession();
}

void MainFrame::OnCloseWindow(wxCloseEvent &event)
{
    // The app closes once the agent has stopped.
    if (IsWorkRunning() && m_stopWork) {
        if (event.CanVeto()) {
            event.Veto();
            wxMessageDialog dialog(this, "An agent is still working. Stop it and close the app?", "Close",
                                   wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
            dialog.SetYesNoLabels("Stop and Close", "Keep Working");
            if (dialog.ShowModal() == wxID_YES) {
                m_closeAfterWork = true;
                m_stopWork();
            }
            return;
        }
        m_stopWork();
    }
    const int selection = m_tabs->GetSelection();
    for (std::size_t i = 0; i < m_tabs->GetPageCount(); ++i) {
        if (!GetPage(i)->GetEditor()->IsModified())
            continue;
        m_tabs->SetSelection(i); // show the text the question is about
        if (!GetPage(i)->GetEditor()->ConfirmLeave() && event.CanVeto()) {
            event.Veto();
            return;
        }
    }
    if (selection != wxNOT_FOUND)
        m_tabs->SetSelection(selection);
    SaveSession();
    event.Skip();
}

void MainFrame::UpdateView()
{
    const bool hasTabs = m_tabs->GetPageCount() > 0;
    m_welcome->Show(!hasTabs);
    m_tabs->Show(hasTabs);
    m_tabs->GetParent()->Layout();
    m_plansPanel->ShowPage(GetCurrentPage());
    if (!hasTabs)
        SetStatusText("");
}

void MainFrame::RestoreSession()
{
    const core::Session session = core::loadSession(m_sessionFile);
    if (session.folders.empty())
        return;

    const auto missing = AddTabs(session.folders);
    for (std::size_t i = 0; i < m_tabs->GetPageCount(); ++i) {
        if (GetPage(i)->GetProject().isSameFolder(session.folders[session.active]))
            m_tabs->SetSelection(i);
    }
    ReportMissing(missing);
}

void MainFrame::SaveSession()
{
    core::Session session;
    for (std::size_t i = 0; i < m_tabs->GetPageCount(); ++i)
        session.folders.push_back(GetPage(i)->GetProject().root());
    if (m_tabs->GetSelection() != wxNOT_FOUND)
        session.active = m_tabs->GetSelection();
    try {
        core::saveSession(m_sessionFile, session);
    } catch (const std::runtime_error &error) {
        SetStatusText(wxString("Open folders could not be remembered: ") + error.what());
    }
}
