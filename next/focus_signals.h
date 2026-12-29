#pragma once

#include "auto_live.h"
#include <cmath>
#include <optional>

// All observations live ONLY in the board cache. No filter/Plan fields,
// persistence or callbacks to the feed or order engine.
namespace focus_signals {

enum class Event { none, to_buy, to_sell, doubled, retreat };

struct Stats {
    long long peak = 0;
    long long event_from = 0, event_to = 0;
    ULONGLONG event_tick = 0;
    unsigned count = 0, repeats = 0;
    Event event = Event::none;
};

struct Prior {
    Stats stats;
    long long volume = 0;  // Signed solely to retain side. Never used as a volume delta.
    std::optional<double> auction, continuous;
    std::optional<long long> paired;
};

inline long long volume(const market::Row& row) {
    if (row.size <= 0) return 0;
    return row.side == "B" ? row.size : row.side == "S" ? -row.size : 0;
}

inline bool fresh(ULONGLONG tick, ULONGLONG now) {
    return tick <= now && now - tick <= auto_live::kFreshMs;
}

// Derived only here: ranking_snapshot() slices back to the original market::Row.
// Keep one checkpoint so a correction REPLACES the current observation, even
// when the board coalesces multiple incoming updates between two paints.
struct Quote : market::Row {
    Prior prior;
    Stats stats;
    int stamp = -1;
    Quote() = default;
    Quote(const market::Row& row) : market::Row(row) {}

    void observe(const Quote* last) {
        const auto current = volume(*this);
        stamp = auto_live::market_ms(market_time);
        if (stamp < 0 || !current) return;
        if (last && last->stamp >= 0 && last->mmid == mmid && last->symbol == symbol &&
            last->auction_type == auction_type && last->stamp <= stamp) {
            if (last->stamp == stamp) {
                prior = last->prior;
            } else if (last->stats.count && stamp - last->stamp <= static_cast<int>(auto_live::kFreshMs) &&
                       fresh(last->effective_tick, effective_tick) &&
                       (receipt_et_ms < 0 || receipt_et_ms - last->stamp <= static_cast<int>(auto_live::kFreshMs))) {
                prior = {last->stats, volume(*last), last->auction, last->continuous, last->paired};
            }
        }
        const auto prev = std::abs(prior.volume);
        const bool flip = prev && ((current < 0) != (prior.volume < 0));
        stats = prior.stats;
        ++stats.count;
        stats.repeats = current == prior.volume && auction == prior.auction &&
            continuous == prior.continuous && paired == prior.paired ? stats.repeats + 1 : 0;
        stats.peak = flip ? size : (std::max)(stats.peak, size);
        Event edge = Event::none;
        if (flip) edge = current > 0 ? Event::to_buy : Event::to_sell;
        else if (prev && size / 2 >= prev) edge = Event::doubled;
        else if (prev && prev >= stats.peak - prev && size < stats.peak - size) edge = Event::retreat;
        if (edge != Event::none) {
            stats.event = edge;
            stats.event_tick = effective_tick;
            stats.event_from = prev;
            stats.event_to = size;
        }
    }

    Event recent_event(ULONGLONG now) const {
        return fresh(effective_tick, now) && fresh(stats.event_tick, now) ? stats.event : Event::none;
    }
};

inline std::string watch_key(std::wstring_view input) {
    std::string key;
    for (wchar_t c : input) {
        if (c > 127) return {};
        if (c >= L'a' && c <= L'z') c -= L'a' - L'A';
        key.push_back(static_cast<char>(c));
    }
    key = market::trim(key);
    if ((!market::valid_symbol(key) && !market::display_only_symbol(key)) ||
        (!market::primary_listing(key,"N") && !market::primary_listing(key,"Q") &&
         !market::primary_listing(key,"A")) ||
        key.front() == '.' || key.find("..") != key.npos) return {};
    return key;
}

struct Prices {
    std::optional<double> spread, percent, limit, residual;
    const char* reason = "";
};

inline bool positive(const std::optional<double>& p) {
    return p && std::isfinite(*p) && *p > 0;
}

// A numerical comparison, not an eligibility check. Do not apply filters,
// infer fills, or fall back to a different venue or to a guessed cushion.
inline Prices prices(const market::Row& row, const auto_live::Plan* plan) {
    Prices p;
    if (!volume(row)) { p.reason = "No direction"; return p; }
    if (!positive(row.auction)) { p.reason = "No AucPx"; return p; }
    const int sign = row.side == "B" ? 1 : -1;
    if (positive(row.continuous)) {
        p.spread = sign * (*row.continuous - *row.auction);
        const double pct = *p.spread / *row.auction * 100;
        if (std::isfinite(pct)) p.percent = pct;
    }
    const auto* leg = plan ? auto_live::plan_for(*plan,row) : nullptr;
    if (market::display_only_symbol(row.symbol) || !market::primary_listing(row.symbol,row.mmid) ||
        !live_order::valid_order_symbol(row.symbol)) p.reason = "View only";
    else if (!plan) p.reason = "Check settings";
    else if (!leg || !market::includes_market(leg->filter.market,auto_live::catalog_venue(row)) ||
             !leg->continuous_entry()) p.reason = "No market plan";
    else {
        char wire[32];
        long long units = 0;
        if (!auto_live::entry_price(row,*leg,wire,units)) p.reason = "Invalid limit";
        else {
            p.limit = static_cast<double>(units) / auto_live::kPriceScale;
            if (p.spread) p.residual = sign * (*row.continuous - *p.limit);
            if (leg->max_price_units && units > *leg->max_price_units) p.reason = "Over price cap";
            else if (plan->board_remaining_units >= 0 && units > auto_live::entry_ceiling(
                plan->board_remaining_units,leg->settings.shares,leg->max_price_units)) p.reason = "Over budget";
            else if (!p.spread) p.reason = "No CntPx";
        }
    }
    return p;
}

} // namespace focus_signals
