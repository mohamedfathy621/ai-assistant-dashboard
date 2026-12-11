#pragma once

#include "core/Benchmarks.h"
#include "core/Plans.h"

class wxWindow;

// The window that shows a plan's details, for tests.
inline constexpr const char *kPlanDetailsName = "plan-details";

enum class DetailsChoice { Close, Open };

// Shows the benchmarks a plan is for, each as it is now: unchanged, edited
// (with what changed), missing, or new since the plan was written. Accept
// Changes saves the plan with the benchmarks as they are now, without changing
// its text. Returns Open if the user wants to open the plan itself.
DetailsChoice ShowPlanDetails(wxWindow *parent, const core::Project &project, const core::BenchmarkFile &file,
                              core::Plan &plan);
