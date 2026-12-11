#pragma once

#include "core/Benchmarks.h"
#include "core/Project.h"

#include <wx/panel.h>

#include <functional>
#include <vector>

class AgentBar;
class BenchmarkPanel;
class InstructionsEditor;
class wxButton;
class wxChoice;
class wxStaticText;

// The contents of one tab: a project's files on the left; on the right, the
// instructions and benchmarks of the selected version.
class ProjectPage : public wxPanel
{
public:
    ProjectPage(wxWindow *parent, core::Project project, AgentBar &agentBar,
                std::function<void(ProjectPage *)> onTitleChanged);

    const core::Project &GetProject() const { return m_project; }
    InstructionsEditor *GetEditor() const { return m_editor; }
    BenchmarkPanel *GetBenchmarks() const { return m_benchmarks; }
    // The tab title, marked with * while there is unsaved text.
    wxString GetTitle() const;

    const core::Version &GetVersion() const { return m_version; }
    // Offers to save unsaved instructions first, and stays if that is cancelled.
    void SelectVersion(const core::Version &version);
    // A new version can start once the latest one is done.
    bool CanStartVersion() const;
    // The version must be newer than all others.
    void StartVersion(const core::Version &version);
    // Picks up changes that other programs made to the benchmarks.
    void RefreshFromDisk();
    // Lets the agent suggest benchmarks from the instructions on screen.
    void Generate();
    // Lets the agent write a plan of action for the benchmarks, or shows the
    // saved one. Both return true if a plan was saved.
    bool GeneratePlan();
    bool OpenPlan();

private:
    // Moves plans saved by earlier versions of the app into their new places.
    void MigratePlans();
    wxWindow *CreateVersionPane(wxWindow *parent);
    void AskNewVersion();
    void ShowVersion(const core::Version &version);
    void UpdateVersionList();
    void UpdateVersionControls();

    core::Project m_project;
    core::BenchmarkFile m_file;
    AgentBar &m_agentBar;
    bool m_allowReading = false;
    std::function<void(ProjectPage *)> m_onTitleChanged;
    std::vector<core::Version> m_versions;
    core::Version m_version;

    wxChoice *m_versionChoice = nullptr;
    wxButton *m_newButton = nullptr;
    wxButton *m_doneButton = nullptr;
    wxStaticText *m_progress = nullptr;
    InstructionsEditor *m_editor = nullptr;
    BenchmarkPanel *m_benchmarks = nullptr;
};
