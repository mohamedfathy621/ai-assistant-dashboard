# AI Assistant Dashboard

A Windows desktop app for giving instructions to AI agents across several projects.
The roadmap is in [archticure.md](archticure.md).

## Features

- Open several project folders at once, each in its own tab.
- Browse each project's files.
- Type instructions for each version, or load them from a `.txt` or `.md` file.
- Keep a benchmark table for each version, checked in order: done, reviewed, merged.
- Give each benchmark success metrics, listed under it, which can each be marked met.
- Mark a version as done when every check is made, then start the next one.
- Reopen the last folders on startup.
- Optionally, let an AI agent suggest benchmarks from the instructions, write plans of
  action for meeting them, suggest benchmarks from a plan, and write tests that check
  the metrics.

Everything is saved inside the project, where agents can read it too:

    <project>/.ai-dashboard/instructions/V-0.0.1.md   when you press Save
    <project>/.ai-dashboard/benchmarks.json           after every change
    <project>/.ai-dashboard/plans/V-0.0.1/<id>.md     a saved plan's text
    <project>/.ai-dashboard/plans/V-0.0.1/<id>.json   its title and the benchmarks it is for

```json
{
  "currentVersion": "V-0.0.1",
  "versions": {
    "V-0.0.1": {
      "done": false,
      "benchmarks": [
        {
          "id": "b-3f9a1c7e",
          "title": "Login works",
          "metrics": [
            { "text": "All login tests pass", "met": true },
            { "text": "A wrong password shows an error", "met": true }
          ],
          "done": true,
          "reviewed": false,
          "merged": false
        }
      ]
    }
  }
}
```

Each benchmark row expands to show its success metrics, each with a **Met** box, and can
be collapsed again. A benchmark can only be marked done once all its metrics are met, and
a metric that is no longer met clears its checks. In **Add...** and **Edit...**, the
metrics are a table: **Add** adds a row to type in, and rows can be removed or
moved up and down. A metric keeps its **Met** state unless its text is changed, and empty
rows are left out. Files from earlier versions, which had one `metric` per benchmark, are
read with that metric not yet met.

Each benchmark has an `id` that stays the same when it is edited, so plans can tell which
benchmarks they were written for. Benchmarks from earlier versions are given ids the first
time the file is read.

The list of open folders is kept in `%APPDATA%\AI Assistant Dashboard\session.txt`, and
the chosen agent, each agent's model and whether the agent log is shown in
`settings.json` next to it.

## Agents

The app works without an agent. Claude Code and Google Antigravity are supported. Choose
one in the **Agent** list at the top right; only that one is checked and used, and the
choice is remembered. The app can run the chosen agent's official installer and open its
sign-in, but only if you choose to. When an agent is ready, **Sign Out...** signs it out
on this computer.

The **Model** list next to it chooses the model the agent uses; each agent keeps its own
choice. **Default** leaves it to the agent's own setting. Once you are signed in, the list
shows the models your plan offers, by name and full model id, as the agent reports them.
For Claude Code this needs version 2.1.197 or later to show the full ids.

**Agent Log** in the toolbar (or View > Agent Log, Ctrl+Shift+L) shows a panel on the
left with what the agent does while it works: when it starts and with which model, each
file it reads, what it says, and how it finished. **Show raw output** shows the agent
program's output exactly as it printed it instead. The log is only for reading: you
cannot send anything to the agent from it. It starts empty each time the app opens.

While the agent works, the rest of the window is disabled but the log stays usable, and
its **Stop** button (like the one in the progress window) ends what the agent is doing;
the log then says "Stopped." Closing the app while the agent works asks first.

Above the log, two bars show how much of the chosen agent's plan is used, with when each
limit resets: for Claude Code its 5-hour session and weekly limits, for Antigravity the
limits it reports (if there is only one, the second bar says so). A bar turns amber from
75% and red from 90%. Usage is checked when the log opens, when you choose another agent,
after the agent works, every 5 minutes while the log is shown, and with the refresh
button next to the bars. Checking uses none of the plan: Claude Code answers `/usage`
itself without saving a conversation, and Antigravity runs `agy usage`. If usage cannot
be read, the bars say so; hold the mouse over them for the reason.

