// Offline only. Synthetic data and sizing to illustrate the callback contract.
#include "entry_strategy_sample.h"
#include <cstdio>

int main() {
    const auto demo = entry::sample::strategy(10000, 2);
    const auto market = entry::sample::snapshot(demo.run_budget_cents);
    const auto plan = entry::evaluate(demo, market);
    if (plan.error) {
        std::fprintf(stderr, "%s\n", plan.error);
        return 1;
    }
    std::puts("OFFLINE ONLY | synthetic snapshot | no gateway");
    for (const auto& decision : plan.decisions) {
        const auto& row = market.rows[decision.row];
        std::printf("%s %c %d shares at $%.2f\n", row.symbol.c_str(), row.side,
                    decision.shares, row.limit_cents / 100.0);
    }
    return 0;
}
