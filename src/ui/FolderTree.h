#pragma once

#include <wx/treectrl.h>

#include <filesystem>

// Shows the files in one folder. Subfolders are read when they are expanded,
// so large projects open quickly; collapsing and expanding refreshes them.
class FolderTree : public wxTreeCtrl
{
public:
    FolderTree(wxWindow *parent, const std::filesystem::path &root, const wxString &name);
    // Reads the folder again, with its subfolders collapsed.
    void Reload();

private:
    void OnExpanding(wxTreeEvent &event);
    void OnCollapsed(wxTreeEvent &event);
    void Populate(const wxTreeItemId &item);
};
