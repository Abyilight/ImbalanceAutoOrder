#pragma once

#include "trading_desk.h"
#include "preview_config.h"
#include "exchange_calendar.h"
#include "auto_live_window.h"
#include "trade_audit.h"
#include "symbol_blacklist.h"
#include "auction_exit.h"
#include <functional>
#include <optional>
#include <chrono>
#include <condition_variable>
#include <ostream>
#include <deque>
#include <exception>
#include <atomic>
#include <type_traits>

namespace auto_live {

constexpr long long kPriceScale = 100000000;
constexpr long long kMaxTotalUnits = 10000000000LL * kPriceScale;
constexpr long long kMaxPriceUnits = 1000000LL * kPriceScale;
constexpr int kUsdChars = 32;

// All three USD fields use the same exact units as order prices and fills.
// No floating point, locale-dependent conversion, rounding or exponent syntax.
inline std::optional<long long> parse_usd(std::wstring_view text, long long maximum = kMaxTotalUnits) {
    if (text.empty() || text.size()>kUsdChars || maximum<=0 || maximum>kMaxTotalUnits) return std::nullopt;
    long long amount=0;
    int decimals=-1;
    for (wchar_t ch : text) {
        if (ch>=L'\uff10' && ch<=L'\uff19') ch=static_cast<wchar_t>(L'0'+ch-L'\uff10');
        if ((ch==L'.' || ch==L'\uff0e') && decimals<0) {
            decimals=0;
            continue;
        }
        if (ch<L'0' || ch>L'9' || (decimals>=0 && ++decimals>8)) return std::nullopt;
        const int digit=ch-L'0';
        if (digit>maximum || amount>(maximum-digit)/10) return std::nullopt;
        amount=amount*10+digit;
    }
    if (!amount || decimals==0) return std::nullopt;
    for (int i=(std::max)(0,decimals);i<8;++i) {
        if (amount>maximum/10) return std::nullopt;
        amount*=10;
    }
    return amount;
}

inline std::string format_usd(long long units, bool show_cents=false) {
    std::string result=std::to_string(units/kPriceScale);
    const auto fraction=units%kPriceScale;
    if (!fraction && !show_cents) return result;
    auto digits=std::to_string(kPriceScale+fraction).substr(1);
    while (digits.size()>(show_cents?2u:0u) && digits.back()=='0') digits.pop_back();
    return result+"."+digits;
}

// Existing in-process plan builders supply integer dollars. Keep that boundary
// explicit: downstream arithmetic can only use units, never rescale an amount.
struct UsdLimit {
    long long units=0;
    UsdLimit()=default;
    template<class T, std::enable_if_t<std::is_integral_v<T> && std::is_signed_v<T>, int> = 0>
    constexpr UsdLimit(T dollars) : units(dollars<0 || dollars>kMaxTotalUnits/kPriceScale ? -1 : dollars*kPriceScale) {}
};

inline constexpr char order_total_error[]="Enter a positive order total in USD, up to 10000000000 with at most eight decimals.";
inline constexpr char fill_total_error[]="Enter a positive trade total in USD, up to 10000000000 with at most eight decimals, or leave blank.";
inline constexpr char cushion_cap_error[]="Max move % must be above 0 and below 100 (up to eight decimals), or blank.";
inline constexpr char share_price_error[]="Invalid maximum entry price. Use up to eight decimals, or leave blank.";

constexpr ULONGLONG kFreshMs = 5000;
// Admission margin, not an extension or a replacement for the first-byte check.
constexpr ULONGLONG kEntryMarginMs = 100;
inline bool entry_headroom(ULONGLONG tick, ULONGLONG now) {
    return tick <= now && now - tick <= kFreshMs - kEntryMarginMs;
}

inline long long entry_ceiling(long long remaining_units, long long shares,
                               std::optional<long long> max_price_units) {
    if (shares <= 0 || remaining_units <= 0) return 0;
    const auto affordable = remaining_units / shares;
    return max_price_units ? (std::min)(affordable,*max_price_units) : affordable;
}
// Receive-side jitter only. Dispatch still requires MarketTime <= current ET.
constexpr int kReceiveLeadMs = 100;

struct ReceiptDeltas {
    int minimum = 0, maximum = 0;
    bool sampled = false;
    ULONGLONG ahead = 0, whole_second = 0, fractional = 0;
    void observe(int delta, int stamp) {
        if (stamp % 1000 == 0) ++whole_second;
        else ++fractional;
        if (!sampled || delta < minimum) minimum = delta;
        if (!sampled || delta > maximum) maximum = delta;
        sampled = true;
        if (delta < 0) ++ahead;
    }
};

// Single feed producer per run. Corrections retain their original effective tick;
// they must not roll the aggregate "last update" clock back for other symbols.
inline void record_latest(std::atomic<ULONGLONG>& latest, ULONGLONG tick) {
    if (tick > latest.load(std::memory_order_relaxed)) latest.store(tick, std::memory_order_release);
}

struct Plan {
    bool opening = false;
    bool second_period = false;
    const char* window_id() const {
        return opening ? (second_period ? "open2" : "open1") : (second_period ? "close2" : "close1");
    }
    bool catalog_templates = false;
    auto_live_window::Window window;
    std::optional<long long> max_shares;  // Console-only limit.
    std::optional<long long> max_price_units;
    long long max_cushion_pct_1e8 = 0; // Optional run-only limit on rounded entry movement.
    bool fresh_top = false;
    static constexpr bool rerank = true; // Not optional, including imported or scheduled runs.
    bool budget_top = false;
    // For the read-only board snapshot only. Dispatch always uses Runner's balance.
    long long board_remaining_units = -1;
    size_t strategy_index = 0;
    int exit_reserve_sec = 5;
    UsdLimit max_dollars;
    std::string buy;
    std::string sell;
    market::Filter filter;
    simulation::Settings settings;
    symbol_blacklist::List blacklist;
    auction_exit::Plan exit;
    std::string entry_route{}; // This run only, shared by the two continuous limit types.
    UsdLimit fill_usd;
    long long fill_shares = 0, fill_symbols = 0;
    std::string exit_kind{};
    auction_exit::Plan later; // Optional LOO/LOC, not a retry route.
    int auction_second = exchange_calendar::kClose * 60;
    // A combined plan ranks once. Only its venue-specific leaves may dispatch.
    std::vector<Plan> venues;
    std::string entry_type="DAY";
    bool continuous_entry() const { return entry_type=="DAY" || entry_type=="IOC"; }
    bool fill_limits() const { return fill_usd.units || fill_shares || fill_symbols; }
    bool any_exits() const {
        return exit.enabled() || std::any_of(venues.begin(),venues.end(),
            [](const Plan& leg){return leg.exit.enabled();});
    }
    int route_deadline(const auction_exit::Plan& option) const {
        return auction_exit::deadline(filter.market,opening,option.limit(),option.cutoff,auction_second);
    }
    int cutoff(const auction_exit::Plan& option) const {
        return (std::min)(window.end_second,route_deadline(option));
    }
    const auction_exit::Plan* exit_at(int second) const {
        if (!window.contains(second) || !exit.enabled()) return nullptr;
        if (second < cutoff(exit)) return &exit;
        return later.enabled() && second < cutoff(later) ? &later : nullptr;
    }
    int entry_end() const {
        if (venues.empty()) return exit.enabled() ? cutoff(later.enabled() ? later : exit) - exit_reserve_sec
                                                : window.end_second;
        int last = 0;
        for (const auto& leg : venues) last = (std::max)(last,leg.entry_end());
        return last;
    }
};

// The one-market case uses the plan itself. Do not manufacture a default
// venue for a symbol with an unverified listing.
template<class T> struct MarketPlans {
    T& plan;
    T* begin() const { return plan.venues.empty() ? &plan : plan.venues.data(); }
    T* end() const { return begin() + (plan.venues.empty() ? 1 : plan.venues.size()); }
};
template<class T> MarketPlans<T> by_market(T& plan) { return {plan}; }

inline int eastern_second(const SYSTEMTIME& et) {
    return (et.wHour * 60 + et.wMinute) * auto_live_window::kSecondsPerMinute + et.wSecond;
}

// End times are exclusive. A reserve reduces risk, it cannot guarantee a fill.
inline const char* entry_timing(const Plan& plan, const SYSTEMTIME& et, ULONGLONG age_ms) {
    const int second = eastern_second(et);
    if (!plan.window.contains(second)) return "outside_window";
    if (age_ms > kFreshMs) return "quote_stale";
    if (!plan.exit.enabled()) return nullptr;
    if (second >= plan.entry_end()) return "exit_time_reserved";
    if ((plan.exit.limit() || (plan.later.enabled() && second >= plan.cutoff(plan.exit))) &&
        kFreshMs - age_ms < 3000) return "exit_quote_budget";
    return nullptr;
}

// One allowlist for both discovery and the final ticket gate. The user's
// selection never falls back to another route, market or order type.
struct DayRoute {
    const char* token;
    const char* label;
    const char* buy;
    const char* short_sell;
    const char* preset_id;
};
inline constexpr DayRoute day_routes[]={
    {"ARCA_ARCX","ARCA / ARCX","ARCA Buy ARCX Limit DAY","ARCA Sell->Short ARCX Limit DAY","789"},
    {"EDGA_ROUT","EDGA / ROUT","EDGA Buy ROUT Limit DAY","EDGA Sell->Short ROUT Limit DAY","966"},
    {"EDGX_ROUT","EDGX / ROUT","EDGX Buy ROUT Limit DAY","EDGX Sell->Short ROUT Limit DAY","1169"},
    {"NSDQ_NSDQ","NSDQ / NSDQ","NSDQ Buy NSDQ Limit DAY","NSDQ Sell->Short NSDQ Limit DAY","891"}
};
inline const DayRoute* day_route(const std::string& name) {
    for (const auto& route:day_routes) if (name==route.token) return &route;
    return nullptr;
}

inline constexpr DayRoute ioc_routes[]={
    {"ARCA_ARCX","ARCA / ARCX","ARCA Buy ARCX Limit IOC","ARCA Sell->Short ARCX Limit IOC","790"},
    {"EDGA_ROUT","EDGA / ROUT","EDGA Buy ROUT Limit IOC","EDGA Sell->Short ROUT Limit IOC","967"},
    {"EDGX_ROUT","EDGX / ROUT","EDGX Buy ROUT Limit IOC","EDGX Sell->Short ROUT Limit IOC","1170"},
    {"NSDQ_NSDQ","NSDQ / NSDQ","NSDQ Buy NSDQ Limit IOC","NSDQ Sell->Short NSDQ Limit IOC","892"}
};
inline const DayRoute* entry_route(const std::string& name,std::string_view type) {
    if (type=="DAY") return day_route(name);
    if (type=="IOC") for (const auto& route:ioc_routes) if (name==route.token) return &route;
    return nullptr;
}

inline bool valid_cover(const Plan& p, const auction_exit::Plan& option) {
    return !p.opening && p.filter.market=="NASDAQ" && p.filter.side=="S" &&
           (p.entry_type=="DAY" || p.entry_type=="IOC") && entry_route(p.entry_route,p.entry_type) &&
           p.exit_kind=="LOC" && !p.later.enabled() && !p.later.cover_only() &&
           (p.auction_second==exchange_calendar::kClose*60 || p.auction_second==exchange_calendar::kEarlyClose*60) &&
           option.cutoff==p.auction_second-120 && option.exact_cover();
}

inline bool exact_entry(const Plan& p) {
    const auto* route=entry_route(p.entry_route,p.entry_type);
    return route && p.buy==route->buy && p.sell==route->short_sell;
}

inline std::string entry_label(const Plan& p) {
    return "Limit "+p.entry_type;
}

inline bool valid_entry_ticket(const live_order::Ticket& ticket, std::string& error,std::string_view type="DAY") {
    if (type!="DAY" && type!="IOC") {
        error="Only Limit DAY and Limit IOC can open positions.";
        return false;
    }
    if (!live_order::valid_ticket(ticket, error)) return false;
    const bool buy = ticket.side == "buy";
    if (buy || ticket.side=="short") {
        for (const auto& route:day_routes) {
            const auto* selected=entry_route(route.token,type);
            if (selected && ticket.order_name==(buy ? selected->buy : selected->short_sell)) return true;
        }
    }
#ifndef IMBALANCE_HISTORICAL_FIXTURES
    error = "A verified limit entry is required.";
    return false;
#else
    std::istringstream words(live_order::ascii_lower(ticket.order_name));
    std::string gateway, side, destination, kind, tif, extra;
    words >> gateway >> side >> destination >> kind >> tif;
    if (tif == "anon") words >> tif;
    const auto venue = [](const std::string& name) {
        return !name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
    };
    if (!venue(gateway) || !venue(destination) ||
        (side != "buy" && side != "sell" && side != "sell->short" && side != "short" && side != "shortsell") ||
        kind != "limit" || (tif != "ioc" && tif != "sioc") || (words >> extra)) {
        error = "Automatic entry requires a plain Limit IOC template from PPro8 Keyboard Setup.";
        return false;
    }
    return true;
#endif
}

inline bool valid_entry_template(const std::string& side, const std::string& name, std::string& error,
                                 std::string_view type="DAY") {
    return valid_entry_ticket({"CHECK", "TEST.NQ", side, "1", "1", name}, error,type);
}

inline bool valid_plan_limits(const Plan& plan, std::string& error) {
    if (!plan.continuous_entry() || plan.max_cushion_pct_1e8<0 || plan.max_cushion_pct_1e8>=100*kPriceScale) {
        error="Invalid entry method or maximum cushion percentage.";
        return false;
    }
    if (!plan.window.valid()) {
        error = "Enter a valid Eastern window (HH:MM:SS-HH:MM:SS), with start before end.";
        return false;
    }
    if (!simulation::valid_settings(plan.settings, error)) return false;
    if (plan.max_shares && *plan.max_shares < plan.settings.shares) {
        error = "Maximum shares per order must be at least the saved strategy's entry shares.";
        return false;
    }
    if (plan.max_dollars.units < 1 || plan.max_dollars.units > kMaxTotalUnits) {
        error = order_total_error;
        return false;
    }
    if (plan.fill_usd.units < 0 || plan.fill_usd.units > kMaxTotalUnits) {
        error = fill_total_error;
        return false;
    }
    return true;
}

inline bool valid_plan(const Plan& plan, std::string& error) {
#ifndef IMBALANCE_HISTORICAL_FIXTURES
    if ((plan.catalog_templates || !plan.entry_route.empty() || plan.entry_type!="DAY") && !exact_entry(plan)) {
        error="Entry method and template pair do not match.";
        return false;
    }
#endif
    return valid_plan_limits(plan, error) && valid_entry_template("buy", plan.buy, error,plan.entry_type) &&
        valid_entry_template("short", plan.sell, error,plan.entry_type);
}

inline bool valid_day_window(const Plan& plan, const SYSTEMTIME& et) {
    using namespace exchange_calendar;
    // Live sessions run only on dates the bundled calendar verifies: 2026 (Nasdaq and NYSE)
    // and 2027-2028 (NYSE table; Nasdaq had published only 2026 on 2026-12-03, recheck
    // when it publishes). Any other year is unverified there and blocks the run.
    const auto calendar = us_equities(et.wYear, et.wMonth, et.wDay, et.wDayOfWeek);
    if (calendar == Status::unverified || calendar == Status::closed || !plan.window.valid()) return false;
    const int open = kOpen * auto_live_window::kSecondsPerMinute;
    const int close = (calendar == Status::early_close ? kEarlyClose : kClose) * auto_live_window::kSecondsPerMinute;
    return plan.opening ? plan.window.end_second <= open
                        : plan.window.start_second >= open && plan.window.end_second <= close;
}

inline std::string_view catalog_venue(const market::Row& row) {
    if (!market::primary_listing(row.symbol,row.mmid)) return {};
    if (row.mmid == "A") return "AMEX";
    return row.mmid == "Q" ? "NASDAQ" : "NYSE";
}

inline const Plan* plan_for(const Plan& plan, const market::Row& row) {
    if (plan.venues.empty()) return &plan;
    const auto name = catalog_venue(row);
    if (!market::includes_market(plan.filter.market,name)) return nullptr;
    for (const auto& leg : plan.venues)
        if (leg.filter.market == name) return &leg;
    return nullptr;
}

inline bool matches_venue(const market::Row& row, const Plan& plan) {
    return !plan.catalog_templates || (market::live_selection(plan.filter.market) &&
        market::includes_market(plan.filter.market, catalog_venue(row)));
}

inline bool rank_values(const market::Row& row, const Plan& plan) {
    return matches_venue(row, plan) && market::matches_values(row, plan.filter);
}

// Shared by the read-only board and dispatch, including wire precision.
inline bool entry_price(const market::Row& row, const Plan& plan, char (&price)[32], long long& units) {
    double limit = 0;
    if (row.size == 0 || !simulation::price_for(row, plan.settings, limit, simulation::CushionRule::live_entry,
            static_cast<double>(plan.max_cushion_pct_1e8)/kPriceScale)) return false;
    const long long scaled = std::llround(limit * kPriceScale);
    if (scaled <= 0) return false;
    sprintf_s(price, "%lld.%08lld", scaled / kPriceScale, scaled % kPriceScale);
    double roundtrip = 0;
    if (!market::number(price, roundtrip) || roundtrip != limit) return false;
    units = scaled;
    return true;
}

// Use the exact same price (including cushion and rounding) in both rankings.
// Compare by division so even extreme shares * price cannot overflow.
enum class Budget { invalid, over, fits };
inline Budget budget_check(const market::Row& row, const Plan& session, long long remaining) {
    const auto* leg = plan_for(session,row);
    if (!leg) return Budget::invalid;
    char price[32];
    long long units = 0;
    if (!entry_price(row,*leg,price,units)) return Budget::invalid;
    return units <= entry_ceiling(remaining,leg->settings.shares,leg->max_price_units)
        ? Budget::fits : Budget::over;
}
inline bool within_budget(const market::Row& row, const Plan& session, long long remaining) {
    return budget_check(row,session,remaining)==Budget::fits;
}

inline bool make_entry_ticket(const market::Row& row, const Plan& session, const std::string& user,
                              live_order::Ticket& ticket, long long& units) {
    const auto* leaf = plan_for(session,row);
    if (!leaf) return false;
    const auto& plan = *leaf;
    char price[32];
    // Ranking alone is not a direction guarantee. Recheck both the selected
    // strategy and the market leg before constructing any entry ticket.
    if (!session.continuous_entry() || plan.entry_type!=session.entry_type ||
        plan.max_cushion_pct_1e8!=session.max_cushion_pct_1e8) return false;
    if (plan.later.cover_only() || (plan.exit.cover_only() &&
        (!valid_cover(plan,plan.exit) || session.filter.side!="S" || row.side!="S" ||
         !matches_venue(row,plan) || catalog_venue(row)!="NASDAQ"))) return false;
#ifndef IMBALANCE_HISTORICAL_FIXTURES
    const auto exact = [&](const auction_exit::Plan& option) {
        if (option.cover_only()) return valid_cover(plan,option);
        return option.requested && option.enabled() &&
            option.kind == auction_exit::template_kind(option.sell,"sell",plan.opening) &&
            option.kind == auction_exit::template_kind(option.buy,"buy",plan.opening);
    };
    const bool dual = plan.later.enabled();
    if (!session.catalog_templates || !plan.catalog_templates || plan.filter.market != catalog_venue(row) ||
        ((plan.exit.requested || plan.exit.enabled() || !plan.exit_kind.empty() || dual) &&
         (!exact(plan.exit) || plan.exit_kind != plan.exit.kind + (dual ? "+" + plan.later.kind : "") ||
          (dual && (plan.exit.limit() || !plan.later.limit() || !exact(plan.later))) ||
          (dual ? plan.later : plan.exit).cutoff < plan.window.end_second)) ||
        (row.side != "B" && row.side != "S") ||
        !market::live_selection(plan.filter.market) ||
            !exact_entry(plan)) return false;
#endif
    if (!matches_venue(row, plan) || !entry_price(row, plan, price, units)) return false;
    const bool buying = row.side == "B";
    ticket = {user, row.symbol, buying ? "buy" : "short",
        std::to_string(plan.settings.shares), price, buying ? plan.buy : plan.sell};
    std::string error;
    return valid_entry_ticket(ticket, error,plan.entry_type);
}

inline int market_ms(const std::string& time);

// Board estimates use the quote's ET. Actual exits pass the leg selected by
// the verified dispatch clock; the quote never selects a live order type.
inline const char* exit_price(const market::Row& row, const Plan& session, std::string& limit,
                              const auction_exit::Plan* chosen = nullptr) {
    limit.clear();
    const auto* leaf = plan_for(session,row);
    if (!leaf) return "invalid_exit_market";
    const auto& plan = *leaf;
    if (!chosen && plan.later.enabled() && market_ms(row.market_time) >= plan.cutoff(plan.exit)*1000)
        chosen = &plan.later;
    if (!chosen) chosen = &plan.exit;
    if (!chosen->limit()) return nullptr;
    const auto limits = row.continuous
        ? simulation::preview_exit_limits(*row.continuous, plan.settings, chosen->aggressive_pct) : std::nullopt;
    if (!limits) return "invalid_exit_cntpx";
    const double price = row.side == "B" ? limits->sell_long : limits->buy_to_cover;
    char formatted[32]{};
    sprintf_s(formatted, "%.8f", price);
    double exact = 0;
    if (!market::number(formatted, exact) || exact != price || exact < 0.01 || exact > 1000000)
        return "invalid_exit_limit";
    limit = formatted;
    return nullptr;
}

// Only the receiver of a live run attaches these pure, per-quote inputs.
// The run's const plans outlive the receiver and every snapshot. A plan
// switch or invalidation forces the normal computation on the strategy thread.
struct RankInputs {
    const Plan* session = nullptr;
    size_t revision = 0;
    bool matches = false;
    long long price_units = 0;

