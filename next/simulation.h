#pragma once

#include "market.h"
#include <array>
#include <charconv>
#include <unordered_set>

namespace simulation {

enum class Session { opening = 0, closing = 1 };
enum class Status { accepted, rejected, cancelled, flattened };

struct Settings {
    long long shares = 100;
    long long opening_cap = 5;
    long long closing_cap = 5;
    double cushion_pct = 0;
    double cushion_abs = 0;
    int route = 0;
};

struct Order {
    std::string symbol;
    std::string side;
    Session session;
    Status status;
    long long shares;
    double price;
    int route;
    size_t strategy;
};

struct RunReport {
    size_t accepted = 0;
    size_t rejected = 0;
    size_t already_attempted = 0;
    size_t invalid_quote = 0;
    bool cap_reached = false;
};

inline bool valid_cushion(const Settings& settings) {
    return std::isfinite(settings.cushion_pct) && settings.cushion_pct >= 0 && settings.cushion_pct < 100 &&
        std::isfinite(settings.cushion_abs) && settings.cushion_abs >= 0 && settings.cushion_abs < 1000000;
}

inline bool valid_settings(const Settings& settings, std::string& error) {
    if (!valid_cushion(settings)) {
        error = "Cushion must be 0 to <100% and $0 to <$1000000. Fixed cushion must be below the reference.";
        return false;
    }
    if (settings.shares < 1 || settings.shares > 1000000000LL ||
        settings.opening_cap < 1 || settings.opening_cap > 100000 ||
        settings.closing_cap < 1 || settings.closing_cap > 100000 ||
        settings.route < 0 || settings.route > 2) {
        error = "Invalid shares, caps, cushion or order type";
        return false;
    }
    return true;
}

// Work from the shortest decimal that round-trips each input. Binary
// multiplication plus a constant epsilon can move a limit by a full cent.
struct Decimal {
    char digits[350]{};
    int count = 0, scale = 0;

