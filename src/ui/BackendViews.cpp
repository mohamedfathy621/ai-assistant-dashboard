#include "ui/BackendViews.h"

#include "core/BackendDocs.h"
#include "core/Benchmarks.h"
#include "core/Diagrams.h"
#include "core/FullStack.h"
#include "core/Git.h"
#include "core/OpenApi.h"
#include "core/Schema.h"
#include "core/TextFile.h"
#include "ui/AgentBar.h"
#include "ui/AgentSteps.h"
#include "ui/DiagramImage.h"
#include "ui/WorkDialog.h"

#include <wx/filedlg.h>
#include <wx/listctrl.h>
#include <wx/radiobox.h>
#include <wx/scrolwin.h>
#include <wx/treectrl.h>
#include <wx/wx.h>

#include <chrono>
#include <optional>
#include <system_error>

namespace fs = std::filesystem;
using core::BackendDoc;

namespace {

constexpr std::size_t kMostListed = 30;

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

fs::path PathOf(const wxString &text)
{
    const std::string utf8 = text.utf8_string();
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

wxString Plural(std::size_t count, const wxString &word)
{
    return wxString::Format("%zu %s%s", count, word, count == 1 ? "" : "s");
}

wxString Age(std::chrono::system_clock::time_point when)
{
    using namespace std::chrono;
    const long long minutes = duration_cast<std::chrono::minutes>(system_clock::now() - when).count();
    if (minutes < 1)
        return "just now";
    if (minutes < 60)
        return wxString::Format("%lld minute%s ago", minutes, minutes == 1 ? "" : "s");
    if (minutes < 60 * 24)
        return wxString::Format("%lld hour%s ago", minutes / 60, minutes / 60 == 1 ? "" : "s");
    return wxString::Format("%lld day%s ago", minutes / (60 * 24), minutes / (60 * 24) == 1 ? "" : "s");
}

// Lines as a list, cut after the first few.
wxString Listed(const std::vector<std::string> &lines)
{
    wxString text;
    for (std::size_t i = 0; i < lines.size() && i < kMostListed; ++i)
        text += "\n- " + Utf8(lines[i]);
    if (lines.size() > kMostListed)
        text += wxString::Format("\n- and %zu more", lines.size() - kMostListed);
    return text;
}

bool IsDone(const core::Project &backend, const core::Version &version)
{
    const core::BenchmarkFile file(backend);
    return file.table(version).done;
}

wxString VersionLabel(const core::Version &version, const core::Version &current)
{
    return Utf8(version.toString()) + (version == current ? " (current)" : "");
}

// The versions with a snapshot, in a choice, with the given one chosen, or the latest.
wxChoice *VersionChoice(wxWindow *parent, const char *name, const std::vector<core::Version> &versions,
                        const core::Version &current, const std::optional<core::Version> &chosen)
{
    auto *choice = new wxChoice(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0, nullptr, 0, wxDefaultValidator,
                                name);
    for (const core::Version &version : versions)
        choice->Append(VersionLabel(version, current));
    int selection = static_cast<int>(versions.size()) - 1;
    for (std::size_t i = 0; i < versions.size(); ++i)
        if (chosen && versions[i] == *chosen)
            selection = static_cast<int>(i);
    if (selection >= 0)
        choice->SetSelection(selection);
    choice->Enable(!versions.empty());
    return choice;
}

wxStaticText *Bold(wxStaticText *text)
{
    text->SetFont(text->GetFont().Bold());
    return text;
}

// A changed file becomes the current version's snapshot, unless it is done.
bool CatchUp(const core::Project &backend, BackendDoc doc, const core::Version &current)
{
    if (IsDone(backend, current))
        return false;
    try {
        return core::takeSnapshot(backend, doc, current).outcome == core::SnapshotResult::Outcome::Saved;
    } catch (const std::exception &) {
        return false;
    }
}

// Saves the file, its snapshot and the rule, committed with version control.
// Returns false, having said why, if it failed.
bool SaveDoc(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, BackendDoc doc,
             const core::Version &version, const std::string &text, const wxString &title)
{
    std::string commit;
    try {
        RunWithProgress(parent, title, "Saving...", [&](std::stop_token stop) {
            const core::Git git(backend.root());
            const bool commits = backend.versionControl() && git.installed() && git.isRepository(stop);
            commit = core::saveDoc(backend, doc, version, text, commits, stop);
        });
    } catch (const std::exception &error) {
        wxMessageDialog failed(parent, "The " + Utf8(core::docName(doc)) + " was not saved.", title,
                               wxOK | wxICON_ERROR);
        failed.SetExtendedMessage(Utf8(error.what()));
        failed.ShowModal();
        return false;
    }
    agentBar.Report(core::LogKind::Info, "Saved " + core::docFileName(doc) + " as " + version.toString() +
                                             "'s snapshot" +
                                             (commit.empty() ? std::string(".") : ", committed as " + commit.substr(0, 7) + "."));
    return true;
}

bool RefuseDone(wxWindow *parent, const core::Project &backend, const core::Version &current, const wxString &what,
                const wxString &title)
{
    if (!IsDone(backend, current))
        return false;
    wxMessageDialog done(parent, Utf8(current.toString()) + " is done, so its " + what + " stays as it is.", title,
                         wxOK | wxICON_INFORMATION);
    done.SetExtendedMessage("Start the next version to update it.");
    done.ShowModal();
    return true;
}

bool UpdateSchema(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, const core::Version &current)
{
    const wxString title = "Update Schema";
    const wxString version = Utf8(current.toString());
    if (RefuseDone(parent, backend, current, "schema", title) || !agentBar.EnsureReady())
        return false;
    core::Agent &agent = agentBar.GetAgent();
    const wxString name = Utf8(agent.name());
    wxMessageDialog ask(parent, "Let " + name + " read the backend's code and update its schema for " + version + "?",
                        title, wxYES_NO | wxICON_QUESTION);
    ask.SetExtendedMessage("It reads the backend's models, migrations and other files; what it reads is sent to its "
                           "provider. It cannot change files or run commands. You see what it found before anything "
                           "is saved.");
    ask.SetYesNoLabels("Read the Schema", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;

    std::optional<core::DbSchema> before;
    try {
        if (core::hasDoc(backend, BackendDoc::Schema))
            before = core::parseSchema(core::readTextFile(core::docPath(backend, BackendDoc::Schema)));
    } catch (const std::exception &) {
        // written again from scratch
    }
    core::SchemaReader reader(agent, backend, agentBar.GetModel());
    core::DbSchema found;
    if (!RunAgentWork(parent, agentBar, title, name + " is reading the backend's schema. This can take a few minutes.",
                      [&](std::stop_token stop) { found = reader.read(before, stop); }))
        return false;

    std::vector<std::string> lines;
    if (before) {
        for (const core::SchemaChange &change : core::schemaChanges(*before, found))
            lines.push_back(core::describe(change));
        if (lines.empty() && before->database == found.database) {
            wxMessageDialog same(parent, "The schema is up to date.", title, wxOK | wxICON_INFORMATION);
            same.SetExtendedMessage(name + " found no changes since db-schema.json was last written.");
            same.ShowModal();
            return false;
        }
    } else {
        for (const core::Table &table : found.tables)
            lines.push_back(table.name + ": " + Plural(table.columns.size(), "column").utf8_string());
    }
    wxString details = found.database.empty() && found.tables.empty()
                           ? wxString("The backend uses no database.")
                           : (found.database.empty() ? wxString("Database not named") : Utf8(found.database)) + ", " +
                                 Plural(found.tables.size(), "table") + ".";
    if (!lines.empty())
        details += "\n\n" + wxString(before ? "Changes:" : "Tables:") + Listed(lines);
    if (const auto problems = core::schemaProblems(found); !problems.empty())
        details += "\n\nTo check:" + Listed(problems);
    details += "\n\nIt is saved in db-schema.json and as " + version + "'s snapshot" +
               (backend.versionControl() ? ", in a commit of its own." : ".");
    wxMessageDialog save(parent, "Save the schema " + name + " found for " + version + "?", title,
                         wxYES_NO | wxICON_QUESTION);
    save.SetExtendedMessage(details);
    save.SetYesNoLabels("Save", "Discard");
    if (save.ShowModal() != wxID_YES)
        return false;
    return SaveDoc(parent, agentBar, backend, BackendDoc::Schema, current, core::schemaText(found), title);
}

bool UpdateOpenApi(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, const core::Version &current)
{
    const bool starting = !core::hasDoc(backend, BackendDoc::OpenApi);
    const wxString title = starting ? "Initialize OpenAPI" : "Update OpenAPI";
    const wxString version = Utf8(current.toString());
    if (RefuseDone(parent, backend, current, "OpenAPI document", title) || !agentBar.EnsureReady())
        return false;
    core::Agent &agent = agentBar.GetAgent();
    const wxString name = Utf8(agent.name());
    wxMessageDialog ask(parent,
                        starting ? "Let " + name + " write the backend's OpenAPI document for " + version + "?"
                                 : "Let " + name + " bring the OpenAPI document up to date for " + version + "?",
                        title, wxYES_NO | wxICON_QUESTION);
    ask.SetExtendedMessage(
        "It reads the backend's code and writes an OpenAPI 3.1 document of its API; what it reads is sent to its "
        "provider. It cannot change files or run commands. You see what it wrote before anything is saved." +
        wxString(starting ? "\n\nOnce it is saved in openapi.json, agents that work on the backend are told to keep "
                            "it up to date, and each version keeps a snapshot of it."
                          : ""));
    ask.SetYesNoLabels(starting ? "Write It" : "Update It", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;

    std::string before;
    try {
        if (!starting)
            before = core::readTextFile(core::docPath(backend, BackendDoc::OpenApi));
    } catch (const std::exception &) {
    }
    core::OpenApiWriter writer(agent, backend, agentBar.GetModel());
    std::string written;
    if (!RunAgentWork(parent, agentBar, title,
                      name + " is writing the backend's OpenAPI document. This can take a few minutes.",
                      [&](std::stop_token stop) { written = writer.write(before, stop); }))
        return false;
    const core::OpenApiDoc doc = core::parseOpenApi(written);
    std::vector<std::string> lines;
    bool compared = false;
    try {
        if (!before.empty()) {
            const core::OpenApiDoc old = core::parseOpenApi(before);
            compared = true;
            for (const core::EndpointChange &change : core::endpointChanges(old, doc))
                lines.push_back(core::describe(change));
            if (core::formattedJson(before) == written) {
                wxMessageDialog same(parent, "The OpenAPI document is up to date.", title, wxOK | wxICON_INFORMATION);
                same.SetExtendedMessage(name + " changed nothing in openapi.json.");
                same.ShowModal();
                return false;
            }
        }
    } catch (const std::exception &) {
        compared = false;
    }
    if (!compared)
        for (const core::Endpoint &endpoint : doc.endpoints)
            lines.push_back(endpoint.method + " " + endpoint.path +
                            (endpoint.summary.empty() ? "" : ": " + endpoint.summary));
    wxString details = Utf8(doc.title) + " " + Utf8(doc.version) + ", OpenAPI " + Utf8(doc.openapi) + ", " +
                       Plural(doc.endpoints.size(), "endpoint") + ".";
    if (compared)
        details += lines.empty() ? wxString("\n\nThe endpoints are the same; their details changed.")
                                 : "\n\nChanges:" + Listed(lines);
    else if (!lines.empty())
        details += "\n\nEndpoints:" + Listed(lines);
    details += "\n\nIt is saved in openapi.json and as " + version + "'s snapshot" +
               (backend.versionControl() ? ", in a commit of its own." : ".");
    if (starting)
        details += " AGENTS.md tells agents to keep it up to date.";
    wxMessageDialog save(parent, "Save the OpenAPI document " + name + " wrote for " + version + "?", title,
                         wxYES_NO | wxICON_QUESTION);
    save.SetExtendedMessage(details);
    save.SetYesNoLabels("Save", "Discard");
    if (save.ShowModal() != wxID_YES)
        return false;
    return SaveDoc(parent, agentBar, backend, BackendDoc::OpenApi, current, written, title);
}

// ---- The schema ----

class SchemaView : public wxDialog
{
public:
    SchemaView(wxWindow *parent, const core::Project &backend, const core::Version &current, const wxString &agent,
               const std::optional<core::Version> &chosen)
        : wxDialog(parent, wxID_ANY, "Database Schema", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kSchemaViewName),
          m_backend(backend), m_current(current), m_versions(core::snapshotVersions(backend, BackendDoc::Schema))
    {
        auto *intro = new wxStaticText(this, wxID_ANY,
                                       "The schema agents keep in db-schema.json, as each version last had it.");
        m_choice = VersionChoice(this, "schema-version", m_versions, current, chosen);
        m_summary = Bold(new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "schema-summary"));
        m_tables = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(560, 280)),
                                  wxTR_HAS_BUTTONS | wxTR_HIDE_ROOT | wxTR_LINES_AT_ROOT | wxTR_SINGLE,
                                  wxDefaultValidator, "schema-tables");
        m_since = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "schema-since");
        m_changes = new wxListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(560, 110)), 0, nullptr, 0,
                                  wxDefaultValidator, "schema-changes");

        auto *update = new wxButton(this, kUpdateDocId, "Update Schema with " + agent + "...", wxDefaultPosition,
                                    wxDefaultSize, 0, wxDefaultValidator, "update-schema");
        update->SetToolTip(agent + " reads the backend's code and updates the schema for " +
                           Utf8(current.toString()) + ". You see what it found before anything is saved.");
        update->Enable(!IsDone(backend, current));
        update->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(kUpdateDocId); });

        auto *top = new wxBoxSizer(wxHORIZONTAL);
        top->Add(new wxStaticText(this, wxID_ANY, "Version:"), wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(6)));
        top->Add(m_choice, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(12)));
        top->Add(m_summary, wxSizerFlags(1).CenterVertical());
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(update);
        buttons->AddStretchSpacer();
        buttons->Add(new wxButton(this, wxID_CANCEL, "Close"));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        sizer->Add(top, wide);
        sizer->Add(m_tables, wxSizerFlags(3).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(m_since, wide);
        sizer->Add(m_changes, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(6)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        m_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { ShowVersion(); });
        ShowVersion();
    }

    std::optional<core::Version> GetVersion() const
    {
        const int at = m_choice->GetSelection();
        return at >= 0 ? std::optional(m_versions.at(static_cast<std::size_t>(at))) : std::nullopt;
    }