    void prepare(const Plan& plan, const market::Row& row) {
        session = &plan;
        revision = row.sequence;
        matches = rank_values(row, plan);
        price_units = 0;
        if (matches && plan.budget_top) {
            char price[32];
            const auto* leg = plan_for(plan,row);
            if (leg) entry_price(row,*leg,price,price_units);
        }
    }
};

struct Arrival {
    market::Row row;
    ULONGLONG tick;
    size_t revision;
    bool usable = true;
    RankInputs inputs{};

    bool prepared(const Plan& plan) const {
        return inputs.session==&plan && inputs.revision==revision && row.sequence==revision;
    }
    bool matches_values(const Plan& plan) const {
        return prepared(plan) ? inputs.matches : rank_values(row,plan);
    }
    Budget fits(const Plan& plan, long long remaining) const {
        if (!prepared(plan) || !plan.budget_top || !inputs.matches)
            return budget_check(row,plan,remaining);
        const auto* leg=plan_for(plan,row);
        if (!leg || inputs.price_units<=0) return Budget::invalid;
        return inputs.price_units <= entry_ceiling(remaining,leg->settings.shares,leg->max_price_units)
            ? Budget::fits : Budget::over;
    }
};
using Arrivals = std::map<std::string, Arrival>;

// Selection and its send-time recheck run on the same strategy thread.
inline market::SymbolCache& selection_cache(const Plan& plan) {
    thread_local market::SymbolCache cache;
    cache.prepare(plan.filter);
    return cache;
}

inline size_t last_quote_revision(const Arrival& a) {
    // Invalidation changes the notification revision, not the last good quote.
    return a.row.sequence ? a.row.sequence : a.revision;
}

// MarketTime carries time of day only. Compare with the local Eastern clock at
// receipt, then charge transit time against the same monotonic freshness budget.
inline int market_ms(const std::string& time) {
    if (!market::valid_market_time(time)) return -1;
    const auto pair = [&](size_t i) { return 10 * (time[i]-'0') + (time[i+1]-'0'); };
    return ((pair(0)*60 + pair(3))*60 + pair(6))*1000 + pair(9)*10 + time[11]-'0';
}
inline bool time_valid(const market::Row& row, int now_ms, int window_ms = 0) {
    const int stamp = market_ms(row.market_time);
    return stamp >= window_ms && stamp <= now_ms && now_ms - stamp <= static_cast<int>(kFreshMs);
}

// Receipt and rejection fences share this budget. Not a dispatch check.
inline bool receipt_valid(int stamp, int receipt_ms) {
    return stamp >= 0 && receipt_ms >= 0 && stamp - receipt_ms <= kReceiveLeadMs &&
           receipt_ms - stamp <= static_cast<int>(kFreshMs);
}

inline bool identical_quote(const market::Row& a, const market::Row& b) {
    return a.symbol == b.symbol && a.side == b.side && a.mmid == b.mmid && a.size == b.size &&
        a.auction == b.auction && a.continuous == b.continuous && a.paired == b.paired &&
        a.capture_utc == b.capture_utc && a.market_time == b.market_time &&
        a.auction_type == b.auction_type && a.auction_status == b.auction_status;
}

inline const char* parse_wire(const std::string& line, market::Row& row, std::string& error,
                              market::WireStats* stats = nullptr, bool board = false) {
    if (line.size()>8192 || std::any_of(line.begin(),line.end(),[](unsigned char ch){
        return (ch<32 && ch!='\r' && ch!='\t') || ch>126;
    })) { error="Invalid wire record"; return "invalid_wire_record"; }
    if (!market::parse(line,row,error,board ? market::ParseMode::board : market::ParseMode::realtime,stats))
        return error==market::kWrongMessage ? "not_imbalance" : "parse_failed";
    if ((board || row.mmid=="A") && market::amex_display(row.symbol,row.mmid)) return nullptr;
    if (row.mmid!="N" && row.mmid!="Q") { error="Unsupported auction venue"; return "unsupported_market"; }
    return nullptr;
}

// Read only the identity of a rejected line. Never salvage price, direction
// or volume. Scan the entire line for ambiguous keys, even after a bad field.
inline market::Row rejected_identity(const std::string& line, std::vector<market::Row>* alternatives = nullptr,
                                     bool board = false) {
    market::Row id;
    bool time_seen = false, ambiguous = false, q = false, n = false, a = false;
    bool message_seen = false, imbalance_seen = false, nyse_source = false;
    std::unordered_set<std::string> symbols;
    const auto known_symbol = [board](const std::string& value) {
        return market::valid_symbol(value) || (board && market::display_only_symbol(value));
    };
    size_t pos = 0;
    while (pos < line.size()) {
        const size_t end = line.find(',', pos);
        const auto part = market::trim(line.substr(pos, end - pos));
        const size_t split = part.find('=');
        const auto raw_key = market::trim(part.substr(0, split));
        const auto key = market::wire_key(raw_key);
        if (key == "Symbol" || key == "Mmid" || key == "Source" || key == "MarketTime" || key == "Message") {
            // This line has already failed parsing. Matching copies identify
            // what to quarantine, never a price or side to trade.
            auto value = split == std::string::npos ? std::string{} : market::trim(part.substr(split + 1));
            if (key == "MarketTime") {
                // Once ambiguous, no later occurrence can restore the stamp.
                if (!time_seen) { id.market_time = value; time_seen = true; }
                else if (id.market_time != value) id.market_time.clear();
            } else if (key == "Message") {
                message_seen = true;
                imbalance_seen = imbalance_seen || market::imbalance_message(value);
            } else {
                if (key == "Source") {
                    nyse_source = nyse_source || value == "NYSE";
                    value = market::source_mmid(value);
                }
                auto& field = key == "Symbol" ? id.symbol : id.mmid;
                if (value.empty() || (!field.empty() && value != field)) ambiguous = true;
                if (alternatives && key == "Symbol" && known_symbol(value)) symbols.insert(value);
                if (key == "Mmid" || key == "Source") {
                    q = q || value == "Q";
                    n = n || value == "N";
                    a = a || value == "A";
                }
                field = value;
            }
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    // Ignore unrelated traffic. A conflicting second tag cannot hide a
    // rejected imbalance correction, regardless of the order of the tags.
    if (message_seen && !imbalance_seen) return {};
    if (!market::valid_market_time(id.market_time)) id.market_time.clear();
    if (ambiguous) {
        // No unique identity, hence no quote. For catalog runs revoke only
        // explicitly named, listing-compatible pairs; never infer a venue.
        if (alternatives) for (const auto& symbol : symbols) {
            id.symbol = symbol;
            for (const auto venue : {"Q", "N", "A"}) {
                if (*venue == 'Q' ? !q : *venue == 'N' ? !n : !(a || (!board && nyse_source))) continue;
                id.mmid = venue;
                if (!catalog_venue(id).empty() || (board && market::amex_display(symbol,venue)))
                    alternatives->push_back(id);
            }
        }
        return {};
    }
    if (!board && nyse_source && market::amex_display(id.symbol,id.mmid)) id.mmid = "A";
    if (!known_symbol(id.symbol) ||
        (id.mmid != "Q" && id.mmid != "N" && !market::amex_display(id.symbol,id.mmid))) return {};
    return id;
}

class FeedRows {
public:
    // Set before the producer starts. Standalone preview and custom templates
    // can display explicit auction venues distinct from the listing.
    bool catalog_only = false;
    bool board_only = false;
    // Installed only by run() before its single producer starts. No thread
    // reads a mutable strategy, a ledger or a balance from this pointer.
    std::atomic<const Plan*> active_plan{nullptr};
    std::function<void(const market::Row&, unsigned long long, bool)> display;
    // Optional nonblocking socket probe, installed before starting the reader.
    std::function<bool()> queue_clear;
    // One producer. A failed or interrupted batch never opens the gate again.
    // Do not hold the feed lock over parsing, audit writes or UI callbacks.
    void begin_packet(trade_audit::Log* packet_log = nullptr) {
        std::lock_guard<std::mutex> lock(mutex_);
        packet_log_ = packet_log;
        packet_start_ = revision_;
        processing_ = true;
    }
    bool commit_packet() {
        // Single producer. Never let a delayed or short write expose a quote.
        if (packet_log_ && !packet_log_->finish_feed()) return false;
        packet_log_ = nullptr;
        std::lock_guard<std::mutex> lock(mutex_);
        processing_ = false;
        if (packet_start_ != revision_ || reselect_ || waiting_) changed_.notify_all();
        return true;
    }
    bool reject_wire(const std::string& line, const char* reason, ULONGLONG tick, int receipt_ms, market::Row& id,
                     trade_audit::Log* audit = nullptr, bool quiet_empty = false) {
        const std::string_view failure(reason);
        // Scan the entire datagram line, including bytes after embedded NULs.
        std::vector<market::Row> alternatives;
        id = failure == "parse_failed" || failure == "invalid_wire_record"
            ? rejected_identity(line, (catalog_only || board_only) ? &alternatives : nullptr, board_only) : market::Row{};
        if (alternatives.empty()) return quarantine(id, tick, receipt_ms, quiet_empty);
        for (auto& candidate : alternatives) {
            if (!quarantine(candidate, tick, receipt_ms, quiet_empty)) return false;
            if (audit && !audit->write("ambiguous_feed_identity", {{"symbol",candidate.symbol},
                    {"mmid",candidate.mmid},{"market_time",candidate.market_time},
                    {"invalidated_revision",std::to_string(candidate.sequence)}})) return false;
        }
        return true;
    }
private:
    bool accepts_listing(const market::Row& row) const {
        return !catalog_only || !catalog_venue(row).empty() ||
               (board_only && market::amex_display(row.symbol,row.mmid));
    }
    bool quarantine(market::Row& id, ULONGLONG tick, int receipt_ms, bool quiet_empty) {
        if (!id.symbol.empty() && accepts_listing(id)) {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = latest_.find(id.symbol);
            const bool same = found != latest_.end() && found->second.row.mmid == id.mmid;
            // A different venue's cached quote cannot suppress this venue's
            // rejection fence, and must not itself be revoked.
            if (!same || id.market_time.empty() || id.market_time >= found->second.row.market_time) {
                // Untrusted clocks revoke the current quote but cannot pin a
                // future high-water mark or keep valid later updates locked out.
                if (receipt_valid(market_ms(id.market_time), receipt_ms)) {
                    const auto key = id.mmid + id.symbol;
                    if (rejected_.size() >= 100000 && !rejected_.count(key)) return false;
                    auto& stamp = rejected_[key];
                    if (stamp < id.market_time) stamp = id.market_time;
                }
                if (same && found->second.usable) {
                    found->second.usable = false;
                    id.sequence = found->second.revision = ++revision_;
                    dirty_.insert(id.symbol);
                    if (!processing_) changed_.notify_one();
                }
            }
        }
        // Suppress only the empty notification, never a named revocation.
        if (display && (!quiet_empty || id.sequence)) display(id.sequence ? id : market::Row{}, tick, false);
        return true;
    }
public:
    bool ingest(market::Row row, ULONGLONG tick, trade_audit::Log* audit = nullptr,
                int receipt_ms = -1, ULONGLONG* usable_tick = nullptr) {
        if (usable_tick) *usable_tick = 0;
        // A board row passed directly to a strategy must not enter its cache.
        if (!board_only && row.symbol.find('+') != std::string::npos)
            return !audit || audit->write("feed_ignored", {{"reason", "display_only_symbol"}});
        // Never let an ineligible venue replace a valid catalog quote or
        // advance its clock in the symbol-keyed cache.
        if (!accepts_listing(row))
            return !audit || audit->write("feed_ignored", {{"symbol", row.symbol}, {"mmid", row.mmid},
                {"market_time", row.market_time}, {"reason", "catalog_venue_mismatch"}});
        const auto received = tick;
        const int stamp = market_ms(row.market_time);
        const int delta_ms = receipt_ms - stamp;
        const bool skew = receipt_ms >= 0 && !receipt_valid(stamp,receipt_ms);
        if (!skew && receipt_ms >= 0) {
            const auto delay = static_cast<ULONGLONG>((std::max)(0, delta_ms));
            if (delay > tick) return false;
            tick -= delay;
        }
        std::unique_lock<std::mutex> lock(mutex_);
        auto found = latest_.find(row.symbol);
        if (found == latest_.end() && latest_.size() == 100000) return false;
        const bool invalid = !market::valid_market_time(row.market_time);
        if (invalid || skew || (found != latest_.end() && row.market_time < found->second.row.market_time)) {
            // Quarantine the prior quote too. Retain the high-water mark on bad packets.
            const auto previous = found == latest_.end() ? std::string{} : found->second.row.market_time;
            if (found != latest_.end() && found->second.usable) {
                found->second.usable = false;
                found->second.revision = ++revision_;
                row.sequence = revision_; // Board retains this rank slot, not the bad price.
                dirty_.insert(row.symbol);
                if (!processing_) changed_.notify_one();
            }
            lock.unlock();
            if (display) display(row, tick, false);
            return !audit || audit->write("feed_ignored", {{"symbol", row.symbol},
                {"reason", invalid ? "invalid_market_time" : skew ? "market_time_outside_budget" : "market_time_regressed"},
                {"market_time", row.market_time}, {"previous_market_time", previous}});
        }
        if (!rejected_.empty()) {
            const auto bad = rejected_.find(row.mmid + row.symbol);
            if (bad != rejected_.end()) {
                if (row.market_time <= bad->second) {
                    lock.unlock();
                    return !audit || audit->write("feed_ignored", {{"symbol", row.symbol},
                        {"reason", "not_newer_than_rejected"}, {"market_time", row.market_time}});
                }
                rejected_.erase(bad);
            }
        }
        if (found != latest_.end() && row.market_time == found->second.row.market_time) {
            if (!found->second.usable) return true;
            tick = found->second.tick; // A duplicate timestamp cannot renew the freshness budget.
            // Never revive quarantined data, renew age, or invalidate a reserved identical candidate.
            if (identical_quote(row,found->second.row)) {
                if (usable_tick) *usable_tick = tick;
                return true;
            }
        }
        row.receipt_et_ms = receipt_ms;
        row.effective_tick = tick;
        // One UDP producer. Block old-quote authorization during slow audit I/O.
        pending_ = row.symbol;
        const auto next_revision = revision_ + 1;
        row.sequence = next_revision;
        lock.unlock();
        RankInputs inputs;
        if (const auto* active=active_plan.load(std::memory_order_acquire)) inputs.prepare(*active,row);
        if (audit && !audit->feed_update({{"revision", std::to_string(next_revision)},
            {"receipt_tick_ms", std::to_string(received)}, {"effective_tick_ms", std::to_string(tick)},
            {"receipt_et_ms",receipt_ms>=0 ? std::to_string(receipt_ms) : ""},
            {"time_delta_ms",receipt_ms>=0 ? std::to_string(delta_ms) : ""},
            {"symbol", row.symbol}, {"side", row.side},
                {"mmid", row.mmid}, {"volume", std::to_string(row.size)}, {"auction", trade_audit::number(row.auction)},
                {"continuous", trade_audit::number(row.continuous)}, {"paired", row.paired ? std::to_string(*row.paired) : ""},
                {"market_time", row.market_time}, {"type", row.auction_type}, {"status", row.auction_status}}, audit == packet_log_))
            return false;
        const auto symbol = row.symbol;
        lock.lock();
        pending_.clear();
        const auto published = latest_.insert_or_assign(found, symbol, Arrival{std::move(row), tick, ++revision_, true, inputs});
        dirty_.insert(symbol);
        if (!processing_) changed_.notify_one();
        lock.unlock();
        if (usable_tick) *usable_tick = tick;
        if (display) display(published->second.row, tick, true);
        return true;
    }

    // One strategy consumer owns a persistent snapshot. Only changed symbols cross the lock.
    bool copy_changed(size_t& seen, Arrivals& output, bool expiry = false) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (processing_ || (seen == revision_ && !reselect_ && !expiry)) return false;
        reselect_ = false;
        if (!seen) output = latest_;
        else for (const auto& symbol : dirty_) output.insert_or_assign(symbol, latest_.at(symbol));
        dirty_.clear();
        seen = revision_;
        return true;
    }

    void wait_for_change(size_t seen, ULONGLONG due = 0) {
        std::unique_lock<std::mutex> lock(mutex_);
        const auto now = GetTickCount64();
        const auto delay = due && due > now ? (std::min)(25ULL,due-now) : 25ULL;
        if (due && due <= now && !processing_) return;
        changed_.wait_for(lock, std::chrono::milliseconds(delay), [&] { return !processing_ && (seen != revision_ || reselect_); });
    }

    std::optional<Arrival> current_quote(const std::string& symbol) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!ready(lock)) return {};
        const auto found = latest_.find(symbol);
        if (pending_ == symbol || found == latest_.end() || !found->second.usable) return {};
        return found->second;
    }

