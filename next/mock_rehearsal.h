#pragma once

// Include Winsock before Windows headers used by the replay.
#include "mock_cancel.h"
#include "strategy_replay.h"
#include "exchange_calendar.h"
#include <atomic>
#include <filesystem>
#include <iostream>
#include <locale>

namespace mock_rehearsal {

enum class Scenario { open, partial, lost_lookup };
constexpr long long kPriceScale = 100000000;

struct Limits {
    int start = -1;
    int end = -1;
    long long shares = 0;
    long long dollars = 0;
};

inline int minute(const std::string& value) {
    if (value.size() != 5 || value[2] != ':' ||
        value.find_first_not_of("0123456789", 0) != 2 ||
        value.find_first_not_of("0123456789", 3) != std::string::npos) return -1;
    const int hour = (value[0] - '0') * 10 + value[1] - '0';
    const int minute = (value[3] - '0') * 10 + value[4] - '0';
    return hour < 24 && minute < 60 ? hour * 60 + minute : -1;
}

inline bool parse_limits(const std::string& window, const std::string& shares,
                         const std::string& dollars, Limits& result) {
    if (window.size() != 11 || window[5] != '-') return false;
    result.start = minute(window.substr(0, 5));
    result.end = minute(window.substr(6, 5));
    return result.start >= 0 && result.start < result.end &&
        market::integer(shares, result.shares) && result.shares > 0 &&
        market::integer(dollars, result.dollars) && result.dollars > 0 && result.dollars <= 10000000000LL;
}

// This exchange only consumes in-process requests. It has no network address.
class Exchange {
public:
    explicit Exchange(Scenario scenario) : scenario_(scenario) {}

    void expect(const live_order::Ticket& ticket, long long shares) {
        expected_ = live_order::execute_path(ticket);
        shares_ = shares;
        sell_ = ticket.side != "buy";
    }

    order_acceptance::Reply operator()(const std::string& path) {
        if (!expected_.empty() && path == expected_) {
            expected_.clear();
            const std::string id = std::to_string(7000000 + ++submissions);
            const long long fill = scenario_ == Scenario::partial ? shares_ / 2 : 0;
            orders_.emplace(id, Order{fill ? 4 : 3, sell_ ? -fill : fill});
            return ok(id);
        }
        if (const auto* order = find(path, "/GetOrderNumber?requestid=")) {
            if (scenario_ == Scenario::lost_lookup && !dropped_) {
                dropped_ = true;
                return {};
            }
            return ok(number_prefix + order->first);
        }
        if (const auto* order = find(path, "/GetOrderState?ordernumber=" + number_prefix)) {
            const auto state = order->second.state;
            const char* description = state == 3 ? "Accepted" : state == 4 ? "Part Filled" :
                                      state == 5 ? "Part Cancelled" : "Cancelled";
            return ok("<OrderState state=\"" + std::to_string(state) + "\" description=\"" + description +
                      "\" fillCount=\"" + (order->second.position ? "1" : "0") + "\" />");
        }
        if (auto* order = find(path, "/CancelOrder?type=ordernumber&ordernumber=" + number_prefix)) {
            ++cancels;
            order->second.state = order->second.state == 4 ? 5 : 8;
            return ok("");
        }
        return {};
    }

    long long position(const std::string& order_number) const {
        if (order_number.compare(0, number_prefix.size(), number_prefix) != 0) return 0;
        const auto found = orders_.find(order_number.substr(number_prefix.size()));
        return found == orders_.end() ? 0 : found->second.position;
    }

    size_t submissions = 0;
    size_t cancels = 0;

private:
    // Eight padded user characters and a 21-character synthetic number.
    inline static const std::string number_prefix = "MOCK____00000000M17E4C";
    struct Order { int state; long long position; };
    using Orders = std::map<std::string, Order>;
    Scenario scenario_;
    Orders orders_;
    std::string expected_;
    long long shares_ = 0;
    bool sell_ = false;
    bool dropped_ = false;

    Orders::value_type* find(const std::string& path, const std::string& prefix) {
        if (path.compare(0, prefix.size(), prefix) != 0) return nullptr;
        const auto order = orders_.find(path.substr(prefix.size()));
        return order == orders_.end() ? nullptr : &*order;
    }

