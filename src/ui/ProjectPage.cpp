#include "ui/ProjectPage.h"

#include "core/FullStack.h"
#include "core/Git.h"
#include "core/Implementer.h"
#include "core/TestRunner.h"
#include "ui/AgentBar.h"

#include "ui/BenchmarkPanel.h"
#include "ui/Evaluate.h"
#include "ui/FolderTree.h"
#include "ui/FullStackBar.h"
#include "ui/GenerateBenchmarks.h"
#include "ui/GeneratePlan.h"
#include "ui/InstructionsEditor.h"
#include "ui/WorkDialog.h"
#include "ui/WriteTests.h"

#include <wx/splitter.h>
#include <wx/textdlg.h>
#include <wx/wx.h>

#include <algorithm>
#include <iterator>
#include <stdexcept>

ProjectPage::ProjectPage(wxWindow *parent, core::Project project, AgentBar &agentBar,
                         std::function<void(ProjectPage *)> onTitleChanged)
    : wxPanel(parent), m_project(std::move(project)), m_type(core::typeName(core::projectType(m_project))),
      m_file(m_project), m_agentBar(agentBar), m_onTitleChanged(std::move(onTitleChanged))
{
    auto *splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    splitter->SetMinimumPaneSize(FromDIP(120));
    auto *tree = new FolderTree(splitter, m_project.root(), m_project.name());
    splitter->SplitVertically(tree, CreateVersionPane(splitter), FromDIP(240));

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_fullStack = FullStackBar::Create(this, m_project, agentBar, [this](const std::filesystem::path &folder) {
        if (m_onOpenFolder)
            m_onOpenFolder(folder);
    });
    if (m_fullStack)
        sizer->Add(m_fullStack, wxSizerFlags().Expand());
    sizer->Add(splitter, wxSizerFlags(1).Expand());
    SetSizer(sizer);

    MigratePlans();
    UpdateVersionList();
    ShowVersion(m_version);
}

wxWindow *ProjectPage::CreateVersionPane(wxWindow *parent)
{
    auto *pane = new wxPanel(parent);
    m_versionChoice = new wxChoice(pane, wxID_ANY);
    m_newButton = new wxButton(pane, wxID_ANY, "New Version...");
    m_progress = new wxStaticText(pane, wxID_ANY, "");
    m_doneButton = new wxButton(pane, wxID_ANY, "Mark Version Done");
    m_versionControl = new wxCheckBox(pane, wxID_ANY, "Commit with git", wxDefaultPosition, wxDefaultSize, 0,
                                      wxDefaultValidator, "version-control");
    m_versionControl->SetToolTip("Commit each benchmark the agent implements, and tag the latest commit when a "
                                 "version is marked done.");
    m_versionControl->SetValue(m_project.versionControl());

    const auto item = wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(6));
    auto *row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(new wxStaticText(pane, wxID_ANY, "Version"), item);
    row->Add(m_versionChoice, item);
    row->Add(m_newButton, item);
    row->Add(m_versionControl, wxSizerFlags().CenterVertical().Border(wxLEFT | wxRIGHT, FromDIP(6)));
    row->AddStretchSpacer();
    row->Add(m_progress, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(12)));
    row->Add(m_doneButton, wxSizerFlags().CenterVertical());

    auto *splitter = new wxSplitterWindow(pane, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    splitter->SetMinimumPaneSize(FromDIP(130));
    splitter->SetSashGravity(0.5);
    m_editor = new InstructionsEditor(splitter, m_project, [this] { m_onTitleChanged(this); });
    m_benchmarks = new BenchmarkPanel(splitter, m_file, [this] {
        UpdateVersionList();
        PlansChanged();
    },
                                      {[this] { Generate(); }, [this] { GeneratePlan(); }});
    splitter->SplitHorizontally(m_editor, m_benchmarks);

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(row, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    sizer->Add(splitter, wxSizerFlags(1).Expand());
    pane->SetSizer(sizer);

    m_versionChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent &event) {
        const core::Version version = m_versions.at(event.GetSelection());
        SelectVersion(version);
    });
    m_newButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { AskNewVersion(); });
    m_versionControl->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent &event) { SetVersionControl(event.IsChecked()); });
    m_doneButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        const bool done = !m_benchmarks->GetTable().done;
        m_benchmarks->SetVersionDone(done);
        if (done && m_benchmarks->GetTable().done && m_project.versionControl())
            TagVersion(m_version);
    });
    return pane;
}