    bool still_current(const Arrival& sample) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!ready(lock)) return false;
        const auto found = latest_.find(sample.row.symbol);
        return pending_ != sample.row.symbol && found != latest_.end() && found->second.usable && found->second.revision == sample.revision;
    }

    // Recheck membership against one locked view, using the same tie-breaks
    // and session boundary as selection. No sorting or I/O under this lock.
    const char* rank_issue(const Arrival& sample, const Plan& plan, size_t selected_revision,
                           size_t boundary, ULONGLONG minimum_tick, long long remaining,
                           bool reserved_wait=false) {
        using Clock=std::chrono::steady_clock;
        const auto deadline=reserved_wait ? Clock::now()+std::chrono::milliseconds(25) : Clock::time_point{};
        // A revision may change while checking a cache miss outside the lock.
        // Permit one complete rescan within the same budget, never a new claim.
        for (int scan=0;;++scan) {
            bool interrupted=false;
            const auto* issue=rank_once(sample,plan,selected_revision,boundary,minimum_tick,remaining,
                                        deadline,interrupted);
            if (!reserved_wait || !interrupted || scan || Clock::now()>=deadline) return issue;
        }
    }

private:
    const char* rank_once(const Arrival& sample, const Plan& plan, size_t selected_revision,
                          size_t boundary, ULONGLONG minimum_tick, long long remaining,
                          std::chrono::steady_clock::time_point deadline, bool& interrupted) {
        auto& symbols = selection_cache(plan);
        std::unique_lock<std::mutex> lock(mutex_);
        if (!ready(lock,deadline) || !pending_.empty()) return "rank_busy";
        const auto now = GetTickCount64();
        const auto found = latest_.find(sample.row.symbol);
        if (found == latest_.end() || !found->second.usable ||
            found->second.revision != sample.revision) return "quote_replaced";
        if (sample.tick < minimum_tick || last_quote_revision(found->second) <= boundary) return "before_window";
        if (sample.tick > now) return "clock_changed";
        if (now - sample.tick > kFreshMs) return "quote_stale";
        if (!plan.filter.top_n || !matches_venue(found->second.row,plan)) return "unverified_market";
        if (plan.budget_top && !within_budget(found->second.row,plan,remaining)) return "gross_notional_cap";
        if (selected_revision == revision_) return nullptr;
        const auto scan_revision = revision_;
        size_t ahead = 0;
        for (const auto& item : latest_) {
            const auto& a = item.second;
            if (last_quote_revision(a) <= boundary || symbol_blacklist::blocks(plan.blacklist, a.row.symbol)) continue;
            if (plan.fresh_top && (!a.usable || a.tick < minimum_tick || a.tick > now || now - a.tick > kFreshMs)) continue;
            auto match = symbols.lookup(a.row.symbol);
            if (!match) {
                const auto key = a.row.symbol;
                lock.unlock();
                match = symbols.contains(key);
                lock.lock();
                if (!ready(lock,deadline) || !pending_.empty()) return "rank_busy";
                if (revision_ != scan_revision) { interrupted=true; return "rank_busy"; }
            }
            if (*match && rank_values(a.row, plan) && market::rank_before(a.row, sample.row, plan.filter) &&
                (!plan.budget_top || within_budget(a.row,plan,remaining)) &&
                ++ahead >= plan.filter.top_n) return "rank_changed";
        }
        // A long scan can itself delay the producer acquiring this lock.
        if (queue_clear && !queue_clear()) {
            reselect_=true;
            interrupted=true;
            return "rank_busy";
        }
        return nullptr;
    }

