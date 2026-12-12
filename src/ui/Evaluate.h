#pragma once

#include "core/Benchmarks.h"
#include "core/Evaluator.h"
#include "core/Plans.h"

#include <wx/string.h>

#include <functional>
#include <string>
#include <vector>

class AgentBar;
class wxWindow;

// The window that shows the agent's verdicts to review, for tests.
inline constexpr const char *kVerdictsReviewName = "verdicts-review";

// Lets the agent judge which success metrics of a plan's benchmarks the project
// meets, reading its files, and shows its verdicts to review. Those the user
// ticks are passed to apply, which returns an error message or "". Verdicts
// that differ from the metric's Met box are ticked to start with. benchmarks:
// those the plan is for, as they are now. Returns true if any were applied.
bool EvaluatePlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const std::string &instructions,
                  const core::Plan &plan, const std::vector<core::Benchmark> &benchmarks,
                  const std::function<wxString(const std::vector<core::Verdict> &)> &apply);
