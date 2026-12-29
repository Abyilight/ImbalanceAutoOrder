#pragma once
#include "trading_desk.h"

// Only for synthetic replay and isolated fixtures. Not included in the live applications.
namespace trading_desk {
template<class Exchange, class VerifyDispatch>
int cancel(Ledger& ledger, const Record& record, const std::string& day,
           Exchange& exchange, VerifyDispatch verify, std::string& error) {
    if (record.state != State::accepted || !valid_trade_id(record.order_number) || record.cancel_pending ||
        record.cancel_final_state != 0 || record.terminal_state || record.conflict_state ||
        !matches_snapshot(ledger.snapshot(),record,day)) {
        error = "No eligible owned order; never repeat a pending or completed cancel";
        return 0;
    }
    const auto current_day = [&] {
        if (ledger.active_day() == day && verify()) return true;
        error = "Trading date changed or unavailable. Verify original-day orders and fills; never repeat a pending cancel.";
        return false;
    };
    if (!current_day()) return 0;
    const int current = checked_state(exchange(state_path(record.order_number)), record.order_number, record.request_id, record.symbol);
    if (!current_day()) return 0;
    if (current && !ledger.observe_state(record.session,record.symbol,record.order_number,day,current,error)) return 0;
    if (current >= 5) {
        error = "Already terminal; no cancel sent"; return current;
    }
    if (current != 3 && current != 4) { error = "Cannot confirm open order; no cancel sent"; return 0; }
    if (!ledger.begin_cancel(record.session, record.symbol, record.order_number, day, error)) return 0;
    if (!current_day()) return 0;
    const auto receipt = exchange("/CancelOrder?type=ordernumber&ordernumber=" + order_acceptance::encode(record.order_number));
    if (!current_day()) return 0;
    int echo = order_acceptance::cancel_echo(receipt,record);
    if (receipt.framed && receipt.status == 200) {
        const auto raw = market::trim(receipt.body);
        if (raw.find("<OrderState>") == 0)
            echo = checked_state(receipt,record.order_number,record.request_id,record.symbol);
        else if (raw.find("<OrderNumber>") == 0 &&
                 live_order::literal_value(raw,"OrderNumber") != record.order_number)
            echo = kInvalidReport;
        else if ((raw.find("<RequestID>") == 0 || raw.find("<RequestId>") == 0) &&
                 live_order::identifier(receipt,"RequestID") != record.request_id)
            echo = kInvalidReport;
    }
    if (echo && !ledger.observe_state(record.session,record.symbol,record.order_number,day,echo,error,true)) return 0;
    const int final = checked_state(exchange(state_path(record.order_number)), record.order_number, record.request_id, record.symbol);
    if (!current_day()) return 0;
    if (final && final < 5 && !ledger.observe_state(record.session,record.symbol,record.order_number,day,final,error))
        return 0;
    if (final < 5) { error = "Cancel unconfirmed; check status, never resend"; return final; }
    if (!ledger.finish_cancel(record.session, record.symbol, record.order_number, day, final, error)) return 0;
    error = "Terminal state confirmed; check PPro8 for any fills";
    return final;
}

} // namespace trading_desk
