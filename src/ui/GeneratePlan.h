#pragma once

#include "core/Benchmarks.h"
#include "core/Project.h"

#include <string>
#include <vector>

class AgentBar;
class wxWindow;

struct PlanRequest {
    core::Version version;
    std::string instructions;
    std::vector<core::Benchmark> benchmarks;
};

// The window that shows a plan, for tests.
inline constexpr const char *kPlanDialogName = "plan-dialog";

// Lets the agent write a plan of action for the version's benchmarks, and shows
// it to be read, edited and changed by the agent. Nothing is saved until the
// user presses Save, and replacing a saved plan asks first. allowReading holds
// the user's last choice. Returns true if the plan was saved.
bool GeneratePlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const PlanRequest &request,
                  bool &allowReading);

// Shows the saved plan, which the user can edit, ask the agent to change, and
// save again. Returns true if it was saved.
bool OpenPlan(wxWindow *parent, AgentBar &agentBar, const core::Project &project, const PlanRequest &request,
              bool &allowReading);
