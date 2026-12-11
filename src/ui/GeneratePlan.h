#pragma once

#include "core/Benchmarks.h"
#include "core/Plans.h"
#include "core/Project.h"

#include <optional>
#include <string>
#include <vector>

class AgentBar;
class wxWindow;

struct PlanRequest {
    core::Version version;
    std::string instructions;
    std::vector<core::Benchmark> benchmarks; // all of the version's benchmarks
};

// The windows that choose the plan's benchmarks and show a plan, for tests.
inline constexpr const char *kPlanScopeName = "plan-scope";
inline constexpr const char *kPlanDialogName = "plan-dialog";

// Asks which of the version's benchmarks the plan is for, all by default, lets
// the agent write a plan of action for them, and shows it to be read, edited
// and changed by the agent. Nothing is saved until the user presses Save, which
// adds it to the version's plans. allowReading holds the user's last choice.
// Returns the plan if it was saved.
std::optional<core::Plan> GeneratePlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project,
                                       const PlanRequest &request, bool &allowReading);

// Shows a saved plan, which the user can edit, retitle, ask the agent to change,
// and save again. Returns the plan if it was saved.
std::optional<core::Plan> OpenPlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project,
                                   const PlanRequest &request, const core::Plan &plan, bool &allowReading);
