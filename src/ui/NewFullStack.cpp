#include "ui/NewFullStack.h"

#include "core/FullStack.h"

#include <wx/dirdlg.h>
#include <wx/wx.h>

#include <stdexcept>

namespace fs = std::filesystem;

namespace {

wxString Utf8(const std::string &text)
{
    return wxString::FromUTF8(text);
}

class NewFullStackDialog : public wxDialog
{
public:
    NewFullStackDialog(wxWindow *parent, const fs::path &location)
        : wxDialog(parent, wxID_ANY, "New Full Stack Project", wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE, kNewFullStackName)
    {
        auto *intro = new wxStaticText(this, wxID_ANY,
                                       "Creates a new folder for the project, with a folder for the frontend and one "
                                       "for the backend inside. Each part gets an AGENTS.md that tells agents how to "
                                       "work in it and where the other part is, and its own git repository.");
        intro->Wrap(FromDIP(520));
        m_title = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                 "full-stack-title");
        m_title->SetHint("For example: My Shop");
        m_location = new wxTextCtrl(this, wxID_ANY, location.wstring(), wxDefaultPosition, wxDefaultSize, 0,
                                    wxDefaultValidator, "full-stack-location");
        auto *browse = new wxButton(this, wxID_ANY, "Browse...", wxDefaultPosition, wxDefaultSize, 0,
                                    wxDefaultValidator, "full-stack-browse");
        m_preview = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE,
                                     "full-stack-preview");
        m_template = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                    "full-stack-template");
        m_template->SetHint("Optional: a git URL or folder to start the frontend from");
        m_create = new wxButton(this, wxID_OK, "Create", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                "create-full-stack");

        auto *grid = new wxFlexGridSizer(3, FromDIP(wxSize(8, 8)));
        grid->AddGrowableCol(1);
        grid->Add(new wxStaticText(this, wxID_ANY, "Title"), wxSizerFlags().CenterVertical());
        grid->Add(m_title, wxSizerFlags().Expand());
        grid->AddSpacer(0);
        grid->Add(new wxStaticText(this, wxID_ANY, "Create in"), wxSizerFlags().CenterVertical());
        grid->Add(m_location, wxSizerFlags().Expand().CenterVertical());
        grid->Add(browse);
        grid->Add(new wxStaticText(this, wxID_ANY, "Frontend template"), wxSizerFlags().CenterVertical());
        grid->Add(m_template, wxSizerFlags().Expand().CenterVertical());
        grid->AddSpacer(0);

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer();
        buttons->Add(m_create, wxSizerFlags().Border(wxRIGHT, FromDIP(6)));
        buttons->Add(new wxButton(this, wxID_CANCEL));

        const auto wide = wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(intro, wide);
        sizer->Add(grid, wide);
        m_preview->SetMinSize(FromDIP(wxSize(520, 64)));
        sizer->Add(m_preview, wide);
        sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
        SetSizerAndFit(sizer);
        CentreOnParent();

        m_title->Bind(wxEVT_TEXT, [this](wxCommandEvent &) { Update(); });
        m_location->Bind(wxEVT_TEXT, [this](wxCommandEvent &) { Update(); });
        browse->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
            wxDirDialog dialog(this, "Where to create the project", m_location->GetValue(),
                               wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
            if (dialog.ShowModal() == wxID_OK)
                m_location->SetValue(dialog.GetPath());
        });
        Update();
        m_title->SetFocus();
    }

    std::string Title() const { return wxString(m_title->GetValue()).Trim().Trim(false).utf8_string(); }
    std::string Template() const { return wxString(m_template->GetValue()).Trim().Trim(false).utf8_string(); }
    fs::path Location() const { return fs::path(wxString(m_location->GetValue()).Trim().Trim(false).ToStdWstring()); }

private:

    // What would be created, or why it cannot be.
    void Update()
    {
        const std::string title = Title();
        wxString text;
        bool ok = false;
        std::error_code ec;
        if (title.empty())
            text = "Type a title for the project.";
        else if (const auto problem = core::titleProblem(title))
            text = Utf8(*problem);
        else if (Location().empty() || !fs::is_directory(Location(), ec))
            text = "Choose a folder that exists to create the project in.";
        else if (fs::exists(Location() / fs::path(std::u8string(title.begin(), title.end())), ec))
            text = "A folder named \"" + Utf8(title) + "\" is already there. Choose another title or location.";
        else {
            const fs::path root = Location() / fs::path(std::u8string(title.begin(), title.end()));
            text = "Creates " + wxString(root.wstring()) + "\nwith " +
                   Utf8(core::partFolder(title, core::Part::Frontend)) + " and " +
                   Utf8(core::partFolder(title, core::Part::Backend)) + " inside.";
            ok = true;
        }
        m_preview->SetLabel(text);
        m_preview->Wrap(FromDIP(520));
        m_create->Enable(ok);
        Layout();
    }

    wxTextCtrl *m_title;
    wxTextCtrl *m_location;
    wxTextCtrl *m_template;
    wxStaticText *m_preview;
    wxButton *m_create;
};

} // namespace

std::optional<NewFullStack> NewFullStackProject(wxWindow *parent, const fs::path &location)
{
    const wxString title = "New Full Stack Project";
    NewFullStackDialog dialog(parent, location);
    // Shown again, as it was, if the project cannot be created.
    while (dialog.ShowModal() == wxID_OK) {
        std::string gitProblem;
        fs::path root;
        try {
            root = core::createFullStack(dialog.Location(), dialog.Title(), gitProblem);
        } catch (const std::exception &error) {
            wxMessageDialog(parent, "The project was not created. " + Utf8(error.what()), title, wxOK | wxICON_ERROR)
                .ShowModal();
            continue;
        }
        if (!gitProblem.empty()) {
            wxMessageDialog warning(parent, "The project was created, but without git.", title, wxOK | wxICON_WARNING);
            warning.SetExtendedMessage(Utf8(gitProblem));
            warning.ShowModal();
        }
        return NewFullStack{root, dialog.Template()};
    }
    return std::nullopt;
}
