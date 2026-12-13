#include "ui/BenchmarkPanel.h"

#include "core/Plans.h"

#include <wx/wx.h>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace {

enum Column : unsigned { kTitle, kMet, kFirstCheck };
constexpr unsigned kCheckWidth = 75;

core::Check checkOf(unsigned column)
{
    return static_cast<core::Check>(column - kFirstCheck);
}

// A row of the list: a benchmark, or one of its metrics.
struct Place {
    std::size_t row = 0;
    std::optional<std::size_t> metric;
};

// Items carry their place: the benchmark's row in the upper bits, and the
// metric's number plus one in the lower ones (zero for the benchmark itself).
constexpr unsigned kMetricBits = 16;

wxDataViewItem itemOf(std::size_t row, std::optional<std::size_t> metric)
{
    const std::uintptr_t id = ((row + 1) << kMetricBits) | (metric ? *metric + 1 : 0);
    return wxDataViewItem(reinterpret_cast<void *>(id));
}

std::optional<Place> placeOf(const wxDataViewItem &item)
{
    if (!item.IsOk())
        return std::nullopt;
    const auto id = reinterpret_cast<std::uintptr_t>(item.GetID());
    const std::size_t low = id & ((std::uintptr_t(1) << kMetricBits) - 1);
    Place place{(id >> kMetricBits) - 1, std::nullopt};
    if (low != 0)
        place.metric = low - 1;
    return place;
}

class BenchmarkDialog : public wxDialog
{
public:
    BenchmarkDialog(wxWindow *parent, const wxString &title, const core::Benchmark &benchmark)
        : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_rows(benchmark.metrics)
    {
        SetName("benchmark-dialog");
        m_title = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(benchmark.title));
        m_title->SetName("benchmark-title");
        m_title->SetMinSize(FromDIP(wxSize(480, -1)));

        // One editable row per metric.
        m_table = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(480, 160)),
                                         wxDV_SINGLE | wxDV_ROW_LINES);
        m_table->SetName("metrics-table");
        m_table->AppendTextColumn("Success metric", wxDATAVIEW_CELL_EDITABLE, FromDIP(460));
        for (const core::Metric &metric : m_rows)
            m_table->AppendItem({wxVariant(wxString::FromUTF8(metric.text))});

        m_add = new wxButton(this, wxID_ANY, "Add");
        m_remove = new wxButton(this, wxID_ANY, "Remove");
        m_up = new wxButton(this, wxID_ANY, "Move Up");
        m_down = new wxButton(this, wxID_ANY, "Move Down");
        m_add->SetName("add-metric");
        m_remove->SetName("remove-metric");
        m_up->SetName("metric-up");
        m_down->SetName("metric-down");
        auto *buttons = new wxBoxSizer(wxVERTICAL);
        for (wxButton *button : {m_add, m_remove, m_up, m_down})
            buttons->Add(button, wxSizerFlags().Expand().Border(wxBOTTOM, FromDIP(6)));
        auto *metrics = new wxBoxSizer(wxHORIZONTAL);
        metrics->Add(m_table, wxSizerFlags(1).Expand());
        metrics->Add(buttons, wxSizerFlags().Border(wxLEFT, FromDIP(8)));

        const auto label = wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
        const auto field = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(new wxStaticText(this, wxID_ANY, "Benchmark"), label);
        sizer->Add(m_title, field);
        sizer->Add(new wxStaticText(this, wxID_ANY,
                                    "Success metrics: how do you know it is met? Press Add for each one (optional)"),
                   label);
        sizer->Add(metrics, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(10)));
        sizer->Add(CreateButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Right().Border(wxALL, FromDIP(10)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        m_title->SetFocus();

        Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!Trimmed(m_title->GetValue()).empty()); },
             wxID_OK);
        // A metric still being typed counts when OK is pressed.
        Bind(wxEVT_BUTTON, [this](wxCommandEvent &event) {
            FinishEditing();
            event.Skip();
        }, wxID_OK);
        m_add->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { AddRow(); });
        m_remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { RemoveRow(); });
        m_up->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { MoveRow(-1); });
        m_down->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { MoveRow(+1); });
        m_table->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent &) { UpdateButtons(); });
        UpdateButtons();
    }

    // Metrics keep whether they are met, unless they were reworded.
    void Apply(core::Benchmark &benchmark) const
    {
        benchmark.title = Trimmed(m_title->GetValue());
        benchmark.metrics.clear();
        for (unsigned row = 0; row < m_rows.size(); ++row) {
            const std::string text = Trimmed(m_table->GetTextValue(row, 0));
            if (!text.empty())
                benchmark.metrics.push_back({text, m_rows[row].met && text == m_rows[row].text});
        }
        if (!benchmark.metricsMet())
            benchmark.set(core::Check::Done, false);
    }

