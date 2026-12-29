#pragma once

#include "execution_timing.h"
#include "market.h"
#include <windows.h>
#include <array>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <unordered_set>

#pragma comment(lib, "advapi32.lib")

namespace trading_ledger {

enum class Session { opening = 0, closing = 1 };
enum class State { reserved, accepted, rejected, blocked, unknown };
enum class ReserveResult { reserved, duplicate, cap_reached, unresolved, error };
enum class OpenResult { ready, reconciliation_required, error };

// A complete, invalid report cannot be treated as a missing transport reply.
constexpr int kInvalidReport = -1;

struct Record {
    Session session;
    std::string symbol;
    State state;
    std::string request_id{};
    std::string order_number{};
    bool cancel_pending = false;
    int cancel_final_state = 0;
    std::string receipt_order{}; // Constraint only, never a verified order number.
    int terminal_state = 0;
    bool partial = false;
    int conflict_state = 0; // Later contradictory observation. Never re-enable cancel.
    int cancel_observation = 0; // Receipt only. Never sufficient to finalize a cancel.
    bool accepted_this_run = false; // Not restored by account review or reconciliation.
    bool held = false; // Prior-run uncertainty, not a resolution or permission to resend.
    int evidence() const {
        if (cancel_final_state) return cancel_final_state;
        if (cancel_observation) return cancel_observation;
        if (terminal_state) return terminal_state;
        if (state == State::rejected) return 9;
        return partial ? 4 : 0;
    }
};

inline bool regressed(int prior, int next) {
    if (prior == 4) return next < 4 || next >= 8;
    if (prior < 5) return false;
    return prior != next && !((prior==6 || prior==7) && (next==6 || next==7));
}

inline bool compatible_outcome(const Record& r, State outcome) {
    if (outcome == State::unknown) return true;
    if (outcome == State::blocked) return !r.evidence() && r.request_id.empty();
    if (r.conflict_state) return outcome == State::accepted; // Manual resolution charges the claim.
    if (!r.evidence()) return true;
    return (outcome == State::rejected) == (r.terminal_state == 9);
}

template<class Char>
inline bool valid_reference_text(const std::basic_string<Char>& value, bool trade) {
    if (value.empty() || value.size() > 80) return false;
    // Reject the all-zero sentinel, but preserve leading zeros and opaque IDs.
    if (trade && value.find_first_not_of(static_cast<Char>('0')) == std::basic_string<Char>::npos) return false;
    return std::all_of(value.begin(), value.end(), [](Char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= 'a' && ch <= 'z') || ch == '_' || ch == '-';
    });
}

// A user name is not a trade ID.
inline bool valid_order_reference(const std::string& value) {
    return valid_reference_text(value, false);
}

inline bool valid_trade_id(const std::string& value) {
    return valid_reference_text(value, true);
}

inline bool valid_trade_id(const std::wstring& value) {
    return valid_reference_text(value, true);
}

struct Snapshot {
    bool available = false;
    bool review_required = false;
    bool unresolved = false;
    unsigned long long revision = 0;
    std::string day;
    std::vector<Record> records;
    std::string counts() const {
        std::unordered_set<std::string> symbols;
        size_t exits = 0;
        for (const auto& r : records) {
            symbols.insert(r.symbol);
            if (r.session == Session::closing) ++exits;
        }
        return std::to_string(symbols.size()) + " symbols / " + std::to_string(records.size()-exits) +
            " entry claims / " + std::to_string(exits) + " exit claims";
    }
};

inline bool valid_day(const std::string& day) {
    if (day.size() != 10 || day[4] != '-' || day[7] != '-') return false;
    for (size_t i = 0; i < day.size(); ++i)
        if (i != 4 && i != 7 && (day[i] < '0' || day[i] > '9')) return false;
    const int year = std::stoi(day.substr(0, 4));
    const int month = std::stoi(day.substr(5, 2));
    const int date = std::stoi(day.substr(8, 2));
    if (year < 1 || month < 1 || month > 12) return false;
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int last = days[month - 1];
    if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) ++last;
    return date >= 1 && date <= last;
}

