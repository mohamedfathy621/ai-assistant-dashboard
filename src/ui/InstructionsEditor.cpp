#include "ui/InstructionsEditor.h"

#include "core/TextFile.h"

#include <wx/filedlg.h>
#include <wx/textdlg.h>
#include <wx/wx.h>

#include <algorithm>
#include <stdexcept>

InstructionsEditor::InstructionsEditor(wxWindow *parent, const core::Project &project,
                                       std::function<void()> onModifiedChanged)
    : wxPanel(parent), m_project(project), m_onModifiedChanged(std::move(onModifiedChanged)),
      m_versions(project.versions())
{
    m_versionChoice = new wxChoice(this, wxID_ANY);
    auto *newButton = new wxButton(this, wxID_ANY, "New Version...");
    auto *loadButton = new wxButton(this, wxID_ANY, "Load File...");
    m_saveButton = new wxButton(this, wxID_ANY, "Save");
    m_saveButton->Disable();
    m_text = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE);
    m_message = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                 wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);

    const auto item = wxSizerFlags().CenterVertical().Border(wxRIGHT, FromDIP(6));
    auto *row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(new wxStaticText(this, wxID_ANY, "Instructions for"), item);
    row->Add(m_versionChoice, item);
    row->Add(newButton, item);
    row->AddStretchSpacer();
    row->Add(loadButton, item);
    row->Add(m_saveButton, wxSizerFlags().CenterVertical());

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(row, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    sizer->Add(m_text, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, FromDIP(8)));
    sizer->Add(m_message, wxSizerFlags().Expand().Border(wxALL, FromDIP(8)));
    SetSizer(sizer);

    m_versionChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent &event) {
        SelectVersion(m_versions.at(event.GetSelection()));
    });
    newButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { AskNewVersion(); });
    loadButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { ChooseFile(); });
    m_saveButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Save(); });
    m_text->Bind(wxEVT_TEXT, [this](wxCommandEvent &) { SetModified(true); });

    ShowVersion(m_versions.empty() ? core::Version{} : m_versions.back());
}

std::string InstructionsEditor::GetUtf8Text() const
{
    return m_text->GetValue().utf8_string();
}

bool InstructionsEditor::Save()
{
    if (!m_modified)
        return true;

    // Something else, such as an agent, may have changed the file meanwhile.
    bool changedOnDisk = false;
    try {
        changedOnDisk = m_project.loadInstructions(m_version) != m_savedText;
    } catch (const std::runtime_error &) {
        changedOnDisk = true;
    }
    if (changedOnDisk) {
        wxMessageDialog dialog(this, "The saved instructions were changed outside this app. Replace them with your text?",
                               "Instructions changed", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
        dialog.SetYesNoLabels("Replace", "Cancel");
        if (dialog.ShowModal() != wxID_YES)
            return false;
    }

    const std::string text = GetUtf8Text();
    try {
        m_project.saveInstructions(m_version, text);
    } catch (const std::runtime_error &error) {
        SetMessage(wxString("Not saved. ") + error.what(), true);
        return false;
    }
    m_savedText = text;
    SetModified(false);
    SetMessage("Saved to " + wxString(m_project.instructionsFile(m_version).wstring()));
    return true;
}

bool InstructionsEditor::ConfirmLeave()
{
    if (!m_modified)
        return true;

    wxMessageDialog dialog(this,
                           wxString::Format("Save the instructions for %s in \"%s\"?", m_version.toString(),
                                            wxString(m_project.name())),
                           "Unsaved instructions", wxYES_NO | wxCANCEL | wxICON_QUESTION);
    dialog.SetYesNoCancelLabels("Save", "Don't Save", "Cancel");
    switch (dialog.ShowModal()) {
    case wxID_YES:
        return Save();
    case wxID_NO:
        return true;
    default:
        return false;
    }
}

void InstructionsEditor::ChooseFile()
{
    wxFileDialog dialog(this, "Load instructions from a file", m_project.root().wstring(), "",
                        "Text files (*.txt;*.md)|*.txt;*.md", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK)
        LoadFile(dialog.GetPath().ToStdWstring());
}

void InstructionsEditor::LoadFile(const std::filesystem::path &file)
{
    std::string text;
    try {
        text = core::readTextFile(file);
    } catch (const std::runtime_error &error) {
        SetMessage(wxString(file.filename().wstring()) + " was not loaded. " + error.what(), true);
        return;
    }

    if (!m_text->IsEmpty()) {
        wxMessageDialog dialog(this, "Replace the current text with the contents of this file?", "Load file",
                               wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
        dialog.SetYesNoLabels("Replace", "Cancel");
        if (dialog.ShowModal() != wxID_YES)
            return;
    }
    m_text->ChangeValue(wxString::FromUTF8(text));
    SetModified(true);
    SetMessage("Loaded " + wxString(file.filename().wstring()) + ". Press Save to keep it in the project.");
}

void InstructionsEditor::AskNewVersion()
{
    core::Version next = m_versions.back();
    ++next.patch;
    wxTextEntryDialog dialog(this, "Version number, for example V-0.0.2:", "New version", next.toString());
    while (dialog.ShowModal() == wxID_OK) {
        const auto version = core::Version::parse(dialog.GetValue().Trim().Trim(false).utf8_string());
        if (version) {
            SelectVersion(*version);
            return;
        }
        wxMessageDialog(this, "Please use three numbers separated by dots, such as V-0.0.2.", "New version",
                        wxOK | wxICON_INFORMATION)
            .ShowModal();
    }
}

void InstructionsEditor::SelectVersion(const core::Version &version)
{
    if (version != m_version && ConfirmLeave())
        ShowVersion(version);
    else
        UpdateVersionList(); // put the list back on the current version
}

void InstructionsEditor::ShowVersion(const core::Version &version)
{
    m_version = version;
    UpdateVersionList();
    m_savedText.clear();
    SetMessage("");
    try {
        m_savedText = m_project.loadInstructions(version);
        if (m_savedText.empty())
            SetMessage("Type the instructions for this version, or load them from a .txt or .md file.");
    } catch (const std::runtime_error &error) {
        SetMessage(wxString("The saved instructions could not be loaded. ") + error.what(), true);
    }
    m_text->ChangeValue(wxString::FromUTF8(m_savedText));
    SetModified(false);
}

void InstructionsEditor::UpdateVersionList()
{
    const auto position = std::lower_bound(m_versions.begin(), m_versions.end(), m_version);
    const int index = static_cast<int>(position - m_versions.begin());
    if (position == m_versions.end() || *position != m_version)
        m_versions.insert(position, m_version);

    wxArrayString names;
    for (const core::Version &version : m_versions)
        names.push_back(version.toString());
    m_versionChoice->Set(names);
    m_versionChoice->SetSelection(index);
    Layout();
}

void InstructionsEditor::SetModified(bool modified)
{
    if (m_modified == modified)
        return;
    m_modified = modified;
    m_saveButton->Enable(modified);
    if (modified)
        SetMessage("");
    m_onModifiedChanged();
}

void InstructionsEditor::SetMessage(const wxString &message, bool isError)
{
    m_message->SetForegroundColour(isError ? wxColour(255, 120, 120) : wxColour(160, 160, 160));
    m_message->SetLabelText(message);
    m_message->SetToolTip(message);
    m_message->Refresh();
}
