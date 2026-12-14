#pragma once

#include "core/FullStack.h"
#include "core/Project.h"

#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/panel.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

class AgentBar;
class wxButton;
class wxStaticText;

// The summary editor's name, for the tests.
inline constexpr const char *kSummaryEditorName = "summary-editor";
// What the summary editor's Draft button ends it with.
inline constexpr int kDraftSummaryId = wxID_HIGHEST + 1;

// What marks a frontend: its tag in the bar, and a dot on its tab.
const wxColour &FrontendColour();
wxBitmapBundle FrontendDot(const wxWindow *window);
// The same for a backend, in a colour of its own.
const wxColour &BackendColour();
wxBitmapBundle BackendDot(const wxWindow *window);

// A bar at the top of a full stack project's tabs. On a part: how old its
// summary for the other part is, a way to update it, and a way to open the
// other part; a frontend also has its tag, its template and Build from
// Backend; a backend has its tag, its schema and its API docs. Every bar has
// Diagrams. On the root: ways to open the parts.
class FullStackBar : public wxPanel
{
public:
    using OpenFolder = std::function<void(const std::filesystem::path &)>;

    // nullptr if the project is neither the root nor a part of a full stack project.
    static FullStackBar *Create(wxWindow *parent, const core::Project &project, AgentBar &agentBar,
                                OpenFolder openFolder);
    ~FullStackBar() override;

    // Shows the summary's age again. With git, the commits made since are
    // counted in the background.
    void Reload();
    bool IsCounting() const { return m_counting; }
    wxString GetStatus() const;
    // On a part: lets the user write or update its summary, drafted by the
    // agent first if draft is true, and saves it after the user's review.
    // Returns true if it was saved.
    bool EditSummary(bool draft);
    // On a frontend: starts it from a template, asking for one if source is
    // empty, or builds it from the backend. Both return true if files changed.
    bool UseTemplate(const wxString &source = {});
    bool BuildFromBackend();
    bool IsFrontend() const;
    bool IsBackend() const;
    // On a backend: shows its schema or its OpenAPI document, which the agent
    // can update for the current version. Return true if files changed.
    bool ShowSchema();
    bool ShowApiDocs();
    // Saves an ERD or the architecture diagram.
    bool ShowDiagrams();
    // The version the project works on now; the latest saved one if not set.
    void SetVersionSource(std::function<core::Version()> source) { m_version = std::move(source); }
    // Called after the project's files were changed from the bar.
    void SetOnChanged(std::function<void()> onChanged) { m_onChanged = std::move(onChanged); }
    // "frontend" or "backend", or empty on the root.
    wxString GetPartName() const;
    wxString GetOtherPartName() const;

private:
    FullStackBar(wxWindow *parent, const core::Project &project, AgentBar &agentBar, OpenFolder openFolder,
                 std::optional<core::FullStack> stack, std::optional<core::PartOf> part);
    void CountCommits(const std::string &since);

    core::Project m_project;
    AgentBar &m_agentBar;
    OpenFolder m_openFolder;
    std::function<void()> m_onChanged;
    std::function<core::Version()> m_version;
    std::optional<core::FullStack> m_stack; // on the root
    std::optional<core::PartOf> m_part;     // on a part
    wxStaticText *m_status = nullptr;
    // The Open buttons, with the folder each opens and its part's name.
    struct OpenButton {
        wxButton *button;
        std::filesystem::path folder;
        wxString part;
    };
    std::vector<OpenButton> m_opens;
    wxString m_text;     // the status without the commits since
    wxString m_commits;  // ", 3 commits since", once counted
    wxString m_more;     // after them: a frontend's template and builds, a backend's docs
    bool m_counting = false;
    int m_generation = 0; // of the latest count; earlier ones are ignored
    std::jthread m_counter; // counts the commits; stopped and joined before the bar goes
};
