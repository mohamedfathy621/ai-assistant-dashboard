V-0.0.1
1- should be as desktop app
2- should be able to open multiple folders at a time
2- should contain tabs for open folders
3- should be able to take text input or text files for instructions

V-0.0.2
4- should have a table containing benchmarks with three checks (done,reviewed,merged)
5- each table should corrospond to a batch or a version
6- when all bench marks are met the user should be able to tag a new batch or version

V-1.0.0
7- should not depend on a sepcific agent provider
A- the agent for now should be claud agent but works with a plan not a API key

    B- the app should have the option to read if claude code terminal cli is installed in the machine or not and if not should contain the option to install it and login to it

    C- the app for now should inject prompts and use the results of this prompts to acheive it's targets

    D- for the current version as a testing bench mark the app should have a way to generate bench marks using claude cli by injecting the instructions with a prompt

    E- if claude needs further details or instuctions the app should display an input dialouge with the questions for the user one question at a time

    Success metrics for this verison is
        1- detect if claude code cli is installed on device (only if there is no better option to achive the target)

        2- option to install claude code cli and login to it (only if there is no better option to achive the target)

        3- ability to auto generate bench marks from instructions

        4- ability to supplement claude with further instructions through pop up dialougs when claude is in need of further instructions

    P.S if you have a better option than injecting prompts in claude code cli please give me suggestions

V-1.0.1
1-for this version we will need to add options for using diffrenet agents and not just claude
2-for this version we will stick with google antigravity together with claude
3- the user should have the ablility to switch between claude or antigravity
4- antigravity should have the same interface and use flow as claude in the previous version nothing less nothing more

success metrics for this version is

1- can switch between google antigravity and claude code

2- can logout of google antigravity and can logout of claude code

3- same interface nothing more nothing less for google antigravity as claude in the last verison

4- can use only one of them for now

V-1.0.2

1- the user should be able to choose which model the agent should use for each of antigravity and claude code

2- there should be an option to show terminal logs or the output of the agents when they work and it should be in the left of the app screen and should be collabsable

3- for now the user is not able to send prompts directly to the agent in the log screen

V-1.0.3
1- the benchmarks are should have an option called generate plan that can generate a plan of action that the agent will use to implemenent the benchmarks

2- instead of sucess metrics be a column in the benchmarks table it should be a collabsable list that shows beneth every bench mark and the benchmark cannot be marked as done until each of success metrics is marked as done or met what ever you choose

3- the plan generated can be saved in the project folder as a markdown file

V-1.0.4
1- success metric addition should be in the shape of a table where you press add to add another one not a dialouge box where each line represents a metric

2- there should be an option for the user to stop the agent current task

3- there should be a display of the current plan usage shown in the agent log that is always displayed when agent log is shown and is two bars right above the agent log screen

V-1.0.5

1- plans should have a scope of operations , meaning you can generate plans for specific bench marks and the deafult should be all of them

2- plans should be related to a specific version meaning each version should have it's own plans

3- there should be a plan tab next to open folders and agent logs that shows the plans generated and saved for this project

4- there should be an option to view plan details where it shows related bench marks

5- there should be automatic detection if one of the plans related bench mark is missing or have been editied by version matching or id matching of each benchmark no agent needed

6- in the plan tab a user can choose a plan to generate benchmarks

7- for each plan there should be an option to write specific test files related to the said plan that can be written by the agent if they don't exist and if they can be run to update which bench marks are met and update the realted benchmarks in the benchmark section

v-1.0.6

1- the user should be able to choose a plan for the agent to implement

2- implementing a plan gives the agent permission to read the project files he needs and starts working on the said plan

3- before implementing a plan the agent should consider which bench marks are already met and implement the still needed bench marks , an optional test run to check which bench marks are met is prompted to the user before implementation , if all bench marks are met for a specific plan the plan cannot be implemented

4- the user can have the option to use version control using git for this project

5- if version control is enabled for a project each bench mark fully implemented by the agent should be commited by the agent

6- if version control is enabled marking a version as done tags the latest commit with this version

7- when implementing a plan the agent can run commands

8- a plan is fully implemented when the agent has met the success metrics of every bench mark in the plan

9- if version control is enabled the app asks the user to handle uncommitted changes before implementing anything

V-1.0.7

1- benchmark section should have a delete all button

2- plan panel should have agent evaluate which launches an agent to evalute what bench marks are met for this plan

V-1.1.0
1- there should be an option to start a full stack project , starting a full stack project will take a title for the project and will create two folders in the project folder one for back end and one for the front end

2- there should be a constant agents.md file created inside each of the front end and the back end folders when the project is created to specify to agents how to deal with this project and wehre the backend is located and where the front end is located to make working with both of them easier

3- full stack projects automatically init get repos inside each the front end and the back end

4- when opening a project folder it should automatically open a tab for each the front and the back end

V-1.1.1
1- front-end projects and back-end projects started by create new full stack project option should have a file or a tag that makes the app auto detects what type they are whether front end or back end-projects

2- when asked to generate bench marks for a plan the user should have the option to use the benchmarks linked to plan or make the agent generate new ones

