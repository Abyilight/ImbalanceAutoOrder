#pragma once

#include "simulation.h"
#include "trading_ledger.h"

// Offline-only integration fixture. No gateway calls or account state are used here.
namespace paper_demo {

struct Report {
    size_t accepted = 0;
    size_t rejected = 0;
    size_t unknown = 0;
    size_t duplicate = 0;
    size_t invalid_quote = 0;
    bool cap_reached = false;
    bool unresolved = false;
};

inline bool run(const std::vector<market::Row>& rows, const market::Filter& filter,
                trading_ledger::Session session, const simulation::Settings& settings,
                const std::string& day, trading_ledger::Ledger& ledger,
                Report& report, std::string& error) {
    report = {};
    error.clear();
    if ((session != trading_ledger::Session::opening &&
         session != trading_ledger::Session::closing) ||
        !trading_ledger::valid_day(day) || !simulation::valid_settings(settings, error)) {
        if (error.empty()) error = "Invalid paper session or trading day";
        return false;
    }
    const long long cap = session == trading_ledger::Session::opening
        ? settings.opening_cap : settings.closing_cap;
    // Demo ledgers retain the original per-window session tags. Count every
    // reservation (including a rejection), but deduplicate across both tags.
    // Do not change ledger format or the separate Live entry and exit keys.
    const auto saved=ledger.snapshot();
    if (!saved.available || saved.review_required || saved.unresolved || saved.day>day) {
        report.unresolved=saved.review_required || saved.unresolved;
        error="Paper ledger unavailable or awaiting review";
        return false;
    }
    std::unordered_set<std::string> claimed;
    long long attempts=0;
    if (saved.day==day) for (const auto& record:saved.records) {
        claimed.insert(record.symbol);
        if (record.session==session) ++attempts;
    }
    for (const market::Row& row : market::select(rows, filter)) {
        if (claimed.count(row.symbol)) { ++report.duplicate; continue; }
        if (attempts>=cap) { report.cap_reached=true; break; }
        double price = 0;
        if (!simulation::simulated_entry(row, settings, price)) {
            ++report.invalid_quote;
            continue;
        }
        const auto reserved = ledger.reserve(session, row.symbol, cap, day, error);
        if (reserved == trading_ledger::ReserveResult::duplicate) {
            ++report.duplicate;
            continue;
        }
        if (reserved == trading_ledger::ReserveResult::cap_reached) {
            report.cap_reached = true;
            error.clear();
            break;
        }
        if (reserved == trading_ledger::ReserveResult::unresolved) {
            report.unresolved = true;
            return false;
        }
        if (reserved != trading_ledger::ReserveResult::reserved) return false;
        claimed.insert(row.symbol);
        ++attempts;

        // Synthetic outcomes only. The reservation is durable before this step.
        const auto outcome = row.symbol.compare(0, 3, "UNK") == 0
            ? trading_ledger::State::unknown
            : row.symbol.compare(0, 3, "REJ") == 0
                ? trading_ledger::State::rejected : trading_ledger::State::accepted;
        if (!ledger.finish(session, row.symbol, outcome, day, error)) return false;
        if (outcome == trading_ledger::State::accepted) ++report.accepted;
        else if (outcome == trading_ledger::State::rejected) ++report.rejected;
        else {
            ++report.unknown;
            report.unresolved = true;
            error = "Synthetic unknown outcome requires manual reconciliation";
            return false;
        }
    }
    error.clear();
    return true;
}

} // namespace paper_demo