private:
    static std::string Trimmed(wxString text)
    {
        return text.Trim().Trim(false).utf8_string();
    }

    void FinishEditing()
    {
        if (wxDataViewRenderer *renderer = m_table->GetColumn(0)->GetRenderer(); renderer->GetEditorCtrl())
            renderer->FinishEditing();
    }

    int SelectedRow() const
    {
        return m_table->GetSelectedRow();
    }

    void SelectRow(int row)
    {
        m_table->SelectRow(row);
        m_table->EnsureVisible(m_table->RowToItem(row));
        UpdateButtons();
    }

    void AddRow()
    {
        FinishEditing();
        m_rows.push_back({});
        m_table->AppendItem({wxVariant(wxString())});
        const int row = static_cast<int>(m_rows.size()) - 1;
        SelectRow(row);
        if (m_table->IsShownOnScreen())
            m_table->EditItem(m_table->RowToItem(row), m_table->GetColumn(0));
    }

    void RemoveRow()
    {
        FinishEditing();
        const int row = SelectedRow();
        if (row == wxNOT_FOUND)
            return;
        m_table->DeleteItem(row);
        m_rows.erase(m_rows.begin() + row);
        if (!m_rows.empty())
            SelectRow(std::min(row, static_cast<int>(m_rows.size()) - 1));
        UpdateButtons();
    }

    void MoveRow(int direction)
    {
        FinishEditing();
        const int row = SelectedRow();
        const int target = row + direction;
        if (row == wxNOT_FOUND || target < 0 || target >= static_cast<int>(m_rows.size()))
            return;
        const wxString moved = m_table->GetTextValue(row, 0);
        m_table->SetTextValue(m_table->GetTextValue(target, 0), row, 0);
        m_table->SetTextValue(moved, target, 0);
        std::swap(m_rows[row], m_rows[target]);
        SelectRow(target);
    }

    void UpdateButtons()
    {
        const int row = SelectedRow();
        const int count = static_cast<int>(m_rows.size());
        m_remove->Enable(row != wxNOT_FOUND);
        m_up->Enable(row != wxNOT_FOUND && row > 0);
        m_down->Enable(row != wxNOT_FOUND && row + 1 < count);
    }

    std::vector<core::Metric> m_rows; // the metrics as they were, in the table's order
    wxTextCtrl *m_title;
    wxDataViewListCtrl *m_table;
    wxButton *m_add;
    wxButton *m_remove;
    wxButton *m_up;
    wxButton *m_down;
};

} // namespace

// Benchmarks at the top level, each with its metrics underneath. Benchmarks
// show the three checks, and metrics their Met box.
class BenchmarkModel : public wxDataViewModel
{
public:
    explicit BenchmarkModel(BenchmarkPanel &panel) : m_panel(panel) {}

    wxDataViewItem GetParent(const wxDataViewItem &item) const override
    {
        const auto place = placeOf(item);
        return place && place->metric ? itemOf(place->row, std::nullopt) : wxDataViewItem();
    }

    bool IsContainer(const wxDataViewItem &item) const override
    {
        const auto place = placeOf(item);
        if (!place)
            return true;
        const core::Benchmark *benchmark = Find(place->row);
        return !place->metric && benchmark && !benchmark->metrics.empty();
    }

    bool HasContainerColumns(const wxDataViewItem &) const override { return true; }

    unsigned GetChildren(const wxDataViewItem &item, wxDataViewItemArray &children) const override
    {
        const auto place = placeOf(item);
        const auto &rows = m_panel.GetTable().benchmarks;
        if (!place) {
            for (std::size_t row = 0; row < rows.size(); ++row)
                children.push_back(itemOf(row, std::nullopt));
        } else if (const core::Benchmark *benchmark = Find(place->row); benchmark && !place->metric) {
            for (std::size_t metric = 0; metric < benchmark->metrics.size(); ++metric)
                children.push_back(itemOf(place->row, metric));
        }
        return static_cast<unsigned>(children.size());
    }

