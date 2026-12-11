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
- Optionally, let an AI agent suggest benchmarks from the instructions, and write a plan
  of action for meeting them.

Everything is saved inside the project, where agents can read it too:

    <project>/.ai-dashboard/instructions/V-0.0.1.md   when you press Save
    <project>/.ai-dashboard/benchmarks.json           after every change
    <project>/.ai-dashboard/plans/V-0.0.1.md          when you save a plan

```json
{
  "currentVersion": "V-0.0.1",
  "versions": {
    "V-0.0.1": {
      "done": false,
      "benchmarks": [
        {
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
the version's benchmarks and their metrics. Again the agent may ask questions first. You
can edit the plan, ask for changes, and **Save** it as Markdown in the project; replacing
a saved plan asks first. **Open Plan** shows the saved plan, to edit it or ask for
changes again. A version that is done gets no new plan.

The agent receives the version's instructions, its benchmarks, any plan it is asked to
change, and your answers and feedback. It can only read project files if you allow it, and it can never run
commands. Agents always work with your own plan: API keys set in the environment
(`ANTHROPIC_API_KEY`, `GEMINI_API_KEY` and similar) are hidden from them.

The two agents protect your files in different ways:

- Claude Code is started so that it cannot change files at all.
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