3- when generating new benchmarks from a specific plan and accepting those bench marks and adding them the bench marks related to a plan should be replaced entierly by the new ones genrated by agent by only for this specifc plan

details:

- the type marker is the part's .ai-dashboard/project.json ("fullStackPart"); the type is shown on the tab and in the full stack bar, and is detected even if the other part or the root is missing
- generate benchmarks for plan A with x1, x2, x3:
  - none missing from the table: the agent's new list replaces x1, x2, x3 once accepted
  - some missing (such as x2): the user chooses to add the missing ones back as the plan saved them (no agent), or to generate a new list that replaces them all
- replacing removes only plan A's benchmarks; a benchmark also linked to another plan stays in the table unchanged, with that plan's link, and plan A is linked to the new ones instead
- before replacing, the app lists what will be removed and warns about benchmarks that are met or done; cancelling changes nothing
- a plan written for every benchmark of the version is replaced the same way: every benchmark of the version not linked to another plan, and it is linked to the new ones only

V-1.2.0
1- should contain specific front end options and displays

2- when a front end folder is open a front end tag should be displayed and should be colored in contrast with the app background to be easily noticable by the user

3- the user can use a front end template repo which the agent can clone and use

4- when the agent clones a front end template repo the agent should delete it's current commit tree and generate an entiery new commit tree with the first commit as initiated front end repo and generate an agents.md file if it does not exist that summarizes the repo and if it does exsist read the repo again and update it

5- there should be an option for front end projects to implement a complete front end project from the feautres in the back end

6- when using a cloned front end repo the agent should utilizes it's components first and build upon them not create entierly now components unless absloutly needed

7- when implementing a front end project from the backend feautres the front end implementation should try it's best to follow the versioning of the back end meaning if feautre x1 was implemented in the version x in the back end the screen or the ui for it in the front end should be implemented in version 1 and so on

details:

- only frontends of full stack projects made by the app get these options; plain projects come in a later version
- the frontend tab shows a FRONTEND badge in a colour that stands out in both themes, and a dot of that colour on its tab
- the frontend bar has Use Template... and Build from Backend..., and shows the template used and the backend versions built
- a template (git URL or local folder) can be given in New Full Stack Project or later in the frontend bar
- the app clones the template and drops its history; the agent then reads it and writes AGENTS.md (what the template is, how to run it, its components, merged with the template's own AGENTS.md if it has one); then the app makes the first commit "Initiate frontend repo from <template>"
- AGENTS.md of a frontend made from a template tells agents to use and extend the template's components first, and to create new ones only when none fits
- Build from Backend reads the backend's versions from its files; only versions marked done are built, each into the frontend version with the same number
- the build is one shot: for each version, oldest first, the agent writes the frontend benchmarks, a plan, and implements it, with no review in between; it stops only on a failure

V-1.3.0
10- should contain specific back end options and displayes

11- back end projects should have tags just like front end projects

12- the app should have an option to display the project data base schema

13- each version should have a saved snapshot for the last update it had on it's data base schema

14- the user should have the option to initialize openAPI docuemnation

15- from the point on openAPI documentation is started each verison should have a snapshot of it's own openAPI documentation saved from the last update it had

16- the app should have an option to generate ERD diagrams in different formats for now , mermaid.md files or png

17- the app should an option to generate an archticure diagram of the project in different formats for now , mermaid.md files or png

details:

- only backends of full stack projects made by the app get these options, as with the frontend in V-1.2.0
- the backend tab shows a BACKEND badge and a dot in a colour that stands out in both themes and differs from the frontend's amber
- the backend bar has Schema..., API Docs... and Diagrams..., and says in which version the schema and the API docs were last updated
- the schema is kept by agents in db-schema.json at the backend's root: tables, columns, types, keys and the references between tables. Update Schema lets the agent read the code and write it; agents that implement a plan update it whenever they change the schema
- after every update, the app saves the file as the current version's snapshot in .ai-dashboard/schema/V-x.json; a version marked done keeps its snapshot, and the next version starts its own
- the schema viewer shows any version's snapshot, and what changed since the version before
- Initialize OpenAPI lets the agent write openapi.json (OpenAPI 3.1) at the backend's root from the code; the app checks it, adds the rule to keep it up to date to AGENTS.md, and commits it. From then on it is kept and snapshotted per version like the schema, in .ai-dashboard/openapi/V-x.json
- the API docs viewer lists each version's endpoints and what changed since the version before; Build from Backend gives the frontend agent the backend's OpenAPI for the version it builds
- the ERD is made by the app from a schema snapshot, with no agent; the architecture diagram covers the whole full stack project and is available from the root and both parts: the agent describes its components and connections, and the app draws it
- diagrams are saved as Mermaid .md files or PNG images, drawn by the app itself, with a preview, where the user chooses

---

flow - will take instructions text or an instruction file and has two options
A- either generate bench marks by it self
B- the user can generate bench marks and success metrics for it

the agent should then start acting upon said instructions , the project folder should contain a json file specifing bench marks , patch or version number

there should be a way to share context of linked projects such as backend projects and front end projects without making the agent load one of them each time the agent works on either of them
