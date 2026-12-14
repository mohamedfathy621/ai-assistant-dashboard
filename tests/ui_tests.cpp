#include "check.h"
#include "core/Agent.h"
#include "core/Diagrams.h"
#include "core/FullStack.h"
#include "core/Git.h"
#include "core/Plans.h"
#include "core/Process.h"
#include "core/Schema.h"
#include "core/Session.h"
#include "core/Settings.h"
#include "core/TextFile.h"
#include "ui/AgentBar.h"
#include "ui/BackendViews.h"
#include "ui/BenchmarkPanel.h"
#include "ui/GenerateBenchmarks.h"
#include "ui/GeneratePlan.h"
#include "ui/InstructionsEditor.h"
#include "ui/LogPanel.h"
#include "ui/Evaluate.h"
#include "ui/FrontendActions.h"
#include "ui/FullStackBar.h"
#include "ui/NewFullStack.h"
#include "ui/MainFrame.h"
#include "ui/PlanDetails.h"
#include "ui/PlansPanel.h"
#include "ui/WriteTests.h"
#include "ui/ProjectPage.h"
#include "ui/UsagePanel.h"
#include "ui/WorkDialog.h"

#include <wx/app.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/filedlg.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/statbmp.h>
#include <wx/listctrl.h>
#include <wx/radiobox.h>
#include <wx/scrolwin.h>
#include <wx/treectrl.h>
#include <wx/init.h>
#include <wx/menu.h>
#include <wx/modalhook.h>
#include <wx/msgdlg.h>
#include <wx/stattext.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/tglbtn.h>
#include <wx/timer.h>
#include <wx/treectrl.h>
#include <wx/weakref.h>

#include <windows.h>

#include <atomic>
#include <deque>
#include <functional>
#include <thread>
#include <utility>

namespace fs = std::filesystem;

namespace {

// Answers dialogs instead of showing them. An unexpected dialog is a failure.
class DialogAnswers : public wxModalDialogHook
{
public:
    using Action = std::function<int(wxDialog *)>;

    DialogAnswers() { Register(); }
    void Expect(int answer)
    {
        Expect([answer](wxDialog *) { return answer; });
    }
    // The action can fill in the dialog, and returns the button to press.
    void Expect(Action action) { m_actions.push_back(std::move(action)); }
    bool AllUsed() const { return m_actions.empty(); }

protected:
    int Enter(wxDialog *dialog) override
    {
        if (dialog->GetName() == kWorkDialogName)
            return wxID_NONE; // really show it: it closes by itself
        CHECK(!m_actions.empty());
        if (m_actions.empty()) {
            std::cerr << "unexpected dialog: " << dialog->GetTitle() << "\n";
            return wxID_CANCEL;
        }
        const Action action = std::move(m_actions.front());
        m_actions.pop_front();
        return action(dialog);
    }

private:
    std::deque<Action> m_actions;
};

// An agent unlike Claude Code, to show that the windows work with any provider.
class TestAgent : public core::Agent
{
public:
    explicit TestAgent(std::string name) : m_name(std::move(name)) {}

    core::AgentState state = core::AgentState::NotInstalled;
    std::deque<std::string> replies; // JSON, or "!message" for an error
    std::vector<core::AgentRequest> requests;
    std::vector<core::AgentModel> modelList = {{"m1", "Model One"}, {"m2", "Model Two"}};
    bool failInstall = false;
    std::vector<core::UsageLimit> usageList = {{"Weekly", 0.5, {}}}; // changed only between checks
    std::string usageError;
    std::atomic<int> usageCalls = 0;
    bool waitForStop = false;              // ask works until it is stopped
    std::function<void(const core::AgentRequest &)> onAsk; // does work before replying, if set
    std::atomic<bool> waiting = false;     // ask is waiting to be stopped

    std::string id() const override { return m_name + "-id"; }
    std::string name() const override { return m_name; }
    std::string installNotice() const override { return "install notice"; }
    std::string signInNotice() const override { return "sign-in notice"; }
    std::string readingNotice() const override { return m_name + " reading notice"; }
    std::string workingNotice() const override { return m_name + " working notice"; }
    core::AgentStatus status(std::stop_token) override { return {state, "detail"}; }
    void install(std::stop_token) override
    {
        if (std::exchange(failInstall, false))
            throw core::AgentError("no internet");
        state = core::AgentState::SignedOut;
    }
    void signIn(std::stop_token) override { state = core::AgentState::Ready; }
    void signOut(std::stop_token) override { state = core::AgentState::SignedOut; }
    std::vector<core::AgentModel> models(std::stop_token) override { return modelList; }
    std::vector<core::UsageLimit> usage(std::stop_token) override
    {
        ++usageCalls;
        if (!usageError.empty())
            throw core::AgentError(usageError);
        return usageList;
    }
    core::AgentReply ask(const core::AgentRequest &request, std::stop_token stop) override
    {
        requests.push_back(request);
        if (waitForStop) {
            waiting = true;
            while (!stop.stop_requested())
                Sleep(5);
            waiting = false;
            throw core::Cancelled();
        }
        report(core::LogKind::Info, m_name + " started");
        report(core::LogKind::Tool, "Read: notes.txt");
        report(core::LogKind::Raw, R"({"raw":1})");
        if (onAsk)
            onAsk(request);
        if (replies.empty())
            throw core::AgentError("no reply prepared");
        const std::string reply = replies.front();
        replies.pop_front();
        if (reply.starts_with("!"))
            throw core::AgentError(reply.substr(1));
        return {reply, "conversation"};
    }

private:
    std::string m_name;
};

core::AgentLog g_log;
TestAgent g_agent("Test Agent");
TestAgent g_other("Other Agent");

fs::path settingsFor(const fs::path &session)
{
    fs::path file = session;
    return file.replace_extension(".settings.json");
}

MainFrame *newFrame(const fs::path &session)
{
    return new MainFrame(session, {&g_agent, &g_other}, settingsFor(session), g_log);
}

void testTabsAndSession(const fs::path &dir)
{
    const fs::path session = dir / "session.txt";
    const fs::path a = dir / "a", b = dir / "b", c = dir / "c";
    for (const auto &folder : {a, b, c})
        fs::create_directories(folder / "sub");

    auto *frame = newFrame(session);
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
    frame = newFrame(session);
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
    auto *frame = newFrame(dir / "instructions-session.txt");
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
    frame = newFrame(dir / "instructions-session.txt");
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
    auto *frame = newFrame(dir / "benchmarks-session.txt");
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
    panel->Add({"one", {{"metric", true}}});
    panel->Add({"two", {}});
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
    panel->Add({"late", {}});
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
    panel->Add({"second version", {}});
    page->SelectVersion({0, 0, 1});
    CHECK(panel->GetTable().benchmarks.at(0).title == "one");
    page->SelectVersion({0, 0, 2});

    // A change by another program is shown instead of overwritten.
    core::BenchmarkFile(project).save({0, 0, 2}, {false, {{"from agent", {}, true}}});
    panel->SetCheck(0, Check::Done, true);
    CHECK(panel->GetTable().benchmarks.at(0).title == "from agent");
    CHECK(saved({0, 0, 2}).benchmarks.at(0).title == "from agent");

    // A damaged file locks the table and is left alone.
    core::writeTextFile(project.benchmarksFile(), "{ broken");
    page->RefreshFromDisk();
    CHECK(!panel->IsEditable() && !page->CanStartVersion());
    panel->Add({"x", {}});
    CHECK(core::readTextFile(project.benchmarksFile()) == "{ broken");

    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

template <typename Control>
Control *find(wxWindow *parent, const char *name)
{
    return dynamic_cast<Control *>(wxWindow::FindWindowByName(name, parent));
}

void click(wxButton *button)
{
    wxCommandEvent event(wxEVT_BUTTON, button->GetId());
    event.SetEventObject(button);
    button->ProcessWindowEvent(event);
}

void testDeleteAll(const fs::path &dir)
{
    const fs::path folder = dir / "delete-all";
    fs::create_directories(folder);
    {
        const core::Project project(folder);
        core::BenchmarkFile file(project);
        file.save({0, 0, 1}, {false, {{"One", {{"a"}}}, {"Two", {{"b"}}}, {"Three", {}}}});
        core::Plan plan{{0, 0, 1}, "", "A plan", true, {}, {}, 0, "# P", ""};
        core::acceptChanges(plan, file.table({0, 0, 1}));
        core::PlanStore(project).save(plan);
    }
    const fs::path session = dir / "delete-all-session.txt";
    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();
    frame->OpenFolders({folder});
    auto *panel = frame->GetPage(0)->GetBenchmarks();
    auto *button = find<wxButton>(panel, "delete-all-benchmarks");
    CHECK(button && button->IsEnabled()); // nothing needs to be selected

    // Asks first, says how many, and what becomes of the plans.
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Delete all 3 benchmarks of V-0.0.1?");
        CHECK(ask->GetExtendedMessage().Contains("The 1 plan of this version is kept, and will show its benchmarks "
                                                 "as missing."));
        return wxID_NO;
    });
    click(button);
    CHECK(panel->GetTable().benchmarks.size() == 3);
    dialogs.Expect(wxID_YES);
    click(button);
    CHECK(panel->GetTable().benchmarks.empty() && !button->IsEnabled());
    CHECK(core::BenchmarkFile(frame->GetPage(0)->GetProject()).table({0, 0, 1}).benchmarks.empty());
    CHECK(frame->GetPlansPanel()->GetPlans().size() == 1);

    // Not for a version that is done.
    {
        core::BenchmarkFile file(frame->GetPage(0)->GetProject());
        file.save({0, 0, 1}, {false, {{"Done one", {{"m", true}}, true, true, true}}});
    }
    frame->GetPage(0)->RefreshFromDisk();
    CHECK(button->IsEnabled());
    panel->SetVersionDone(true);
    CHECK(!button->IsEnabled());
    panel->SetVersionDone(false);
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Delete the benchmark of V-0.0.1?");
        return wxID_YES;
    });
    click(button);
    CHECK(panel->GetTable().benchmarks.empty());
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

