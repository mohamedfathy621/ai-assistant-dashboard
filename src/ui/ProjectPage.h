#pragma once

#include "core/Benchmarks.h"
#include "core/Plans.h"
#include "core/Project.h"

#include <wx/panel.h>

#include <filesystem>
#include <functional>
#include <vector>

class AgentBar;
struct PlanRequest;
class BenchmarkPanel;
class FullStackBar;
class InstructionsEditor;
class wxButton;
class wxCheckBox;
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
    const core::BenchmarkFile &GetBenchmarkFile() const { return m_file; }
    // Called when the plans, or the benchmarks they are for, may have changed.
    void SetOnPlansChanged(std::function<void()> onPlansChanged) { m_onPlansChanged = std::move(onPlansChanged); }
    // Called to open another folder in a tab, such as the other part of a full stack project.
    void SetOnOpenFolder(std::function<void(const std::filesystem::path &)> onOpenFolder)
    {
        m_onOpenFolder = std::move(onOpenFolder);
    }
    // nullptr unless the project is the root or a part of a full stack project.
    FullStackBar *GetFullStackBar() const { return m_fullStack; }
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
    // Lets the agent write a plan of action for the benchmarks, or shows a
    // saved one. Both return true if the plan was saved.
    bool GeneratePlan();
    bool OpenPlan(const core::Plan &plan);
    // Lets the agent suggest benchmarks for a plan's work. Those added are
    // linked to the plan. Shows the plan's version first. Returns true if any
    // were added.
    bool GenerateFromPlan(const core::Plan &plan);
    // Lets the agent write test files for a plan. Returns true if any were written.
    bool WriteTests(const core::Plan &plan);
    // Runs a plan's tests, after showing their commands and asking, and marks
    // the metrics they check as met or not. Returns true if they ran.
    bool RunTests(const core::Plan &plan);
    // Asks first. Returns true if the plan was deleted.
    bool DeletePlan(const core::Plan &plan);
    // Lets the agent implement the plan's benchmarks that are not yet met,
    // after offering to run its tests first and, with version control, asking
    // the user to deal with uncommitted changes. Returns true if the agent
    // worked on it.
    bool ImplementPlan(const core::Plan &plan);
    // Lets the agent judge which of the plan's metrics are met, from the
    // project's files, and applies the verdicts the user chooses. Returns true
    // if any were applied.
    bool EvaluatePlan(const core::Plan &plan);
    // Turns committing the agent's work with git on or off. Turning it on
    // needs git, and offers to create a repository if there is none. Returns
    // whether it is on afterwards.
    bool SetVersionControl(bool on);

private:
    void PlansChanged();
    // With version control, tags the latest commit with the version.
    void TagVersion(const core::Version &version);
    // The request for a plan of the version: its instructions and benchmarks.
    PlanRequest PlanRequestFor(const core::Version &version) const;
    // Moves plans saved by earlier versions of the app into their new places.
    void MigratePlans();
    wxWindow *CreateVersionPane(wxWindow *parent);
    void AskNewVersion();
    void ShowVersion(const core::Version &version);
    void UpdateVersionList();
    void UpdateVersionControls();

    core::Project m_project;
    wxString m_type; // such as "Frontend", or empty for a plain project
    core::BenchmarkFile m_file;
    AgentBar &m_agentBar;
    bool m_allowReading = false;
    std::function<void(ProjectPage *)> m_onTitleChanged;
    std::function<void()> m_onPlansChanged;
    std::function<void(const std::filesystem::path &)> m_onOpenFolder;
    std::vector<core::Version> m_versions;
    core::Version m_version;

    wxChoice *m_versionChoice = nullptr;
    wxButton *m_newButton = nullptr;
    wxButton *m_doneButton = nullptr;
    wxCheckBox *m_versionControl = nullptr;
    wxStaticText *m_progress = nullptr;
    InstructionsEditor *m_editor = nullptr;
    class FolderTree *m_tree = nullptr;
    FullStackBar *m_fullStack = nullptr;
    BenchmarkPanel *m_benchmarks = nullptr;
};
