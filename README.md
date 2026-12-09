# AI Assistant Dashboard

A Windows desktop app for giving instructions to AI agents across several projects.
The roadmap is in [archticure.md](archticure.md).

## V-0.0.1

- Open several project folders at once, each in its own tab.
- Browse each project's files.
- Type instructions, or load them from a `.txt` or `.md` file.
- Keep separate instructions for every version.
- Reopen the last folders on startup.

Instructions are saved inside each project, only when you press Save:

    <project>/.ai-dashboard/instructions/V-0.0.1.md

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
