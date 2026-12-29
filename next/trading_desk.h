#pragma once

#include "live_order_protocol.h"
#include <functional>

namespace trading_desk {

using namespace trading_ledger;
using order_acceptance::Result;

inline std::string order_number_path(const std::string& request) {
    return "/GetOrderNumber?requestid=" + order_acceptance::encode(request);
}

inline std::string state_path(const std::string& order) {
    return "/GetOrderState?ordernumber=" + order_acceptance::encode(order);
}

// Axiom 0.54 returns the state as attributes:
// <OrderState state="3" description="Accepted" fillCount="0" />
// 1 Holding, 2 Pending, 3 Accepted, 4 Part Filled, 5 Part Cancelled,
// 6 Multi Filled, 7 Filled, 8 Cancelled, 9 Rejected, 10 Junked (left for review).
inline int xml_state(std::string_view body) {
    const auto text = market::trim(std::string(live_order::xml_response_content(body)));
    size_t at = 0;
    const auto field = [&](std::string_view lead, std::string& value) {
        if (text.compare(at, lead.size(), lead) != 0) return false;
        at += lead.size();
        const auto end = text.find('"', at);
        if (end == std::string::npos) return false;
        value = text.substr(at, end - at);
        at = end + 1;
        return value.find_first_of("<>&") == std::string::npos;
    };
    std::string state, description, fills;
    long long count = 0;
    if (!field("<OrderState state=\"", state) || !field(" description=\"", description) ||
        !field(" fillCount=\"", fills) || text.compare(at, std::string::npos, " />") != 0 ||
        description.empty() || !market::integer(fills, count) || count < 0) return 0;
    if (state.size() != 1 || state[0] < '1' || state[0] > '9') return 0;
    static constexpr const char* names[] = {"", "Holding", "Pending", "Accepted", "Part Filled",
        "Part Cancelled", "Multi Filled", "Filled", "Cancelled", "Rejected"};
    const int code = state[0] - '0';
    // A conflicting description or evidence of fills on a no-fill state is
    // not authority to continue. Actual quantities come from the reports.
    if (description != names[code] || (count > 0) != (code >= 4 && code <= 7)) return 0;
    return code;
}

inline int state_code(const order_acceptance::Reply& reply, const std::string& order, const std::string& request,
                      const std::string& symbol = {}) {
    if (!reply.framed || reply.status != 200 || reply.definitely_unsent || reply.size_limit) return 0;
    const int json = order_acceptance::order_state_code(reply, order, request, symbol);
    if (json != 0) return json;
    auto xml = live_order::literal_value(reply.body, "OrderState");
    if (xml.empty()) xml = live_order::xml_response_content(reply.body);
    if (xml.size() == 1 && xml[0] >= '1' && xml[0] <= '9') return xml[0] - '0';
    return xml_state(reply.body);
}

inline bool has_known_order(int state) { return state >= 3 && state <= 9; }

using order_acceptance::conflicting_lookup;

inline int checked_state(const order_acceptance::Reply& reply, const std::string& order,
                         const std::string& request, const std::string& symbol) {
    const int code = state_code(reply,order,request,symbol);
    return !code && reply.framed && reply.status == 200 ? kInvalidReport : code;
}

// PPro8 learns the order number only after its own round trip (80 ms on 16 Dec)
// and the order is accepted later still (200 ms). Repeat the two read-only
// lookups for a short time. Never repeat ExecuteOrder.
constexpr ULONGLONG kLookupMs = 3000;
constexpr DWORD kLookupPauseMs = 20;
inline bool number_not_ready(const order_acceptance::Reply& reply, const std::string& request) {
    return reply.framed && !reply.definitely_unsent && !reply.size_limit && reply.status == 400 &&
        trading_ledger::valid_trade_id(request) && reply.body ==
        "<Response><Success>false</Success><Content></Content><Errors><Error>Invalid value for parameter requestid: " +
        request + ", order number was not found</Error></Errors></Response>";
}

// All callers use one ledger per exact user within this installation. A single
// session key ensures per-symbol deduplication across the entire Eastern day.
template<class Exchange, class VerifyDispatch>
Result dispatch_path(Ledger& ledger, Session session, const std::string& symbol, const std::string& target,
                     const std::string& day, Exchange& exchange, VerifyDispatch verify,
                     std::string& error, std::string* accepted_order = nullptr, int* observed = nullptr,
                     std::string* accepted_request = nullptr) {
    if (ledger.active_day() != day) { error = "Review the Eastern trading date before continuing"; return Result::blocked; }
    switch (ledger.reserve(session, symbol, 100000, day, error)) {
    case ReserveResult::duplicate: return Result::duplicate;
    case ReserveResult::cap_reached: return Result::cap_reached;
    case ReserveResult::unresolved: return Result::blocked;
    case ReserveResult::error: return Result::storage_error;
    case ReserveResult::reserved: break;
    }
    auto finish = [&](State state, Result result, std::string detail) {
        if (!ledger.finish(session, symbol, state, day, error)) {
            error += "; check PPro8 before resuming";
            return Result::storage_error;
        }
        error = detail;
        return result;
    };
    if (!verify()) return finish(State::blocked, Result::blocked, "Identity or trading date changed before send");
    const auto receipt = exchange(target);
    if (receipt.definitely_unsent)
        return finish(State::blocked, Result::blocked, "Confirmed not sent. Same-day claim retained.");
    std::string hint;
    int receipt_state = 0, lookup_state = 0;
    const auto request = live_order::identifier(receipt, "RequestID", {}, symbol, &hint, &receipt_state);
    if (request.empty()) return finish(State::unknown, Result::unknown, "No confirmed request receipt. Check PPro8; do not resend.");
    if (!ledger.remember_reference(session, symbol, false, request, day, error, hint, receipt_state))
        return finish(State::unknown, Result::unknown, "Cannot record the request reference safely. Check PPro8; do not resend.");
    const live_order::LookupBudget budget(kLookupMs);
    const bool entry_lookup=session==Session::opening;
    const auto number_query = order_number_path(request);
    order_acceptance::Reply lookup;
    do {
        if (budget.expired()) break;
        if (entry_lookup && execution_timing::active) ++execution_timing::active->number_reads;
        lookup = exchange(number_query);
    } while (number_not_ready(lookup, request) && budget.pause(kLookupPauseMs,entry_lookup));
    const auto order = live_order::identifier(lookup, "OrderNumber", request, symbol,nullptr,&lookup_state);
    if (order.empty() && conflicting_lookup(lookup,request,symbol)) {
        ledger.invalid_lookup(session,symbol,request,day,error);
        return ledger.snapshot().available ? Result::unknown : Result::storage_error;
    }
    if (order.empty())
        return finish(State::unknown, Result::unknown, "Order number unconfirmed. Use status or check PPro8; do not resend.");
    if (!ledger.remember_reference(session, symbol, true, order, day, error, {}, lookup_state))
        return finish(State::unknown, Result::unknown, error);
    const auto state_query = state_path(order);
    int state = 0;
    do {
        if (budget.expired()) break;
        if (entry_lookup && execution_timing::active) ++execution_timing::active->state_reads;
        state = checked_state(exchange(state_query), order, request, symbol);
        if (state != 1 && state != 2) break;
        // Never let later polling hide a regression from earlier fill evidence.
        if (regressed(receipt_state,state) || regressed(lookup_state,state)) break;
    } while (budget.pause(kLookupPauseMs,entry_lookup));
    if (observed) *observed = state;
    if (state && !ledger.observe_state(session,symbol,order,day,state,error))
        return ledger.snapshot().available ? Result::unknown : Result::storage_error;
    if (budget.expired())
        return finish(State::unknown, Result::unknown, "Order lookup timed out. Check PPro8; do not resend.");
    if (state == 9) return finish(State::rejected, Result::rejected, "Order rejected; today's symbol claim retained.");
    if (!has_known_order(state))
        return finish(State::unknown, Result::unknown, "Order state unconfirmed. Use status or check PPro8; do not resend.");
    const auto result = finish(State::accepted, Result::accepted, "Order identified; use status to check fills and open quantity.");
    if (result == Result::accepted && accepted_order) *accepted_order = order;
    if (result == Result::accepted && accepted_request) *accepted_request = request;
    return result;
}

template<class Exchange, class VerifyDispatch>
Result dispatch(Ledger& ledger, const live_order::Ticket& ticket, const std::string& day,
                Exchange& exchange, VerifyDispatch verify, std::string& error,
                std::string* accepted_order = nullptr, int* observed = nullptr, std::string* accepted_request = nullptr,
                const live_order::EntryForms* forms = nullptr) {
    if (!live_order::valid_ticket(ticket, error)) return Result::blocked;
    // This overload always reserves the entry leg. Auction exits use
    // dispatch_path with Session::closing after position verification.
    std::istringstream words(live_order::ascii_lower(ticket.order_name));
    for (std::string word; words >> word;) {
        if (word=="loo" || word=="loc" || word=="moo" || word=="moc") {
            error="Auction orders are for exits only.";
            return Result::blocked;
        }
    }
    const auto path = forms ? forms->path(ticket) : live_order::execute_path(ticket);
    return dispatch_path(ledger, Session::opening, ticket.symbol, path, day,
                         exchange, verify, error, accepted_order, observed, accepted_request);
}

inline bool matches_snapshot(const Snapshot& snapshot, const Record& record, const std::string& day) {
    if (!snapshot.available || snapshot.day != day || !valid_day(day)) return false;
    for (const auto& current : snapshot.records)
        if (current.session == record.session && current.symbol == record.symbol)
            return current.request_id == record.request_id && current.order_number == record.order_number &&
                current.state == record.state && current.cancel_pending == record.cancel_pending &&
                current.cancel_final_state == record.cancel_final_state &&
                current.cancel_observation == record.cancel_observation &&
                current.terminal_state == record.terminal_state && current.receipt_order == record.receipt_order &&
                current.partial == record.partial && current.conflict_state == record.conflict_state;
    return false;
}

// Manual reconciliation only. No query by an ID from a different trading day.
inline bool resolve_prior_cancel(Ledger& ledger, const Record& record, const std::string& day,
    const std::string& today, int terminal, std::string& error) {
    if (!valid_day(today) || day >= today || !record.cancel_pending || record.order_number.empty() ||
        !matches_snapshot(ledger.snapshot(),record,day)) {
        error = "No matching prior-day pending cancel";
        return false;
    }
    return ledger.finish_cancel(record.session,record.symbol,record.order_number,day,terminal,error);
}

template<class Exchange>
int sync(Ledger& ledger, Record record, const std::string& ledger_day, const std::string& today,
    Exchange& exchange, std::string& error, const std::function<bool()>& same_day = {}) {
    error.clear();
    const auto current = [&] {
        if (ledger_day == today && ledger.active_day() == ledger_day && (!same_day || same_day())) return true;
        error = "Trading day mismatch. Check original-day orders, fills and positions independently. No automatic reconciliation.";
        return false;
    };
    if (!current()) return 0;
    if (!matches_snapshot(ledger.snapshot(),record,ledger_day)) { error = "Stale ledger record"; return 0; }
    if (record.conflict_state) { error = "Conflicting states require independent manual review"; return 0; }
    if (record.order_number.empty() && record.state == State::unknown && !record.request_id.empty()) {
        int lookup_state = 0;
        const auto lookup = exchange(order_number_path(record.request_id));
        record.order_number = live_order::identifier(lookup, "OrderNumber",
            record.request_id, record.symbol, nullptr, &lookup_state);
        if (!current()) return 0;
        if (record.order_number.empty() && conflicting_lookup(lookup,record.request_id,record.symbol)) {
            ledger.invalid_lookup(record.session,record.symbol,record.request_id,ledger_day,error);
            return 0;
        }
        if (record.order_number.empty()) { error = "Order number still unconfirmed"; return 0; }
        if (!ledger.remember_reference(record.session, record.symbol, true, record.order_number, ledger_day,
                                       error, {}, lookup_state)) return 0;
    }
    if (record.order_number.empty()) { error = "No verified order number; check PPro8 directly"; return 0; }
    if (!current()) return 0;
    const int state = checked_state(exchange(state_path(record.order_number)), record.order_number, record.request_id, record.symbol);
    if (!current()) return 0;
    if (state && !ledger.observe_state(record.session,record.symbol,record.order_number,ledger_day,state,error)) return 0;
    if (!has_known_order(state)) { error = "Order state still unconfirmed"; return 0; }
    if (record.state == State::unknown && !ledger.reconcile(record.session, record.symbol,
        state == 9 ? State::rejected : State::accepted, ledger_day, error)) return 0;
    if (record.cancel_pending && state >= 5 && !ledger.finish_cancel(record.session, record.symbol,
        record.order_number, ledger_day, state, error)) return 0;
    return state;
}

} // namespace trading_desk
