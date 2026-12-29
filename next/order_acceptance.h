#pragma once

#include "simulation.h"
#include "trading_ledger.h"

#include <locale>
#include <map>

// PProAPI response helpers and isolated order/cancel acceptance workflows.
// Live code reuses the parsing helpers, not the mock workflows.
namespace order_acceptance {

// Transport unavailability is not interchangeable with a failed identity check.
// Only the read-only, passive monitor can recover from a verified connect failure.
enum class LinkIssue { none, connect, listener, peer, environment, identity };

struct Reply {
    unsigned status = 0;
    bool framed = false;
    std::string body;
    // Empty replies are ambiguous unless a local guard or transport proves zero bytes.
    bool definitely_unsent = false;
    bool size_limit = false; // Incomplete transport, not evidence of an order conflict.
    std::optional<int> transactions_et_ms{}; // Captured before writing a potentially large audit record.
    bool foreign_order = false; // Unverified ownership of a qualified order number in any envelope.
    LinkIssue link_issue = LinkIssue::none;
};

// Accept only the small JSON subset used by the candidate gateway fixtures.
// Unsupported encodings and ambiguous envelopes fail closed, not as rejections.
struct Json {
    enum class Kind { object, text, integer, boolean, null_value };
    Kind kind = Kind::null_value;
    std::string value;
    std::map<std::string, Json> fields;