void testMetrics(const fs::path &dir)
{
    using core::Check;
    const fs::path root = dir / "metrics";
    fs::create_directories(root);

    DialogAnswers dialogs;
    auto *frame = newFrame(dir / "metrics-session.txt");
    frame->Show();
    frame->OpenFolders({root});
    auto *page = frame->GetPage(0);
    auto *panel = page->GetBenchmarks();
    auto *list = panel->GetList();
    wxDataViewModel *model = list->GetModel();
    const auto saved = [&] { return core::BenchmarkFile(page->GetProject()).table({0, 0, 1}); };
    const auto value = [&](const wxDataViewItem &item, unsigned column) {
        wxVariant result;
        model->GetValue(result, item, column);
        return result;
    };
    enum : unsigned { kTitle, kMet, kDone, kReviewed, kMerged };

    // Metrics are rows of a table: Add, Remove and move them. Empty rows are
    // dropped. They show under their benchmark.
    dialogs.Expect([](wxDialog *dialog) {
        find<wxTextCtrl>(dialog, "benchmark-title")->SetValue("Shop");
        auto *table = find<wxDataViewListCtrl>(dialog, "metrics-table");
        auto *remove = find<wxButton>(dialog, "remove-metric");
        auto *up = find<wxButton>(dialog, "metric-up");
        auto *down = find<wxButton>(dialog, "metric-down");
        CHECK(table->GetItemCount() == 0 && !remove->IsEnabled());
        for (const char *text : {"  Takes payment ", "Lists products", "", "Wrong"}) {
            click(find<wxButton>(dialog, "add-metric"));
            table->SetTextValue(text, table->GetItemCount() - 1, 0);
        }
        CHECK(table->GetItemCount() == 4 && table->GetSelectedRow() == 3);
        CHECK(remove->IsEnabled() && up->IsEnabled() && !down->IsEnabled());
        click(remove);
        CHECK(table->GetItemCount() == 3 && table->GetSelectedRow() == 2);
        table->SelectRow(1);
        click(up);
        CHECK(table->GetSelectedRow() == 0 && !up->IsEnabled() && down->IsEnabled());
        CHECK(table->GetTextValue(0, 0) == "Lists products" && table->GetTextValue(1, 0) == "  Takes payment ");
        return wxID_OK;
    });
    click(find<wxButton>(panel, "add-benchmark"));
    panel->Add({"Plain", {}});
    auto table = saved();
    CHECK(table.benchmarks.size() == 2 && table.benchmarks[0].metrics.size() == 2);
    CHECK(table.benchmarks[0].metrics[1].text == "Takes payment" && !table.benchmarks[0].metrics[1].met);
    const wxDataViewItem shop = panel->GetItem(0);
    CHECK(model->IsContainer(shop) && !model->IsContainer(panel->GetItem(1)));
    CHECK(panel->IsExpanded(0));
    wxDataViewItemArray children;
    CHECK(model->GetChildren(shop, children) == 2);
    CHECK(children[0] == panel->GetItem(0, 0) && model->GetParent(children[1]) == shop);
    CHECK(value(children[1], kTitle).GetString() == "Takes payment");
    CHECK(value(shop, kTitle).GetString() == "Shop");
    // Benchmarks show the checks, metrics only their Met box.
    CHECK(!model->HasValue(shop, kMet) && model->HasValue(shop, kDone));
    CHECK(model->HasValue(children[0], kMet) && !model->HasValue(children[0], kDone));

    // Done waits until every metric is met.
    CHECK(!model->IsEnabled(shop, kDone) && model->IsEnabled(children[0], kMet));
    panel->SetCheck(0, Check::Done, true);
    CHECK(!saved().benchmarks[0].done);
    panel->SetMet(0, 0, true);
    CHECK(saved().benchmarks[0].metrics[0].met && value(panel->GetItem(0, 0), kMet).GetBool());
    CHECK(!model->IsEnabled(shop, kDone));
    panel->SetMet(0, 1, true);
    CHECK(model->IsEnabled(shop, kDone));
    panel->SetCheck(0, Check::Done, true);
    panel->SetCheck(0, Check::Reviewed, true);
    CHECK(saved().benchmarks[0].reviewed && value(shop, kReviewed).GetBool());
    // A benchmark without metrics can be done at once.
    CHECK(model->IsEnabled(panel->GetItem(1), kDone));

    // A metric that is no longer met clears the checks.
    panel->SetMet(0, 1, false);
    table = saved();
    CHECK(!table.benchmarks[0].done && !table.benchmarks[0].reviewed && table.benchmarks[0].metrics[0].met);

    // Editing keeps whether metrics are met; a reworded one is no longer met.
    panel->SetMet(0, 1, true);
    panel->SetCheck(0, Check::Done, true);
    list->Select(panel->GetItem(0, 1)); // a selected metric stands for its benchmark
    dialogs.Expect([](wxDialog *dialog) {
        auto *table = find<wxDataViewListCtrl>(dialog, "metrics-table");
        CHECK(table->GetItemCount() == 2 && table->GetTextValue(1, 0) == "Takes payment");
        table->SetTextValue("Ships abroad", 1, 0);
        return wxID_OK;
    });
    click(find<wxButton>(panel, "edit-benchmark"));
    table = saved();
    CHECK(table.benchmarks[0].metrics.size() == 2 && table.benchmarks[0].metrics[0].met);
    CHECK(table.benchmarks[0].metrics[1].text == "Ships abroad" && !table.benchmarks[0].metrics[1].met);
    CHECK(!table.benchmarks[0].done); // a new metric is not met yet

    // Collapsing hides the metrics, and stays so when the table is reloaded.
    panel->Expand(0, false);
    CHECK(!panel->IsExpanded(0));
    panel->SetMet(0, 1, true);
    CHECK(!panel->IsExpanded(0) && saved().benchmarks[0].metricsMet());
    panel->Expand(0, true);
    panel->Reload();
    CHECK(panel->IsExpanded(0));

    // A done version locks the metrics too.
    panel->SetCheck(0, Check::Done, true);
    panel->SetCheck(1, Check::Done, true);
    for (const Check check : {Check::Reviewed, Check::Merged}) {
        panel->SetCheck(0, check, true);
        panel->SetCheck(1, check, true);
    }
    panel->SetVersionDone(true);
    CHECK(saved().done);
    CHECK(!model->IsEnabled(panel->GetItem(0, 0), kMet));
    panel->SetMet(0, 0, false);
    CHECK(saved().benchmarks[0].metrics[0].met);

    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

void testGenerating(const fs::path &dir)
{
    const fs::path root = dir / "generating";
    fs::create_directories(root);
    const std::string two = R"({"questions":[],"benchmarks":[{"title":"A","metrics":["a"]},{"title":"B","metrics":["b"]}]})";
    const std::string one = R"({"questions":[],"benchmarks":[{"title":"C","metrics":["c"]}]})";
    const std::string questions = R"({"questions":["First?","Second?"],"benchmarks":[]})";

    DialogAnswers dialogs;
    auto *frame = newFrame(dir / "generating-session.txt");
    frame->Show();
    frame->OpenFolders({root});
    auto *page = frame->GetPage(0);
    auto *panel = page->GetBenchmarks();
    auto *text = page->GetEditor()->GetTextCtrl();
    const auto titles = [&] {
        std::string all;
        for (const auto &benchmark : core::BenchmarkFile(page->GetProject()).table({0, 0, 1}).benchmarks)
            all += benchmark.title + " ";
        return all;
    };

    // Without instructions there is nothing to generate from.
    dialogs.Expect(wxID_OK);
    page->Generate();
    text->SetValue("Build a shop");

    // Nothing is installed unless the user agrees.
    dialogs.Expect(wxID_NO);
    page->Generate();
    CHECK(g_agent.state == core::AgentState::NotInstalled);
    CHECK(g_agent.requests.empty());

    // Install (failing once), sign in, questions one at a time, then review.
    g_agent.failInstall = true;
    g_agent.replies = {questions, two};
    dialogs.Expect(wxID_YES); // install
    dialogs.Expect(wxID_YES); // it failed: try again
    dialogs.Expect(wxID_YES); // sign in
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(!find<wxCheckBox>(dialog, "allow-reading")->GetValue());
        return wxID_OK;
    });
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetTitle() == "Question 1 of 2");
        find<wxTextCtrl>(dialog, "answer")->SetValue("My answer");
        return wxID_OK;
    });
    dialogs.Expect(wxID_IGNORE);
    dialogs.Expect([&](wxDialog *) {
        CHECK(titles().empty()); // nothing is saved before the user accepts
        return wxID_OK;
    });
    page->Generate();
    CHECK(frame->GetAgentBar()->GetState() == core::AgentState::Ready);
    CHECK(titles() == "A B ");
    CHECK(g_agent.requests.size() == 2);
    CHECK(!g_agent.requests.at(0).allowReading);
    CHECK(g_agent.requests.at(1).prompt.find("My answer") != std::string::npos);
    CHECK(g_agent.requests.at(1).conversation == "conversation");

    // Feedback, with one failure that keeps the list. Existing rows are kept.
    g_agent.replies = {two, "!limit reached", one};
    dialogs.Expect([](wxDialog *dialog) {
        find<wxCheckBox>(dialog, "allow-reading")->SetValue(true);
        return wxID_OK;
    });
    dialogs.Expect([](wxDialog *dialog) {
        find<wxTextCtrl>(dialog, "feedback")->SetValue("Only one please");
        return wxID_REDO;
    });
    dialogs.Expect(wxID_NO); // the error: do not try again
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxTextCtrl>(dialog, "feedback")->GetValue() == "Only one please");
        return wxID_REDO;
    });
    dialogs.Expect(wxID_OK);
    page->Generate();
    CHECK(titles() == "A B C ");
    CHECK(g_agent.requests.at(2).allowReading);
    CHECK(g_agent.requests.back().prompt.find("Only one please") != std::string::npos);

    // Unticked suggestions are not added, and an agent's change is not lost.
    g_agent.replies = {two};
    dialogs.Expect(wxID_OK);
    dialogs.Expect([&](wxDialog *dialog) {
        core::BenchmarkFile(page->GetProject()).save({0, 0, 1}, {false, {{"changed", {}}}});
        dynamic_cast<wxCheckBox *>(wxWindow::FindWindowByName(wxCheckBoxNameStr, dialog))->SetValue(false);
        return wxID_OK;
    });
    page->Generate();
    CHECK(titles() == "changed B ");

    // Cancelling, at the questions or in the review, changes nothing.
    g_agent.replies = {questions};
    dialogs.Expect(wxID_OK);
    dialogs.Expect(wxID_CANCEL);
    page->Generate();
    g_agent.replies = {two};
    dialogs.Expect(wxID_OK);
    dialogs.Expect(wxID_CANCEL);
    dialogs.Expect(wxID_YES); // discard
    page->Generate();
    CHECK(titles() == "changed B ");

    // Cancelling long work ends it without an error.
    bool stopped = false;
    frame->CallAfter([] {
        auto *dialog = wxWindow::FindWindowByName(kWorkDialogName);
        CHECK(dialog != nullptr);
        if (dialog)
            dialog->Close();
    });
    CHECK(!RunWithProgress(frame, "t", "m", [&](std::stop_token stop) {
        while (!stop.stop_requested())
            Sleep(10);
        stopped = true;
        throw core::Cancelled();
    }));
    CHECK(stopped);
    CHECK(panel->IsEditable());

    dialogs.Expect(wxID_NO); // the instructions were never saved
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

void testChoosingAgents(const fs::path &dir)
{
    const fs::path root = dir / "agents";
    fs::create_directories(root);
    const fs::path session = dir / "agents-session.txt";
    const std::string one = R"({"questions":[],"benchmarks":[{"title":"From other","metrics":["m"]}]})";

    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();
    frame->OpenFolders({root});
    auto *bar = frame->GetAgentBar();
    CHECK(bar->GetChoice() == 0);
    CHECK(bar->GetAgent().name() == "Test Agent");

    // Only the chosen agent is used, with the same windows as any other.
    g_other.state = core::AgentState::Ready;
    bar->SelectAgent(1);
    CHECK(bar->GetAgent().name() == "Other Agent");
    CHECK(core::SettingsFile(settingsFor(session)).get().agent == "Other Agent-id");
    const std::size_t before = g_agent.requests.size();
    g_other.replies = {one};
    frame->GetCurrentPage()->GetEditor()->GetTextCtrl()->SetValue("Build it");
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxStaticText>(dialog, "reading-notice")->GetLabel() == "Other Agent reading notice");
        return wxID_OK;
    });
    dialogs.Expect(wxID_OK); // add the suggestions
    frame->GetCurrentPage()->Generate();
    CHECK(g_other.requests.size() == 1);
    CHECK(g_agent.requests.size() == before);
    CHECK(core::BenchmarkFile(frame->GetCurrentPage()->GetProject()).table({0, 0, 1}).benchmarks.at(0).title ==
          "From other");

    // Signing out asks first, and only signs out of the chosen agent.
    g_agent.state = core::AgentState::Ready;
    dialogs.Expect(wxID_NO);
    CHECK(!bar->SignOut());
    CHECK(g_other.state == core::AgentState::Ready);
    dialogs.Expect(wxID_YES);
    CHECK(bar->SignOut());
    CHECK(g_other.state == core::AgentState::SignedOut);
    CHECK(bar->GetState() == core::AgentState::SignedOut);
    CHECK(g_agent.state == core::AgentState::Ready);

    dialogs.Expect(wxID_NO); // the instructions were never saved
    frame->Close();
    wxTheApp->ProcessIdle();

    // The choice is remembered.
    frame = newFrame(session);
    CHECK(frame->GetAgentBar()->GetChoice() == 1);
    frame->GetAgentBar()->SelectAgent(0);
    frame->Close();
    wxTheApp->ProcessIdle();
    frame = newFrame(session);
    CHECK(frame->GetAgentBar()->GetChoice() == 0);
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

// Handles events, such as those sent from worker threads, until the condition
// holds. Returns false if it does not within a few seconds.
bool waitFor(const std::function<bool()> &condition)
{
    for (int i = 0; i < 500; ++i) {
        wxTheApp->ProcessPendingEvents();
        if (condition())
            return true;
        Sleep(10);
    }
    return false;
}

void choose(wxChoice *choice, int item)
{
    choice->SetSelection(item);
    wxCommandEvent event(wxEVT_CHOICE, choice->GetId());
    event.SetEventObject(choice);
    event.SetInt(item);
    choice->ProcessWindowEvent(event);
}

void testModelsAndLog(const fs::path &dir)
{
    const fs::path root = dir / "models";
    fs::create_directories(root);
    const fs::path session = dir / "models-session.txt";
    const std::string one = R"({"questions":[],"benchmarks":[{"title":"T","metrics":["m"]}]})";
    const auto settings = [&] { return core::SettingsFile(settingsFor(session)).get(); };

    DialogAnswers dialogs;
    g_agent.state = core::AgentState::Ready;
    g_other.state = core::AgentState::Ready;
    auto *frame = newFrame(session);
    frame->Show();
    frame->OpenFolders({root});
    auto *bar = frame->GetAgentBar();
    auto *models = dynamic_cast<wxChoice *>(wxWindow::FindWindowByName("model-choice", bar));
    CHECK(bar->GetChoice() == 0);
    CHECK(models->GetCount() == 1 && models->GetStringSelection() == "Default");

    // The models of the agent's plan are listed once it is ready, with their
    // full ids. There is nothing to type.
    CHECK(bar->EnsureReady());
    CHECK(waitFor([&] { return models->GetCount() == 3; }));
    CHECK(models->GetString(1) == "Model One (m1)" && models->GetString(2) == "Model Two (m2)");
    choose(models, 2);
    CHECK(bar->GetModel() == "m2");

    // A model saved earlier that the agent no longer lists stays visible.
    bar->SelectModel("custom-model");
    CHECK(models->GetCount() == 4 && models->GetStringSelection() == "custom-model");
    choose(models, 1);
    CHECK(bar->GetModel() == "m1");
    bar->SelectModel("custom-model");

    // The chosen model is used.
    g_agent.replies = {one};
    frame->GetCurrentPage()->GetEditor()->GetTextCtrl()->SetValue("Build it");
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect(wxID_OK); // add the suggestions
    frame->GetCurrentPage()->Generate();
    CHECK(g_agent.requests.back().model == "custom-model");

    // Each agent keeps its own model, also after a restart.
    bar->SelectAgent(1);
    CHECK(bar->GetModel().empty() && models->GetStringSelection() == "Default");
    bar->SelectModel("m1");
    bar->SelectAgent(0);
    CHECK(bar->GetModel() == "custom-model");
    CHECK(settings().models.at("Test Agent-id") == "custom-model");
    CHECK(settings().models.at("Other Agent-id") == "m1");
    choose(models, 0);
    CHECK(bar->GetModel().empty() && !settings().models.contains("Test Agent-id"));

    // The log is hidden at first, on the left when shown, and only for reading.
    CHECK(!frame->IsLogShown());
    frame->ShowLog(true);
    CHECK(frame->IsLogShown() && settings().logOpen);
    auto *panel = frame->GetLogPanel();
    auto *text = panel->GetTextCtrl();
    CHECK(panel->GetPosition().x < frame->GetCurrentPage()->GetScreenPosition().x - frame->GetScreenPosition().x);
    CHECK(!text->IsEditable());
    CHECK(waitFor([&] { return text->GetValue().Contains("Read: notes.txt"); }));
    CHECK(text->GetValue().Contains("Test Agent started"));
    CHECK(!text->GetValue().Contains(R"({"raw":1})"));

    // The raw output instead of the readable lines, keeping where runs start.
    panel->ShowRaw(true);
    CHECK(text->GetValue().Contains(R"({"raw":1})") && !text->GetValue().Contains("Read: notes.txt"));
    CHECK(text->GetValue().Contains("Test Agent started"));
    panel->ShowRaw(false);

    // Lines written by agents at work appear as they come.
    std::thread([] { g_log.write(core::LogKind::Error, "late problem"); }).join();
    CHECK(waitFor([&] { return text->GetValue().Contains("Error: late problem"); }));
    auto *clear = dynamic_cast<wxButton *>(wxWindow::FindWindowByName("clear-log", panel));
    click(clear);
    CHECK(waitFor([&] { return text->GetValue().empty(); }));

    // The panel's own button hides it, and that is remembered.
    auto *hide = dynamic_cast<wxButton *>(wxWindow::FindWindowByName("hide-log", panel));
    click(hide);
    CHECK(!frame->IsLogShown() && !settings().logOpen);
    frame->ShowLog(true);

    dialogs.Expect(wxID_NO); // the instructions were never saved
    frame->Close();
    wxTheApp->ProcessIdle();
    frame = newFrame(session);
    CHECK(frame->IsLogShown());
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

// The agent's answer with a plan, as JSON.
std::string planReply(const std::string &plan, const std::string &title = "")
{
    std::string text;
    for (const char c : plan) {
        if (c == '\n')
            text += "\\n";
        else if (c == '"' || c == '\\')
            text += std::string("\\") + c;
        else
            text += c;
    }
    return R"({"questions":[],"title":")" + title + R"(","plan":")" + text + "\"}";
}

bool loggedSavedPlan()
{
    for (const core::LogEntry &entry : g_log.entries()) {
        if (entry.kind == core::LogKind::Info && entry.text.starts_with("Saved the plan to "))
            return true;
    }
    return false;
}

