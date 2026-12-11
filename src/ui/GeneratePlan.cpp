#include "ui/GeneratePlan.h"

#include "core/PlanGenerator.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"

#include <wx/checklst.h>
#include <wx/wx.h>

#include <algorithm>
#include <optional>
#include <stdexcept>

namespace {

constexpr int ID_REVISE = wxID_REDO;

std::string textOf(const wxTextCtrl *field)
{
    return field->GetValue().Trim().Trim(false).utf8_string();
}

// Which of the version's benchmarks a plan is for: all of them at first.
class ScopeDialog : public wxDialog
{
public:
    ScopeDialog(wxWindow *parent, const core::Version &version, const std::vector<core::Benchmark> &benchmarks)
        : wxDialog(parent, wxID_ANY, "Plan for " + version.toString(), wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kPlanScopeName)
    {
        auto *intro = new wxStaticText(this, wxID_ANY,
                                       "Which benchmarks should the plan cover? The agent sees only those you choose.");
        wxArrayString titles;
        for (const core::Benchmark &benchmark : benchmarks)
            titles.Add(wxString::FromUTF8(benchmark.title) + (benchmark.done ? " (done)" : ""));
        m_list = new wxCheckListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(460, 220)), titles, 0,
                                    wxDefaultValidator, "plan-benchmarks");
        for (unsigned i = 0; i < m_list->GetCount(); ++i)
            m_list->Check(i);
        auto *all = new wxButton(this, wxID_ANY, "Select All");
        auto *none = new wxButton(this, wxID_ANY, "Select None");
        auto *next = new wxButton(this, wxID_OK, "Next");
        next->SetDefault();

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(all, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(none);
        buttons->AddStretchSpacer();
        buttons->Add(next, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(m_list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        all->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CheckAll(true); });
        none->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CheckAll(false); });
        next->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent &event) { event.Enable(!GetChosen().empty()); });
    }

    std::vector<std::size_t> GetChosen() const
    {
        std::vector<std::size_t> chosen;
        for (unsigned i = 0; i < m_list->GetCount(); ++i) {
            if (m_list->IsChecked(i))
                chosen.push_back(i);
        }
        return chosen;
    }

private:
    void CheckAll(bool check)
    {
        for (unsigned i = 0; i < m_list->GetCount(); ++i)
            m_list->Check(i, check);
    }

    wxCheckListBox *m_list;
};

// "all 3 benchmarks", or "2 of 5 benchmarks: Shop, Sign in".
wxString ScopeText(const core::Plan &plan, const std::vector<core::Benchmark> &covered)
{
    if (plan.allBenchmarks)
        return wxString::Format("all %zu benchmark%s of %s", covered.size(), covered.size() == 1 ? "" : "s",
                                plan.version.toString());
    wxString titles;
    for (const core::Benchmark &benchmark : covered)
        titles += (titles.empty() ? "" : ", ") + wxString::FromUTF8(benchmark.title);
    return wxString::Format("%zu benchmark%s: ", covered.size(), covered.size() == 1 ? "" : "s") + titles;
}

class PlanDialog : public wxDialog
{
public:
    PlanDialog(wxWindow *parent, const wxString &where, const wxString &scope, const std::string &title,
               const std::string &plan, const wxString &feedback, bool saved, const core::Version &version)
        : wxDialog(parent, wxID_ANY, "Plan for " + version.toString(), wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kPlanDialogName)
    {
        auto *intro = new wxStaticText(
            this, wxID_ANY,
            (saved ? "The plan saved in " + where + ". You can edit it, or ask the agent for changes."
                   : "Read and edit the plan. Nothing is saved until you press Save, which adds it to " + where +
                         ".") +
                "\nIt is for " + scope + ".");
        intro->Wrap(FromDIP(720));
        m_title = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(title), wxDefaultPosition, wxDefaultSize, 0,
                                 wxDefaultValidator, "plan-title");
        m_title->SetHint("Plan");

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
        auto *titleRow = new wxBoxSizer(wxHORIZONTAL);
        titleRow->Add(new wxStaticText(this, wxID_ANY, "Title"),
                      wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(8)));
        titleRow->Add(m_title, wxSizerFlags(1));
        sizer->Add(titleRow, wide);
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
    std::string GetPlanTitle() const { return textOf(m_title); }
    wxString GetFeedback() const { return m_feedback->GetValue(); }

