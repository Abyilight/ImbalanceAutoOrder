#define WIN32_LEAN_AND_MEAN
#define IMBALANCE_LEDGER_REVIEW_ONLY
#include "trading_desk.h"
#include "live_session.h"
#include "paper_workspace.h"
#include "catalog_launcher.h"
#include "prior_review_dialog.h"
#include <iostream>

namespace {
using namespace trading_ledger;

using namespace live_session;

bool read(const std::string& prompt, std::string& value) {
    std::cout << prompt << std::flush;
    return static_cast<bool>(std::getline(std::cin, value));
}

bool confirm(const std::string& expected) {
    std::string answer;
    return read("Type " + expected + " to confirm: ", answer) && answer == expected;
}

bool pending(const Record& record) {
    return record.state == State::unknown || record.state == State::reserved || record.cancel_pending;
}

void display(const Snapshot& state, const std::string& today, bool pending_only) {
    if (!state.available) {
        std::cout << "Ledger unavailable. Keep trading stopped; preserve all records.\n";
        return;
    }
    std::cout << "Eastern ledger date: " << state.day << "; " << state.counts() << '\n';
    const bool date_ok = valid_day(today) && valid_day(state.day) && state.day <= today;
    const bool prior = date_ok && state.day < today;
    if (!date_ok) std::cout << "Cannot verify the trading dates. Stop and check the clock.\n";
    else std::cout << "Today (ET): " << today << (prior ? " (prior-day ledger; no status queries)\n" : "\n");
    const auto count = std::count_if(state.records.begin(), state.records.end(), pending);
    std::cout << "Unresolved claims: " << count << (pending_only ? " (list shows all claims)\n" : "\n");
    for (const auto& record : state.records) {
        if (pending_only && !pending(record)) continue;
        std::cout << record.symbol << (record.session == Session::closing ? " [exit]  " : " [entry]  ")
                  << paper_workspace::state_name(record.state);
        std::cout << "  request=" << (record.request_id.empty() ? "-" : record.request_id)
                  << "  order=" << (record.order_number.empty() ? "-" : record.order_number);
        if (!record.receipt_order.empty() && record.order_number.empty())
            std::cout << "  unverified receipt order=" << record.receipt_order;
        if (record.terminal_state) std::cout << "  terminal state=" << record.terminal_state;
        if (record.partial) std::cout << "  partial observed";
        if (record.cancel_observation) std::cout << "  cancel receipt state=" << record.cancel_observation;
        if (record.conflict_state == kInvalidReport) std::cout << "  INVALID REPORT (cancel disabled)";
        else if (record.conflict_state) std::cout << "  CONFLICT " << record.evidence() << " -> "
                                             << record.conflict_state << " (cancel disabled)";
        if (record.cancel_pending) std::cout << "  cancel pending";
        if (record.cancel_final_state) std::cout << "  terminal state=" << record.cancel_final_state;
        std::cout << '\n';
        if (!pending(record) || !date_ok) continue;
        if (record.cancel_pending)
            std::cout << (prior ? "  Verify the original terminal state in PPro8 before resolve.\n"
                                : "  Use status for today's pending cancel. Never repeat the cancel.\n");
        else if (record.state == State::reserved)
            std::cout << "  Unfinished reservation. Leave locked.\n";
        else if (!prior && !record.conflict_state && (!record.request_id.empty() || !record.order_number.empty()))
            std::cout << "  Use status to check today's order. If still unknown, verify independently.\n";
        else
            std::cout << "  Manual check only. Use resolve only after independent verification.\n";
    }
    if (!date_ok) return;
    if (state.unresolved) {
        std::cout << "LOCKED: review cannot clear unresolved orders or cancels. Do not resend.\n"
                     "Check PPro8 for the original date, user, order, fills and positions.\n"
                     "Enter the command, then the exact symbol including suffix. Choose entry or exit if asked.\n"
                     "If unsure, exit and leave locked. After all claims are reconciled, use review.\n";
    } else if (state.review_required) {
        std::cout << "Account review required. Use list; independently check all orders, fills and positions\n"
                     "in PPro8 before review. Reopening requires another review.\n";
    } else {
        std::cout << "No ledger review requested in this session. This does not verify positions.\n";
    }
}

void display_current(const Snapshot& state, bool pending_only) {
    std::string today, error;
    if (!eastern_day(today,error)) today.clear();
    display(state,today,pending_only);
}

void report_state(int state) {
    const char* names[] = {"Unconfirmed", "Holding", "Pending", "Accepted/open", "Partially filled/open",
        "Partially cancelled", "Multi Filled", "Filled", "Cancelled", "Rejected"};
    if (state >= 0 && state < static_cast<int>(std::size(names))) std::cout << names[state] << '\n';
}

// Only two status lookups are permitted. Never accept a target from the console.
bool status_query(const std::string& target) {
    for (const std::string_view prefix : {"/GetOrderNumber?requestid=", "/GetOrderState?ordernumber="}) {
        if (target.compare(0, prefix.size(), prefix)==0)
            return valid_trade_id(target.substr(prefix.size()));
    }
    return false;
}

// Only the unambiguous legacy case: a single prior-day entry with no
// identifiers or later evidence. All other cases keep the full console flow.
bool simple_prior_entry(const Snapshot& saved, const std::string& today) {
    if (!saved.available || !saved.review_required || !saved.unresolved || saved.records.size() != 1 ||
        !valid_day(saved.day) || !valid_day(today) || saved.day >= today) return false;
    const auto& row = saved.records.front();
    return row.session == Session::opening && row.state == State::unknown && market::valid_symbol(row.symbol) &&
        row.request_id.empty() && row.order_number.empty() && row.receipt_order.empty() &&
        !row.conflict_state && !row.cancel_pending && !row.evidence() && !row.accepted_this_run;
}

enum class GuidedResult { console, canceled, failed, recorded };

template<class Prompt, class Verify>
GuidedResult guide_prior_entry(Ledger& ledger, const std::string& user, const std::string& today,
                               Prompt prompt, Verify verify, std::string& error) {
    const auto saved = ledger.snapshot();
    if (!simple_prior_entry(saved,today)) return GuidedResult::console;
    const auto& row = saved.records.front();
    if (!prompt(user,saved.day,row.symbol)) return GuidedResult::canceled;
    // The review process holds the exclusive ledger lock. Recheck the bound
    // PPro8 identity, ET date and revision after the manual dialog, not before.
    error.clear();
    std::string after;
    if (!verify(after,error) || after != today || ledger.revision() != saved.revision) {
        if (error.empty()) error = "Trading day or ledger changed. Check the account again.";
        return GuidedResult::failed;
    }
    // Same conservative claim as manual 'resolve'. No fill is inferred.
    // In particular this does NOT confirm account review or advance the date.
    return ledger.reconcile(row.session,row.symbol,State::accepted,saved.day,error)
        ? GuidedResult::recorded : GuidedResult::failed;
}

void process_record(Ledger& ledger, const SessionBinding& binding, const std::string& action) {
    if (action != "status" && action != "resolve") return;
    std::string symbol, error;
    if (!read("Claimed symbol: ", symbol)) return;
    const auto snapshot = ledger.snapshot();
    auto found = std::find_if(snapshot.records.begin(), snapshot.records.end(), [&](const Record& row) {
        return row.symbol == symbol;
    });
    if (!snapshot.available || found == snapshot.records.end()) { std::cout << "No accessible owned record.\n"; return; }
    const auto other = std::find_if(found + 1, snapshot.records.end(), [&](const Record& row) {
        return row.symbol == symbol;
    });
    if (other != snapshot.records.end()) {
        std::string leg;
        if (!read("Select entry or exit for this symbol: ", leg) || (leg != "entry" && leg != "exit")) return;
        const auto chosen = leg == "exit" ? Session::closing : Session::opening;
        if (found->session != chosen) found = other;
    }
    std::string current;
    if (!eastern_day(current,error)) { std::cout << error << '\n'; return; }
    if (action == "status" && snapshot.day != current) {
        std::cout << "Cross-day status blocked. Review original-day orders, fills and positions in PPro8."
                     " Use resolve only after independent verification.\n";
        return;
    }
    int terminal = 0;
    if (action == "resolve") {
        const bool prior_cancel = found->cancel_pending && snapshot.day < current;
        if (snapshot.day > current || (!prior_cancel && found->state != State::unknown)) {
            std::cout << "Resolve requires UNKNOWN or a prior-day pending cancel. For today's cancel use status.\n";
            return;
        }
        std::cout << "Independently check PPro8 history for this date, user, leg, order, fills and positions."
                     " Leave locked if uncertain. The symbol stays claimed.\n";
        std::string identity = "RECONCILED " + snapshot.day + " " + binding.user +
            (found->session == Session::closing ? " exit " : " entry ") + symbol +
            " request=" + (found->request_id.empty() ? "-" : found->request_id) +
            " order=" + (found->order_number.empty() ? "-" : found->order_number);
        if (prior_cancel) {
            std::string code;
            std::cout << identity << "\n5 Part Cancelled / 6 Multi Filled / 7 Filled / 8 Cancelled / 9 Rejected\n";
            if (!read("Independently verified original terminal state (5-9), blank to abort: ",code) ||
                code.size()!=1 || code[0]<'5' || code[0]>'9') return;
            terminal = code[0]-'0';
            report_state(terminal);
            identity += " terminal=" + code;
        } else {
            std::cout << (found->terminal_state == 9 && !found->conflict_state
                ? "This records REJECTED based on the existing terminal state.\n"
                : "This counts the claim as ACCEPTED for safety, not proof of acceptance or a fill.\n");
        }
        if (!confirm(identity)) { std::cout << "Not confirmed. No change made.\n"; return; }
    }
    VerifiedGateway gateway;
    if (!gateway.open(binding, error)) { std::cout << error << '\n'; return; }
    std::string verified;
    if (!eastern_day(verified,error) || verified != current) {
        std::cout << "Trading date changed or could not be verified. No change made.\n"; return;
    }
    if (terminal) {
        if (!trading_desk::resolve_prior_cancel(ledger,*found,snapshot.day,current,terminal,error))
            std::cout << error << '\n';
        else std::cout << "Prior cancel reconciled manually. Check all claims before review.\n";
        return;
    }
    if (action == "resolve") {
        // Charge the uncertain attempt as accepted; never restore same-day eligibility.
        const auto outcome = found->terminal_state == 9 && !found->conflict_state ? State::rejected : State::accepted;
        if (!ledger.reconcile(found->session, symbol, outcome, snapshot.day, error)) std::cout << error << '\n';
        else std::cout << "Manual reconciliation recorded. Symbol stays claimed for that day.\n";
        return;
    }
    const auto same_day = [&] {
        std::string observed, why;
        return eastern_day(observed,why) && observed == current;
    };
    auto query = [&](const std::string& target) -> order_acceptance::Reply {
        if (!status_query(target)) return {0, false, {}, true};
        return gateway(target, same_day);
    };
    report_state(trading_desk::sync(ledger, *found, snapshot.day, current, query, error, same_day));
    if (!error.empty()) std::cout << error << '\n';
}

void review(Ledger& ledger, const SessionBinding& binding) {
    const auto snapshot = ledger.snapshot();
    display_current(snapshot,false);
    if (!snapshot.available || !snapshot.review_required || snapshot.unresolved) return;
    std::cout << "Independently review existing orders, fills and positions in PPro8, including prior days.\n";
    if (!confirm("REVIEW " + binding.user)) return;
    std::string day, error;
    VerifiedGateway gateway;
    if (!eastern_day(day, error) || !gateway.open(binding, error) ||
        !ledger.confirm_review(snapshot.revision, error) || !ledger.advance_day(day, error)) std::cout << error << '\n';
    else std::cout << "Review saved for this session. Same-day symbol claims are retained.\n";
}

void usage() {
    std::cout << "ImbalanceLedgerReview.exe [--guided-en | --guided-zh | --console]\n"
                 "Ledger reconciliation only. No order placement or cancellation.\n";
}
} // namespace

