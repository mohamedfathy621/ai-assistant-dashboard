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
- `tests`: tests for both
- `third_party/nlohmann`: JSON for Modern C++ 3.12.0 (MIT licence)
