#include "ui/PlansPanel.h"

#include "core/Implementer.h"

#include "ui/PlanDetails.h"
#include "ui/ProjectPage.h"

#include <wx/dataview.h>
#include <wx/wrapsizer.h>
#include <wx/wx.h>

#include <algorithm>

PlansPanel::PlansPanel(wxWindow *parent, std::function<void()> onHide)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL, "plans-panel")
{
    auto *title = new wxStaticText(this, wxID_ANY, "Plans");
    title->SetFont(title->GetFont().Bold());
    auto *hide = new wxButton(this, wxID_ANY, wxString::FromUTF8("\xC2\xBB"), wxDefaultPosition, wxDefaultSize,
                              wxBU_EXACTFIT, wxDefaultValidator, "hide-plans");
    hide->SetToolTip("Hide the plans");
    m_project = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                 wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_MIDDLE);
    m_project->SetForegroundColour(wxColour(150, 150, 150));

    m_list = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE | wxDV_ROW_LINES);
    m_list->SetName("plans-list");
    m_list->AppendTextColumn("Plan", wxDATAVIEW_CELL_INERT, FromDIP(120), wxALIGN_LEFT, wxDATAVIEW_COL_RESIZABLE);
    m_list->AppendTextColumn("Version", wxDATAVIEW_CELL_INERT, FromDIP(58), wxALIGN_LEFT, wxDATAVIEW_COL_RESIZABLE);
    m_list->AppendTextColumn("For", wxDATAVIEW_CELL_INERT, FromDIP(40), wxALIGN_LEFT, wxDATAVIEW_COL_RESIZABLE);
    m_list->AppendTextColumn("Status", wxDATAVIEW_CELL_INERT, FromDIP(140), wxALIGN_LEFT,
                             wxDATAVIEW_COL_RESIZABLE);
    m_message = new wxStaticText(this, wxID_ANY, "");

    m_open = new wxButton(this, wxID_ANY, "Open...");
    m_open->SetName("open-plan");
    m_open->SetToolTip("Read and edit the plan, or ask the agent for changes");
    m_details = new wxButton(this, wxID_ANY, "Details...");
    m_details->SetName("plan-details");
    m_details->SetToolTip("See the benchmarks the plan is for, and what changed since it was written");
    m_generate = new wxButton(this, wxID_ANY, "Generate Benchmarks...");
    m_generate->SetName("plan-generate-benchmarks");
    m_generate->SetToolTip("Let the agent suggest benchmarks for the work in this plan");
    m_writeTests = new wxButton(this, wxID_ANY, "Write Tests...");
    m_writeTests->SetName("plan-write-tests");
    m_writeTests->SetToolTip("Let the agent write test files that check the plan's success metrics");
    m_runTests = new wxButton(this, wxID_ANY, "Run Tests");
    m_runTests->SetName("plan-run-tests");
    m_runTests->SetToolTip("Run the plan's tests, and mark the metrics they check as met or not");
    m_implement = new wxButton(this, wxID_ANY, "Implement...");
    m_implement->SetName("plan-implement");
    m_evaluate = new wxButton(this, wxID_ANY, "Evaluate...");
    m_evaluate->SetName("plan-evaluate");
    m_evaluate->SetToolTip("Let the agent read the project and judge which of the plan's metrics are met");
    m_delete = new wxButton(this, wxID_ANY, "Delete");
    m_delete->SetName("delete-plan");

    auto *header = new wxBoxSizer(wxHORIZONTAL);
    header->Add(title, wxSizerFlags().CenterVertical());
    header->AddStretchSpacer();
    header->Add(hide, wxSizerFlags().CenterVertical());
    auto *buttons = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES); // buttons keep their size
    for (wxButton *button :
         {m_open, m_details, m_generate, m_writeTests, m_runTests, m_evaluate, m_implement, m_delete})
        buttons->Add(button, wxSizerFlags().Border(wxRIGHT | wxBOTTOM, FromDIP(6)));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(header, wxSizerFlags().Expand().Border(wxALL, FromDIP(6)));
    sizer->Add(m_project, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6)));
    sizer->Add(m_list, wxSizerFlags(1).Expand());
    sizer->Add(m_message, wxSizerFlags().Expand().Border(wxALL, FromDIP(6)));
    sizer->Add(buttons, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(6)));
    SetSizer(sizer);

    hide->Bind(wxEVT_BUTTON, [onHide](wxCommandEvent &) {
        if (onHide)
            onHide();
    });
    // The status takes the width the other columns leave.
    m_list->Bind(wxEVT_SIZE, [this](wxSizeEvent &event) {
        event.Skip();
        int others = 0;
        for (unsigned i = 0; i + 1 < m_list->GetColumnCount(); ++i)
            others += m_list->GetColumn(i)->GetWidth();
        const int width = m_list->GetClientSize().x - others;
        m_list->GetColumn(m_list->GetColumnCount() - 1)->SetWidth(std::max(width, FromDIP(120)));
    });
    m_list->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent &) { UpdateButtons(); });
    m_list->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this](wxDataViewEvent &) { OpenSelected(); });
    m_open->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { OpenSelected(); });
    m_details->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { ShowDetails(); });
    m_generate->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { GenerateBenchmarks(); });
    m_writeTests->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { WriteTests(); });
    m_runTests->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { RunTests(); });
    m_implement->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Implement(); });
    m_evaluate->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Evaluate(); });
    m_delete->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { DeleteSelected(); });
    Reload();
}

void PlansPanel::ShowPage(ProjectPage *page)
{
    if (page == m_page)
        return;
    m_page = page;
    m_list->UnselectAll();
    Reload();
}

