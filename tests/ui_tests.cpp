#include "check.h"
#include "core/Session.h"
#include "ui/MainFrame.h"
#include "ui/ProjectPage.h"

#include <wx/app.h>
#include <wx/init.h>
#include <wx/statusbr.h>

#include <windows.h>

namespace fs = std::filesystem;

namespace {

void testTabsAndSession(const fs::path &dir)
{
    const fs::path session = dir / "session.txt";
    const fs::path a = dir / "a", b = dir / "b", c = dir / "c";
    for (const auto &folder : {a, b, c})
        fs::create_directories(folder / "sub");

    auto *frame = new MainFrame(session);
    frame->Show();
    CHECK(!frame->GetTabs()->IsShown());
    frame->OpenFolders({a, b, c});
    CHECK(frame->GetTabs()->IsShown());
    CHECK(frame->GetTabs()->GetPageCount() == 3);
    CHECK(frame->GetTabs()->GetPageText(0) == "a");

    // Already open, spelled differently: selected, not opened again.
    frame->OpenFolders({dir / "B" / ""});
    CHECK(frame->GetTabs()->GetPageCount() == 3);
    CHECK(frame->GetTabs()->GetSelection() == 1);
    frame->Close();
    wxTheApp->ProcessPendingEvents();
    wxTheApp->ProcessIdle();

    fs::remove_all(a);
    frame = new MainFrame(session);
    frame->Show();
    frame->RestoreSession();
    CHECK(frame->GetTabs()->GetPageCount() == 2);
    CHECK(frame->GetCurrentPage()->GetProject().isSameFolder(b));
    CHECK(frame->GetStatusBar()->GetStatusText().Contains("not found"));
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(core::loadSession(session).folders.size() == 2);
}

// Internal wxWidgets errors must fail the tests, not just be printed.
void onAssert(const wxString &file, int line, const wxString &, const wxString &condition, const wxString &message)
{
    ++g_failures;
    std::cerr << file << ":" << line << ": wxWidgets assert: " << condition << " " << message << "\n";
}

} // namespace

int main(int argc, char **argv)
{
    wxSetAssertHandler(onAssert);
    wxApp::SetInstance(new wxApp);
    wxInitializer init(argc, argv);
    if (!init.IsOk())
        return 1;
    wxTheApp->SetAppearance(wxApp::Appearance::Dark);
    wxTheApp->SetExitOnFrameDelete(false);

    const fs::path dir = fs::temp_directory_path() / ("dashboard-ui-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    testTabsAndSession(dir);
    fs::remove_all(dir);
    std::cout << (g_failures ? "FAILED\n" : "All UI tests passed\n");
    return g_failures ? 1 : 0;
}