inline bool eastern_time(const SYSTEMTIME& utc, SYSTEMTIME& local, std::string& day, std::string& error) {
    // The installed Eastern zone does not depend on the user's selected local zone.
    // Resolve it once per process, not once per UDP packet or dispatch guard.
    static const auto eastern = []() -> std::optional<DYNAMIC_TIME_ZONE_INFORMATION> {
        DYNAMIC_TIME_ZONE_INFORMATION zone{};
        for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &zone) == ERROR_SUCCESS; ++i)
            if (wcscmp(zone.TimeZoneKeyName, L"Eastern Standard Time") == 0) return zone;
        return std::nullopt;
    }();
    if (!eastern || !SystemTimeToTzSpecificLocalTimeEx(&*eastern, &utc, &local)) {
        error = "Cannot determine Eastern trading day";
        return false;
    }
    char text[16];
    sprintf_s(text, "%04u-%02u-%02u", local.wYear, local.wMonth, local.wDay);
    day = text;
    if (!valid_day(day)) { error = "Invalid Eastern trading day"; return false; }
    error.clear();
    return true;
}

inline bool eastern_day(std::string& day, std::string& error) {
    SYSTEMTIME utc{}, local{};
    GetSystemTime(&utc);
    return eastern_time(utc, local, day, error);
}