private:
    void ShowVersion()
    {
        m_tables->DeleteAllItems();
        m_changes->Clear();
        const wxTreeItemId root = m_tables->AddRoot("");
        const auto version = GetVersion();
        if (!version) {
            m_summary->SetLabel("No schema yet.");
            m_since->SetLabel("Update Schema lets the agent read it from the backend's code.");
            return;
        }
        core::DbSchema schema;
        try {
            schema = core::parseSchema(core::readSnapshot(m_backend, BackendDoc::Schema, *version).value_or(""));
        } catch (const std::exception &error) {
            m_summary->SetLabel("This snapshot cannot be read: " + Utf8(error.what()));
            m_since->SetLabel("");
            return;
        }
        m_summary->SetLabel((schema.database.empty() ? wxString("No database named") : Utf8(schema.database)) + ", " +
                            Plural(schema.tables.size(), "table"));
        for (const core::Table &table : schema.tables) {
            const wxTreeItemId item = m_tables->AppendItem(root, Utf8(table.name));
            for (const core::Column &column : table.columns)
                m_tables->AppendItem(item, Utf8(column.name + ": " + core::describe(column)));
            m_tables->Expand(item);
        }
        for (const std::string &problem : core::schemaProblems(schema))
            m_tables->AppendItem(root, Utf8("To check: " + problem));

        const auto previous = core::previousSnapshot(m_backend, BackendDoc::Schema, *version);
        if (!previous) {
            m_since->SetLabel("The first version with a schema.");
            return;
        }
        try {
            const core::DbSchema before =
                core::parseSchema(core::readSnapshot(m_backend, BackendDoc::Schema, *previous).value_or(""));
            const auto changes = core::schemaChanges(before, schema);
            m_since->SetLabel(changes.empty() ? "No changes since " + Utf8(previous->toString()) + "."
                                              : "Changes since " + Utf8(previous->toString()) + ":");
            for (const core::SchemaChange &change : changes)
                m_changes->Append(Utf8(core::describe(change)));
        } catch (const std::exception &) {
            m_since->SetLabel(Utf8(previous->toString()) + "'s snapshot cannot be read, so changes are not shown.");
        }
    }

    const core::Project &m_backend;
    core::Version m_current;
    std::vector<core::Version> m_versions;
    wxChoice *m_choice;
    wxStaticText *m_summary;
    wxTreeCtrl *m_tables;
    wxStaticText *m_since;
    wxListBox *m_changes;
};

