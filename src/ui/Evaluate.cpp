#include "ui/Evaluate.h"

#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"

#include <wx/dataview.h>
#include <wx/wx.h>

#include <algorithm>

namespace {

enum Column { kApply, kBenchmark, kMetric, kNow, kAgent };

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

wxString MetText(bool met)
{
    return met ? "Met" : "Not met";
}

class ReviewDialog : public wxDialog
{
public:
    ReviewDialog(wxWindow *parent, const wxString &agent, const core::Evaluation &evaluation,
                 const std::vector<core::Benchmark> &benchmarks)
        : wxDialog(parent, wxID_ANY, "Review verdicts", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kVerdictsReviewName),
          m_evaluation(evaluation)
    {
        auto *intro = new wxStaticText(this, wxID_ANY,
                                       agent + " judged these success metrics from the project's files. Tick the "
                                               "verdicts to apply to the Met boxes; those that differ are ticked. "
                                               "Nothing changes until you press Apply, and Done is left to you.");
        intro->Wrap(FromDIP(760));

        m_list = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(780, 300)),
                                        wxDV_SINGLE | wxDV_ROW_LINES);
        m_list->SetName("verdicts");
        m_list->AppendToggleColumn("Apply", wxDATAVIEW_CELL_ACTIVATABLE, FromDIP(52), wxALIGN_CENTER);
        m_list->AppendTextColumn("Benchmark", wxDATAVIEW_CELL_INERT, FromDIP(170), wxALIGN_LEFT,
                                 wxDATAVIEW_COL_RESIZABLE);
        m_list->AppendTextColumn("Success metric", wxDATAVIEW_CELL_INERT, FromDIP(330), wxALIGN_LEFT,
                                 wxDATAVIEW_COL_RESIZABLE);
        m_list->AppendTextColumn("Now", wxDATAVIEW_CELL_INERT, FromDIP(70));
        m_list->AppendTextColumn("Agent says", wxDATAVIEW_CELL_INERT, FromDIP(80));

        for (const core::Verdict &verdict : m_evaluation.verdicts) {
            const auto benchmark = std::find_if(benchmarks.begin(), benchmarks.end(),
                                                [&](const core::Benchmark &b) { return b.id == verdict.benchmark; });
            bool now = false;
            wxString title;
            if (benchmark != benchmarks.end()) {
                title = Utf8(benchmark->title);
                for (const core::Metric &metric : benchmark->metrics)
                    now = now || (metric.text == verdict.metric && metric.met);
            }
            m_list->AppendItem({wxVariant(now != verdict.met), wxVariant(title), wxVariant(Utf8(verdict.metric)),
                                wxVariant(MetText(now)), wxVariant(MetText(verdict.met))});
        }

        // Metrics the agent gave no verdict for.
        wxString notJudged;
        for (const core::Benchmark &benchmark : benchmarks) {
            for (const core::Metric &metric : benchmark.metrics) {
                const bool judged = std::any_of(m_evaluation.verdicts.begin(), m_evaluation.verdicts.end(),
                                                [&](const core::Verdict &verdict) {
                                                    return verdict.benchmark == benchmark.id &&
                                                           verdict.metric == metric.text;
                                                });
                if (!judged)
                    notJudged += wxString::FromUTF8("\n\xE2\x80\xA2 ") + Utf8(benchmark.title) + ": " +
                                 Utf8(metric.text);
            }
        }