void testPlans(const fs::path &dir)
{
    using core::Check;
    const fs::path root = dir / "plans";
    fs::create_directories(root);
    const std::string questions = R"({"questions":["Which database?"],"title":"","plan":""})";
    // A plan saved by version 1.0.4, which is moved into the version's folder.
    core::writeTextFile(root / ".ai-dashboard" / "plans" / "V-0.0.9.md", "# Old plan\n");

    DialogAnswers dialogs;
    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    auto *frame = newFrame(dir / "plans-session.txt");
    frame->Show();
    frame->OpenFolders({root});
    frame->GetAgentBar()->SelectAgent(0);
    auto *page = frame->GetPage(0);
    auto *panel = page->GetBenchmarks();
    const core::Project &project = page->GetProject();
    const core::PlanStore store(project);
    const auto plans = [&] { return store.plans({0, 0, 1}); };
    auto *generate = find<wxButton>(panel, "generate-plan");
    frame->ShowPlans(true);
    auto *plansPanel = frame->GetPlansPanel();
    auto *open = find<wxButton>(plansPanel, "open-plan");
    const auto planDialog = [](const std::function<int(wxTextCtrl *plan, wxTextCtrl *feedback)> &action) {
        return [action](wxDialog *dialog) {
            CHECK(dialog->GetName() == kPlanDialogName);
            return action(find<wxTextCtrl>(dialog, "plan-text"), find<wxTextCtrl>(dialog, "feedback"));
        };
    };
    // Chooses the benchmarks by their places in the list.
    const auto scope = [](std::vector<unsigned> chosen) {
        return [chosen](wxDialog *dialog) {
            CHECK(dialog->GetName() == kPlanScopeName);
            auto *list = find<wxCheckListBox>(dialog, "plan-benchmarks");
            for (unsigned i = 0; i < list->GetCount(); ++i) {
                CHECK(list->IsChecked(i)); // all, at first
                list->Check(i, std::find(chosen.begin(), chosen.end(), i) != chosen.end());
            }
            return wxID_OK;
        };
    };
    CHECK(!fs::exists(root / ".ai-dashboard" / "plans" / "V-0.0.9.md"));
    CHECK(store.plans({0, 0, 9}).size() == 1 && store.plans({0, 0, 9}).at(0).title == "Old plan");

    // A plan needs benchmarks, and there is no saved plan to open yet.
    CHECK(!generate->IsEnabled() && !open->IsEnabled());
    page->GetEditor()->GetTextCtrl()->SetValue("Build a shop");
    panel->Add({"Shop", {{"Lists products", true}, {"Takes payment"}}});
    CHECK(generate->IsEnabled() && !open->IsEnabled());

    // The benchmarks first, then questions, then the plan, with a title, which
    // can both be edited before the plan is saved.
    g_agent.replies = {questions, planReply("# Plan\n\n1. Build it.", "Shop plan")};
    dialogs.Expect(scope({0}));
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxCheckBox>(dialog, "allow-reading") != nullptr);
        return wxID_OK;
    });
    dialogs.Expect([](wxDialog *dialog) {
        find<wxTextCtrl>(dialog, "answer")->SetValue("SQLite");
        return wxID_OK;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *title = find<wxTextCtrl>(dialog, "plan-title");
        CHECK(title->GetValue() == "Shop plan");
        title->SetValue("Shop, first try");
        auto *plan = find<wxTextCtrl>(dialog, "plan-text");
        CHECK(plan->GetValue() == "# Plan\n\n1. Build it.\n");
        plan->SetValue("# Plan\n\n1. Build it well.\n");
        return wxID_OK;
    });
    CHECK(page->GeneratePlan());
    CHECK(plans().size() == 1);
    const core::Plan first = plans().at(0);
    CHECK(first.text == "# Plan\n\n1. Build it well.\n" && first.title == "Shop, first try");
    CHECK(first.allBenchmarks && first.benchmarks.size() == 1);
    CHECK(first.benchmarks.at(0).id == panel->GetTable().benchmarks.at(0).id);
    CHECK(core::checkPlan(first, panel->GetTable()).upToDate());
    // The Plans panel lists it after the newer version's plan.
    CHECK(plansPanel->GetPlans().size() == 2 && plansPanel->GetPlans().at(1) == first);
    CHECK(!open->IsEnabled());
    plansPanel->Select(1);
    CHECK(open->IsEnabled());
    CHECK(g_agent.requests.size() == 2);
    const std::string &prompt = g_agent.requests.front().prompt;
    CHECK(prompt.find("plan of action") != std::string::npos && prompt.find("Build a shop") != std::string::npos);
    CHECK(prompt.find("Takes payment") != std::string::npos);
    CHECK(prompt.find("only some of the version's benchmarks") == std::string::npos);
    CHECK(prompt.find("You cannot see the project's files") != std::string::npos);
    CHECK(g_agent.requests.back().prompt.find("Answer: SQLite") != std::string::npos);
    CHECK(loggedSavedPlan());

    // A plan for some of the benchmarks: only those are sent. Asking for changes
    // continues the conversation with the plan as edited. It is a new plan,
    // next to the first.
    panel->Add({"Sign in", {{"Works"}}});
    panel->Add({"Cart", {}});
    g_agent.replies = {planReply("# Second plan", "Sign in"), planReply("# Changed plan")};
    dialogs.Expect([](wxDialog *dialog) {
        auto *list = find<wxCheckListBox>(dialog, "plan-benchmarks");
        CHECK(list->GetCount() == 3 && list->GetString(1) == "Sign in");
        find<wxButton>(dialog, "Select None"); // there is a way to clear the list
        list->Check(0, false);
        list->Check(2, false);
        return wxID_OK;
    });
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect(planDialog([](wxTextCtrl *plan, wxTextCtrl *feedback) {
        plan->SetValue("# Second plan, edited");
        feedback->SetValue("Add tests");
        return wxID_REDO;
    }));
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxTextCtrl>(dialog, "plan-text")->GetValue() == "# Changed plan\n");
        CHECK(find<wxTextCtrl>(dialog, "feedback")->GetValue().empty());
        CHECK(find<wxTextCtrl>(dialog, "plan-title")->GetValue() == "Sign in"); // kept
        return wxID_OK;
    });
    const std::size_t before = g_agent.requests.size();
    CHECK(page->GeneratePlan());
    CHECK(plans().size() == 2 && plans().at(0) == first);
    const core::Plan second = plans().at(1);
    CHECK(second.text == "# Changed plan\n" && second.title == "Sign in" && !second.allBenchmarks);
    CHECK(second.benchmarks.size() == 1 && second.benchmarks.at(0).title == "Sign in");
    const std::string &some = g_agent.requests.at(before).prompt;
    CHECK(some.find("only some of the version's benchmarks") != std::string::npos);
    CHECK(some.find("Works") != std::string::npos && some.find("Takes payment") == std::string::npos);
    const std::string &revise = g_agent.requests.back().prompt;
    CHECK(revise.find("# Second plan, edited") != std::string::npos && revise.find("Add tests") != std::string::npos);
    CHECK(!g_agent.requests.back().conversation.empty());

    // Choosing no benchmarks is not possible; cancelling the choice ends it.
    dialogs.Expect([](wxDialog *dialog) {
        auto *list = find<wxCheckListBox>(dialog, "plan-benchmarks");
        for (unsigned i = 0; i < list->GetCount(); ++i)
            list->Check(i, false);
        dialog->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        CHECK(!find<wxButton>(dialog, "Next")->IsEnabled());
        return wxID_CANCEL;
    });
    const std::size_t asked = g_agent.requests.size();
    CHECK(!page->GeneratePlan());
    CHECK(g_agent.requests.size() == asked);

    // A generated plan is only dropped once the user confirms.
    g_agent.replies = {planReply("# Unwanted")};
    dialogs.Expect(wxID_OK); // all benchmarks
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect(wxID_CANCEL);
    dialogs.Expect(wxID_NO); // keep reviewing
    dialogs.Expect(wxID_CANCEL);
    dialogs.Expect(wxID_YES); // discard
    CHECK(!page->GeneratePlan());
    CHECK(plans().size() == 2);

    // A failure is reported, and nothing is saved.
    g_agent.replies = {"!The agent is not available"};
    dialogs.Expect(wxID_OK); // all benchmarks
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect(wxID_NO); // do not try again
    CHECK(!page->GeneratePlan());
    CHECK(plans().size() == 2);

    // A plan opens from the Plans panel as it is; closing it unchanged asks nothing.
    CHECK(plansPanel->GetPlans().size() == 3 && plansPanel->GetPlans().at(2) == second);
    plansPanel->Select(2);
    dialogs.Expect(planDialog([](wxTextCtrl *plan, wxTextCtrl *) {
        CHECK(plan->GetValue() == "# Changed plan\n");
        return wxID_CANCEL;
    }));
    click(open);
    // Changes to a saved plan start a new conversation that includes it and
    // only its benchmarks, and are saved to the same plan.
    g_agent.replies = {planReply("# Improved plan")};
    dialogs.Expect(planDialog([](wxTextCtrl *, wxTextCtrl *feedback) {
        feedback->SetValue("Shorter");
        return wxID_REDO;
    }));
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect(planDialog([](wxTextCtrl *plan, wxTextCtrl *) {
        CHECK(plan->GetValue() == "# Improved plan\n");
        return wxID_OK;
    }));
    CHECK(page->OpenPlan(second));
    CHECK(plans().size() == 2 && plans().at(1).text == "# Improved plan\n" && plans().at(1).id == second.id);
    CHECK(plansPanel->GetSelection() == 2u); // kept while the list is read again
    const core::AgentRequest &improve = g_agent.requests.back();
    CHECK(improve.conversation.empty());
    CHECK(improve.prompt.find("A plan was written earlier") != std::string::npos);
    CHECK(improve.prompt.find("# Changed plan") != std::string::npos && improve.prompt.find("Shorter") != std::string::npos);
    CHECK(improve.prompt.find("Works") != std::string::npos && improve.prompt.find("Takes payment") == std::string::npos);

    // A done version needs no new plan, but its plans can still be opened.
    panel->Delete(2);
    panel->Delete(1);
    panel->SetMet(0, 1, true);
    for (const Check check : {Check::Done, Check::Reviewed, Check::Merged})
        panel->SetCheck(0, check, true);
    panel->SetVersionDone(true);
    CHECK(!generate->IsEnabled() && open->IsEnabled());
    frame->ShowPlans(false);

    dialogs.Expect(wxID_NO); // the instructions were never saved
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
    g_agent.state = core::AgentState::NotInstalled;
}

// The texts of all items of a tree, depth first.
std::vector<wxString> treeTexts(wxTreeCtrl *tree)
{
    std::vector<wxString> texts;
    std::function<void(const wxTreeItemId &)> add = [&](const wxTreeItemId &parent) {
        wxTreeItemIdValue cookie;
        for (wxTreeItemId item = tree->GetFirstChild(parent, cookie); item.IsOk();
             item = tree->GetNextChild(parent, cookie)) {
            texts.push_back(tree->GetItemText(item));
            add(item);
        }
    };
    add(tree->GetRootItem());
    return texts;
}

