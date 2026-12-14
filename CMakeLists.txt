cmake_minimum_required(VERSION 3.21)
project(AiAssistantDashboard VERSION 1.3.0 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
# One self-contained .exe: no compiler DLLs to ship.
add_link_options(-static)

# Project data and file handling. Must not depend on the UI library.
add_library(dashboard_core STATIC
    src/core/AgentLog.cpp
    src/core/Antigravity.cpp
    src/core/BackendDocs.cpp
    src/core/BenchmarkGenerator.cpp
    src/core/Benchmarks.cpp
    src/core/ClaudeCode.cpp
    src/core/CommandLineAgent.cpp
    src/core/Diagrams.cpp
    src/core/Evaluator.cpp
    src/core/Frontend.cpp
    src/core/FrontendBuild.cpp
    src/core/FullStack.cpp
    src/core/Git.cpp
    src/core/Implementer.cpp
    src/core/OpenApi.cpp
    src/core/PlanGenerator.cpp
    src/core/Plans.cpp
    src/core/TestRunner.cpp
    src/core/TestWriter.cpp
    src/core/Process.cpp
    src/core/Project.cpp
    src/core/Schema.cpp
    src/core/Session.cpp
    src/core/Settings.cpp
    src/core/SummaryWriter.cpp
    src/core/TextFile.cpp)
target_include_directories(dashboard_core PUBLIC src)
target_include_directories(dashboard_core SYSTEM PRIVATE third_party)
target_compile_definitions(dashboard_core PUBLIC UNICODE _UNICODE NOMINMAX)

find_package(wxWidgets CONFIG REQUIRED COMPONENTS aui core base)

add_library(dashboard_ui STATIC
    src/ui/AgentBar.cpp
    src/ui/AgentSteps.cpp
    src/ui/BackendViews.cpp
    src/ui/BenchmarkPanel.cpp
    src/ui/DiagramImage.cpp
    src/ui/Evaluate.cpp
    src/ui/FolderTree.cpp
    src/ui/FrontendActions.cpp
    src/ui/FullStackBar.cpp
    src/ui/GenerateBenchmarks.cpp
    src/ui/GeneratePlan.cpp
    src/ui/InstructionsEditor.cpp
    src/ui/LogPanel.cpp
    src/ui/NewFullStack.cpp
    src/ui/PlanDetails.cpp
    src/ui/PlansPanel.cpp
    src/ui/UsagePanel.cpp
    src/ui/WriteTests.cpp
    src/ui/MainFrame.cpp
    src/ui/ProjectPage.cpp
    src/ui/WorkDialog.cpp)
target_link_libraries(dashboard_ui PUBLIC dashboard_core wx::aui wx::core wx::base)

# WIN32 = a windowed app, with no console behind it.
add_executable(AiAssistantDashboard WIN32 src/main.cpp src/app.rc)
target_link_libraries(AiAssistantDashboard PRIVATE dashboard_ui)
target_link_options(AiAssistantDashboard PRIVATE $<$<CONFIG:Release>:-s>)

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE dashboard_core)
add_test(NAME core COMMAND core_tests)

# Stand in for the real agents, so the tests need no account or installation.
add_executable(fake_claude tests/fake_claude.cpp)
target_link_options(fake_claude PRIVATE -municode)
set_target_properties(fake_claude PROPERTIES OUTPUT_NAME claude RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/fake)

add_executable(fake_agy tests/fake_agy.cpp)
target_include_directories(fake_agy SYSTEM PRIVATE third_party)
target_link_options(fake_agy PRIVATE -municode)
set_target_properties(fake_agy PROPERTIES OUTPUT_NAME agy RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/fake)

add_executable(agent_tests tests/agent_tests.cpp)
target_link_libraries(agent_tests PRIVATE dashboard_core)
target_link_options(agent_tests PRIVATE -municode)
add_dependencies(agent_tests fake_claude fake_agy)
add_test(NAME agent COMMAND agent_tests)
set_tests_properties(agent PROPERTIES TIMEOUT 120)

add_executable(ui_tests tests/ui_tests.cpp src/app.rc)
target_link_libraries(ui_tests PRIVATE dashboard_ui)
add_test(NAME ui COMMAND ui_tests)
set_tests_properties(ui PROPERTIES TIMEOUT 60)