public:
    bool in_top(const Arrival& sample, const Plan& plan, size_t selected_revision, size_t boundary,
                ULONGLONG minimum_tick) {
        return !rank_issue(sample,plan,selected_revision,boundary,minimum_tick,plan.max_dollars.units);
    }

    size_t revision() {
        std::lock_guard<std::mutex> lock(mutex_);
        return processing_ ? packet_start_ : revision_;
    }

    // A late segment must not rank the preceding segment's cached quotes,
    // even when it is the first selected window of the day.
    size_t window_boundary(const Plan& plan) { return plan.opening && !plan.second_period ? 0 : revision(); }

private:
    std::mutex mutex_;
    // Recheck after a short overlap with another datagram. On timeout fail
    // closed and revisit the snapshot even if that packet was all duplicates.
    bool ready(std::unique_lock<std::mutex>& lock, std::chrono::steady_clock::time_point deadline={}) {
        if (!processing_ && (!queue_clear || queue_clear())) return true;
        const bool reserved=deadline!=std::chrono::steady_clock::time_point{};
        if (!reserved) {
            if (reselect_) return false;
            deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(3);
        }
        waiting_ = true;
        const bool done = changed_.wait_until(lock, deadline, [&] {
            return !processing_ && (!queue_clear || queue_clear());
        });
        waiting_ = false;
        if (!done || (reserved && std::chrono::steady_clock::now()>deadline)) {
            reselect_ = true;
            return false;
        }
        return true;
    }
    trade_audit::Log* packet_log_ = nullptr; // Producer only, until commit.
    size_t packet_start_ = 0;
    bool processing_ = false, reselect_ = false, waiting_ = false;
    std::condition_variable changed_;
    std::unordered_set<std::string> dirty_;
    std::string pending_;
    Arrivals latest_;
    std::unordered_map<std::string, std::string> rejected_;
    size_t revision_ = 0;
};