void PlansPanel::Reload()
{
    // Keep the selected plan selected.
    std::optional<std::pair<core::Version, std::string>> selected;
    if (const auto row = GetSelection())
        selected = {m_plans[*row].version, m_plans[*row].id};

    m_plans.clear();
    m_statuses.clear();
    m_list->DeleteAllItems();
    if (!m_page) {
        m_project->SetLabel("");
        m_message->SetLabel("Open a folder to see its plans.");
        UpdateButtons();
        return;
    }
    m_project->SetLabel(m_page->GetProject().root().wstring());
    try {
        m_plans = core::PlanStore(m_page->GetProject()).plans();
    } catch (const std::exception &error) {
        m_message->SetLabel(wxString("The plans could not be read. ") + error.what());
        UpdateButtons();
        return;
    }
    const core::BenchmarkFile &file = m_page->GetBenchmarkFile();
    for (const core::Plan &plan : m_plans) {
        wxString status;
        if (!plan.error.empty())
            status = "Details could not be read";
        else if (!file.error().empty())
            status = "Benchmarks could not be read";
        else {
            const core::BenchmarkTable table = file.table(plan.version);
            status = core::checkPlan(plan, table).summary();
            if (!core::benchmarksOf(plan, table).empty() && core::benchmarksToImplement(plan, table).empty())
                status += wxString::FromUTF8(" \xC2\xB7 all met");
        }
        const wxString scope = plan.allBenchmarks ? wxString("All") : wxString::Format("%zu", plan.benchmarks.size());
        if (!plan.tests.empty())
            status += wxString::FromUTF8(" \xC2\xB7 ") +
                      wxString::Format("%zu test%s", plan.tests.size(), plan.tests.size() == 1 ? "" : "s");
        m_list->AppendItem({wxVariant(wxString::FromUTF8(plan.title)), wxVariant(plan.version.toString()),
                            wxVariant(scope), wxVariant(status)});
        m_statuses.push_back(status);
    }
    for (std::size_t row = 0; selected && row < m_plans.size(); ++row) {
        if (m_plans[row].version == selected->first && m_plans[row].id == selected->second)
            Select(row);
    }
    m_message->SetLabel(m_plans.empty() ? "No plans yet. Press Generate Plan... under the benchmarks to write one."
                                        : "");
    m_message->Show(!m_message->GetLabel().empty());
    m_message->Wrap(std::max(GetClientSize().x - FromDIP(12), FromDIP(160)));
    UpdateButtons();
    Layout();
}

wxString PlansPanel::GetStatus(std::size_t index) const
{
    return index < m_statuses.size() ? m_statuses[index] : wxString();
}

std::optional<std::size_t> PlansPanel::GetSelection() const
{
    const int row = m_list->GetSelectedRow();
    if (row == wxNOT_FOUND || static_cast<std::size_t>(row) >= m_plans.size())
        return std::nullopt;
    return static_cast<std::size_t>(row);
}

void PlansPanel::Select(std::size_t index)
{
    if (index >= m_plans.size())
        return;
    m_list->SelectRow(static_cast<unsigned>(index));
    m_list->EnsureVisible(m_list->RowToItem(static_cast<int>(index)));
    UpdateButtons();
}

void PlansPanel::UpdateButtons()
{
    const bool selected = m_page && GetSelection().has_value();
    m_open->Enable(selected);
    m_details->Enable(selected);
    m_writeTests->Enable(selected && m_plans[*GetSelection()].error.empty());
    m_runTests->Enable(selected && !m_plans[*GetSelection()].tests.empty());
    // Not for a version that is done, whose benchmarks are locked.
    const auto row = GetSelection();
    m_generate->Enable(selected && m_page->GetBenchmarkFile().error().empty() &&
                       !m_page->GetBenchmarkFile().table(m_plans[*row].version).done);
    // Only while some of its benchmarks still have a metric not met.
    bool left = false;
    if (m_generate->IsEnabled() && m_plans[*row].error.empty()) {
        const core::Plan &plan = m_plans[*row];
        left = !core::benchmarksToImplement(plan, m_page->GetBenchmarkFile().table(plan.version)).empty();
    }
    m_implement->Enable(left);
    m_evaluate->Enable(m_generate->IsEnabled() && m_plans[*row].error.empty() &&
                       !core::benchmarksOf(m_plans[*row], m_page->GetBenchmarkFile().table(m_plans[*row].version))
                            .empty());
    m_implement->SetToolTip(selected && m_generate->IsEnabled() && !left
                                ? "Every benchmark of this plan is met, so there is nothing to implement"
                                : "Let the agent implement the plan: it changes the project's files and runs commands");
    m_delete->Enable(selected);
}

void PlansPanel::OpenSelected()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->OpenPlan(plan); // tells this panel when it was saved
    }
}

void PlansPanel::ShowDetails()
{
    const auto row = GetSelection();
    if (!row || !m_page)
        return;
    core::Plan plan = m_plans[*row];
    const DetailsChoice choice = ShowPlanDetails(this, m_page->GetProject(), m_page->GetBenchmarkFile(), plan);
    Reload(); // changes may have been accepted
    if (choice == DetailsChoice::Open)
        m_page->OpenPlan(plan);
}

void PlansPanel::GenerateBenchmarks()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->GenerateFromPlan(plan);
    }
}

void PlansPanel::WriteTests()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->WriteTests(plan);
    }
}

void PlansPanel::RunTests()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->RunTests(plan);
    }
}

void PlansPanel::Implement()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->ImplementPlan(plan);
    }
}

void PlansPanel::Evaluate()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->EvaluatePlan(plan);
    }
}

void PlansPanel::DeleteSelected()
{
    if (const auto row = GetSelection(); row && m_page) {
        const core::Plan plan = m_plans[*row];
        m_page->DeletePlan(plan);
    }
}
