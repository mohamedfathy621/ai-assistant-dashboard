#pragma once

#include "core/AgentLog.h"

#include <wx/panel.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>

class wxButton;
class wxCheckBox;
class wxTextCtrl;
class UsagePanel;

// Shows what the agents report while they work, as it happens: readable lines,
// or the programs' raw output. It is only for reading: nothing can be sent to an
// agent from here.
class LogPanel : public wxPanel
{
public:
    // onHide is called when the user hides the panel with its own button.
    LogPanel(wxWindow *parent, core::AgentLog &log, std::function<void()> onHide);
    ~LogPanel() override;

    bool IsShowingRaw() const;
    void ShowRaw(bool raw);
    wxTextCtrl *GetTextCtrl() const { return m_text; }
    // While an agent works, Stop calls stop. Pass nullptr when it has ended.
    void SetStop(std::function<void()> stop);
    wxButton *GetStopButton() const { return m_stop; }
    // The plan's usage, shown above the log.
    UsagePanel *GetUsagePanel() const { return m_usage; }
    // Shows what was written since the last time. Happens by itself shortly
    // after each new entry.
    void Update();

private:
    void Rebuild();
    void Append(const core::LogEntry &entry);

    core::AgentLog &m_log;
    std::atomic<bool> m_pending = false;
    std::size_t m_shown = 0; // entries of the log that are in the text
    std::chrono::system_clock::time_point m_first{}; // time of the first of them

    std::function<void()> m_onStop;
    wxButton *m_stop = nullptr;
    wxCheckBox *m_raw = nullptr;
    wxTextCtrl *m_text = nullptr;
    UsagePanel *m_usage = nullptr;
};
