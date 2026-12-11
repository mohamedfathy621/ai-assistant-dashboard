# AI Assistant Dashboard

A Windows desktop app for giving instructions to AI agents across several projects.
The roadmap is in [archticure.md](archticure.md).

## Features

- Open several project folders at once, each in its own tab.
- Browse each project's files.
- Type instructions for each version, or load them from a `.txt` or `.md` file.
- Keep a benchmark table for each version, checked in order: done, reviewed, merged.
- Mark a version as done when every check is made, then start the next one.
- Reopen the last folders on startup.
- Optionally, let an AI agent suggest benchmarks from the instructions.

Everything is saved inside the project, where agents can read it too:

    <project>/.ai-dashboard/instructions/V-0.0.1.md   when you press Save
    <project>/.ai-dashboard/benchmarks.json           after every change

```json
{
  "currentVersion": "V-0.0.1",
  "versions": {
    "V-0.0.1": {
      "done": false,
      "benchmarks": [
        {
          "title": "Login works",
          "metric": "All login tests pass",
          "done": true,
          "reviewed": false,
          "merged": false
        }
      ]
    }
  }
}
```

The list of open folders is kept in `%APPDATA%\AI Assistant Dashboard\session.txt`, and
the chosen agent in `agent.txt` next to it.

## Agents

The app works without an agent. Claude Code and Google Antigravity are supported. Choose
one in the **Agent** list at the top right; only that one is checked and used, and the
choice is remembered. The app can run the chosen agent's official installer and open its
sign-in, but only if you choose to. When an agent is ready, **Sign Out...** signs it out
on this computer.

Press **Generate...** to get suggestions. The agent may ask questions first. You then
choose which suggestions to add, or describe what to change. Nothing is saved until you
accept.

The agent receives the version's instructions, its existing benchmarks, and your answers
and feedback. It can only read project files if you allow it, and it can never run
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
