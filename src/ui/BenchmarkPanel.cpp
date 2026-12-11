#include "ui/BenchmarkPanel.h"

#include <wx/dataview.h>
#include <wx/wx.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {

enum Column : unsigned { kTitle, kMetric, kFirstCheck };

core::Check checkOf(unsigned column)
{
    return static_cast<core::Check>(column - kFirstCheck);
}

class BenchmarkDialog : public wxDialog
{
public:
    BenchmarkDialog(wxWindow *parent, const wxString &title, const core::Benchmark &benchmark)
        : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    {
        m_title = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(benchmark.title));
        m_metric = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(core::metricsText(benchmark.metrics)));
        m_title->SetMinSize(FromDIP(wxSize(420, -1)));

        const auto label = wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
        const auto field = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(new wxStaticText(this, wxID_ANY, "Benchmark"), label);
        sizer->Add(m_title, field);
        sizer->Add(new wxStaticText(this, wxID_ANY, "Success metric: how do you know it is met? (optional)"), label);
        sizer->Add(m_metric, field);
        sizer->AddStretchSpacer();
        sizer->Add(CreateButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Right().Border(wxALL, FromDIP(10)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        m_title->SetFocus();

        Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!Text(m_title).empty()); }, wxID_OK);
    }

    void Apply(core::Benchmark &benchmark) const
    {
        benchmark.title = Text(m_title);
        benchmark.metrics = core::metricsFromText(Text(m_metric), benchmark.metrics);
    }

private:
    static std::string Text(const wxTextCtrl *field)
    {
        return field->GetValue().Trim().Trim(false).utf8_string();
    }

    wxTextCtrl *m_title;
    wxTextCtrl *m_metric;
};

} // namespace

class BenchmarkModel : public wxDataViewVirtualListModel
{
public:
    explicit BenchmarkModel(BenchmarkPanel &panel) : m_panel(panel) {}

    void GetValueByRow(wxVariant &value, unsigned row, unsigned column) const override
    {
        const auto &rows = m_panel.GetTable().benchmarks;
        const core::Benchmark benchmark = row < rows.size() ? rows[row] : core::Benchmark{};
        if (column == kTitle)
            value = wxString::FromUTF8(benchmark.title);
        else if (column == kMetric)
            value = wxString::FromUTF8(core::metricsText(benchmark.metrics));
        else
            value = benchmark.has(checkOf(column));
    }

    bool SetValueByRow(const wxVariant &value, unsigned row, unsigned column) override
    {
        if (column < kFirstCheck)
            return false;
        // Saving can reload the table, which is not safe inside this callback.
        m_panel.CallAfter([&panel = m_panel, row, column, checked = value.GetBool()] {
            panel.SetCheck(row, checkOf(column), checked);
        });
        return false;
    }

    bool IsEnabledByRow(unsigned row, unsigned column) const override
    {
        const auto &rows = m_panel.GetTable().benchmarks;
        if (column < kFirstCheck)
            return true;
        return m_panel.IsEditable() && row < rows.size() && rows[row].canChange(checkOf(column));
    }

private:
    BenchmarkPanel &m_panel;
};

