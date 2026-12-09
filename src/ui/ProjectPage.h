#pragma once

#include "core/Project.h"

#include <wx/panel.h>

// The contents of one tab: a single open project folder.
class ProjectPage : public wxPanel
{
public:
    ProjectPage(wxWindow *parent, core::Project project);

    const core::Project &GetProject() const { return m_project; }

private:
    core::Project m_project;
};
