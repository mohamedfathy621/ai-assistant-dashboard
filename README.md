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

The list of open folders is kept in `%APPDATA%\AI Assistant Dashboard\session.txt`.

## Agents

The app works without an agent. Claude Code is supported for now. The app can run its
official installer and open its sign-in, but only if you choose to.

Press **Generate...** to get suggestions. The agent may ask questions first. You then
choose which suggestions to add, or describe what to change. Nothing is saved until you
accept.

The agent receives the version's instructions, its existing benchmarks, and your answers
and feedback. It can only read project files if you allow it, and it can never change
files or run commands.

Claude Code is a separate program with its own terms. You sign in to it yourself with
your own account. This app does not include it, and does not see or store login details.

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
- `tests`: tests for both, using a fake agent that needs no account
- `third_party/nlohmann`: JSON for Modern C++ 3.12.0 (MIT licence)
