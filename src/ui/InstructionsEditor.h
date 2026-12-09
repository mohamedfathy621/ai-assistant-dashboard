#pragma once

#include "core/Project.h"

#include <wx/panel.h>

#include <functional>
#include <string>

class wxButton;
class wxStaticText;
class wxTextCtrl;

// Edits a project's instructions. Every version has its own text, which can be
// typed or loaded from a file and is only written to the project on Save.
class InstructionsEditor : public wxPanel
{
public:
    // onModifiedChanged runs whenever IsModified() changes.
    InstructionsEditor(wxWindow *parent, const core::Project &project, std::function<void()> onModifiedChanged);

    bool IsModified() const { return m_modified; }
    wxTextCtrl *GetTextCtrl() const { return m_text; }

    // Returns false if nothing was saved, because of an error or a cancel.
    bool Save();
    // Offers to save unsaved text. Returns false if the user cancels.
    bool ConfirmLeave();
    void ChooseFile();
    void LoadFile(const std::filesystem::path &file);
    // Loads a version's text, dropping unsaved changes: call ConfirmLeave() first.
    void ShowVersion(const core::Version &version);

private:
    void SetModified(bool modified);
    void SetMessage(const wxString &message, bool isError = false);
    std::string GetUtf8Text() const;

    const core::Project &m_project;
    std::function<void()> m_onModifiedChanged;
    core::Version m_version;
    std::string m_savedText; // what the file contained when last loaded or saved
    bool m_modified = false;

    wxButton *m_saveButton = nullptr;
    wxTextCtrl *m_text = nullptr;
    wxStaticText *m_message = nullptr;
};