wxString ProjectPage::GetTitle() const
{
    wxString title = (m_editor->IsModified() ? "* " : "") + wxString(m_project.name());
    if (!m_type.empty())
        title += wxString::FromUTF8(" \xC2\xB7 ") + m_type;
    return title;
}

void ProjectPage::SelectVersion(const core::Version &version)
{
    if (version != m_version && m_editor->ConfirmLeave())
        ShowVersion(version);
    else
        UpdateVersionList(); // put the list back on the current version
}

void ProjectPage::ShowVersion(const core::Version &version)
{
    m_version = version;
    m_editor->ShowVersion(version);
    m_file.refresh();
    m_benchmarks->ShowVersion(version);
    UpdateVersionList();
}

bool ProjectPage::CanStartVersion() const
{
    return m_file.error().empty() && m_file.table(m_versions.back()).done;
}

void ProjectPage::StartVersion(const core::Version &version)
{
    if (!CanStartVersion() || version <= m_versions.back() || !m_editor->ConfirmLeave())
        return;
    try {
        m_file.save(version, {});
    } catch (const std::runtime_error &error) {
        RefreshFromDisk();
        wxMessageDialog(this, wxString("The version was not created. ") + error.what(), "New version",
                        wxOK | wxICON_ERROR)
            .ShowModal();
        return;
    }
    ShowVersion(version);
}

void ProjectPage::AskNewVersion()
{
    core::Version next = m_versions.back();
    ++next.patch;
    wxTextEntryDialog dialog(this, "Version number, for example " + next.toString() + ":", "New version",
                             next.toString());
    while (dialog.ShowModal() == wxID_OK) {
        const auto version = core::Version::parse(dialog.GetValue().Trim().Trim(false).utf8_string());
        if (version && *version > m_versions.back()) {
            StartVersion(*version);
            return;
        }
        wxMessageDialog(this,
                        "Please use three numbers separated by dots, newer than " + m_versions.back().toString() + ".",
                        "New version", wxOK | wxICON_INFORMATION)
            .ShowModal();
    }
}

void ProjectPage::MigratePlans()
{
    try {
        core::PlanStore(m_project).migrate(m_file);
    } catch (const std::exception &) {
        // Left where they are, and tried again next time.
    }
}

void ProjectPage::RefreshFromDisk()
{
    MigratePlans();
    if (m_file.refresh()) {
        m_benchmarks->Reload();
        UpdateVersionList();
    }
    PlansChanged(); // their files may have changed too
    if (m_fullStack)
        m_fullStack->Reload(); // the summary may have changed too
}

void ProjectPage::Generate()
{
    const std::string instructions = m_editor->GetTextCtrl()->GetValue().Trim().utf8_string();
    if (instructions.empty()) {
        wxMessageDialog(this, "Please write or load the instructions for this version first.", "Generate benchmarks",
                        wxOK | wxICON_INFORMATION)
            .ShowModal();
        return;
    }
    const GenerateRequest request{m_project.root(), m_version.toString(), instructions,
                                  m_benchmarks->GetTable().benchmarks};
    GenerateBenchmarks(this, m_agentBar, request, m_allowReading,
                       [this](const std::vector<core::Benchmark> &list) { return m_benchmarks->AddAll(list); });
}

bool ProjectPage::GeneratePlan()
{
    const PlanRequest request = PlanRequestFor(m_version);
    const bool saved = ::GeneratePlan(this, m_agentBar, m_project, request, m_allowReading).has_value();
    if (saved)
        PlansChanged();
    return saved;
}

PlanRequest ProjectPage::PlanRequestFor(const core::Version &version) const
{
    // The instructions on screen for this version, or else as saved.
    std::string instructions;
    if (version == m_version) {
        instructions = m_editor->GetTextCtrl()->GetValue().Trim().utf8_string();
    } else {
        try {
            instructions = m_project.loadInstructions(version);
        } catch (const std::runtime_error &) {
        }
    }
    return {version, instructions, m_file.table(version).benchmarks};
}

bool ProjectPage::OpenPlan(const core::Plan &plan)
{
    const PlanRequest request = PlanRequestFor(plan.version);
    const bool saved = ::OpenPlan(this, m_agentBar, m_project, request, plan, m_allowReading).has_value();
    if (saved)
        PlansChanged();
    return saved;
}

