#pragma once

#include "core/Benchmarks.h"
#include "core/Plans.h"

#include <string>
#include <vector>

class AgentBar;
class wxWindow;

// The window that shows the test files to review, for tests.
inline constexpr const char *kTestsReviewName = "tests-review";

// Lets the agent write test files for a plan's success metrics, and shows them
// to be reviewed: which files to write, and the command that runs each. Only new
// files are written, inside the project, when the user presses Write; they are
// then added to the plan's tests. benchmarks: those the plan is for, as they are
// now. allowReading holds the user's last choice. Returns true if any file was
// written.
bool WriteTests(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const std::string &instructions,
                core::Plan &plan, const std::vector<core::Benchmark> &benchmarks, bool &allowReading);
