# AI Assistant Dashboard

A Windows desktop app that has AI coding agents build software in small, checked
steps. Each project has versions. A version has instructions, and benchmarks with success
metrics. An agent plans the work, writes tests for the metrics and implements it, one
benchmark at a time, with a git commit for each. You review every step and mark the
version done.

The process lives in the app and in plain files in each project, not in any one agent:
Claude Code and Google Antigravity are supported today, and more can be added. Full
stack projects get a linked frontend and backend, with the backend's database schema and
API documents kept for each version.

![The main window, with a backend's version, its instructions and benchmarks](docs/images/main-window.png)

The roadmap is in [ROADMAP.md](ROADMAP.md).

## Download

Windows 10 or 11, 64-bit. Download the zip from
[Releases](https://github.com/mohamedfathy621/ai-assistant-dashboard/releases), unzip it
and run `AiAssistantDashboard.exe`. It is one program with nothing to install.

To use an agent, you also need:

- [Git](https://git-scm.com), for committing each step.
- [Claude Code](https://claude.com/claude-code) or Google Antigravity, signed in with
  your own account. The app can run their official installers for you.

## Features

- Open several project folders at once, each in its own tab.
- Browse each project's files.
- Type instructions for each version, or load them from a `.txt` or `.md` file.
- Keep a benchmark table for each version, checked in order: done, reviewed, merged.
- Give each benchmark success metrics, listed under it, which can each be marked met.
- Mark a version as done when every check is made, then start the next one.
- Reopen the last folders on startup.
- Optionally, let an AI agent suggest benchmarks from the instructions, write plans of
  action for meeting them, suggest benchmarks from a plan, write tests that check the
  metrics, and implement a plan.
- Optionally, commit each benchmark the agent implements with git, and tag each version
  that is done.
- Start a full stack project: a folder with a frontend and a backend, each with its own
  `AGENTS.md` and git repository, that open together in tabs.
- Start its frontend from a template repository, and let the agent build the frontend for
  each version of the backend that is done.
- Keep the backend's database schema and OpenAPI document for each version, and save ERD
  and architecture diagrams as Mermaid or PNG.

Everything is saved inside the project, where agents can read it too:

    <project>/.ai-dashboard/instructions/V-0.0.1.md   when you press Save
    <project>/.ai-dashboard/benchmarks.json           after every change
    <project>/.ai-dashboard/plans/V-0.0.1/<id>.md     a saved plan's text
    <project>/.ai-dashboard/plans/V-0.0.1/<id>.json   its title and the benchmarks it is for
    <project>/.ai-dashboard/project.json              whether to commit with git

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

The arrow buttons move the selected benchmark up or down. **Delete All** deletes every
benchmark of the version, after asking; the version's plans are kept, and show those
benchmarks as missing.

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
- **Generate Benchmarks...** asks the agent for a new list of benchmarks for the plan's
  work. You choose which to keep, as with **Generate...**, and they replace the plan's
  benchmarks: the review lists those that will be deleted, and warns when their Met or
  Done checks would be lost. A benchmark that another plan uses too stays as it is, still
  linked to that plan, and only stops being this plan's. Other benchmarks are not
  touched. If some of the plan's benchmarks are missing from the table, the app first asks
  whether to put them back as the plan saved them, without an agent and not met, or to
  generate a new list.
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
- **Evaluate...** lets the agent read the project and judge, for each metric of the
  plan's benchmarks, whether the project meets it as it is now, and why. It cannot change
  files or run commands. You see its verdicts next to the **Met** boxes, with the reason
  for each; those that differ are ticked, and only the ones you keep are applied when
  you press **Apply**. As with tests, only **Met** changes, and a version that is done is
  not evaluated.
- **Implement...** lets the agent carry out the plan; see below. It is off when every
  benchmark of the plan is already met, and the status then says "all met".
- **Delete** deletes the plan, after asking; its benchmarks and test files are kept.

Only run tests you have read: the commands run with your own permissions, like any
command you type.

## Implementing a plan

**Implement...** in the Plans panel lets the agent do the plan's work: it changes the
project's files and runs commands, such as builds and tests. Before it starts:

1. If the plan has tests, you can run them first, to find benchmarks that are already
   met. Those are left out, and the agent is told to keep them working.
2. With version control on, changes that are not committed yet are listed. Commit or
   undo them and press **Check Again**, so that each commit the app makes holds only the
   agent's work, or continue without commits.
3. A last question shows which benchmarks the agent will work on, in order, and what it
   is allowed to do.

The agent then works on one benchmark at a time, in one conversation, and the Agent Log
shows what it does. After each benchmark the app:

- puts back its own files in `.ai-dashboard` if the agent changed them;
- runs the plan's tests for that benchmark, if there are any;
- marks the benchmark's metrics: by the tests where there are any, and otherwise as the
  agent reports, with how it checked them;
- with version control on, commits the work as "Implement <benchmark>" once every metric
  is met.

The work stops at a benchmark that is not finished, so that later work is not built on it,
and its changes are left for you to review, uncommitted. Each benchmark may take up to 30
minutes, and **Stop** ends the work at any time. At the end, a summary says what became of
each benchmark. The plan is fully implemented when every metric of its benchmarks is met.
**Done** is never marked by the app: review the work and mark it yourself.

Commands the agent runs have your own permissions, and are not kept inside the project.
Only implement plans in projects you trust, and check the agent's work before you push it.
Both agents are refused `git push`. Claude Code is also refused `git commit`; Antigravity
is told not to commit but cannot be refused, so the summary says if it made commits of its
own.

## Full stack projects

**File > New Full Stack Project...** (Ctrl+Shift+N) asks for a title and a location, and
shows the folders it will make before making them. It always makes a new folder, and
refuses one that is already there. For "My Shop":

    My Shop/                      the root, with a tab of its own for work on both parts
    My Shop/my-shop-frontend/     the frontend: its own project and git repository
    My Shop/my-shop-backend/      the backend: its own project and git repository

Each part gets an `AGENTS.md`, which says where the other part is and how agents should
work: changes to the frontend change only the frontend's files, and the same for the
backend. Its **Summary** section says what the other part needs to know: the backend's API
and data models, or the frontend's requests. Each part's `.ai-dashboard/project.json`
records which part it is, and the root's records both.

The app tells the parts apart by their own `project.json` alone, so a part is recognized
however it is opened, even if the other part or the root was moved. Each tab shows the
type, such as "my-shop-frontend · Frontend", and the bar says when another part cannot be
found.

Opening the root opens a tab for the root and one for each part. A bar at the top of these
tabs opens the other parts, and on a part shows how old its summary is and, with git, how
many commits were made since. **Update Summary...** lets you write the summary yourself,
or press **Draft with...** to let the agent read this part's files, but not the other
part's, and write it; nothing is saved until you press **Save**. After the agent
implements a plan in a part, the app offers to draft its summary again.

Whatever an agent does in a part or in the root, it receives both parts' `AGENTS.md`,
marked as this part or the other one, instead of reading the other part's files. The
agent log lists the files it received.

### The frontend

A frontend's tab has an amber dot, and its bar an amber **FRONTEND** tag, so it is easy to
tell apart. These options are only for frontends of full stack projects made by the app.

**Use Template...** starts the frontend from a template repository: a URL that git can
clone, or a local folder. The template can also be given in **New Full Stack Project...**,
and is then used as soon as the folders are made. The app:

1. asks first, and lists the frontend's own files and commits that will be deleted;
2. clones the template and copies its files in, without its history, its `.ai-dashboard`
   or its `AGENTS.md`, and starts a new git repository; if the clone fails, nothing is
   changed;
3. lets the agent read the template and describe it, with its components, under
   **Template** in the frontend's `AGENTS.md`, which also tells agents to build on the
   template's components first;
4. commits everything as "Initiate frontend repo from <template>".

**Build from Backend...** builds the frontend for the backend's versions, one at a time,
without stopping to ask. It lists the backend's versions; only those marked done in the
backend can be built, and those already built are left out. For each version, the
frontend gets the same version number, and the agent writes its benchmarks from the
backend's benchmarks and summary, writes a plan and implements it, as with
**Implement...**. With version control on, each benchmark is committed, and then the
version as "Build the frontend for the backend's V-x". The build stops at the first
version that is not finished, and a summary says what became of each. The bar shows the
template and which versions were built.

### The backend

A backend's tab has a sky blue dot, and its bar a **BACKEND** tag. The bar says in which
version the schema and the API docs were last updated. As with the frontend, these
options are only for backends of full stack projects made by the app.

Agents keep two files at the backend's root up to date, and AGENTS.md tells them to:

    db-schema.json    the database schema: tables, columns, types, keys and references
    openapi.json      the API's OpenAPI 3.1 document, once it is started

After every update, the app saves the file as the version's snapshot, in
`.ai-dashboard/schema/V-x.json` and `.ai-dashboard/openapi/V-x.json`. An update is a
benchmark that an agent implements, after which the snapshot goes into the benchmark's
commit, or a change made in the windows below. A version keeps its snapshots once it is
marked done, and the next version starts its own. A file that cannot be read is not saved
as a snapshot, and the agent log says why.

- **Schema...** shows any version's schema, table by table, and what changed since the
  version before. **Update Schema** lets the agent read the backend's models and
  migrations and say what it found. Nothing is saved until you accept, and then
  `db-schema.json` and the snapshot are committed, without your other changes.
- **API Docs...** does the same for the OpenAPI document, with each version's endpoints.
  **Initialize OpenAPI** lets the agent write it from the code. Once it is saved, agents
  are told to keep it up to date, and **Build from Backend...** gives the frontend's agent
  the backend's OpenAPI document of the version it builds.
- **Diagrams...** is on every bar of a full stack project. It saves the ERD of any
  version's schema, which the app makes without an agent, or the architecture of the
  whole project. For the architecture, the agent reads both parts and describes their
  components and how they connect. The description is kept in the root's
  `.ai-dashboard/architecture.json`, so the diagram can be saved again without the agent.
  Either diagram is saved as a Markdown file with a Mermaid diagram, which GitHub and VS
  Code show, or as a PNG image that the app draws itself. Both are shown before you save.

<p>
  <img src="docs/images/schema.png" alt="The schema of a version, and what changed since the one before" width="49%">
  <img src="docs/images/api-docs.png" alt="The endpoints of a version's OpenAPI document" width="49%">
</p>

An ERD and an architecture diagram, as the app saves them:

![An ERD with four tables](docs/images/erd.png)

![An architecture diagram: browser, storefront, API, database and an email service](docs/images/architecture.png)

## Version control

**Commit with git**, next to the version list, turns version control on for the project;
the choice is saved in the project. It needs [git](https://git-scm.com) to be installed,
and offers to run `git init` if the folder is not a repository yet. Git also needs your
name and email (`git config --global user.name` and `user.email`) before it can commit.

With it on, each benchmark the agent implements is committed, and marking a version done
tags the latest commit with the version, such as `V-1.0.6`. A tag that is already on
another commit is never moved, and the app tells you how to move it yourself. The app
never pushes and never rewrites history. Everything in the project folder is committed, so
keep a `.gitignore` for files such as build output.

The agent receives the version's instructions, its benchmarks, any plan it is asked to
change or use, and your answers and feedback. Except when it implements a plan, it can
only read project files if you allow it, and it can never run commands or write files
itself. Agents always work with your own plan: API keys set in the environment
(`ANTHROPIC_API_KEY`, `GEMINI_API_KEY` and similar) are hidden from them.

Apart from implementing, the two agents protect your files in different ways:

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

## How it is built

The app is built version by version from [ROADMAP.md](ROADMAP.md), with Claude Code
writing the code. Each version's requirements, benchmarks and steps are agreed before
any code is written, each step is committed once its tests pass, and each version ends
with a report against its benchmarks: the same process the app gives other projects.

## Code

- `src/core`: project data and file handling, with no dependency on the UI
- `src/ui`: windows and controls
- `tests`: tests for both, using fake agents that need no account
- `third_party/nlohmann`: JSON for Modern C++ 3.12.0 (MIT licence)
- `docs/images`: the screenshots in this file

## License

[MIT](LICENSE)