inline const char* result_name(trading_desk::Result result) {
    using trading_desk::Result;
    switch (result) {
    case Result::accepted: return "accepted";
    case Result::rejected: return "rejected";
    case Result::duplicate: return "duplicate";
    case Result::cap_reached: return "cap_reached";
    case Result::blocked: return "blocked";
    case Result::storage_error: return "storage_error";
    case Result::unknown: return "unknown";
    }
    return "unexpected_result";
}

// Row evaluations, not orders or distinct symbols. A symbol can appear on
// many scans. Counts are diagnostic only and never authorize an entry.
struct EntrySkips {
    ULONGLONG budget=0, expiring=0, stale=0, outside=0, busy=0, replaced=0, unsent=0, stale_unsent=0;
    void observe(std::string_view reason) {
        if (reason=="gross_notional_cap" || reason=="entry_price_cap") ++budget;
        else if (reason=="quote_expiring") ++expiring;
        else if (reason=="quote_stale") ++stale;
        else if (reason=="rank_changed") ++outside;
        else if (reason=="rank_busy") ++busy;
        else if (reason=="quote_replaced") ++replaced;
    }
    ULONGLONG count() const { return budget+expiring+stale+outside+busy+replaced; }
    void show(std::ostream& out) const {
        out << "Entry skips (row checks): budget=" << budget << " near expiry=" << expiring
            << " stale=" << stale << " outside Top N=" << outside << " rank busy=" << busy
            << " replaced=" << replaced << '\n' << std::flush;
    }
};

class Runner {
public:
    EntrySkips skips;
    long long remaining_units() const { return remaining_; }
    // A working DAY entry is not a terminal IOC. Return to the run loop
    // after each tracked order, even if more ranks are eligible right now.
    std::function<void(const Plan&,const live_order::Ticket&,const std::string&,const std::string&,int,
                       const auction_exit::ExecutionTimes&)> track_day;
    std::function<void(const live_order::Ticket&)> rejected_entry;
    bool entries_stopped = false;
    std::function<int()> execution_clock;
    auction_exit::FillTolerance fill_tolerance{};
    ULONGLONG minimum_tick = 0;
    execution_timing::Sample last;
    std::string last_symbol;
    long long last_selection_us = 0;
    size_t last_stale = 0;
    Runner(const Plan& plan, const std::string& user)
        : plan_(&plan), user_(user), remaining_(plan.max_dollars.units) { prepare_forms(plan); }

