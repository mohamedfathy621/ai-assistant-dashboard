#include "ui/ProjectPage.h"

#include "ui/FolderTree.h"
#include "ui/InstructionsEditor.h"

#include <wx/sizer.h>
#include <wx/splitter.h>

ProjectPage::ProjectPage(wxWindow *parent, core::Project project, std::function<void(ProjectPage *)> onTitleChanged)
    : wxPanel(parent), m_project(std::move(project))
{
    auto *splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    splitter->SetMinimumPaneSize(FromDIP(120));
    auto *tree = new FolderTree(splitter, m_project.root(), m_project.name());
    m_editor = new InstructionsEditor(splitter, m_project, [this, onTitleChanged] { onTitleChanged(this); });
    splitter->SplitVertically(tree, m_editor, FromDIP(280));

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(splitter, wxSizerFlags(1).Expand());
    SetSizer(sizer);
}

wxString ProjectPage::GetTitle() const
{
    return (m_editor->IsModified() ? "* " : "") + wxString(m_project.name());
}