// ---- The OpenAPI document ----

class ApiDocsView : public wxDialog
{
public:
    ApiDocsView(wxWindow *parent, const core::Project &backend, const core::Version &current, const wxString &agent,
                const std::optional<core::Version> &chosen)
        : wxDialog(parent, wxID_ANY, "API Documentation", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kApiDocsViewName),
          m_backend(backend), m_versions(core::snapshotVersions(backend, BackendDoc::OpenApi))
    {
        const bool started = core::hasDoc(backend, BackendDoc::OpenApi) || !m_versions.empty();
        auto *intro = new wxStaticText(
            this, wxID_ANY,
            started ? wxString("The OpenAPI document agents keep in openapi.json, as each version last had it.")
                    : wxString("This backend has no OpenAPI document yet. " + agent +
                               " can write one from the code: agents are then told to keep it up to date, and each "
                               "version keeps a snapshot of it."));
        intro->Wrap(FromDIP(620));
        m_choice = VersionChoice(this, "api-version", m_versions, current, chosen);
        m_summary = Bold(new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "api-summary"));
        m_endpoints = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(640, 260)),
                                     wxLC_REPORT | wxLC_SINGLE_SEL, wxDefaultValidator, "api-endpoints");
        m_endpoints->AppendColumn("Method", wxLIST_FORMAT_LEFT, FromDIP(80));
        m_endpoints->AppendColumn("Path", wxLIST_FORMAT_LEFT, FromDIP(220));
        m_endpoints->AppendColumn("Summary", wxLIST_FORMAT_LEFT, FromDIP(320));
        m_since = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "api-since");
        m_changes = new wxListBox(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(640, 100)), 0, nullptr, 0,
                                  wxDefaultValidator, "api-changes");

        auto *update = new wxButton(this, kUpdateDocId,
                                    started ? "Update with " + agent + "..." : "Initialize OpenAPI with " + agent + "...",
                                    wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                    started ? "update-openapi" : "init-openapi");
        update->Enable(!IsDone(backend, current));
        update->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(kUpdateDocId); });

        auto *top = new wxBoxSizer(wxHORIZONTAL);
        top->Add(new wxStaticText(this, wxID_ANY, "Version:"), wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(6)));
        top->Add(m_choice, wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(12)));
        top->Add(m_summary, wxSizerFlags(1).CenterVertical());
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->Add(update);
        buttons->AddStretchSpacer();
        buttons->Add(new wxButton(this, wxID_CANCEL, "Close"));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        sizer->Add(top, wide);
        sizer->Add(m_endpoints, wxSizerFlags(3).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14)));
        sizer->Add(m_since, wide);
        sizer->Add(m_changes, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(6)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();
        m_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { ShowVersion(); });
        ShowVersion();
    }

    std::optional<core::Version> GetVersion() const
    {
        const int at = m_choice->GetSelection();
        return at >= 0 ? std::optional(m_versions.at(static_cast<std::size_t>(at))) : std::nullopt;
    }

