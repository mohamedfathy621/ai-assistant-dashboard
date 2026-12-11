#include "ui/WriteTests.h"

#include "core/TestWriter.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"

#include <wx/checklst.h>
#include <wx/wx.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stdexcept>

namespace fs = std::filesystem;

namespace {

constexpr int ID_REVISE = wxID_REDO;

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

// The files the agent wrote, and what the user chose.
struct Review {
    std::vector<core::TestFile> files;
    std::vector<bool> chosen;
    std::vector<bool> exists;
    std::string notes;
    wxString feedback;
};

Review MakeReview(const core::Project &project, const core::TestProposal &proposal)
{
    Review review;
    review.files = proposal.files;
    review.notes = proposal.notes;
    for (const core::TestFile &file : review.files) {
        std::error_code ec;
        const bool exists = fs::exists(project.root() / fs::path(std::u8string(file.test.file.begin(),
                                                                               file.test.file.end())), ec);
        review.exists.push_back(exists);
        review.chosen.push_back(!exists);
    }
    return review;
}

class ReviewDialog : public wxDialog
{
public:
    ReviewDialog(wxWindow *parent, const Review &review, const std::vector<core::Benchmark> &benchmarks)
        : wxDialog(parent, wxID_ANY, "Review tests", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kTestsReviewName),
          m_review(review), m_benchmarks(benchmarks)
    {
        auto *intro = new wxStaticText(
            this, wxID_ANY,
            "Tick the files to write. Nothing is saved until you press Write, and files that exist are never "
            "overwritten. Each file's command runs, in the project folder, when you press Run Tests in the Plans "
            "panel: check that you are happy to run it.");
        intro->Wrap(FromDIP(760));

        wxArrayString names;
        for (std::size_t i = 0; i < m_review.files.size(); ++i)
            names.Add(Utf8(m_review.files[i].test.file) + (m_review.exists[i] ? " (exists)" : ""));
        m_list = new wxCheckListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(250, 360)), names, 0,
                                    wxDefaultValidator, "test-files");
        for (std::size_t i = 0; i < m_review.files.size(); ++i)
            m_list->Check(static_cast<unsigned>(i), m_review.chosen[i]);

        m_checks = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "test-metrics");
        m_command = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                   "test-command");
        m_content = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(500, 260)),
                                   wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxHSCROLL, wxDefaultValidator,
                                   "test-content");
        m_content->SetFont(wxFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE)));

        auto *right = new wxBoxSizer(wxVERTICAL);
        right->Add(m_checks, wxSizerFlags().Expand());
        right->Add(new wxStaticText(this, wxID_ANY, "Command:"), wxSizerFlags().Border(wxTOP, FromDIP(8)));
        right->Add(m_command, wxSizerFlags().Expand().Border(wxTOP, FromDIP(2)));
        right->Add(m_content, wxSizerFlags(1).Expand().Border(wxTOP, FromDIP(8)));
        auto *middle = new wxBoxSizer(wxHORIZONTAL);
        middle->Add(m_list, wxSizerFlags().Expand());
        middle->Add(right, wxSizerFlags(1).Expand().Border(wxLEFT, FromDIP(10)));

        m_feedback = new wxTextCtrl(this, wxID_ANY, m_review.feedback, wxDefaultPosition, FromDIP(wxSize(-1, 52)),
                                    wxTE_MULTILINE, wxDefaultValidator, "feedback");
        auto *revise = new wxButton(this, ID_REVISE, "Ask for Changes");
        m_write = new wxButton(this, wxID_OK, "Write", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                               "write-tests");
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(revise);
        buttons->AddStretchSpacer();
        buttons->Add(m_write, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        if (!m_review.notes.empty()) {
            auto *notes = new wxStaticText(this, wxID_ANY, "Notes: " + Utf8(m_review.notes), wxDefaultPosition,
                                           wxDefaultSize, 0, "test-notes");
            notes->Wrap(FromDIP(760));
            sizer->Add(notes, wide);
        }
        sizer->Add(middle, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(new wxStaticText(this, wxID_ANY, "Want the agent to change something? Describe it here, then "
                                                    "press Ask for Changes:"),
                   wide);
        sizer->Add(m_feedback, wide);
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        m_list->Bind(wxEVT_LISTBOX, [this](wxCommandEvent &) { ShowFile(); });
        m_list->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent &event) {
            const unsigned item = static_cast<unsigned>(event.GetInt());
            if (m_review.exists[item] && m_list->IsChecked(item)) {
                m_list->Check(item, false); // never overwritten
                wxBell();
            }
            UpdateWrite();
        });
        m_command->Bind(wxEVT_TEXT, [this](wxCommandEvent &) {
            if (m_shown < m_review.files.size())
                m_review.files[m_shown].test.command = m_command->GetValue().Trim().Trim(false).utf8_string();
            UpdateWrite();
        });
        revise->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(ID_REVISE); });
        revise->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) {
            event.Enable(!m_feedback->GetValue().Trim().empty());
        });
        if (!m_review.files.empty()) {
            m_list->SetSelection(0);
            ShowFile();
        }
        UpdateWrite();
    }

    // The choices made, to keep them when the dialog is shown again.
    Review Read() const
    {
        Review review = m_review;
        for (std::size_t i = 0; i < review.files.size(); ++i)
            review.chosen[i] = m_list->IsChecked(static_cast<unsigned>(i));
        review.feedback = m_feedback->GetValue();
        return review;
    }

