#pragma once

#include <algorithm>
#include <array>

namespace exchange_calendar {

enum class Status { unverified, closed, regular, early_close };
constexpr int kOpen = 9 * 60 + 30;
constexpr int kClose = 16 * 60;
constexpr int kEarlyClose = 13 * 60;

// This table covers published Nasdaq Stock Market and NYSE equities core
// sessions only. It does not predict unscheduled closures or order cutoffs.
// 2027 and 2028 were added on 2026-12-02 from the NYSE "Holidays & Trading Hours"
// table (nyse.com/trade/hours-calendars), whose 2026 column matches the rows below.
// Years without a verified table stay unverified and block trading.
inline Status us_equities(int year, int month, int day, int weekday) {
    if (year < 2026 || year > 2028) return Status::unverified;
    if (weekday == 0 || weekday == 6) return Status::closed;
    // Holidays (MMDD, ascending) and 1:00 p.m. early closes per year.
    constexpr std::array<int, 10> holidays_2026{
        101, 119, 216, 403, 525, 619, 703, 907, 1126, 1225
    };
    constexpr std::array<int, 2> early_2026{1127, 1224};
    // 2027: Juneteenth observed Fri Jun 18, Independence Day observed Mon Jul 5,
    // Christmas observed Fri Dec 24; only early close is the day after Thanksgiving.
    constexpr std::array<int, 10> holidays_2027{
        101, 118, 215, 326, 531, 618, 705, 906, 1125, 1224
    };
    constexpr std::array<int, 1> early_2027{1126};
    // 2028: no New Year's Day holiday (Jan 1 is a Saturday).
    constexpr std::array<int, 9> holidays_2028{
        117, 221, 414, 529, 619, 704, 904, 1123, 1225
    };
    constexpr std::array<int, 2> early_2028{703, 1124};
    const int date = month * 100 + day;
    auto in = [date](const auto& table) {
        return std::binary_search(table.begin(), table.end(), date);
    };
    const bool holiday = year == 2026 ? in(holidays_2026)
                       : year == 2027 ? in(holidays_2027) : in(holidays_2028);
    if (holiday) return Status::closed;
    const bool early = year == 2026 ? in(early_2026)
                     : year == 2027 ? in(early_2027) : in(early_2028);
    if (early) return Status::early_close;
    return Status::regular;
}

} // namespace exchange_calendar
