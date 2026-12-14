#include "ui/FullStackBar.h"

#include "core/BackendDocs.h"
#include "core/Frontend.h"
#include "core/Git.h"
#include "core/SummaryWriter.h"
#include "core/TextFile.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"
#include "ui/BackendViews.h"
#include "ui/FrontendActions.h"
#include "ui/WorkDialog.h"

#include <wx/dcmemory.h>
#include <wx/wx.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace fs = std::filesystem;

namespace {

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

fs::path PathOf(const std::string &utf8)
{
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

wxString LowerCase(const wxString &text)
{
    return wxString(text).MakeLower();
}

wxString Plural(long long count, const wxString &word)
{
    return wxString::Format("%lld %s%s", count, word, count == 1 ? "" : "s");
}

wxString Age(std::chrono::system_clock::time_point when)
{
    using namespace std::chrono;
    const long long minutes = duration_cast<std::chrono::minutes>(system_clock::now() - when).count();
    if (minutes < 1)
        return "just now";
    if (minutes < 60)
        return Plural(minutes, "minute") + " ago";
    if (minutes < 60 * 24)
        return Plural(minutes / 60, "hour") + " ago";
    return Plural(minutes / (60 * 24), "day") + " ago";
}

std::string CurrentSummary(const core::Project &project)
{
    try {
        return core::summaryOf(core::readTextFile(core::agentsFile(project.root())));
    } catch (const std::exception &) {
        return {};
    }
}

class SummaryDialog : public wxDialog
{
public:
    SummaryDialog(wxWindow *parent, const wxString &self, const wxString &other, const wxString &agent,
                  const wxString &summary, const wxString &request, bool drafted)
        : wxDialog(parent, wxID_ANY, "Summary of the " + self, wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kSummaryEditorName)
    {
        auto *intro = new wxStaticText(
            this, wxID_ANY,
            "What the " + other + " needs to know about the " + self + ": what it does, its API or interfaces, data "
                "models and conventions. It is saved in the " + self + "'s AGENTS.md, which agents working on either "
                "part receive. Nothing is saved until you press Save.");
        intro->Wrap(FromDIP(640));
        m_summary = new wxTextCtrl(this, wxID_ANY, summary, wxDefaultPosition, FromDIP(wxSize(660, 320)),
                                   wxTE_MULTILINE | wxTE_RICH2, wxDefaultValidator, "summary-text");
        m_request = new wxTextCtrl(this, wxID_ANY, request, wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                   "summary-request");
        m_request->SetHint("What the agent should include, if anything in particular");
        auto *draft = new wxButton(this, kDraftSummaryId, "Draft with " + agent, wxDefaultPosition, wxDefaultSize, 0,
                                   wxDefaultValidator, "draft-summary");
        draft->SetToolTip(agent + " reads the " + self + "'s files, but not the " + other +
                          "'s, and writes the summary for you to review. What it reads is sent to its provider. It "
                          "cannot change files or run commands.");
        auto *drafting = new wxBoxSizer(wxHORIZONTAL);
        drafting->Add(m_request, wxSizerFlags(1).CenterVertical().Border(wxRIGHT, FromDIP(6)));
        drafting->Add(draft, wxSizerFlags().CenterVertical());

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer();
        buttons->Add(new wxButton(this, wxID_OK, "Save", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                  "save-summary"),
                     wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        if (drafted) {
            auto *note = new wxStaticText(this, wxID_ANY, agent + " drafted this summary. Check it before saving.",
                                          wxDefaultPosition, wxDefaultSize, 0, "summary-drafted");
            note->SetFont(note->GetFont().Bold());
            sizer->Add(note, wide);
        }
        sizer->Add(m_summary, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(drafting, wide);
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        draft->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(kDraftSummaryId); });
    }

    wxString GetSummary() const { return m_summary->GetValue(); }
    wxString GetRequest() const { return m_request->GetValue(); }

private:
    wxTextCtrl *m_summary;
    wxTextCtrl *m_request;
};

} // namespace

const wxColour &FrontendColour()
{
    // Amber: bright on the dark theme, and dark text on it reads on both.
    static const wxColour colour(0xF5, 0xA6, 0x23);
    return colour;
}

namespace {

wxBitmapBundle Dot(const wxWindow *window, const wxColour &colour)
{
    const int size = window->FromDIP(10);
    wxBitmap bitmap(size, size, 32);
    bitmap.UseAlpha();
    {
        wxMemoryDC dc(bitmap);
        dc.SetBackground(*wxTRANSPARENT_BRUSH);
        dc.Clear();
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(colour));
        dc.DrawEllipse(0, 0, size, size);
    }
    // Clear() does not make the corners transparent: draw them clear by hand.
    wxImage image = bitmap.ConvertToImage();
    if (!image.HasAlpha())
        image.InitAlpha();
    const double radius = size / 2.0;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double dx = x + 0.5 - radius, dy = y + 0.5 - radius;
            const double inside = radius - std::sqrt(dx * dx + dy * dy);
            const double alpha = std::clamp(inside + 0.5, 0.0, 1.0);
            image.SetRGB(x, y, colour.Red(), colour.Green(), colour.Blue());
            image.SetAlpha(x, y, static_cast<unsigned char>(alpha * 255));
        }
    }
    return wxBitmapBundle::FromBitmap(wxBitmap(image));
}

