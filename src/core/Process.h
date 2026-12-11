#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

struct ProcessOptions {
    std::filesystem::path folder; // working folder; empty for the current one
    std::string input;            // sent to the program's standard input
    std::vector<std::wstring> removedVariables; // environment variables to hide from it
    std::chrono::milliseconds timeout{0};       // 0 = no limit
    // Added to the command line as it is, after the arguments, for programs
    // such as cmd.exe that read it their own way.
    std::wstring rawArguments;
    // Run in a console window of its own, for programs the user talks to
    // directly. Nothing is sent or captured.
    bool ownConsole = false;
    // Receives each line of output as it arrives, without the line ending;
    // error is true for the error stream. Called from other threads, possibly
    // two at once. The whole output is still returned at the end.
    std::function<void(const std::string &line, bool error)> onLine;
};

struct ProcessResult {
    unsigned long exitCode = 0;
    std::string output;
    std::string error;
};

// Thrown when the stop token ended the work.
struct Cancelled : std::runtime_error {
    Cancelled() : std::runtime_error("Cancelled.") {}
};

// Runs a program without a window and waits for it. Call it from a worker
// thread. Cancelling also ends any programs it started, except with ownConsole:
// that could close a browser it opened. Throws std::runtime_error if the program
// cannot be started or takes too long.
ProcessResult runProcess(const std::filesystem::path &program, const std::vector<std::wstring> &arguments,
                         const ProcessOptions &options, std::stop_token stop);

} // namespace core