    // Preserve the ranked set, but skip prior claims before any gateway or exit
    // preflight. Never import older orders into this run's watches or fill totals.
    void retain_claims(const trading_ledger::Snapshot& saved) {
        for (const auto& claim : saved.records) attempted_.insert(claim.symbol);
    }

    ULONGLONG next_expiry = 0;
    bool capped() const {
        return entries_stopped || attempts_ >= (plan_->opening ? plan_->settings.opening_cap : plan_->settings.closing_cap);
    }
    std::deque<auction_exit::Watch> watches;
    // Called only on termination. A failed audit must not suppress a position warning.
    bool pending_reported = false;
    void report_pending(std::ostream& out) {
        if (pending_reported) return;
        for (const auto& w : watches)
            out << "POSITION REVIEW: " << w.entry.symbol << " / exit " << w.order
                << " unresolved. Check PPro8 orders and positions now.\n" << std::flush;
        pending_reported = true;
    }
    // Run before stack unwinding destroys the watch list or the current ticket.
    // Never let an audit failure replace the original exception or mask the alert.
    struct ReviewOnError {
        Runner& runner;
        std::ostream& out;
        trade_audit::Log* audit;
        const std::string* possible_entry = nullptr;
        int depth = std::uncaught_exceptions();
        ~ReviewOnError() noexcept {
            if (std::uncaught_exceptions() <= depth || runner.pending_reported) return;
            try {
                if (possible_entry)
                    out << "POSITION REVIEW: " << *possible_entry
                        << " / Entry or auction exit interrupted. Check PPro8 orders and positions now.\n" << std::flush;
                runner.report_pending(out);
            } catch (...) {}
            if (!audit) return;
            try {
                if (possible_entry)
                    audit->write("position_review_required", {{"symbol", *possible_entry},
                        {"detail", "dispatch_exception"}}, true);
                for (const auto& w : runner.watches)
                    audit->write("position_review_required", {{"symbol", w.entry.symbol}, {"order", w.order},
                        {"detail", "tracking_exception"}}, true);
            } catch (...) {}
        }
    };
    static void show_exit(const auction_exit::Watch& watch, std::ostream& out) {
        out << (watch.flat ? "EXIT FLAT: " : watch.state == 4 ? "EXIT PARTIAL: " : "EXIT WAITING: ")
            << watch.entry.symbol << " / remaining: " << watch.remaining << " / order: " << watch.order
            << '\n' << std::flush;
    }

    template<class Exchange>
    bool poll_exit(Exchange& exchange, const std::string& day, std::ostream& out, trade_audit::Log& audit,
                   trading_ledger::Ledger* ledger = nullptr) {
        if (watches.empty()) return true;
        ReviewOnError review{*this, out, &audit};
        auto& w = watches.front();
        const int state = trading_desk::checked_state(exchange(trading_desk::state_path(w.order)), w.order, w.request, w.entry.symbol);
        const auto previous = w.remaining;
        std::string detail;
        const bool ok = (!ledger || !state || ledger->observe_state(trading_ledger::Session::closing,
            w.entry.symbol,w.order,day,state,detail)) && auction_exit::reconcile(w, state, day, exchange, detail, ledger);
        if (!ok || previous != w.remaining) {
            if (!audit.write("exit_check", {{"symbol", w.entry.symbol}, {"order", w.order}, {"detail", detail},
                    {"fill_tolerance_ms",std::to_string(w.times.tolerance.maximum())},
                    {"fill_early_ms",std::to_string(w.times.tolerance.early_ms)},
                    {"fill_late_ms",std::to_string(w.times.tolerance.late_ms)},
                    {"remaining", ok ? std::to_string(w.remaining) : "unknown"}}, true)) return false;
            if (!ok) { out << w.entry.symbol << " / " << detail << '\n' << std::flush; return false; }
            show_exit(w, out);
        }
        if (!w.flat) watches.push_back(std::move(w));
        watches.pop_front();
        return true;
    }

    void start_session(const Plan& plan) {
        // The saved caps are per auction, not per time slice. Claims and the
        // gross budget span the whole run; only a change of auction resets attempts.
        if (plan_->opening != plan.opening) attempts_ = 0;
        plan_ = &plan;
        prepare_forms(plan);
        priority_deadline_ = 0;
        next_expiry = 0;
    }