void testPlansPanel(const fs::path &dir)
{
    const fs::path one = dir / "plans-one";
    const fs::path two = dir / "plans-two";
    fs::create_directories(one);
    fs::create_directories(two);
    const fs::path session = dir / "plans-panel-session.txt";
    {
        // A project with a plan for all its benchmarks, and one for the second.
        const core::Project project(one);
        core::BenchmarkFile file(project);
        file.save({0, 0, 1}, {false, {{"Shop", {{"Lists products"}}}, {"Sign in", {{"Works"}}}}});
        const auto table = file.table({0, 0, 1});
        core::Plan all{{0, 0, 1}, "", "Everything", true, {}, {}, 0, "# All", ""};
        core::acceptChanges(all, table);
        core::Plan some{{0, 0, 1}, "", "Sign in only", false, {core::snapshot(table.benchmarks.at(1))}, {}, 0, "# S", ""};
        const core::PlanStore store(project);
        store.save(all);
        store.save(some);
    }

    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();
    auto *plans = frame->GetPlansPanel();
    auto *toggle = find<wxToggleButton>(frame, "plans-toggle");
    const auto settings = [&] { return core::SettingsFile(settingsFor(session)).get(); };

    // Shown with the toggle or the View menu, and remembered.
    CHECK(!frame->ArePlansShown() && !toggle->GetValue() && !settings().plansOpen);
    CHECK(plans->GetPage() == nullptr && plans->GetPlans().empty());
    toggle->SetValue(true);
    wxCommandEvent toggled(wxEVT_TOGGLEBUTTON, toggle->GetId());
    toggled.SetEventObject(toggle);
    toggled.SetInt(1);
    toggle->ProcessWindowEvent(toggled);
    CHECK(frame->ArePlansShown() && settings().plansOpen);
    CHECK(frame->GetMenuBar()->IsChecked(frame->GetMenuBar()->FindMenuItem("View", "Plans")));

    // The current project's plans, each with whether its benchmarks changed.
    frame->OpenFolders({one, two});
    CHECK(plans->GetPage() == frame->GetPage(1) && plans->GetPlans().empty());
    frame->GetTabs()->SetSelection(0);
    CHECK(plans->GetPage() == frame->GetPage(0));
    CHECK(plans->GetPlans().size() == 2 && plans->GetPlans().at(0).title == "Everything");
    CHECK(plans->GetStatus(0) == "Up to date" && plans->GetStatus(1) == "Up to date");
    CHECK(plans->GetList()->GetTextValue(0, 2) == "All" && plans->GetList()->GetTextValue(1, 2) == "1");

    // Changes to the benchmarks show at once, found by id, without an agent.
    auto *panel = frame->GetPage(0)->GetBenchmarks();
    panel->Move(1, -1); // moving is not a change
    CHECK(plans->GetStatus(0) == "Up to date");
    panel->SetMet(0, 0, true); // nor is a check; but now the plan for it has nothing left to do
    CHECK(plans->GetStatus(1) == wxString::FromUTF8("Up to date \xC2\xB7 all met"));
    panel->Add({"Cart", {}});
    CHECK(plans->GetStatus(0) == "1 new benchmark" && plans->GetStatus(1) == wxString::FromUTF8("Up to date \xC2\xB7 all met"));
    panel->Delete(0); // Sign in
    CHECK(plans->GetStatus(0) == "1 benchmark missing, 1 new");
    CHECK(plans->GetStatus(1) == "1 benchmark missing");
    // Also when another program changes them.
    {
        core::BenchmarkFile file(frame->GetPage(0)->GetProject());
        auto changed = file.table({0, 0, 1});
        changed.benchmarks.at(0).title = "Shop, edited";
        file.save({0, 0, 1}, changed);
    }
    frame->GetPage(0)->RefreshFromDisk();
    CHECK(plans->GetStatus(0) == "1 benchmark edited, 1 missing, 1 new");

    // The details show each benchmark as it is now, and what became of it.
    // Accepting the changes makes the plan current, without changing its text.
    plans->Select(0);
    const wxString dash = wxString::FromUTF8("  \xE2\x80\x94  ");
    dialogs.Expect([&](wxDialog *dialog) {
        CHECK(dialog->GetName() == kPlanDetailsName);
        const std::vector<wxString> items = treeTexts(find<wxTreeCtrl>(dialog, "plan-benchmarks"));
        CHECK(std::find(items.begin(), items.end(), "Shop, edited" + dash + "Edited") != items.end());
        CHECK(std::find(items.begin(), items.end(), "Title was: Shop") != items.end());
        CHECK(std::find(items.begin(), items.end(), wxString::FromUTF8("\xE2\x98\x90 Lists products")) != items.end()); // not met
        CHECK(std::find(items.begin(), items.end(), "Sign in" + dash + "Missing: no longer a benchmark") != items.end());
        CHECK(std::find(items.begin(), items.end(), "Works") != items.end()); // what it had
        CHECK(std::find(items.begin(), items.end(), "Cart" + dash + "New: not in the plan yet") != items.end());
        CHECK(find<wxStaticText>(dialog, "plan-status")->GetLabel().StartsWith("1 benchmark edited, 1 missing, 1 new"));
        CHECK(find<wxButton>(dialog, "accept-changes")->IsEnabled());
        return wxID_APPLY;
    });
    dialogs.Expect([&](wxDialog *dialog) {
        CHECK(find<wxStaticText>(dialog, "plan-status")->GetLabel().StartsWith("Up to date"));
        CHECK(!find<wxButton>(dialog, "accept-changes")->IsEnabled());
        const std::vector<wxString> items = treeTexts(find<wxTreeCtrl>(dialog, "plan-benchmarks"));
        CHECK(std::find(items.begin(), items.end(), "Cart") != items.end());
        return wxID_OPEN;
    });
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kPlanDialogName);
        CHECK(find<wxTextCtrl>(dialog, "plan-text")->GetValue() == "# All");
        return wxID_CANCEL;
    });
    auto *details = find<wxButton>(plans, "plan-details");
    CHECK(details->IsEnabled());
    click(details);
    CHECK(plans->GetStatus(0) == "Up to date" && plans->GetSelection() == 0u);
    {
        const auto saved = core::PlanStore(frame->GetPage(0)->GetProject()).plans().at(0);
        CHECK(saved.text == "# All" && saved.benchmarks.size() == 2 && saved.benchmarks.at(1).title == "Cart");
    }

    // A plan's work can be turned into benchmarks, which are linked to it.
    // Its benchmark is missing: a new list is chosen instead of putting it back.
    plans->Select(1); // Sign in only
    auto *fromPlan = find<wxButton>(plans, "plan-generate-benchmarks");
    CHECK(fromPlan->IsEnabled());
    g_agent.state = core::AgentState::Ready;
    frame->GetAgentBar()->SelectAgent(1);
    frame->GetAgentBar()->SelectAgent(0);
    g_agent.replies = {R"({"questions":[],"benchmarks":[{"title":"Not wanted","metrics":[]},)"
                       R"({"title":"Password reset","metrics":["Mail arrives"]}]})"};
    const std::size_t asked = g_agent.requests.size();
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage().StartsWith("1 of the plan's benchmarks is missing"));
        return wxID_NO; // Generate New List
    });
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(!find<wxStaticText>(dialog, kReplacingNoteName)); // nothing left to replace
        // Untick the first suggestion.
        dynamic_cast<wxCheckBox *>(wxWindow::FindWindowByName(wxCheckBoxNameStr, dialog))->SetValue(false);
        return wxID_OK;
    });
    click(fromPlan);
    CHECK(g_agent.requests.size() == asked + 1);
    CHECK(g_agent.requests.back().prompt.find("<plan>\n# S\n</plan>") != std::string::npos);
    const auto &rows = frame->GetPage(0)->GetBenchmarks()->GetTable().benchmarks;
    CHECK(rows.size() == 3 && rows.back().title == "Password reset");
    CHECK(plans->GetStatus(1) == "Up to date"); // linked to the new one only
    {
        const auto linked = core::PlanStore(frame->GetPage(0)->GetProject()).plans().at(1);
        CHECK(linked.benchmarks.size() == 1 && linked.benchmarks.back().id == rows.back().id);
    }
    // Test files for a plan: reviewed, then only new ones are written, inside
    // the project, and added to the plan with their commands.
    plans->Select(0);
    const fs::path oneRoot = frame->GetPage(0)->GetProject().root();
    core::writeTextFile(oneRoot / "tests" / "existing_test.py", "mine");
    const std::string shopId = frame->GetPage(0)->GetBenchmarks()->GetTable().benchmarks.at(0).id;
    g_agent.replies = {R"({"questions":[],"notes":"Cart totals need a person.","tests":[)"
                       R"({"file":"tests/shop_test.py","content":"assert True\n","command":"python tests/shop_test.py",)"
                       R"("metrics":[{"benchmark":")" + shopId + R"(","metric":"Lists products"}]},)"
                       R"({"file":"tests/existing_test.py","content":"x","command":"python x","metrics":[]}]})"};
    auto *writeTests = find<wxButton>(plans, "plan-write-tests");
    CHECK(writeTests->IsEnabled());
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kTestsReviewName);
        auto *files = find<wxCheckListBox>(dialog, "test-files");
        CHECK(files->GetCount() == 2 && files->IsChecked(0) && !files->IsChecked(1));
        CHECK(files->GetString(1) == "tests/existing_test.py (exists)");
        CHECK(find<wxStaticText>(dialog, "test-notes")->GetLabel().Contains("Cart totals need a person."));
        CHECK(find<wxStaticText>(dialog, "test-metrics")->GetLabel().Contains("Shop, edited: Lists products"));
        CHECK(find<wxTextCtrl>(dialog, "test-content")->GetValue() == "assert True\n");
        // An existing file cannot be chosen.
        files->Check(1, true);
        wxCommandEvent toggled(wxEVT_CHECKLISTBOX, files->GetId());
        toggled.SetEventObject(files);
        toggled.SetInt(1);
        files->ProcessWindowEvent(toggled);
        CHECK(!files->IsChecked(1));
        // The command can be changed before it is saved.
        find<wxTextCtrl>(dialog, "test-command")->SetValue("py -m pytest tests/shop_test.py");
        CHECK(find<wxButton>(dialog, "write-tests")->GetLabel() == "Write 1 File");
        return wxID_OK;
    });
    click(writeTests);
    CHECK(core::readTextFile(oneRoot / "tests" / "shop_test.py") == "assert True\n");
    CHECK(core::readTextFile(oneRoot / "tests" / "existing_test.py") == "mine");
    {
        const auto withTests = core::PlanStore(frame->GetPage(0)->GetProject()).plans().at(0);
        CHECK(withTests.tests.size() == 1 && withTests.tests.at(0).file == "tests/shop_test.py");
        CHECK(withTests.tests.at(0).command == "py -m pytest tests/shop_test.py");
        CHECK((withTests.tests.at(0).metrics == std::vector<core::MetricRef>{{shopId, "Lists products"}}));
    }
    CHECK(std::any_of(g_log.entries().begin(), g_log.entries().end(), [](const core::LogEntry &entry) {
        return entry.text == "Wrote tests/shop_test.py for the plan \"Everything\".";
    }));
    // Tests that are not wanted are dropped once the user confirms.
    g_agent.replies = {R"({"questions":[],"notes":"","tests":[{"file":"tests/more_test.py","content":"x",)"
                       R"("command":"python tests/more_test.py","metrics":[]}]})"};
    dialogs.Expect(wxID_OK); // start
    dialogs.Expect(wxID_CANCEL);
    dialogs.Expect(wxID_YES); // discard
    click(writeTests);
    CHECK(!fs::exists(oneRoot / "tests" / "more_test.py"));

    // Running a plan's tests shows their commands first, then marks the
    // metrics they check, and says what happened.
    {
        core::writeTextFile(oneRoot / "tests" / "fail_test.cmd", "rem");
        core::PlanStore store(frame->GetPage(0)->GetProject());
        core::Plan withTests = store.plans().at(0);
        const auto &benchmarks = frame->GetPage(0)->GetBenchmarks()->GetTable().benchmarks;
        withTests.tests = {{"tests/shop_test.py", "exit 0", {{shopId, "Lists products"}}},
                           {"tests/fail_test.cmd", "exit 1", {{benchmarks.back().id, "Mail arrives"}}},
                           {"tests/gone_test.py", "exit 0", {}}};
        store.save(withTests);
        frame->GetPage(0)->RefreshFromDisk();
    }
    plans->Select(0);
    CHECK(plans->GetStatus(0).EndsWith(wxString::FromUTF8(" \xC2\xB7 3 tests")));
    CHECK(!plans->GetStatus(0).Contains(wxString::FromUTF8("\xC3\x82"))); // no garbled separator
    auto *runTests = find<wxButton>(plans, "plan-run-tests");
    CHECK(runTests->IsEnabled());
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetExtendedMessage().Contains("tests/fail_test.cmd:\n    exit 1"));
        return wxID_NO;
    });
    click(runTests);
    CHECK(!frame->GetPage(0)->GetBenchmarks()->GetTable().benchmarks.at(0).metrics.at(0).met);
    dialogs.Expect(wxID_YES);
    dialogs.Expect([](wxDialog *dialog) {
        auto *summary = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(summary && summary->GetMessage() == "1 of 3 tests passed.");
        CHECK(summary->GetExtendedMessage().Contains("Met:\nShop, edited: Lists products"));
        CHECK(summary->GetExtendedMessage().Contains("Not met:\nPassword reset: Mail arrives"));
        CHECK(summary->GetExtendedMessage().Contains("Not run:\ntests/gone_test.py"));
        return wxID_OK;
    });
    click(runTests);
    {
        const auto &rows = frame->GetPage(0)->GetBenchmarks()->GetTable().benchmarks;
        CHECK(rows.at(0).metrics.at(0).met && !rows.back().metrics.at(0).met);
    }
    CHECK(std::any_of(g_log.entries().begin(), g_log.entries().end(), [](const core::LogEntry &entry) {
        return entry.text.starts_with("tests/fail_test.cmd failed, with exit code 1");
    }));
    g_agent.state = core::AgentState::NotInstalled;

    // Deleting asks first.
    plans->Select(1);
    auto *remove = find<wxButton>(plans, "delete-plan");
    CHECK(remove->IsEnabled());
    dialogs.Expect(wxID_NO);
    click(remove);
    CHECK(plans->GetPlans().size() == 2);
    dialogs.Expect(wxID_YES);
    click(remove);
    CHECK(plans->GetPlans().size() == 1 && core::PlanStore(frame->GetPage(0)->GetProject()).plans().size() == 1);
    CHECK(!remove->IsEnabled());

    // Its own button hides it; the choice holds next time.
    click(find<wxButton>(plans, "hide-plans"));
    CHECK(!frame->ArePlansShown() && !settings().plansOpen && !toggle->GetValue());
    frame->ShowPlans(true);
    frame->Close();
    wxTheApp->ProcessIdle();
    frame = newFrame(session);
    CHECK(frame->ArePlansShown());
    frame->ShowPlans(false);
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

void check(wxCheckBox *box, bool value)
{
    box->SetValue(value);
    wxCommandEvent event(wxEVT_CHECKBOX, box->GetId());
    event.SetEventObject(box);
    event.SetInt(value);
    box->ProcessWindowEvent(event);
}

void testVersionControl(const fs::path &dir)
{
    const fs::path folder = dir / L"git \x0645 project";
    fs::create_directories(folder);
    const fs::path session = dir / "version-control-session.txt";
    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();
    frame->OpenFolders({folder});
    auto *page = frame->GetPage(0);
    auto *box = find<wxCheckBox>(page, "version-control");
    CHECK(box && !box->GetValue());
    const core::Git git(folder);

    // Not a repository: it offers to create one, and stays off if not.
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage().Contains("not a git repository"));
        CHECK(ask->GetExtendedMessage().Contains("git init"));
        return wxID_NO;
    });
    check(box, true);
    CHECK(!box->GetValue() && !page->GetProject().versionControl() && !git.isRepository({}));
    dialogs.Expect(wxID_YES);
    check(box, true);
    CHECK(box->GetValue() && page->GetProject().versionControl() && git.isRepository({}));

    // Off and on again: the repository is already there, so nothing is asked.
    check(box, false);
    CHECK(!page->GetProject().versionControl() && git.isRepository({}));
    check(box, true);
    CHECK(page->GetProject().versionControl());

    // Marking the version done tags the latest commit, quietly when all is well.
    const fs::path program = core::Git::find();
    const auto gitRun = [&](std::vector<std::wstring> arguments) {
        arguments.insert(arguments.begin(), {L"-C", folder.wstring()});
        return core::runProcess(program, arguments, {}, {});
    };
    gitRun({L"config", L"user.name", L"Test"});
    gitRun({L"config", L"user.email", L"test@example.com"});
    gitRun({L"config", L"commit.gpgsign", L"false"});
    {
        core::BenchmarkFile file(page->GetProject());
        core::Benchmark finished{"Finished", {{"Works", true}}, true, true, true};
        file.save({0, 0, 1}, {false, {finished}});
    }
    page->RefreshFromDisk();
    auto *done = find<wxButton>(page, "Mark Version Done");
    CHECK(done && done->IsEnabled());
    const auto markDone = [&] {
        wxButton *button = page->GetBenchmarks()->GetTable().done ? find<wxButton>(page, "Reopen Version") : nullptr;
        if (button)
            click(button); // reopen first
        click(find<wxButton>(page, "Mark Version Done"));
    };
    dialogs.Expect([](wxDialog *dialog) {
        auto *tell = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(tell && tell->GetMessage().Contains("no commits yet"));
        return wxID_OK;
    });
    markDone();
    CHECK(page->GetBenchmarks()->GetTable().done);
    const std::string first = git.commitAll("First", {});
    markDone();
    const auto tagged = [&] { return core::runProcess(program, {L"-C", folder.wstring(), L"rev-parse", L"V-0.0.1^{commit}"}, {}, {}).output; };
    CHECK(tagged().starts_with(first));
    markDone(); // already there: nothing to say
    CHECK(std::any_of(g_log.entries().begin(), g_log.entries().end(), [](const core::LogEntry &entry) {
        return entry.text == "Tagged the latest commit as V-0.0.1.";
    }));
    // Not moved to a newer commit.
    core::writeTextFile(folder / "more.txt", "more");
    git.commitAll("More", {});
    dialogs.Expect([](wxDialog *dialog) {
        auto *tell = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(tell && tell->GetMessage().Contains("already on another commit"));
        CHECK(tell->GetExtendedMessage().Contains("git tag -d V-0.0.1"));
        return wxID_OK;
    });
    markDone();
    CHECK(tagged().starts_with(first));
    // Changes not committed are not part of it.
    gitRun({L"tag", L"-d", L"V-0.0.1"});
    core::writeTextFile(folder / "loose.txt", "loose");
    dialogs.Expect([](wxDialog *dialog) {
        auto *tell = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(tell && tell->GetMessage().Contains("changes that are not committed"));
        return wxID_OK;
    });
    markDone();
    CHECK(!tagged().starts_with(first) && !tagged().empty());
    // Without version control, nothing is tagged.
    check(box, false);
    gitRun({L"tag", L"-d", L"V-0.0.1"});
    markDone();
    CHECK(gitRun({L"tag", L"--list", L"V-0.0.1"}).output.empty());
    check(box, true);

    // Remembered by the project itself.
    frame->Close();
    wxTheApp->ProcessIdle();
    frame = newFrame(session);
    frame->RestoreSession();
    CHECK(frame->GetTabs()->GetPageCount() == 1);
    if (frame->GetTabs()->GetPageCount() == 1)
        CHECK(find<wxCheckBox>(frame->GetPage(0), "version-control")->GetValue());
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

bool contains(const std::string &text, const std::string &part)
{
    return text.find(part) != std::string::npos;
}