private:
    void ShowVersion()
    {
        m_endpoints->DeleteAllItems();
        m_changes->Clear();
        const auto version = GetVersion();
        if (!version) {
            m_summary->SetLabel("Not started.");
            m_since->SetLabel("");
            return;
        }
        core::OpenApiDoc doc;
        try {
            doc = core::parseOpenApi(core::readSnapshot(m_backend, BackendDoc::OpenApi, *version).value_or(""));
        } catch (const std::exception &error) {
            m_summary->SetLabel("This snapshot cannot be read: " + Utf8(error.what()));
            m_since->SetLabel("");
            return;
        }
        m_summary->SetLabel(Utf8(doc.title) + " " + Utf8(doc.version) + ", " +
                            Plural(doc.endpoints.size(), "endpoint"));
        for (const core::Endpoint &endpoint : doc.endpoints) {
            const long row = m_endpoints->InsertItem(m_endpoints->GetItemCount(), Utf8(endpoint.method));
            m_endpoints->SetItem(row, 1, Utf8(endpoint.path));
            m_endpoints->SetItem(row, 2, Utf8(endpoint.summary));
        }
        const auto previous = core::previousSnapshot(m_backend, BackendDoc::OpenApi, *version);
        if (!previous) {
            m_since->SetLabel("The first version with an OpenAPI document.");
            return;
        }
        try {
            const core::OpenApiDoc before =
                core::parseOpenApi(core::readSnapshot(m_backend, BackendDoc::OpenApi, *previous).value_or(""));
            const auto changes = core::endpointChanges(before, doc);
            m_since->SetLabel(changes.empty() ? "No endpoint changed since " + Utf8(previous->toString()) + "."
                                              : "Changes since " + Utf8(previous->toString()) + ":");
            for (const core::EndpointChange &change : changes)
                m_changes->Append(Utf8(core::describe(change)));
        } catch (const std::exception &) {
            m_since->SetLabel(Utf8(previous->toString()) + "'s snapshot cannot be read, so changes are not shown.");
        }
    }

    const core::Project &m_backend;
    std::vector<core::Version> m_versions;
    wxChoice *m_choice;
    wxStaticText *m_summary;
    wxListCtrl *m_endpoints;
    wxStaticText *m_since;
    wxListBox *m_changes;
};