    const Json* field(const char* name) const {
        const auto found = fields.find(name);
        return found == fields.end() ? nullptr : &found->second;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : text_(text) {}

    bool read(Json& out) {
        return text_.size() <= 65536 && value(out, 0) && (space(), pos_ == text_.size());
    }

private:
    const std::string& text_;
    size_t pos_ = 0;

    void space() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r' || text_[pos_] == '\n')) ++pos_;
    }
    bool take(char ch) {
        space();
        if (pos_ == text_.size() || text_[pos_] != ch) return false;
        ++pos_;
        return true;
    }
    bool quoted(std::string& out) {
        if (!take('"')) return false;
        while (pos_ < text_.size()) {
            const unsigned char ch = text_[pos_++];
            if (ch == '"') return true;
            if (ch < 32 || ch > 126) return false;
            if (ch != '\\') { out += static_cast<char>(ch); continue; }
            if (pos_ == text_.size()) return false;
            const char escaped = text_[pos_++];
            if (escaped != '"' && escaped != '\\' && escaped != '/') return false;
            out += escaped;
        }
        return false;
    }
    bool value(Json& out, unsigned depth) {
        if (depth > 8) return false;
        space();
        if (pos_ == text_.size()) return false;
        if (take('{')) {
            out.kind = Json::Kind::object;
            if (take('}')) return true;
            do {
                std::string key;
                Json item;
                if (!quoted(key) || !take(':') || !value(item, depth + 1) ||
                    !out.fields.emplace(std::move(key), std::move(item)).second) return false;
                if (take('}')) return true;
            } while (take(','));
            return false;
        }
        if (text_[pos_] == '"') {
            out.kind = Json::Kind::text;
            return quoted(out.value);
        }
        for (const std::string token : {"true", "false", "null"}) {
            if (text_.compare(pos_, token.size(), token) != 0) continue;
            out.kind = token == "null" ? Json::Kind::null_value : Json::Kind::boolean;
            out.value = token;
            pos_ += token.size();
            return true;
        }
        const size_t start = pos_;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        if (pos_ == start || (pos_ > start + 1 && text_[start] == '0')) return false;
        out.kind = Json::Kind::integer;
        out.value = text_.substr(start, pos_ - start);
        return true;
    }
};

inline bool payload(const Reply& reply, Json& content) {
    Json root;
    if (reply.status != 200 || !reply.framed || !JsonReader(reply.body).read(root)) return false;
    const Json* envelope = root.field("Responce");
    if (!envelope || envelope->kind != Json::Kind::object) return false;
    // Do not let a second spelling silently shadow the canonical envelope.
    for (const auto& item : root.fields)
        if (item.first != "Responce" && (!_stricmp(item.first.c_str(),"Responce") ||
            !_stricmp(item.first.c_str(),"Response"))) return false;
    for (const auto& item : envelope->fields)
        for (const char* key : {"Success","Errors","Content"})
            if (item.first != key && !_stricmp(item.first.c_str(),key)) return false;
    const Json* success = envelope->field("Success");
    const Json* errors = envelope->field("Errors");
    const Json* result = envelope->field("Content");
    if (!success || (success->kind != Json::Kind::text && success->kind != Json::Kind::boolean) ||
        success->value != "true" || !result ||
        (errors && errors->kind != Json::Kind::null_value &&
         !(errors->kind == Json::Kind::text && errors->value.empty()))) return false;
    content = *result;
    return true;
}

// Scalar replies carry no echo. In object replies every echoed ID must match,
// including alternate case spellings; compare values exactly, not numerically.
inline bool matches_echo(const Json& content, const std::string& request, const std::string& order,
                         const std::string& symbol, std::string* receipt_order, int* observation = nullptr) {
    std::string hint, state;
    for (const auto& item : content.fields) {
        auto name = item.first;
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        const auto* expected = name == "requestid" ? &request : name == "ordernumber" ? &order :
            name == "symbol" ? &symbol : nullptr;
        if ((name == "ordernumber" && receipt_order) || name == "orderstate") {
            auto& seen = name == "ordernumber" ? hint : state;
            if ((item.second.kind != Json::Kind::text && item.second.kind != Json::Kind::integer) ||
                item.second.value.empty() || (!seen.empty() && seen != item.second.value)) return false;
            seen = item.second.value;
        }
        if (expected && !expected->empty() &&
            ((item.second.kind != Json::Kind::text && item.second.kind != Json::Kind::integer) ||
             item.second.value != *expected)) return false;
    }
    if (!state.empty() && (state.size()!=1 || state[0]<'1' || state[0]>'9')) return false;
    if (observation && !state.empty()) *observation = state[0]-'0';
    if (receipt_order) {
        if (!hint.empty() && !trading_ledger::valid_trade_id(hint)) return false;
        *receipt_order = hint;
    }
    return true;
}

// Called only when a lookup yielded no usable number. A lost reply or an
// empty result can be queried later. Do not discard a state, a conflicting
// echo, or a malformed complete response by treating it as a lost reply.
inline bool conflicting_lookup(const Reply& reply, const std::string& request, const std::string& symbol) {
    if (!reply.framed || reply.status != 200) return false;
    const auto raw = market::trim(reply.body);
    if (raw.empty() || raw == "<OrderNumber/>" || raw == "<OrderNumber></OrderNumber>") return false;
    Json content;
    if (!payload(reply,content)) return true;
    if (content.kind == Json::Kind::null_value) return false;
    if (content.kind != Json::Kind::object) return content.kind != Json::Kind::text || !content.value.empty();
    std::string hint;
    int state = 0;
    return !matches_echo(content,request,{},symbol,&hint,&state) || !hint.empty() || state != 0;
}

inline int cancel_echo(const Reply& reply, const trading_ledger::Record& record) {
    if (!reply.framed || reply.status != 200) return 0;
    const auto raw = market::trim(reply.body);
    if (raw.empty() || raw.front() != '{') return 0;
    Json content;
    if (!payload(reply,content)) return trading_ledger::kInvalidReport;
    int observation = 0;
    if (!matches_echo(content,record.request_id,record.order_number,record.symbol,nullptr,&observation))
        return trading_ledger::kInvalidReport;
    return observation;
}

inline std::string response_field(const Reply& reply, const char* key, bool scalar = false,
                                  const std::string& request = {}, const std::string& order = {},
                                  const std::string& symbol = {}, std::string* receipt_order = nullptr,
                                  int* observation = nullptr) {
    if (observation) *observation = 0;
    if (receipt_order) receipt_order->clear();
    Json content;
    if (!payload(reply, content)) return {};
    const Json* field = content.kind == Json::Kind::object ? content.field(key) : scalar ? &content : nullptr;
    if (!field || (field->kind != Json::Kind::text && field->kind != Json::Kind::integer)) return {};
    if (!matches_echo(content, std::string_view(key) == "RequestID" ? field->value : request,
                      std::string_view(key) == "OrderNumber" ? field->value : order, symbol, receipt_order, observation)) return {};
    return field->value;
}

inline std::string encode(const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char ch : value) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~') result += static_cast<char>(ch);
        else {
            result += '%';
            result += hex[ch >> 4];
            result += hex[ch & 15];
        }
    }
    return result;
}

enum class Result { accepted, rejected, duplicate, cap_reached, blocked, unknown, storage_error };
enum class OrderState { unresolved, accepted, partial, part_cancelled, filled, cancelled, rejected };

inline int order_state_code(const Reply& reply, const std::string& order = {}, const std::string& request = {},
                            const std::string& symbol = {}) {
    long long value = 0;
    const auto state = response_field(reply, "OrderState", false, request, order, symbol);
    return state.size() == 1 && market::integer(state, value) ? static_cast<int>(value) : 0;
}

inline int checked_json_state(const Reply& reply, const std::string& number, const std::string& request,
                              const std::string& symbol) {
    const int code = order_state_code(reply,number,request,symbol);
    return !code && reply.framed && reply.status == 200 ? trading_ledger::kInvalidReport : code;
}