bool ProjectPage::DeletePlan(const core::Plan &plan)
{
    wxMessageDialog ask(this,
                        wxString::Format("Delete the plan \"%s\" for %s? Its test files, if any, are kept.",
                                         wxString::FromUTF8(plan.title), plan.version.toString()),
                        "Delete plan", wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetYesNoLabels("Delete", "Keep");
    if (ask.ShowModal() != wxID_YES)
        return false;
    try {
        core::PlanStore(m_project).remove(plan);
    } catch (const std::runtime_error &error) {
        wxMessageDialog(this, error.what(), "Delete plan", wxOK | wxICON_ERROR).ShowModal();
        PlansChanged();
        return false;
    }
    PlansChanged();
    return true;
}

bool ProjectPage::GenerateFromPlan(const core::Plan &plan)
{
    if (plan.version != m_version) {
        SelectVersion(plan.version);
        if (plan.version != m_version)
            return false; // the user stayed
    }
    if (!m_benchmarks->IsEditable()) {
        wxMessageDialog(this, "This version is done, so no benchmarks can be added to it.", "Generate benchmarks",
                        wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    const wxString title = "Generate benchmarks";
    RefreshFromDisk();
    const core::BenchmarkTable table = m_benchmarks->GetTable();

    // Benchmarks the plan lost: put back as they were, or replaced by a new list.
    const auto missing = core::missingOf(plan, table);
    if (!missing.empty()) {
        wxString list;
        for (const core::Benchmark &benchmark : missing)
            list += wxString::FromUTF8("\n\xE2\x80\xA2 " + benchmark.title);
        wxMessageDialog ask(this,
                            wxString::Format("%zu of the plan's benchmarks %s missing from the table. Add %s back, "
                                             "or generate a new list?",
                                             missing.size(), missing.size() == 1 ? "is" : "are",
                                             missing.size() == 1 ? "it" : "them"),
                            title, wxYES_NO | wxCANCEL | wxICON_QUESTION);
        ask.SetExtendedMessage("Add Missing puts back, as the plan saved them, and not met:" + list +
                               "\n\nGenerate New List lets the agent write new benchmarks for the plan, which "
                               "replace all of the plan's benchmarks.");
        ask.SetYesNoCancelLabels("Add Missing", "Generate New List", "Cancel");
        const int choice = ask.ShowModal();
        if (choice == wxID_CANCEL)
            return false;
        if (choice == wxID_YES) {
            const wxString error = m_benchmarks->AddAll(missing);
            if (!error.empty()) {
                wxMessageDialog(this, "The benchmarks were not added. " + error, title, wxOK | wxICON_ERROR)
                    .ShowModal();
                return false;
            }
            m_agentBar.Report(core::LogKind::Info, "Put back " + std::to_string(missing.size()) +
                                                       " missing benchmark" + (missing.size() == 1 ? "" : "s") +
                                                       " of the plan \"" + plan.title + "\".");
            UpdateVersionList();
            PlansChanged();
            return true;
        }
    }

    // The agent's list replaces the plan's benchmarks, except those other plans use too.
    std::vector<core::Plan> plans;
    try {
        plans = core::PlanStore(m_project).plans(plan.version);
    } catch (const std::exception &) {
        // without them, nothing counts as shared
    }
    const core::Replacement replacement = core::replacementOf(plan, table, plans);
    GenerateRequest request{m_project.root(), m_version.toString(), PlanRequestFor(m_version).instructions, {},
                            plan.text, plan.title};
    for (const core::Benchmark &benchmark : table.benchmarks) {
        if (std::none_of(replacement.removed.begin(), replacement.removed.end(),
                         [&](const core::Benchmark &removed) { return removed.id == benchmark.id; }))
            request.existing.push_back(benchmark);
    }
    request.replacing = replacement.removed;
    request.keeping = replacement.kept;
    bool added = false;
    GenerateBenchmarks(this, m_agentBar, request, m_allowReading, [&](const std::vector<core::Benchmark> &list) {
        std::size_t first = 0;
        const wxString error = m_benchmarks->Replace(replacement.removed, list, first);
        if (!error.empty())
            return error;
        added = true;
        UpdateVersionList();
        // The new benchmarks, now with ids, start at first.
        const auto &rows = m_benchmarks->GetTable().benchmarks;
        const std::size_t end = std::min(rows.size(), first + list.size());
        core::Plan linked = plan;
        core::linkOnly(linked, std::vector<core::Benchmark>(rows.begin() + static_cast<std::ptrdiff_t>(first),
                                                            rows.begin() + static_cast<std::ptrdiff_t>(end)));
        if (!replacement.removed.empty() || !replacement.kept.empty())
            m_agentBar.Report(core::LogKind::Info, "Replaced " + std::to_string(replacement.removed.size()) +
                                                       " benchmark" + (replacement.removed.size() == 1 ? "" : "s") +
                                                       " of the plan \"" + plan.title + "\" with " +
                                                       std::to_string(end - first) + " new ones.");
        try {
            core::PlanStore(m_project).save(linked);
        } catch (const std::runtime_error &failure) {
            return wxString("The benchmarks were added, but not linked to the plan. ") + failure.what();
        }
        return wxString();
    });
    if (added)
        PlansChanged();
    return added;
}

bool ProjectPage::WriteTests(const core::Plan &plan)
{
    core::Plan updated = plan;
    const auto benchmarks = core::benchmarksOf(plan, m_file.table(plan.version));
    const bool written = ::WriteTests(this, m_agentBar, m_project, PlanRequestFor(plan.version).instructions, updated,
                                      benchmarks, m_allowReading);
    PlansChanged(); // files may have been written even if the plan was not saved
    return written;
}

bool ProjectPage::EvaluatePlan(const core::Plan &plan)
{
    const wxString title = "Evaluate plan";
    m_file.refresh();
    if (!m_file.error().empty() || m_file.table(plan.version).done) {
        wxMessageDialog(this, "This version is done, or its benchmarks cannot be read, so the plan cannot be "
                              "evaluated.", title, wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    const auto benchmarks = core::benchmarksOf(plan, m_file.table(plan.version));
    if (benchmarks.empty()) {
        wxMessageDialog(this, "The plan has no benchmarks to evaluate. Add some, or accept the changes in its details.",
                        title, wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    const bool applied = ::EvaluatePlan(
        this, m_agentBar, m_project, PlanRequestFor(plan.version).instructions, plan, benchmarks,
        [&](const std::vector<core::Verdict> &verdicts) {
            // The benchmarks as they are now: they may have changed while the agent worked.
            m_file.refresh();
            core::BenchmarkTable table = m_file.table(plan.version);
            if (!m_file.error().empty() || table.done)
                return wxString("Nothing was changed: the version is done now, or its benchmarks cannot be read.");
            const std::size_t changed = core::applyVerdicts(table, verdicts);
            if (changed > 0) {
                try {
                    m_file.save(plan.version, table);
                } catch (const std::exception &error) {
                    return wxString("Nothing was changed. ") + wxString::FromUTF8(error.what());
                }
            }
            m_agentBar.Report(core::LogKind::Info, "Applied " + std::to_string(changed) + " verdict" +
                                                       (changed == 1 ? "" : "s") + " for the plan \"" + plan.title +
                                                       "\".");
            return wxString();
        });
    m_file.refresh();
    m_benchmarks->Reload();
    UpdateVersionList();
    PlansChanged();
    return applied;
}

bool ProjectPage::RunTests(const core::Plan &plan)
{
    const wxString title = "Run tests";
    if (plan.tests.empty())
        return false;
    // The commands may have been changed since they were reviewed, by hand or by
    // another program: show them every time.
    wxString commands;
    for (const core::PlanTest &test : plan.tests)
        commands += wxString::FromUTF8(test.file) + ":\n    " + wxString::FromUTF8(test.command) + "\n";
    wxMessageDialog ask(this,
                        wxString::Format("Run the %zu test%s of the plan \"%s\"?", plan.tests.size(),
                                         plan.tests.size() == 1 ? "" : "s", wxString::FromUTF8(plan.title)),
                        title, wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetExtendedMessage(commands + "\nThese commands run in " + wxString(m_project.root().wstring()) +
                           ", one after another, and can do anything a program you start can do. Only run commands "
                           "you trust.");
    ask.SetYesNoLabels("Run Tests", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;

    core::AgentLog *log = m_agentBar.GetAgent().log();
    if (log)
        log->write(core::LogKind::Info, "Running the tests of the plan \"" + plan.title + "\".");
    std::vector<core::TestResult> results;
    try {
        if (!RunWithProgress(this, title, "Running the tests of \"" + wxString::FromUTF8(plan.title) + "\"...",
                             [&](std::stop_token stop) { results = core::runTests(m_project, plan, log, stop); }))
            return false; // stopped
    } catch (const std::exception &error) {
        wxMessageDialog(this, wxString("The tests could not be run. ") + wxString::FromUTF8(error.what()), title,
                        wxOK | wxICON_ERROR)
            .ShowModal();
        return false;
    }

    // Mark the metrics in the benchmarks as they are now.
    m_file.refresh();
    core::BenchmarkTable table = m_file.table(plan.version);
    const auto changes = core::applyResults(table, results);
    wxString saveProblem;
    if (!table.done && !changes.empty()) {
        try {
            m_file.save(plan.version, table);
        } catch (const std::exception &error) {
            saveProblem = wxString("The benchmarks were not updated. ") + wxString::FromUTF8(error.what());
            m_file.refresh();
        }
    }
    m_benchmarks->Reload();
    UpdateVersionList();
    PlansChanged();

    std::size_t passed = 0;
    wxString notRun;
    for (const core::TestResult &result : results) {
        passed += result.outcome == core::TestResult::Outcome::Passed;
        if (result.outcome == core::TestResult::Outcome::Missing || result.outcome == core::TestResult::Outcome::NotRun)
            notRun += "\n" + wxString::FromUTF8(result.test.file) + ": " + wxString::FromUTF8(result.problem);
    }
    wxString met, notMet;
    for (const core::MetricChange &change : changes)
        (change.met ? met : notMet) += "\n" + wxString::FromUTF8(change.benchmark + ": " + change.metric);
    wxString details;
    if (!met.empty())
        details += "Met:" + met + "\n\n";
    if (!notMet.empty())
        details += "Not met:" + notMet + "\n\n";
    if (!notRun.empty())
        details += "Not run:" + notRun + "\n\n";
    if (table.done && !changes.empty())
        details += "The version is done, so its benchmarks were not changed.\n\n";
    if (!saveProblem.empty())
        details += saveProblem + "\n\n";
    details += "The output of each test is in the Agent Log, under Show raw output.";
    wxMessageDialog summary(this,
                            wxString::Format("%zu of %zu test%s passed.", passed, results.size(),
                                             results.size() == 1 ? "" : "s"),
                            title, wxOK | (passed == results.size() ? wxICON_INFORMATION : wxICON_WARNING));
    summary.SetExtendedMessage(details);
    summary.ShowModal();
    return true;
}

bool ProjectPage::SetVersionControl(bool on)
{
    const wxString title = "Version control";
    const auto finish = [this](bool value) {
        m_versionControl->SetValue(value);
        return value;
    };
    if (on) {
        const core::Git git(m_project.root());
        if (!git.installed()) {
            wxMessageDialog missing(this, "Git is not installed.", title, wxOK | wxICON_INFORMATION);
            missing.SetExtendedMessage("Install it from https://git-scm.com, then turn this on again.");
            missing.ShowModal();
            return finish(false);
        }
        try {
            bool repository = false;
            RunWithProgress(this, title, "Looking for a git repository...",
                            [&](std::stop_token stop) { repository = git.isRepository(stop); });
            if (!repository) {
                wxMessageDialog ask(this, "This project folder is not a git repository. Create one?", title,
                                    wxYES_NO | wxICON_QUESTION);
                ask.SetExtendedMessage("This runs \"git init\" in " + wxString(m_project.root().wstring()) +
                                       ". Nothing is committed until the agent implements a benchmark.");
                ask.SetYesNoLabels("Create Repository", "Cancel");
                if (ask.ShowModal() != wxID_YES)
                    return finish(false);
                if (!RunWithProgress(this, title, "Creating a git repository...",
                                     [&](std::stop_token stop) { git.init(stop); }))
                    return finish(false);
            }
        } catch (const std::exception &error) {
            wxMessageDialog(this, wxString::FromUTF8(error.what()), title, wxOK | wxICON_ERROR).ShowModal();
            return finish(false);
        }
    }
    try {
        m_project.setVersionControl(on);
    } catch (const std::exception &error) {
        wxMessageDialog(this, wxString("The setting was not saved. ") + wxString::FromUTF8(error.what()), title,
                        wxOK | wxICON_ERROR)
            .ShowModal();
        return finish(m_project.versionControl());
    }
    return finish(on);
}

namespace {

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

wxString TitlesOf(const std::vector<core::Benchmark> &benchmarks)
{
    wxString list;
    for (const core::Benchmark &benchmark : benchmarks)
        list += "\n    " + Utf8(benchmark.title);
    return list;
}

} // namespace

bool ProjectPage::ImplementPlan(const core::Plan &plan)
{
    const wxString title = "Implement plan";
    const auto remaining = [&] {
        m_file.refresh();
        return core::benchmarksToImplement(plan, m_file.table(plan.version));
    };
    const auto allMet = [&] {
        wxMessageDialog(this, "Every benchmark of this plan is met, so there is nothing to implement.", title,
                        wxOK | wxICON_INFORMATION)
            .ShowModal();
        PlansChanged();
        return false;
    };
    if (!m_file.error().empty() || m_file.table(plan.version).done) {
        wxMessageDialog(this, "This version is done, or its benchmarks cannot be read, so the plan cannot be "
                              "implemented.", title, wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    if (remaining().empty())
        return allMet();

    // Its tests may show that some benchmarks are already met.
    if (!plan.tests.empty()) {
        wxMessageDialog ask(this, "Run the plan's tests first, to see which benchmarks are already met?", title,
                            wxYES_NO | wxCANCEL | wxICON_QUESTION);
        ask.SetExtendedMessage("Benchmarks whose metrics are all met are not implemented again.");
        ask.SetYesNoCancelLabels("Run Tests First", "Skip", "Cancel");
        const int choice = ask.ShowModal();
        if (choice == wxID_CANCEL)
            return false;
        if (choice == wxID_YES)
            RunTests(plan);
        if (remaining().empty())
            return allMet();
    }

    // Commits should hold only the agent's work.
    bool commit = m_project.versionControl();
    const core::Git git(m_project.root());
    while (commit) {
        std::vector<std::string> changes;
        wxString problem;
        try {
            if (!git.installed())
                throw core::GitError("Git is not installed, so nothing can be committed.");
            bool repository = false;
            if (!RunWithProgress(this, title, "Looking for changes not yet committed...", [&](std::stop_token stop) {
                    repository = git.isRepository(stop);
                    if (repository)
                        changes = git.changes(stop);
                }))
                return false;
            if (!repository)
                throw core::GitError("The project folder is no longer a git repository, so nothing can be committed.");
        } catch (const std::exception &error) {
            problem = Utf8(error.what());
        }
        if (problem.empty() && changes.empty())
            break;
        wxMessageDialog ask(this,
                            problem.empty() ? wxString("The project has changes that are not committed yet.")
                                            : problem,
                            title, wxYES_NO | wxCANCEL | wxICON_WARNING);
        wxString details;
        if (problem.empty()) {
            for (std::size_t i = 0; i < changes.size() && i < 12; ++i)
                details += Utf8(changes[i]) + "\n";
            if (changes.size() > 12)
                details += wxString::Format("and %zu more\n", changes.size() - 12);
            details += "\nCommit or undo them first, so that each commit the app makes holds only the agent's "
                       "work. Or go on without commits: the agent's work is then left for you to commit.";
            ask.SetYesNoCancelLabels("Check Again", "Continue Without Commits", "Cancel");
        } else {
            details = "The agent's work is then left for you to commit.";
            ask.SetYesNoCancelLabels("Check Again", "Continue Without Commits", "Cancel");
        }
        ask.SetExtendedMessage(details);
        const int choice = ask.ShowModal();
        if (choice == wxID_CANCEL)
            return false;
        if (choice == wxID_NO)
            commit = false;
    }

    if (!m_agentBar.EnsureReady())
        return false;
    core::Agent &agent = m_agentBar.GetAgent();
    const auto todo = remaining();
    if (todo.empty())
        return allMet();
    std::vector<core::Benchmark> met = core::benchmarksOf(plan, m_file.table(plan.version));
    std::erase_if(met, [](const core::Benchmark &benchmark) { return !benchmark.metricsMet(); });

    const core::ImplementOptions options{PlanRequestFor(plan.version).instructions, m_agentBar.GetModel(), commit};
    wxString details = "One at a time, in this order:" + TitlesOf(todo) + "\n\n";
    if (!met.empty())
        details += "Already met, so left out:" + TitlesOf(met) + "\n\n";
    details += Utf8(agent.workingNotice()) + "\n\n";
    details += commit ? "Each benchmark whose metrics are all met is committed. "
                      : "Nothing is committed: version control is off. ";
    details += "The work stops at a benchmark that is not finished, and its changes are left for you to review. "
               "Each benchmark may take up to 30 minutes; Stop ends the work at any time.";
    wxMessageDialog ask(this,
                        wxString::Format("Let %s implement the plan \"%s\"?", Utf8(agent.name()), Utf8(plan.title)),
                        title, wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetExtendedMessage(details);
    ask.SetYesNoLabels("Implement", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;

    if (core::AgentLog *log = agent.log())
        log->write(core::LogKind::Info, "Implementing the plan \"" + plan.title + "\".");
    std::vector<core::ImplementStep> steps;
    wxString failure;
    try {
        core::Implementer implementer(agent, m_project, plan, options);
        RunWithProgress(this, title, "Implementing \"" + Utf8(plan.title) + "\"...",
                        [&](std::stop_token stop) { steps = implementer.run(stop); });
    } catch (const std::exception &error) {
        failure = Utf8(error.what());
    }
    m_file.refresh();
    m_benchmarks->Reload();
    UpdateVersionList();
    PlansChanged();
    if (!failure.empty()) {
        wxMessageDialog(this, "The plan could not be implemented. " + failure, title, wxOK | wxICON_ERROR)
            .ShowModal();
        return false;
    }

    // What became of each benchmark.
    const auto left = core::benchmarksToImplement(plan, m_file.table(plan.version));
    std::size_t implemented = 0;
    int ownCommits = 0;
    bool restored = false;
    wxString report;
    for (const core::ImplementStep &step : steps) {
        implemented += step.outcome == core::ImplementStep::Outcome::Implemented;
        ownCommits += step.agentCommits;
        restored = restored || step.appFilesRestored;
        report += Utf8(step.benchmark.title) + ": " + Utf8(core::describe(step)) + "\n";
        if (!step.summary.empty())
            report += "    " + Utf8(step.summary) + "\n";
        for (const core::MetricCheck &check : step.metrics) {
            if (!check.met)
                report += "    Not met: " + Utf8(check.metric) + " (" + Utf8(check.how) + ")\n";
        }
        if (!step.problem.empty())
            report += "    " + Utf8(step.problem) + "\n";
    }
    if (steps.size() < todo.size()) {
        std::vector<core::Benchmark> notStarted(todo.begin() + static_cast<std::ptrdiff_t>(steps.size()), todo.end());
        report += "\nNot started:" + TitlesOf(notStarted) + "\n";
    }
    if (ownCommits > 0)
        report += wxString::Format("\nThe agent made %d commit%s of its own.\n", ownCommits, ownCommits == 1 ? "" : "s");
    if (restored)
        report += "\nThe agent changed the app's own files in .ai-dashboard; they were put back.\n";
    report += "\nDone is not marked: review the work, then mark the benchmarks yourself. What the agent did is in "
              "the Agent Log.";
    const bool finished = left.empty();
    wxMessageDialog summary(this,
                            finished ? wxString::Format("The plan \"%s\" is fully implemented: every metric of its "
                                                        "benchmarks is met.", Utf8(plan.title))
                                     : wxString::Format("%zu of %zu benchmark%s implemented.", implemented, todo.size(),
                                                        todo.size() == 1 ? "" : "s"),
                            title, wxOK | (finished ? wxICON_INFORMATION : wxICON_WARNING));
    summary.SetExtendedMessage(report);
    summary.ShowModal();

    // The other part relies on this one's summary.
    if (!steps.empty() && m_fullStack && !m_fullStack->GetPartName().empty()) {
        const wxString part = m_fullStack->GetPartName();
        const wxString other = m_fullStack->GetOtherPartName();
        wxMessageDialog ask(this, "Update the " + part + "'s summary for the " + other + "?", title,
                            wxYES_NO | wxICON_QUESTION);
        ask.SetExtendedMessage(Utf8(agent.name()) + " can read the " + part + " again and draft its summary in "
                               "AGENTS.md, so that agents working on the " + other + " know what changed. You review "
                               "it before it is saved.");
        ask.SetYesNoLabels("Draft Summary", "Not Now");
        if (ask.ShowModal() == wxID_YES)
            m_fullStack->EditSummary(true);
    }
    return !steps.empty();
}

void ProjectPage::TagVersion(const core::Version &version)
{
    const wxString title = "Tag version";
    const wxString name = version.toString();
    const auto tell = [&](const wxString &message, const wxString &details, long icon) {
        wxMessageDialog dialog(this, message, title, wxOK | icon);
        dialog.SetExtendedMessage(details);
        dialog.ShowModal();
    };
    const core::Git git(m_project.root());
    if (!git.installed()) {
        tell("The version is done, but it was not tagged: git is not installed.", "", wxICON_WARNING);
        return;
    }
    bool repository = false;
    core::Git::TagResult result = core::Git::TagResult::NoCommits;
    std::vector<std::string> changes;
    try {
        RunWithProgress(this, title, "Tagging the latest commit as " + name + "...", [&](std::stop_token stop) {
            repository = git.isRepository(stop);
            if (!repository)
                return;
            result = git.tag(name.utf8_string(), stop);
            changes = git.changes(stop);
        });
    } catch (const std::exception &error) {
        tell("The version is done, but it was not tagged.", wxString::FromUTF8(error.what()), wxICON_WARNING);
        return;
    }
    if (!repository) {
        tell("The version is done, but it was not tagged: the project folder is not a git repository.", "",
             wxICON_WARNING);
        return;
    }
    switch (result) {
    case core::Git::TagResult::NoCommits:
        tell("The version is done, but it was not tagged: the repository has no commits yet.", "", wxICON_WARNING);
        return;
    case core::Git::TagResult::Elsewhere:
        tell("The version is done, but a tag named " + name + " is already on another commit.",
             "It was not moved. To tag the latest commit, delete that tag with \"git tag -d " + name +
                 "\" and mark the version done again.",
             wxICON_WARNING);
        return;
    case core::Git::TagResult::AlreadyThere:
    case core::Git::TagResult::Tagged:
        break;
    }
    m_agentBar.Report(core::LogKind::Info, "Tagged the latest commit as " + name.utf8_string() + ".");
    if (!changes.empty())
        tell("The latest commit is tagged as " + name + ", but the project has changes that are not committed.",
             "They are not part of the tagged version. Commit them, then reopen the version and mark it done again "
             "to tag that commit instead: the tag is not moved, so delete it first with \"git tag -d " + name +
                 "\".",
             wxICON_INFORMATION);
}

void ProjectPage::PlansChanged()
{
    if (m_onPlansChanged)
        m_onPlansChanged();
}

void ProjectPage::UpdateVersionList()
{
    // Versions can have instructions, benchmarks or both.
    const auto withInstructions = m_project.versions();
    const auto withBenchmarks = m_file.versions();
    std::vector<core::Version> versions;
    std::set_union(withInstructions.begin(), withInstructions.end(), withBenchmarks.begin(), withBenchmarks.end(),
                   std::back_inserter(versions));
    if (m_versions.empty() && !versions.empty())
        m_version = versions.back(); // first call: start on the latest version

    auto position = std::lower_bound(versions.begin(), versions.end(), m_version);
    if (position == versions.end() || *position != m_version)
        position = versions.insert(position, m_version);
    const int index = static_cast<int>(position - versions.begin());
    m_versions = std::move(versions);

    wxArrayString names;
    for (const core::Version &version : m_versions)
        names.push_back(version.toString() + (m_file.table(version).done ? " (done)" : ""));
    if (names != m_versionChoice->GetStrings())
        m_versionChoice->Set(names);
    m_versionChoice->SetSelection(index);
    UpdateVersionControls();
}

void ProjectPage::UpdateVersionControls()
{
    const core::BenchmarkTable table = m_file.table(m_version);
    const bool isLatest = m_version == m_versions.back();

    m_progress->SetLabel(table.benchmarks.empty()
                             ? wxString()
                             : wxString::Format("%zu of %zu checks", table.checksMade(), table.checksTotal()));
    // Only the latest version can be reopened: later ones started because it was done.
    m_doneButton->SetLabel(table.done ? "Reopen Version" : "Mark Version Done");
    m_doneButton->Enable(m_file.error().empty() && (table.done ? isLatest : table.allMet()));
    m_newButton->Enable(CanStartVersion());
    m_progress->GetParent()->Layout();
}