    bool HasValue(const wxDataViewItem &item, unsigned column) const override
    {
        const auto place = placeOf(item);
        if (!place || column == kTitle)
            return true;
        return column == kMet ? place->metric.has_value() : !place->metric;
    }

    void GetValue(wxVariant &value, const wxDataViewItem &item, unsigned column) const override
    {
        const auto place = placeOf(item);
        const core::Benchmark *benchmark = place ? Find(place->row) : nullptr;
        const core::Metric *metric =
            benchmark && place->metric && *place->metric < benchmark->metrics.size() ? &benchmark->metrics[*place->metric]
                                                                                     : nullptr;
        if (column == kTitle)
            value = wxString::FromUTF8(metric ? metric->text : benchmark && !place->metric ? benchmark->title : "");
        else if (column == kMet)
            value = metric && metric->met;
        else
            value = benchmark && !place->metric && benchmark->has(checkOf(column));
    }

    bool SetValue(const wxVariant &value, const wxDataViewItem &item, unsigned column) override
    {
        const auto place = placeOf(item);
        if (!place || column == kTitle)
            return false;
        // Saving can reload the table, which is not safe inside this callback.
        m_panel.CallAfter([&panel = m_panel, place = *place, column, checked = value.GetBool()] {
            if (column == kMet && place.metric)
                panel.SetMet(place.row, *place.metric, checked);
            else if (column >= kFirstCheck && !place.metric)
                panel.SetCheck(place.row, checkOf(column), checked);
        });
        return false;
    }

    bool IsEnabled(const wxDataViewItem &item, unsigned column) const override
    {
        if (column == kTitle)
            return true;
        const auto place = placeOf(item);
        const core::Benchmark *benchmark = place ? Find(place->row) : nullptr;
        if (!benchmark || !m_panel.IsEditable())
            return false;
        if (column == kMet)
            return place->metric && *place->metric < benchmark->metrics.size();
        return !place->metric && benchmark->canChange(checkOf(column));
    }

private:
    const core::Benchmark *Find(std::size_t row) const
    {
        const auto &rows = m_panel.GetTable().benchmarks;
        return row < rows.size() ? &rows[row] : nullptr;
    }

    BenchmarkPanel &m_panel;
};

