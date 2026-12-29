#pragma once

#include "auto_exits.h"

// A GUI click targets one Eastern session date. Nothing here persists an
// authorization or advances a running strategy to another day.
namespace live_schedule {

inline auto status(const SYSTEMTIME& et) {
    return exchange_calendar::us_equities(et.wYear, et.wMonth, et.wDay, et.wDayOfWeek);
}

inline int close_second(const SYSTEMTIME& et) {
    using namespace exchange_calendar;
    return (status(et) == Status::early_close ? kEarlyClose : kClose) * 60;
}

inline std::string date(const SYSTEMTIME& et) {
    char text[16]{};
    sprintf_s(text, "%04u-%02u-%02u", et.wYear, et.wMonth, et.wDay);
    return text;
}

// Increment a civil date, never add 24 hours to the actual UTC clock. Windows
// supplies the next weekday as well as the month/year and leap-day rollover.
inline bool next_session(SYSTEMTIME& et) {
    et.wHour = et.wMinute = et.wSecond = et.wMilliseconds = 0;
    FILETIME file{};
    if (!SystemTimeToFileTime(&et, &file)) return false;
    ULARGE_INTEGER ticks{};
    ticks.LowPart = file.dwLowDateTime;
    ticks.HighPart = file.dwHighDateTime;
    do {
        ticks.QuadPart += 86400ULL * 10000000;
        file = {ticks.LowPart, ticks.HighPart};
        if (!FileTimeToSystemTime(&file, &et)) return false;
    } while (status(et) == exchange_calendar::Status::closed);
    return status(et) != exchange_calendar::Status::unverified;
}

inline bool first_session(SYSTEMTIME& et) {
    using exchange_calendar::Status;
    if (status(et) == Status::unverified) return false;
    if (status(et) == Status::closed || auto_live::eastern_second(et) >= close_second(et))
        return next_session(et);
    return true;
}

// Before probing templates, decide whether any selected venue can still
// enter today. These are exchange-policy times, not a template approval.
// The chosen day's actual scan must match its own exact policy cutoffs.
inline bool all_elapsed(const SYSTEMTIME& et,const std::vector<auto_live::Plan>& requested) {
    const int now=auto_live::eastern_second(et);
    for (const auto& window:requested) {
        if (!auto_live::valid_day_window(window,et)) return false;
        for (const auto& leg:auto_live::by_market(window)) {
            int end=leg.window.end_second;
            if (leg.exit.requested) {
                const std::string_view kind=leg.exit_kind;
                const auto plus=kind.find('+');
                const auto last=plus==kind.npos ? kind : kind.substr(plus+1);
                const int n=auto_exits::index_for(leg.filter.market,last);
                if (n<0 || (n%4<2)!=leg.opening) return false;
                end=(std::min)(end,auto_exits::cutoff(n,close_second(et)))-leg.exit_reserve_sec;
            }
            if (end<=leg.window.start_second || now<end) return false;
        }
    }
    return !requested.empty();
}

inline bool target_session(SYSTEMTIME& et,const std::vector<auto_live::Plan>& requested) {
    const auto clicked=date(et);
    if (!first_session(et)) return false;
    if (date(et)==clicked && all_elapsed(et,requested)) return next_session(et);
    return true;
}

struct Target {
    std::string day;
    int start = 0, end = 0, close = 0;
    bool deferred = false;
    size_t skipped = 0;
    std::string label() const { return day + " " + auto_live_window::format_time(start) + " ET"; }
};

// Bind a copy to compute the real last entry second (auction cutoffs, reserve
// and venue-specific deadlines). The live path must bind again from fresh data.
template<class Bind>
std::optional<Target> choose(const SYSTEMTIME& click, const std::vector<auto_live::Plan>& requested,
                             Bind bind, std::string& error) {
    const auto unavailable = "No verified trading date for this schedule. Check the Eastern calendar.";
    SYSTEMTIME session = click;
    if (!target_session(session,requested)) { error = unavailable; return {}; }
    const bool deferred = date(session) != date(click);
    if (requested.empty() || !std::all_of(requested.begin(), requested.end(),
        [&](const auto& p) { return auto_live::valid_day_window(p, session); })) {
        error = "Check the selected windows for " + date(session) +
            ". Market close: " + auto_live_window::format_time(close_second(session)) + " ET.";
        return {};
    }
    auto plans = requested;
    if (!bind(plans, close_second(session), error)) return {};
    for (const auto& plan : plans) {
        if (!auto_live::valid_day_window(plan, session) || plan.entry_end() <= plan.window.start_second) {
            error = "Invalid effective entry window.";
            return {};
        }
    }
    for (size_t i=0; i<plans.size(); ++i) {
        const auto& plan=plans[i];
        if (!deferred && auto_live::eastern_second(click) >= plan.entry_end()) continue;
        return Target{date(session), plan.window.start_second, plan.entry_end(),
                      close_second(session), deferred, i};
    }
    // Do not move the click to a second date after a failed or different bind.
    error = unavailable;
    return {};
}

// Only the pinned date may enter startup. The lead is for fresh startup checks,
// not permission to send before the operator's start time.
constexpr int preparation_seconds = 120;
enum class Wake { ready, canceled, invalid_clock, expired };

template<class Clock, class Stop, class Pause>
Wake wait(const Target& target, std::string last_day, Clock clock, Stop stop, Pause pause) {
    for (;;) {
        if (stop()) return Wake::canceled;
        SYSTEMTIME now{};
        std::string day;
        if (!clock(now, day) || day < last_day || day != date(now)) return Wake::invalid_clock;
        last_day = day;
        const int second = auto_live::eastern_second(now);
        if (day > target.day || (day == target.day && second >= target.end)) return Wake::expired;
        if (day == target.day && second >= target.start - preparation_seconds)
            return stop() ? Wake::canceled : Wake::ready;
        pause();
    }
}

} // namespace live_schedule
