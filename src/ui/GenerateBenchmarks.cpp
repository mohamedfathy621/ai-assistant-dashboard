#include "ui/GenerateBenchmarks.h"

#include "core/BenchmarkGenerator.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"

#include <wx/scrolwin.h>
#include <wx/wx.h>

#include <algorithm>
#include <optional>

namespace {

constexpr int kWidth = 560;

std::string textOf(const wxTextCtrl *field)
{
    return field->GetValue().Trim().Trim(false).utf8_string();
}

struct Review {
    std::vector<core::Benchmark> benchmarks;
    std::vector<bool> wanted;
    wxString feedback;

    explicit Review(std::vector<core::Benchmark> list) : benchmarks(std::move(list)), wanted(benchmarks.size(), true) {}

    std::vector<core::Benchmark> Select(bool which) const
    {
        std::vector<core::Benchmark> result;
        for (std::size_t i = 0; i < benchmarks.size(); ++i) {
            if (wanted[i] == which)
                result.push_back(benchmarks[i]);
        }
        return result;
    }
};

constexpr int ID_REVISE = wxID_REDO;

class ReviewDialog : public wxDialog
{
public:
    ReviewDialog(wxWindow *parent, const Review &review, const GenerateRequest &request)
        : wxDialog(parent, wxID_ANY, "Review benchmarks", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_replacing(!request.replacing.empty())
    {
        auto *intro = new wxStaticText(this, wxID_ANY, "Untick the benchmarks you do not want. Nothing is saved yet.");

        auto *list = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(kWidth + 50, 320)),
                                          wxVSCROLL | wxBORDER_THEME);
        auto *rows = new wxFlexGridSizer(2, FromDIP(4), FromDIP(4));
        rows->AddGrowableCol(1);
        for (std::size_t i = 0; i < review.benchmarks.size(); ++i) {
            auto *check = new wxCheckBox(list, wxID_ANY, "");
            check->SetValue(review.wanted[i]);
            check->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent &) { UpdateAddButton(); });
            m_checks.push_back(check);
            auto *title = new wxStaticText(list, wxID_ANY, "");
            title->SetFont(title->GetFont().Bold());
            title->SetLabelText(wxString::FromUTF8(review.benchmarks[i].title));
            title->Wrap(FromDIP(kWidth));
            auto *metric = new wxStaticText(list, wxID_ANY, "");
            wxString metrics;
            for (const core::Metric &item : review.benchmarks[i].metrics)
                metrics += (metrics.empty() ? "" : "\n") + wxString::FromUTF8("\xE2\x80\xA2 " + item.text);
            metric->SetLabelText(metrics);
            metric->Wrap(FromDIP(kWidth));
            rows->Add(check, wxSizerFlags().Border(wxLEFT | wxTOP, FromDIP(8)));
            rows->Add(title, wxSizerFlags().Border(wxTOP, FromDIP(8)));
            rows->AddSpacer(0);
            rows->Add(metric, wxSizerFlags().Border(wxBOTTOM, FromDIP(6)));
        }
        list->SetSizer(rows);
        list->SetScrollRate(0, FromDIP(12));
        list->FitInside();

        m_feedback = new wxTextCtrl(this, wxID_ANY, review.feedback, wxDefaultPosition, FromDIP(wxSize(-1, 64)),
                                    wxTE_MULTILINE, wxDefaultValidator, "feedback");
        m_revise = new wxButton(this, ID_REVISE, "Ask for Changes");
        m_add = new wxButton(this, wxID_OK, "Add 00 Benchmarks");
        auto *cancel = new wxButton(this, wxID_CANCEL);

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(m_revise);
        buttons->AddStretchSpacer();
        buttons->Add(m_add, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(cancel);
        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        if (const wxString note = ReplacingNote(request); !note.empty()) {
            auto *text = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, kReplacingNoteName);
            text->SetLabelText(note);
            text->Wrap(FromDIP(kWidth + 50));
            sizer->Add(text, wide);
        }
        sizer->Add(list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(new wxStaticText(this, wxID_ANY, "Want something changed? Describe it here, then press Ask for Changes:"),
                   wide);
        sizer->Add(m_feedback, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        m_revise->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(ID_REVISE); });
        m_revise->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!textOf(m_feedback).empty()); });
        UpdateAddButton();
    }

    void Read(Review &review) const
    {
        for (std::size_t i = 0; i < m_checks.size(); ++i)
            review.wanted[i] = m_checks[i]->GetValue();
        review.feedback = m_feedback->GetValue();
    }