void testEvaluatePlan(const fs::path &dir)
{
    const fs::path folder = dir / L"evaluate \x0645 ui";
    fs::create_directories(folder);
    std::string shopId, signId;
    {
        const core::Project project(folder);
        core::BenchmarkFile file(project);
        file.save({0, 0, 1}, {false, {{"Shop", {{"Lists products"}, {"Shows prices", true}}},
                                     {"Sign in", {{"Works", true}}, true}, {"Other", {{"Not in the plan"}}}}});
        const auto table = file.table({0, 0, 1});
        shopId = table.benchmarks.at(0).id;
        signId = table.benchmarks.at(1).id;
        core::Plan plan{{0, 0, 1}, "", "Shop and sign in", false,
                        {core::snapshot(table.benchmarks.at(0)), core::snapshot(table.benchmarks.at(1))}, {}, 0, "# P", ""};
        core::PlanStore(project).save(plan);
    }
    const fs::path session = dir / "evaluate-session.txt";
    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();
    frame->OpenFolders({folder});
    frame->ShowPlans(true);
    auto *plans = frame->GetPlansPanel();
    auto *page = frame->GetPage(0);
    plans->Select(0);
    auto *evaluate = find<wxButton>(plans, "plan-evaluate");
    CHECK(evaluate && evaluate->IsEnabled());

    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    const std::string verdicts =
        R"({"notes":"Prices need a person.","verdicts":[)"
        R"({"benchmark":")" + shopId + R"(","metric":"Lists products","met":true,"reason":"shop.py lists them."},)"
        R"({"benchmark":")" + signId + R"(","metric":"Works","met":false,"reason":"No sign-in page."}]})";
    g_agent.replies = {verdicts};
    // Cancelled at the start: nothing is asked.
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Let Test Agent evaluate the plan \"Shop and sign in\"?");
        CHECK(ask->GetExtendedMessage().Contains("3 success metrics") &&
              ask->GetExtendedMessage().Contains("cannot change files or run commands"));
        return wxID_NO;
    });
    click(evaluate);
    CHECK(g_agent.requests.empty());

    // Reviewed: the differing verdicts are ticked; the user keeps only one.
    dialogs.Expect(wxID_YES);
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kVerdictsReviewName);
        auto *list = find<wxDataViewListCtrl>(dialog, "verdicts");
        CHECK(list && list->GetItemCount() == 2);
        CHECK(list->GetToggleValue(0, 0) && list->GetToggleValue(1, 0)); // both differ
        CHECK(list->GetTextValue(0, 1) == "Shop" && list->GetTextValue(0, 3) == "Not met" &&
              list->GetTextValue(0, 4) == "Met");
        CHECK(find<wxTextCtrl>(dialog, "verdict-reason")->GetValue() == "shop.py lists them.");
        auto *notes = find<wxStaticText>(dialog, "evaluate-notes");
        CHECK(notes && notes->GetLabel().Contains("Prices need a person."));
        CHECK(notes->GetLabel().Contains("Not judged, so left as they are:") && notes->GetLabel().Contains("Shows prices"));
        list->SetToggleValue(false, 1, 0); // keep Sign in as it is
        return wxID_OK;
    });
    click(evaluate);
    CHECK(g_agent.requests.size() == 1);
    const auto &request = g_agent.requests.at(0);
    CHECK(request.allowReading && !request.allowWorking && request.folder == page->GetProject().root());
    CHECK(contains(request.prompt, "\"Lists products\"") && !contains(request.prompt, "Not in the plan"));
    {
        const auto &rows = page->GetBenchmarks()->GetTable().benchmarks;
        CHECK(rows.at(0).metrics.at(0).met && rows.at(0).metrics.at(1).met);
        CHECK(rows.at(1).metrics.at(0).met && rows.at(1).done); // not applied
    }

    // Applied when chosen: no longer met clears Done. Cancelled: nothing changes.
    g_agent.replies = {verdicts, verdicts};
    dialogs.Expect(wxID_YES);
    dialogs.Expect(wxID_OK); // the one still differing: Sign in
    click(evaluate);
    CHECK(!page->GetBenchmarks()->GetTable().benchmarks.at(1).metrics.at(0).met);
    CHECK(!page->GetBenchmarks()->GetTable().benchmarks.at(1).done);
    dialogs.Expect(wxID_YES);
    dialogs.Expect([](wxDialog *dialog) {
        auto *list = find<wxDataViewListCtrl>(dialog, "verdicts");
        CHECK(!list->GetToggleValue(0, 0) && !list->GetToggleValue(1, 0)); // nothing differs now
        return wxID_CANCEL;
    });
    click(evaluate);

    // Not for a version that is done.
    {
        core::BenchmarkFile file(page->GetProject());
        file.save({0, 0, 1}, {false, {{"Done", {{"m", true}}, true, true, true}}});
    }
    page->RefreshFromDisk();
    page->GetBenchmarks()->SetVersionDone(true);
    plans->Select(0);
    CHECK(!evaluate->IsEnabled());

    g_agent.state = core::AgentState::NotInstalled;
    frame->ShowPlans(false);
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

void testImplementPlan(const fs::path &dir)
{
    const fs::path program = core::Git::find();
    if (program.empty())
        return;
    const fs::path folder = dir / L"implement \x0645 ui";
    fs::create_directories(folder / "tests");
    const auto gitRun = [&](std::vector<std::wstring> arguments) {
        arguments.insert(arguments.begin(), {L"-C", folder.wstring()});
        return core::runProcess(program, arguments, {}, {}).output;
    };
    const core::Git git(folder);
    git.init({});
    gitRun({L"config", L"user.name", L"Test"});
    gitRun({L"config", L"user.email", L"test@example.com"});
    gitRun({L"config", L"commit.gpgsign", L"false"});
    {
        const core::Project project(folder);
        core::BenchmarkFile file(project);
        file.save({0, 0, 1}, {false, {{"Shop", {{"Lists products"}}}, {"Sign in", {{"Works", true}}},
                                     {"Cart", {{"Adds items"}}}}});
        const auto table = file.table({0, 0, 1});
        core::Plan plan{{0, 0, 1}, "", "Build the shop", true, {}, {}, 0, "# Plan", ""};
        core::acceptChanges(plan, table);
        plan.tests = {{"tests/cart.cmd", "if exist cart.txt (exit 0) else (exit 1)", {{table.benchmarks.at(2).id, "Adds items"}}}};
        core::writeTextFile(folder / "tests" / "cart.cmd", "rem");
        core::PlanStore(project).save(plan);
        project.setVersionControl(true);
        git.commitAll("Start", {});
    }
    core::writeTextFile(folder / "dirty.txt", "mine");

    const fs::path session = dir / "implement-session.txt";
    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();
    frame->OpenFolders({folder});
    frame->ShowPlans(true);
    auto *plans = frame->GetPlansPanel();
    auto *page = frame->GetPage(0);
    plans->Select(0);
    auto *implement = find<wxButton>(plans, "plan-implement");
    CHECK(implement && implement->IsEnabled() && !plans->GetStatus(0).Contains("all met"));

    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    g_agent.replies = {R"({"summary":"Listed them.","problem":"","metrics":[{"metric":"Lists products","met":true,"how":"ran it"}]})",
                       R"({"summary":"Added a cart.","problem":"","metrics":[]})"};
    g_agent.onAsk = [&](const core::AgentRequest &request) {
        core::writeTextFile(folder / (request.conversation.empty() ? "shop.txt" : "cart.txt"), "done");
    };
    // The tests first? Skipped.
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage().Contains("Run the plan's tests first"));
        return wxID_NO;
    });
    // Changes not committed: the user commits them, and the app checks again.
    dialogs.Expect([&](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage().Contains("not committed yet"));
        CHECK(ask->GetExtendedMessage().Contains("dirty.txt"));
        git.commitAll("Mine", {});
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Let Test Agent implement the plan \"Build the shop\"?");
        const wxString text = ask->GetExtendedMessage();
        CHECK(text.Contains("One at a time, in this order:\n    Shop\n    Cart"));
        CHECK(text.Contains("Already met, so left out:\n    Sign in"));
        CHECK(text.Contains("Test Agent working notice") && text.Contains("is committed"));
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *summary = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(summary && summary->GetMessage().Contains("is fully implemented"));
        if (summary && !summary->GetMessage().Contains("is fully implemented")) // to find out why, if it happens
            std::cerr << summary->GetMessage().utf8_string() << "\n" << summary->GetExtendedMessage().utf8_string() << "\n";
        CHECK(summary->GetExtendedMessage().Contains("Shop: Implemented, committed as "));
        CHECK(summary->GetExtendedMessage().Contains("    Listed them."));
        CHECK(summary->GetExtendedMessage().Contains("Done is not marked"));
        return wxID_OK;
    });
    click(implement);
    CHECK(g_agent.requests.size() == 2 && g_agent.requests.at(0).allowWorking);
    {
        const auto &rows = page->GetBenchmarks()->GetTable().benchmarks;
        CHECK(rows.at(0).metricsMet() && rows.at(2).metricsMet() && !rows.at(0).done);
    }
    CHECK(contains(gitRun({L"log", L"--format=%s"}), "Implement Cart\nImplement Shop\nMine\nStart"));
    CHECK(git.changes({}).empty());
    // Nothing left to implement.
    plans->Select(0);
    CHECK(!implement->IsEnabled() && plans->GetStatus(0).Contains("all met"));
    dialogs.Expect([](wxDialog *dialog) {
        auto *info = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(info && info->GetMessage().Contains("nothing to implement"));
        return wxID_OK;
    });
    page->ImplementPlan(plans->GetPlans().at(0));

    // Not finished, without version control: the work is left uncommitted.
    {
        core::BenchmarkFile file(page->GetProject());
        auto table = file.table({0, 0, 1});
        table.benchmarks.push_back({"Pay", {{"Takes cards"}}});
        file.save({0, 0, 1}, table);
    }
    page->RefreshFromDisk();
    check(find<wxCheckBox>(page, "version-control"), false);
    g_agent.requests.clear();
    g_agent.replies = {R"({"summary":"Tried.","problem":"No card reader.","metrics":[{"metric":"Takes cards","met":false,"how":"no reader"}]})"};
    g_agent.onAsk = [&](const core::AgentRequest &) { core::writeTextFile(folder / "pay.txt", "half"); };
    dialogs.Expect(wxID_NO); // no tests first
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetExtendedMessage().Contains("Nothing is committed"));
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *summary = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(summary && summary->GetMessage() == "0 of 1 benchmark implemented.");
        CHECK(summary->GetExtendedMessage().Contains("Pay: Not finished: 0 of 1 metrics met"));
        CHECK(summary->GetExtendedMessage().Contains("Not met: Takes cards (no reader)"));
        CHECK(summary->GetExtendedMessage().Contains("No card reader."));
        return wxID_OK;
    });
    plans->Select(0);
    click(implement);
    CHECK(g_agent.requests.size() == 1);
    const auto changes = git.changes({});
    CHECK(std::any_of(changes.begin(), changes.end(), [](const std::string &line) { return contains(line, "pay.txt"); }));

    g_agent.onAsk = nullptr;
    g_agent.state = core::AgentState::NotInstalled;
    frame->ShowPlans(false);
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

std::size_t pageOf(MainFrame *frame, const fs::path &folder)
{
    for (std::size_t i = 0; i < frame->GetTabs()->GetPageCount(); ++i) {
        if (frame->GetPage(i)->GetProject().isSameFolder(folder))
            return i;
    }
    return wxNOT_FOUND;
}

// The labels of a window's static texts, to find a message in a custom dialog.
bool hasText(wxWindow *window, const wxString &part)
{
    for (wxWindow *child : window->GetChildren()) {
        if (auto *text = dynamic_cast<wxStaticText *>(child); text && text->GetLabel().Contains(part))
            return true;
        if (hasText(child, part))
            return true;
    }
    return false;
}