inline OrderState order_state(int state) {
    if (state == 3) return OrderState::accepted;
    if (state == 4) return OrderState::partial;
    if (state == 5) return OrderState::part_cancelled;
    if (state == 6 || state == 7) return OrderState::filled;
    if (state == 8) return OrderState::cancelled;
    if (state == 9) return OrderState::rejected;
    return OrderState::unresolved;
}

struct Routes {
    std::string buy;
    std::string sell;
};

struct Report {
    OrderState state = OrderState::unresolved;
    std::string request_id;
    std::string order_number;
};

// Caller serializes the workflow. The isolated transport has one request per call.
// final_check must run after reservation and immediately before the first request.
// A future production caller needs a synchronized feed/day/dispatch authorization.
template<class Exchange, class FinalCheck>
Result submit_for_acceptance(const market::Row& row, trading_ledger::Session session,
                             const simulation::Settings& settings, const Routes& routes,
                             const std::string& day, trading_ledger::Ledger& ledger,
                             Exchange& exchange, FinalCheck&& final_check, Report& report,
                             std::string& error) {
    using namespace trading_ledger;
    report = {};
    error.clear();
    double price = 0;
    const std::string& route = row.side == "B" ? routes.buy : routes.sell;
    const bool valid_route = !route.empty() && route.size() <= 240 && market::trim(route) == route &&
        std::all_of(route.begin(), route.end(), [](unsigned char ch) { return ch >= 32 && ch <= 126; });
    if (!simulation::valid_settings(settings, error) || !market::valid_symbol(row.symbol) ||
        !valid_route || !simulation::price_for(row, settings, price)) {
        if (error.empty()) error = "Invalid route, symbol, side or limit price";
        return Result::blocked;
    }
    // No implied rollover: unresolved prior-day orders must not be abandoned.
    if (ledger.active_day() != day) { error = "Ledger date does not match dispatch date"; return Result::blocked; }
    const auto cap = session == Session::opening ? settings.opening_cap : settings.closing_cap;
    switch (ledger.reserve(session, row.symbol, cap, day, error)) {
    case ReserveResult::duplicate: return Result::duplicate;
    case ReserveResult::cap_reached: return Result::cap_reached;
    case ReserveResult::unresolved: return Result::blocked;
    case ReserveResult::error: return Result::storage_error;
    case ReserveResult::reserved: break;
    }
    auto complete = [&](State state, Result result, const char* detail = "") {
        if (!ledger.finish(session, row.symbol, state, day, error)) return Result::storage_error;
        error = detail;
        return result;
    };
    std::ostringstream formatted_price;
    formatted_price.imbue(std::locale::classic());
    // Preserve a supported source price rather than rounding unsafely at dispatch.
    formatted_price << std::fixed << std::setprecision(8) << price;
    double formatted_value = 0;
    if (!market::number(formatted_price.str(), formatted_value) || formatted_value != price)
        return complete(State::blocked, Result::blocked, "Limit price exceeds supported precision");
    const std::string submit = "/ExecuteOrder?symbol=" + encode(row.symbol) +
        "&limitprice=" + formatted_price.str() + "&ordername=" + encode(route) +
        "&shares=" + std::to_string(settings.shares);
    if (!final_check())
        return complete(State::blocked, Result::blocked, "Final dispatch authorization changed");

    std::string hint;
    int receipt_state = 0, lookup_state = 0;
    report.request_id = response_field(exchange(submit), "RequestID", true, {}, {}, row.symbol, &hint, &receipt_state);
    if (!valid_trade_id(report.request_id))
        return complete(State::unknown, Result::unknown, "Submit outcome unknown; never resend");
    if (!ledger.remember_reference(session, row.symbol, false, report.request_id, day, error, hint, receipt_state))
        return complete(State::unknown, Result::unknown, "Request reference could not be safely recorded");

    const auto lookup = exchange("/GetOrderNumber?requestid=" + encode(report.request_id));
    report.order_number = response_field(lookup,"OrderNumber",false,report.request_id,{},row.symbol,nullptr,&lookup_state);
    if (!valid_trade_id(report.order_number) || (!hint.empty() && hint != report.order_number)) {
        report.order_number.clear();
        if (conflicting_lookup(lookup,report.request_id,row.symbol)) {
            ledger.invalid_lookup(session,row.symbol,report.request_id,day,error);
            return ledger.snapshot().available ? Result::unknown : Result::storage_error;
        }
        return complete(State::unknown, Result::unknown, "Order number unconfirmed; never resend");
    }
    if (!ledger.remember_reference(session, row.symbol, true, report.order_number, day, error, {}, lookup_state))
        return complete(State::unknown, Result::unknown, "Order number could not be safely recorded");

    const int code = checked_json_state(exchange("/GetOrderState?ordernumber=" + encode(report.order_number)),
        report.order_number, report.request_id, row.symbol);
    if (code && !ledger.observe_state(session,row.symbol,report.order_number,day,code,error))
        return ledger.snapshot().available ? Result::unknown : Result::storage_error;
    report.state = order_state(code);
    if (report.state == OrderState::rejected) return complete(State::rejected, Result::rejected);
    if (report.state == OrderState::unresolved)
        return complete(State::unknown, Result::unknown, "Order state unconfirmed; never resend");
    return complete(State::accepted, Result::accepted);
}