// ---- Diagrams ----

struct DiagramChoice {
    int kind = 0;   // 0: the ERD, 1: the architecture
    int format = 0; // 0: Mermaid, 1: PNG
    std::optional<core::Version> version{};
};

// A diagram ready to save.
struct Diagram {
    std::string title;
    std::string markdown;
    core::Drawing drawing;
    wxString fileName; // without its extension
    fs::path folder;
};

// Where a full stack project's parts are, from the root or either part.
struct Places {
    std::string title;
    std::optional<fs::path> root;
    std::optional<core::Project> backend;
};

Places PlacesOf(const core::Project &project)
{
    Places places;
    places.root = core::fullStackRoot(project);
    if (const auto stack = core::fullStackOf(project)) {
        places.title = stack->title;
        places.backend = core::Project(core::partPath(project, *stack, core::Part::Backend));
    } else if (const auto part = core::partOf(project)) {
        places.title = part->title;
        if (part->part == core::Part::Backend)
            places.backend = project;
        else
            places.backend = core::Project(project.root().parent_path() / fs::path(std::u8string(
                                                                             part->other.begin(), part->other.end())));
    }
    return places;
}

class DiagramsView : public wxDialog
{
public:
    DiagramsView(wxWindow *parent, const Places &places, const wxString &agent, const DiagramChoice &choice)
        : wxDialog(parent, wxID_ANY, "Diagrams", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER, kDiagramsName),
          m_places(places), m_measure(DiagramMeasure())
    {
        if (places.backend)
            m_versions = core::snapshotVersions(*places.backend, BackendDoc::Schema);
        if (places.root)
            m_architecture = core::loadArchitecture(*places.root);

        const wxString kinds[] = {"ERD of the backend's database schema", "Architecture of the whole project"};
        m_kind = new wxRadioBox(this, wxID_ANY, "Diagram", wxDefaultPosition, wxDefaultSize, 2, kinds, 1,
                                wxRA_SPECIFY_COLS, wxDefaultValidator, "diagram-kind");
        m_kind->SetSelection(choice.kind);
        const core::Version latest = m_versions.empty() ? core::Version{} : m_versions.back();
        m_version = VersionChoice(this, "diagram-version", m_versions, latest, choice.version);
        m_status = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "architecture-status");
        m_describe = new wxButton(this, kDescribeArchitectureId, "Describe with " + agent + "...", wxDefaultPosition,
                                  wxDefaultSize, 0, wxDefaultValidator, "describe-architecture");
        m_describe->SetToolTip(agent + " reads both parts' files and describes the components and how they connect. "
                                       "The description is kept, so the diagram can be drawn again without it.");
        m_describe->Enable(places.root.has_value());
        m_describe->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(kDescribeArchitectureId); });
        const wxString formats[] = {"Mermaid (.md)", "PNG image"};
        m_format = new wxRadioBox(this, wxID_ANY, "Format", wxDefaultPosition, wxDefaultSize, 2, formats, 1,
                                  wxRA_SPECIFY_COLS, wxDefaultValidator, "diagram-format");
        m_format->SetSelection(choice.format);

        m_note = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, "diagram-note");
        m_preview = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(760, 420)),
                                         wxHSCROLL | wxVSCROLL | wxBORDER_THEME, "diagram-preview");
        m_preview->SetBackgroundColour(*wxWHITE);
        m_preview->SetScrollRate(FromDIP(10), FromDIP(10));
        m_image = new wxStaticBitmap(m_preview, wxID_ANY, wxBitmapBundle(), wxPoint(0, 0), wxDefaultSize, 0,
                                     "diagram-image");
        m_mermaid = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, FromDIP(wxSize(760, 420)),
                                   wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP, wxDefaultValidator,
                                   "diagram-mermaid");
        m_mermaid->SetFont(wxFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE)));

        m_save = new wxButton(this, kSaveDiagramId, "Save...", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                              "save-diagram");
        m_save->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(kSaveDiagramId); });

        auto *erdRow = new wxBoxSizer(wxHORIZONTAL);
        erdRow->Add(new wxStaticText(this, wxID_ANY, "Schema of:"), wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(6)));
        erdRow->Add(m_version, wxSizerFlags().CenterVertical());
        auto *architectureRow = new wxBoxSizer(wxHORIZONTAL);
        architectureRow->Add(m_status, wxSizerFlags(1).CenterVertical().Border(wxRIGHT, FromDIP(6)));
        architectureRow->Add(m_describe, wxSizerFlags().CenterVertical());
        auto *what = new wxBoxSizer(wxVERTICAL);
        what->Add(erdRow, wxSizerFlags().Expand().Border(wxBOTTOM, FromDIP(6)));
        what->Add(architectureRow, wxSizerFlags().Expand());
        auto *top = new wxBoxSizer(wxHORIZONTAL);
        top->Add(m_kind, wxSizerFlags().Border(wxRIGHT, FromDIP(12)));
        top->Add(what, wxSizerFlags(1).CenterVertical().Border(wxRIGHT, FromDIP(12)));
        top->Add(m_format);
        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer();
        buttons->Add(m_save, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL, "Close"));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(top, wide);
        sizer->Add(m_note, wide);
        sizer->Add(m_preview, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(8)));
        sizer->Add(m_mermaid, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(8)));
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        // Only one of the previews shows at a time, so only one is sized for.
        m_mermaid->Show(choice.format == 0);
        m_preview->Show(choice.format != 0);
        SetSizerAndFit(sizer);
        CentreOnParent();
        for (wxWindow *control : {static_cast<wxWindow *>(m_kind), static_cast<wxWindow *>(m_format)})
            control->Bind(wxEVT_RADIOBOX, [this](wxCommandEvent &) { ShowDiagram(); });
        m_version->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { ShowDiagram(); });
        ShowDiagram();
    }

    DiagramChoice GetChoice() const
    {
        DiagramChoice choice{m_kind->GetSelection(), m_format->GetSelection()};
        if (const int at = m_version->GetSelection(); at >= 0)
            choice.version = m_versions.at(static_cast<std::size_t>(at));
        return choice;
    }
    // The diagram shown, or nothing if there is none to save.
    const std::optional<Diagram> &GetDiagram() const { return m_diagram; }

