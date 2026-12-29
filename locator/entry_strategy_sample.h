#pragma once

// Synthetic data shared by the console demo and the offline preview only.
// This is NOT a registration in entry_strategy_config.h.
#include "entry_strategy.h"
#include <algorithm>

namespace entry::sample {

inline Snapshot snapshot(std::int64_t budget_cents) {
    return {1000, 1010, budget_cents, {
        {"SIM1.NQ", 'B', 1000000000, 990000000, 8000, 1000},
        {"SIM2.NQ", 'S', 2500000000, 2510000000, 9000, 2500},
        {"SIM3.NQ", 'S',  400000000, 400000000, 1000,  400}
    }};
}

inline bool larger_imbalance(const Row& a, const Row& b) {
    if (a.imbalance != b.imbalance) return a.imbalance > b.imbalance;
    return a.symbol < b.symbol;
}

template<int Slots>
inline std::vector<Pick> top_imbalance(const Snapshot& market) {
    std::vector<const Row*> ranked;
    for (const auto& row : market.rows)
        if (row.imbalance) ranked.push_back(&row);
    std::sort(ranked.begin(), ranked.end(), [](const Row* a, const Row* b) {
        return larger_imbalance(*a, *b);
    });
    if (ranked.size() > Slots) ranked.resize(Slots);

    std::vector<Pick> picks;
    for (const auto* row : ranked) {
        if (row->already_attempted) continue;
        const auto shares = (market.remaining_cents / Slots) / row->limit_cents;
        if (shares > 0) picks.push_back({row->symbol, shares});
    }
    return picks;
}

inline Strategy strategy(std::int64_t budget_cents, int slots) {
    constexpr Select models[] = {top_imbalance<1>, top_imbalance<2>, top_imbalance<3>};
    if (slots < 1 || slots > 3) return {};
    return {"demo", budget_cents, models[slots - 1]};
}

} // namespace entry::sample
