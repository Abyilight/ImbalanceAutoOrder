#pragma once

#include "entry_strategy.h"

// Register a reviewed, compiled-in callback here (see ENTRY_STRATEGY.md).
// The offline example is deliberately NOT linked to the trading engine.
namespace entry {
inline constexpr Strategy installed{};

// Use a non-numeric --shares value, not an extra switch: the previous engine
// rejects this instead of ignoring an unknown flag and ordering 100 of every row.
inline std::string launch_token(const Strategy& strategy) {
    if (!strategy.configured()) return {};
    return "algo:" + std::string(strategy.id) + ":" + std::to_string(strategy.run_budget_cents);
}
}