private:
    void ShowFile()
    {
        const int item = m_list->GetSelection();
        if (item == wxNOT_FOUND)
            return;
        m_shown = static_cast<std::size_t>(item);
        const core::TestFile &file = m_review.files[m_shown];
        wxString checks;
        for (const core::MetricRef &ref : file.test.metrics) {
            const auto benchmark = std::find_if(m_benchmarks.begin(), m_benchmarks.end(),
                                                [&](const core::Benchmark &b) { return b.id == ref.benchmark; });
            checks += wxString::FromUTF8("\n\xE2\x80\xA2 ") +
                      (benchmark != m_benchmarks.end() ? Utf8(benchmark->title) + ": " : wxString()) + Utf8(ref.metric);
        }
        m_checks->SetLabel(checks.empty() ? wxString("Checks no success metric, so running it changes nothing.")
                                          : "Passing marks these met:" + checks);
        m_command->ChangeValue(Utf8(file.test.command));
        m_content->ChangeValue(Utf8(file.content));
        Layout();
    }

    void UpdateWrite()
    {
        unsigned count = 0;
        bool commands = true;
        for (std::size_t i = 0; i < m_review.files.size(); ++i) {
            if (m_list->IsChecked(static_cast<unsigned>(i))) {
                ++count;
                commands = commands && !m_review.files[i].test.command.empty();
            }
        }
        m_write->SetLabel(wxString::Format("Write %u File%s", count, count == 1 ? "" : "s"));
        m_write->Enable(count > 0 && commands);
        Layout();
    }

    Review m_review;
    const std::vector<core::Benchmark> &m_benchmarks;
    std::size_t m_shown = 0;
    wxCheckListBox *m_list;
    wxStaticText *m_checks;
    wxTextCtrl *m_command;
    wxTextCtrl *m_content;
    wxTextCtrl *m_feedback;
    wxButton *m_write;
};

class Session
{
public:
    Session(wxWindow *parent, AgentBar &agentBar, const core::Project &project, bool allowReading)
        : m_parent(parent), m_agentBar(agentBar), m_project(project),
          m_name(wxString::FromUTF8(agentBar.GetAgent().name())),
          m_writer(agentBar.GetAgent(), project.root(), allowReading, agentBar.GetModel())
    {
    }

