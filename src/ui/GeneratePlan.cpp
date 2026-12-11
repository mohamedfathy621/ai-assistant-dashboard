#include "ui/GeneratePlan.h"

#include "core/PlanGenerator.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"

#include <wx/wx.h>

#include <optional>
#include <stdexcept>

namespace {

constexpr int ID_REVISE = wxID_REDO;

std::string textOf(const wxTextCtrl *field)
{
    return field->GetValue().Trim().Trim(false).utf8_string();
}

class PlanDialog : public wxDialog
{
public:
    PlanDialog(wxWindow *parent, const core::Project &project, const core::Version &version, const std::string &plan,
               const wxString &feedback, bool saved)
        : wxDialog(parent, wxID_ANY, "Plan for " + version.toString(), wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kPlanDialogName)
    {
        const wxString file = wxString(project.planFile(version).lexically_relative(project.root()).wstring());
        auto *intro = new wxStaticText(
            this, wxID_ANY,
            saved ? "The plan saved in " + file + ". You can edit it, or ask the agent for changes."
                  : "Read and edit the plan. Nothing is saved until you press Save, which writes it to " + file + ".");
        intro->Wrap(FromDIP(720));

        m_plan = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(plan), wxDefaultPosition, FromDIP(wxSize(720, 420)),
                                wxTE_MULTILINE | wxTE_RICH2, wxDefaultValidator, "plan-text");
        m_plan->SetFont(wxFont(wxFontInfo(10).Family(wxFONTFAMILY_TELETYPE)));
        m_feedback = new wxTextCtrl(this, wxID_ANY, feedback, wxDefaultPosition, FromDIP(wxSize(-1, 64)),
                                    wxTE_MULTILINE, wxDefaultValidator, "feedback");
        auto *revise = new wxButton(this, ID_REVISE, "Ask for Changes");
        auto *save = new wxButton(this, wxID_OK, "Save", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                  "save-plan");
        auto *cancel = new wxButton(this, wxID_CANCEL);

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(revise);
        buttons->AddStretchSpacer();
        buttons->Add(save, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(cancel);
        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        sizer->Add(m_plan, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(new wxStaticText(this, wxID_ANY, "Want the agent to change something? Describe it here, then press "
                                                    "Ask for Changes:"),
                   wide);
        sizer->Add(m_feedback, wide);
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        revise->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(ID_REVISE); });
        revise->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!textOf(m_feedback).empty()); });
        save->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!textOf(m_plan).empty()); });
    }

    std::string GetPlan() const { return m_plan->GetValue().utf8_string(); }
    wxString GetFeedback() const { return m_feedback->GetValue(); }

private:
    wxTextCtrl *m_plan;
    wxTextCtrl *m_feedback;
};

class PlanSession
{
public:
    PlanSession(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const PlanRequest &request,
                bool &allowReading)
        : m_parent(parent), m_agentBar(agentBar), m_project(project), m_request(request),
          m_allowReading(allowReading), m_name(wxString::FromUTF8(agentBar.GetAgent().name()))
    {
    }

    bool Generate()
    {
        const wxString text = m_name + " will write a plan of action for " + m_request.version.toString() +
                              ": the steps to meet this version's benchmarks and their success metrics. It receives "
                              "this version's instructions and benchmarks, and your answers and feedback. You review "
                              "the plan before it is saved.";
        if (!Start("Generate plan", text, "Generate"))
            return false;
        const auto first = Ask([this](std::stop_token stop) {
            return m_generator->start(m_request.instructions, m_request.benchmarks, stop);
        });
        return first && Review(first->plan, false);
    }

    bool Open(const std::string &plan) { return Review(plan, true); }

private:
    using Step = std::function<core::PlanProposal(std::stop_token)>;

    bool Start(const wxString &title, const wxString &text, const wxString &button)
    {
        if (!m_agentBar.EnsureReady() ||
            !AskToStart(m_parent, m_agentBar.GetAgent(), title, text, button, m_allowReading))
            return false;
        m_generator.emplace(m_agentBar.GetAgent(), m_project.root(), m_allowReading, m_agentBar.GetModel());
        return true;
    }

