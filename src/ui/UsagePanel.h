#pragma once

#include "core/Agent.h"
#include "core/Process.h"

#include <wx/panel.h>
#include <wx/timer.h>

#include <string>
#include <thread>
#include <vector>

class wxButton;
class wxStaticText;
class UsageBar;

// How much of the chosen agent's plan is used: two bars, for its two most
// important limits, with when each resets. Checking uses none of the plan, and
// is not written to the log.
class UsagePanel : public wxPanel
{
public:
    enum class Level { None, Normal, Warning, Critical }; // None: greyed, nothing to show

    explicit UsagePanel(wxWindow *parent);

    // The agent whose usage is shown, and whether it is ready to report it.
    // Checks again if either changed.
    void SetAgent(core::Agent *agent, bool ready);
    // Checks again in the background, if the panel is on screen; otherwise when
    // it is next shown with ShowingAgain.
    void CheckUsage();
    // Call when the panel comes on screen: checks if anything changed meanwhile.
    void ShowingAgain();
    bool IsChecking() const { return m_checking; }

    // For tests: what each bar (0 or 1) shows.
    wxString GetText(int bar) const;
    double GetValue(int bar) const;
    Level GetLevel(int bar) const;
    wxButton *GetRefreshButton() const { return m_refresh; }

private:
    void ShowLimits(const std::vector<core::UsageLimit> &limits);
    void ShowMessage(const wxString &text, const wxString &tooltip);
    void SetBar(int bar, const wxString &text, double used, Level level);

    core::Agent *m_agent = nullptr;
    bool m_ready = false;
    bool m_stale = true;     // a check is due when next shown
    bool m_checking = false;
    bool m_shownOnce = false; // usage was shown at least once for this agent
    unsigned m_generation = 0; // results for an earlier agent are ignored

    wxStaticText *m_labels[2] = {};
    UsageBar *m_bars[2] = {};
    wxButton *m_refresh = nullptr;
    wxTimer m_timer;
    // Last, so that it ends before what it uses.
    std::jthread m_thread;
};