    bool Run(const std::string &instructions, core::Plan &plan, const std::vector<core::Benchmark> &benchmarks)
    {
        const auto first =
            Ask([&](std::stop_token stop) { return m_writer.start(instructions, plan, benchmarks, stop); });
        if (!first)
            return false;
        Review review = MakeReview(m_project, *first);
        while (true) {
            ReviewDialog dialog(m_parent, review, benchmarks);
            const int choice = dialog.ShowModal();
            review = dialog.Read();
            if (choice == wxID_OK) {
                std::vector<core::TestFile> chosen;
                for (std::size_t i = 0; i < review.files.size(); ++i) {
                    if (review.chosen[i])
                        chosen.push_back(review.files[i]);
                }
                try {
                    core::writeTests(m_project, plan, chosen);
                } catch (const std::runtime_error &error) {
                    wxMessageDialog(m_parent, wxString("No tests were written. ") + Utf8(error.what()),
                                    "Write tests", wxOK | wxICON_ERROR)
                        .ShowModal();
                    review = Recheck(review);
                    continue;
                }
                for (const core::TestFile &file : chosen)
                    m_agentBar.Report(core::LogKind::Info,
                                      "Wrote " + file.test.file + " for the plan \"" + plan.title + "\".");
                return true;
            }
            if (choice == ID_REVISE) {
                // If this fails or is cancelled, the current files are shown again.
                const std::string wanted = review.feedback.utf8_string();
                const auto revised = Ask([&](std::stop_token stop) { return m_writer.revise(wanted, stop); });
                if (revised)
                    review = MakeReview(m_project, *revised);
                continue;
            }
            wxMessageDialog discard(m_parent, "Discard these tests?", "Review tests",
                                    wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
            discard.SetYesNoLabels("Discard", "Keep Reviewing");
            if (discard.ShowModal() == wxID_YES)
                return false;
        }
    }

private:
    using Step = std::function<core::TestProposal(std::stop_token)>;

    // Files may have been created meanwhile: those are left out.
    Review Recheck(const Review &review)
    {
        core::TestProposal proposal;
        proposal.files = review.files;
        proposal.notes = review.notes;
        Review checked = MakeReview(m_project, proposal);
        for (std::size_t i = 0; i < checked.files.size(); ++i)
            checked.chosen[i] = review.chosen[i] && !checked.exists[i];
        checked.feedback = review.feedback;
        return checked;
    }

    std::optional<core::TestProposal> Ask(const Step &step)
    {
        auto proposal = RunStep(step);
        while (proposal && !proposal->questions.empty()) {
            const auto answers = AskAnswers(m_parent, m_name, proposal->questions);
            if (!answers)
                return std::nullopt;
            proposal = RunStep([&](std::stop_token stop) { return m_writer.answer(*answers, stop); });
        }
        return proposal;
    }

    std::optional<core::TestProposal> RunStep(const Step &step)
    {
        core::TestProposal proposal;
        if (!RunAgentWork(m_parent, m_agentBar, "Write tests",
                          m_name + " is writing the tests. This can take a few minutes.",
                          [&](std::stop_token stop) { proposal = step(stop); }))
            return std::nullopt;
        return proposal;
    }

    wxWindow *m_parent;
    AgentBar &m_agentBar;
    const core::Project &m_project;
    wxString m_name;
    core::TestWriter m_writer;
};

} // namespace

bool WriteTests(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const std::string &instructions,
                core::Plan &plan, const std::vector<core::Benchmark> &benchmarks, bool &allowReading)
{
    if (benchmarks.empty()) {
        wxMessageDialog(parent, "The plan has no benchmarks to test. Add some, or accept the changes in its details.",
                        "Write tests", wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    if (!agentBar.EnsureReady())
        return false;
    const wxString text = wxString::FromUTF8(agentBar.GetAgent().name()) + " will write test files for the plan \"" +
                          Utf8(plan.title) +
                          "\": tests that check its benchmarks' success metrics, and a command to run each. It "
                          "receives the plan, its benchmarks, this version's instructions, and your answers and "
                          "feedback. It cannot write files itself: you review them, and only new files are written. "
                          "Allowing it to read the project helps it fit the tests to it.";
    if (!AskToStart(parent, agentBar.GetAgent(), "Write tests", text, "Write Tests", allowReading))
        return false;
    return Session(parent, agentBar, project, allowReading).Run(instructions, plan, benchmarks);
}
