#include "ui/FrontendActions.h"

#include "core/Frontend.h"
#include "core/FrontendBuild.h"
#include "core/Git.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"
#include "ui/WorkDialog.h"

#include <wx/checklst.h>
#include <wx/textdlg.h>
#include <wx/wx.h>

#include <algorithm>

namespace fs = std::filesystem;

namespace {

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

const wxString kBullet = wxString::FromUTF8("\n\xE2\x80\xA2 ");

class VersionsDialog : public wxDialog
{
public:
    struct Row {
        core::Version version;
        wxString label;
        bool allowed;
    };

    VersionsDialog(wxWindow *parent, const wxString &agent, const std::vector<Row> &rows)
        : wxDialog(parent, wxID_ANY, "Build from backend", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kBuildFromBackendName),
          m_rows(rows)
    {
        auto *intro = new wxStaticText(
            this, wxID_ANY,
            "For each version you tick, oldest first, " + agent +
                " writes the frontend's benchmarks for the screens that the backend's features need, into the "
                "frontend version with the same number, then writes a plan and implements it. It does not stop "
                "for your review, only at a version it could not finish. It receives the backend's AGENTS.md, "
                "benchmarks and instructions, never its code, and works in the frontend: it changes files and runs "
                "commands. Only versions marked done in the backend can be built.");
        intro->Wrap(FromDIP(560));
        wxArrayString labels;
        for (const Row &row : rows)
            labels.Add(row.label);
        m_list = new wxCheckListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(560, 200)), labels, 0,
                                    wxDefaultValidator, "backend-versions");
        for (std::size_t i = 0; i < rows.size(); ++i)
            m_list->Check(static_cast<unsigned>(i), rows[i].allowed);
        m_build = new wxButton(this, wxID_OK, "Build", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                               "start-build");
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer();
        buttons->Add(m_build, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL));
        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        sizer->Add(m_list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        if (std::none_of(rows.begin(), rows.end(), [](const Row &row) { return row.allowed; }))
            sizer->Add(new wxStaticText(this, wxID_ANY,
                                        "No version is ready to build: mark versions done in the backend first.",
                                        wxDefaultPosition, wxDefaultSize, 0, "nothing-to-build"),
                       wide);
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        m_list->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent &event) {
            const auto item = static_cast<std::size_t>(event.GetInt());
            if (item < m_rows.size() && !m_rows[item].allowed)
                m_list->Check(static_cast<unsigned>(item), false); // not ready, or already built
            UpdateBuild();
        });
        UpdateBuild();
    }

    std::vector<core::Version> Chosen() const
    {
        std::vector<core::Version> chosen;
        for (std::size_t i = 0; i < m_rows.size(); ++i) {
            if (m_rows[i].allowed && m_list->IsChecked(static_cast<unsigned>(i)))
                chosen.push_back(m_rows[i].version);
        }
        return chosen;
    }

private:
    void UpdateBuild()
    {
        const std::size_t count = Chosen().size();
        m_build->SetLabel(count == 0 ? wxString("Build")
                                     : wxString::Format("Build %zu Version%s", count, count == 1 ? "" : "s"));
        m_build->Enable(count > 0);
        Layout();
    }

    std::vector<Row> m_rows;
    wxCheckListBox *m_list;
    wxButton *m_build;
};

} // namespace