BenchmarkPanel::BenchmarkPanel(wxWindow *parent, core::BenchmarkFile &file, std::function<void()> onChanged,
                               Actions actions)
    : wxPanel(parent), m_file(file), m_onChanged(std::move(onChanged)), m_actions(std::move(actions))
{
    m_generatePlan = new wxButton(this, wxID_ANY, "Generate Plan...");
    m_generatePlan->SetName("generate-plan");
    m_generate = new wxButton(this, wxID_ANY, "Generate...");
    m_add = new wxButton(this, wxID_ANY, "Add...");
    m_edit = new wxButton(this, wxID_ANY, "Edit...");
    m_delete = new wxButton(this, wxID_ANY, "Delete");
    m_deleteAll = new wxButton(this, wxID_ANY, "Delete All");
    m_deleteAll->SetName("delete-all-benchmarks");
    // Arrows, so that the row of buttons fits beside the plans.
    m_up = new wxButton(this, wxID_ANY, wxString::FromUTF8("\xE2\x96\xB2"), wxDefaultPosition,
                        FromDIP(wxSize(34, -1)), 0, wxDefaultValidator, "move-up");
    m_down = new wxButton(this, wxID_ANY, wxString::FromUTF8("\xE2\x96\xBC"), wxDefaultPosition,
                          FromDIP(wxSize(34, -1)), 0, wxDefaultValidator, "move-down");
    m_up->SetToolTip("Move Up");
    m_down->SetToolTip("Move Down");
    m_generate->SetName("generate-benchmarks");
    m_add->SetName("add-benchmark");
    m_edit->SetName("edit-benchmark");

    m_list = new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE | wxDV_ROW_LINES);
    m_list->SetName("benchmark-list");
    m_model = new BenchmarkModel(*this);
    m_list->AssociateModel(m_model);
    m_model->DecRef();
    m_list->AppendTextColumn("Benchmark and success metrics", kTitle, wxDATAVIEW_CELL_INERT, FromDIP(400));
    const char *const checks[] = {"Met", "Done", "Reviewed", "Merged"};
    for (unsigned i = 0; i < 4; ++i)
        m_list->AppendToggleColumn(checks[i], kMet + i, wxDATAVIEW_CELL_ACTIVATABLE, FromDIP(kCheckWidth),
                                   wxALIGN_CENTER, 0);

    m_message = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                 wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);

    auto *row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(new wxStaticText(this, wxID_ANY, "Benchmarks"), wxSizerFlags().CenterVertical());
    row->AddStretchSpacer();
    for (wxButton *button : {m_generate, m_add, m_edit, m_delete, m_deleteAll, m_up, m_down})
        row->Add(button, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(6)));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(row, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    sizer->Add(m_list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, FromDIP(8)));
    auto *bottom = new wxBoxSizer(wxHORIZONTAL);
    bottom->Add(m_message, wxSizerFlags(1).CenterVertical());
    bottom->Add(m_generatePlan, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(12)));
    sizer->Add(bottom, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    SetSizer(sizer);

    const auto onSelected = [this](wxButton *button, auto action) {
        button->Bind(wxEVT_BUTTON, [this, action](wxCommandEvent &) {
            if (const auto selected = GetSelectedRow())
                action(*selected);
        });
    };
    m_generate->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_actions.generate(); });
    m_generatePlan->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_actions.generatePlan(); });
    m_add->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { AskAdd(); });
    onSelected(m_edit, [this](std::size_t selected) { AskEdit(selected); });
    onSelected(m_delete, [this](std::size_t selected) { AskDelete(selected); });
    m_deleteAll->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { AskDeleteAll(); });
    onSelected(m_up, [this](std::size_t selected) { Move(selected, -1); });
    onSelected(m_down, [this](std::size_t selected) { Move(selected, +1); });
    // The text gets the spare width; the boxes stay narrow.
    m_list->Bind(wxEVT_SIZE, [this](wxSizeEvent &event) {
        event.Skip();
        const int text = std::max(m_list->GetClientSize().x - 4 * FromDIP(int(kCheckWidth)), FromDIP(200));
        m_list->GetColumn(kTitle)->SetWidth(text);
    });
    m_list->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent &) { UpdateButtons(); });
    // Remember which benchmarks are collapsed, so that reloading keeps them so.
    m_list->Bind(wxEVT_DATAVIEW_ITEM_COLLAPSED, [this](wxDataViewEvent &event) {
        const auto place = placeOf(event.GetItem());
        if (place && !place->metric && place->row < m_table.benchmarks.size())
            m_collapsed.insert(m_table.benchmarks[place->row].title);
    });
    m_list->Bind(wxEVT_DATAVIEW_ITEM_EXPANDED, [this](wxDataViewEvent &event) {
        const auto place = placeOf(event.GetItem());
        if (place && !place->metric && place->row < m_table.benchmarks.size())
            m_collapsed.erase(m_table.benchmarks[place->row].title);
    });
    m_list->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this](wxDataViewEvent &event) {
        const auto *column = event.GetDataViewColumn();
        if (column && column->GetModelColumn() >= kMet)
            return; // a quick second click on a box is not a request to edit
        CallAfter([this] {
            if (const auto selected = GetSelectedRow(); selected && IsEditable())
                AskEdit(*selected);
        });
    });
}

void BenchmarkPanel::ShowVersion(const core::Version &version)
{
    m_version = version;
    Reload();
}

void BenchmarkPanel::Reload()
{
    const auto selected = placeOf(m_list->GetSelection());
    const std::set<std::string> collapsed = m_collapsed; // rebuilding the list may report collapses
    m_table = m_file.table(m_version);
    m_model->Cleared();
    m_collapsed = collapsed;
    // Metrics show under their benchmark unless the user collapsed it.
    for (std::size_t row = 0; row < m_table.benchmarks.size(); ++row) {
        const core::Benchmark &benchmark = m_table.benchmarks[row];
        if (!benchmark.metrics.empty() && !m_collapsed.contains(benchmark.title))
            m_list->Expand(itemOf(row, std::nullopt));
    }
    if (selected && selected->row < m_table.benchmarks.size()) {
        const auto &metrics = m_table.benchmarks[selected->row].metrics;
        const bool metricShown = selected->metric && *selected->metric < metrics.size() &&
                                 m_list->IsExpanded(itemOf(selected->row, std::nullopt));
        const wxDataViewItem item = itemOf(selected->row, metricShown ? selected->metric : std::nullopt);
        m_list->Select(item);
        m_list->EnsureVisible(item);
    }

    if (!m_file.error().empty())
        SetMessage(wxString::FromUTF8(m_file.error()), true);
    else if (m_table.done)
        SetMessage("This version is done, so its benchmarks are locked.", false);
    else if (m_table.benchmarks.empty())
        SetMessage("Press Add to write a benchmark, or Generate to let an agent suggest some.", false);
    else
        SetMessage("Changes are saved automatically. A benchmark can be done once all its success metrics are met.",
                   false);
    UpdateButtons();
}

