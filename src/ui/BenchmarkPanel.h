#pragma once

#include "core/Benchmarks.h"

#include <wx/dataview.h>
#include <wx/panel.h>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

class BenchmarkModel;
class wxButton;
class wxStaticText;

// Edits the benchmark table of one version. Each benchmark can be expanded to
// show its success metrics underneath, each with its own Met box. Every change
// is saved immediately, so the table always shows what is in the file.
class BenchmarkPanel : public wxPanel
{
public:
    // What the panel's buttons do outside the table.
    struct Actions {
        std::function<void()> generate;     // let the agent suggest benchmarks
        std::function<void()> generatePlan; // let the agent write a plan of action
    };

    // onChanged runs after the file was saved or reloaded.
    BenchmarkPanel(wxWindow *parent, core::BenchmarkFile &file, std::function<void()> onChanged, Actions actions);

    void ShowVersion(const core::Version &version);
    // Shows the file's current contents again.
    void Reload();

    const core::BenchmarkTable &GetTable() const { return m_table; }
    bool IsEditable() const { return !m_table.done && m_file.error().empty(); }

    void SetCheck(std::size_t row, core::Check check, bool value);
    void SetMet(std::size_t row, std::size_t metric, bool value);
    // Whether a benchmark's metrics are shown underneath it.
    bool IsExpanded(std::size_t row) const;
    void Expand(std::size_t row, bool expand);
    // The list, and the item of a benchmark, or of one of its metrics.
    wxDataViewCtrl *GetList() const { return m_list; }
    wxDataViewItem GetItem(std::size_t row, std::optional<std::size_t> metric = std::nullopt) const;
    void Add(const core::Benchmark &benchmark);
    // Adds several at the end. Returns an error message, or "" if they were saved.
    wxString AddAll(const std::vector<core::Benchmark> &benchmarks);
    // Removes the benchmarks with the ids of those removed and puts those added
    // in their place. first is where the added ones start. Returns an error
    // message, or "" if saved.
    wxString Replace(const std::vector<core::Benchmark> &removed, const std::vector<core::Benchmark> &added,
                     std::size_t &first);
    void Delete(std::size_t row);
    // Deletes every benchmark of the version.
    void DeleteAll();
    // Moves a benchmark one row up (-1) or down (+1).
    void Move(std::size_t row, int direction);
    // Marks the whole version as done, which locks its table, or reopens it.
    void SetVersionDone(bool done);
    // Enables the buttons that can be used now.
    void UpdateButtons();

private:
    void AskAdd();
    void AskEdit(std::size_t row);
    void AskDelete(std::size_t row);
    void AskDeleteAll();
    std::optional<std::size_t> GetSelectedRow() const;
    void SelectRow(std::size_t row);
    // Returns an error message, or "" if the table was saved.
    wxString Save(const core::BenchmarkTable &table);
    void SetMessage(const wxString &message, bool isError);

    core::BenchmarkFile &m_file;
    std::function<void()> m_onChanged;
    Actions m_actions;
    core::Version m_version;
    core::BenchmarkTable m_table;
    std::set<std::string> m_collapsed; // titles of the benchmarks whose metrics are hidden

    BenchmarkModel *m_model = nullptr; // owned by m_list
    wxDataViewCtrl *m_list = nullptr;
    wxButton *m_generatePlan = nullptr;
    wxButton *m_generate = nullptr;
    wxButton *m_add = nullptr;
    wxButton *m_edit = nullptr;
    wxButton *m_delete = nullptr;
    wxButton *m_deleteAll = nullptr;
    wxButton *m_up = nullptr;
    wxButton *m_down = nullptr;
    wxStaticText *m_message = nullptr;
};
