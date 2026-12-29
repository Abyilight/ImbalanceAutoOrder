#pragma once

#include "feed_health.h"
#include "market.h"
#include <windows.h>

namespace feed_diagnostics {

// Classify once before the parser's row is moved. These counters are
// observations, never used as a routing, freshness or authorization signal.
enum class Listing { other, nq, ny, am, view };
inline Listing listing(const market::Row& row) {
    if (market::display_only_symbol(row.symbol)) return Listing::view;
    if (market::amex_display(row.symbol,row.mmid)) return Listing::am;
    if (!market::primary_listing(row.symbol,row.mmid)) return Listing::other;
    return row.mmid=="Q" ? Listing::nq : Listing::ny;
}

struct Receipt {
    unsigned long long nq=0, ny=0, am=0, view=0;
    feed_health::NasdaqCadence cadence;
    int day=0;
    exchange_calendar::Status session=exchange_calendar::Status::unverified;

    void observe(Listing market, int stamp, const SYSTEMTIME& et) {
        const int date=et.wYear*10000+et.wMonth*100+et.wDay;
        if (day!=date) {
            *this={};
            day=date;
            session=exchange_calendar::us_equities(et.wYear,et.wMonth,et.wDay,et.wDayOfWeek);
        }
        switch (market) {
        case Listing::nq: ++nq; cadence.observe(stamp,session); break;
        case Listing::ny: ++ny; break;
        case Listing::am: ++am; break;
        case Listing::view: ++view; break;
        case Listing::other: break;
        }
    }
};

} // namespace feed_diagnostics