Press **Generate...** to get suggestions. The agent may ask questions first. You then
choose which suggestions to add, or describe what to change. Nothing is saved until you
accept.

Press **Generate Plan...** for a plan of action: the steps an agent will follow to meet
the version's benchmarks and their metrics. First choose which benchmarks the plan is
for; all of them are chosen to start with. Again the agent may ask questions first. You
can edit the plan and its title, ask for changes, and **Save** it in the project. A
version can have any number of plans. A version that is done gets no new plan. A plan
saved by an earlier version of the app, one per version, is kept as a plan titled by its
first heading.

## Plans

**Plans** in the toolbar (or View > Plans, Ctrl+Shift+P) shows a panel next to the
project with the open project's saved plans: their title, version, which benchmarks they
are for and their status. With a plan selected:

- **Open...** shows its text, to edit it or ask the agent for changes.
- **Details...** lists the benchmarks it is for, with their metrics and whether they are
  met. Without asking an agent, it compares them with the benchmark table as it is now:
  a benchmark that was edited since shows what changed, one that was deleted is marked
  missing, and one added to the version since (for a plan made for all benchmarks) is
  marked new. **Accept Changes** makes the plan follow the table as it is now; the plan's
  text is not changed. The status column says the same in short, such as "Up to date" or
  "1 benchmark edited, 1 missing".
- **Generate Benchmarks...** asks the agent for benchmarks that the plan's work needs and
  the table does not have yet. You choose which to add, as with **Generate...**, and the
  ones added are linked to the plan. If the existing benchmarks already cover the plan,
  it says so.
- **Write Tests...** asks the agent for test files that check the plan's metrics, each
  with the command that runs it. You review every file, its content and command (which
  you can edit) and the metrics it checks, and can ask for changes. The app, not the
  agent, writes the files you accept. It never replaces a file that already exists: such
  files are shown and cannot be chosen.
- **Run Tests** runs the plan's test commands in the project folder, after showing you
  every command and asking first, and shows what each printed in the agent log. A metric
  is marked met when every test that checks it passes, and not met when one fails. Tests
  only change **Met**: marking a benchmark done is still up to you, and a version that is
  done is not changed. Each test may run for up to 10 minutes, and **Stop** ends it.
- **Delete** deletes the plan, after asking; its benchmarks and test files are kept.

Only run tests you have read: the commands run with your own permissions, like any
command you type.

The agent receives the version's instructions, its benchmarks, any plan it is asked to
change or use, and your answers and feedback. It can only read project files if you allow
it, and it can never run commands or write files itself. Agents always work with your own plan: API keys set in the environment
(`ANTHROPIC_API_KEY`, `GEMINI_API_KEY` and similar) are hidden from them.

The two agents protect your files in different ways:

- Claude Code is started so that it cannot change files at all. When you allow reading,
  it may only use its tools for reading and searching files, and only in the project.
- Antigravity has no such option. Without permission to read, it runs in an empty folder
  and is refused even reading. With permission, it works in the project folder: it is told
  not to edit or create files, and any change it tries is refused. Antigravity hooks that
  the project itself sets up in `.agents/hooks.json` do run, so only allow reading for
  projects you trust.

Antigravity needs version 1.5.28 or newer, for signing in and out from the app. With an
older version, the app offers to update it.

Both agents are separate programs with their own terms. You sign in to them yourself
with your own account. This app does not include them, and does not see or store login
details.

To add another provider, implement `core::Agent` (`src/core/Agent.h`) and choose it in
`src/main.cpp`.

## Build

Needs CMake, Ninja, MinGW 15.1 and a static build of wxWidgets 3.3.4. Their locations
are set in `CMakePresets.json`; change them there if yours are different.

    cmake --preset release
    cmake --build --preset release
    ctest --preset release

The app is built as `build/release/AiAssistantDashboard.exe`.

## Code

- `src/core`: project data and file handling, with no dependency on the UI
- `src/ui`: windows and controls
- `tests`: tests for both, using fake agents that need no account
- `third_party/nlohmann`: JSON for Modern C++ 3.12.0 (MIT licence)
