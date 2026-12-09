#pragma once

#include "core/Project.h"

#include <wx/panel.h>

#include <functional>

class InstructionsEditor;

// The contents of one tab: a project's files on the left, instructions on the right.
class ProjectPage : public wxPanel
{
public:
    ProjectPage(wxWindow *parent, core::Project project, std::function<void(ProjectPage *)> onTitleChanged);

    const core::Project &GetProject() const { return m_project; }
    InstructionsEditor *GetEditor() const { return m_editor; }
    // The tab title, marked with * while there is unsaved text.
    wxString GetTitle() const;

private:
    core::Project m_project;
    InstructionsEditor *m_editor = nullptr;
};
