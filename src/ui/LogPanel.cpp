#include "ui/LogPanel.h"

#include "ui/UsagePanel.h"

#include <wx/datetime.h>
#include <wx/wx.h>

using core::LogKind;

LogPanel::LogPanel(wxWindow *parent, core::AgentLog &log, std::function<void()> onHide)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL, "agent-log"), m_log(log)
{
    auto *title = new wxStaticText(this, wxID_ANY, "Agent Log");
    title->SetFont(title->GetFont().Bold());
    m_stop = new wxButton(this, wxID_ANY, "Stop", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT,
                          wxDefaultValidator, "stop-agent");
    m_stop->SetToolTip("Stop what the agent is doing now");
    m_stop->Disable();
    m_raw = new wxCheckBox(this, wxID_ANY, "Show raw output", wxDefaultPosition, wxDefaultSize, 0,
                           wxDefaultValidator, "raw-output");
    m_raw->SetToolTip("Show the agent program's output exactly as it printed it.");
    auto *clear = new wxButton(this, wxID_ANY, "Clear", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT,
                               wxDefaultValidator, "clear-log");
    auto *hide = new wxButton(this, wxID_ANY, wxString::FromUTF8("\xC2\xAB"), wxDefaultPosition, wxDefaultSize,
                              wxBU_EXACTFIT, wxDefaultValidator, "hide-log");
    hide->SetToolTip("Hide the agent log");
    m_usage = new UsagePanel(this);
    m_text = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                            wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxTE_NOHIDESEL, wxDefaultValidator,
                            "log-text");
    m_text->SetFont(wxFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE)));

    auto *header = new wxBoxSizer(wxHORIZONTAL);
    header->Add(title, wxSizerFlags().CenterVertical());
    header->AddStretchSpacer();
    header->Add(m_stop, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(8)));
    header->Add(m_raw, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(6)));
    header->Add(clear, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(4)));
    header->Add(hide, wxSizerFlags().CenterVertical());
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(header, wxSizerFlags().Expand().Border(wxALL, FromDIP(6)));
    sizer->Add(m_usage, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6)));
    sizer->Add(m_text, wxSizerFlags(1).Expand());
    SetSizer(sizer);

    m_raw->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent &) { Rebuild(); });
    clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_log.clear(); });
    m_stop->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (m_onStop) {
            m_stop->Disable();
            m_onStop();
        }
    });
    hide->Bind(wxEVT_BUTTON, [onHide](wxCommandEvent &) {
        if (onHide)
            onHide();
    });

    // Agents write from other threads: collect what they write, and show it on
    // this one, at most once per batch.
    m_log.setListener([this] {
        if (!m_pending.exchange(true))
            CallAfter(&LogPanel::Update);
    });
    Rebuild();
}

LogPanel::~LogPanel()
{
    m_log.setListener(nullptr);
}

void LogPanel::SetStop(std::function<void()> stop)
{
    m_onStop = std::move(stop);
    m_stop->Enable(m_onStop != nullptr);
}

bool LogPanel::IsShowingRaw() const
{
    return m_raw->GetValue();
}

void LogPanel::ShowRaw(bool raw)
{
    m_raw->SetValue(raw);
    Rebuild();
}

void LogPanel::Update()
{
    m_pending = false;
    const std::vector<core::LogEntry> entries = m_log.entries();
    // Cleared, or the oldest entries were dropped: start again.
    if (entries.size() < m_shown || (m_shown > 0 && entries.front().time != m_first)) {
        Rebuild();
        return;
    }
    for (std::size_t i = m_shown; i < entries.size(); ++i)
        Append(entries[i]);
    m_shown = entries.size();
    if (!entries.empty())
        m_first = entries.front().time;
}

void LogPanel::Rebuild()
{
    m_pending = false;
    m_text->Clear();
    m_shown = 0;
    m_first = {};
    Update();
}

void LogPanel::Append(const core::LogEntry &entry)
{
    // The readable view leaves out the raw output; the raw view leaves out what
    // was made readable from it, but keeps where each run starts and ends.
    const bool readable = entry.kind == LogKind::Agent || entry.kind == LogKind::Tool;
    if (m_raw->GetValue() ? readable : entry.kind == LogKind::Raw)
        return;

    wxColour colour = m_text->GetForegroundColour();
    wxString prefix;
    switch (entry.kind) {
    case LogKind::Info:
        colour = wxColour(150, 150, 150);
        break;
    case LogKind::Agent:
        break;
    case LogKind::Tool:
        colour = wxColour(110, 170, 230);
        prefix = wxString::FromUTF8("\xE2\x86\x92 "); // an arrow
        break;
    case LogKind::Error:
        colour = wxColour(235, 100, 100);
        prefix = "Error: ";
        break;
    case LogKind::Raw:
        colour = wxColour(190, 190, 160);
        break;
    }
    const wxString time = wxDateTime(std::chrono::system_clock::to_time_t(entry.time)).Format("%H:%M:%S ");
    wxString text = wxString::FromUTF8(entry.text);
    text.Trim();
    text.Replace("\n", "\n         "); // keep later lines under the first

    m_text->SetDefaultStyle(wxTextAttr(wxColour(120, 120, 120)));
    m_text->AppendText(time);
    m_text->SetDefaultStyle(wxTextAttr(colour));
    m_text->AppendText(prefix + text + "\n");
}
