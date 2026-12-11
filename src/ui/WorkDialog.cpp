#include "ui/WorkDialog.h"

#include "core/Process.h"

#include <wx/evtloop.h>
#include <wx/timer.h>
#include <wx/utils.h>
#include <wx/wx.h>

#include <exception>
#include <thread>

const char *const kWorkDialogName = "work";

namespace {

WorkObserver *g_observer = nullptr;
bool g_working = false;

class WorkDialog : public wxDialog
{
public:
    WorkDialog(wxWindow *parent, const wxString &title, const wxString &message)
        : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE, kWorkDialogName),
          m_timer(this)
    {
        m_message = new wxStaticText(this, wxID_ANY, message);
        m_message->Wrap(FromDIP(400));
        auto *gauge = new wxGauge(this, wxID_ANY, 100, wxDefaultPosition, FromDIP(wxSize(400, 8)));
        m_stop = new wxButton(this, wxID_CANCEL, "Stop", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                              "stop-work");

        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(m_message, wxSizerFlags().Border(wxALL, FromDIP(14)));
        sizer->Add(gauge, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(14)));
        sizer->Add(m_stop, wxSizerFlags().Right().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        Bind(wxEVT_TIMER, [gauge](wxTimerEvent &) { gauge->Pulse(); });
        Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Stop(); }, wxID_CANCEL);
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent &event) {
            event.Veto();
            Stop();
        });
    }

    // Shows the window and runs the work, handling events until it ends.
    void Run(const std::function<void(std::stop_token)> &work)
    {
        wxEventLoop loop;
        m_timer.Start(50);
        Show();
        m_thread = std::jthread([this, &work, &loop](std::stop_token stop) {
            try {
                work(stop);
            } catch (...) {
                m_error = std::current_exception();
            }
            CallAfter([&loop] { loop.Exit(); });
        });
        loop.Run();
        m_timer.Stop();
        Hide();
        m_thread.join();
    }

    // Call after Run(): passes on what the work threw.
    void Finish() const
    {
        if (m_error)
            std::rethrow_exception(m_error);
    }

    void Stop()
    {
        if (!m_thread.joinable() || m_thread.get_stop_token().stop_requested())
            return;
        m_thread.request_stop();
        m_stop->Disable();
        m_message->SetLabel("Stopping...");
    }

private:
    wxStaticText *m_message;
    wxButton *m_stop;
    wxTimer m_timer;
    std::exception_ptr m_error;
    std::jthread m_thread; // last, so that it ends before what it uses
};

} // namespace

bool RunWithProgress(wxWindow *parent, const wxString &title, const wxString &message,
                     const std::function<void(std::stop_token)> &work)
{
    WorkDialog dialog(parent, title, message);
    {
        // Everything else waits, except what the observer keeps usable.
        wxWindowDisabler disabler(&dialog);
        WorkObserver *observer = g_observer;
        g_working = true;
        if (observer)
            observer->WorkStarted([&dialog] { dialog.Stop(); });
        dialog.Run(work);
        g_working = false;
        if (observer && observer == g_observer)
            observer->WorkEnded();
    }
    try {
        dialog.Finish();
    } catch (const core::Cancelled &) {
        return false;
    }
    return true;
}

bool IsWorkRunning()
{
    return g_working;
}

void SetWorkObserver(WorkObserver *observer)
{
    g_observer = observer;
}

WorkObserver *GetWorkObserver()
{
    return g_observer;
}