// A tag in the bar's colours that stands out, so that the part is noticed at once.
wxPanel *Tag(wxWindow *parent, const wxString &text, const char *name, const wxColour &colour, const wxString &tip)
{
    auto *tag = new wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0, name);
    tag->SetBackgroundColour(colour);
    auto *label = new wxStaticText(tag, wxID_ANY, text, wxDefaultPosition, wxDefaultSize, 0,
                                   wxString(name) + "-text");
    label->SetForegroundColour(*wxBLACK);
    label->SetBackgroundColour(colour);
    label->SetFont(label->GetFont().Bold());
    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    // A second Border() would replace the first: the sides are spacers.
    sizer->AddSpacer(parent->FromDIP(8));
    sizer->Add(label, wxSizerFlags().Border(wxTOP | wxBOTTOM, parent->FromDIP(3)));
    sizer->AddSpacer(parent->FromDIP(8));
    tag->SetSizer(sizer);
    tag->SetToolTip(tip);
    return tag;
}

} // namespace

wxBitmapBundle FrontendDot(const wxWindow *window)
{
    return Dot(window, FrontendColour());
}

const wxColour &BackendColour()
{
    // Sky blue: as bright as the frontend's amber, and as plainly different.
    static const wxColour colour(0x38, 0xBD, 0xF8);
    return colour;
}

wxBitmapBundle BackendDot(const wxWindow *window)
{
    return Dot(window, BackendColour());
}

FullStackBar *FullStackBar::Create(wxWindow *parent, const core::Project &project, AgentBar &agentBar,
                                   OpenFolder openFolder)
{
    auto stack = core::fullStackOf(project);
    auto part = core::partOf(project);
    if (!stack && !part)
        return nullptr;
    return new FullStackBar(parent, project, agentBar, std::move(openFolder), std::move(stack), std::move(part));
}