class Ledger {
public:
    Ledger() = default;
    Ledger(const Ledger&) = delete;
    Ledger& operator=(const Ledger&) = delete;
    ~Ledger() { if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_); }

    OpenResult open(const std::wstring& path, const std::string& today, std::string& error, bool require_existing = false) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (file_ != INVALID_HANDLE_VALUE || failed_) { error = "Ledger already open or failed"; return OpenResult::error; }
        if (!valid_day(today)) { error = "Invalid trading day"; return OpenResult::error; }
        file_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            require_existing ? OPEN_EXISTING : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const DWORD open_status = GetLastError();
        if (file_ == INVALID_HANDLE_VALUE) {
            error = "Cannot exclusively open ledger: " + std::to_string(open_status);
            return OpenResult::error;
        }
        // OPEN_EXISTING does not set ERROR_ALREADY_EXISTS on success.
        const bool created = !require_existing && open_status != ERROR_ALREADY_EXISTS;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file_, &size) || size.QuadPart < 0 ||
            size.QuadPart > kMaxFileSize || (!created && size.QuadPart == 0)) {
            error = "Invalid ledger size";
            return fail_open();
        }
        if (created) {
            if (!append("IMBALANCE_LEDGER 1\n", error) ||
                !append("DAY " + today + "\n", error)) return fail_open();
            day_ = today;
            startup_day_ = today;
            startup_revision_ = revision_;
            error.clear();
            return OpenResult::ready;
        }
        std::string content(static_cast<size_t>(size.QuadPart), '\0');
        DWORD total = 0;
        while (total < content.size()) {
            DWORD got = 0;
            if (!ReadFile(file_, &content[total], static_cast<DWORD>(content.size() - total), &got, nullptr) ||
                got == 0) {
                error = "Cannot read complete ledger: " + std::to_string(GetLastError());
                return fail_open();
            }
            total += got;
        }
        if (!replay(content, error)) return fail_open();
        if (day_ > today) { error = "Ledger day is in the future"; return fail_open(); }
        review_required_ = has_attempt_history_;
        for (auto& entry : records_) {
            Record& record = entry.second;
            record.accepted_this_run = false;
            if (record.state != State::reserved) continue;
            if (!append_event("UNKNOWN", record.session, record.symbol, error)) return fail_open();
            transition(record, State::unknown);
        }
        if (!review_required_ && !advance_day_locked(today, error)) return fail_open();
        startup_day_ = today;
        startup_revision_ = revision_;
        if (review_required_) {
            error = (has_unresolved() || held_) ? "Unresolved order or cancel requires reconciliation and account review"
                                     : "Prior order attempts require account review";
            return OpenResult::reconciliation_required;
        }
        error.clear();
        return OpenResult::ready;
    }

    // Only a fresh opener can isolate earlier uncertainty. Never roll over an
    // in-flight submission, promote an old order to this run, or infer a fill.
    bool begin_live_day(const std::string& today, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (!ready(error)) return false;
        if (startup_day_.empty() || today != startup_day_ || revision_ != startup_revision_) {
            error = "Live startup no longer matches the opened ledger";
            return false;
        }
        startup_day_.clear();
        if (has_unresolved() || (today != day_ && held_)) {
            if (!can_isolate(today)) { error = "Invalid live day boundary"; return false; }
            if (!append("LIVE_DAY " + today + "\n", error)) return false;
            isolate_history(today);
        } else if (!advance_day_locked(today, error)) return false;
        review_required_ = false;
        ++revision_;
        return true;
    }

    bool advance_day(const std::string& today, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (review_required_) { error = "Account review required before day rollover"; return false; }
        return advance_day_locked(today, error);
    }

    unsigned long long revision() {
        std::lock_guard<std::mutex> lock(mutex_);
        return revision_;
    }

    bool confirm_review(unsigned long long expected_revision, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (!ready(error)) return false;
        if (!review_required_ || expected_revision != revision_ || has_unresolved() || held_) {
            error = "Review changed or submissions remain unresolved";
            return false;
        }
        review_required_ = false;
        ++revision_;
        return true;
    }

    ReserveResult reserve(Session session, const std::string& symbol, long long cap,
                          const std::string& today, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (!ready(error)) return ReserveResult::error;
        if (review_required_) { error = "Account review required"; return ReserveResult::unresolved; }
        if (!advance_day_locked(today, error)) return ReserveResult::error;
        if (!valid_session(session) || !market::valid_symbol(symbol) || cap < 1 || cap > 100000) {
            error = "Invalid session, symbol or cap";
            return ReserveResult::error;
        }
        if (has_unknown() || pending_cancels_ != 0) {
            error = "Unknown order or cancel outcome requires reconciliation";
            return ReserveResult::unresolved;
        }
        const std::string key = key_for(session, symbol);
        if (records_.count(key)) { error = "Symbol already attempted in this session"; return ReserveResult::duplicate; }
        if (active_count(session) >= cap) { error = "Session cap reached"; return ReserveResult::cap_reached; }
        if (!append_event("RESERVE", session, symbol, error)) return ReserveResult::error;
        records_.emplace(key, Record{session, symbol, State::reserved});
        ++reserved_[static_cast<size_t>(session)];
        ++revision_;
        error.clear();
        return ReserveResult::reserved;
    }

    bool finish(Session session, const std::string& symbol, State outcome,
                const std::string& expected_day, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (!ready(error) || expected_day != day_ || !valid_session(session) ||
            !market::valid_symbol(symbol)) {
            if (error.empty()) error = "Invalid completion or trading day";
            return false;
        }
        auto it = records_.find(key_for(session, symbol));
        if (it != records_.end() && it->second.conflict_state && it->second.state == State::unknown &&
            outcome == State::unknown) return true; // CONFLICT already persisted the transition.
        if (it == records_.end() || it->second.state != State::reserved || !compatible_outcome(it->second,outcome) ||
            (outcome != State::accepted && outcome != State::rejected &&
             outcome != State::blocked && outcome != State::unknown)) {
            error = "Invalid order outcome transition";
            return false;
        }
        const char* event = outcome == State::accepted ? "ACCEPT" :
                            outcome == State::rejected ? "REJECT" :
                            outcome == State::blocked ? "BLOCK" : "UNKNOWN";
        if (!append_event(event, session, symbol, error)) return false;
        transition(it->second, outcome);
        error.clear();
        return true;
    }

    bool remember_reference(Session session, const std::string& symbol, bool order_number,
                            const std::string& reference, const std::string& expected_day,
                            std::string& error, const std::string& hint = {}, int observation = 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (!ready(error)) return false;
        const auto found = records_.find(key_for(session, symbol));
        // A concrete but inconsistent lookup must survive a later clean query.
        if (order_number && expected_day == day_ && found != records_.end()) {
            auto& r = found->second;
            if ((r.state == State::reserved || r.state == State::unknown) && !r.conflict_state &&
                !r.request_id.empty() && r.order_number.empty() && valid_trade_id(reference) &&
                ((!r.receipt_order.empty() && r.receipt_order != reference) || order_numbers_.count(reference)))
                return conflict_locked(r,kInvalidReport,error);
        }
        if (expected_day != day_ || found == records_.end() ||
            !can_remember(found->second, order_number, reference) || observation < 0 || observation > 9 ||
            (!hint.empty() && (order_number || !valid_trade_id(hint)))) {
            error = "Invalid, conflicting or duplicate order reference";
            return false;
        }
        std::ostringstream line;
        if (observation && regressed(found->second.evidence(),observation))
            return conflict_locked(found->second,observation,error);
        line << (observation >= 4 ? (order_number ? "ORDER_OBS " : "REQUEST_OBS ") :
                 order_number ? "ORDER " : hint.empty() ? "REQUEST " : "REQUEST_HINT ")
             << static_cast<int>(session) << ' ' << std::quoted(symbol) << ' ' << std::quoted(reference);
        if (!hint.empty() || (observation >= 4 && !order_number)) line << ' ' << std::quoted(hint);
        if (observation >= 4) line << ' ' << observation;
        line << '\n';
        if (!append(line.str(), error)) return false;
        if (!hint.empty()) found->second.receipt_order = hint;
        if (observation >= 4) mark_observed(found->second,observation);
        remember(found->second, order_number, reference);
        return true;
    }

    void invalid_lookup(Session session, const std::string& symbol, const std::string& request,
                        const std::string& day, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready(error)) return;
        const auto it = records_.find(key_for(session,symbol));
        if (day != day_ || it == records_.end() || request.empty() || it->second.request_id != request ||
            !it->second.order_number.empty() || it->second.conflict_state ||
            (it->second.state != State::reserved && it->second.state != State::unknown)) {
            error = "Unverified lookup identity";
            return;
        }
        conflict_locked(it->second,kInvalidReport,error);
    }

    // Preserve terminal evidence before resolving a reservation or allowing
    // another action. A pending cancel has its own durable CANCEL_FINAL event.
    bool observe_state(Session session, const std::string& symbol, const std::string& number,
                       const std::string& day, int state, std::string& error, bool cancel_receipt = false) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready(error)) return false;
        const auto it = records_.find(key_for(session,symbol));
        if (day != day_ || it == records_.end() || number.empty() ||
            it->second.order_number != number || (cancel_receipt && !it->second.cancel_pending) ||
            (state != kInvalidReport && (state < 1 || state > 9))) {
            error = "Cannot verify order identity or state";
            return false;
        }
        auto& record = it->second;
        const int prior = record.evidence();
        if (record.conflict_state) {
            error = "Order state conflict. Check PPro8; do not resend.";
            return false;
        }
        if (state == kInvalidReport || regressed(prior,state)) return conflict_locked(record,state,error);
        if (cancel_receipt && state >= 5 && !record.cancel_observation) {
            std::ostringstream event;
            event << "CANCEL_OBS " << static_cast<int>(session) << ' ' << std::quoted(symbol) << ' ' << state << '\n';
            if (!append(event.str(),error)) return false;
            record.cancel_observation = state;
            ++revision_;
            return true;
        }
        if (record.cancel_pending && state >= 5) return true; // Recorded by finish_cancel.
        if (prior >= 5 || prior == state || state < 4) return true;
        std::ostringstream line;
        line << (state == 4 ? "PARTIAL " : "TERMINAL ") << static_cast<int>(session)
             << ' ' << std::quoted(symbol) << ' ' << state << '\n';
        if (!append(line.str(),error)) return false;
        mark_observed(record,state);
        ++revision_;
        return true;
    }

    bool begin_cancel(Session session, const std::string& symbol, const std::string& order_number,
                      const std::string& expected_day, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready(error)) return false;
        const auto found = records_.find(key_for(session, symbol));
        if (review_required_ || has_unresolved() || expected_day != day_ || found == records_.end() ||
            found->second.order_number != order_number || !can_cancel(found->second)) {
            error = "Cancel blocked by identity, prior attempt or unresolved history";
            return false;
        }
        if (!append_event("CANCEL_TRY", session, symbol, error)) return false;
        mark_cancel(found->second);
        error.clear();
        return true;
    }

    // Claim each verified order once, before sending any cancellation in a
    // limit-triggered batch. Manual cancels still require an idle ledger.
    bool begin_limit_cancel(const std::string& symbol, const std::string& order_number,
                            const std::string& expected_day, std::string& error,
                            Session session = Session::opening) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready(error)) return false;
        const auto found = records_.find(key_for(session, symbol));
        if (review_required_ || expected_day != day_ || !valid_session(session) ||
            found == records_.end() || !can_limit_cancel(found->second, order_number)) {
            error = "Limit cancel requires a verified current-run order with no prior cancel";
            return false;
        }
        std::ostringstream line;
        line << "LIMIT_CANCEL " << static_cast<int>(session) << ' ' << std::quoted(symbol)
             << ' ' << std::quoted(order_number) << '\n';
        if (!append(line.str(), error)) return false;
        mark_cancel(found->second, true);
        error.clear();
        return true;
    }

    bool finish_cancel(Session session, const std::string& symbol, const std::string& order_number,
                       const std::string& expected_day, int terminal_state, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ready(error)) return false;
        const auto found = records_.find(key_for(session, symbol));
        if (expected_day != day_ || found == records_.end() || found->second.order_number != order_number ||
            !found->second.cancel_pending || !valid_cancel_final(terminal_state)) {
            error = "Cancel has no matching pending attempt or terminal state";
            return false;
        }
        if (regressed(found->second.evidence(),terminal_state))
            return conflict_locked(found->second,terminal_state,error);
        std::ostringstream line;
        line << "CANCEL_FINAL " << static_cast<int>(session) << ' ' << std::quoted(symbol) << ' '
             << terminal_state << '\n';
        if (!append(line.str(), error)) return false;
        mark_cancel_final(found->second, terminal_state);
        error.clear();
        return true;
    }

    bool reconcile(Session session, const std::string& symbol, State outcome,
                   const std::string& expected_day, std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error.clear();
        if (!ready(error) || expected_day != day_ || !valid_session(session) ||
            !market::valid_symbol(symbol)) {
            if (error.empty()) error = "Invalid reconciliation or trading day";
            return false;
        }
        auto it = records_.find(key_for(session, symbol));
        if (it == records_.end() || it->second.state != State::unknown || !compatible_outcome(it->second,outcome) ||
            (outcome != State::accepted && outcome != State::rejected)) {
            error = "Invalid reconciliation transition";
            return false;
        }
        if (!append_event(outcome == State::accepted ? "RESOLVE_ACCEPT" : "RESOLVE_REJECT",
                          session, symbol, error)) return false;
        transition(it->second, outcome);
        error.clear();
        return true;
    }

    long long accepted(Session session) {
        std::lock_guard<std::mutex> lock(mutex_);
        long long count = 0;
        for (const auto& entry : records_)
            if (entry.second.session == session && entry.second.state == State::accepted) ++count;
        return count;
    }

    std::string active_day() {
        std::lock_guard<std::mutex> lock(mutex_);
        return day_;
    }

    Snapshot snapshot() {
        std::lock_guard<std::mutex> lock(mutex_);
        Snapshot result;
        result.available = file_ != INVALID_HANDLE_VALUE && !failed_;
        result.review_required = review_required_;
        result.unresolved = has_unresolved() || (review_required_ && held_);
        result.revision = revision_;
        result.day = day_;
        for (const auto& entry : records_) result.records.push_back(entry.second);
        std::sort(result.records.begin(), result.records.end(), [](const Record& a, const Record& b) {
            if (a.session != b.session) return a.session < b.session;
            return a.symbol < b.symbol;
        });
        return result;
    }