private:
    wxTextCtrl *m_title;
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
        m_plan.version = request.version;
    }

    std::optional<core::Plan> Generate()
    {
        if (m_request.benchmarks.empty()) {
            wxMessageDialog(m_parent, "Add benchmarks to " + m_request.version.toString() + " first, then generate a "
                                      "plan for them.", Title(), wxOK | wxICON_INFORMATION)
                .ShowModal();
            return std::nullopt;
        }
        ScopeDialog scope(m_parent, m_request.version, m_request.benchmarks);
        if (scope.ShowModal() != wxID_OK)
            return std::nullopt;
        const std::vector<std::size_t> chosen = scope.GetChosen();
        m_plan.allBenchmarks = chosen.size() == m_request.benchmarks.size();
        for (const std::size_t index : chosen) {
            m_covered.push_back(m_request.benchmarks[index]);
            m_plan.benchmarks.push_back(core::snapshot(m_request.benchmarks[index]));
        }

        const wxString text = m_name + " will write a plan of action for " + ScopeText(m_plan, m_covered) +
                              ": the steps to meet them and their success metrics. It receives this version's "
                              "instructions, these benchmarks, and your answers and feedback. You review the plan "
                              "before it is saved.";
        if (!Start("Generate plan", text, "Generate"))
            return std::nullopt;
        const auto first = Ask([this](std::stop_token stop) {
            return m_generator->start(m_request.instructions, m_covered, stop);
        });
        if (!first)
            return std::nullopt;
        m_plan.title = first->title;
        return Review(first->plan, false);
    }

    std::optional<core::Plan> Open(const core::Plan &plan)
    {
        m_plan = plan;
        // The benchmarks it covers, as they are now.
        for (const core::Benchmark &benchmark : m_request.benchmarks) {
            const bool linked = std::any_of(plan.benchmarks.begin(), plan.benchmarks.end(),
                                            [&](const core::PlannedBenchmark &p) { return p.id == benchmark.id; });
            if (plan.allBenchmarks || linked)
                m_covered.push_back(benchmark);
        }
        return Review(plan.text, true);
    }

private:
    using Step = std::function<core::PlanProposal(std::stop_token)>;

    wxString Title() const { return "Plan for " + m_request.version.toString(); }

    bool Start(const wxString &title, const wxString &text, const wxString &button)
    {
        if (!m_agentBar.EnsureReady() ||
            !AskToStart(m_parent, m_agentBar.GetAgent(), title, text, button, m_allowReading))
            return false;
        m_generator.emplace(m_agentBar.GetAgent(), m_project.root(), m_allowReading, m_agentBar.GetModel());
        m_generator->setSomeBenchmarks(!m_plan.allBenchmarks);
        return true;
    }

    // Shows the plan until it is saved, or the user gives up on it.
    std::optional<core::Plan> Review(std::string plan, bool saved)
    {
        const std::string original = plan;
        const std::string originalTitle = m_plan.title;
        bool inConversation = !saved; // the agent wrote this plan in the current conversation
        wxString feedback;
        const core::PlanStore store(m_project);
        const wxString where =
            saved ? wxString(store.textFile(m_plan).lexically_relative(m_project.root()).wstring())
                  : wxString(store.textFile(m_plan).parent_path().lexically_relative(m_project.root()).wstring());
        while (true) {
            PlanDialog dialog(m_parent, where, ScopeText(m_plan, m_covered), m_plan.title, plan, feedback, saved,
                              m_request.version);
            const int choice = dialog.ShowModal();
            plan = dialog.GetPlan();
            m_plan.title = dialog.GetPlanTitle();
            feedback = dialog.GetFeedback();
            if (choice == wxID_OK) {
                if (Save(plan))
                    return m_plan;
            } else if (choice == ID_REVISE) {
                if (!m_generator) {
                    const wxString text = m_name + " will change the plan as you asked. It receives the plan, this "
                                          "version's instructions, the benchmarks it is for, and your feedback. You "
                                          "review the plan before it is saved.";
                    if (!Start("Change plan", text, "Ask for Changes"))
                        continue;
                }
                // If this fails or is cancelled, the current plan is shown again.
                const std::string wanted = feedback.utf8_string();
                const auto revised = Ask([&](std::stop_token stop) {
                    return inConversation ? m_generator->revise(wanted, plan, stop)
                                          : m_generator->improve(m_request.instructions, m_covered, plan, wanted, stop);
                });
                if (revised) {
                    plan = revised->plan;
                    if (!revised->title.empty() && m_plan.title.empty())
                        m_plan.title = revised->title;
                    feedback.clear();
                    inConversation = true;
                }
            } else if (plan == original && m_plan.title == originalTitle && !inConversation) {
                return std::nullopt; // nothing to lose
            } else {
                wxMessageDialog discard(m_parent, saved ? "Discard your changes to the plan?" : "Discard this plan?",
                                        Title(), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
                discard.SetYesNoLabels("Discard", "Keep Reviewing");
                if (discard.ShowModal() == wxID_YES)
                    return std::nullopt;
            }
        }
    }

    bool Save(const std::string &plan)
    {
        core::Plan saving = m_plan;
        saving.text = plan;
        if (saving.title.empty())
            saving.title = "Plan";
        const core::PlanStore store(m_project);
        try {
            store.save(saving);
        } catch (const std::runtime_error &error) {
            wxMessageDialog(m_parent, wxString("The plan was not saved. ") + error.what(), Title(), wxOK | wxICON_ERROR)
                .ShowModal();
            return false;
        }
        m_plan = saving;
        const std::u8string file = store.textFile(saving).u8string();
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
        if (!RunAgentWork(m_parent, m_agentBar, Title(), m_name + " is working on the plan. This can take a few minutes.",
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
    core::Plan m_plan;                      // as it will be saved, but for its text
    std::vector<core::Benchmark> m_covered; // the benchmarks it is for, as they are now
    std::optional<core::PlanGenerator> m_generator;
};

} // namespace

std::optional<core::Plan> GeneratePlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project,
                                       const PlanRequest &request, bool &allowReading)
{
    return PlanSession(parent, agentBar, project, request, allowReading).Generate();
}

std::optional<core::Plan> OpenPlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project,
                                   const PlanRequest &request, const core::Plan &plan, bool &allowReading)
{
    return PlanSession(parent, agentBar, project, request, allowReading).Open(plan);
}
