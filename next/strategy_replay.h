#pragma once

#include "feed_audit.h"
#include "preview_config.h"

namespace strategy_replay {

constexpr unsigned long long kMaxArrivalAgeMs = 5000;

// The capture utility timestamps local reception, not exchange creation time.
inline bool parse_utc(const std::string& value, unsigned long long& milliseconds, SYSTEMTIME* time = nullptr) {
    if (value.size() != 24 || value[4] != '-' || value[7] != '-' || value[10] != 'T' ||
        value[13] != ':' || value[16] != ':' || value[19] != '.' || value[23] != 'Z') return false;
    auto digits = [&](size_t start, size_t count, WORD& result) {
        unsigned n = 0;
        for (size_t i = start; i < start + count; ++i) {
            if (value[i] < '0' || value[i] > '9') return false;
            n = n * 10 + static_cast<unsigned>(value[i] - '0');
        }
        result = static_cast<WORD>(n);
        return true;
    };
    SYSTEMTIME utc{};
    FILETIME file_time{};
    if (!digits(0, 4, utc.wYear) || !digits(5, 2, utc.wMonth) || !digits(8, 2, utc.wDay) ||
        !digits(11, 2, utc.wHour) || !digits(14, 2, utc.wMinute) ||
        !digits(17, 2, utc.wSecond) || !digits(20, 3, utc.wMilliseconds) ||
        !SystemTimeToFileTime(&utc, &file_time)) return false;
    SYSTEMTIME normalized{};
    if (!FileTimeToSystemTime(&file_time, &normalized) || utc.wYear != normalized.wYear ||
        utc.wMonth != normalized.wMonth || utc.wDay != normalized.wDay || utc.wHour != normalized.wHour ||
        utc.wMinute != normalized.wMinute || utc.wSecond != normalized.wSecond ||
        utc.wMilliseconds != normalized.wMilliseconds) return false;
    const auto ticks = (static_cast<unsigned long long>(file_time.dwHighDateTime) << 32) | file_time.dwLowDateTime;
    milliseconds = ticks / 10000;
    if (time) *time = normalized;
    return true;
}

struct ArrivalIssues {
    size_t missing_or_invalid = 0;
    size_t future = 0;
    size_t stale = 0;
    bool any() const { return missing_or_invalid || future || stale; }
};

inline ArrivalIssues inspect_arrivals(const feed_audit::Rows& rows, unsigned long long as_of) {
    ArrivalIssues issues;
    for (const auto& entry : rows) {
        unsigned long long arrived = 0;
        if (!parse_utc(entry.second.capture_utc, arrived)) ++issues.missing_or_invalid;
        else if (arrived > as_of) ++issues.future;
        else if (as_of - arrived > kMaxArrivalAgeMs) ++issues.stale;
    }
    return issues;
}

enum class Result { ready, blocked, invalid };

struct Report {
    ArrivalIssues candidate_arrivals;
    ArrivalIssues reference_arrivals;
    std::vector<market::Row> ranked;
    std::optional<feed_audit::Comparison> parity;
    simulation::RunReport simulation;
};

// Matching inputs allows the rehearsal, never a live readiness verdict.
inline Result qualify(const feed_audit::Rows& candidate, const feed_audit::Rows* reference,
                      const std::string& as_of, simulation::Session session, preview_config::Config& config,
                      simulation::Settings& settings, Report& report, std::string& error) {
    report = {};
    if (session != simulation::Session::opening && session != simulation::Session::closing) {
        error = "Invalid rehearsal session";
        return Result::invalid;
    }
    unsigned long long cut = 0;
    if (!parse_utc(as_of, cut)) { error = "Invalid capture UTC cutoff"; return Result::invalid; }
    if (candidate.empty() || (reference && reference->empty())) {
        error = "A snapshot must contain data";
        return Result::invalid;
    }
    if (!preview_config::prepare(config, error)) return Result::invalid;
    const auto& strategy = config.strategies[config.selected];
    std::vector<market::Row> rows;
    rows.reserve(candidate.size());
    for (const auto& entry : candidate) rows.push_back(entry.second);
    report.ranked = market::select(rows, strategy.filter);
    report.candidate_arrivals = inspect_arrivals(candidate, cut);
    if (reference) {
        report.reference_arrivals = inspect_arrivals(*reference, cut);
        report.parity = feed_audit::compare(*reference, candidate, strategy.filter);
    }
    if (report.candidate_arrivals.any() || report.reference_arrivals.any()) {
        error = "Snapshot has missing, future or stale capture times. No simulated orders.";
        return Result::blocked;
    }
    if (!report.parity || !report.parity->matches()) {
        error = "Independent reference is absent or differs. No simulated orders.";
        return Result::blocked;
    }
    settings.opening_cap = config.opening_cap;
    settings.closing_cap = config.closing_cap;
    settings.route = strategy.route;
    if (!market::integer(strategy.shares, settings.shares) ||
        !market::number(strategy.pct, settings.cushion_pct) ||
        !market::number(strategy.absolute, settings.cushion_abs)) {
        error = "Invalid rehearsal order settings";
        return Result::invalid;
    }
    return Result::ready;
}

} // namespace strategy_replay