FullStackBar::FullStackBar(wxWindow *parent, const core::Project &project, AgentBar &agentBar, OpenFolder openFolder,
                           std::optional<core::FullStack> stack, std::optional<core::PartOf> part)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL, "full-stack-bar"),
      m_project(project), m_agentBar(agentBar), m_openFolder(std::move(openFolder)), m_stack(std::move(stack)),
      m_part(std::move(part))
{
    SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_INFOBK));
    SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_INFOTEXT));
    m_status = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END,
                                "full-stack-status");
    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    if (IsFrontend() || IsBackend()) {
        auto *tag = IsFrontend() ? Tag(this, "FRONTEND", "frontend-tag", FrontendColour(),
                                       "This project is the frontend of a full stack project.")
                                 : Tag(this, "BACKEND", "backend-tag", BackendColour(),
                                       "This project is the backend of a full stack project.");
        sizer->Add(tag, wxSizerFlags().CenterVertical().Border(wxLEFT, FromDIP(8)));
    }
    sizer->Add(m_status, wxSizerFlags(1).CenterVertical().Border(wxLEFT | wxRIGHT, FromDIP(10)));
    const auto button = [&](const wxString &label, const char *name, std::function<void()> action) {
        auto *made = new wxButton(this, wxID_ANY, label, wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                  name);
        made->Bind(wxEVT_BUTTON, [action = std::move(action)](wxCommandEvent &) { action(); });
        sizer->Add(made, wxSizerFlags().CenterVertical().Border(wxTOP | wxBOTTOM | wxRIGHT, FromDIP(4)));
        return made;
    };
    if (IsFrontend()) {
        button("Use Template...", "use-template", [this] { UseTemplate(); })
            ->SetToolTip("Start the frontend from a template repository: the app clones it, the agent describes it "
                         "in AGENTS.md, and the app makes the first commit.");
        button("Build from Backend...", "build-from-backend", [this] { BuildFromBackend(); })
            ->SetToolTip("Let the agent build the frontend for the backend's done versions, in one go.");
    }
    if (IsBackend()) {
        button("Schema...", "show-schema", [this] { ShowSchema(); })
            ->SetToolTip("The database schema of each version, which the agent can read from the code.");
        button("API Docs...", "show-api-docs", [this] { ShowApiDocs(); })
            ->SetToolTip("The OpenAPI document of each version, which the agent can write from the code.");
    }
    button("Diagrams...", "show-diagrams", [this] { ShowDiagrams(); })
        ->SetToolTip("Save the ERD of the backend's schema, or the architecture of the whole project, as Mermaid or "
                     "a PNG image.");
    if (m_part) {
        auto *update = button("Update Summary...", "update-summary", [this] { EditSummary(false); });
        update->SetToolTip("Write what the " + GetOtherPartName() + " needs to know about the " + GetPartName() +
                           ", or let the agent draft it.");
        const fs::path other = m_project.root().parent_path() / PathOf(m_part->other);
        const auto otherPart = m_part->part == core::Part::Frontend ? core::Part::Backend : core::Part::Frontend;
        m_opens.push_back({button("Open " + core::partName(otherPart), "open-other-part",
                                  [this, other] { m_openFolder(other); }),
                           other, GetOtherPartName()});
    } else {
        for (const core::Part each : {core::Part::Frontend, core::Part::Backend}) {
            const fs::path folder = core::partPath(m_project, *m_stack, each);
            m_opens.push_back({button("Open " + core::partName(each),
                                      each == core::Part::Frontend ? "open-frontend" : "open-backend",
                                      [this, folder] { m_openFolder(folder); }),
                               folder, LowerCase(core::partName(each))});
        }
    }
    SetSizer(sizer);
    Reload();
}

FullStackBar::~FullStackBar()
{
    if (m_counter.joinable()) {
        m_counter.request_stop();
        m_counter.join();
    }
}

bool FullStackBar::IsFrontend() const
{
    return m_part && m_part->part == core::Part::Frontend;
}

bool FullStackBar::IsBackend() const
{
    return m_part && m_part->part == core::Part::Backend;
}

bool FullStackBar::ShowSchema()
{
    if (!IsBackend())
        return false;
    const core::Version current = m_version ? m_version() : core::currentVersion(m_project);
    const bool changed = ::ShowSchema(wxGetTopLevelParent(this), m_agentBar, m_project, current);
    Reload();
    if (changed && m_onChanged)
        m_onChanged();
    return changed;
}

bool FullStackBar::ShowApiDocs()
{
    if (!IsBackend())
        return false;
    const core::Version current = m_version ? m_version() : core::currentVersion(m_project);
    const bool changed = ::ShowApiDocs(wxGetTopLevelParent(this), m_agentBar, m_project, current);
    Reload();
    if (changed && m_onChanged)
        m_onChanged();
    return changed;
}

bool FullStackBar::ShowDiagrams()
{
    const bool changed = ::ShowDiagrams(wxGetTopLevelParent(this), m_agentBar, m_project);
    if (changed && m_onChanged)
        m_onChanged();
    return changed;
}