wxString BenchmarkPanel::Save(const core::BenchmarkTable &table)
{
    wxString error;
    try {
        m_file.save(m_version, table);
    } catch (const core::ChangedOnDisk &changed) {
        error = changed.what();
        m_file.refresh();
    } catch (const std::runtime_error &failure) {
        error = wxString("Not saved. ") + failure.what();
    }
    Reload();
    if (!error.empty() && m_file.error().empty())
        SetMessage(error, true);
    m_onChanged();
    return error;
}

void BenchmarkPanel::SetCheck(std::size_t row, core::Check check, bool value)
{
    if (!IsEditable() || row >= m_table.benchmarks.size() || !m_table.benchmarks[row].canChange(check))
        return;
    auto table = m_table;
    table.benchmarks[row].set(check, value);
    Save(table);
}

void BenchmarkPanel::SetMet(std::size_t row, std::size_t metric, bool value)
{
    if (!IsEditable() || row >= m_table.benchmarks.size() || metric >= m_table.benchmarks[row].metrics.size())
        return;
    auto table = m_table;
    table.benchmarks[row].setMet(metric, value);
    Save(table);
}

void BenchmarkPanel::Add(const core::Benchmark &benchmark)
{
    if (!IsEditable())
        return;
    auto table = m_table;
    table.benchmarks.push_back(benchmark);
    Save(table);
    if (m_table == table)
        SelectRow(table.benchmarks.size() - 1);
}

wxString BenchmarkPanel::AddAll(const std::vector<core::Benchmark> &benchmarks)
{
    // Nothing on screen would be overwritten, so start from what is in the file.
    if (m_file.refresh())
        Reload();
    if (!m_file.error().empty())
        return wxString::FromUTF8(m_file.error());
    if (m_table.done)
        return "This version is done, so its benchmarks are locked.";
    auto table = m_table;
    table.benchmarks.insert(table.benchmarks.end(), benchmarks.begin(), benchmarks.end());
    return Save(table);
}

wxString BenchmarkPanel::Replace(const std::vector<core::Benchmark> &removed,
                                 const std::vector<core::Benchmark> &added, std::size_t &first)
{
    if (m_file.refresh())
        Reload();
    if (!m_file.error().empty())
        return wxString::FromUTF8(m_file.error());
    if (m_table.done)
        return "This version is done, so its benchmarks are locked.";
    auto table = m_table;
    first = core::replaceBenchmarks(table, removed, added);
    return Save(table);
}

void BenchmarkPanel::Delete(std::size_t row)
{
    if (!IsEditable() || row >= m_table.benchmarks.size())
        return;
    auto table = m_table;
    table.benchmarks.erase(table.benchmarks.begin() + static_cast<std::ptrdiff_t>(row));
    Save(table);
}

void BenchmarkPanel::DeleteAll()
{
    if (!IsEditable() || m_table.benchmarks.empty())
        return;
    auto table = m_table;
    table.benchmarks.clear();
    Save(table);
}

void BenchmarkPanel::Move(std::size_t row, int direction)
{
    const std::size_t target = row + direction; // wraps to a huge value above the first row
    if (!IsEditable() || row >= m_table.benchmarks.size() || target >= m_table.benchmarks.size())
        return;
    auto table = m_table;
    std::swap(table.benchmarks[row], table.benchmarks[target]);
    Save(table);
    if (m_table == table)
        SelectRow(target);
}

void BenchmarkPanel::SetVersionDone(bool done)
{
    if (!m_file.error().empty() || (done && !m_table.allMet()))
        return;
    auto table = m_table;
    table.done = done;
    Save(table);
}

void BenchmarkPanel::AskAdd()
{
    core::Benchmark benchmark;
    BenchmarkDialog dialog(this, "Add benchmark", benchmark);
    if (dialog.ShowModal() != wxID_OK)
        return;
    dialog.Apply(benchmark);
    Add(benchmark);
}

