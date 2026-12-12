#pragma once

#include "core/Plans.h"

#include <wx/panel.h>

#include <functional>
#include <optional>
#include <vector>

class ProjectPage;
class wxButton;
class wxDataViewListCtrl;
class wxStaticText;

// The plans saved for the project in the current tab, newest version first,
// each with whether its benchmarks have changed since it was written.
class PlansPanel : public wxPanel
{
public:
    // onHide is called when the user hides the panel with its own button.
    PlansPanel(wxWindow *parent, std::function<void()> onHide);

    // The project whose plans are shown, or nullptr for none.
    void ShowPage(ProjectPage *page);
    ProjectPage *GetPage() const { return m_page; }
    // Reads the plans and benchmarks again, keeping the selection.
    void Reload();

    const std::vector<core::Plan> &GetPlans() const { return m_plans; }
    // What the list shows for a plan, such as "Up to date".
    wxString GetStatus(std::size_t index) const;
    std::optional<std::size_t> GetSelection() const;
    void Select(std::size_t index);
    wxDataViewListCtrl *GetList() const { return m_list; }

private:
    void UpdateButtons();
    void OpenSelected();
    void ShowDetails();
    void GenerateBenchmarks();
    void WriteTests();
    void RunTests();
    void Implement();
    void Evaluate();
    void DeleteSelected();

    ProjectPage *m_page = nullptr;
    std::vector<core::Plan> m_plans;
    std::vector<wxString> m_statuses;

    wxStaticText *m_project = nullptr;
    wxStaticText *m_message = nullptr;
    wxDataViewListCtrl *m_list = nullptr;
    wxButton *m_open = nullptr;
    wxButton *m_details = nullptr;
    wxButton *m_generate = nullptr;
    wxButton *m_writeTests = nullptr;
    wxButton *m_runTests = nullptr;
    wxButton *m_implement = nullptr;
    wxButton *m_evaluate = nullptr;
    wxButton *m_delete = nullptr;
};