    explicit Decimal(double value) {
        if (value == 0) return;
        char text[350];
        const auto end = std::to_chars(text,text+sizeof(text),value,std::chars_format::fixed);
        if (end.ec != std::errc{}) return;
        for (auto p = end.ptr; p != text;) {
            if (*--p == '.') scale = count;
            else digits[count++] = static_cast<char>(*p - '0');
        }
        while (count && !digits[count-1]) --count;
    }
};

inline long long limit_cents(const Decimal& base, const Decimal& adjustment, bool percent, bool buy,
                             bool inward = false) {
    // Up to 324 fractional places per double. In cents, the percentage
    // adjustment is simply base * percent; the fixed one is dollars * 100.
    const int places = (std::max)(base.scale,adjustment.scale + (percent ? base.scale : 0));
    int sum[680];
    const int end = places + 12; // inputs are bounded to $1M and <100%.
    std::fill_n(sum,end,0);
    const int sign = buy ? 1 : -1;
    for (int i = 0; i < base.count; ++i)
        sum[places + 2 - base.scale + i] += base.digits[i];
    for (int j = 0; j < adjustment.count; ++j) {
        const int k = places - adjustment.scale + j;
        if (percent) {
            for (int i = 0; i < base.count; ++i)
                sum[k - base.scale + i] += sign * base.digits[i] * adjustment.digits[j];
        } else sum[k + 2] += sign * adjustment.digits[j];
    }
    // Carry/borrow only the fractional cents. A buy rounds up if any
    // remainder survives; a sell keeps the floor.
    bool fraction = false;
    for (int i = 0; i < places; ++i) {
        const int digit = (sum[i] % 10 + 10) % 10;
        sum[i+1] += (sum[i] - digit) / 10;
        fraction |= digit != 0;
    }
    long long cents = 0;
    for (int i = end - 1; i >= places; --i) cents = cents * 10 + sum[i];
    return cents + ((buy != inward) && fraction ? 1 : 0);
}

enum class CushionRule { wider, live_entry };

inline bool price_for(const market::Row& row, const Settings& settings, double& out,
                      CushionRule rule = CushionRule::wider, double max_entry_pct = 0) {
    if (!std::isfinite(max_entry_pct) || max_entry_pct < 0 || max_entry_pct >= 100) return false;
    if (!valid_cushion(settings) || !row.auction || !std::isfinite(*row.auction) ||
        *row.auction <= 0 || *row.auction > 1000000 || settings.cushion_abs >= *row.auction ||
        (row.side != "B" && row.side != "S")) return false;
    const bool buy = row.side == "B";
    const double base = *row.auction;
    if (settings.cushion_pct == 0 && settings.cushion_abs == 0) {
        if (base < 0.01) return false;
        out = base;
        return true;
    }
    const Decimal reference(base), pct(settings.cushion_pct), fixed(settings.cushion_abs);
    if (!reference.count || (!pct.count && settings.cushion_pct) ||
        (!fixed.count && settings.cushion_abs)) return false;
    auto cents = pct.count ? limit_cents(reference,pct,true,buy) : limit_cents(reference,fixed,false,buy);
    if (pct.count && fixed.count) {
        const auto alternative = limit_cents(reference,fixed,false,buy);
        // Never turn a previously unsafe rounded quote into permission to trade.
        const auto wide = buy ? (std::max)(cents,alternative) : (std::min)(cents,alternative);
        const auto wide_price = static_cast<double>(wide) / 100.0;
        if (wide_price < 0.01 || wide_price > 1000000 || wide_price >= 2.0 * base) return false;
        // Paper and live entries use the nearer independently rounded limit.
        // Exit prices retain the wider cushion.
        cents = rule == CushionRule::wider ? wide :
            buy ? (std::min)(cents,alternative) : (std::max)(cents,alternative);
    }
    if (rule == CushionRule::live_entry && max_entry_pct > 0) {
        // Compare the actual cent-rounded price to the exact decimal bound.
        // Round the bound inward, never widen or silently clip the ticket.
        const Decimal cap(max_entry_pct);
        if (!cap.count) return false;
        const auto bound = limit_cents(reference,cap,true,buy,true);
        if (buy ? cents > bound : cents < bound) return false;
    }
    const double result = static_cast<double>(cents) / 100.0;
    // Rounding must never turn an invalid limit into an executable penny order.
    if (result < 0.01 || result > 1000000 || result >= 2.0 * base) return false;
    out = result;
    return true;
}

struct ExitLimits {
    double sell_long;
    double buy_to_cover;
};

inline std::optional<ExitLimits> preview_exit_limits(double reference, const Settings& strategy,
                                                      std::optional<double> aggressive_pct) {
    if (!valid_cushion(strategy) || !std::isfinite(reference) || reference <= 0 ||
        (aggressive_pct && (!std::isfinite(*aggressive_pct) || *aggressive_pct <= 0 || *aggressive_pct >= 100)))
        return std::nullopt;
    auto settings = strategy;
    if (aggressive_pct) settings.cushion_pct = (std::max)(settings.cushion_pct, *aggressive_pct);
    market::Row quote;
    quote.auction = reference;
    ExitLimits limits{};
    quote.side = "S";
    if (!price_for(quote, settings, limits.sell_long)) return std::nullopt;
    quote.side = "B";
    if (!price_for(quote, settings, limits.buy_to_cover) ||
        limits.sell_long > reference || limits.buy_to_cover < reference) return std::nullopt;
    return limits;
}

// Shared paper/replay gate. Price-only previews and exit calculations do not
// require an imbalance volume. A simulated *entry* does, just like Live.
inline bool simulated_entry(const market::Row& row,const Settings& settings,double& price) {
    if (row.size<=0 || row.symbol.size()>16 || !market::valid_symbol(row.symbol) ||
        !market::primary_listing(row.symbol,row.mmid) ||
        !price_for(row,settings,price,CushionRule::live_entry)) return false;
    // Never silently round an unadjusted auction price to fit the wire.
    constexpr double scale=100000000.0;
    return static_cast<double>(std::llround(price*scale))/scale==price;
}

class Engine {
public:
    bool run(const std::vector<market::Row>& rows, const market::Filter& filter,
             Session session, const Settings& settings, size_t strategy,
             RunReport& report, std::string& error) {
        report = {};
        if (!valid_settings(settings, error)) return false;
        const size_t index = static_cast<size_t>(session);
        const long long cap = session == Session::opening ? settings.opening_cap : settings.closing_cap;
        if (attempts_[index] > cap) {
            error = "Cap is lower than simulated attempt count";
            return false;
        }
        for (const auto& row : market::select(rows, filter)) {
            if (attempted_.count(row.symbol)) { ++report.already_attempted; continue; }
            if (attempts_[index] >= cap) { report.cap_reached = true; break; }
            double price = 0;
            if (!simulated_entry(row, settings, price)) { ++report.invalid_quote; continue; }
            attempted_.insert(row.symbol);
            ++attempts_[index];
            const bool rejected = row.symbol.compare(0, 3, "REJ") == 0;
            orders_.push_back({row.symbol, row.side, session,
                               rejected ? Status::rejected : Status::accepted,
                               settings.shares, price, settings.route, strategy});
            if (!rejected) {
                ++accepted_[index];
                ++report.accepted;
            } else {
                ++report.rejected;
            }
        }
        error.clear();
        return true;
    }

    void cancel_filtered(const std::vector<market::Row>& rows, const market::Filter& filter,
                         size_t strategy) {
        std::unordered_map<std::string, const market::Row*> current;
        for (const auto& row : rows) current[row.symbol] = &row;
        for (Order& order : orders_) {
            if (order.status != Status::accepted || order.strategy != strategy) continue;
            const auto it = current.find(order.symbol);
            if (it != current.end() && !market::matches(*it->second, filter))
                order.status = Status::cancelled;
        }
    }

    void flatten(Session session) {
        for (Order& order : orders_)
            if (order.session == session && order.status == Status::accepted)
                order.status = Status::flattened;
    }

    void reset() {
        orders_.clear();
        attempted_.clear();
        attempts_.fill(0);
        accepted_.fill(0);
    }

    long long accepted(Session session) const { return accepted_[static_cast<size_t>(session)]; }
    long long attempts(Session session) const { return attempts_[static_cast<size_t>(session)]; }
    const std::vector<Order>& orders() const { return orders_; }

private:
    // One scratch run represents one simulated trading day until reset.
    std::unordered_set<std::string> attempted_;
    std::array<long long, 2> attempts_{};
    std::array<long long, 2> accepted_{};
    std::vector<Order> orders_;
};

} // namespace simulation