void testFrontend(const fs::path &dir)
{
    const fs::path program = core::Git::find();
    if (program.empty())
        return;
    // Commits made by the app need a name, whatever this computer has set up.
    SetEnvironmentVariableW(L"GIT_AUTHOR_NAME", L"Test");
    SetEnvironmentVariableW(L"GIT_AUTHOR_EMAIL", L"test@example.com");
    SetEnvironmentVariableW(L"GIT_COMMITTER_NAME", L"Test");
    SetEnvironmentVariableW(L"GIT_COMMITTER_EMAIL", L"test@example.com");
    const fs::path source = dir / "ui-template";
    fs::create_directories(source / "src");
    const core::Git templateGit(source);
    templateGit.init({});
    core::writeTextFile(source / "package.json", "{}");
    core::writeTextFile(source / "src" / "Card.jsx", "card");
    templateGit.commitAll("Template", {});

    const fs::path stacks = dir / "frontend-stacks";
    fs::create_directories(stacks);
    DialogAnswers dialogs;
    auto *frame = newFrame(dir / "frontend-session.txt");
    frame->Show();
    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    g_agent.replies = {R"({"templateNotes":"### Components\n\n- `src/Card.jsx`: a card"})"};

    // Created with a template: cloned, described by the agent, then committed.
    dialogs.Expect([&](wxDialog *dialog) {
        find<wxTextCtrl>(dialog, "full-stack-location")->SetValue(stacks.wstring());
        find<wxTextCtrl>(dialog, "full-stack-title")->SetValue("Shop");
        find<wxTextCtrl>(dialog, "full-stack-template")->SetValue(source.wstring());
        return wxID_OK;
    });
    dialogs.Expect([&](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Start the frontend from the template " + wxString(source.wstring()) + "?");
        CHECK(ask->GetExtendedMessage().Contains("Test Agent reads its files") &&
              !ask->GetExtendedMessage().Contains("deletes"));
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *done = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(done && done->GetMessage() == "The frontend now starts from the template.");
        CHECK(done->GetExtendedMessage().StartsWith("First commit: "));
        return wxID_OK;
    });
    click(find<wxButton>(frame, "new-full-stack-button"));
    const fs::path front = stacks / "Shop" / "shop-frontend";
    CHECK(frame->GetTabs()->GetPageCount() == 3);
    CHECK(frame->GetCurrentPage()->GetProject().isSameFolder(front));
    CHECK(fs::exists(front / "src" / "Card.jsx"));
    CHECK(g_agent.requests.size() == 1 && g_agent.requests.at(0).allowReading && !g_agent.requests.at(0).allowWorking);
    const std::string agents = core::readTextFile(core::agentsFile(front));
    CHECK(contains(agents, "## Template\n\n### Components") && contains(agents, "Build on its components first"));
    const core::Git git(front);
    CHECK(git.commitsSince("", {}) == 1 && git.changes({}).empty());
    CHECK(contains(core::runProcess(program, {L"-C", front.wstring(), L"log", L"--format=%s"}, {}, {}).output,
                   "Initiate frontend repo from "));

    // The frontend stands out: its tag and the dot on its tab; the backend has its own, the root neither.
    auto *frontPage = frame->GetCurrentPage();
    auto *tag = find<wxPanel>(frontPage, "frontend-tag");
    CHECK(tag && tag->GetBackgroundColour() == FrontendColour());
    CHECK(find<wxStaticText>(frontPage, "frontend-tag-text")->GetLabel() == "FRONTEND");
    const std::size_t frontIndex = frame->GetTabs()->GetPageIndex(frontPage);
    CHECK(frame->GetTabs()->GetPageBitmap(frontIndex).IsOk());
    for (std::size_t i = 0; i < frame->GetTabs()->GetPageCount(); ++i) {
        if (i != frontIndex) {
            CHECK(!find<wxPanel>(frame->GetPage(i), "frontend-tag"));
            CHECK(!find<wxButton>(frame->GetPage(i), "build-from-backend"));
            const bool backend = core::projectType(frame->GetPage(i)->GetProject()) == core::ProjectType::Backend;
            CHECK(frame->GetTabs()->GetPageBitmap(i).IsOk() == backend);
            CHECK((find<wxPanel>(frame->GetPage(i), "backend-tag") != nullptr) == backend);
        }
    }
    CHECK(frontPage->GetFullStackBar()->GetStatus().Contains("From the template ui-template."));

    // Using a template again would delete the work: it says so, and nothing changes if refused.
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxTextEntryDialog *>(dialog);
        CHECK(ask);
        if (ask)
            ask->SetValue("https://example.com/other.git");
        return wxID_OK;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetExtendedMessage().Contains("This deletes the frontend's own files and its 1 commit:"));
        CHECK(ask->GetExtendedMessage().Contains(wxString::FromUTF8("\xE2\x80\xA2 package.json")));
        return wxID_NO;
    });
    click(find<wxButton>(frontPage, "use-template"));
    CHECK(fs::exists(front / "src" / "Card.jsx") && git.commitsSince("", {}) == 1);

    // Built from the backend's done versions, in one go.
    const fs::path back = stacks / "Shop" / "shop-backend";
    {
        const core::Project backend(back);
        core::BenchmarkFile file(backend); // keeps a reference to the project
        file.save({1, 0, 0}, {true, {{"Books API", {{"Lists books", true}}, true, true, true}}});
        file.save({1, 1, 0}, {false, {{"Orders API", {{"Takes orders"}}}}});
    }
    g_agent.requests.clear();
    g_agent.replies = {R"({"uiBenchmarks":[{"title":"Book list","metrics":["Shows the books"]}]})",
                       R"({"questions":[],"title":"Books UI","plan":"# Books"})",
                       R"({"summary":"Built it.","problem":"","metrics":[{"metric":"Shows the books","met":true,"how":"x"}]})"};
    g_agent.onAsk = [&](const core::AgentRequest &request) {
        if (request.allowWorking)
            core::writeTextFile(front / "src" / "Books.jsx", "books");
    };
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kBuildFromBackendName);
        auto *list = find<wxCheckListBox>(dialog, "backend-versions");
        CHECK(list->GetCount() == 2 && list->IsChecked(0) && !list->IsChecked(1));
        CHECK(list->GetString(0) == wxString::FromUTF8("V-1.0.0 \xC2\xB7 1 benchmark"));
        CHECK(list->GetString(1).EndsWith("not done in the backend"));
        CHECK(find<wxButton>(dialog, "start-build")->GetLabel() == "Build 1 Version");
        CHECK(hasText(dialog, "does not stop"));
        return wxID_OK;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *summary = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(summary && summary->GetMessage() == "The frontend is built for 1 backend version.");
        CHECK(summary->GetExtendedMessage().Contains("V-1.0.0: Built: 1 benchmark implemented"));
        CHECK(summary->GetExtendedMessage().Contains("Book list: Implemented, committed as "));
        return wxID_OK;
    });
    click(find<wxButton>(frontPage, "build-from-backend"));
    CHECK(g_agent.requests.size() == 3 && g_agent.requests.at(2).allowWorking);
    CHECK(contains(g_agent.requests.at(0).prompt, "Lists books") && contains(g_agent.requests.at(0).prompt, "Card.jsx"));
    CHECK(frontPage->GetFullStackBar()->GetStatus().Contains("Built from the backend: V-1.0.0."));
    {
        core::BenchmarkFile file(frontPage->GetProject());
        CHECK(file.table({1, 0, 0}).benchmarks.size() == 1 && file.table({1, 0, 0}).benchmarks.at(0).metricsMet());
    }
    CHECK(git.commitsSince("", {}) == 3 && git.changes({}).empty()); // the benchmark, then the build
    CHECK(contains(core::runProcess(program, {L"-C", front.wstring(), L"log", L"-1", L"--format=%s"}, {}, {}).output,
                   "Build the frontend for the backend's V-1.0.0"));
    // Nothing left to build.
    dialogs.Expect([](wxDialog *dialog) {
        auto *list = find<wxCheckListBox>(dialog, "backend-versions");
        CHECK(!list->IsChecked(0) && list->GetString(0).EndsWith("already built"));
        CHECK(find<wxStaticText>(dialog, "nothing-to-build") && !find<wxButton>(dialog, "start-build")->IsEnabled());
        return wxID_CANCEL;
    });
    CHECK(!frontPage->GetFullStackBar()->BuildFromBackend());

    g_agent.onAsk = nullptr;
    g_agent.state = core::AgentState::NotInstalled;
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

// Chooses the item of a choice or radio box, as the user would.
template <typename Control>
void choose(Control *control, int item, wxEventType type)
{
    control->SetSelection(item);
    wxCommandEvent event(type, control->GetId());
    event.SetEventObject(control);
    event.SetInt(item);
    control->ProcessWindowEvent(event);
}

void testBackend(const fs::path &dir)
{
    const fs::path program = core::Git::find();
    if (program.empty())
        return;
    SetEnvironmentVariableW(L"GIT_AUTHOR_NAME", L"Test");
    SetEnvironmentVariableW(L"GIT_AUTHOR_EMAIL", L"test@example.com");
    SetEnvironmentVariableW(L"GIT_COMMITTER_NAME", L"Test");
    SetEnvironmentVariableW(L"GIT_COMMITTER_EMAIL", L"test@example.com");
    const fs::path stacks = dir / "backend-stacks";
    fs::create_directories(stacks);
    std::string gitProblem;
    const fs::path root = core::createFullStack(stacks, "Books", gitProblem);
    const fs::path front = root / "books-frontend", back = root / "books-backend";
    {
        const core::Project backend(back);
        core::BenchmarkFile file(backend);
        file.save({1, 0, 0}, {false, {{"Books API", {{"Lists books"}}}}});
    }
    const core::Git git(back);
    git.commitAll("Benchmarks", {});
    const auto lastCommit = [&] {
        return core::runProcess(program, {L"-C", back.wstring(), L"log", L"-1", L"--format=%s"}, {}, {}).output;
    };

    DialogAnswers dialogs;
    auto *frame = newFrame(dir / "backend-session.txt");
    frame->Show();
    frame->OpenFolders({root});
    CHECK(frame->GetTabs()->GetPageCount() == 3);
    auto *backPage = frame->GetPage(pageOf(frame, back));
    auto *frontPage = frame->GetPage(pageOf(frame, front));
    auto *rootPage = frame->GetPage(pageOf(frame, root));

    // The backend stands out in a colour of its own, and has its own buttons.
    auto *tag = find<wxPanel>(backPage, "backend-tag");
    CHECK(tag && tag->GetBackgroundColour() == BackendColour() && BackendColour() != FrontendColour());
    CHECK(find<wxStaticText>(backPage, "backend-tag-text")->GetLabel() == "BACKEND");
    CHECK(frame->GetTabs()->GetPageBitmap(frame->GetTabs()->GetPageIndex(backPage)).IsOk());
    CHECK(find<wxButton>(backPage, "show-schema") && find<wxButton>(backPage, "show-api-docs"));
    for (ProjectPage *page : {frontPage, rootPage})
        CHECK(!find<wxButton>(page, "show-schema") && !find<wxButton>(page, "show-api-docs"));
    for (ProjectPage *page : {backPage, frontPage, rootPage})
        CHECK(find<wxButton>(page, "show-diagrams"));
    FullStackBar *bar = backPage->GetFullStackBar();
    CHECK(bar->GetStatus().Contains("No schema yet. OpenAPI not started."));

    // The schema: none yet, then read by the agent and saved after the user's review.
    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    const std::string column = R"("primaryKey":false,"nullable":true,"unique":false,"default":"",)";
    g_agent.replies = {
        R"({"database":"SQLite","tables":[{"name":"books","columns":[)"
        R"({"name":"id","type":"INTEGER","primaryKey":true,"nullable":false,"unique":false,"default":"","referencesTable":"","referencesColumn":""},)"
        R"({"name":"title","type":"TEXT",)" + column + R"("referencesTable":"","referencesColumn":""},)"
        R"({"name":"author_id","type":"INTEGER",)" + column + R"("referencesTable":"authors","referencesColumn":"id"}]},)"
        R"({"name":"authors","columns":[)"
        R"({"name":"id","type":"INTEGER","primaryKey":true,"nullable":false,"unique":false,"default":"","referencesTable":"","referencesColumn":""}]}]})"};
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kSchemaViewName);
        CHECK(find<wxStaticText>(dialog, "schema-summary")->GetLabel() == "No schema yet.");
        CHECK(!find<wxChoice>(dialog, "schema-version")->IsEnabled());
        CHECK(find<wxButton>(dialog, "update-schema")->GetLabel() == "Update Schema with Test Agent...");
        return kUpdateDocId;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Let Test Agent read the backend's code and update its schema for V-1.0.0?");
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *save = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(save && save->GetMessage() == "Save the schema Test Agent found for V-1.0.0?");
        CHECK(save->GetExtendedMessage().StartsWith("SQLite, 2 tables.\n\nTables:\n- books: 3 columns\n- authors: 1 column"));
        CHECK(save->GetExtendedMessage().EndsWith("V-1.0.0's snapshot, in a commit of its own."));
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxStaticText>(dialog, "schema-summary")->GetLabel() == "SQLite, 2 tables");
        auto *choice = find<wxChoice>(dialog, "schema-version");
        CHECK(choice->GetCount() == 1 && choice->GetString(0) == "V-1.0.0 (current)");
        auto *tables = find<wxTreeCtrl>(dialog, "schema-tables");
        CHECK(tables->GetCount() == 6); // 2 tables and 4 columns
        wxTreeItemIdValue cookie;
        const wxTreeItemId books = tables->GetFirstChild(tables->GetRootItem(), cookie);
        CHECK(tables->GetItemText(books) == "books");
        wxTreeItemIdValue inner;
        CHECK(tables->GetItemText(tables->GetFirstChild(books, inner)) == "id: INTEGER, primary key, not null");
        CHECK(find<wxStaticText>(dialog, "schema-since")->GetLabel() == "The first version with a schema.");
        return wxID_CANCEL;
    });
    CHECK(bar->ShowSchema());
    CHECK(g_agent.requests.size() == 1 && g_agent.requests.at(0).folder == back && !g_agent.requests.at(0).allowWorking);
    CHECK(core::parseSchema(core::readTextFile(back / "db-schema.json")).tables.size() == 2);
    CHECK(fs::exists(back / ".ai-dashboard" / "schema" / "V-1.0.0.json"));
    CHECK(contains(lastCommit(), "Add the database schema for V-1.0.0") && git.changes({}).empty());
    CHECK(contains(core::readTextFile(back / "AGENTS.md"), "Keep db-schema.json up to date"));
    CHECK(bar->GetStatus().Contains("Schema updated in V-1.0.0. OpenAPI not started."));

    // V-1.0.0 is done; V-1.1.0 changes the schema by hand. It becomes V-1.1.0's snapshot.
    {
        const core::Project backend(back);
        core::BenchmarkFile file(backend);
        file.save({1, 0, 0}, {true, {{"Books API", {{"Lists books", true}}, true, true, true}}});
        file.save({1, 1, 0}, {false, {{"Orders API", {{"Takes orders"}}}}});
    }
    backPage->RefreshFromDisk();
    core::DbSchema changed = core::parseSchema(core::readTextFile(back / "db-schema.json"));
    changed.tables.at(0).columns.push_back({"isbn", "TEXT"});
    core::writeTextFile(back / "db-schema.json", core::schemaText(changed));
    dialogs.Expect([](wxDialog *dialog) {
        auto *choice = find<wxChoice>(dialog, "schema-version");
        CHECK(choice->GetCount() == 2 && choice->GetSelection() == 1 && choice->GetString(1) == "V-1.1.0 (current)");
        CHECK(find<wxStaticText>(dialog, "schema-since")->GetLabel() == "Changes since V-1.0.0:");
        auto *changes = find<wxListBox>(dialog, "schema-changes");
        CHECK(changes->GetCount() == 1 && changes->GetString(0) == "Column books.isbn added");
        choose(choice, 0, wxEVT_CHOICE);
        CHECK(find<wxStaticText>(dialog, "schema-since")->GetLabel() == "The first version with a schema.");
        CHECK(changes->GetCount() == 0);
        return wxID_CANCEL;
    });
    CHECK(bar->ShowSchema());
    CHECK(fs::exists(back / ".ai-dashboard" / "schema" / "V-1.1.0.json"));
    CHECK(bar->GetStatus().Contains("Schema updated in V-1.1.0."));
    // Like the hand edit, the snapshot is left for the user to commit.
    CHECK(git.changes({}).size() == 3); // db-schema.json, the snapshot and benchmarks.json
    git.commitAll("Schema by hand", {});

    // OpenAPI: initialized by the agent, then kept per version.
    const std::string api = R"({"document":"{\"openapi\":\"3.1.0\",\"info\":{\"title\":\"Books\",\"version\":\"1.0.0\"},)"
                            R"(\"paths\":{\"/api/books\":{\"get\":{\"summary\":\"List the books\"}}}}"})";
    g_agent.requests.clear();
    g_agent.replies = {api};
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kApiDocsViewName && find<wxButton>(dialog, "init-openapi"));
        CHECK(find<wxStaticText>(dialog, "api-summary")->GetLabel() == "Not started.");
        return kUpdateDocId;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Let Test Agent write the backend's OpenAPI document for V-1.1.0?");
        CHECK(ask->GetExtendedMessage().Contains("agents that work on the backend are told to keep it up to date"));
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *save = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(save && save->GetExtendedMessage().StartsWith("Books 1.0.0, OpenAPI 3.1.0, 1 endpoint."));
        CHECK(save->GetExtendedMessage().Contains("- GET /api/books: List the books"));
        CHECK(save->GetExtendedMessage().EndsWith("AGENTS.md tells agents to keep it up to date."));
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxButton>(dialog, "update-openapi") && !find<wxButton>(dialog, "init-openapi"));
        auto *endpoints = find<wxListCtrl>(dialog, "api-endpoints");
        CHECK(endpoints->GetItemCount() == 1 && endpoints->GetItemText(0, 0) == "GET" &&
              endpoints->GetItemText(0, 1) == "/api/books" && endpoints->GetItemText(0, 2) == "List the books");
        CHECK(find<wxStaticText>(dialog, "api-summary")->GetLabel() == "Books 1.0.0, 1 endpoint");
        CHECK(find<wxStaticText>(dialog, "api-since")->GetLabel() == "The first version with an OpenAPI document.");
        return wxID_CANCEL;
    });
    CHECK(bar->ShowApiDocs());
    CHECK(contains(lastCommit(), "Add the OpenAPI document for V-1.1.0") && git.changes({}).empty());
    CHECK(contains(core::readTextFile(back / "AGENTS.md"), "Keep openapi.json up to date"));
    CHECK(bar->GetStatus().Contains("Schema updated in V-1.1.0. OpenAPI updated in V-1.1.0."));
    // The same again: nothing to save.
    g_agent.replies = {api};
    dialogs.Expect(kUpdateDocId);
    dialogs.Expect(wxID_YES);
    dialogs.Expect([](wxDialog *dialog) {
        auto *same = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(same && same->GetMessage() == "The OpenAPI document is up to date.");
        return wxID_OK;
    });
    dialogs.Expect(wxID_CANCEL);
    CHECK(!bar->ShowApiDocs());
    CHECK(contains(g_agent.requests.back().prompt, "<current-document>"));

    // Diagrams, from the frontend: the ERD as Mermaid and as an image, then the architecture.
    const fs::path saved = dir / "diagrams";
    g_agent.requests.clear();
    g_agent.replies = {R"({"nodes":[{"id":"web","label":"Web","kind":"frontend","group":"frontend","technology":""},)"
                       R"({"id":"api","label":"API","kind":"service","group":"backend","technology":"Flask"},)"
                       R"({"id":"db","label":"Books DB","kind":"database","group":"backend","technology":"SQLite"}],)"
                       R"("edges":[{"from":"web","to":"api","label":"REST"},{"from":"api","to":"db","label":"SQL"}]})"};
    const auto saveAs = [&](const char *name, const char *expected) {
        dialogs.Expect([=](wxDialog *dialog) {
            auto *file = dynamic_cast<wxFileDialog *>(dialog);
            CHECK(file && file->GetFilename() == expected);
            if (file)
                file->SetPath((saved / name).wstring());
            return wxID_OK;
        });
        dialogs.Expect([](wxDialog *dialog) {
            auto *done = dynamic_cast<wxMessageDialog *>(dialog);
            CHECK(done && done->GetMessage() == "The diagram is saved.");
            return wxID_OK;
        });
    };
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kDiagramsName);
        CHECK(find<wxRadioBox>(dialog, "diagram-kind")->GetSelection() == 0);
        CHECK(find<wxChoice>(dialog, "diagram-version")->GetCount() == 2);
        auto *mermaid = find<wxTextCtrl>(dialog, "diagram-mermaid");
        CHECK(mermaid->IsShown() && !find<wxScrolledWindow>(dialog, "diagram-preview")->IsShown());
        CHECK(mermaid->GetValue().StartsWith("# Books ERD, V-1.1.0\n\n```mermaid\nerDiagram\n"));
        CHECK(mermaid->GetValue().Contains("authors |o--o{ books : \"author_id\""));
        return kSaveDiagramId;
    });
    saveAs("erd.md", "erd-V-1.1.0.md");
    dialogs.Expect([](wxDialog *dialog) {
        choose(find<wxRadioBox>(dialog, "diagram-format"), 1, wxEVT_RADIOBOX);
        CHECK(find<wxScrolledWindow>(dialog, "diagram-preview")->IsShown());
        CHECK(!find<wxTextCtrl>(dialog, "diagram-mermaid")->IsShown());
        CHECK(find<wxStaticBitmap>(dialog, "diagram-image")->GetBitmap().GetWidth() > 200);
        return kSaveDiagramId;
    });
    saveAs("erd.png", "erd-V-1.1.0.png");
    dialogs.Expect([](wxDialog *dialog) {
        choose(find<wxRadioBox>(dialog, "diagram-kind"), 1, wxEVT_RADIOBOX);
        CHECK(find<wxStaticText>(dialog, "diagram-note")->GetLabel().Contains("not described yet"));
        CHECK(!find<wxButton>(dialog, "save-diagram")->IsEnabled());
        CHECK(find<wxStaticText>(dialog, "architecture-status")->GetLabel() == "Not described yet.");
        return kDescribeArchitectureId;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Let Test Agent read both parts and describe the project's architecture?");
        return wxID_YES;
    });
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxRadioBox>(dialog, "diagram-kind")->GetSelection() == 1);
        CHECK(find<wxRadioBox>(dialog, "diagram-format")->GetSelection() == 1);
        CHECK(find<wxStaticText>(dialog, "architecture-status")->GetLabel() == "Described just now.");
        CHECK(find<wxButton>(dialog, "save-diagram")->IsEnabled());
        return kSaveDiagramId;
    });
    saveAs("architecture.png", "architecture.png");
    dialogs.Expect([](wxDialog *dialog) {
        choose(find<wxRadioBox>(dialog, "diagram-format"), 0, wxEVT_RADIOBOX);
        CHECK(find<wxTextCtrl>(dialog, "diagram-mermaid")->GetValue().Contains("n_web -->|\"REST\"| n_api"));
        return wxID_CANCEL;
    });
    CHECK(frontPage->GetFullStackBar()->ShowDiagrams());
    CHECK(g_agent.requests.size() == 1 && g_agent.requests.at(0).folder == root);
    CHECK(core::readTextFile(saved / "erd.md").starts_with("# Books ERD, V-1.1.0\n\n```mermaid\nerDiagram\n"));
    for (const char *image : {"erd.png", "architecture.png"}) {
        wxImage loaded;
        {
            wxLogNull quiet;
            CHECK(loaded.LoadFile((saved / image).wstring(), wxBITMAP_TYPE_PNG));
        }
        CHECK(loaded.IsOk() && loaded.GetWidth() > 300 && loaded.GetHeight() > 150);
    }
    CHECK(core::loadArchitecture(root) && core::loadArchitecture(root)->architecture.nodes.size() == 3);
    // From the root, the architecture is there already.
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxStaticText>(dialog, "architecture-status")->GetLabel() == "Described just now.");
        return wxID_CANCEL;
    });
    CHECK(!rootPage->GetFullStackBar()->ShowDiagrams());

    g_agent.state = core::AgentState::NotInstalled;
    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
}

