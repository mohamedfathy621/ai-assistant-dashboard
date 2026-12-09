cmake_minimum_required(VERSION 3.21)
project(AiAssistantDashboard VERSION 0.0.2 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
# One self-contained .exe: no compiler DLLs to ship.
add_link_options(-static)

# Project data and file handling. Must not depend on the UI library.
add_library(dashboard_core STATIC
    src/core/Benchmarks.cpp
    src/core/Project.cpp
    src/core/Session.cpp
    src/core/TextFile.cpp)
target_include_directories(dashboard_core PUBLIC src)
target_include_directories(dashboard_core SYSTEM PRIVATE third_party)
target_compile_definitions(dashboard_core PUBLIC UNICODE _UNICODE NOMINMAX)

find_package(wxWidgets CONFIG REQUIRED COMPONENTS aui core base)

add_library(dashboard_ui STATIC
    src/ui/BenchmarkPanel.cpp
    src/ui/FolderTree.cpp
    src/ui/InstructionsEditor.cpp
    src/ui/MainFrame.cpp
    src/ui/ProjectPage.cpp)
target_link_libraries(dashboard_ui PUBLIC dashboard_core wx::aui wx::core wx::base)

# WIN32 = a windowed app, with no console behind it.
add_executable(AiAssistantDashboard WIN32 src/main.cpp src/app.rc)
target_link_libraries(AiAssistantDashboard PRIVATE dashboard_ui)
target_link_options(AiAssistantDashboard PRIVATE $<$<CONFIG:Release>:-s>)

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE dashboard_core)
add_test(NAME core COMMAND core_tests)

add_executable(ui_tests tests/ui_tests.cpp src/app.rc)
target_link_libraries(ui_tests PRIVATE dashboard_ui)
add_test(NAME ui COMMAND ui_tests)
set_tests_properties(ui PROPERTIES TIMEOUT 60)