private:
    static constexpr long long kMaxFileSize = 64LL * 1024 * 1024;
    HANDLE file_ = INVALID_HANDLE_VALUE;
    bool failed_ = false;
    std::string day_;
    std::unordered_map<std::string, Record> records_;
    std::unordered_set<std::string> request_ids_;
    std::unordered_set<std::string> order_numbers_;
    std::array<long long, 2> accepted_{};
    std::array<long long, 2> reserved_{};
    long long unknown_ = 0;
    size_t pending_cancels_ = 0;
    bool limit_batch_ = false; // While pending, only limit cancels can coexist.
    bool has_attempt_history_ = false;
    bool review_required_ = false;
    std::string startup_day_;
    unsigned long long startup_revision_ = 0;
    size_t held_ = 0;
    std::array<long long, 2> held_unknown_{};
    unsigned long long revision_ = 0;
    std::mutex mutex_;

    static bool valid_session(Session session) {
        return session == Session::opening || session == Session::closing;
    }
    static std::string key_for(Session session, const std::string& symbol) {
        return std::to_string(static_cast<int>(session)) + "|" + symbol;
    }
    OpenResult fail_open() {
        CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
        failed_ = true;
        return OpenResult::error;
    }
    bool ready(std::string& error) const {
        if (file_ == INVALID_HANDLE_VALUE || failed_) { error = "Ledger unavailable"; return false; }
        return true;
    }
    bool has_unknown() const {
        return unknown_ != 0;
    }
    bool has_unresolved() const {
        return unknown_ != 0 || reserved_[0] != 0 || reserved_[1] != 0 || pending_cancels_ != 0;
    }
    static void mark_observed(Record& record, int state) {
        if (state == 4) record.partial = true;
        else record.terminal_state = state;
    }
    void mark_conflict(Record& record, int state) {
        // Replace a pending status lookup with a manual-only lock, never a new cancel.
        if (record.cancel_pending) {
            record.cancel_pending = false;
            release_cancel(record);
        }
        if (record.state == State::rejected && !record.terminal_state) record.terminal_state = 9;
        record.conflict_state = state;
        transition(record,State::unknown);
    }
    bool conflict_locked(Record& record, int state, std::string& error) {
        std::ostringstream line;
        line << (state == kInvalidReport ? "INVALID_REPORT " : "CONFLICT ")
             << static_cast<int>(record.session) << ' ' << std::quoted(record.symbol)
             << ' ' << record.evidence() << ' ' << state << '\n';
        if (!append(line.str(),error)) return false;
        mark_conflict(record,state);
        error = "Order state conflict. Verify manually in PPro8; no cancel or resend.";
        return false;
    }
    static bool can_cancel(const Record& record) {
        return record.state == State::accepted && !record.order_number.empty() &&
               !record.cancel_pending && record.cancel_final_state == 0 && !record.terminal_state && !record.conflict_state;
    }
    static bool valid_cancel_final(int state) { return state >= 5 && state <= 9; }
    bool can_limit_cancel(const Record& record, const std::string& order_number) const {
        return !has_unknown() && !reserved_[0] && !reserved_[1] && (!pending_cancels_ || limit_batch_) &&
               record.accepted_this_run && !record.request_id.empty() && record.order_number == order_number &&
               can_cancel(record);
    }
    void mark_cancel(Record& record, bool limit = false) {
        limit_batch_ = limit;
        record.cancel_pending = true;
        ++pending_cancels_;
        ++revision_;
    }
    void release_cancel(Record& record) {
        if (record.held) { --held_; record.held = false; }
        else --pending_cancels_;
    }
    void mark_cancel_final(Record& record, int state) {
        record.cancel_pending = false;
        record.cancel_final_state = state;
        release_cancel(record);
        ++revision_;
    }
    bool can_remember(const Record& record, bool order_number, const std::string& reference) const {
        if ((record.state != State::reserved && record.state != State::unknown) ||
            record.conflict_state || !valid_trade_id(reference)) return false;
        if (order_number) return !record.request_id.empty() && record.order_number.empty() &&
                                 (record.receipt_order.empty() || record.receipt_order == reference) &&
                                 !order_numbers_.count(reference);
        return record.request_id.empty() && !request_ids_.count(reference);
    }
    void remember(Record& record, bool order_number, const std::string& reference) {
        if (order_number) {
            record.order_number = reference;
            order_numbers_.insert(reference);
        } else {
            record.request_id = reference;
            request_ids_.insert(reference);
        }
        ++revision_;
    }
    long long active_count(Session session) const {
        const size_t index = static_cast<size_t>(session);
        return accepted_[index] + reserved_[index] + held_unknown_[index];
    }
    void transition(Record& record, State target) {
        const size_t index = static_cast<size_t>(record.session);
        record.accepted_this_run = record.state == State::reserved && target == State::accepted;
        if (record.state == State::reserved) --reserved_[index];
        else if (record.state == State::accepted) --accepted_[index];
        else if (record.state == State::unknown) {
            if (record.held) { --held_; --held_unknown_[index]; record.held = false; }
            else --unknown_;
        }
        if (target == State::reserved) ++reserved_[index];
        else if (target == State::accepted) ++accepted_[index];
        else if (target == State::unknown) ++unknown_;
        record.state = target;
        ++revision_;
    }
    bool append(const std::string& text, std::string& error) {
        execution_timing::Meter timer(&execution_timing::Sample::ledger);
        LARGE_INTEGER end{};
        if (!GetFileSizeEx(file_, &end)) {
            error = "Ledger size or seek failed: " + std::to_string(GetLastError());
            failed_ = true;
            return false;
        }
        if (end.QuadPart > kMaxFileSize - static_cast<long long>(text.size())) {
            error = "Ledger exceeds the 64 MiB safety limit";
            failed_ = true;
            return false;
        }
        if (!SetFilePointerEx(file_, {}, nullptr, FILE_END)) {
            error = "Ledger seek failed: " + std::to_string(GetLastError());
            failed_ = true;
            return false;
        }
        DWORD total = 0;
        while (total < text.size()) {
            DWORD written = 0;
            if (!WriteFile(file_, text.data() + total, static_cast<DWORD>(text.size() - total),
                           &written, nullptr) || written == 0) {
                error = "Ledger write failed: " + std::to_string(GetLastError());
                failed_ = true;
                return false;
            }
            total += written;
        }
        if (!FlushFileBuffers(file_)) {
            error = "Ledger flush failed: " + std::to_string(GetLastError());
            failed_ = true;
            return false;
        }
        return true;
    }
    bool append_event(const char* type, Session session, const std::string& symbol, std::string& error) {
        std::ostringstream line;
        line << type << ' ' << static_cast<int>(session) << ' ' << std::quoted(symbol) << '\n';
        return append(line.str(), error);
    }
    void reset_day(const std::string& today) {
        held_ = 0;
        held_unknown_.fill(0);
        pending_cancels_ = 0;
        limit_batch_ = false;
        records_.clear();
        request_ids_.clear();
        order_numbers_.clear();
        accepted_.fill(0);
        reserved_.fill(0);
        unknown_ = 0;
        day_ = today;
    }
    bool can_isolate(const std::string& today) const {
        return !day_.empty() && valid_day(today) && today >= day_ && !reserved_[0] && !reserved_[1] &&
               (has_unresolved() || (today > day_ && held_));
    }
    void isolate_history(const std::string& today) {
        if (day_ != today) { reset_day(today); return; }
        // Same-day claims and reference indexes stay intact. Only the current
        // run's pending operations can stop it or be included in its cancels.
        for (auto& item : records_) {
            auto& r = item.second;
            r.accepted_this_run = false;
            if (r.held || (r.state != State::unknown && !r.cancel_pending)) continue;
            r.held = true;
            ++held_;
            if (r.state == State::unknown) ++held_unknown_[static_cast<size_t>(r.session)];
        }
        unknown_ = 0;
        pending_cancels_ = 0;
        limit_batch_ = false;
    }
    bool advance_day_locked(const std::string& today, std::string& error) {
        if (!ready(error)) return false;
        if (!valid_day(today) || today < day_) { error = "Invalid or backwards trading day"; return false; }
        if (today == day_) { error.clear(); return true; }
        if (has_unresolved() || held_) { error = "Prior trading day has unresolved orders"; return false; }
        if (!append("DAY " + today + "\n", error)) return false;
        reset_day(today);
        ++revision_;
        error.clear();
        return true;
    }
    bool replay(const std::string& content, std::string& error) {
        if (content.empty() || content.back() != '\n') { error = "Ledger ends in a partial record"; return false; }
        std::istringstream input(content);
        std::string line;
        if (!std::getline(input, line) || line != "IMBALANCE_LEDGER 1") {
            error = "Invalid ledger header";
            return false;
        }
        while (std::getline(input, line)) {
            std::istringstream record(line);
            std::string type;
            if (!(record >> type)) { error = "Empty ledger record"; return false; }
            if (type == "DAY") {
                std::string day;
                if (!(record >> day) || !valid_day(day) || (!day_.empty() && day <= day_) ||
                    (!day_.empty() && (has_unresolved() || held_))) {
                    error = "Invalid ledger trading day transition";
                    return false;
                }
                reset_day(day);
            } else if (type == "LIVE_DAY") {
                std::string day;
                if (!(record >> day) || !can_isolate(day)) {
                    error = "Invalid live day boundary";
                    return false;
                }
                isolate_history(day);
                ++revision_;
            } else {
                int raw_session = -1;
                std::string symbol;
                if (day_.empty() || !(record >> raw_session >> std::quoted(symbol)) ||
                    raw_session < 0 || raw_session > 1 || !market::valid_symbol(symbol)) {
                    error = "Invalid ledger event";
                    return false;
                }
                const Session session = static_cast<Session>(raw_session);
                const std::string key = key_for(session, symbol);
                auto it = records_.find(key);
                if (type == "RESERVE") {
                    if (pending_cancels_ && limit_batch_) {
                        error = "Reservation during unresolved limit cancellation";
                        return false;
                    }
                    if (it != records_.end()) { error = "Duplicate ledger reservation"; return false; }
                    records_.emplace(key, Record{session, symbol, State::reserved});
                    ++reserved_[static_cast<size_t>(session)];
                    has_attempt_history_ = true;
                    ++revision_;
                } else if (type == "REQUEST" || type == "REQUEST_HINT" || type == "ORDER" ||
                           type == "REQUEST_OBS" || type == "ORDER_OBS") {
                    std::string reference;
                    const bool order_number = type == "ORDER" || type == "ORDER_OBS";
                    if (it == records_.end() || !(record >> std::quoted(reference)) ||
                        !can_remember(it->second, order_number, reference)) {
                        error = "Invalid ledger order reference; preserve ledger and reconcile before trading";
                        return false;
                    }
                    if (type == "REQUEST_HINT" || type == "REQUEST_OBS") {
                        auto& hint = it->second.receipt_order;
                        if (!(record >> std::quoted(hint)) ||
                            ((!hint.empty() || type == "REQUEST_HINT") && !valid_trade_id(hint))) {
                            error = "Invalid receipt order constraint; preserve ledger and reconcile before trading";
                            return false;
                        }
                    }
                    if (type == "REQUEST_OBS" || type == "ORDER_OBS") {
                        int state = 0;
                        if (!(record >> state) || state < 4 || state > 9 || regressed(it->second.evidence(),state)) {
                            error = "Invalid order reference observation";
                            return false;
                        }
                        mark_observed(it->second,state);
                    }
                    remember(it->second, order_number, reference);
                } else if (type == "CONFLICT" || type == "INVALID_REPORT") {
                    int prior = 0, next = 0;
                    if (it == records_.end() || it->second.request_id.empty() || it->second.conflict_state ||
                        it->second.state == State::blocked ||
                        !(record >> prior >> next) || prior != it->second.evidence() ||
                        (type == "INVALID_REPORT" ? next != kInvalidReport || (it->second.order_number.empty() &&
                                                     it->second.state != State::reserved && it->second.state != State::unknown)
                                                  : next < 1 || next > 9 || !regressed(prior,next))) {
                        error = "Invalid order state conflict";
                        return false;
                    }
                    mark_conflict(it->second,next);
                } else if (type == "TERMINAL" || type == "PARTIAL") {
                    int state = 0;
                    if (it == records_.end() || it->second.order_number.empty() || it->second.terminal_state ||
                        (it->second.cancel_pending && type != "PARTIAL") || it->second.cancel_final_state ||
                        it->second.conflict_state ||
                        !(record >> state) || regressed(it->second.evidence(),state) ||
                        (type == "PARTIAL" ? state != 4 || it->second.partial : !valid_cancel_final(state))) {
                        error = "Invalid order observation";
                        return false;
                    }
                    mark_observed(it->second,state);
                    ++revision_;
                } else if (type == "LIMIT_CANCEL") {
                    std::string number;
                    if (it == records_.end() || !(record >> std::quoted(number)) ||
                        !can_limit_cancel(it->second, number)) {
                        error = "Invalid or duplicate limit cancel attempt";
                        return false;
                    }
                    mark_cancel(it->second, true);
                } else if (type == "CANCEL_TRY") {
                    if (it == records_.end() || has_unresolved() || !can_cancel(it->second)) {
                        error = "Invalid or duplicate cancel attempt";
                        return false;
                    }
                    mark_cancel(it->second);
                } else if (type == "CANCEL_OBS" || type == "CANCEL_FINAL") {
                    int terminal_state = 0;
                    if (it == records_.end() || !it->second.cancel_pending ||
                        (type == "CANCEL_OBS" && it->second.cancel_observation) ||
                        !(record >> terminal_state) || !valid_cancel_final(terminal_state) ||
                        regressed(it->second.evidence(),terminal_state)) {
                        error = "Invalid cancel outcome";
                        return false;
                    }
                    if (type == "CANCEL_OBS") {
                        it->second.cancel_observation = terminal_state;
                        ++revision_;
                    } else mark_cancel_final(it->second, terminal_state);
                } else {
                    if (it == records_.end()) { error = "Ledger event without reservation"; return false; }
                    State target;
                    if (type == "ACCEPT") target = State::accepted;
                    else if (type == "REJECT") target = State::rejected;
                    else if (type == "BLOCK") target = State::blocked;
                    else if (type == "UNKNOWN") target = State::unknown;
                    else if (type == "RESOLVE_ACCEPT") target = State::accepted;
                    else if (type == "RESOLVE_REJECT") target = State::rejected;
                    else { error = "Unknown ledger event"; return false; }
                    const bool resolve = type == "RESOLVE_ACCEPT" || type == "RESOLVE_REJECT";
                    if (it->second.state != (resolve ? State::unknown : State::reserved) ||
                        !compatible_outcome(it->second,target)) {
                        error = "Invalid ledger event transition";
                        return false;
                    }
                    transition(it->second, target);
                }
            }
            record >> std::ws;
            if (!record.eof()) { error = "Unexpected ledger data"; return false; }
        }
        if (day_.empty()) { error = "Ledger has no trading day"; return false; }
        return true;
    }
};

} // namespace trading_ledger
