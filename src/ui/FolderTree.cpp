#include "ui/FolderTree.h"

#include <wx/artprov.h>
#include <wx/wupdlock.h>

#include <shlwapi.h>

#include <algorithm>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {

enum Icon { kFolder, kFolderOpen, kFile };

struct FolderData : wxTreeItemData {
    explicit FolderData(fs::path p) : path(std::move(p)) {}
    fs::path path;
};

struct Entry {
    std::wstring name;
    bool isFolder;
};

} // namespace

FolderTree::FolderTree(wxWindow *parent, const fs::path &root, const wxString &name)
    : wxTreeCtrl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                 wxTR_HAS_BUTTONS | wxTR_NO_LINES | wxTR_FULL_ROW_HIGHLIGHT | wxBORDER_NONE)
{
    SetImages({wxArtProvider::GetBitmapBundle(wxART_FOLDER, wxART_LIST),
               wxArtProvider::GetBitmapBundle(wxART_FOLDER_OPEN, wxART_LIST),
               wxArtProvider::GetBitmapBundle(wxART_NORMAL_FILE, wxART_LIST)});
    Bind(wxEVT_TREE_ITEM_EXPANDING, &FolderTree::OnExpanding, this);
    Bind(wxEVT_TREE_ITEM_COLLAPSED, &FolderTree::OnCollapsed, this);

    const auto item = AddRoot(name, kFolder, -1, new FolderData(root));
    SetItemImage(item, kFolderOpen, wxTreeItemIcon_Expanded);
    SetItemHasChildren(item);
    Expand(item);
}

void FolderTree::Reload()
{
    const auto root = GetRootItem();
    wxWindowUpdateLocker lock(this);
    DeleteChildren(root);
    SetItemHasChildren(root);
    Populate(root);
    Expand(root);
}

void FolderTree::OnExpanding(wxTreeEvent &event)
{
    if (GetChildrenCount(event.GetItem(), false) == 0)
        Populate(event.GetItem());
}

void FolderTree::OnCollapsed(wxTreeEvent &event)
{
    DeleteChildren(event.GetItem());
    SetItemHasChildren(event.GetItem());
}

void FolderTree::Populate(const wxTreeItemId &item)
{
    const fs::path folder = static_cast<FolderData *>(GetItemData(item))->path;

    std::vector<Entry> entries;
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code typeError;
        entries.push_back({it->path().filename().wstring(), it->is_directory(typeError)});
    }
    const bool unreadable = static_cast<bool>(ec);

    // Folders first, then the same order as File Explorer ("2" before "10").
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if (a.isFolder != b.isFolder)
            return a.isFolder;
        return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
    });

    wxWindowUpdateLocker lock(this);
    for (const Entry &entry : entries) {
        if (entry.isFolder) {
            const auto child = AppendItem(item, entry.name, kFolder, -1, new FolderData(folder / entry.name));
            SetItemImage(child, kFolderOpen, wxTreeItemIcon_Expanded);
            SetItemHasChildren(child);
        } else {
            AppendItem(item, entry.name, kFile);
        }
    }
    if (unreadable)
        SetItemTextColour(AppendItem(item, "(this folder could not be read)"), *wxLIGHT_GREY);
    if (entries.empty() && !unreadable)
        SetItemHasChildren(item, false);
}