enum class CancelResult { blocked, already_terminal, terminal_observed, pending, storage_error };

struct CancelReport {
    bool acknowledged = false;
    OrderState state = OrderState::unresolved;
};

template<class Exchange>
CancelResult reconcile_cancel(const trading_ledger::Record& record, const std::string& recorded_day,
                              trading_ledger::Ledger& ledger, Exchange& exchange,
                              CancelReport& report, std::string& error) {
    const auto snapshot = ledger.snapshot();
    const auto found = std::find_if(snapshot.records.begin(), snapshot.records.end(), [&](const auto& saved) {
        return saved.symbol == record.symbol && saved.session == record.session &&
               saved.order_number == record.order_number && saved.cancel_pending;
    });
    if (!snapshot.available || snapshot.day != recorded_day || found == snapshot.records.end()) {
        error = "No matching pending cancel";
        return CancelResult::blocked;
    }
    const int state = checked_json_state(exchange("/GetOrderState?ordernumber=" + encode(record.order_number)),
        record.order_number, found->request_id, record.symbol);
    report.state = order_state(state);
    if (state && !ledger.observe_state(record.session,record.symbol,record.order_number,recorded_day,state,error))
        return ledger.snapshot().available ? CancelResult::blocked : CancelResult::storage_error;
    if (state < 5 || state > 9) {
        error = "Order still open or unknown after cancel; original cancel will not be retried";
        return CancelResult::pending;
    }
    if (!ledger.finish_cancel(record.session, record.symbol, record.order_number, recorded_day, state, error))
        return CancelResult::storage_error;
    return CancelResult::terminal_observed;
}

// Called only for the program's own identified order in a serialized acceptance run.
// A confirmation that CancelOrder was accepted does not establish cancellation.
template<class Exchange>
CancelResult cancel_for_acceptance(const trading_ledger::Record& record, const std::string& day,
                                   trading_ledger::Ledger& ledger, Exchange& exchange,
                                   CancelReport& report, std::string& error) {
    report = {};
    error.clear();
    const auto snapshot = ledger.snapshot();
    const auto found = std::find_if(snapshot.records.begin(), snapshot.records.end(), [&](const auto& saved) {
        return saved.symbol == record.symbol && saved.session == record.session &&
               saved.order_number == record.order_number && saved.state == trading_ledger::State::accepted &&
               !saved.cancel_pending && !saved.terminal_state && !saved.conflict_state && saved.cancel_final_state == 0;
    });
    if (!snapshot.available || snapshot.review_required || snapshot.unresolved || snapshot.day != day ||
        !trading_ledger::valid_trade_id(record.order_number) || found == snapshot.records.end()) {
        error = "Cancel blocked: order ownership or ledger state not confirmed";
        return CancelResult::blocked;
    }
    const auto number = encode(record.order_number);
    const int current = checked_json_state(exchange("/GetOrderState?ordernumber=" + number),
        record.order_number, found->request_id, record.symbol);
    report.state = order_state(current);
    if (current && !ledger.observe_state(record.session,record.symbol,record.order_number,day,current,error))
        return ledger.snapshot().available ? CancelResult::blocked : CancelResult::storage_error;
    if (current >= 5 && current <= 9) {
        return CancelResult::already_terminal;
    }
    if (current != 3 && current != 4) {
        error = "Cancel blocked: an open order state was not confirmed";
        return CancelResult::blocked;
    }
    if (!ledger.begin_cancel(record.session, record.symbol, record.order_number, day, error))
        return CancelResult::storage_error;
    Json ignored;
    const auto receipt = exchange("/CancelOrder?type=ordernumber&ordernumber=" + number);
    report.acknowledged = payload(receipt, ignored);
    const int echo = cancel_echo(receipt,*found);
    if (echo && !ledger.observe_state(record.session,record.symbol,record.order_number,day,echo,error,true))
        return ledger.snapshot().available ? CancelResult::blocked : CancelResult::storage_error;
    return reconcile_cancel(record, day, ledger, exchange, report, error);
}

} // namespace order_acceptance