    // The live backend is supplied by the application. Tests use an isolated exchange.
    template<class Connect, class Eligible>
    bool process(const Arrivals& arrivals, trading_ledger::Ledger& ledger, const std::string& day, Connect connect,
                 Eligible ineligible, std::ostream& out, trade_audit::Log* audit = nullptr, size_t revision = 0,
                 size_t after_revision = 0, const std::function<bool()>& exit_allowed = {}) {
        const Plan& session = *plan_;
#ifndef IMBALANCE_HISTORICAL_FIXTURES
        if ((session.fill_limits() || session.any_exits()) && !track_day) return false;
#endif
        if (capped()) return true;
        next_expiry = 0;
        const auto cap = session.opening ? session.settings.opening_cap : session.settings.closing_cap;
        const auto selection_start = std::chrono::steady_clock::now();
        auto& symbols = selection_cache(session);
        auto& ranked = rank_scratch_;
        ranked.clear();
        ranked.reserve(arrivals.size());
        size_t blacklist_excluded = 0, stale = 0, prior = 0, freshness = 0, symbol_filter = 0, values = 0;
        size_t budget_excluded = 0, invalid_price = 0;
        const auto now = GetTickCount64();
        for (const auto& item : arrivals) {
            const auto& arrival = item.second;
            if (after_revision && last_quote_revision(arrival) <= after_revision) { ++prior; continue; }
            if (symbol_blacklist::blocks(session.blacklist, arrival.row.symbol)) { ++blacklist_excluded; continue; }
            const bool expired = !arrival.usable || now < arrival.tick || now - arrival.tick > kFreshMs;
            if (expired) ++stale;
            if (session.fresh_top && (expired || arrival.tick < minimum_tick)) { ++freshness; continue; }
            if (!symbols.contains(arrival.row.symbol)) { ++symbol_filter; continue; }
            if (!arrival.matches_values(session)) { ++values; continue; }
            if (session.budget_top) {
                const auto cost=arrival.fits(session,remaining_);
                if (cost==Budget::invalid) { ++invalid_price; continue; }
                if (cost==Budget::over) { ++budget_excluded; continue; }
            }
            ranked.push_back(&arrival);
        }
        skips.budget += budget_excluded;
        const size_t keep = (std::min)(ranked.size(), session.filter.top_n);
        std::partial_sort(ranked.begin(), ranked.begin() + keep, ranked.end(),
            [&](const Arrival* a, const Arrival* b) { return market::rank_before(a->row, b->row, session.filter); });
        const auto below_top = ranked.size() - keep;
        ranked.resize(keep);
        if (session.fresh_top) {
            for (const auto* a : ranked) {
                const auto expiry = a->tick + kFreshMs + 1;
                if (!next_expiry || next_expiry > expiry) next_expiry = expiry;
            }
        }
        const auto selection_us = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - selection_start).count();
        last_selection_us = selection_us;
        last_stale = stale;
        const auto selection = std::to_string(++selection_);
        if (audit && !audit->write("selection", {{"selection", selection}, {"revision", std::to_string(revision)},
                {"window_id",session.window_id()},{"strategy",std::to_string(session.strategy_index)},
                {"session", session.opening ? "open" : "close"}, {"rows", std::to_string(arrivals.size())},
                {"rank_us", std::to_string(selection_us)}, {"stale", std::to_string(stale)},
                {"ranked", std::to_string(ranked.size())},
                {"prior_session_excluded", std::to_string(prior)},
                {"freshness_excluded", std::to_string(freshness)},
                {"symbol_filter_excluded", std::to_string(symbol_filter)},
                {"value_filter_excluded", std::to_string(values)},
                {"budget_excluded", std::to_string(budget_excluded)},
                {"invalid_entry_price", std::to_string(invalid_price)},
                {"below_top_n", std::to_string(below_top)},
                {"blacklist_excluded", std::to_string(blacklist_excluded)}})) return false;
        // Only coalesce consecutive skips in one selection. Flush before any
        // candidate/claim so a failed write still blocks dispatch.
        std::string skip_symbols, skip_reason;
        size_t first_rank = 0, skip_count = 0;
        const auto flush_skips = [&] {
            if (!skip_count) return true;
            const bool single = skip_count == 1;
            const bool ok = audit->write(single ? "candidate_skipped" : "candidates_skipped",
                {{"selection", selection}, {"rank", std::to_string(first_rank)},
                 {"count", std::to_string(skip_count)}, {single ? "symbol" : "symbols", skip_symbols},
                 {"reason", skip_reason}});
            skip_count = 0;
            skip_symbols.clear();
            return ok;
        };
        // Yield to the event loop, not Sleep: keep processing exits and stops.
        // Repeated quotes must not keep pushing the priority deadline forward.
        const auto hold_rank = [&](const char* reason) {
            if (std::string_view(reason) == "fill_poll_due") {
                next_expiry = GetTickCount64();
                return true;
            }
            if (std::string_view(reason) != "await_market_time") return false;
            const auto tick = GetTickCount64();
            if (!priority_deadline_) priority_deadline_ = tick + kReceiveLeadMs;
            if (tick >= priority_deadline_) return false;
            if (!next_expiry || priority_deadline_ < next_expiry) next_expiry = priority_deadline_;
            return true;
        };
        // Once a window opens, admission needs slack both before connecting
        // and again immediately before reserving. Never extend a quote.
        const auto admission = [&](const Arrival& quote) -> const char* {
            // The live validator also samples ET. Single-argument validators
            // (offline fixtures) may operate on a synthetic quote timeline.
            if constexpr (std::is_invocable_v<Eligible,const Arrival&,bool>) {
                if (const auto* issue=ineligible(quote,true)) return issue;
            } else if (const auto* issue=ineligible(quote)) return issue;
            if (minimum_tick && !entry_headroom(quote.tick,GetTickCount64())) return "quote_expiring";
            return nullptr;
        };
        for (size_t index = 0; index < ranked.size(); ++index) {
            const auto& arrival = *ranked[index];
            const auto& row = arrival.row;
            const auto skip = [&](const char* reason) {
                skips.observe(reason);
                if (!audit) return true;
                const bool separate = row.symbol.empty() || row.symbol.find(',') != std::string::npos;
                if (skip_count && (separate || skip_reason != reason) && !flush_skips()) return false;
                if (!skip_count) { first_rank = index + 1; skip_reason = reason; }
                else skip_symbols += ',';
                skip_symbols += row.symbol;
                ++skip_count;
                return (!separate && skip_count < 128) || flush_skips();
            };
            if (attempts_ >= cap) return skip("attempt_cap_reached") && flush_skips();
            const char* reason = !arrival.usable ? "invalid_market_time" :
                attempted_.count(row.symbol) ? "already_attempted" : admission(arrival);
            if (reason) {
                if (!skip(reason)) return false;
                if (hold_rank(reason)) return flush_skips();
                continue;
            }
            const auto* scoped = plan_for(session,row);
            if (!scoped) return false;
            const Plan& plan = *scoped;
            live_order::Ticket ticket;
            long long units = 0;
            if (!make_entry_ticket(row, session, user_, ticket, units)) {
                if (!skip("invalid_limit_or_ticket")) return false;
                continue;
            }
            if (plan.max_price_units && units > *plan.max_price_units) {
                if (!skip("entry_price_cap")) return false;
                continue;
            }
            if (plan.settings.shares > remaining_ / units) {
                if (!skip("gross_notional_cap")) return false;
                continue;
            }
            std::string exit_limit;
            if (const char* invalid = exit_price(row, plan, exit_limit)) {
                if (!skip(invalid)) return false;
                continue;
            }
            using trading_desk::Result;
            if (!flush_skips()) return false;
            const auto rank = std::to_string(index + 1);
            const auto attempt = std::to_string(++decision_);
            if (audit && !audit->write("order_candidate", {{"attempt", attempt}, {"selection", selection},
                {"window_id",plan.window_id()},{"strategy",std::to_string(plan.strategy_index)},
                {"entry_order_type",entry_label(plan)},
                {"rank", rank}, {"revision", std::to_string(arrival.revision)}, {"symbol", ticket.symbol},
                {"market_time",row.market_time}, {"mmid",row.mmid},
                {"quote_age_at_scan_ms",arrival.tick<=now ? std::to_string(now-arrival.tick) : ""},
                {"auction",trade_audit::number(row.auction)}, {"continuous",trade_audit::number(row.continuous)},
                {"imbalance_size",std::to_string(row.size)},
                {"side", ticket.side}, {"shares", ticket.shares}, {"limit", ticket.price},
                {"template", ticket.order_name}, {"venue",plan.filter.market}, {"entry_route",plan.entry_route},
                {"remaining_notional_1e8", std::to_string(remaining_)}})) return false;
            std::string error;
            const char* changed_before_claim = nullptr;
            std::optional<Result> exit_result;
            std::string exit_error;
            std::optional<long long> confirmed;
            bool entry_may_have_sent = false;
            // Set only by an entry guard with positive evidence of zero
            // request bytes. A socket failure, unknown or exit never qualifies.
            const char* unsent_reason = nullptr;
            const auto recoverable = [](const char* reason) -> const char* {
                if (!reason) return nullptr;
                const std::string_view why(reason);
                return why=="quote_stale" || why=="rank_changed" || why=="rank_busy" ||
                       why=="quote_replaced" ? reason : nullptr;
            };
            ReviewOnError review{*this, out, audit};
            auction_exit::Watch watch;
            execution_timing::Sample timing;
            timing.received=row.received_us;
            if (row.received_us && row.parsed_us>=row.received_us) timing.parse=row.parsed_us-row.received_us;
            timing.rank=selection_us;
            const auto dispatch = [&](auto& gateway, auto verify_peer) {
                changed_before_claim = admission(arrival);
                if (changed_before_claim) return Result::blocked;
                ULONGLONG exit_deadline = 0;
                const auto exit_time_ok = [&] {
                    if (!exit_allowed || !exit_allowed() || (audit && !audit->good())) return false;
                    const auto now = GetTickCount64();
                    return (!exit_deadline || now < exit_deadline) &&
                        (!plan.exit.limit() || (now >= arrival.tick && now - arrival.tick <= kFreshMs));
                };
                const auto verify_exit = [&] { return verify_peer() && exit_time_ok(); };
                bool exit_leg = false;
                auction_exit::ExecutionTimes times{execution_clock};
                if (plan.exit.enabled()) times.tolerance = fill_tolerance;
                auto recorded_gateway = [&](const std::string& target) -> order_acceptance::Reply {
                    const bool submission = target.compare(0, 14, "/ExecuteOrder?") == 0;
                    const auto started = GetTickCount64();
                    const bool logged = !audit || audit->write("gateway_request",
                        {{"attempt", attempt}, {"target", target}, {"leg",exit_leg?"exit":"entry"},
                         {"symbol",ticket.symbol}}, submission);
                    if (submission) {
                        const auto* blocked = !logged ? "audit_write_failed" : exit_leg
                            ? (verify_exit() ? nullptr : "exit_window_or_identity_changed") : ineligible(arrival);
                        if (blocked) {
                            if (!exit_leg) unsent_reason = recoverable(blocked);
                            if (audit) audit->write("gateway_not_sent", {{"attempt", attempt}, {"reason", blocked},
                                {"leg",exit_leg?"exit":"entry"}, {"symbol",ticket.symbol}}, true);
                            return {0, false, {}, true};
                        }
                    }
                    if (submission && !exit_leg) {
                        entry_may_have_sent = true;
                        if (plan.exit.enabled()) review.possible_entry = &ticket.symbol;
                    }
                    const auto dispatched=execution_timing::now();
                    const char* first_byte_block = nullptr;
                    const std::function<bool()> first_byte = [&] {
                        first_byte_block = nullptr;
                        if (plan.exit.enabled() && !exit_time_ok()) first_byte_block = "exit_time_or_run_changed";
                        else if (!exit_leg) {
                            if constexpr (std::is_invocable_v<Eligible,const Arrival&,bool,bool>)
                                first_byte_block=ineligible(arrival,false,true);
                            else first_byte_block=ineligible(arrival);
                        }
                        if (first_byte_block) return false;
                        if (!plan.exit.enabled() || times.start(exit_leg)) return true;
                        first_byte_block = "execution_clock_invalid";
                        return false;
                    };
                    auto reply = [&] {
                        if constexpr (std::is_invocable_v<decltype(gateway), const std::string&, const std::function<bool()>&>) {
                            if (submission) return gateway(target, first_byte);
                        }
                        return gateway(target);
                    }();
                    const auto call_us=execution_timing::now()-dispatched;
                    if (times.now && target.compare(0,17,"/GetTransactions?") == 0)
                        reply.transactions_et_ms = times.now();
                    if (submission && !exit_leg && reply.definitely_unsent) {
                        entry_may_have_sent = false;
                        review.possible_entry = nullptr;
                        unsent_reason = recoverable(first_byte_block);
                    }
                    if (!audit) return reply;
                    const auto elapsed = GetTickCount64() - started;
                    const auto request = submission ? live_order::identifier(reply, "RequestID") : "";
                    const bool get_order = target.compare(0, 16, "/GetOrderNumber?") == 0;
                    const auto number = get_order ? live_order::identifier(reply, "OrderNumber") : "";
                    const int guard_ms = exit_leg ? times.exit : times.entry;
                    audit->write("gateway_reply", {{"attempt", attempt}, {"target", target},
                        {"symbol",ticket.symbol},
                        {"definitely_unsent",reply.definitely_unsent?"true":"false"},
                        {"first_byte_block",first_byte_block ? first_byte_block : ""},
                        {"call_us",std::to_string(call_us)}, {"leg",exit_leg?"exit":"entry"},
                        {"first_byte_guard_et_ms",submission && guard_ms >= 0 ? std::to_string(guard_ms) : ""},
                        {"fill_tolerance_ms",std::to_string(times.tolerance.maximum())},
                        {"fill_early_ms",std::to_string(times.tolerance.early_ms)},
                        {"fill_late_ms",std::to_string(times.tolerance.late_ms)},
                        {"transactions_received_et_ms",reply.transactions_et_ms ? std::to_string(*reply.transactions_et_ms) : ""},
                        {"status", std::to_string(reply.status)}, {"framed", reply.framed ? "true" : "false"},
                        {"elapsed_ms", std::to_string(elapsed)}, {"request_id", request},
                        {"order_number", number}, {"body", reply.body}});
                    return reply;
                };
                if (plan.exit.enabled()) {
                    if (!verify_exit() || !auction_exit::no_working_order(recorded_gateway(
                        auction_exit::query("GetOpenOrders", user_)), ticket.symbol)) {
                        error = "Cannot rule out working orders before entry in auction-exit mode.";
                        return Result::blocked;
                    }
                    const auto held = auction_exit::position(recorded_gateway(auction_exit::query("GetOpenPositions", user_)),
                                                            user_, ticket.symbol);
                    if (!held || held->shares != 0) {
                        error = "Cannot verify a flat starting position before entry in auction-exit mode.";
                        return Result::blocked;
                    }
                    // The two account queries can outlive the selected quote.
                    changed_before_claim = admission(arrival);
                    if (changed_before_claim) return Result::blocked;
                }
                std::string accepted_order, accepted_request;
                int entry_state = 0;
                const auto entry_result = trading_desk::dispatch(ledger, ticket, day, recorded_gateway, [&] {
                    const auto* blocked = verify_peer() ? ineligible(arrival) : "gateway_identity_changed";
                    unsent_reason = recoverable(blocked);
                    if (blocked && audit) audit->write("dispatch_blocked", {{"attempt", attempt}, {"reason", blocked}}, true);
                    return !blocked && (!audit || audit->good()) && (!plan.exit.enabled() || verify_exit());
                }, error, &accepted_order, &entry_state, &accepted_request, &forms_);
                if (timing.entry_sent && timing.reply>=0)
                    timing.followup=execution_timing::now()-timing.entry_sent-timing.reply;
                if (track_day && entry_result == Result::accepted) {
                    track_day(plan,ticket,accepted_order,accepted_request,entry_state,times);
                    review.possible_entry = nullptr;
                } else if (plan.exit.enabled() && entry_result == Result::accepted) {
                    const auto exit_start=execution_timing::now();
                    exit_leg = true;
                    exit_deadline = GetTickCount64() + auction_exit::kConfirmationMs;
                    exit_result = auction_exit::after_entry(plan.exit, ticket, accepted_order, exit_limit,
                        ledger, day, recorded_gateway, verify_exit, exit_error, &confirmed, &watch, entry_state, exit_deadline,
                        accepted_request, times);
                    timing.exit_check=execution_timing::now()-exit_start;
                    // Retain the accepted leg before either result write can fail.
                    if (*exit_result == Result::accepted && confirmed && *confirmed > 0 && !watch.flat)
                        watches.push_back(watch);
                    if (*exit_result == Result::accepted) review.possible_entry = nullptr;
                }
                if (entry_result == Result::rejected) review.possible_entry = nullptr;
                return entry_result;
            };
            const auto flow_start=execution_timing::now();
            const auto result = [&] {
                execution_timing::Scope scope(timing);
                return connect(dispatch,error,attempt);
            }();
            timing.total=execution_timing::now()-flow_start;
            last=timing;
            last_symbol=ticket.symbol;
            if (plan.exit.enabled() && entry_may_have_sent &&
                (result == Result::unknown || result == Result::storage_error ||
                 (result == Result::accepted && !track_day && (!exit_result || *exit_result != Result::accepted)))) {
                const std::string qty = confirmed ? std::to_string(*confirmed) : "unverified";
                const std::string detail = exit_error.empty() ? error : exit_error;
                out << "POSITION REVIEW: " << ticket.symbol << " / confirmed entry shares: " << qty
                    << " / " << detail << " / Check orders and positions in PPro8 now.\n" << std::flush;
                if (audit) audit->write("position_review_required", {{"symbol", ticket.symbol}, {"attempt",attempt},
                    {"confirmed_shares", qty}, {"detail", detail}}, true);
            }
            if (changed_before_claim) {
                if (audit && !audit->write("dispatch_blocked",
                        {{"attempt", attempt}, {"reason", changed_before_claim}})) return false;
                if (!skip(changed_before_claim)) return false;
                if (hold_rank(changed_before_claim)) return flush_skips();
                continue;
            }
            attempted_.insert(row.symbol);
            // Yield for a fresh selection only after a durably blocked, zero-byte
            // entry. Never release the claim, the attempt or an uncertain send.
            const bool skipped_entry = result == Result::blocked && unsent_reason &&
                !entry_may_have_sent && !exit_result;
            const bool expired_entry = skipped_entry && std::string_view(unsent_reason)=="quote_stale";
            if (result != Result::duplicate) {
                ++attempts_;
                if (!skipped_entry) remaining_ -= units * plan.settings.shares;
            }
            if (expired_entry) error = "Quote expired before send. Same-day claim retained.";
            else if (skipped_entry) error = std::string(unsent_reason)+" before send. Same-day claim retained.";
            out << "AUTO LIVE: " << ticket.symbol << ' ' << ticket.side << ' ' << ticket.shares
                << ' ' << entry_label(plan) << " @ " << ticket.price << " / " << error << '\n'
                << "ORDER BUDGET LEFT: $" << format_usd(remaining_,true) << " / $"
                << format_usd(session.max_dollars.units,true) << '\n' << std::flush;
            if (audit && !audit->write("order_result", {{"attempt", attempt}, {"symbol", ticket.symbol},
                    {"window_id",plan.window_id()},{"strategy",std::to_string(plan.strategy_index)},
                    {"entry_order_type",entry_label(plan)},
                    {"feed_us",execution_timing::value(timing.parse)},{"rank_us",execution_timing::value(timing.rank)},
                    {"validation_us",execution_timing::value(timing.pre_check)},{"ledger_us",execution_timing::value(timing.pre_ledger)},
                    {"dispatch_us",execution_timing::value(timing.dispatch)},{"gateway_us",execution_timing::value(timing.reply)},
                    {"post_reply_us",execution_timing::value(timing.followup)},{"exit_flow_us",execution_timing::value(timing.exit_check)},
                    {"number_reads",std::to_string(timing.number_reads)},{"state_reads",std::to_string(timing.state_reads)},
                    {"lookup_pauses",std::to_string(timing.lookup_pauses)},{"lookup_pause_us",std::to_string(timing.lookup_pause_us)},
                    {"pre_table_us",std::to_string(timing.pre_table_us)},{"pre_tables",std::to_string(timing.pre_tables)},
                    {"table_us",std::to_string(timing.table_us)},{"tables",std::to_string(timing.table_count)},
                    {"peer_us",std::to_string(timing.peer)},{"peer_calls",std::to_string(timing.peer_count)},
                    {"flow_us",std::to_string(timing.total)},{"all_ledger_us",std::to_string(timing.ledger)},
                    {"stale_unsent",expired_entry?"true":"false"},
                    {"unsent_reason",skipped_entry?unsent_reason:""},
                    {"remaining_usd",format_usd(remaining_,true)},
                    {"result", result_name(result)}, {"detail", error}}, true)) {
                report_pending(out);
                return false;
            }
            if (skipped_entry) {
                if (audit && !audit->good()) return false;
                ++skips.unsent;
                if (expired_entry) ++skips.stale_unsent;
                skips.observe(unsent_reason);
                out << (expired_entry ? "QUOTE EXPIRED: " : "ENTRY SKIPPED: ") << ticket.symbol
                    << " / Not sent. Day claim kept. Checking other symbols.\n" << std::flush;
                next_expiry = GetTickCount64();
                return flush_skips();
            }
            if (exit_result) {
                out << "AUCTION EXIT: " << ticket.symbol << " / " << exit_error << '\n' << std::flush;
                if (*exit_result == Result::accepted && confirmed && *confirmed > 0) {
                    show_exit(watch, out);
                }
                if (audit && !audit->write("auction_exit_result", {{"attempt", attempt}, {"symbol", ticket.symbol},
                    {"result", result_name(*exit_result)}, {"detail", exit_error}}, true)) {
                    report_pending(out);
                    return false;
                }
                if (*exit_result != Result::accepted) return false;
            }
            if (result != Result::accepted && result != Result::rejected && result != Result::duplicate) return false;
            if (result == Result::rejected && rejected_entry) rejected_entry(ticket);
            // Do not continue down a snapshot captured before a blocking order
            // lookup, even on a rejection and even with budget ranking off.
            if ((track_day || session.budget_top) && result != Result::duplicate) {
                next_expiry = GetTickCount64();
                return flush_skips();
            }
        }
        priority_deadline_ = 0;
        return flush_skips();
    }

private:
    live_order::EntryForms forms_;
    std::vector<const Arrival*> rank_scratch_;
    void prepare_forms(const Plan& plan) {
        forms_ = {};
        for (const auto& leg : by_market(plan)) {
            forms_.add(leg.buy,leg.settings.shares);
            forms_.add(leg.sell,leg.settings.shares);
        }
    }
    const Plan* plan_;
    const std::string user_; // Own the bound identity even if the caller passed a temporary.
    long long remaining_;
    long long attempts_ = 0;
    ULONGLONG priority_deadline_ = 0;
    unsigned long long selection_ = 0, decision_ = 0;
    std::unordered_set<std::string> attempted_;
};

} // namespace auto_live
