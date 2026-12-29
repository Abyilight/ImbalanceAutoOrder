#pragma once

#include <windows.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <thread>
#include "auto_live_runtime.h"
#include "panel_language.h"
#include "ui_theme.h"

namespace market { struct Row; struct WireStats; }
namespace feed_diagnostics { struct Receipt; }
namespace auto_live { struct Plan; }

namespace auto_live_panel {

constexpr int kWidth = 1224;
constexpr int kHeight = 744;
enum EntryField { kEntryShares = 200, kEntryOpenCap, kEntryCloseCap, kEntryPct, kEntryAbsolute };
// Run-only selections; never imported or saved in a filter preset.
enum RunField { kFillUsd = 210, kFillShares, kFillSymbols,
                kNasdaqRoute=213, kOpenMoo=216, kOpenLoo, kCloseMoc, kCloseLoc,
                kNyseRoute=220, kNyMoo=223, kNyLoo, kNyMoc, kNyLoc,
                kAmexRoute=227, kAmMoo=230, kAmLoo, kAmMoc, kAmLoc, kUseOrderCap,
                kOpenEntryType=235, kCloseEntryType, kOpen2EntryType, kClose2EntryType };

struct ExitProbe;
struct ExitPicks;
struct SavedPresets;
struct Panel {
    std::filesystem::path directory;
    HWND window = nullptr;
    HFONT normal = nullptr, title = nullptr; // Borrowed from the main panel.
    HFONT section = nullptr, label = nullptr, note = nullptr, mono = nullptr; // Owned by the pane.
    HBRUSH background = nullptr, soft = nullptr;
    ui_theme::PaintSurface card;
    ULONG_PTR gdiplus = 0;
    HWND hover = nullptr;
    HWND limit_tips = nullptr;
    void (*back_to_strategies)() = nullptr;
    bool (*save_strategy)(std::string&) = nullptr;
    bool (*screen_config)(std::string&, std::string&) = nullptr;
    std::string (*main_market)(size_t&) = nullptr;
    bool (*main_short_only)() = nullptr;
    void (*reload_settings)() = nullptr;
    // Manual route selection belongs to this view, never to an imported settings file.
    std::wstring route_file;
    size_t route_preset = 0;
    std::string route_market, route_side, saved_shares;
    std::shared_ptr<SavedPresets> presets;
    std::string snapshot;
    int browsing_preset = 0;
    LRESULT previous_preset = CB_ERR;
    std::optional<std::string> displayed_blacklist;
    // Present only while the operator explicitly links the two run-only USD amounts.
    std::optional<std::wstring> independent_fill_usd;
    COLORREF exit_color = RGB(237,189,68);
    std::shared_ptr<ExitProbe> exit_probe;
    std::shared_ptr<ExitPicks> exit_picks;
    std::shared_ptr<ExitPicks> second_exit_picks;
    HWND exit_dialog = nullptr;
    bool share_limit_warning = false;
    bool enable_action = false; // Scoped to a live button click or Space release on the UI thread.
    std::atomic_bool stop{false};
    std::thread worker;
    panel_language::Captions captions;
    std::wstring activity;
    std::string exit_symbol;
    std::optional<double> exit_cntpx, entry_auction;
    // UI thread only. Asking is not a stop request; the worker can still take the feed.
    bool asking_close = false, closing = false, order_run = false;
    bool clock_syncing = false; // UI thread only. Covers UAC, sync and the fresh measurement.
    void (*clock_report)(auto_live_runtime::ClockReading) = nullptr;
    bool armed = false, review = false, owns_feed = false, exit_issue = false;
    bool second_exit_issue = false; // Which template selector resolves the first displayed error.
    std::string scheduled_et; // UI thread only; a pending click, never an armed feed.
    std::wstring live_budget; // UI thread: remaining / total, never a settings input.
    auto_live_runtime::StartOutcome outcome = auto_live_runtime::StartOutcome::none;
    std::string blocker; // Worker writes before posting completion, UI reads only after join.
    void (*startup_notice)(const char*) = nullptr;
    void (*switch_feed)(bool) = nullptr;
    void (*display)(const market::Row&, unsigned long long, bool) = nullptr;
    void (*publish)(const auto_live::Plan&,unsigned long long,size_t) = nullptr;
    void (*diagnostics)(const market::WireStats&, const feed_diagnostics::Receipt&) = nullptr;
};

bool create(Panel& panel, HWND parent, int x, int y, HFONT normal, HFONT title, void (*back)(),
            bool (*save_strategy)(std::string&) = nullptr);
void set_endpoint(Panel& panel, const std::string& caption);
void set_exit_reference(Panel& panel, const market::Row* row);
bool edit_symbol_filter(Panel& panel, std::string& filter);
void refresh_language(Panel& panel);
void refresh_exit_hint(Panel& panel);
bool idle_for_sync(const Panel& panel);
void focus(const Panel& panel);
void request_stop(Panel& panel);
// True means keep the host alive. Only an authorized close can resume after joining.
bool defer_parent_close(Panel& panel);

} // namespace auto_live_panel