private:
    std::optional<Diagram> MakeDiagram(wxString &why) const
    {
        const DiagramChoice choice = GetChoice();
        if (choice.kind == 0) {
            if (!m_places.backend) {
                why = "The backend is not found.";
                return std::nullopt;
            }
            if (!choice.version) {
                why = "The backend has no schema yet. Use Schema... in the backend's bar to let the agent read it.";
                return std::nullopt;
            }
            core::DbSchema schema;
            try {
                schema = core::parseSchema(
                    core::readSnapshot(*m_places.backend, BackendDoc::Schema, *choice.version).value_or(""));
            } catch (const std::exception &error) {
                why = "The schema of " + Utf8(choice.version->toString()) + " cannot be read: " + Utf8(error.what());
                return std::nullopt;
            }
            if (schema.tables.empty()) {
                why = "The schema of " + Utf8(choice.version->toString()) + " has no tables.";
                return std::nullopt;
            }
            const std::string title = m_places.title + " ERD, " + choice.version->toString();
            return Diagram{title, core::mermaidMarkdown(title, core::erdMermaid(schema)),
                           core::erdDrawing(schema, title, m_measure), "erd-" + Utf8(choice.version->toString()),
                           m_places.backend->root()};
        }
        if (!m_places.root) {
            why = "The full stack project's root is not found, so its architecture cannot be read.";
            return std::nullopt;
        }
        if (!m_architecture) {
            why = "The architecture is not described yet. Describe lets the agent read both parts.";
            return std::nullopt;
        }
        const std::string title = m_places.title + " architecture";
        return Diagram{title, core::mermaidMarkdown(title, core::architectureMermaid(m_architecture->architecture)),
                       core::architectureDrawing(m_architecture->architecture, title, m_measure), "architecture",
                       *m_places.root};
    }

    void ShowDiagram()
    {
        const bool erd = m_kind->GetSelection() == 0;
        m_version->Enable(erd && !m_versions.empty());
        m_status->SetLabel(!m_places.root     ? wxString("The project's root is not found.")
                           : m_architecture   ? "Described " + Age(m_architecture->when) + "."
                                              : wxString("Not described yet."));
        wxString why;
        m_diagram = MakeDiagram(why);
        m_save->Enable(m_diagram.has_value());
        const bool png = m_format->GetSelection() == 1;
        m_note->SetLabel(m_diagram ? (png ? wxString("The image, as it will be saved.")
                                          : wxString("The Mermaid code, as it will be saved. GitHub, VS Code and "
                                                     "other Markdown viewers draw it."))
                                   : why);
        m_preview->Show(m_diagram && png);
        m_mermaid->Show(m_diagram && !png);
        if (m_diagram) {
            m_image->SetBitmap(wxBitmap(DrawDiagram(m_diagram->drawing, GetDPIScaleFactor())));
            m_image->SetSize(m_image->GetBestSize());
            m_preview->SetVirtualSize(m_image->GetBestSize());
            m_mermaid->SetValue(Utf8(m_diagram->markdown));
        }
        Layout();
    }

    const Places &m_places;
    core::MeasureText m_measure;
    std::vector<core::Version> m_versions;
    std::optional<core::SavedArchitecture> m_architecture;
    std::optional<Diagram> m_diagram;
    wxRadioBox *m_kind;
    wxChoice *m_version;
    wxStaticText *m_status;
    wxButton *m_describe;
    wxRadioBox *m_format;
    wxStaticText *m_note;
    wxScrolledWindow *m_preview;
    wxStaticBitmap *m_image;
    wxTextCtrl *m_mermaid;
    wxButton *m_save;
};