bool FullStackBar::UseTemplate(const wxString &source)
{
    if (!IsFrontend())
        return false;
    const bool changed = ::UseTemplate(wxGetTopLevelParent(this), m_agentBar, m_project, source);
    Reload();
    if (changed && m_onChanged)
        m_onChanged();
    return changed;
}

bool FullStackBar::BuildFromBackend()
{
    if (!IsFrontend())
        return false;
    const fs::path backend = m_project.root().parent_path() / PathOf(m_part->other);
    const bool changed = ::BuildFromBackend(wxGetTopLevelParent(this), m_agentBar, m_project, backend);
    Reload();
    if (changed && m_onChanged)
        m_onChanged();
    return changed;
}

wxString FullStackBar::GetPartName() const
{
    return m_part ? LowerCase(core::partName(m_part->part)) : wxString();
}

wxString FullStackBar::GetOtherPartName() const
{
    if (!m_part)
        return {};
    return LowerCase(core::partName(m_part->part == core::Part::Frontend ? core::Part::Backend : core::Part::Frontend));
}

wxString FullStackBar::GetStatus() const
{
    return m_status->GetLabel();
}

void FullStackBar::Reload()
{
    if (m_counter.joinable()) {
        m_counter.request_stop();
        m_counter.join();
    }
    ++m_generation;
    m_counting = false;
    m_commits.clear();
    // A part is known from its own project.json, even when the others are gone.
    wxString missing;
    for (const OpenButton &open : m_opens) {
        std::error_code ec;
        const bool there = fs::is_directory(open.folder, ec);
        open.button->Enable(there);
        if (!there) {
            const fs::path shown = open.folder.lexically_relative(m_project.root());
            missing += "The " + open.part + " is not found at " + wxString(shown.wstring()) + ". ";
        }
    }
    if (m_stack) {
        m_text = wxString::FromUTF8("Full stack project \xE2\x80\x9C") + Utf8(m_stack->title) +
                 wxString::FromUTF8("\xE2\x80\x9D. ") + missing + "Work here can change both parts.";
        m_status->SetLabel(m_text);
        m_status->SetToolTip(m_text);
        return;
    }
    const wxString self = core::partName(m_part->part);
    m_text = self + wxString::FromUTF8(" of \xE2\x80\x9C") + Utf8(m_part->title) + wxString::FromUTF8("\xE2\x80\x9D. ") +
             missing;
    const bool written = !CurrentSummary(m_project).empty();
    const auto update = core::summaryUpdate(m_project);
    if (!written)
        m_text += "The summary for the " + GetOtherPartName() + " is not written yet.";
    else if (!update)
        m_text += "The summary for the " + GetOtherPartName() + " was written outside the app.";
    else
        m_text += "Summary for the " + GetOtherPartName() + " updated " + Age(update->when);
    m_more.clear();
    wxString tip;
    if (IsFrontend()) {
        // Where it started from, and what is built from the backend.
        if (const auto from = core::templateOf(m_project)) {
            // Its name only, such as "react-starter" for ".../react-starter.git"; all of it in the tooltip.
            wxString name = Utf8(from->source);
            while (!name.empty() && (name.Last() == '/' || name.Last() == '\\'))
                name.RemoveLast();
            name = name.AfterLast('/').AfterLast('\\');
            if (name.EndsWith(".git"))
                name.RemoveLast(4);
            m_more += " From the template " + name + ".";
            tip = "Template: " + Utf8(from->source);
        }
        const auto built = core::builtVersions(m_project);
        if (!built.empty()) {
            wxString list;
            for (const core::Version &version : built)
                list += (list.empty() ? "" : ", ") + Utf8(version.toString());
            m_more += " Built from the backend: " + list + ".";
        }
    }
    if (IsBackend()) {
        // In which version the schema and the API docs were last updated.
        const auto schema = core::snapshotVersions(m_project, core::BackendDoc::Schema);
        m_more += schema.empty() ? wxString(" No schema yet.")
                                 : " Schema updated in " + Utf8(schema.back().toString()) + ".";
        const auto api = core::snapshotVersions(m_project, core::BackendDoc::OpenApi);
        m_more += api.empty() ? wxString(" OpenAPI not started.")
                              : " OpenAPI updated in " + Utf8(api.back().toString()) + ".";
    }
    m_status->SetLabel(m_text + (written && update ? "." : "") + m_more);
    m_status->SetToolTip(m_status->GetLabel() + (tip.empty() ? wxString() : "\n" + tip));
    if (written && update && m_project.versionControl())
        CountCommits(update->commit);
}