    // Shows the plan until it is saved, or the user gives up on it.
    bool Review(std::string plan, bool saved)
    {
        const std::string original = plan;
        bool inConversation = !saved; // the agent wrote this plan in the current conversation
        wxString feedback;
        while (true) {
            PlanDialog dialog(m_parent, m_project, m_request.version, plan, feedback, saved);
            const int choice = dialog.ShowModal();
            plan = dialog.GetPlan();
            feedback = dialog.GetFeedback();
            if (choice == wxID_OK) {
                if (Save(plan, saved))
                    return true;
            } else if (choice == ID_REVISE) {
                if (!m_generator) {
                    const wxString text = m_name + " will change the plan for " + m_request.version.toString() +
                                          " as you asked. It receives the plan, this version's instructions and "
                                          "benchmarks, and your feedback. You review the plan before it is saved.";
                    if (!Start("Change plan", text, "Ask for Changes"))
                        continue;
                }
                // If this fails or is cancelled, the current plan is shown again.
                const std::string wanted = feedback.utf8_string();
                const auto revised = Ask([&](std::stop_token stop) {
                    return inConversation ? m_generator->revise(wanted, plan, stop)
                                          : m_generator->improve(m_request.instructions, m_request.benchmarks, plan,
                                                                 wanted, stop);
                });
                if (revised) {
                    plan = revised->plan;
                    feedback.clear();
                    inConversation = true;
                }
            } else if (plan == original && !inConversation) {
                return false; // nothing to lose
            } else {
                wxMessageDialog discard(m_parent, saved ? "Discard your changes to the plan?" : "Discard this plan?",
                                        "Plan for " + m_request.version.toString(),
                                        wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
                discard.SetYesNoLabels("Discard", "Keep Reviewing");
                if (discard.ShowModal() == wxID_YES)
                    return false;
            }
        }
    }

    bool Save(const std::string &plan, bool saved)
    {
        const wxString title = "Plan for " + m_request.version.toString();
        if (!saved && m_project.hasPlan(m_request.version)) {
            wxMessageDialog replace(m_parent,
                                    "A plan for " + m_request.version.toString() + " is already saved. Replace it?",
                                    title, wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
            replace.SetYesNoLabels("Replace", "Cancel");
            if (replace.ShowModal() != wxID_YES)
                return false;
        }
        try {
            m_project.savePlan(m_request.version, plan);
        } catch (const std::runtime_error &error) {
            wxMessageDialog(m_parent, wxString("The plan was not saved. ") + error.what(), title, wxOK | wxICON_ERROR)
                .ShowModal();
            return false;
        }
        const std::u8string file = m_project.planFile(m_request.version).u8string();
        m_agentBar.Report(core::LogKind::Info, "Saved the plan to " + std::string(file.begin(), file.end()) + ".");
        return true;
    }

    // Runs a step and answers any questions until there is a plan.
    std::optional<core::PlanProposal> Ask(const Step &step)
    {
        auto proposal = RunStep(step);
        while (proposal && !proposal->questions.empty()) {
            const auto answers = AskAnswers(m_parent, m_name, proposal->questions);
            if (!answers)
                return std::nullopt;
            proposal = RunStep([&](std::stop_token stop) { return m_generator->answer(*answers, stop); });
        }
        return proposal;
    }

    std::optional<core::PlanProposal> RunStep(const Step &step)
    {
        core::PlanProposal proposal;
        if (!RunAgentWork(m_parent, m_agentBar, "Plan for " + m_request.version.toString(),
                          m_name + " is working on the plan. This can take a few minutes.",
                          [&](std::stop_token stop) { proposal = step(stop); }))
            return std::nullopt;
        return proposal;
    }

    wxWindow *m_parent;
    AgentBar &m_agentBar;
    const core::Project &m_project;
    const PlanRequest &m_request;
    bool &m_allowReading;
    wxString m_name;
    std::optional<core::PlanGenerator> m_generator;
};

} // namespace

bool GeneratePlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const PlanRequest &request,
                  bool &allowReading)
{
    return PlanSession(parent, agentBar, project, request, allowReading).Generate();
}

bool OpenPlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const PlanRequest &request,
              bool &allowReading)
{
    std::string plan;
    try {
        plan = project.loadPlan(request.version);
    } catch (const std::runtime_error &error) {
        wxMessageDialog(parent, wxString("The plan could not be read. ") + error.what(),
                        "Plan for " + request.version.toString(), wxOK | wxICON_ERROR)
            .ShowModal();
        return false;
    }
    return PlanSession(parent, agentBar, project, request, allowReading).Open(plan);
}
