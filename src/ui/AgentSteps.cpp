#include "ui/AgentSteps.h"

#include "ui/AgentBar.h"
#include "ui/WorkDialog.h"

#include <wx/wx.h>

#include <stdexcept>

namespace {

std::string textOf(const wxTextCtrl *field)
{
    return field->GetValue().Trim().Trim(false).utf8_string();
}

class StartDialog : public wxDialog
{
public:
    StartDialog(wxWindow *parent, const core::Agent &agent, const wxString &title, const wxString &intro,
                const wxString &button, bool allowReading)
        : wxDialog(parent, wxID_ANY, title)
    {
        auto *text = new wxStaticText(this, wxID_ANY, intro);
        text->Wrap(FromDIP(440));
        m_reading = new wxCheckBox(this, wxID_ANY, "Allow reading project files", wxDefaultPosition, wxDefaultSize, 0,
                                   wxDefaultValidator, "allow-reading");
        m_reading->SetValue(allowReading);
        auto *hint = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(agent.readingNotice()), wxDefaultPosition,
                                      wxDefaultSize, 0, "reading-notice");
        hint->SetForegroundColour(wxColour(160, 160, 160));
        hint->Wrap(FromDIP(420));
        auto *buttons = CreateButtonSizer(wxOK | wxCANCEL);
        FindWindow(wxID_OK)->SetLabel(button);

        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(text, wxSizerFlags().Border(wxALL, FromDIP(14)));
        sizer->Add(m_reading, wxSizerFlags().Border(wxLEFT | wxRIGHT, FromDIP(14)));
        sizer->Add(hint, wxSizerFlags().Border(wxLEFT, FromDIP(32)));
        sizer->Add(buttons, wxSizerFlags().Right().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();
    }

    bool AllowReading() const { return m_reading->GetValue(); }

private:
    wxCheckBox *m_reading;
};

class QuestionDialog : public wxDialog
{
public:
    QuestionDialog(wxWindow *parent, const wxString &agent, const std::string &question, std::size_t number,
                   std::size_t count)
        : wxDialog(parent, wxID_ANY, wxString::Format("Question %zu of %zu", number, count), wxDefaultPosition,
                   wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    {
        auto *intro = new wxStaticText(this, wxID_ANY, agent + " needs to know:");
        intro->SetForegroundColour(wxColour(160, 160, 160));
        auto *text = new wxStaticText(this, wxID_ANY, "");
        text->SetLabelText(wxString::FromUTF8(question));
        text->Wrap(FromDIP(440));
        m_answer = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(440, 90)), wxTE_MULTILINE,
                                  wxDefaultValidator, "answer");
        auto *skip = new wxButton(this, wxID_IGNORE, "Let the Agent Decide");
        auto *next = new wxButton(this, wxID_OK, number < count ? "Next" : "Send Answers");
        auto *cancel = new wxButton(this, wxID_CANCEL);

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(skip);
        buttons->AddStretchSpacer();
        buttons->Add(next, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(cancel);
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(text, wxSizerFlags().Border(wxALL, FromDIP(14)));
        sizer->Add(m_answer, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, FromDIP(14)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        m_answer->SetFocus();

        skip->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_IGNORE); });
        next->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!textOf(m_answer).empty()); });
    }

    std::string GetAnswer() const { return textOf(m_answer); }

private:
    wxTextCtrl *m_answer;
};

} // namespace

bool AskToStart(wxWindow *parent, const core::Agent &agent, const wxString &title, const wxString &text,
                const wxString &button, bool &allowReading)
{
    StartDialog dialog(parent, agent, title, text, button, allowReading);
    if (dialog.ShowModal() != wxID_OK)
        return false;
    allowReading = dialog.AllowReading();
    return true;
}

std::optional<std::vector<core::Answer>> AskAnswers(wxWindow *parent, const wxString &agent,
                                                    const std::vector<std::string> &questions)
{
    std::vector<core::Answer> answers;
    for (const std::string &question : questions) {
        QuestionDialog dialog(parent, agent, question, answers.size() + 1, questions.size());
        const int choice = dialog.ShowModal();
        if (choice != wxID_OK && choice != wxID_IGNORE)
            return std::nullopt;
        answers.push_back({question, choice == wxID_OK ? dialog.GetAnswer() : std::string()});
    }
    return answers;
}

bool RunAgentWork(wxWindow *parent, AgentBar &agentBar, const wxString &title, const wxString &message,
                  const std::function<void(std::stop_token)> &work)
{
    while (true) {
        try {
            if (!RunWithProgress(parent, title, message, work)) {
                agentBar.Report(core::LogKind::Info, "Cancelled.");
                return false;
            }
            return true;
        } catch (const std::runtime_error &error) {
            agentBar.Report(core::LogKind::Error, error.what());
            wxMessageDialog dialog(parent, wxString::FromUTF8(error.what()), title, wxYES_NO | wxICON_ERROR);
            dialog.SetYesNoLabels("Try Again", "Cancel");
            // The sign-in may have expired, so check that before trying again.
            if (dialog.ShowModal() != wxID_YES || !agentBar.EnsureReady())
                return false;
        }
    }
}
