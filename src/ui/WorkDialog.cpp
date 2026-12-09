#include "ui/WorkDialog.h"

#include "core/Process.h"

#include <wx/timer.h>
#include <wx/wx.h>

#include <exception>
#include <thread>

const char *const kWorkDialogName = "work";

namespace {

class WorkDialog : public wxDialog
{
public:
    WorkDialog(wxWindow *parent, const wxString &title, const wxString &message,
               const std::function<void(std::stop_token)> &work)
        : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE, kWorkDialogName),
          m_timer(this)
    {
        m_message = new wxStaticText(this, wxID_ANY, message);
        m_message->Wrap(FromDIP(400));
        auto *gauge = new wxGauge(this, wxID_ANY, 100, wxDefaultPosition, FromDIP(wxSize(400, 8)));
        m_cancel = new wxButton(this, wxID_CANCEL);

        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(m_message, wxSizerFlags().Border(wxALL, FromDIP(14)));
        sizer->Add(gauge, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(14)));
        sizer->Add(m_cancel, wxSizerFlags().Right().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        Bind(wxEVT_TIMER, [gauge](wxTimerEvent &) { gauge->Pulse(); });
        Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Cancel(); }, wxID_CANCEL);
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent &event) {
            event.Veto();
            Cancel();
        });
        Bind(wxEVT_INIT_DIALOG, [this, &work](wxInitDialogEvent &) {
            m_timer.Start(50);
            m_thread = std::jthread([this, &work](std::stop_token stop) {
                try {
                    work(stop);
                } catch (...) {
                    m_error = std::current_exception();
                }
                CallAfter([this] { EndModal(wxID_OK); });
            });
        });
    }

    // Call after ShowModal().
    void Finish()
    {
        if (m_thread.joinable())
            m_thread.join();
        if (m_error)
            std::rethrow_exception(m_error);
    }

private:
    void Cancel()
    {
        m_thread.request_stop();
        m_cancel->Disable();
        m_message->SetLabel("Stopping...");
    }

    wxStaticText *m_message;
    wxButton *m_cancel;
    wxTimer m_timer;
    std::exception_ptr m_error;
    std::jthread m_thread; // last, so that it ends before what it uses
};

} // namespace

bool RunWithProgress(wxWindow *parent, const wxString &title, const wxString &message,
                     const std::function<void(std::stop_token)> &work)
{
    WorkDialog dialog(parent, title, message, work);
    dialog.ShowModal();
    try {
        dialog.Finish();
    } catch (const core::Cancelled &) {
        return false;
    }
    return true;
}