bool live_order::review_query_allowed(const std::string& target) {
    return target == kGetEnvironment || status_query(target);
}

static bool use_chinese(int argc, wchar_t** argv) {
    return argc == 1 ? PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE
                     : argc == 2 && std::wstring(argv[1]) == L"--guided-zh";
}

static int run_review(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--help") { usage(); return 0; }
    const bool chinese = use_chinese(argc,argv);
    const bool guided = argc == 1 || chinese || (argc == 2 && std::wstring(argv[1]) == L"--guided-en");
    if (!guided && (argc != 2 || std::wstring(argv[1]) != L"--console")) { usage(); return 2; }
    DWORD console = 0;
    if (!GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &console) ||
        !GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &console)) return 2;
    const auto startup_error = [&](const std::string& message) {
        std::cerr << message << '\n';
        std::string ignored;
        read("Press Enter to close this window.", ignored);
        return 2;
    };
    if (!no_legacy_receipt()) {
        return startup_error("The previous single-order receipt exists or could not be checked. Reconcile it before changing tools.");
    }
    WSADATA sockets{};
    if (WSAStartup(MAKEWORD(2, 2), &sockets) != 0) return startup_error("Cannot initialize Windows networking.");
    SessionBinding binding;
    std::string date, error;
    std::cout << "Detecting local PPro8 via PProAPI. No order will be sent.\n" << std::flush;
    if (!discover_session({}, binding, error)) {
        WSACleanup();
        return startup_error("Live workspace locked: " + error);
    }
    LedgerBinding workspace;
    Ledger ledger;
    if (!eastern_day(date, error) ||
        workspace.open(binding.user, ledger, date, error) == OpenResult::error) {
        WSACleanup();
        return startup_error("Cannot open durable live workspace: " + error);
    }
    std::cout << "Local PPro8 Live on port " << binding.endpoint.port << ", user " << binding.user
              << ". Shared Live ledger v2. Do not run older senders.\n";
    std::cout << "Ledger review only. No order placement or cancellation. Close before automatic trading.\n";
    display(ledger.snapshot(),date,true);
    if (guided) {
        const auto result = guide_prior_entry(ledger, binding.user, date,
            [chinese](const std::string& user, const std::string& prior, const std::string& symbol) {
                return prior_review_dialog::show(user,prior,symbol,chinese);
            },
            [&](std::string& after, std::string& reason) {
                VerifiedGateway gateway;
                return gateway.open(binding,reason) && eastern_day(after,reason);
            }, error);
        if (result != GuidedResult::console) {
            WSACleanup();
            if (result == GuidedResult::failed) return startup_error("Review failed: " + error);
            return result == GuidedResult::recorded ? catalog_launcher::kClaimRecorded : 1;
        }
    }
    std::string action;
    while (read("pending / list / check / status / resolve / review / exit > ", action) && action != "exit") {
        if (action == "pending" || action == "list") display_current(ledger.snapshot(),action == "pending");
        else if (action == "check") {
            VerifiedGateway gateway;
            if (gateway.open(binding, error)) std::cout << "Verified PProAPI Live for " << binding.user << ". No order sent.\n";
            else std::cout << "Live connection not verified: " << error << '\n';
        } else if (action == "review") review(ledger, binding);
        else if (action == "status" || action == "resolve") {
            process_record(ledger, binding, action);
            display_current(ledger.snapshot(),true);
        }
        else std::cout << "Unknown command. Ledger review only.\n";
    }
    WSACleanup();
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    const int result = run_review(argc,argv);
    // A directly launched helper has no parent panel to report completion.
    // Release the ledger and session lock before showing this notice.
    if (argc == 1 && result == catalog_launcher::kClaimRecorded) {
        MessageBoxW(nullptr,use_chinese(argc,argv)
            ? L"\u5df2\u8bb0\u5f55\u539f\u65e5\u6838\u5bf9\u7ed3\u679c\u3002\u672a\u542f\u7528\u4ea4\u6613\u3002"
            : L"Prior claim recorded. No strategy was started.",
            L"Imbalance - Ledger review", MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    return result;
}
