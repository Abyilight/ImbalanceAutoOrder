#pragma once

#include "auction_exit.h"

namespace fill_totals {

struct Entry {
    live_order::Ticket ticket;
    std::string order, request;
};

struct Totals {
    long long units = 0, shares = 0, symbols = 0;
};

// A complete GetTransactions snapshot, never a sum of successive polls.
// The caller retains all accepted tickets for the run, including closed ones.
class Tracker {
    struct Line {
        std::wstring stamp, side;
        long long price, shares;
        bool filled;
    };
    struct Order {
        std::string request, symbol, side;
        long long ordered = 0, shares = 0;
        std::map<long long,Line> lines;
    };
    using Book = std::map<std::wstring,Order>;
    Book book_;
    std::string user_, day_;
    std::wstring account_;

    // Units of 1e-8 USD. Do not round a binary float or use the limit price.
    static bool price_units(std::wstring_view value, long long& result) {
        if (value.empty() || value.size() > 32 || value.front() == L'.' || value.back() == L'.') return false;
        long long price = 0;
        int decimals = -1;
        for (const wchar_t c : value) {
            if (c == L'.' && decimals < 0) { decimals = 0; continue; }
            if (c < L'0' || c > L'9') return false;
            if (decimals >= 0 && ++decimals > 8) {
                if (c != L'0') return false;
                continue;
            }
            const int digit = c - L'0';
            if (price > (LLONG_MAX - digit) / 10) return false;
            price = price * 10 + digit;
        }
        for (int i = (std::max)(decimals, 0); i < 8; ++i) {
            if (price > LLONG_MAX / 10) return false;
            price *= 10;
        }
        result = price;
        return price > 0;
    }

    static bool covers(const Book& current, const Book& previous) {
        for (const auto& [number, old] : previous) {
            const auto found = current.find(number);
            if (found == current.end()) return false;
            const auto& now = found->second;
            if (now.request != old.request || now.symbol != old.symbol ||
                now.side != old.side || now.ordered != old.ordered) return false;
            for (const auto& [position, before] : old.lines) {
                const auto line = now.lines.find(position);
                if (line == now.lines.end()) return false;
                const auto& after = line->second;
                if (after.stamp != before.stamp || after.side != before.side ||
                    after.price != before.price || after.shares < before.shares ||
                    (before.filled && (!after.filled || before.shares != after.shares))) return false;
            }
        }
        return true;
    }

public:
    long long shares_for(const std::string& order) const {
        const auto found = book_.find(auction_exit::wide(order));
        return found == book_.end() ? 0 : found->second.shares;
    }

    long long units_for(const std::string& order) const {
        const auto found=book_.find(auction_exit::wide(order));
        if (found==book_.end()) return 0;
        long long total=0;
        // read() already verified every positive term and the full run sum.
        for (const auto& line : found->second.lines) total+=line.second.price*line.second.shares;
        return total;
    }

