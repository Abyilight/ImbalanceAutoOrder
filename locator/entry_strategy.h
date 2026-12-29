#pragma once

// Entry API v1. No Windows, Locator, broker or order-state dependencies.
#include <climits>
#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace entry {

struct Row {
    std::string symbol;
    char side = 0;                          // 'B' or 'S', never chosen by the callback
    std::int64_t auction_e8 = 0;            // USD * 100,000,000
    std::optional<std::int64_t> continuous_e8;
    std::optional<std::int64_t> imbalance;  // asynchronous size observation, not order quantity
    std::int64_t limit_cents = 0;           // engine's final, wire-precision limit
    bool already_attempted = false;         // keep in the universe for cross-sectional ranks
};

struct Snapshot {
    std::time_t now = 0;
    std::time_t window_end = 0;
    std::int64_t remaining_cents = 0;
    std::vector<Row> rows;
};

// Return an empty vector to wait. Otherwise return the desired execution
// priority, once per symbol. The callback cannot supply a side, price or route.
struct Pick {
    std::string symbol;
    std::int64_t shares = 0;
};
using Select = std::vector<Pick> (*)(const Snapshot&);

struct Strategy {
    std::string_view id;
    std::int64_t run_budget_cents = 0;
    Select select_entries = nullptr;

    bool configured() const {
        return select_entries && run_budget_cents > 0 && !id.empty() && id.size() <= 32 &&
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
                std::string_view::npos;
    }
};

struct Decision {
    std::size_t row;
    int shares;
    std::int64_t cost_cents;
};

struct Plan {
    const char* error = nullptr;
    std::vector<Decision> decisions;
};

// Validate the entire response before the first reservation. Resolve names in
// THIS snapshot only; never interpret user indices, cached rows or free-form orders.
inline Plan evaluate(const Strategy& strategy, const Snapshot& snapshot) {
    if (!strategy.configured()) return {"strategy unavailable", {}};
    if (snapshot.now <= 0 || snapshot.window_end < snapshot.now ||
        snapshot.remaining_cents < 0 || snapshot.remaining_cents > strategy.run_budget_cents)
        return {"invalid context", {}};
    if (snapshot.rows.empty() || !snapshot.remaining_cents) return {};

    std::unordered_map<std::string_view, std::size_t> indices;
    indices.reserve(snapshot.rows.size());
    for (std::size_t i = 0; i < snapshot.rows.size(); ++i) {
        const Row& r = snapshot.rows[i];
        if (r.symbol.empty() || (r.side != 'B' && r.side != 'S') ||
            r.auction_e8 <= 0 || r.limit_cents <= 0 ||
            (r.continuous_e8 && *r.continuous_e8 <= 0) ||
            (r.imbalance && *r.imbalance <= 0) || !indices.emplace(r.symbol, i).second)
            return {"invalid or ambiguous row", {}};
    }

    std::vector<Pick> picks;
    try {
        picks = strategy.select_entries(snapshot);
    } catch (...) {
        return {"strategy exception", {}};
    }
    Plan result;
    auto available = snapshot.remaining_cents;
    for (const Pick& pick : picks) {
        const auto it = indices.find(pick.symbol);
        if (it == indices.end()) return {"unknown or repeated symbol", {}};
        const Row& r = snapshot.rows[it->second];
        if (r.already_attempted) return {"symbol already attempted", {}};
        if (pick.shares <= 0 || pick.shares > INT_MAX) return {"invalid shares", {}};
        if (pick.shares > available / r.limit_cents) return {"run budget exceeded", {}};
        const auto cost = pick.shares * r.limit_cents;
        available -= cost;
        result.decisions.push_back({it->second, static_cast<int>(pick.shares), cost});
        indices.erase(it);
    }
    return result;
}

} // namespace entry