void testPlanBenchmarkChoices(const fs::path &dir)
{
    // Plan A has x1, x2 and x3; plan B shares x3; y belongs to neither.
    const fs::path folder = dir / "plan-choices";
    fs::create_directories(folder);
    {
        const core::Project project(folder);
        core::BenchmarkFile file(project);
        file.save({0, 0, 1}, {false, {{"x1", {{"one", true}}, true}, {"x2", {{"two"}}}, {"y", {{"why"}}},
                                     {"x3", {{"three"}}}}});
        const auto table = file.table({0, 0, 1});
        core::Plan a{{0, 0, 1}, "", "A", false, {}, {}, 0, "# A", ""};
        core::linkOnly(a, {table.benchmarks.at(0), table.benchmarks.at(1), table.benchmarks.at(3)});
        core::Plan b{{0, 0, 1}, "", "B", false, {core::snapshot(table.benchmarks.at(3))}, {}, 0, "# B", ""};
        const core::PlanStore store(project);
        store.save(a);
        store.save(b);
    }
    DialogAnswers dialogs;
    auto *frame = newFrame(dir / "plan-choices-session.txt");
    frame->Show();
    frame->OpenFolders({folder});
    auto *page = frame->GetPage(0);
    const auto planA = [&] { return core::PlanStore(page->GetProject()).plans().at(0); };
    const auto titles = [&] {
        std::string list;
        for (const core::Benchmark &benchmark : page->GetBenchmarks()->GetTable().benchmarks)
            list += benchmark.title + " ";
        return list;
    };
    g_agent.state = core::AgentState::Ready;

    // x2 deleted: put back as the plan saved it, without an agent.
    page->GetBenchmarks()->Delete(1);
    g_agent.requests.clear();
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage().StartsWith("1 of the plan's benchmarks is missing from the table"));
        CHECK(ask->GetExtendedMessage().Contains(wxString::FromUTF8("\xE2\x80\xA2 x2")));
        return wxID_YES; // Add Missing
    });
    CHECK(page->GenerateFromPlan(planA()));
    CHECK(g_agent.requests.empty() && titles() == "x1 y x3 x2 ");
    CHECK(core::checkPlan(planA(), page->GetBenchmarks()->GetTable()).upToDate());
    // Cancelled: nothing changes.
    page->GetBenchmarks()->Delete(3);
    dialogs.Expect(wxID_CANCEL);
    CHECK(!page->GenerateFromPlan(planA()));
    CHECK(titles() == "x1 y x3 ");
    // Missing ones can also be replaced by a new list, which is the next case too.
    {
        core::Plan a = planA();
        core::acceptChanges(a, page->GetBenchmarks()->GetTable()); // x1, x3
        core::PlanStore(page->GetProject()).save(a);
    }

    // Nothing missing: no question; the agent's list replaces x1, and x3 stays for B.
    g_agent.replies = {R"({"questions":[],"benchmarks":[{"title":"n1","metrics":["new one"]},)"
                       R"({"title":"n2","metrics":[]}]})"};
    dialogs.Expect([](wxDialog *dialog) {
        bool told = false;
        for (wxWindow *child : dialog->GetChildren()) {
            if (auto *text = dynamic_cast<wxStaticText *>(child))
                told = told || text->GetLabel().Contains("in place of the benchmarks it has now");
        }
        CHECK(told);
        return wxID_OK; // start
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *note = find<wxStaticText>(dialog, kReplacingNoteName);
        CHECK(note);
        if (note) {
            const wxString text = note->GetLabel();
            CHECK(text.Contains(wxString::FromUTF8("replaces the plan's benchmarks, which are deleted:\n\xE2\x80\xA2 x1 (done)")));
            CHECK(text.Contains("Their Met and Done checks are lost."));
            CHECK(text.Contains(wxString::FromUTF8("another plan uses them too, but are no longer this plan's:\n\xE2\x80\xA2 x3")));
            CHECK(!text.Contains(wxString::FromUTF8("\xE2\x80\xA2 y")));
        }
        CHECK(find<wxButton>(dialog, "Replace with 2 Benchmarks"));
        return wxID_OK;
    });
    CHECK(page->GenerateFromPlan(planA()));
    CHECK(g_agent.requests.size() == 1);
    // The agent is told of the benchmarks that stay, not of those it replaces.
    CHECK(contains(g_agent.requests.back().prompt, "x3") && !contains(g_agent.requests.back().prompt, "\"x1\""));
    CHECK(titles() == "n1 n2 y x3 ");
    const auto &rows = page->GetBenchmarks()->GetTable().benchmarks;
    const core::Plan a = planA();
    CHECK(a.benchmarks.size() == 2 && a.benchmarks.at(0).id == rows.at(0).id && a.benchmarks.at(1).id == rows.at(1).id);
    CHECK(core::checkPlan(a, page->GetBenchmarks()->GetTable()).upToDate());
    const core::Plan b = core::PlanStore(page->GetProject()).plans().at(1);
    CHECK(b.title == "B" && core::checkPlan(b, page->GetBenchmarks()->GetTable()).upToDate());

    frame->Close();
    wxTheApp->ProcessIdle();
    g_agent.state = core::AgentState::NotInstalled;
    CHECK(dialogs.AllUsed());
}