void BenchmarkPanel::AskEdit(std::size_t row)
{
    const core::BenchmarkTable before = m_table;
    core::BenchmarkTable table = before;
    BenchmarkDialog dialog(this, "Edit benchmark", table.benchmarks.at(row));
    if (dialog.ShowModal() != wxID_OK)
        return;
    if (m_table != before) { // reloaded while the dialog was open
        SetMessage(core::ChangedOnDisk().what(), true);
        return;
    }
    dialog.Apply(table.benchmarks.at(row));
    Save(table);
}

void BenchmarkPanel::AskDelete(std::size_t row)
{
    const core::BenchmarkTable before = m_table;
    wxMessageDialog dialog(this, "Delete \"" + wxString::FromUTF8(before.benchmarks.at(row).title) + "\"?",
                           "Delete benchmark", wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    dialog.SetYesNoLabels("Delete", "Cancel");
    if (dialog.ShowModal() != wxID_YES)
        return;
    if (m_table != before) {
        SetMessage(core::ChangedOnDisk().what(), true);
        return;
    }
    Delete(row);
}

void BenchmarkPanel::AskDeleteAll()
{
    const core::BenchmarkTable before = m_table;
    if (before.benchmarks.empty())
        return;
    const std::size_t count = before.benchmarks.size();
    wxMessageDialog dialog(this,
                           count == 1 ? wxString::Format("Delete the benchmark of %s?", m_version.toString())
                                      : wxString::Format("Delete all %zu benchmarks of %s?", count,
                                                         m_version.toString()),
                           "Delete all benchmarks", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    wxString details = "Their success metrics are deleted with them. This cannot be undone.";
    std::size_t plans = 0;
    try {
        plans = core::PlanStore(m_file.project()).plans(m_version).size();
    } catch (const std::exception &) {
    }
    if (plans > 0)
        details += wxString::Format("\n\nThe %zu plan%s of this version %s kept, and will show %s benchmarks as "
                                    "missing.",
                                    plans, plans == 1 ? "" : "s", plans == 1 ? "is" : "are",
                                    plans == 1 ? "its" : "their");
    dialog.SetExtendedMessage(details);
    dialog.SetYesNoLabels("Delete All", "Cancel");
    if (dialog.ShowModal() != wxID_YES)
        return;
    if (m_table != before) {
        SetMessage(core::ChangedOnDisk().what(), true);
        return;
    }
    DeleteAll();
}

std::optional<std::size_t> BenchmarkPanel::GetSelectedRow() const
{
    // A selected metric stands for its benchmark.
    const auto place = placeOf(m_list->GetSelection());
    return place && place->row < m_table.benchmarks.size() ? std::optional(place->row) : std::nullopt;
}

void BenchmarkPanel::SelectRow(std::size_t row)
{
    const wxDataViewItem item = itemOf(row, std::nullopt);
    m_list->Select(item);
    m_list->EnsureVisible(item);
    UpdateButtons();
}

wxDataViewItem BenchmarkPanel::GetItem(std::size_t row, std::optional<std::size_t> metric) const
{
    return itemOf(row, metric);
}

bool BenchmarkPanel::IsExpanded(std::size_t row) const
{
    return row < m_table.benchmarks.size() && m_list->IsExpanded(itemOf(row, std::nullopt));
}

void BenchmarkPanel::Expand(std::size_t row, bool expand)
{
    if (row >= m_table.benchmarks.size() || m_table.benchmarks[row].metrics.empty())
        return;
    if (expand)
        m_list->Expand(itemOf(row, std::nullopt));
    else
        m_list->Collapse(itemOf(row, std::nullopt));
}

void BenchmarkPanel::UpdateButtons()
{
    const bool editable = IsEditable();
    const auto row = GetSelectedRow();
    m_generate->Enable(editable);
    // A plan needs benchmarks to plan for, and a done version needs no plan.
    m_generatePlan->Enable(editable && !m_table.benchmarks.empty());
    m_add->Enable(editable);
    m_edit->Enable(editable && row);
    m_delete->Enable(editable && row);
    m_deleteAll->Enable(editable && !m_table.benchmarks.empty());
    m_up->Enable(editable && row && *row > 0);
    m_down->Enable(editable && row && *row + 1 < m_table.benchmarks.size());
}

void BenchmarkPanel::SetMessage(const wxString &message, bool isError)
{
    m_message->SetForegroundColour(isError ? wxColour(255, 120, 120) : wxColour(160, 160, 160));
    m_message->SetLabelText(message);
    m_message->SetToolTip(message);
    m_message->Refresh();
}