private:
    // What the plan loses, and what it keeps, when the new benchmarks are added.
    static wxString ReplacingNote(const GenerateRequest &request)
    {
        wxString note;
        bool checked = false;
        const wxString bullet = wxString::FromUTF8("\n\xE2\x80\xA2 ");
        if (!request.replacing.empty()) {
            note = "Adding these replaces the plan's benchmarks, which are deleted:";
            for (const core::Benchmark &benchmark : request.replacing) {
                wxString state;
                if (benchmark.done)
                    state = " (done)";
                else if (benchmark.metricsMet())
                    state = " (met)";
                else if (std::any_of(benchmark.metrics.begin(), benchmark.metrics.end(),
                                     [](const core::Metric &metric) { return metric.met; }))
                    state = " (partly met)";
                checked = checked || !state.empty();
                note += bullet + wxString::FromUTF8(benchmark.title) + state;
            }
            if (checked)
                note += "\nTheir Met and Done checks are lost.";
        }
        if (!request.keeping.empty()) {
            note += wxString(note.empty() ? "" : "\n") +
                    "These stay, because another plan uses them too, but are no longer this plan's:";
            for (const core::Benchmark &benchmark : request.keeping)
                note += bullet + wxString::FromUTF8(benchmark.title);
        }
        return note;
    }

    void UpdateAddButton()
    {
        const auto count = std::count_if(m_checks.begin(), m_checks.end(), [](auto *check) { return check->GetValue(); });
        if (m_replacing)
            m_add->SetLabel(wxString::Format(count == 1 ? "Replace with %d Benchmark" : "Replace with %d Benchmarks",
                                             static_cast<int>(count)));
        else
            m_add->SetLabel(wxString::Format(count == 1 ? "Add %d Benchmark" : "Add %d Benchmarks", static_cast<int>(count)));
        m_add->Enable(count > 0);
    }

    bool m_replacing;
    std::vector<wxCheckBox *> m_checks;
    wxTextCtrl *m_feedback;
    wxButton *m_revise;
    wxButton *m_add;
};

class Session
{
public:
    Session(wxWindow *parent, AgentBar &agentBar, const GenerateRequest &request, bool allowReading)
        : m_parent(parent), m_agentBar(agentBar), m_request(request),
          m_name(wxString::FromUTF8(agentBar.GetAgent().name())),
          m_generator(agentBar.GetAgent(), request.folder, allowReading, agentBar.GetModel())
    {
    }

    void Run(const std::function<wxString(const std::vector<core::Benchmark> &)> &accept)
    {
        const auto first = Ask([this](std::stop_token stop) {
            return m_request.plan.empty()
                       ? m_generator.start(m_request.instructions, m_request.existing, stop)
                       : m_generator.fromPlan(m_request.instructions, m_request.plan, m_request.existing, stop);
        });
        if (!first)
            return;

        Review review(first->benchmarks);
        while (true) {
            ReviewDialog dialog(m_parent, review, m_request);
            const int choice = dialog.ShowModal();
            dialog.Read(review);
            if (choice == wxID_OK) {
                const wxString error = accept(review.Select(true));
                if (error.empty())
                    return;
                wxMessageDialog(m_parent, error, "Benchmarks not added", wxOK | wxICON_ERROR).ShowModal();
            } else if (choice == ID_REVISE) {
                // If this fails or is cancelled, the current list is shown again.
                const auto revised = Ask([&](std::stop_token stop) {
                    return m_generator.revise(review.feedback.utf8_string(), review.Select(false), stop);
                });
                if (revised)
                    review = Review(revised->benchmarks);
            } else {
                wxMessageDialog discard(m_parent, "Discard these suggestions?", "Review benchmarks",
                                        wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
                discard.SetYesNoLabels("Discard", "Keep Reviewing");
                if (discard.ShowModal() == wxID_YES)
                    return;
            }
        }
    }

private:
    using Step = std::function<core::Proposal(std::stop_token)>;

    // Runs a step and answers any questions until there are benchmarks.
    std::optional<core::Proposal> Ask(const Step &step)
    {
        auto proposal = RunStep(step);
        while (proposal && !proposal->questions.empty()) {
            const auto answers = AskAnswers(m_parent, m_name, proposal->questions);
            if (!answers)
                return std::nullopt;
            proposal = RunStep([&](std::stop_token stop) { return m_generator.answer(*answers, stop); });
        }
        return proposal;
    }

    std::optional<core::Proposal> RunStep(const Step &step)
    {
        core::Proposal proposal;
        if (!RunAgentWork(m_parent, m_agentBar, "Generate benchmarks",
                          m_name + " is working on the benchmarks. This can take a minute or two.",
                          [&](std::stop_token stop) { proposal = step(stop); }))
            return std::nullopt;
        return proposal;
    }

    wxWindow *m_parent;
    AgentBar &m_agentBar;
    const GenerateRequest &m_request;
    wxString m_name;
    core::BenchmarkGenerator m_generator;
};

} // namespace

void GenerateBenchmarks(wxWindow *parent, AgentBar &agentBar, const GenerateRequest &request, bool &allowReading,
                        const std::function<wxString(const std::vector<core::Benchmark> &)> &accept)
{
    if (!agentBar.EnsureReady())
        return;
    const wxString agent = wxString::FromUTF8(agentBar.GetAgent().name());
    const wxString text =
        request.plan.empty()
            ? agent + " will suggest benchmarks for " + request.version +
                  ". It receives this version's instructions and existing benchmarks, and your answers and "
                  "feedback. You review everything before it is added."
            : agent + " will suggest benchmarks for the work in the plan \"" +
                  wxString::FromUTF8(request.planTitle) + "\" (" + request.version +
                  "). It receives the plan, this version's instructions and existing benchmarks, and your answers "
                  "and feedback. You review everything before it is added, and what you add is linked to the plan" +
                  (request.replacing.empty() && request.keeping.empty()
                       ? wxString(".")
                       : wxString(", in place of the benchmarks it has now."));
    if (!AskToStart(parent, agentBar.GetAgent(), "Generate benchmarks", text, "Generate", allowReading))
        return;
    Session(parent, agentBar, request, allowReading).Run(accept);
}