BenchmarkPanel::BenchmarkPanel(wxWindow *parent, core::BenchmarkFile &file, std::function<void()> onChanged,
                               std::function<void()> onGenerate)
    : wxPanel(parent), m_file(file), m_onChanged(std::move(onChanged))
{
    m_generate = new wxButton(this, wxID_ANY, "Generate...");
    m_add = new wxButton(this, wxID_ANY, "Add...");
    m_edit = new wxButton(this, wxID_ANY, "Edit...");
    m_delete = new wxButton(this, wxID_ANY, "Delete");
    m_up = new wxButton(this, wxID_ANY, "Move Up");
    m_down = new wxButton(this, wxID_ANY, "Move Down");

    m_list = new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE | wxDV_ROW_LINES);
    m_model = new BenchmarkModel(*this);
    m_list->AssociateModel(m_model);
    m_model->DecRef();
    m_list->AppendTextColumn("Benchmark", kTitle, wxDATAVIEW_CELL_INERT, FromDIP(260));
    m_list->AppendTextColumn("Success metric", kMetric, wxDATAVIEW_CELL_INERT, FromDIP(240));
    const char *const checks[] = {"Done", "Reviewed", "Merged"};
    for (unsigned i = 0; i < 3; ++i)
        m_list->AppendToggleColumn(checks[i], kFirstCheck + i, wxDATAVIEW_CELL_ACTIVATABLE, FromDIP(75),
                                   wxALIGN_CENTER, 0);

    m_message = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                 wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);

    auto *row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(new wxStaticText(this, wxID_ANY, "Benchmarks"), wxSizerFlags().CenterVertical());
    row->AddStretchSpacer();
    for (wxButton *button : {m_generate, m_add, m_edit, m_delete, m_up, m_down})
        row->Add(button, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(6)));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(row, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    sizer->Add(m_list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, FromDIP(8)));
    sizer->Add(m_message, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    SetSizer(sizer);

    const auto onSelected = [this](wxButton *button, auto action) {
        button->Bind(wxEVT_BUTTON, [this, action](wxCommandEvent &) {
            if (const auto selected = GetSelectedRow())
                action(*selected);
        });
    };
    m_generate->Bind(wxEVT_BUTTON, [generate = std::move(onGenerate)](wxCommandEvent &) { generate(); });
    m_add->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { AskAdd(); });
    onSelected(m_edit, [this](std::size_t selected) { AskEdit(selected); });
    onSelected(m_delete, [this](std::size_t selected) { AskDelete(selected); });
    onSelected(m_up, [this](std::size_t selected) { Move(selected, -1); });
    onSelected(m_down, [this](std::size_t selected) { Move(selected, +1); });
    // Share the spare width between the text columns; the checks stay narrow.
    m_list->Bind(wxEVT_SIZE, [this](wxSizeEvent &event) {
        event.Skip();
        const int text = std::max(m_list->GetClientSize().x - 3 * FromDIP(75), FromDIP(200));
        m_list->GetColumn(kTitle)->SetWidth(text / 2);
        m_list->GetColumn(kMetric)->SetWidth(text - text / 2);
    });
    m_list->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent &) { UpdateButtons(); });
    m_list->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this](wxDataViewEvent &event) {
        const auto *column = event.GetDataViewColumn();
        if (column && column->GetModelColumn() >= kFirstCheck)
            return; // a quick second click on a check is not a request to edit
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
    const auto selected = GetSelectedRow();
    m_table = m_file.table(m_version);
    m_model->Reset(static_cast<unsigned>(m_table.benchmarks.size()));
    if (selected && *selected < m_table.benchmarks.size())
        SelectRow(*selected);

    if (!m_file.error().empty())
        SetMessage(wxString::FromUTF8(m_file.error()), true);
    else if (m_table.done)
        SetMessage("This version is done, so its benchmarks are locked.", false);
    else if (m_table.benchmarks.empty())
        SetMessage("Press Add to write a benchmark, or Generate to let an agent suggest some.", false);
    else
        SetMessage("Changes are saved automatically.", false);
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

void BenchmarkPanel::Delete(std::size_t row)
{
    if (!IsEditable() || row >= m_table.benchmarks.size())
        return;
    auto table = m_table;
    table.benchmarks.erase(table.benchmarks.begin() + static_cast<std::ptrdiff_t>(row));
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

std::optional<std::size_t> BenchmarkPanel::GetSelectedRow() const
{
    const wxDataViewItem item = m_list->GetSelection();
    if (!item.IsOk())
        return std::nullopt;
    const std::size_t row = m_model->GetRow(item);
    return row < m_table.benchmarks.size() ? std::optional(row) : std::nullopt;
}

void BenchmarkPanel::SelectRow(std::size_t row)
{
    const wxDataViewItem item = m_model->GetItem(static_cast<unsigned>(row));
    m_list->Select(item);
    m_list->EnsureVisible(item);
    UpdateButtons();
}

void BenchmarkPanel::UpdateButtons()
{
    const bool editable = IsEditable();
    const auto row = GetSelectedRow();
    m_generate->Enable(editable);
    m_add->Enable(editable);
    m_edit->Enable(editable && row);
    m_delete->Enable(editable && row);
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