        m_reason = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(-1, 70)),
                                  wxTE_MULTILINE | wxTE_READONLY, wxDefaultValidator, "verdict-reason");
        m_apply = new wxButton(this, wxID_OK, "Apply", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                               "apply-verdicts");
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer();
        buttons->Add(m_apply, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        sizer->Add(m_list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(new wxStaticText(this, wxID_ANY, "Why:"), wide);
        sizer->Add(m_reason, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(14)));
        wxString notes = Utf8(m_evaluation.notes);
        if (!notJudged.empty())
            notes += (notes.empty() ? "" : "\n") + wxString("Not judged, so left as they are:") + notJudged;
        if (!notes.empty()) {
            auto *text = new wxStaticText(this, wxID_ANY, notes, wxDefaultPosition, wxDefaultSize, 0,
                                          "evaluate-notes");
            text->Wrap(FromDIP(760));
            sizer->Add(text, wide);
        }
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        m_list->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent &) { ShowReason(); });
        m_list->Bind(wxEVT_DATAVIEW_ITEM_VALUE_CHANGED, [this](wxDataViewEvent &) { UpdateApply(); });
        if (!m_evaluation.verdicts.empty()) {
            m_list->SelectRow(0);
            ShowReason();
        }
        UpdateApply();
    }

    std::vector<core::Verdict> Chosen() const
    {
        std::vector<core::Verdict> chosen;
        for (unsigned row = 0; row < m_evaluation.verdicts.size(); ++row) {
            if (m_list->GetToggleValue(row, kApply))
                chosen.push_back(m_evaluation.verdicts[row]);
        }
        return chosen;
    }

private:
    void UpdateApply()
    {
        const std::size_t count = Chosen().size();
        m_apply->SetLabel(count == 0 ? wxString("Apply") : wxString::Format("Apply %zu", count));
        m_apply->Enable(count > 0);
        Layout();
    }

    void ShowReason()
    {
        const int row = m_list->GetSelectedRow();
        if (row == wxNOT_FOUND || static_cast<std::size_t>(row) >= m_evaluation.verdicts.size())
            return;
        const std::string &reason = m_evaluation.verdicts[static_cast<std::size_t>(row)].reason;
        m_reason->ChangeValue(reason.empty() ? wxString("The agent gave no reason.") : Utf8(reason));
    }

    core::Evaluation m_evaluation;
    wxDataViewListCtrl *m_list;
    wxTextCtrl *m_reason;
    wxButton *m_apply;
};

} // namespace

bool EvaluatePlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const std::string &instructions,
                  const core::Plan &plan, const std::vector<core::Benchmark> &benchmarks,
                  const std::function<wxString(const std::vector<core::Verdict> &)> &apply)
{
    const wxString title = "Evaluate plan";
    std::size_t metrics = 0;
    for (const core::Benchmark &benchmark : benchmarks)
        metrics += benchmark.metrics.size();
    if (metrics == 0) {
        wxMessageDialog(parent, "The plan's benchmarks have no success metrics to evaluate.", title,
                        wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    if (!agentBar.EnsureReady())
        return false;
    core::Agent &agent = agentBar.GetAgent();
    const wxString name = Utf8(agent.name());
    wxMessageDialog ask(parent, wxString::Format("Let %s evaluate the plan \"%s\"?", name, Utf8(plan.title)), title,
                        wxYES_NO | wxICON_QUESTION);
    ask.SetExtendedMessage(wxString::Format(
        "It reads the project's files to judge which of the %zu success metric%s of the plan's benchmarks the "
        "project meets as it is now. It receives the plan, its benchmarks and this version's instructions. It "
        "cannot change files or run commands, and what it reads is sent to its provider. You review its verdicts "
        "before any Met box changes.",
        metrics, metrics == 1 ? "" : "s"));
    ask.SetYesNoLabels("Evaluate", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;

    core::Evaluator evaluator(agent, project.root(), agentBar.GetModel());
    core::Evaluation evaluation;
    if (!RunAgentWork(parent, agentBar, title, name + " is reading the project. This can take a few minutes.",
                      [&](std::stop_token stop) {
                          evaluation = evaluator.evaluate(instructions, plan, benchmarks, stop);
                      }))
        return false;

    ReviewDialog dialog(parent, name, evaluation, benchmarks);
    if (dialog.ShowModal() != wxID_OK)
        return false;
    const wxString error = apply(dialog.Chosen());
    if (error.empty())
        return true;
    wxMessageDialog(parent, error, title, wxOK | wxICON_ERROR).ShowModal();
    return false;
}
