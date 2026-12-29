#pragma once

#include "symbol_blacklist.h"

#include <windows.h>
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace market { struct Row; struct WireStats; }
namespace feed_diagnostics { struct Receipt; }
namespace auto_live { struct Plan; }
namespace auto_exits { struct Snapshot; }
namespace auto_live_runtime {

inline std::string blacklist_text(const symbol_blacklist::List& symbols) {
    return symbol_blacklist::format(symbol_blacklist::qualified_entries(symbols));
}

inline bool same_blacklist(const std::optional<std::string>& displayed,const symbol_blacklist::LockedList& saved) {
    return displayed && *displayed==blacklist_text(saved.symbols);
}

inline constexpr char blacklist_change_notice[] =
    "Not armed: blacklist changed. Check the current list before enabling.";

enum class StartOutcome {
    none, blocked, ledger_unavailable,
    window_ended, clock_or_window, feed_failed, stopped_before_arm, armed,
    other_live_copy, installation_unverified, clock_offset, clock_step, clock_unverified,
    blacklist_changed
};

// Presentation only. Never pass an advisory reading back to the trading guard.
struct ClockReading {
    enum class State { unavailable, in_range, quote_risk, offset, conflict, step };
    State state = State::unavailable;
    long long server_minus_pc_ms = 0;
};
ClockReading check_clock(const std::atomic_bool& stop);
int clock_start_limit_ms();

// Immutable at click. Only the saved preset supplies filters, quantity and
// cushions. Route tokens are never broker template names or retry choices.
struct WindowChoice {
    size_t slot = 0; // Open 1, Open 2, Close 1, Close 2.
    size_t preset = 0;
    std::wstring time;
    std::string market, route, method, exits;
};

struct Interaction {
    std::atomic_bool& stop;
    std::ostream& out;
    std::function<bool(const std::string& summary, const std::string& confirmation)> confirm;
    std::function<void(const std::filesystem::path&)> log_path;
    void (*display)(const market::Row&, unsigned long long, bool) = nullptr;
    std::string strategy_snapshot{};
    void (*publish)(const auto_live::Plan&,unsigned long long,size_t) = nullptr;
    // Per-run choices, never inferred from a stale INI or from text the user can edit.
    std::shared_ptr<const auto_exits::Snapshot> exit_snapshot{};
    std::string open_entry{},close_entry{};
    void (*diagnostics)(const market::WireStats&, const feed_diagnostics::Receipt&) = nullptr;
    // Hand off the board only after all interactive startup checks have passed.
    std::function<bool()> take_feed{};
    StartOutcome outcome = StartOutcome::none;
    std::string blocker{}; // Local summary, never a trading or reconciliation input.
    bool direct_enable = false; // Set only by a new click on the live Enable button.
    SYSTEMTIME click_utc{}; // Capture before settings IO; a slow start must not move the click to tomorrow.
    std::function<bool(const std::string&)> schedule{}; // ET label while waiting; empty at preflight.
    std::function<void(ClockReading)> clock_report{};
    std::vector<WindowChoice> windows{};
    std::shared_ptr<const auto_exits::Snapshot> second_exit_snapshot{};
    // Canonical, market-qualified entries visible at the click; empty differs from unavailable.
    std::optional<std::string> blacklist_snapshot{};
};

int start(std::vector<std::wstring> arguments, Interaction& ui);
int check_entry_route(const std::filesystem::path& dir, const std::string& market,
                      const std::string& route, Interaction& ui);
int capture_exit_evidence(Interaction& ui);

} // namespace auto_live_runtime