void testFullStack(const fs::path &dir)
{
    const fs::path stacks = dir / L"stacks \x0645";
    fs::create_directories(stacks);
    const fs::path session = dir / "full-stack-session.txt";
    DialogAnswers dialogs;
    auto *frame = newFrame(session);
    frame->Show();

    // Creating: the title gives the folders, shown before anything is made.
    dialogs.Expect([&](wxDialog *dialog) {
        CHECK(dialog->GetName() == kNewFullStackName);
        auto *title = find<wxTextCtrl>(dialog, "full-stack-title");
        auto *create = find<wxButton>(dialog, "create-full-stack");
        auto *preview = find<wxStaticText>(dialog, "full-stack-preview");
        CHECK(!create->IsEnabled() && preview->GetLabel().Contains("Type a title"));
        find<wxTextCtrl>(dialog, "full-stack-location")->SetValue(stacks.wstring());
        title->SetValue("a|b");
        CHECK(!create->IsEnabled() && preview->GetLabel().Contains("cannot contain"));
        title->SetValue(" My Shop ");
        CHECK(create->IsEnabled() && preview->GetLabel().Contains("my-shop-frontend and my-shop-backend"));
        CHECK(preview->GetLabel().Contains(wxString((stacks / "My Shop").wstring())));
        return wxID_OK;
    });
    click(find<wxButton>(frame, "new-full-stack-button"));
    const fs::path root = stacks / "My Shop";
    const fs::path front = root / "my-shop-frontend", back = root / "my-shop-backend";
    CHECK(fs::exists(core::agentsFile(front)) && fs::exists(core::agentsFile(back)));
    // A tab for the root and one for each part; the root is shown.
    CHECK(frame->GetTabs()->GetPageCount() == 3);
    // Each tab says what its project is.
    const wxString dot = wxString::FromUTF8(" \xC2\xB7 ");
    CHECK(frame->GetTabs()->GetPageText(0) == "My Shop" + dot + "Full stack");
    CHECK(frame->GetTabs()->GetPageText(1) == "my-shop-frontend" + dot + "Frontend");
    CHECK(frame->GetTabs()->GetPageText(2) == "my-shop-backend" + dot + "Backend");
    CHECK(frame->GetTabs()->GetSelection() == 0);
    // Always a new folder: the same title is refused.
    dialogs.Expect([&](wxDialog *dialog) {
        CHECK(find<wxTextCtrl>(dialog, "full-stack-location")->GetValue() == stacks.wstring()); // next to it
        find<wxTextCtrl>(dialog, "full-stack-title")->SetValue("My Shop");
        CHECK(!find<wxButton>(dialog, "create-full-stack")->IsEnabled());
        CHECK(find<wxStaticText>(dialog, "full-stack-preview")->GetLabel().Contains("already there"));
        return wxID_CANCEL;
    });
    click(find<wxButton>(frame, "new-full-stack-button"));
    CHECK(frame->GetTabs()->GetPageCount() == 3);

    // The bars: the root opens the parts, a part opens the other.
    auto *rootBar = frame->GetPage(0)->GetFullStackBar();
    CHECK(rootBar && rootBar->GetStatus().Contains("Full stack project") && rootBar->GetPartName().empty());
    auto *frontBar = frame->GetPage(1)->GetFullStackBar();
    CHECK(frontBar && frontBar->GetStatus().Contains("The summary for the backend is not written yet."));
    CHECK(frontBar->GetStatus().StartsWith("Frontend of"));
    click(find<wxButton>(frame->GetPage(1), "open-other-part"));
    CHECK(waitFor([&] { return frame->GetTabs()->GetSelection() == 2; }));
    frame->GetTabs()->DeletePage(1);
    CHECK(frame->GetTabs()->GetPageCount() == 2);
    click(find<wxButton>(frame->GetPage(0), "open-frontend"));
    CHECK(waitFor([&] { return frame->GetTabs()->GetPageCount() == 3; }));
    CHECK(pageOf(frame, front) != static_cast<std::size_t>(wxNOT_FOUND));
    // The root again: nothing opened twice.
    frame->OpenFolders({root});
    CHECK(frame->GetTabs()->GetPageCount() == 3 && frame->GetTabs()->GetSelection() == 0);
    CHECK(!find<wxButton>(frame->GetPage(0), "update-summary"));

    // The backend's summary: drafted by the agent, then reviewed and saved.
    auto *backPage = frame->GetPage(pageOf(frame, back));
    auto *backBar = backPage->GetFullStackBar();
    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    g_agent.replies = {R"({"partSummary":"## API\n\n- `GET /products`"})"};
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(dialog->GetName() == kSummaryEditorName);
        CHECK(find<wxTextCtrl>(dialog, "summary-text")->GetValue().empty());
        CHECK(!find<wxStaticText>(dialog, "summary-drafted"));
        find<wxTextCtrl>(dialog, "summary-request")->SetValue("Mention sign-in");
        return kDraftSummaryId;
    });
    dialogs.Expect([](wxDialog *dialog) {
        CHECK(find<wxTextCtrl>(dialog, "summary-text")->GetValue() == "### API\n\n- `GET /products`");
        CHECK(find<wxTextCtrl>(dialog, "summary-request")->GetValue() == "Mention sign-in");
        CHECK(find<wxStaticText>(dialog, "summary-drafted"));
        find<wxTextCtrl>(dialog, "summary-text")->SetValue("### API\n\n- `GET /products` lists them.");
        return wxID_OK;
    });
    click(find<wxButton>(backPage, "update-summary"));
    CHECK(g_agent.requests.size() == 1);
    if (!g_agent.requests.empty()) {
        const core::AgentRequest &request = g_agent.requests.back();
        CHECK(request.allowReading && !request.allowWorking && request.folder == back);
        CHECK(contains(request.prompt, "Mention sign-in") && contains(request.prompt, "every endpoint"));
    }
    CHECK(core::summaryOf(core::readTextFile(core::agentsFile(back))) == "### API\n\n- `GET /products` lists them.");
    CHECK(backBar->GetStatus().Contains("Summary for the frontend updated just now"));
    if (!core::Git::find().empty()) {
        CHECK(waitFor([&] { return !backBar->IsCounting(); }));
        CHECK(backBar->GetStatus().EndsWith("updated just now, 0 commits since. No schema yet. OpenAPI not started."));
    }
    // Unchanged: closed without asking; changed: asks first.
    dialogs.Expect(wxID_CANCEL);
    CHECK(!backBar->EditSummary(false));
    dialogs.Expect([](wxDialog *dialog) {
        find<wxTextCtrl>(dialog, "summary-text")->SetValue("Other");
        return wxID_CANCEL;
    });
    dialogs.Expect([](wxDialog *dialog) {
        auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
        CHECK(ask && ask->GetMessage() == "Discard this summary?");
        return wxID_YES;
    });
    CHECK(!backBar->EditSummary(false));
    // The frontend's agents now get it.
    CHECK(contains(core::sharedContext(front), "`GET /products` lists them."));

    // After implementing in a part: an offer to update its summary.
    auto *frontPage = frame->GetPage(pageOf(frame, front));
    {
        const core::Project project(front);
        project.setVersionControl(false);
        core::BenchmarkFile file(project);
        file.save({0, 0, 1}, {false, {{"Shop page", {{"Shows products"}}}}});
        core::Plan plan{{0, 0, 1}, "", "Shop page", true, {}, {}, 0, "# Plan", ""};
        core::acceptChanges(plan, file.table({0, 0, 1}));
        core::PlanStore(project).save(plan);
    }
    frontPage->RefreshFromDisk();
    check(find<wxCheckBox>(frontPage, "version-control"), false);
    const auto implement = [&](bool draft) {
        core::BenchmarkFile file(frontPage->GetProject());
        auto table = file.table({0, 0, 1});
        table.benchmarks.at(0).setMet(0, false);
        file.save({0, 0, 1}, table);
        frontPage->RefreshFromDisk();
        g_agent.requests.clear();
        g_agent.replies = {R"({"summary":"Done.","problem":"","metrics":[{"metric":"Shows products","met":true,"how":"x"}]})"};
        if (draft)
            g_agent.replies.push_back(R"({"partSummary":"Shows `GET /products`."})");
        dialogs.Expect(wxID_YES); // implement
        dialogs.Expect(wxID_OK);  // what was done
        dialogs.Expect([draft](wxDialog *dialog) {
            auto *ask = dynamic_cast<wxMessageDialog *>(dialog);
            CHECK(ask && ask->GetMessage() == "Update the frontend's summary for the backend?");
            return draft ? wxID_YES : wxID_NO;
        });
        if (draft) {
            dialogs.Expect([](wxDialog *dialog) {
                CHECK(find<wxTextCtrl>(dialog, "summary-text")->GetValue() == "Shows `GET /products`.");
                return wxID_OK;
            });
        }
        frontPage->ImplementPlan(core::PlanStore(frontPage->GetProject()).plans().at(0));
    };
    implement(false);
    CHECK(g_agent.requests.size() == 1 && contains(g_agent.requests.at(0).prompt, "<full-stack-project>"));
    CHECK(core::summaryOf(core::readTextFile(core::agentsFile(front))).empty());
    implement(true);
    CHECK(g_agent.requests.size() == 2 && g_agent.requests.at(1).folder == front);
    CHECK(core::summaryOf(core::readTextFile(core::agentsFile(front))) == "Shows `GET /products`.");
    CHECK(frontPage->GetFullStackBar()->GetStatus().Contains("Summary for the backend updated just now"));

    // Reopened as they were, without opening the parts twice.
    frame->Close();
    wxTheApp->ProcessIdle();
    frame = newFrame(session);
    frame->Show();
    frame->RestoreSession();
    CHECK(frame->GetTabs()->GetPageCount() == 3);
    frame->Close();
    wxTheApp->ProcessIdle();

    // A part is known from its own marker, even when the other part is gone.
    fs::rename(back, root / "moved");
    frame = newFrame(dir / "full-stack-alone.txt");
    frame->Show();
    frame->OpenFolders({front});
    CHECK(frame->GetTabs()->GetPageCount() == 1 && frame->GetTabs()->GetPageText(0) == "my-shop-frontend" + dot + "Frontend");
    CHECK(frame->GetPage(0)->GetFullStackBar()->GetStatus().Contains(
        "The backend is not found at " + wxString((fs::path("..") / "my-shop-backend").wstring()) + "."));
    CHECK(!find<wxButton>(frame->GetPage(0), "open-other-part")->IsEnabled());
    frame->OpenFolders({root});
    CHECK(frame->GetTabs()->GetPageCount() == 2); // the root; the backend is reported missing
    CHECK(frame->GetStatusBar()->GetStatusText().Contains("not found"));
    CHECK(frame->GetCurrentPage()->GetFullStackBar()->GetStatus().Contains("The backend is not found at my-shop-backend."));
    CHECK(find<wxButton>(frame->GetCurrentPage(), "open-frontend")->IsEnabled());
    CHECK(!find<wxButton>(frame->GetCurrentPage(), "open-backend")->IsEnabled());
    frame->Close();
    wxTheApp->ProcessIdle();
    g_agent.state = core::AgentState::NotInstalled;
    CHECK(dialogs.AllUsed());
}

// Runs the action once the test agent is working, from the work's own loop. A
// timer, because events posted again and again would keep that loop from ending.
void whenWorking(std::function<void()> action)
{
    auto *timer = new wxTimer;
    timer->Bind(wxEVT_TIMER, [timer, action](wxTimerEvent &) {
        if (!IsWorkRunning() || !g_agent.waiting)
            return;
        timer->Stop();
        wxTheApp->CallAfter([timer] { delete timer; });
        action();
    });
    timer->Start(10);
}

void testStopping(const fs::path &dir)
{
    const fs::path root = dir / "stopping";
    fs::create_directories(root);

    DialogAnswers dialogs;
    g_agent.state = core::AgentState::Ready;
    g_agent.requests.clear();
    auto *frame = newFrame(dir / "stopping-session.txt");
    frame->Show();
    frame->OpenFolders({root});
    frame->GetAgentBar()->SelectAgent(0);
    frame->ShowLog(true);
    auto *page = frame->GetPage(0);
    auto *stop = frame->GetLogPanel()->GetStopButton();
    const auto loggedStopped = [] {
        for (const core::LogEntry &entry : g_log.entries()) {
            if (entry.kind == core::LogKind::Info && entry.text == "Stopped.")
                return true;
        }
        return false;
    };
    CHECK(!stop->IsEnabled() && !IsWorkRunning());
    page->GetEditor()->GetTextCtrl()->SetValue("Build a shop");
    g_log.clear();

    // While the agent works, only the log is usable, and its Stop ends the work.
    g_agent.waitForStop = true;
    bool checked = false;
    whenWorking([&] {
        checked = true;
        CHECK(stop->IsEnabled() && frame->IsEnabled() && frame->GetLogPanel()->IsEnabled());
        CHECK(!frame->GetCurrentPage()->IsEnabled() && !frame->GetAgentBar()->IsEnabled());
        CHECK(!frame->GetMenuBar()->IsEnabled(wxID_OPEN));
        CHECK(dynamic_cast<wxDialog *>(wxWindow::FindWindowByName(kWorkDialogName)) != nullptr);
        click(stop);
        CHECK(!stop->IsEnabled());
    });
    dialogs.Expect(wxID_OK); // start
    page->Generate();
    CHECK(checked && !g_agent.waiting);
    CHECK(!IsWorkRunning() && !stop->IsEnabled());
    CHECK(frame->GetCurrentPage()->IsEnabled() && frame->GetAgentBar()->IsEnabled());
    CHECK(frame->GetMenuBar()->IsEnabled(wxID_OPEN));
    CHECK(loggedStopped());
    CHECK(core::BenchmarkFile(page->GetProject()).table({0, 0, 1}).benchmarks.empty());

    // Closing the app while the agent works asks first, then stops it and closes.
    wxWeakRef<MainFrame> alive(frame);
    whenWorking([&] {
        frame->Close();
        CHECK(IsWorkRunning()); // kept working
        whenWorking([&] { frame->Close(); });
    });
    dialogs.Expect(wxID_OK);  // start
    dialogs.Expect(wxID_NO);  // keep working
    dialogs.Expect(wxID_YES); // stop and close
    dialogs.Expect(wxID_NO);  // the instructions were never saved
    page->Generate();
    CHECK(!IsWorkRunning());
    for (int i = 0; i < 5 && alive; ++i) {
        wxTheApp->ProcessPendingEvents();
        wxTheApp->ProcessIdle();
    }
    CHECK(!alive);
    CHECK(dialogs.AllUsed());
    g_agent.waitForStop = false;
    g_agent.state = core::AgentState::NotInstalled;
}

void testUsage(const fs::path &dir)
{
    using namespace std::chrono;
    DialogAnswers dialogs;
    g_agent.state = core::AgentState::Ready;
    g_other.state = core::AgentState::Ready;
    g_agent.usageList = {{"5-hour session", 0.07, system_clock::now() + hours(30)}, {"Weekly", 0.8, {}}};
    g_other.usageList = {{"Other weekly", 0.95, {}}};
    auto *frame = newFrame(dir / "usage-session.txt");
    frame->Show();
    frame->ShowLog(true);
    frame->GetAgentBar()->SelectAgent(0);
    auto *usage = frame->GetLogPanel()->GetUsagePanel();
    using Level = UsagePanel::Level;
    const auto checked = [&](int before) {
        return waitFor([&] { return g_agent.usageCalls + g_other.usageCalls > before && !usage->IsChecking(); });
    };

    // Two bars, each with the share used and when it resets, coloured by how
    // close it is to the limit.
    CHECK(waitFor([&] { return usage->GetText(0).StartsWith("5-hour session"); }));
    CHECK(usage->GetText(0).Contains("7% used") && usage->GetText(0).Contains("resets "));
    CHECK(usage->GetValue(0) == 0.07 && usage->GetLevel(0) == Level::Normal);
    CHECK(usage->GetText(1) == wxString::FromUTF8("Weekly \xC2\xB7 80% used"));
    CHECK(usage->GetLevel(1) == Level::Warning);
    CHECK(find<wxStaticText>(usage, "usage-label-0")->GetToolTipText().Contains("Weekly: 80% used"));
    for (const core::LogEntry &entry : g_log.entries())
        CHECK(entry.text.find("%") == std::string::npos); // checking is not logged

    // The refresh button checks again.
    int calls = g_agent.usageCalls;
    g_agent.usageList = {{"Weekly", 0.9, {}}};
    click(usage->GetRefreshButton());
    CHECK(checked(calls + g_other.usageCalls));
    CHECK(usage->GetText(0).StartsWith("Weekly") && usage->GetLevel(0) == Level::Critical);
    CHECK(usage->GetText(1) == "No other limit reported" && usage->GetLevel(1) == Level::None);

    // A problem is shown in place of the bars.
    calls = g_agent.usageCalls;
    g_agent.usageError = "no plan";
    click(usage->GetRefreshButton());
    CHECK(checked(calls + g_other.usageCalls));
    CHECK(usage->GetText(0) == "Usage not available: no plan" && usage->GetLevel(0) == Level::None);
    CHECK(find<wxStaticText>(usage, "usage-label-0")->GetToolTipText() == "no plan");
    g_agent.usageError.clear();

    // After the agent works, the usage is checked again.
    calls = g_agent.usageCalls;
    RunWithProgress(frame, "Work", "Working", [](std::stop_token) {});
    CHECK(checked(calls + g_other.usageCalls));
    CHECK(usage->GetText(0).StartsWith("Weekly"));

    // Another agent shows its own usage, and none until it is ready.
    calls = g_agent.usageCalls;
    frame->GetAgentBar()->SelectAgent(1);
    CHECK(waitFor([&] { return usage->GetText(0).StartsWith("Other weekly"); }));
    CHECK(usage->GetLevel(0) == Level::Critical && g_agent.usageCalls == calls);
    dialogs.Expect(wxID_YES);
    CHECK(frame->GetAgentBar()->SignOut());
    CHECK(usage->GetText(0) == "Usage shows when Other Agent is ready" && usage->GetLevel(0) == Level::None);
    calls = g_other.usageCalls;
    click(usage->GetRefreshButton());
    wxTheApp->ProcessPendingEvents();
    CHECK(g_other.usageCalls == calls && !usage->IsChecking());

    // While the log is hidden, nothing is checked; it is when the log opens.
    frame->GetAgentBar()->SelectAgent(0);
    CHECK(waitFor([&] { return !usage->IsChecking() && usage->GetText(0).StartsWith("Weekly"); }));
    frame->ShowLog(false);
    calls = g_agent.usageCalls;
    RunWithProgress(frame, "Work", "Working", [](std::stop_token) {});
    wxTheApp->ProcessPendingEvents();
    CHECK(g_agent.usageCalls == calls);
    frame->ShowLog(true);
    CHECK(checked(calls + g_other.usageCalls));

    frame->Close();
    wxTheApp->ProcessIdle();
    CHECK(dialogs.AllUsed());
    g_agent.state = core::AgentState::NotInstalled;
    g_other.state = core::AgentState::NotInstalled;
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

    g_agent.setLog(&g_log);
    g_other.setLog(&g_log);
    const fs::path dir = fs::temp_directory_path() / ("dashboard-ui-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    testTabsAndSession(dir);
    testInstructions(dir);
    testBenchmarks(dir);
    testMetrics(dir);
    testDeleteAll(dir);
    testGenerating(dir);
    testChoosingAgents(dir);
    testModelsAndLog(dir);
    testPlans(dir);
    testPlansPanel(dir);
    testVersionControl(dir);
    testImplementPlan(dir);
    testEvaluatePlan(dir);
    testFullStack(dir);
    testPlanBenchmarkChoices(dir);
    testFrontend(dir);
    testBackend(dir);
    testStopping(dir);
    testUsage(dir);
    removeTree(dir);
    std::cout << (g_failures ? "FAILED\n" : "All UI tests passed\n");
    return g_failures ? 1 : 0;
}
