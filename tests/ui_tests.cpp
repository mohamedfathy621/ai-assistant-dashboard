#include "check.h"
#include "core/Session.h"
#include "core/TextFile.h"
#include "ui/BenchmarkPanel.h"
#include "ui/InstructionsEditor.h"
#include "ui/MainFrame.h"
#include "ui/ProjectPage.h"

#include <wx/app.h>
#include <wx/init.h>
#include <wx/modalhook.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>

#include <windows.h>

#include <deque>

namespace fs = std::filesystem;

namespace {

// Answers dialogs instead of showing them. An unexpected dialog is a failure.
class DialogAnswers : public wxModalDialogHook
{
public:
    DialogAnswers() { Register(); }
    void Expect(int answer) { m_answers.push_back(answer); }
    bool AllUsed() const { return m_answers.empty(); }

protected:
    int Enter(wxDialog *) override
    {
        CHECK(!m_answers.empty());
        if (m_answers.empty())
            return wxID_CANCEL;
        const int answer = m_answers.front();
        m_answers.pop_front();
        return answer;
    }

private:
    std::deque<int> m_answers;
};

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

void testInstructions(const fs::path &dir)
{
    const fs::path a = dir / "ia", b = dir / "ib";
    fs::create_directories(a);
    fs::create_directories(b);
    const std::string arabic = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7\nline 2";
    const fs::path input = dir / "input.md";
    core::writeTextFile(input, arabic);

    DialogAnswers dialogs;
    auto *frame = new MainFrame(dir / "instructions-session.txt");
    frame->Show();
    frame->OpenFolders({a, b});
    auto *first = frame->GetPage(0)->GetEditor();
    auto *second = frame->GetPage(1)->GetEditor();
    const core::Project &project = frame->GetPage(0)->GetProject();

    // Each tab keeps its own text, and typing writes nothing to disk.
    first->GetTextCtrl()->SetValue("typed in a");
    second->GetTextCtrl()->SetValue("typed in b");
    frame->GetTabs()->SetSelection(0);
    frame->GetTabs()->SetSelection(1);
    CHECK(first->GetTextCtrl()->GetValue() == "typed in a");
    CHECK(second->GetTextCtrl()->GetValue() == "typed in b");
    CHECK(frame->GetTabs()->GetPageText(0) == "* ia");
    CHECK(fs::is_empty(a));
    CHECK(first->Save());
    CHECK(frame->GetTabs()->GetPageText(0) == "ia");
    CHECK(project.loadInstructions({0, 0, 1}) == "typed in a");

    // Loading asks before replacing text.
    dialogs.Expect(wxID_NO);
    first->LoadFile(input);
    CHECK(first->GetTextCtrl()->GetValue() == "typed in a");
    dialogs.Expect(wxID_YES);
    first->LoadFile(input);
    CHECK(first->Save());
    CHECK(project.loadInstructions({0, 0, 1}) == arabic);

    // Versions have separate text. Cancelling stays on the current version.
    core::BenchmarkFile(project).save({0, 0, 2}, {});
    auto *page = frame->GetPage(0);
    page->RefreshFromDisk();
    page->SelectVersion({0, 0, 2});
    CHECK(first->GetTextCtrl()->IsEmpty());
    const std::string large(200000, 'x');
    core::writeTextFile(input, large);
    first->LoadFile(input);
    dialogs.Expect(wxID_CANCEL);
    page->SelectVersion({0, 0, 1});
    CHECK((page->GetVersion() == core::Version{0, 0, 2}));
    dialogs.Expect(wxID_YES);
    page->SelectVersion({0, 0, 1});
    CHECK(first->GetTextCtrl()->GetValue().utf8_string() == arabic);
    CHECK(project.loadInstructions({0, 0, 2}) == large);

    // A file changed by something else is not silently overwritten.
    first->GetTextCtrl()->SetValue("mine");
    project.saveInstructions({0, 0, 1}, "theirs");
    dialogs.Expect(wxID_NO);
    CHECK(!first->Save());
    CHECK(project.loadInstructions({0, 0, 1}) == "theirs");
    dialogs.Expect(wxID_YES);
    CHECK(first->Save());
    CHECK(project.loadInstructions({0, 0, 1}) == "mine");

    // Closing the window asks about unsaved text, and can be cancelled.
    dialogs.Expect(wxID_CANCEL);
    CHECK(!frame->Close());
    CHECK(second->GetTextCtrl()->GetValue() == "typed in b");
    dialogs.Expect(wxID_NO);
    CHECK(frame->Close());
    wxTheApp->ProcessIdle();
    CHECK(fs::is_empty(b));
    CHECK(dialogs.AllUsed());

    // Reopening shows the newest saved version.
    frame = new MainFrame(dir / "instructions-session.txt");
    frame->RestoreSession();
    CHECK((frame->GetPage(0)->GetVersion() == core::Version{0, 0, 2}));
    frame->Close();
    wxTheApp->ProcessIdle();
}

void testBenchmarks(const fs::path &dir)
{
    using core::Check;
    const fs::path root = dir / "benchmarks";
    fs::create_directories(root);

    DialogAnswers dialogs;
    auto *frame = new MainFrame(dir / "benchmarks-session.txt");
    frame->Show();
    frame->OpenFolders({root});
    auto *page = frame->GetPage(0);
    auto *panel = page->GetBenchmarks();
    const core::Project &project = page->GetProject();
    const auto saved = [&](const core::Version &version) { return core::BenchmarkFile(project).table(version); };

    // Opening a project writes nothing, and an empty table cannot be done.
    CHECK(fs::is_empty(root));
    panel->SetVersionDone(true);
    CHECK(!panel->GetTable().done);
    CHECK(!page->CanStartVersion());

    // Every change is saved at once, and checks go in order.
    panel->Add({"one", "metric"});
    panel->Add({"two", ""});
    panel->SetCheck(0, Check::Reviewed, true);
    CHECK(saved({0, 0, 1}).checksMade() == 0);
    panel->SetCheck(0, Check::Done, true);
    panel->SetCheck(0, Check::Reviewed, true);
    CHECK(saved({0, 0, 1}).checksMade() == 2);
    panel->Move(0, -1);
    panel->Move(1, +1);
    CHECK(saved({0, 0, 1}).benchmarks.at(0).title == "one");
    panel->Move(0, +1);
    CHECK(saved({0, 0, 1}).benchmarks.at(0).title == "two");
    panel->Delete(0);
    CHECK(saved({0, 0, 1}).benchmarks.size() == 1);

    // The version can only be done, and the next one started, when all is met.
    panel->SetVersionDone(true);
    CHECK(!saved({0, 0, 1}).done);
    panel->SetCheck(0, Check::Merged, true);
    page->StartVersion({0, 0, 2});
    CHECK((page->GetVersion() == core::Version{0, 0, 1}));
    panel->SetVersionDone(true);
    CHECK(saved({0, 0, 1}).done);
    CHECK(page->CanStartVersion());

    // A version that is done is locked until it is reopened.
    panel->SetCheck(0, Check::Done, false);
    panel->Add({"late", ""});
    panel->Delete(0);
    CHECK(saved({0, 0, 1}).allMet() && saved({0, 0, 1}).benchmarks.size() == 1);
    panel->SetVersionDone(false);
    CHECK(!saved({0, 0, 1}).done && !page->CanStartVersion());
    panel->SetVersionDone(true);

    // Each version has its own table, and old numbers are refused.
    page->StartVersion({0, 0, 1});
    CHECK((page->GetVersion() == core::Version{0, 0, 1}));
    page->StartVersion({0, 0, 2});
    CHECK((page->GetVersion() == core::Version{0, 0, 2}));
    CHECK(panel->GetTable().benchmarks.empty());
    CHECK(!page->CanStartVersion());
    panel->Add({"second version", ""});
    page->SelectVersion({0, 0, 1});
    CHECK(panel->GetTable().benchmarks.at(0).title == "one");
    page->SelectVersion({0, 0, 2});

    // A change by another program is shown instead of overwritten.
    core::BenchmarkFile(project).save({0, 0, 2}, {false, {{"from agent", "", true}}});
    panel->SetCheck(0, Check::Done, true);
    CHECK(panel->GetTable().benchmarks.at(0).title == "from agent");
    CHECK(saved({0, 0, 2}).benchmarks.at(0).title == "from agent");

    // A damaged file locks the table and is left alone.
    core::writeTextFile(project.benchmarksFile(), "{ broken");
    page->RefreshFromDisk();
    CHECK(!panel->IsEditable() && !page->CanStartVersion());
    panel->Add({"x", ""});
    CHECK(core::readTextFile(project.benchmarksFile()) == "{ broken");

    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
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
    testInstructions(dir);
    testBenchmarks(dir);
    fs::remove_all(dir);
    std::cout << (g_failures ? "FAILED\n" : "All UI tests passed\n");
    return g_failures ? 1 : 0;
}
