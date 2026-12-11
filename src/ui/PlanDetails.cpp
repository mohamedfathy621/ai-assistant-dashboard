#include "ui/PlanDetails.h"

#include <wx/treectrl.h>
#include <wx/wx.h>

namespace {

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

// Between a benchmark and what became of it.
wxString Dash()
{
    return wxString::FromUTF8("  \xE2\x80\x94  ");
}

class DetailsDialog : public wxDialog
{
public:
    DetailsDialog(wxWindow *parent, const core::Project &project, const core::Plan &plan,
                  const core::BenchmarkTable &table, const std::string &tableError)
        : wxDialog(parent, wxID_ANY, "Plan details", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kPlanDetailsName)
    {
        auto *title = new wxStaticText(this, wxID_ANY, Utf8(plan.title));
        title->SetFont(title->GetFont().Scaled(1.2f).Bold());
        const wxString scope = plan.allBenchmarks ? "all of its benchmarks"
                                                  : wxString::Format("%zu of its benchmarks", plan.benchmarks.size());
        const wxString file =
            core::PlanStore(project).textFile(plan).lexically_relative(project.root()).wstring();
        auto *about = new wxStaticText(this, wxID_ANY,
                                       "A plan for " + plan.version.toString() + ", for " + scope + ". Saved in " +
                                           file + ".");

        const core::PlanCheck check = core::checkPlan(plan, table);
        wxString status;
        if (!plan.error.empty())
            status = Utf8(plan.error);
        else if (!tableError.empty())
            status = Utf8(tableError);
        else if (check.upToDate())
            status = "Up to date: its benchmarks are as they were when it was written.";
        else
            status = Utf8(check.summary()) + " since it was written. Accept the changes once the plan suits the "
                                             "benchmarks as they are now, or ask the agent to change the plan.";
        m_canAccept = plan.error.empty() && tableError.empty() && !check.upToDate();
        auto *statusText = new wxStaticText(this, wxID_ANY, status, wxDefaultPosition, wxDefaultSize, 0, "plan-status");
        statusText->Wrap(FromDIP(560));

        m_tree = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(560, 300)),
                                wxTR_HIDE_ROOT | wxTR_HAS_BUTTONS | wxTR_NO_LINES | wxTR_FULL_ROW_HIGHLIGHT,
                                wxDefaultValidator, "plan-benchmarks");
        Fill(check);

        auto *accept = new wxButton(this, wxID_APPLY, "Accept Changes");
        accept->SetName("accept-changes");
        accept->SetToolTip("Take the benchmarks as they are now. The plan's text stays as it is.");
        accept->Enable(m_canAccept);
        auto *open = new wxButton(this, wxID_OPEN, "Open Plan...");
        open->SetName("open-plan-text");
        auto *close = new wxButton(this, wxID_CANCEL, "Close");
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(accept);
        buttons->AddStretchSpacer();
        buttons->Add(open, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(close);

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(title, wide);
        sizer->Add(about, wide);
        sizer->Add(statusText, wide);
        sizer->Add(m_tree, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        accept->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_APPLY); });
        open->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OPEN); });
    }

    wxTreeCtrl *GetTree() const { return m_tree; }

private:
    void AddMetrics(const wxTreeItemId &parent, const core::Benchmark &benchmark)
    {
        for (const core::Metric &metric : benchmark.metrics)
            m_tree->AppendItem(parent, wxString::FromUTF8(metric.met ? "\xE2\x98\x91 " : "\xE2\x98\x90 ") +
                                           Utf8(metric.text));
    }

    void Fill(const core::PlanCheck &check)
    {
        const wxTreeItemId root = m_tree->AddRoot("");
        for (const core::PlanLink &link : check.links) {
            if (link.state == core::LinkState::Missing) {
                const wxTreeItemId item =
                    m_tree->AppendItem(root, Utf8(link.planned.title) + Dash() + "Missing: no longer a benchmark");
                m_tree->SetItemTextColour(item, wxColour(225, 70, 70));
                for (const std::string &metric : link.planned.metrics)
                    m_tree->AppendItem(item, Utf8(metric));
                continue;
            }
            const core::Benchmark &current = *link.current;
            const bool edited = link.state == core::LinkState::Edited;
            wxString text = Utf8(current.title);
            if (current.done)
                text += " (done)";
            if (edited)
                text += Dash() + "Edited";
            const wxTreeItemId item = m_tree->AppendItem(root, text);
            if (edited) {
                m_tree->SetItemTextColour(item, wxColour(235, 165, 30));
                for (const std::string &change : core::changesOf(link.planned, current))
                    m_tree->SetItemTextColour(m_tree->AppendItem(item, Utf8(change)), wxColour(235, 165, 30));
            }
            AddMetrics(item, current);
        }
        for (const core::Benchmark &benchmark : check.added) {
            const wxTreeItemId item = m_tree->AppendItem(root, Utf8(benchmark.title) + Dash() + "New: not in the plan yet");
            m_tree->SetItemTextColour(item, wxColour(70, 140, 220));
            AddMetrics(item, benchmark);
        }
        if (!m_tree->HasChildren(root))
            m_tree->AppendItem(root, "No benchmarks.");
        m_tree->ExpandAll();
    }

    wxTreeCtrl *m_tree;
    bool m_canAccept = false;
};

} // namespace

DetailsChoice ShowPlanDetails(wxWindow *parent, const core::Project &project, const core::BenchmarkFile &file,
                              core::Plan &plan)
{
    while (true) {
        DetailsDialog dialog(parent, project, plan, file.table(plan.version), file.error());
        const int choice = dialog.ShowModal();
        if (choice == wxID_OPEN)
            return DetailsChoice::Open;
        if (choice != wxID_APPLY)
            return DetailsChoice::Close;
        core::Plan accepted = plan;
        core::acceptChanges(accepted, file.table(plan.version));
        try {
            core::PlanStore(project).save(accepted);
            plan = accepted;
        } catch (const std::runtime_error &error) {
            wxMessageDialog(parent, wxString("The plan was not saved. ") + error.what(), "Plan details",
                            wxOK | wxICON_ERROR)
                .ShowModal();
        }
    }
}