bool UseTemplate(wxWindow *parent, AgentBar &agentBar, const core::Project &frontend, wxString source)
{
    const wxString title = "Use template";
    source.Trim().Trim(false);
    if (source.empty()) {
        wxTextEntryDialog ask(parent, "The template's git URL, or its folder on this computer:", title);
        while (source.empty()) {
            if (ask.ShowModal() != wxID_OK)
                return false;
            source = wxString(ask.GetValue()).Trim().Trim(false);
        }
    }
    const core::Git git(frontend.root());
    if (!git.installed()) {
        wxMessageDialog(parent, "Git is not installed, so no template can be used. Install it from "
                                "https://git-scm.com and try again.",
                        title, wxOK | wxICON_WARNING)
            .ShowModal();
        return false;
    }
    int commits = 0;
    try {
        if (!RunWithProgress(parent, title, "Looking at the frontend's history...", [&](std::stop_token stop) {
                if (git.isRepository(stop))
                    commits = git.commitsSince("", stop);
            }))
            return false;
    } catch (const std::exception &) {
        // as if it had none
    }
    if (!agentBar.EnsureReady())
        return false;
    core::Agent &agent = agentBar.GetAgent();
    const wxString name = Utf8(agent.name());

    // What it does, and what it deletes.
    const auto own = core::ownFiles(frontend);
    wxMessageDialog ask(parent, "Start the frontend from the template " + source + "?", title,
                        wxYES_NO | (own.empty() && commits == 0 ? wxICON_QUESTION : wxICON_WARNING));
    wxString details = "The app clones it without its history and starts the frontend's git history again. Then " +
                       name + " reads its files and describes it, with its components, in AGENTS.md; what it "
                              "reads is sent to its provider. Then the app makes the first commit, \"Initiate "
                              "frontend repo from " + source + "\".";
    if (!own.empty() || commits > 0) {
        details += "\n\nThis deletes the frontend's own files";
        if (commits > 0)
            details += wxString::Format(" and its %d commit%s", commits, commits == 1 ? "" : "s");
        details += ":";
        for (std::size_t i = 0; i < own.size() && i < 12; ++i)
            details += kBullet + Utf8(own[i]);
        if (own.size() > 12)
            details += wxString::Format("%sand %zu more", kBullet, own.size() - 12);
        details += "\nAGENTS.md and the app's own files are kept.";
    }
    ask.SetExtendedMessage(details);
    ask.SetYesNoLabels(own.empty() && commits == 0 ? "Use Template" : "Delete and Use Template", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;

    // 1. Cloned, without its history.
    const std::string from = source.utf8_string();
    core::ClonedTemplate cloned;
    try {
        if (!RunWithProgress(parent, title, "Cloning the template...",
                             [&](std::stop_token stop) { cloned = core::applyTemplate(frontend, from, stop); }))
            return false;
    } catch (const std::exception &error) {
        wxMessageDialog(parent, Utf8(error.what()), title, wxOK | wxICON_ERROR).ShowModal();
        return false;
    }
    agentBar.Report(core::LogKind::Info, "Cloned the template " + from + " into the frontend, without its history.");

    // 2. Described by the agent, in AGENTS.md.
    core::TemplateWriter writer(agent, frontend, agentBar.GetModel());
    std::string notes;
    if (RunAgentWork(parent, agentBar, title, name + " is reading the template. This can take a few minutes.",
                     [&](std::stop_token stop) { notes = writer.write(cloned.agents, stop); })) {
        try {
            core::saveTemplateNotes(frontend, notes);
        } catch (const std::exception &error) {
            wxMessageDialog(parent, "AGENTS.md could not be written. " + Utf8(error.what()), title,
                            wxOK | wxICON_ERROR)
                .ShowModal();
            notes.clear();
        }
    }
    if (notes.empty()) {
        wxMessageDialog without(parent, "Make the first commit without the template's description in AGENTS.md?",
                                title, wxYES_NO | wxICON_QUESTION);
        without.SetExtendedMessage("The template's files are in place. Without the description, agents know less "
                                   "about its components.");
        without.SetYesNoLabels("Commit Without It", "Leave Uncommitted");
        if (without.ShowModal() != wxID_YES) {
            agentBar.Report(core::LogKind::Info, "The template's files were left uncommitted.");
            return true;
        }
    }

    // 3. The first commit.
    std::string commit;
    try {
        RunWithProgress(parent, title, "Making the first commit...", [&](std::stop_token stop) {
            commit = core::commitTemplate(frontend, from, cloned.commit, stop);
        });
    } catch (const std::exception &error) {
        wxMessageDialog failed(parent, "The template is in place, but the first commit was not made.", title,
                               wxOK | wxICON_WARNING);
        failed.SetExtendedMessage(Utf8(error.what()));
        failed.ShowModal();
        return true;
    }
    agentBar.Report(core::LogKind::Info, "Committed the template as \"Initiate frontend repo from " + from + "\".");
    wxMessageDialog done(parent, "The frontend now starts from the template.", title, wxOK | wxICON_INFORMATION);
    done.SetExtendedMessage(
        (commit.empty() ? wxString("Nothing was committed.") : "First commit: " + Utf8(commit.substr(0, 7)) + ".") +
        (notes.empty() ? wxString("")
                       : wxString(" AGENTS.md describes the template, and tells agents to build on its components "
                                  "first.")));
    done.ShowModal();
    return true;
}

bool BuildFromBackend(wxWindow *parent, AgentBar &agentBar, const core::Project &frontend, const fs::path &backend)
{
    const wxString title = "Build from backend";
    std::error_code ec;
    if (!fs::is_directory(backend, ec)) {
        wxMessageDialog(parent, "The backend is not found at " + wxString(backend.wstring()) + ".", title,
                        wxOK | wxICON_WARNING)
            .ShowModal();
        return false;
    }
    std::vector<core::BackendVersion> versions;
    try {
        versions = core::backendVersions(core::Project(backend));
    } catch (const std::exception &error) {
        wxMessageDialog(parent, Utf8(error.what()), title, wxOK | wxICON_ERROR).ShowModal();
        return false;
    }
    const auto built = core::builtVersions(frontend);
    core::BenchmarkFile frontFile(frontend);
    std::vector<VersionsDialog::Row> rows;
    for (const core::BackendVersion &version : versions) {
        std::size_t metrics = 0;
        for (const core::Benchmark &benchmark : version.benchmarks)
            metrics += benchmark.metrics.size();
        wxString label = Utf8(version.version.toString()) + wxString::FromUTF8(" \xC2\xB7 ") +
                         wxString::Format("%zu benchmark%s", version.benchmarks.size(),
                                          version.benchmarks.size() == 1 ? "" : "s");
        bool allowed = version.done;
        if (!version.done) {
            label += wxString::FromUTF8(" \xE2\x80\x94 not done in the backend");
        } else if (std::find(built.begin(), built.end(), version.version) != built.end()) {
            label += wxString::FromUTF8(" \xE2\x80\x94 already built");
            allowed = false;
        } else if (frontFile.error().empty() && frontFile.table(version.version).done) {
            label += wxString::FromUTF8(" \xE2\x80\x94 done in the frontend");
            allowed = false;
        }
        rows.push_back({version.version, label, allowed});
    }
    if (rows.empty()) {
        wxMessageDialog(parent, "The backend has no versions yet.", title, wxOK | wxICON_INFORMATION).ShowModal();
        return false;
    }
    if (!agentBar.EnsureReady())
        return false;
    core::Agent &agent = agentBar.GetAgent();
    VersionsDialog dialog(parent, Utf8(agent.name()), rows);
    if (dialog.ShowModal() != wxID_OK)
        return false;
    const auto chosen = dialog.Chosen();
    if (chosen.empty())
        return false;
    const auto commit = CheckCommits(parent, frontend, title);
    if (!commit)
        return false;

    agentBar.Report(core::LogKind::Info, "Building the frontend from " + std::to_string(chosen.size()) +
                                             " backend version" + (chosen.size() == 1 ? "" : "s") + ".");
    core::FrontendBuilder builder(agent, frontend, core::Project(backend), {agentBar.GetModel(), *commit});
    std::vector<core::VersionBuild> builds;
    wxString failure;
    try {
        RunWithProgress(parent, title, "Building the frontend from the backend. This can take a long time.",
                        [&](std::stop_token stop) { builds = builder.run(chosen, stop); });
    } catch (const std::exception &error) {
        failure = Utf8(error.what());
    }
    if (!failure.empty()) {
        wxMessageDialog(parent, "The frontend could not be built. " + failure, title, wxOK | wxICON_ERROR)
            .ShowModal();
        return !builds.empty();
    }

    // What became of each version.
    const std::size_t done = std::count_if(builds.begin(), builds.end(), [](const core::VersionBuild &build) {
        return build.outcome == core::VersionBuild::Outcome::Built;
    });
    wxString report;
    for (const core::VersionBuild &build : builds) {
        report += Utf8(build.version.toString()) + ": " + Utf8(core::describe(build)) + "\n";
        for (const core::ImplementStep &step : build.steps)
            report += "    " + Utf8(step.benchmark.title) + ": " + Utf8(core::describe(step)) + "\n";
        if (!build.problem.empty() && build.outcome != core::VersionBuild::Outcome::Skipped &&
            build.outcome != core::VersionBuild::Outcome::Failed)
            report += "    " + Utf8(build.problem) + "\n";
    }
    if (builds.size() < chosen.size())
        report += wxString::Format("\n%zu version%s not started.\n", chosen.size() - builds.size(),
                                   chosen.size() - builds.size() == 1 ? "" : "s");
    report += "\nDone is not marked: review the work, then mark the benchmarks yourself. What the agent did is in "
              "the Agent Log.";
    const bool all = done == chosen.size();
    wxMessageDialog summary(parent,
                            all ? wxString::Format("The frontend is built for %zu backend version%s.", done,
                                                   done == 1 ? "" : "s")
                                : wxString::Format("%zu of %zu versions built.", done, chosen.size()),
                            title, wxOK | (all ? wxICON_INFORMATION : wxICON_WARNING));
    summary.SetExtendedMessage(report);
    summary.ShowModal();
    return !builds.empty();
}