bool DescribeArchitecture(wxWindow *parent, AgentBar &agentBar, const fs::path &root)
{
    const wxString title = "Describe the Architecture";
    if (!agentBar.EnsureReady())
        return false;
    core::Agent &agent = agentBar.GetAgent();
    const wxString name = Utf8(agent.name());
    wxMessageDialog ask(parent, "Let " + name + " read both parts and describe the project's architecture?", title,
                        wxYES_NO | wxICON_QUESTION);
    ask.SetExtendedMessage("It reads the frontend's and the backend's files; what it reads is sent to its provider. "
                           "It cannot change files or run commands. The description is kept in the project, so the "
                           "diagram can be drawn again without it.");
    ask.SetYesNoLabels("Describe", "Cancel");
    if (ask.ShowModal() != wxID_YES)
        return false;
    core::ArchitectureReader reader(agent, root, agentBar.GetModel());
    core::Architecture architecture;
    if (!RunAgentWork(parent, agentBar, title, name + " is reading both parts. This can take a few minutes.",
                      [&](std::stop_token stop) { architecture = reader.read(stop); }))
        return false;
    try {
        core::saveArchitecture(root, architecture);
    } catch (const std::exception &error) {
        wxMessageDialog(parent, "The description could not be saved. " + Utf8(error.what()), title,
                        wxOK | wxICON_ERROR)
            .ShowModal();
        return false;
    }
    agentBar.Report(core::LogKind::Info, "Saved the architecture: " + std::to_string(architecture.nodes.size()) +
                                             " components, " + std::to_string(architecture.edges.size()) +
                                             " connections.");
    return true;
}