void FullStackBar::CountCommits(const std::string &since)
{
    m_counting = true;
    m_counter = std::jthread([this, since, generation = m_generation, folder = m_project.root()](std::stop_token stop) {
        int count = -1;
        try {
            const core::Git git(folder);
            if (git.installed() && git.isRepository(stop))
                count = git.commitsSince(since, stop);
        } catch (const std::exception &) {
            // no count: the commit may be gone
        }
        if (stop.stop_requested())
            return;
        // Joined before the bar is deleted, and the bar's pending calls go with it.
        CallAfter([this, count, generation] {
            if (generation != m_generation)
                return;
            m_counting = false;
            if (count >= 0)
                m_commits = ", " + Plural(count, "commit") + " since";
            m_status->SetLabel(m_text + m_commits + "." + m_more);
            m_status->SetToolTip(m_status->GetLabel());
        });
    });
}

bool FullStackBar::EditSummary(bool draft)
{
    if (!m_part)
        return false;
    const wxString self = GetPartName();
    const wxString other = GetOtherPartName();
    const wxString title = "Summary of the " + self;
    const std::string original = CurrentSummary(m_project);
    wxString summary = Utf8(original);
    wxString request;
    bool drafted = false;
    wxWindow *parent = wxGetTopLevelParent(this);
    while (true) {
        if (draft) {
            draft = false;
            if (m_agentBar.EnsureReady()) {
                core::Agent &agent = m_agentBar.GetAgent();
                core::SummaryWriter writer(agent, m_project, m_agentBar.GetModel());
                std::string written;
                const std::string wanted = request.utf8_string();
                if (RunAgentWork(parent, m_agentBar, title,
                                 Utf8(agent.name()) + " is reading the " + self + ". This can take a few minutes.",
                                 [&](std::stop_token stop) { written = writer.write(wanted, stop); })) {
                    summary = Utf8(written);
                    drafted = true;
                }
            }
        }
        SummaryDialog dialog(parent, self, other, Utf8(m_agentBar.GetAgent().name()), summary, request, drafted);
        const int choice = dialog.ShowModal();
        summary = dialog.GetSummary();
        request = dialog.GetRequest();
        if (choice == kDraftSummaryId) {
            draft = true;
            continue;
        }
        if (choice != wxID_OK) {
            if (!drafted && summary.utf8_string() == original)
                return false;
            wxMessageDialog discard(parent, "Discard this summary?", title, wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
            discard.SetYesNoLabels("Discard", "Keep Editing");
            if (discard.ShowModal() == wxID_YES)
                return false;
            continue;
        }

        // Remembers the latest commit, to count the commits made since.
        std::string commit;
        if (m_project.versionControl()) {
            const core::Git git(m_project.root());
            if (git.installed()) {
                try {
                    RunWithProgress(parent, title, "Saving the summary...",
                                    [&](std::stop_token stop) { commit = git.head(stop); });
                } catch (const std::exception &) {
                    // saved without it
                }
            }
        }
        try {
            core::saveSummary(m_project, summary.utf8_string(), commit);
        } catch (const std::exception &error) {
            wxMessageDialog(parent, "The summary was not saved. " + Utf8(error.what()), title, wxOK | wxICON_ERROR)
                .ShowModal();
            continue;
        }
        m_agentBar.Report(core::LogKind::Info, "Saved the " + self.utf8_string() + "'s summary in AGENTS.md.");
        Reload();
        return true;
    }
}
