#include "ui/UsagePanel.h"

#include <wx/dcbuffer.h>
#include <wx/settings.h>
#include <wx/wx.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kEveryMinutes = 5;

wxColour BarColour(UsagePanel::Level level)
{
    switch (level) {
    case UsagePanel::Level::Normal:
        return {70, 140, 220};
    case UsagePanel::Level::Warning:
        return {235, 165, 30};
    case UsagePanel::Level::Critical:
        return {225, 70, 70};
    case UsagePanel::Level::None:
        break;
    }
    return {};
}

UsagePanel::Level LevelOf(double used)
{
    if (used >= 0.9)
        return UsagePanel::Level::Critical;
    if (used >= 0.75)
        return UsagePanel::Level::Warning;
    return UsagePanel::Level::Normal;
}

// "resets at 21:50" today, "resets Thu 20:00" within the week, else "resets Dec 17".
wxString ResetText(std::chrono::system_clock::time_point time)
{
    const wxDateTime when(std::chrono::system_clock::to_time_t(time));
    const wxDateTime now = wxDateTime::Now();
    if (when.IsSameDate(now))
        return "resets at " + when.Format("%H:%M");
    if (when.IsLaterThan(now) && when.Subtract(now).GetDays() < 6)
        return "resets " + when.Format("%a %H:%M");
    return "resets " + when.Format("%b %d").Trim();
}

} // namespace

// A thin bar filled to the share used, coloured by how close it is to the limit.
class UsageBar : public wxWindow
{
public:
    UsageBar(wxWindow *parent, const wxString &name)
        : wxWindow(parent, wxID_ANY, wxDefaultPosition, parent->FromDIP(wxSize(-1, 6)), wxBORDER_NONE, name)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(40, 6)));
        Bind(wxEVT_PAINT, [this](wxPaintEvent &) {
            wxAutoBufferedPaintDC dc(this);
            const wxColour back = GetParent()->GetBackgroundColour();
            dc.SetBackground(back);
            dc.Clear();
            const wxSize size = GetClientSize();
            const bool dark = wxSystemSettings::GetAppearance().IsDark();
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(dark ? wxColour(70, 70, 70) : wxColour(215, 215, 215));
            dc.DrawRoundedRectangle(0, 0, size.x, size.y, size.y / 2.0);
            if (level != UsagePanel::Level::None && used > 0) {
                dc.SetBrush(BarColour(level));
                const int width = std::max(size.y, static_cast<int>(std::lround(size.x * used)));
                dc.DrawRoundedRectangle(0, 0, width, size.y, size.y / 2.0);
            }
        });
        Bind(wxEVT_SIZE, [this](wxSizeEvent &event) {
            Refresh();
            event.Skip();
        });
    }

    double used = 0;
    UsagePanel::Level level = UsagePanel::Level::None;
};

UsagePanel::UsagePanel(wxWindow *parent)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL, "usage-panel"), m_timer(this)
{
    auto *bars = new wxBoxSizer(wxVERTICAL);
    for (int i = 0; i < 2; ++i) {
        m_labels[i] = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                       wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END, "usage-label-" + std::to_string(i));
        m_bars[i] = new UsageBar(this, "usage-bar-" + std::to_string(i));
        bars->Add(m_labels[i], wxSizerFlags().Expand().Border(wxTOP, i == 0 ? 0 : FromDIP(4)));
        bars->Add(m_bars[i], wxSizerFlags().Expand().Border(wxTOP, FromDIP(2)));
    }
    m_refresh = new wxButton(this, wxID_ANY, wxString::FromUTF8("\xE2\x86\xBB"), wxDefaultPosition, wxDefaultSize,
                             wxBU_EXACTFIT, wxDefaultValidator, "refresh-usage");
    m_refresh->SetToolTip("Check the plan's usage again. This uses none of it.");

    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->Add(bars, wxSizerFlags(1).CenterVertical());
    sizer->Add(m_refresh, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(6)));
    SetSizer(sizer);

    ShowMessage("Usage shows when the agent is ready", "");
    m_refresh->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CheckUsage(); });
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) {
        if (IsShownOnScreen())
            CheckUsage();
    });
    m_timer.Start(kEveryMinutes * 60 * 1000);
}

