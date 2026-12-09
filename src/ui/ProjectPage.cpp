#include "ui/ProjectPage.h"

#include "ui/FolderTree.h"

#include <wx/sizer.h>

ProjectPage::ProjectPage(wxWindow *parent, core::Project project)
    : wxPanel(parent), m_project(std::move(project))
{
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(new FolderTree(this, m_project.root(), m_project.name()), wxSizerFlags(1).Expand());
    SetSizer(sizer);
}