    // On failure neither the last verified history nor totals changes.
    // Only a complete, otherwise valid snapshot can yield a lower bound
    // for stop/cancel after an execution conflict. Never use it to exit.
    bool read(const order_acceptance::Reply& reply, const std::string& user, const std::string& day,
              const std::vector<Entry>& entries, Totals& totals, bool* unreadable=nullptr,
              const char** detail=nullptr,
              const std::function<bool(size_t,long long)>& contradicts={},
              std::optional<Totals>* uncontested=nullptr,
              const std::function<const auction_exit::ExecutionTimes*(size_t)>& timing={}) {
        // Transport/format unavailability is distinct from evidence that
        // conflicts with an order, trader, account or previously seen fill.
        if (unreadable) *unreadable=false;
        if (detail) *detail=nullptr;
        if (uncontested) uncontested->reset();
        const auto fail = [&](const char* code, bool retryable=false) {
            if (detail) *detail=code;
            if (unreadable) *unreadable=retryable;
            return false;
        };
        using auction_exit::wide;
        if (!trading_ledger::valid_order_reference(user) || !trading_ledger::valid_day(day) ||
            (!user_.empty() && (user != user_ || day != day_))) return fail("tracking_identity");
        if (reply.definitely_unsent || reply.foreign_order || reply.link_issue!=order_acceptance::LinkIssue::none)
            return fail("report_source");
        auction_exit::Xml document;
        bool shadow=false;
        if (!auction_exit::parse_xml(reply, document, &shadow)) {
            if (shadow) return fail("report_shadow");
            return fail("transactions_unavailable",
                        reply.size_limit || !reply.framed || reply.status==200 || reply.status>=500);
        }
        const auto* root = auction_exit::content(document);
        if (!root || root->name != L"Trader" || !root->text.empty()) return fail("report_root");
        if (root->attribute(L"name") != wide(user)) return fail("trader_mismatch");
        auto date = wide(day);
        date.erase(std::remove(date.begin(), date.end(), L'-'), date.end());
        Book current;
        std::set<std::wstring> requests;
        std::set<std::string> symbols;
        for (const auto& e : entries) {
            const auto& t = e.ticket;
            long long quantity = 0;
            if (t.user != user || !live_order::valid_order_symbol(t.symbol) ||
                (t.side != "buy" && t.side != "short") ||
                !auction_exit::positive(wide(t.shares),quantity) ||
                !trading_ledger::valid_trade_id(e.order) || !trading_ledger::valid_trade_id(e.request) ||
                !requests.insert(wide(e.request)).second || !symbols.insert(t.symbol).second ||
                !current.emplace(wide(e.order),Order{e.request,t.symbol,t.side,quantity,0,{}}).second)
                return fail("tracking_ticket");
        }
        Totals next;
        auto account = account_;
        // Defer a format error ONLY for an identifiable unrelated leaf.
        // Scan the entire report: a later conflict always takes precedence.
        const char* unrelated=nullptr;
        for (const auto& region : root->children) {
            if (region.name != L"Region" || !region.text.empty()) return fail("report_region");
            for (const auto& row : region.children) {
                const auto order = row.attribute(L"OrderNumber");
                if (!row.children.empty()) return fail("nested_transaction");
                const auto found = current.find(order);
                const char* shape = row.name!=L"Transaction" || !row.text.empty() ? "row_not_transaction" : nullptr;
                // RequestID may be absent. A conflicting echo (including one on
                // another order) cannot be silently ignored as unrelated activity.
                for (const auto& [key,value] : row.attributes) {
                    if (!_wcsicmp(auction_exit::local_name(key),L"OrderNumber") && key!=L"OrderNumber")
                        return fail("report_shadow");
                    if (!_wcsicmp(auction_exit::local_name(key), L"RequestID")) {
                        if (key.find(L':') != key.npos || (found == current.end()
                            ? requests.count(value) != 0 : value != wide(found->second.request)))
                            return fail("request_conflict");
                    }
                    if (!_wcsicmp(auction_exit::local_name(key), L"Price") && key != L"Price")
                        shape="price_field_format";
                }
                if (!trading_ledger::valid_trade_id(order)) {
                    // With no usable order number, require two independent
                    // non-matching keys. Never guess from a missing field.
                    const auto symbol=row.attribute(L"Symbol");
                    std::string key;
                    for (const auto ch : symbol) {
                        if (ch>127) return fail("order_number_format");
                        key.push_back(static_cast<char>(ch));
                    }
                    if (!trading_ledger::valid_trade_id(row.attribute(L"RequestID")) ||
                        !live_order::valid_order_symbol(key) || symbols.count(key))
                        return fail("order_number_format");
                    shape="order_number_format";
                }
                if (found == current.end()) {
                    if (!unrelated) unrelated=shape;
                    continue;
                }
                if (shape) return fail(shape);
                auto& owned = found->second;
                const auto stamp = row.attribute(L"MarketDateTime");
                const auto side = row.attribute(L"Side");
                const auto state = row.attribute(L"OrderState");
                const auto owner = row.attribute(L"Account");
                long long shares = 0, price = 0, position = 0;
                if (region.attribute(L"id") != L"1" || row.attribute(L"Symbol") != wide(owned.symbol) ||
                    (owned.side == "buy" ? side != L"B" : side != L"S" && side != L"T") ||
                    (state != L"Filled" && state != L"Partially Filled")) return fail("owned_order");
                if (!auction_exit::usd_execution(row,region) || !auction_exit::valid_account(owner) ||
                    (!account.empty() && owner != account)) return fail("owned_account_currency");
                if (!auction_exit::execution_time(stamp,date)) return fail("owned_time");
                if (!auction_exit::positive(row.attribute(L"Shares"),shares) ||
                    shares > owned.ordered - owned.shares || shares > LLONG_MAX - next.shares)
                    return fail("owned_shares");
                if (!price_units(row.attribute(L"Price"),price) || price > (LLONG_MAX - next.units) / shares)
                    return fail("owned_price");
                if (!auction_exit::positive(row.attribute(L"Position"),position) ||
                    !owned.lines.emplace(position,Line{stamp,side,price,shares,state == L"Filled"}).second)
                    return fail("owned_position");
                account = owner;
                if (!owned.shares) ++next.symbols;
                owned.shares += shares;
                next.shares += shares;
                next.units += price * shares;
            }
        }
        if (!covers(current, book_)) return fail("fill_history_regression");
        const char* conflict=nullptr;
        if (contradicts || timing) for (size_t i=0;i<entries.size();++i) {
            const auto& order=current.at(wide(entries[i].order));
            const auto* times=timing ? timing(i) : nullptr;
            if (times && !times->covers_live(order.lines,false,reply.transactions_et_ms.value_or(-1)))
                conflict="fill_time_conflict";
            else if (contradicts && contradicts(i,order.shares)) conflict="state_fill_conflict";
            else continue;
            // One entry per symbol was required above. Every term is
            // nonnegative and was included once in the checked sum.
            if (order.shares) --next.symbols;
            next.shares-=order.shares;
            for (const auto& line:order.lines) next.units-=line.second.price*line.second.shares;
        }
        if (conflict) {
            if (!unrelated && uncontested) *uncontested=next;
            return fail(conflict);
        }
        if (unrelated) return fail(unrelated,true);
        user_ = user;
        day_ = day;
        account_ = std::move(account);
        book_ = std::move(current);
        totals = next;
        return true;
    }
};

} // namespace fill_totals