    static order_acceptance::Reply ok(const std::string& content) {
        return {200, true, "<Response><Success>true</Success><Content>" + content +
                           "</Content><Errors></Errors></Response>"};
    }
};

inline bool make_ticket(const market::Row& row, const simulation::Settings& settings,
                        live_order::Ticket& ticket, long long& price_units) {
    double price = 0;
    if (!simulation::simulated_entry(row,settings,price)) return false;
    std::ostringstream limit;
    limit.imbue(std::locale::classic());
    limit << std::fixed << std::setprecision(8) << price;
    double encoded_price = 0;
    if (!market::number(limit.str(), encoded_price) || encoded_price != price) return false;
    price_units = std::llround(price * kPriceScale);
    if (price_units <= 0) return false;
    const bool buy = row.side == "B";
    constexpr const char* routes[] = {"Limit DAY", "Limit IOC", "EDGA ROUT Limit DAY"};
    if (settings.route<0 || settings.route>=static_cast<int>(std::size(routes))) return false;
    ticket = {"MOCK", row.symbol, buy ? "buy" : "short", std::to_string(settings.shares),
              limit.str(), std::string(buy ? "Mock Buy " : "Mock Short ") + routes[settings.route]};
    std::string error;
    return live_order::valid_ticket(ticket, error);
}

inline std::atomic_bool interrupted{false};

inline BOOL WINAPI handle_stop(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    interrupted = true;
    return TRUE;
}

template<class MockExchange>
int run_with_exchange(const std::vector<market::Row>& ranked, const simulation::Settings& settings,
                      simulation::Session session, const std::string& cutoff, const Limits& limits,
                      Scenario scenario, const std::wstring& directory, MockExchange& exchange) {
    using trading_desk::Result;
    using trading_ledger::Ledger;
    using trading_ledger::OpenResult;
    using trading_ledger::State;

    SYSTEMTIME utc{}, et{};
    unsigned long long timestamp = 0;
    std::string day, error;
    if (!strategy_replay::parse_utc(cutoff, timestamp, &utc) ||
        !trading_ledger::eastern_time(utc, et, day, error)) {
        std::cerr << "Cannot check the replay time in Eastern time.\n";
        return 2;
    }
    const auto calendar = exchange_calendar::us_equities(et.wYear, et.wMonth, et.wDay, et.wDayOfWeek);
    if (calendar == exchange_calendar::Status::unverified) {
        std::cout << "BLOCKED: No verified US equities calendar for Eastern date " << day << ".\n";
        return 1;
    }
    if (calendar == exchange_calendar::Status::closed) {
        std::cout << "BLOCKED: US equities market closed on Eastern date " << day << ".\n";
        return 1;
    }
    const bool opening = session == simulation::Session::opening;
    const int close_minute = calendar == exchange_calendar::Status::early_close
        ? exchange_calendar::kEarlyClose : exchange_calendar::kClose;
    std::cout << "US equities calendar (Eastern): " << day
              << (close_minute == exchange_calendar::kEarlyClose ? " 09:30-13:00 (early close)\n" : " 09:30-16:00\n");
    if (limits.end > (opening ? exchange_calendar::kOpen : close_minute) ||
        (!opening && limits.start < exchange_calendar::kOpen)) {
        std::cout << "BLOCKED: Mock Eastern window conflicts with the exchange calendar.\n";
        return 1;
    }
    const int local_minute = et.wHour * 60 + et.wMinute;
    if (local_minute < limits.start || local_minute >= limits.end) {
        std::cout << "BLOCKED: Outside the mock Eastern window.\n";
        return 1;
    }
    if (settings.shares > limits.shares) {
        std::cout << "BLOCKED: Above the maximum shares per order.\n";
        return 1;
    }
    // A window is not an order type. Both continuous methods work in either window.
    std::error_code path_error;
    const auto workspace = std::filesystem::absolute(directory, path_error);
    if (path_error || !std::filesystem::create_directory(workspace, path_error)) {
        std::cerr << "Mock ledger needs a new directory with an existing parent; nothing is overwritten.\n";
        return 2;
    }
    const auto path = (workspace / L"mock_order_ledger.txt").wstring();
    const auto stop_path = (workspace / L"STOP").wstring();
    if (!SetConsoleCtrlHandler(handle_stop, TRUE)) {
        std::cerr << "Cannot establish the mock stop handler.\n";
        return 2;
    }
    const auto running = [&] {
        // An unreadable or missing parent must not allow dispatch.
        return !interrupted && GetFileAttributesW(stop_path.c_str()) == INVALID_FILE_ATTRIBUTES &&
            GetLastError() == ERROR_FILE_NOT_FOUND;
    };
    std::wcout << L"Mock ledger: " << path << L'\n' << std::flush;
    std::cout << "Replay Eastern day: " << day << '\n';
    long long budget = limits.dollars * kPriceScale;
    const long long cap = opening ? settings.opening_cap : settings.closing_cap;
    long long attempts = 0;
    bool blocked = false;
    {
        Ledger ledger;
        if (ledger.open(path, day, error) != OpenResult::ready) {
            std::cerr << error << '\n';
            return 2;
        }
        for (const auto& row : ranked) {
            if (!running()) { std::cout << "BLOCKED: Mock run stopped.\n"; blocked = true; break; }
            if (attempts >= cap) { std::cout << "Mock attempt cap reached.\n"; break; }
            live_order::Ticket ticket;
            long long units = 0;
            if (!make_ticket(row, settings, ticket, units)) {
                std::cout << "Skipped " << row.symbol << ": no valid mock ticket.\n";
                continue;
            }
            if (settings.shares > budget / units) {
                std::cout << "Skipped " << row.symbol << ": mock gross notional cap.\n";
                continue;
            }
            ++attempts;
            budget -= units * settings.shares;
            exchange.expect(ticket, settings.shares);
            const auto result = trading_desk::dispatch(ledger, ticket, day, exchange, running, error);
            if (result != Result::accepted && result != Result::rejected) {
                std::cout << "BLOCKED: " << row.symbol << ": " << error << '\n';
                blocked = true;
                break;
            }
            std::cout << row.symbol << ' ' << ticket.side << ' ' << ticket.shares << " @ " << ticket.price
                      << (result == Result::accepted ? " MOCK TRACKED\n" : " MOCK REJECTED\n");
        }
        if (scenario == Scenario::partial && !blocked) {
            for (const auto& order : ledger.snapshot().records) {
                if (!running()) { blocked = true; break; }
                if (order.state != State::accepted) continue;
                const int status = trading_desk::cancel(ledger, order, day, exchange, running, error);
                if (status != 5 && status != 8) { std::cout << "BLOCKED: " << error << '\n'; blocked = true; break; }
                std::cout << "Mock cancel " << order.symbol << ": state=" << status << ", position="
                          << exchange.position(order.order_number) << '\n';
            }
        }
    }

    Ledger reopened;
    const auto restored = reopened.open(path, day, error);
    if (restored == OpenResult::error) { std::cerr << error << '\n'; return 2; }
    const auto state = reopened.snapshot();
    std::cout << "Reopened mock ledger: records=" << state.records.size()
              << ", review=" << (state.review_required ? "required" : "none") << '\n';
    for (const auto& order : state.records) {
        if (order.state != State::unknown) continue;
        const int status = trading_desk::sync(reopened, order, day, day, exchange, error);
        std::cout << "Mock lookup after reopen " << order.symbol << ": state=" << status << "; no resend\n";
    }
    std::cout << "Mock exchange: submissions=" << exchange.submissions << ", cancels=" << exchange.cancels << '\n';
    return blocked ? 1 : 0;
}

inline int run(const std::vector<market::Row>& ranked, const simulation::Settings& settings,
               simulation::Session session, const std::string& cutoff, const Limits& limits,
               Scenario scenario, const std::wstring& directory) {
    Exchange exchange(scenario);
    return run_with_exchange(ranked, settings, session, cutoff, limits, scenario, directory, exchange);
}

} // namespace mock_rehearsal
