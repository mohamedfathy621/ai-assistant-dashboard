#pragma once

#include "core/Benchmarks.h"

#include <wx/panel.h>

#include <functional>
#include <optional>

class BenchmarkModel;
class wxButton;
class wxDataViewCtrl;
class wxStaticText;

// Edits the benchmark table of one version. Every change is saved immediately,
// so the table always shows what is in the file.
class BenchmarkPanel : public wxPanel
{
public:
    // onChanged runs after the file was saved or reloaded.
    BenchmarkPanel(wxWindow *parent, core::BenchmarkFile &file, std::function<void()> onChanged);

    void ShowVersion(const core::Version &version);
    // Shows the file's current contents again.
    void Reload();

    const core::BenchmarkTable &GetTable() const { return m_table; }
    bool IsEditable() const { return !m_table.done && m_file.error().empty(); }

    void SetCheck(std::size_t row, core::Check check, bool value);
    void Add(const core::Benchmark &benchmark);
    void Delete(std::size_t row);
    // Moves a benchmark one row up (-1) or down (+1).
    void Move(std::size_t row, int direction);
    // Marks the whole version as done, which locks its table, or reopens it.
    void SetVersionDone(bool done);

private:
    void AskAdd();
    void AskEdit(std::size_t row);
    void AskDelete(std::size_t row);
    std::optional<std::size_t> GetSelectedRow() const;
    void SelectRow(std::size_t row);
    void Save(const core::BenchmarkTable &table);
    void UpdateButtons();
    void SetMessage(const wxString &message, bool isError);

    core::BenchmarkFile &m_file;
    std::function<void()> m_onChanged;
    core::Version m_version;
    core::BenchmarkTable m_table;

    BenchmarkModel *m_model = nullptr; // owned by m_list
    wxDataViewCtrl *m_list = nullptr;
    wxButton *m_add = nullptr;
    wxButton *m_edit = nullptr;
    wxButton *m_delete = nullptr;
    wxButton *m_up = nullptr;
    wxButton *m_down = nullptr;
    wxStaticText *m_message = nullptr;
};