bool SaveDiagram(wxWindow *parent, AgentBar &agentBar, const Diagram &diagram, bool png)
{
    const wxString title = "Save the Diagram";
    std::error_code ec;
    const fs::path docs = diagram.folder / "docs";
    const fs::path folder = fs::is_directory(docs, ec) ? docs : diagram.folder;
    wxFileDialog choose(parent, title, wxString(folder.wstring()), diagram.fileName + (png ? ".png" : ".md"),
                        png ? "PNG images (*.png)|*.png" : "Markdown files (*.md)|*.md",
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (choose.ShowModal() != wxID_OK || choose.GetPath().empty())
        return false;
    const fs::path file = PathOf(choose.GetPath());
    wxString error;
    if (png) {
        error = SaveDiagramPng(diagram.drawing, file);
    } else {
        try {
            core::writeTextFile(file, diagram.markdown);
        } catch (const std::exception &failed) {
            error = Utf8(failed.what());
        }
    }
    if (!error.empty()) {
        wxMessageDialog(parent, error, title, wxOK | wxICON_ERROR).ShowModal();
        return false;
    }
    const std::u8string shown = file.u8string();
    agentBar.Report(core::LogKind::Info, "Saved the diagram as " + std::string(shown.begin(), shown.end()) + ".");
    wxMessageDialog done(parent, "The diagram is saved.", title, wxOK | wxICON_INFORMATION);
    done.SetExtendedMessage(choose.GetPath());
    done.ShowModal();
    return true;
}

} // namespace

bool ShowSchema(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, const core::Version &current)
{
    bool changed = CatchUp(backend, BackendDoc::Schema, current);
    std::optional<core::Version> chosen;
    while (true) {
        SchemaView view(parent, backend, current, Utf8(agentBar.GetAgent().name()), chosen);
        const int answer = view.ShowModal();
        chosen = view.GetVersion();
        if (answer != kUpdateDocId)
            return changed;
        if (UpdateSchema(parent, agentBar, backend, current)) {
            changed = true;
            chosen = current;
        }
    }
}

bool ShowApiDocs(wxWindow *parent, AgentBar &agentBar, const core::Project &backend, const core::Version &current)
{
    bool changed = CatchUp(backend, BackendDoc::OpenApi, current);
    std::optional<core::Version> chosen;
    while (true) {
        ApiDocsView view(parent, backend, current, Utf8(agentBar.GetAgent().name()), chosen);
        const int answer = view.ShowModal();
        chosen = view.GetVersion();
        if (answer != kUpdateDocId)
            return changed;
        if (UpdateOpenApi(parent, agentBar, backend, current)) {
            changed = true;
            chosen = current;
        }
    }
}

bool ShowDiagrams(wxWindow *parent, AgentBar &agentBar, const core::Project &project)
{
    const Places places = PlacesOf(project);
    bool changed = false;
    DiagramChoice choice;
    // The architecture first where there is no schema to draw.
    if (!places.backend || core::snapshotVersions(*places.backend, BackendDoc::Schema).empty())
        choice.kind = 1;
    while (true) {
        std::optional<Diagram> diagram;
        int answer = wxID_CANCEL;
        {
            DiagramsView view(parent, places, Utf8(agentBar.GetAgent().name()), choice);
            answer = view.ShowModal();
            choice = view.GetChoice();
            diagram = view.GetDiagram();
        }
        if (answer == kDescribeArchitectureId && places.root) {
            if (DescribeArchitecture(parent, agentBar, *places.root)) {
                changed = true;
                choice.kind = 1;
            }
        } else if (answer == kSaveDiagramId && diagram) {
            changed = SaveDiagram(parent, agentBar, *diagram, choice.format == 1) || changed;
        } else {
            return changed;
        }
    }
}