void UsagePanel::SetAgent(core::Agent *agent, bool ready)
{
    if (agent == m_agent && ready == m_ready)
        return;
    if (agent != m_agent) {
        m_thread = {}; // its result no longer matters
        m_checking = false;
        m_shownOnce = false;
        ++m_generation;
    }
    m_agent = agent;
    m_ready = ready;
    if (!m_ready) {
        m_shownOnce = false;
        ShowMessage(m_agent ? wxString::Format("Usage shows when %s is ready", wxString::FromUTF8(m_agent->name()))
                            : wxString("Usage shows when the agent is ready"),
                    "");
        return;
    }
    if (!m_shownOnce)
        ShowMessage("Checking the plan's usage...", "");
    CheckUsage();
}

void UsagePanel::ShowingAgain()
{
    if (m_stale)
        CheckUsage();
}

void UsagePanel::CheckUsage()
{
    if (!m_agent || !m_ready)
        return;
    if (!IsShownOnScreen()) {
        m_stale = true;
        return;
    }
    if (m_checking)
        return;
    m_stale = false;
    m_checking = true;
    m_refresh->Disable();
    const unsigned generation = m_generation;
    core::Agent &agent = *m_agent;
    m_thread = std::jthread([this, &agent, generation](std::stop_token stop) {
        std::vector<core::UsageLimit> limits;
        std::string error;
        try {
            limits = agent.usage(stop);
        } catch (const core::Cancelled &) {
            return;
        } catch (const std::exception &problem) {
            error = problem.what();
        }
        CallAfter([this, limits, error, generation] {
            if (generation != m_generation)
                return;
            m_checking = false;
            m_refresh->Enable();
            if (!error.empty()) {
                ShowMessage("Usage not available: " + wxString::FromUTF8(error), wxString::FromUTF8(error));
                return;
            }
            m_shownOnce = true;
            ShowLimits(limits);
        });
    });
}

void UsagePanel::ShowLimits(const std::vector<core::UsageLimit> &limits)
{
    wxString tooltip;
    for (const core::UsageLimit &limit : limits) {
        tooltip += wxString::Format("%s: %d%% used", wxString::FromUTF8(limit.name),
                                    static_cast<int>(std::lround(limit.used * 100)));
        if (limit.resetsAt)
            tooltip += ", " + ResetText(*limit.resetsAt);
        tooltip += "\n";
    }
    tooltip.Trim();
    for (int i = 0; i < 2; ++i) {
        if (i >= static_cast<int>(limits.size())) {
            SetBar(i, "No other limit reported", 0, Level::None);
            continue;
        }
        const core::UsageLimit &limit = limits[i];
        wxString text = wxString::Format("%s %s %d%% used", wxString::FromUTF8(limit.name),
                                         wxString::FromUTF8("\xC2\xB7"), static_cast<int>(std::lround(limit.used * 100)));
        if (limit.resetsAt)
            text += wxString::FromUTF8(" \xC2\xB7 ") + ResetText(*limit.resetsAt);
        SetBar(i, text, limit.used, LevelOf(limit.used));
    }
    for (wxWindow *child : GetChildren()) {
        if (child != m_refresh)
            child->SetToolTip(tooltip);
    }
}

void UsagePanel::ShowMessage(const wxString &text, const wxString &tooltip)
{
    SetBar(0, text, 0, Level::None);
    SetBar(1, "", 0, Level::None);
    for (wxWindow *child : GetChildren()) {
        if (child != m_refresh)
            child->SetToolTip(tooltip);
    }
}

void UsagePanel::SetBar(int bar, const wxString &text, double used, Level level)
{
    m_labels[bar]->SetLabel(text);
    m_labels[bar]->SetForegroundColour(level == Level::None ? wxColour(150, 150, 150) : wxNullColour);
    m_labels[bar]->Refresh();
    m_bars[bar]->used = used;
    m_bars[bar]->level = level;
    m_bars[bar]->Refresh();
}

wxString UsagePanel::GetText(int bar) const
{
    return m_labels[bar]->GetLabel();
}

double UsagePanel::GetValue(int bar) const
{
    return m_bars[bar]->used;
}

UsagePanel::Level UsagePanel::GetLevel(int bar) const
{
    return m_bars[bar]->level;
}
