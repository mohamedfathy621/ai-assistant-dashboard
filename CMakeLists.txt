cmake_minimum_required(VERSION 3.21)
project(AiAssistantDashboard VERSION 0.0.1 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
# One self-contained .exe: no compiler DLLs to ship.
add_link_options(-static)

# Project data and file handling. Must not depend on the UI library.
add_library(dashboard_core STATIC
    src/core/Project.cpp
    src/core/TextFile.cpp)
target_include_directories(dashboard_core PUBLIC src)
target_compile_definitions(dashboard_core PUBLIC UNICODE _UNICODE NOMINMAX)

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE dashboard_core)
add_test(NAME core COMMAND core_tests)
