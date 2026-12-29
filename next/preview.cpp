#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <winhttp.h>
#include <uxtheme.h>
#include <objidl.h>
#pragma warning(push, 0)
#include <gdiplus.h>
#pragma warning(pop)
#include <atomic>
#include <array>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <memory>
#include <unordered_set>
#include "market.h"
#include "auto_live.h"
#include "focus_signals.h"
#include "imbalance_udp.h"
#include "simulation.h"
#include "preview_config.h"
#include "feed_diagnostics.h"
#include "panel_language.h"
#include "connect_dialog.h"
#include "ui_theme.h"
#include "input_style.h"
#include <cmath>
#ifdef IMBALANCE_LIVE_ENTRY
#include "auto_live_panel.h"
#include "clock_panel.h"
#include "catalog_launcher.h"
#include "live_session.h"
#include "local_ppro.h"
#else
#include "offline_feed.h"
#include "paper_workspace.h"
#endif

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

constexpr UINT kStatusMessage = WM_APP + 1;
constexpr UINT_PTR kRefreshTimer = 1;
enum Id {
    kDemo = 100, kConnect, kStop, kApply, kSymbol, kSide, kMarket,
    kSizeMin, kSizeMax, kAuctionMin, kAuctionMax, kContinuousMin,
    kContinuousMax, kPairedMin, kPairedMax, kPresetRank, kTop = 117,
    kApiPort, kUdpPort, kList, kStatus, kCount, kShares, kOpenCap, kCloseCap,
    kPct, kAbsolute, kOrderType, kSimOpen, kSimClose, kSimFlatOpen,
    kSimFlatClose, kSimReset, kSimLog, kStrategies, kAddStrategy, kSaveSettings,
    kListenUdp, kOpenFeed, kPaperOpen, kPaperClose, kPaperReview,
    kPaperUnknown, kPaperResolve, kPaperState, kPaperLog, kPaperView,
    // Keep retired command 148 unused so it cannot redirect to an active control.
    kAutoLive = 149, kLanguage, kEditSymbols, kStopRun, kMix, kBreadth, kWaiting, kExpand, kBoard, kFilters, kRefreshData,
    kMarketNyse, kMarketUnknown, kMarketAmex, kShowAll, kRankDirection, kClearFilters, kFilterNote, kCatalog, kFocus,
    kClockReading, kClockCheck, kClockSync
};

constexpr struct { int id; const char* name; int x, width; } kMarketChecks[] = {
    {kMarket, "NASDAQ", 132, 108}, {kMarketNyse, "NYSE", 262, 90},
    {kMarketAmex, "AMEX", 378, 92}, {kMarketUnknown, "UNKNOWN", 495, 129}
};
constexpr char kMissingMarket[] = "Select at least one market.";

enum class View { common, board, execution };
HWND g_filters=nullptr;
bool g_build_filters=false;
void open_filters(int column=-1);
void close_filters(bool discard);
View g_view=View::board;
View g_creating=View::common;
std::vector<std::pair<HWND,View>> g_views;
void switch_view(View view);
bool g_expanded=false;
bool g_show_all=false; // View only. Never write to a preset, strategy or subscription.
size_t g_board_matches=0;
HWND g_window = nullptr;
HWND g_page = nullptr;
HWND g_drag_view = nullptr;
ui_theme::PaintSurface g_drag_image;
HWND g_list = nullptr;
HWND g_status = nullptr;
HWND g_count = nullptr;
HWND g_signal=nullptr;
HWND g_feed_info=nullptr;
COLORREF g_signal_color=0;
std::atomic<ULONGLONG> g_bad_until{0};
HWND g_visible_metric = nullptr;
HWND g_held_metric = nullptr;
HWND g_update_metric = nullptr;
constexpr int kRefreshX=918;
constexpr int kShowAllX=800, kShowAllW=108;
constexpr int kVisibleX=205, kHeldX=375, kUpdatedX=545;
constexpr int kMetricW=140, kMetricY=350, kMetricH=25;
constexpr int kFiltersX=700;
constexpr int kRefreshW=143;
constexpr int kActionsY=332;
ULONGLONG g_feedback_until=0;
bool g_refresh_warning=false;
constexpr char kFilteredOut[]="No rows match the current filters.";
std::string g_empty_message;
panel_language::Captions g_captions;
std::map<int, std::vector<std::wstring>> g_combo_choices;
constexpr const char* kHeadings[] = {"Sym", "Side", "Size", "AucPx", "CntPx", "PV", "Market", "Age", "Data state"};
// A header click changes only the order of the existing Top N on this board.
// It must never mutate saved filters or the running strategy.
struct BoardSort {
    int column = -1;
    bool descending = true;
    void click(int value) {
        if (column != value) { column = value; descending = true; }
        else if (descending) descending = false;
        else *this = BoardSort{};
    }
} g_board_sort;

void update_headings() {
    for (int i = 0; i < static_cast<int>(std::size(kHeadings)); ++i) {
        auto heading = panel_language::translate(kHeadings[i]);
        if (i == g_board_sort.column) heading += g_board_sort.descending ? L"  \u25bc" : L"  \u25b2";
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        col.pszText = heading.data();
        SendMessageW(g_list, LVM_SETCOLUMNW, i, reinterpret_cast<LPARAM>(&col));
    }
    InvalidateRect(ListView_GetHeader(g_list), nullptr, FALSE);
}
#ifdef IMBALANCE_LIVE_ENTRY
constexpr UINT_PTR kLocalPproTimer = 2;
constexpr UINT_PTR kBoardCloseTimer = 3;
constexpr RECT kPproDot{916, 85, 924, 93};
constexpr int kAutoLiveY=127;
constexpr int kFooterY=885;
auto_live_panel::Panel g_auto_live;
constexpr UINT kClockReport=WM_APP+35;
clock_panel::Monitor g_clock;
clock_panel::Caption g_clock_caption;
bool g_sync_action=false;
struct AppliedRun { auto_live::Plan plan; ULONGLONG start; size_t boundary; };
std::shared_ptr<const AppliedRun> g_published,g_run;
std::unordered_set<std::string> g_live_top;
ULONGLONG g_expire_rank = 0;
int g_screen_second = -1; // Display only; the runner verifies ET again before dispatch.
void publish_run(const auto_live::Plan& plan, ULONGLONG start, size_t boundary) {
    std::atomic_store(&g_published,std::make_shared<const AppliedRun>(AppliedRun{plan,start,boundary}));
}
std::string g_symbol_filter_draft;
HWND g_ppro_status = nullptr;
constexpr const char* kStrategyTitle = "Switch preset";
constexpr const char* kSharedLimits = "Open and close attempt limits are shared across presets.";
constexpr const char* kLoadedSettings = "Filters and order settings loaded.";
constexpr const char* kSavedSettings = "Filters and order settings saved for the next run.";
constexpr const char* kAppliedFilter = "Filters applied. Save settings to use them in your next live run.";
#else
constexpr int kFooterY=885;
HWND g_sim_log = nullptr;
HWND g_paper_state = nullptr;
HWND g_paper_log = nullptr;
simulation::Engine g_simulation;
paper_workspace::Workspace g_paper;
constexpr const char* kStrategyTitle = "Switch preview preset";
constexpr const char* kSharedLimits = "Simulation caps remain shared across presets.";
constexpr const char* kLoadedSettings =
    "Preview settings loaded. Scratch records are not saved; durable paper history is separate.";
constexpr const char* kSavedSettings =
    "Preview settings saved. Scratch records are not saved; durable paper history is separate.";
constexpr const char* kAppliedFilter = "Filters applied. Preview only; orders disabled.";
#endif
int footer_y() { return kFooterY; }
static_assert(kFooterY + 34 <= 0xffff, "SB_THUMBPOSITION carries a 16-bit position");
HIMAGELIST g_row_spacing = nullptr;
HWND g_hover_button = nullptr;
int g_scroll_y = 0;
int g_scroll_limit = 0;
int g_wheel_remainder = 0;
bool g_in_scrollbar_loop = false;
std::optional<int> g_thumb_position;
HFONT g_ui_font = nullptr;
HFONT g_section_font = nullptr;
HFONT g_title_font = nullptr;
HFONT g_metric_font = nullptr;
HFONT g_quote_font = nullptr;
HFONT g_table_font = nullptr;
HFONT g_label_font = nullptr;
HFONT g_small_font = nullptr;
HFONT g_value_font = nullptr;
HBRUSH g_white_brush = nullptr;
HBRUSH g_metric_brush = nullptr;
HBRUSH g_header_brush = nullptr;
ULONG_PTR g_gdiplus = 0;
ui_theme::PaintSurface g_backdrop;
bool g_backdrop_dirty = true;
std::vector<HWND> g_field_labels;
std::vector<HWND> g_section_labels;
std::vector<HWND> g_hint_labels;
// Styling and read-only summaries are isolated from ranking and order dispatch.
using namespace ui_theme;
HBRUSH g_well_brush = nullptr;
#ifdef IMBALANCE_LIVE_ENTRY
bool g_ppro_found = false;
// Only the UI thread owns the standalone board subscription. Never auto-register.
struct BoardSubscription {
    local_ppro::Endpoint endpoint;
    ULONGLONG started = 0;
    bool matches(const local_ppro::Discovery& current, ULONGLONG creation) const {
        return started && started == creation && current.status == local_ppro::Status::found &&
               current.endpoint == endpoint;
    }
};
std::optional<BoardSubscription> g_subscription;
constexpr char kReconnect[] = "ERROR: PProAPI changed or unavailable. Board stopped. Connect again.";
#endif
std::atomic<bool> g_running{false};
std::atomic<bool> g_dirty{false};
std::atomic<unsigned> g_generation{0};
std::atomic<ULONGLONG> g_last_valid_tick{0};
std::thread g_worker;
std::mutex g_rows_mutex;
std::map<std::string, focus_signals::Quote> g_rows;
#ifdef IMBALANCE_LIVE_ENTRY
// Fixed Top N counts the last good row of a quarantined symbol. Keep it out
// of the visible rows, price previews, and drafts; use it only for ranking.
std::map<std::string, focus_signals::Quote> g_quarantined;
std::vector<market::Row> g_rank_quarantined;
bool g_quarantine_changed = false;
#endif
feed_health::Tracker g_health;
// Publish only the latest version for each changed symbol. The UI owns its ranking storage.
std::unordered_set<std::string> g_changes;
bool g_full_copy=true;
std::vector<market::Row> g_rank_data;
std::unordered_map<std::string,size_t> g_slot;
const std::vector<market::Row>& ranking_snapshot() {
    std::vector<market::Row> updates;
    std::vector<std::string> removed;
    bool reset=false;
    {
        std::lock_guard<std::mutex> lock(g_rows_mutex);
        reset=g_full_copy;
#ifdef IMBALANCE_LIVE_ENTRY
        if (reset || g_quarantine_changed) {
            g_rank_quarantined.clear();
            for (const auto& item : g_quarantined) g_rank_quarantined.push_back(item.second);
            g_quarantine_changed = false;
        }
#endif
        if (reset || g_changes.size()>g_rows.size()/2) {
            reset=true;
            updates.reserve(g_rows.size());
            for(const auto& it:g_rows) updates.push_back(it.second);
        } else {
            updates.reserve(g_changes.size());
            for(const auto& key:g_changes) {
                const auto pos=g_rows.find(key);
                if(pos==g_rows.end()) removed.push_back(key);
                else updates.push_back(pos->second);
            }
        }
        g_full_copy=false; g_changes.clear();
    }
    if(reset) {
        // Large updates often contain the exact same symbols in map order.
        // Reuse their UI slot index only when every position still matches.
        const bool same_slots = updates.size()==g_slot.size() && updates.size()==g_rank_data.size() &&
            std::equal(updates.begin(),updates.end(),g_rank_data.begin(),
                [](const market::Row& a,const market::Row& b) {return a.symbol==b.symbol;});
        g_rank_data=std::move(updates);
        if (same_slots) return g_rank_data;
        g_slot.clear();
        g_slot.reserve(g_rank_data.size());
        for(size_t i=0;i<g_rank_data.size();++i) g_slot.emplace(g_rank_data[i].symbol,i);
    } else {
        for(const auto& key:removed) {
            const auto pos=g_slot.find(key);
            if(pos==g_slot.end()) continue;
            const size_t i=pos->second;
            if(i+1<g_rank_data.size()) {
                g_rank_data[i]=std::move(g_rank_data.back());
                g_slot.at(g_rank_data[i].symbol)=i;
            }
            g_rank_data.pop_back();
            g_slot.erase(pos);
        }
        for(auto& row:updates) {
            const auto [it,added]=g_slot.emplace(row.symbol,g_rank_data.size());
            if(added) g_rank_data.push_back(std::move(row));
            else g_rank_data[it->second]=std::move(row);
        }
    }
    return g_rank_data;
}
std::vector<market::Row> g_visible;
std::vector<feed_health::Observation> g_visible_health;
long long g_largest_size = 0;  // Scale for the bars in the table only.

// A first-row fallback is visual only. It must never select a live order draft.
size_t detail_index() {
    const auto i=static_cast<size_t>(g_list?ListView_GetNextItem(g_list,-1,LVNI_SELECTED):-1);
    return i<g_visible.size()?i:0;
}

const market::Row* detail_row() {
    return g_visible.empty()?nullptr:&g_visible[detail_index()];
}

void invalidate_detail() {
    for(int id:{kMix,kBreadth})
        if(HWND child=GetDlgItem(g_page,id)) InvalidateRect(child,nullptr,FALSE);
}
market::Filter g_filter;
std::string g_source = "No data";
using Strategy = preview_config::Strategy;
std::vector<Strategy> g_strategies(1);
size_t g_strategy = 0;
const int kBounds[] = {kSizeMin, kSizeMax, kAuctionMin, kAuctionMax,
                       kContinuousMin, kContinuousMax, kPairedMin, kPairedMax};

void scroll_to(int requested, bool sync_thumb = true);
void reveal_keyboard_focus();
void paint_market_check(const DRAWITEMSTRUCT& item);

LRESULT CALLBACK button_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                             UINT_PTR, DWORD_PTR checkbox) {
#ifdef IMBALANCE_LIVE_ENTRY
    // Changing the Windows clock is never the dialog's default Enter action.
    if (GetDlgCtrlID(window)==kClockSync) {
        if (message==BM_CLICK) return 0;
        if (message==WM_GETDLGCODE && wparam==VK_RETURN) return DLGC_BUTTON | DLGC_WANTMESSAGE;
        if ((message==WM_KEYDOWN || message==WM_KEYUP || message==WM_CHAR) && wparam==VK_RETURN) return 0;
        if (message==WM_LBUTTONUP || (message==WM_KEYUP && wparam==VK_SPACE && GetFocus()==window)) {
            g_sync_action=true;
            const auto result=DefSubclassProc(window,message,wparam,lparam);
            g_sync_action=false;
            return result;
        }
    }
#endif
    // Keep the native checkbox state, accessibility and keyboard behavior.
    if (checkbox && g_gdiplus) {
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_PAINT || message == WM_PRINTCLIENT) {
            PAINTSTRUCT paint{};
            DRAWITEMSTRUCT item{};
            item.hwndItem = window;
            item.hDC = message == WM_PAINT ? BeginPaint(window, &paint) : reinterpret_cast<HDC>(wparam);
            GetClientRect(window, &item.rcItem);
            buffer_item(item, paint_market_check);
            if (message == WM_PAINT) EndPaint(window, &paint);
            return 0;
        }
        if (message == BM_SETCHECK || message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE)
            InvalidateRect(window, nullptr, FALSE);
    }
    if (message == WM_MOUSEMOVE && g_hover_button != window) {
        if (g_hover_button) InvalidateRect(g_hover_button, nullptr, FALSE);
        g_hover_button = window;
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE && g_hover_button == window) {
        g_hover_button = nullptr;
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        if (g_hover_button == window) g_hover_button = nullptr;
        RemoveWindowSubclass(window, button_proc, 1);
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

bool contains(const std::vector<HWND>& list, HWND window) {
    for (HWND entry : list)
        if (entry == window) return true;
    return false;
}

// Replaces the black WS_BORDER line of edits and the results list with a soft
// 1px frame that indicates keyboard focus.
void paint_frame(HWND window) {
    HDC dc = GetWindowDC(window);
    if (!dc) return;
    RECT bounds{};
    GetWindowRect(window, &bounds);
    OffsetRect(&bounds, -bounds.left, -bounds.top);
    const bool list = GetDlgCtrlID(window) == kList;
    COLORREF color = list ? kLine : kField;
    if (!list && GetFocus() == window) color = kAccent;
    if (!IsWindowEnabled(window)) color = kLine;
    HBRUSH brush = CreateSolidBrush(color);
    FrameRect(dc, &bounds, brush);
    DeleteObject(brush);
    ReleaseDC(window, dc);
}

LRESULT CALLBACK frame_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                            UINT_PTR, DWORD_PTR) {
    if (message==WM_CONTEXTMENU && lparam==-1 && window==g_list) {
        open_filters();
        return 0;
    }
    if (message == WM_NCPAINT || message == WM_PAINT) {
        const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
        paint_frame(window);
        return result;
    }
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE) {
        const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
        RedrawWindow(window, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_NOCHILDREN);
        return result;
    }
    if (message == WM_NOTIFY && GetDlgCtrlID(window) == kList) {
        auto* header = reinterpret_cast<NMHDR*>(lparam);
        if (header->code == NM_CUSTOMDRAW && header->hwndFrom == ListView_GetHeader(window)) {
            auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(lparam);
            if (draw->dwDrawStage == CDDS_PREPAINT) {
                RECT strip{};
                GetClientRect(header->hwndFrom, &strip);
                HBRUSH fill = CreateSolidBrush(kTableHead);
                FillRect(draw->hdc, &strip, fill);
                DeleteObject(fill);
                return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
            }
            if (draw->dwDrawStage == CDDS_ITEMPREPAINT) {
                RECT cell = draw->rc;
                HBRUSH fill = CreateSolidBrush(kTableHead);
                FillRect(draw->hdc, &cell, fill);
                DeleteObject(fill);
                wchar_t caption[64]{};
                HDITEMW item{};
                item.mask = HDI_TEXT | HDI_FORMAT;
                item.pszText = caption;
                item.cchTextMax = static_cast<int>(std::size(caption));
                SendMessageW(header->hwndFrom, HDM_GETITEMW, draw->dwItemSpec,
                             reinterpret_cast<LPARAM>(&item));
                RECT text = cell;
                InflateRect(&text, -10, 0);
                HGDIOBJ old_font = SelectObject(draw->hdc, g_label_font ? g_label_font : g_ui_font);
                SetBkMode(draw->hdc, TRANSPARENT);
                SetTextColor(draw->hdc, window==g_list && static_cast<int>(draw->dwItemSpec)==g_board_sort.column ? kAccent : kLabel);
                const UINT align = (item.fmt & HDF_RIGHT) ? DT_RIGHT : DT_LEFT;
                DrawTextW(draw->hdc, caption, -1, &text,
                          align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                SelectObject(draw->hdc, old_font);
                return CDRF_SKIPDEFAULT;
            }
            if (draw->dwDrawStage == CDDS_POSTPAINT) {
                RECT strip{};
                GetClientRect(header->hwndFrom, &strip);
                // Cover the unused strip right of the last column, which Windows paints light.
                RECT last{};
                const int columns = Header_GetItemCount(header->hwndFrom);
                if (columns > 0 && Header_GetItemRect(header->hwndFrom, columns - 1, &last) && last.right < strip.right) {
                    RECT filler{last.right, strip.top, strip.right, strip.bottom};
                    HBRUSH soft = CreateSolidBrush(kTableHead);
                    FillRect(draw->hdc, &filler, soft);
                    DeleteObject(soft);
                }
                strip.top = strip.bottom - 1;
                HBRUSH line = CreateSolidBrush(kLine);
                FillRect(draw->hdc, &strip, line);
                DeleteObject(line);
                return CDRF_DODEFAULT;
            }
        }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, frame_proc, 2);
    return DefSubclassProc(window, message, wparam, lparam);
}

HWND control(const char* type, const char* text, DWORD style, int x, int y,
             int width, int height, int id = 0) {
    const bool button = strcmp(type, "BUTTON") == 0;
    const bool checkbox = button && (style & BS_TYPEMASK) == BS_AUTOCHECKBOX;
    if (button && !checkbox)
        style = (style & ~BS_TYPEMASK) | BS_OWNERDRAW;
    const auto type_w = panel_language::widen(type);
    const bool single_edit = strcmp(type,"EDIT")==0 && !(style & ES_MULTILINE);
    HWND child = CreateWindowExW(0,type_w.c_str(),L"",WS_CHILD | WS_VISIBLE | (single_edit ? style & ~WS_BORDER : style),
                                 x, y, width, height, g_build_filters ? g_filters : g_page,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 GetModuleHandleW(nullptr), nullptr);
    if (button || strcmp(type, "STATIC") == 0)
        g_captions.set(child, panel_language::widen(text));
    else if (child && *text) SetWindowTextA(child, text);
    if (child && g_ui_font) SendMessageA(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_ui_font), TRUE);
    if (child && button) SetWindowSubclass(child, button_proc, 1, checkbox);
    if (child && strcmp(type, "EDIT") == 0) {
        SendMessageA(child, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(8, 8));
        if (style & WS_BORDER) {
            if(single_edit) SetWindowSubclass(child,input_style::inset,20,0);
            else SetWindowSubclass(child,frame_proc,2,0);
            SetWindowPos(child, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
    if (child && strcmp(type, "COMBOBOX") == 0) {
        SendMessageA(child, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 23);
        dark_style(child, L"DarkMode_CFD");
        SetWindowSubclass(child,input_style::combo_face,21,id == kLanguage ? kHeader : kCard);
    }
    if (child && strcmp(type, "EDIT") == 0 && (style & WS_VSCROLL))
        dark_style(child, L"DarkMode_Explorer");
    if(child && g_creating!=View::common) g_views.emplace_back(child,g_creating);
    return child;
}

void label(const char* text, int x, int y, int width) {
    HWND child = control("STATIC", text, SS_NOPREFIX, x, y, width, 20);
    if (child && g_label_font) {
        SendMessageA(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_label_font), TRUE);
        g_field_labels.push_back(child);
    }
}

// Small muted helper text under a section (notes, legends, feed summaries).
HWND hint(HWND child) {
    if (child && g_small_font) {
        SendMessageA(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_small_font), TRUE);
        g_hint_labels.push_back(child);
    }
    return child;
}

void section_label(const char* text, int x, int y, int width) {
    HWND child = control("STATIC", text, SS_NOPREFIX, x+27, y, width-27, 23);
    if (child && g_section_font) {
        SendMessageA(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_section_font), TRUE);
        g_section_labels.push_back(child);
    }
}

HWND field_window(int id) {
#ifdef IMBALANCE_LIVE_ENTRY
    using namespace auto_live_panel;
    switch (id) {
    case kShares: return GetDlgItem(g_auto_live.window, kEntryShares);
    case kOpenCap: return GetDlgItem(g_auto_live.window, kEntryOpenCap);
    case kCloseCap: return GetDlgItem(g_auto_live.window, kEntryCloseCap);
    case kPct: return GetDlgItem(g_auto_live.window, kEntryPct);
    case kAbsolute: return GetDlgItem(g_auto_live.window, kEntryAbsolute);
    }
#endif
    if (g_filters) if (const auto field=GetDlgItem(g_filters,id)) return field;
    return GetDlgItem(g_page, id);
}

std::string text_of(int id) {
    char value[256] = {};
    GetWindowTextA(field_window(id), value, static_cast<int>(sizeof(value)));
    return market::trim(value);
}

#ifdef IMBALANCE_LIVE_ENTRY
// UI thread only. Board diagnostics never share the mandatory trade audit.
std::unique_ptr<trade_audit::Log> board_log;
ULONGLONG next_board_sample = 0;
template<class Write>
void board_event(Write write) noexcept {
    if (!board_log) return;
    try { if (write(*board_log)) return; } catch (...) {}
    board_log.reset();
}
void start_board_log() noexcept {
    try {
        auto log = std::make_unique<trade_audit::Log>();
        if (log->open_beside_executable(trade_audit::Log::Kind::board) &&
            log->write("board_started", {{"release","2.13.4-dev-R64-20261228"},
                {"pid",std::to_string(GetCurrentProcessId())}})) {
            board_log = std::move(log);
            next_board_sample = 0;
        }
    } catch (...) {}
}
#endif

void set_status(const std::string& value) {
#ifdef IMBALANCE_LIVE_ENTRY
    board_event([&](auto& log) {
        return log.write("board_status", {{"source",g_source},{"detail",value.substr(0,512)}});
    });
#endif
    g_captions.set(g_status, panel_language::widen(value));
}

void post_status(HWND window, unsigned generation, const std::string& value) {
    if (!window) return;
    auto* text = new std::string(value);
    if (!PostMessageA(window, kStatusMessage, generation, reinterpret_cast<LPARAM>(text)))
        delete text;
}

bool port_value(const std::string& text, unsigned short& port) {
    long long value = 0;
    if (!market::integer(text, value) || value < 1024 || value > 65535) return false;
    port = static_cast<unsigned short>(value);
    return true;
}

bool response_rejected(const std::string& body) {
    std::string normalized;
    normalized.reserve(body.size());
    for (unsigned char c : body) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        normalized += static_cast<char>(c);
    }
    return normalized.find("\"success\":\"false\"") != std::string::npos ||
           normalized.find("\"success\":false") != std::string::npos ||
           normalized.find("success=\"false\"") != std::string::npos ||
           normalized.find("success='false'") != std::string::npos;
}

bool http_get(unsigned short port, const std::wstring& path, std::string& error) {
    HINTERNET session = WinHttpOpen(L"ImbalancePreview/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { error = "WinHttpOpen failed: " + std::to_string(GetLastError()); return false; }
    if (!WinHttpSetTimeouts(session, 1500, 1500, 1500, 1500)) {
        error = "WinHttpSetTimeouts failed: " + std::to_string(GetLastError());
        WinHttpCloseHandle(session);
        return false;
    }
    HINTERNET connection = WinHttpConnect(session, L"127.0.0.1", port, 0);
    if (!connection) {
        error = "WinHttpConnect failed: " + std::to_string(GetLastError());
        WinHttpCloseHandle(session);
        return false;
    }
    HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    bool ok = false;
    if (!request) {
        error = "WinHttpOpenRequest failed: " + std::to_string(GetLastError());
    } else {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy))) {
            error = "Cannot disable HTTP redirects: " + std::to_string(GetLastError());
        } else if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                   !WinHttpReceiveResponse(request, nullptr)) {
            error = "API request failed: " + std::to_string(GetLastError());
        } else {
            DWORD status = 0, length = sizeof(status);
            if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &length,
                                 WINHTTP_NO_HEADER_INDEX)) {
                error = "Cannot read API status: " + std::to_string(GetLastError());
            } else if (status < 200 || status >= 300) {
                error = "API returned HTTP " + std::to_string(status);
            } else {
                std::string body;
                char buffer[2048];
                DWORD read = 0;
                bool complete = true;
                do {
                    if (!WinHttpReadData(request, buffer, sizeof(buffer), &read)) {
                        error = "Cannot read API response: " + std::to_string(GetLastError());
                        complete = false;
                        break;
                    }
                    if (body.size() + read > 65536) {
                        error = "API response exceeds 64 KiB";
                        complete = false;
                        break;
                    }
                    body.append(buffer, read);
                } while (read != 0);
                if (complete && response_rejected(body))
                    error = "API response reported Success=false";
                else if (complete)
                    ok = true;
            }
        }
    }
    if (request) WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return ok;
}

bool put_row(const market::Row& row, ULONGLONG arrival = GetTickCount64()) {
    std::lock_guard<std::mutex> lock(g_rows_mutex);
    const auto it = g_rows.lower_bound(row.symbol);
    const auto* last = it!=g_rows.end() && it->first==row.symbol ? &it->second : nullptr;
    if (!last && g_rows.size() >= 100000) return false;
    focus_signals::Quote copy(row);
    copy.effective_tick = arrival;
    copy.observe(last);
    if (last && !row.market_time.empty() && !last->market_time.empty() &&
        row.market_time >= last->market_time && row.mmid==last->mmid &&
        row.auction_type==last->auction_type) {
        const auto signed_size=[](const market::Row& r) {
            return r.side=="B"?r.size:r.side=="S"?-r.size:0LL;
        };
        copy.change = signed_size(row)-signed_size(*last);
    }
    if (last) it->second = std::move(copy);
    else g_rows.emplace_hint(it,row.symbol,std::move(copy));
#ifdef IMBALANCE_LIVE_ENTRY
    if (g_quarantined.erase(row.symbol)) g_quarantine_changed = true;
#endif
    if(!g_full_copy) g_changes.insert(row.symbol);
    g_health.accept(row.symbol, arrival);
    if (!market::display_only_symbol(row.symbol)) auto_live::record_latest(g_last_valid_tick, arrival);
    g_dirty.store(true, std::memory_order_release);
    return true;
}

void display_quote(const market::Row& row, ULONGLONG tick, bool valid) {
    if (valid) { put_row(row,tick); return; }
    std::lock_guard<std::mutex> lock(g_rows_mutex);
    g_health.forget(row.symbol);
    g_health.reject();
    g_bad_until=GetTickCount64()+5000;
    auto prior = g_rows.extract(row.symbol);
    if (prior) {
        if (!g_full_copy) g_changes.insert(row.symbol);
#ifdef IMBALANCE_LIVE_ENTRY
        if (row.sequence) {
            // Keep the last valid quote's session, not the invalidation time.
            g_quarantined.insert(std::move(prior));
            g_quarantine_changed = true;
        }
#endif
    }
    g_dirty.store(true,std::memory_order_release);
}

void clear_rows();

// Standalone board only. The automated runner must stop, not roll forward.
struct BoardFeed {
    std::string day;
    std::optional<auto_live::FeedRows> rows;
    bool begin_day(const std::string& eastern) {
        if (eastern < day || eastern.empty()) return false;
        if (eastern != day) {
            if (rows) clear_rows();
            rows.emplace().display = display_quote;
            rows->board_only = true;
#ifdef IMBALANCE_LIVE_ENTRY
            // Display-only sources can appear here; live dispatch uses stricter checks.
            rows->catalog_only = true;
#endif
            day = eastern;
        }
        return true;
    }
};

enum class BoardMode { listen, standard, with_amex, amex_only };
const char* requested_markets(BoardMode mode) {
    switch (mode) {
    case BoardMode::standard: return "NASDAQ + NYSE";
    case BoardMode::with_amex: return "NASDAQ + NYSE + AMEX";
    case BoardMode::amex_only: return "AMEX";
    default: return "Listen only";
    }
}

// Receiver diagnostics only. No raw UDP text, user IDs or symbols.
// The worker publishes one snapshot per datagram, never one disk write per row.
struct BoardRx {
    auto_live::ReceiptDeltas deltas;
    market::WireStats wire;
    feed_diagnostics::Receipt counts;
    BoardMode mode=BoardMode::listen;
    const char* setup="none";
    bool amex_failed=false;
    unsigned short port = 0;
    ULONGLONG packets=0, last_packet=0, other=0, unsupported=0, malformed=0;
    ULONGLONG invalid_time=0, future=0, late=0, ignored=0, usable=0;
    int last_delta_ms=0;
    const char* issue="none";

    void rejected(const char* reason) {
        issue=reason; // Only fixed codes from parse_wire.
        if (std::string_view(reason)=="not_imbalance") ++other;
        else if (std::string_view(reason)=="unsupported_market") ++unsupported;
        else ++malformed;
    }
    void observed(int stamp, int receipt_ms, ULONGLONG usable_tick) {
        if (usable_tick) { ++usable; deltas.observe(receipt_ms-stamp,stamp); return; }
        if (stamp<0) { ++invalid_time; issue="invalid_market_time"; }
        else if (stamp>receipt_ms) { ++future; issue="future"; last_delta_ms=receipt_ms-stamp; }
        else if (receipt_ms-stamp>static_cast<int>(auto_live::kFreshMs)) {
            ++late; issue="late"; last_delta_ms=receipt_ms-stamp;
        } else { ++ignored; issue="sequence_or_quarantine"; }
    }

    const char* empty_hint() const {
        if (!port) return "Waiting for valid imbalance updates.";
        if (!packets) return "No UDP packets yet. Check the feed output and port.";
        if (invalid_time || future || late) return "Check MarketTime and the PC clock. No usable quotes.";
        if (malformed || unsupported) return "Check IMBALANCE fields and market. No usable quotes.";
        if (ignored || usable) return "No usable quotes. Check the board log for rejected updates.";
        if (wire.arca) return "ARCA excluded. Waiting for primary market quotes.";
        if (other) return "UDP received, but no IMBALANCE records yet.";
        return "UDP received, but no records yet.";
    }
};
BoardRx g_board_rx; // Protected by g_rows_mutex.

void publish_board_rx(const BoardRx& rx) {
    std::lock_guard<std::mutex> lock(g_rows_mutex);
    g_board_rx=rx;
}

#ifdef IMBALANCE_LIVE_ENTRY
void log_board_rx(const BoardRx& rx, ULONGLONG now, bool final_sample) {
    if (!rx.port) return;
    board_event([&](auto& log) {
        return log.write("board_rx", {{"udp_port",std::to_string(rx.port)},
            {"requested_markets",requested_markets(rx.mode)},{"setup",rx.setup},
            {"packets",std::to_string(rx.packets)},
            {"last_packet_age_ms",rx.packets && now>=rx.last_packet ? std::to_string(now-rx.last_packet) : ""},
            {"usable",std::to_string(rx.usable)},{"not_imbalance",std::to_string(rx.other)},
            {"message_imbalance_mixed",std::to_string(rx.wire.named)},
            {"mmid_records",std::to_string(rx.wire.mmid)},
            {"source_nyse",std::to_string(rx.wire.nyse)},{"source_nasdaq",std::to_string(rx.wire.nasdaq)},
            {"source_amex",std::to_string(rx.wire.amex)},{"source_nyse_am",std::to_string(rx.wire.nyse_am)},
            {"source_arca",std::to_string(rx.wire.arca)},
            {"plus_display",std::to_string(rx.wire.plus_display)},
            {"plus_rejected",std::to_string(rx.wire.plus_rejected)},
            {"am_invalid_symbol",std::to_string(rx.wire.am_invalid_symbol)},
            {"am_invalid_side",std::to_string(rx.wire.am_invalid_side)},
            {"am_invalid_volume",std::to_string(rx.wire.am_invalid_volume)},
            {"am_invalid_price",std::to_string(rx.wire.am_invalid_price)},
            {"invalid_symbol",std::to_string(rx.wire.invalid_symbol)},
            {"invalid_side",std::to_string(rx.wire.invalid_side)},
            {"invalid_volume",std::to_string(rx.wire.invalid_volume)},
            {"invalid_price",std::to_string(rx.wire.invalid_price)},
            {"usable_nq",std::to_string(rx.counts.nq)},
            {"usable_ny",std::to_string(rx.counts.ny)},
            {"usable_am",std::to_string(rx.counts.am)},
            {"view_only",std::to_string(rx.counts.view)},
            {"nq_observed_seconds",std::to_string(rx.counts.cadence.observed_seconds())},
            {"nq_gap_seconds",std::to_string(rx.counts.cadence.gap_seconds())},
            {"source_nsdq",std::to_string(rx.wire.nsdq)},{"source_unknown",std::to_string(rx.wire.unknown_source)},
            {"unknown_source_kind",rx.wire.last_unknown},{"unknown_ny",std::to_string(rx.wire.unknown_ny)},
            {"unknown_nq",std::to_string(rx.wire.unknown_nq)},{"unknown_am",std::to_string(rx.wire.unknown_am)},
            {"source_conflict",std::to_string(rx.wire.conflicts)},
            {"accepted_ahead",std::to_string(rx.deltas.ahead)},
            {"stamp_whole",std::to_string(rx.deltas.whole_second)},
            {"stamp_fractional",std::to_string(rx.deltas.fractional)},
            {"min_delta_ms",rx.deltas.sampled ? std::to_string(rx.deltas.minimum) : ""},
            {"max_delta_ms",rx.deltas.sampled ? std::to_string(rx.deltas.maximum) : ""},
            {"unsupported_market",std::to_string(rx.unsupported)},{"malformed",std::to_string(rx.malformed)},
            {"invalid_time",std::to_string(rx.invalid_time)},{"future",std::to_string(rx.future)},
            {"late",std::to_string(rx.late)},{"ignored",std::to_string(rx.ignored)},
            {"last_time_delta_ms",rx.future || rx.late ? std::to_string(rx.last_delta_ms) : ""},
            {"last_issue",rx.issue},{"final",final_sample?"true":"false"}});
    });
}
#endif
// Snapshot for diagnostics only. The worker must still bind exclusively before subscribing.
std::string udp_listener(unsigned short port) {
    std::string result;
    DWORD size = 0;
    if (GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<unsigned char> storage(size);
        if (GetExtendedUdpTable(storage.data(), &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
            const auto* table = reinterpret_cast<const MIB_UDPTABLE_OWNER_PID*>(storage.data());
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto& row = table->table[i];
                if (row.dwLocalPort != htons(port) ||
                    (row.dwLocalAddr != INADDR_ANY && row.dwLocalAddr != htonl(INADDR_LOOPBACK))) continue;
                result += " PID " + std::to_string(row.dwOwningPid);
                HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.dwOwningPid);
                if (process) {
                    char path[1024]{};
                    DWORD length = static_cast<DWORD>(sizeof(path));
                    const BOOL found = QueryFullProcessImageNameA(process, 0, path, &length);
                    CloseHandle(process);
                    if (found) {
                        const char* sep = std::strrchr(path, '\\');
                        const std::string image = sep ? sep + 1 : path;
                        if (image.size() <= 40 && image.find_first_not_of(
                            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ") == std::string::npos)
                            result += " " + image;
                    }
                }
                break;
            }
        }
    }
    return result;
}

std::string udp_bind_error(unsigned short port, int code) {
    auto result = "ERROR: UDP " + std::to_string(port) + " bind failed (" + std::to_string(code) + ").";
    if (code != WSAEADDRINUSE && code != WSAEACCES) return result;
    return result + udp_listener(port) + " Check the other listener or select a free feed port.";
}

// Only an explicit Connect can propose another destination. Passive listeners never switch.
template<class Confirm>
bool confirm_board_port(unsigned short& port, Confirm confirm) {
    const auto owner = udp_listener(port);
    if (owner.empty()) return true;
    imbalance_udp::UdpInput candidate;
    if (!candidate.open(0) || candidate.port() < 1024 || candidate.port() == port) {
        set_status(udp_bind_error(port, WSAEADDRINUSE));
        return false;
    }
    const auto proposed = candidate.port();
    set_status(udp_bind_error(port, WSAEADDRINUSE));
    if (!confirm(owner,port,proposed)) return false;
    port = proposed;
    return true;
}

BoardMode board_mode(std::string_view selection) {
    const auto mask = market::selection_mask(selection);
    if (!(mask & market::kAmex)) return BoardMode::standard;
    return mask & (market::kNasdaq | market::kNyse) ? BoardMode::with_amex : BoardMode::amex_only;
}

void feed_worker(HWND window, unsigned generation, unsigned short api_port,
                 unsigned short udp_port, BoardMode mode) noexcept try {
    WSADATA data{};
    const int startup = WSAStartup(MAKEWORD(2, 2), &data);
    if (startup != 0) {
        post_status(window, generation, "ERROR: Winsock startup failed: " + std::to_string(startup));
        g_running.store(false);
        return;
    }
    struct SocketScope {
        SOCKET handle;
        ~SocketScope() {
            if (handle != INVALID_SOCKET) closesocket(handle);
            WSACleanup();
        }
    } scope{socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)};
    const SOCKET socket_handle = scope.handle;
    if (socket_handle == INVALID_SOCKET) {
        post_status(window, generation, "ERROR: UDP socket failed: " + std::to_string(WSAGetLastError()));
        g_running.store(false);
        return;
    }
    BOOL exclusive = TRUE;
    DWORD timeout = 250;
    int actual_buffer = 0;
    if (!imbalance_udp::configure_buffer(socket_handle, actual_buffer)) {
        post_status(window, generation, "ERROR: Cannot verify 16 MiB UDP receive buffer; feed stopped.");
        g_running.store(false);
        return;
    }
    if (setsockopt(socket_handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
        setsockopt(socket_handle, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeout), sizeof(timeout)) != 0) {
        post_status(window, generation, "ERROR: UDP configuration failed: " + std::to_string(WSAGetLastError()));
        g_running.store(false);
        return;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(udp_port);
    if (bind(socket_handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        post_status(window, generation, udp_bind_error(udp_port, WSAGetLastError()));
        g_running.store(false);
        return;
    }
    BoardRx rx;
    rx.port=udp_port;
    rx.mode=mode;
    rx.setup=mode==BoardMode::listen?"listen":"pending";
    publish_board_rx(rx);
    std::string error;
    bool amex_failed = false;
    if (mode != BoardMode::listen) {
        const char* stage = nullptr;
        const auto subscribe = [&](const std::wstring& market_query) {
            stage = "Register";
            if (!g_running.load() || !http_get(api_port, L"/Register?" + market_query, error)) return false;
            stage = "SetOutput";
            return g_running.load() && http_get(api_port, L"/SetOutput?" + market_query + L"&output=" +
                                                std::to_wstring(udp_port) + L"&status=on", error);
        };
        // An unsupported .AM request must not break the existing Q/N feed.
        bool configured = mode == BoardMode::amex_only || subscribe(L"symbol=*.NQ,*.NY&feedtype=IMBALANCE");
        if (configured && mode != BoardMode::standard) {
            amex_failed = !subscribe(L"symbol=*.AM&feedtype=IMBALANCE");
            if (mode == BoardMode::amex_only && amex_failed) configured = false;
        }
        rx.setup=!configured ? "failed" : amex_failed ? "amex_failed" : "http_2xx";
        rx.amex_failed=amex_failed;
        publish_board_rx(rx);
        if (!configured) {
            post_status(window, generation, std::string(amex_failed ? "ERROR: AMEX " : "ERROR: ") + stage + ": " + error +
                        "; subscription not confirmed");
            g_running.store(false);
            return;
        }
        if (g_running.load())
            post_status(window, generation, amex_failed ? "AMEX subscription failed. Still listening for NASDAQ and NYSE."
                : "API setup returned HTTP 2xx. Waiting for UDP quotes.");
    } else if (g_running.load()) {
        post_status(window, generation, "UDP listen only. No PProAPI settings changed. Waiting for quotes.");
    }
    const auto initial=rx;
    BoardFeed checked_feed;
    char buffer[65536];
    ULONGLONG last_error = 0;
    std::string rx_day;
    while (g_running.load()) {
        const int received = recv(socket_handle, buffer, sizeof(buffer) - 1, 0);
        if (received == SOCKET_ERROR) {
            const int code = WSAGetLastError();
            if (code == WSAETIMEDOUT) continue;
            post_status(window, generation, "ERROR: UDP receive failed: " + std::to_string(code));
            break;
        }
        const auto receipt = GetTickCount64();
        SYSTEMTIME utc{}, et{};
        GetSystemTime(&utc);
        std::string day;
        if (!trading_ledger::eastern_time(utc,et,day,error) || !checked_feed.begin_day(day)) {
            post_status(window,generation,"ERROR: Cannot verify Eastern clock. Feed stopped.");
            g_running.store(false);
            break;
        }
        if (checked_feed.day != rx_day) {
            rx_day = checked_feed.day;
            rx=initial;

            last_error=0;
        }
        ++rx.packets;
        rx.last_packet=receipt;
        const auto prior_usable=rx.usable;
        const int receipt_ms = auto_live::eastern_second(et)*1000 + et.wMilliseconds;
        buffer[received] = '\0';
        const std::string packet(buffer, received);
        size_t pos = 0;
        while (pos < packet.size()) {
            const size_t end = packet.find('\n', pos);
            const std::string line = packet.substr(pos,end==std::string::npos ? std::string::npos : end-pos);
            if (!line.empty()) {
                market::Row row;
                const auto arca_before=rx.wire.arca;
                const auto* reason = auto_live::parse_wire(line,row,error,&rx.wire,true);
                if (!reason) {
                    const auto listing=feed_diagnostics::listing(row);
                    const int stamp=auto_live::market_ms(row.market_time);
                    ULONGLONG usable_tick=0;
                    if (!checked_feed.rows->ingest(std::move(row),receipt,nullptr,receipt_ms,&usable_tick)) {
                        post_status(window, generation, "ERROR: feed row limit reached; feed stopped.");
                        g_running.store(false);
                        break;
                    }
                    if (usable_tick) rx.counts.observe(listing,stamp,et);
                    if (!usable_tick || listing!=feed_diagnostics::Listing::view)
                        rx.observed(stamp,receipt_ms,usable_tick);
                } else {
                    const bool arca=rx.wire.arca!=arca_before;
                    if (!arca) rx.rejected(reason);
                    if (!checked_feed.rows->reject_wire(line,reason,receipt,receipt_ms,row,nullptr,arca)) {
                        post_status(window, generation, "ERROR: quarantine limit reached; feed stopped.");
                        g_running.store(false);
                        break;
                    }
                    const ULONGLONG now = GetTickCount64();
                    if (rx.usable == 0 && (last_error == 0 || now - last_error >= 1000)) {
                        post_status(window, generation, rx.empty_hint());
                        last_error = now;
                    }
                }
            }
            if (end == std::string::npos) break;
            pos = end + 1;
        }
        publish_board_rx(rx);
        if (!prior_usable && rx.usable)
            post_status(window,generation,amex_failed ? "AMEX subscription failed. Still listening for NASDAQ and NYSE."
                : "IMBALANCE received. Check the latest quote age for each market.");
    }
    g_running.store(false);
} catch (...) {
    g_running.store(false);
    try { post_status(window, generation, "ERROR: Feed receiver exception. Feed stopped."); }
    catch (...) {}
}

void stop_feed() {
#ifdef IMBALANCE_LIVE_ENTRY
    g_subscription.reset();
#endif
    g_running.store(false);
    g_generation.fetch_add(1);
    if (g_worker.joinable()) {
        g_worker.join();
#ifdef IMBALANCE_LIVE_ENTRY
        log_board_rx(g_board_rx,GetTickCount64(),true);
#endif
    }
}

void clear_rows() {
    std::lock_guard<std::mutex> lock(g_rows_mutex);
    g_board_rx={};
    g_rows.clear();
#ifdef IMBALANCE_LIVE_ENTRY
    g_quarantined.clear();
#endif
    g_changes.clear(); g_full_copy=true;
    g_health.reset();
    g_bad_until=0;
    g_last_valid_tick.store(0, std::memory_order_release);
    g_dirty.store(true, std::memory_order_release);
}

#ifndef IMBALANCE_LIVE_ENTRY
void refresh_simulation();
std::wstring g_feed_file;

// Replace the historical snapshot only after validating the entire file.
// Reloading an open file must not reset the paper or scratch workspace.
bool read_feed_file(const std::wstring& path,bool reload) {
    std::map<std::string,market::Row> candidate;
    std::string error;
    if(!offline_feed::load(path,candidate,error)) {
        set_status("ERROR: offline file not loaded: "+error+". Previous rows retained.");
        return false;
    }
    // A file is one historical snapshot, not a series of live observations.
    decltype(g_rows) snapshot(candidate.begin(),candidate.end());
    if(!reload) stop_feed();
    {
        std::lock_guard<std::mutex> lock(g_rows_mutex);
        g_rows.swap(snapshot);
        g_changes.clear(); g_full_copy=true;
        g_health.reset();
        g_last_valid_tick.store(0,std::memory_order_release);
        g_dirty.store(true,std::memory_order_release);
    }
    if(!reload) {
        g_feed_file=path;
        g_source="OFFLINE FILE";
        g_simulation.reset();
        refresh_simulation();
    }
    set_status("Offline feed file loaded. Historical preview only; orders disabled.");
    return true;
}

void load_demo() {
    stop_feed();
    clear_rows();
    static const char* rows[] = {
        "Symbol=REJDEMO.NQ,Side=B,Volume=600000,Mmid=Q,AuctionPrice=23.10,ContinuousPrice=23.02,PairedVolume=120000",
        "Symbol=AAPL.NQ,Side=B,Volume=196000,Mmid=Q,AuctionPrice=230.10,ContinuousPrice=230.02,PairedVolume=320000",
        "Symbol=MSFT.NQ,Side=S,Volume=157000,Mmid=Q,AuctionPrice=420.15,ContinuousPrice=420.02,PairedVolume=110000",
        "Symbol=NVDA.NQ,Side=B,Volume=530000,Mmid=Q,AuctionPrice=140.20,ContinuousPrice=140.10,PairedVolume=690000",
        "Symbol=IBM.NY,Side=S,Volume=125000,Mmid=N,AuctionPrice=220.55,ContinuousPrice=220.60,PairedVolume=45000",
        "Symbol=KO.NY,Side=B,Volume=80000,Mmid=N,AuctionPrice=60.33,ContinuousPrice=60.30,PairedVolume=125000",
        "Symbol=DEMO.NQ,Side=N,Volume=9000,Mmid=Q,ContinuousPrice=12.30"
    };
    for (const char* text : rows) {
        market::Row row;
        std::string error;
        if (!market::parse(text, row, error)) {
            set_status("ERROR: invalid demo record: " + error);
            return;
        }
        if (!put_row(row)) {
            set_status("ERROR: demo row limit reached.");
            return;
        }
    }
    g_source = "DEMO";
    set_status("DEMO data only. No gateway connection. Orders disabled.");
}

void load_offline_file() {
    wchar_t filename[32768] = {};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = g_window;
    dialog.lpstrFile = filename;
    dialog.nMaxFile = static_cast<DWORD>(std::size(filename));
    const auto filter = panel_language::file_filter(L"Text files (*.txt;*.log)", L"*.txt;*.log");
    dialog.lpstrFilter = filter.c_str();
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) {
        const DWORD code = CommDlgExtendedError();
        if (code != 0) set_status("ERROR: offline file dialog failed: " + std::to_string(code));
        return;
    }
    read_feed_file(filename,false);
}
#endif

bool read_range(int min_id, int max_id, const char* name, market::Range& range,
                std::string& error) {
    const std::string low = text_of(min_id), high = text_of(max_id);
    double value = 0;
    if (!low.empty()) {
        if (!market::number(low, value)) { error = std::string("Invalid minimum for ") + name; return false; }
        range.min = value;
    }
    if (!high.empty()) {
        if (!market::number(high, value)) { error = std::string("Invalid maximum for ") + name; return false; }
        range.max = value;
    }
    if (range.min && range.max && *range.min > *range.max) {
        error = std::string("Minimum exceeds maximum for ") + name;
        return false;
    }
    return true;
}

void show_symbol_filter(const std::string& terms) {
    std::string summary;
    for (const char ch : terms) {
        if (ch == '\n') summary += ", ";
        else summary += ch;
    }
    SetDlgItemTextA(g_filters, kSymbol, summary.c_str());
}

void show_market_selection(std::string_view selection) {
    for (const auto& option : kMarketChecks)
        CheckDlgButton(g_filters, option.id, market::includes_market(selection, option.name) ? BST_CHECKED : BST_UNCHECKED);
}

std::string market_selection() {
    unsigned mask = 0;
    for (const auto& option : kMarketChecks) {
        if (!GetDlgItem(g_filters, option.id)) return {};
        if (IsDlgButtonChecked(g_filters, option.id) == BST_CHECKED) mask |= market::selection_mask(option.name);
    }
    // The old empty stored filter meant Q/N. Never interpret zero checks that way.
    return mask ? market::selection_name(mask) : std::string{};
}

bool read_filter(market::Filter& filter, std::string& error) {
#ifdef IMBALANCE_LIVE_ENTRY
    const auto& terms = g_symbol_filter_draft;
#else
    const auto field = GetDlgItem(g_filters, kSymbol);
    const int length = GetWindowTextLengthA(field);
    if (length > static_cast<int>(2 * market::kMaxSymbolFilter)) {
        error = "Invalid symbol filter";
        return false;
    }
    std::string terms(static_cast<size_t>(length) + 1, '\0');
    terms.resize(static_cast<size_t>(GetWindowTextA(field, terms.data(), length + 1)));
    std::replace(terms.begin(), terms.end(), ',', '\n');
#endif
    size_t invalid_line = 0;
    if (!market::normalize_symbol_filter(terms, filter.symbol, invalid_line)) {
        error = "Invalid symbol filter";
        return false;
    }
    const int side = static_cast<int>(SendDlgItemMessageA(g_filters, kSide, CB_GETCURSEL, 0, 0));
    if (side<0 || side>3) { error="Select a side."; return false; }
    if (side == 1) filter.side = "B";
    else if (side == 2) filter.side = "S";
    else if (side == 3) filter.side = "N";
    filter.market = market_selection();
    if (filter.market.empty()) {
        error = kMissingMarket;
        return false;
    }
    if (!read_range(kSizeMin, kSizeMax, "Size", filter.size, error) ||
        !read_range(kAuctionMin, kAuctionMax, "AucPx", filter.auction, error) ||
        !read_range(kContinuousMin, kContinuousMax, "CntPx", filter.continuous, error) ||
        !read_range(kPairedMin, kPairedMax, "PV", filter.paired, error)) return false;
    const auto rank=SendDlgItemMessageW(g_filters,kPresetRank,CB_GETCURSEL,0,0);
    const auto direction=SendDlgItemMessageW(g_filters,kRankDirection,CB_GETCURSEL,0,0);
    if (rank<0 || rank>static_cast<int>(market::Sort::market) || (direction!=0 && direction!=1)) {
        error="Select a ranking field and direction.";
        return false;
    }
    filter.sort=static_cast<market::Sort>(rank);
    filter.descending=direction==0;
    long long top = 0;
    if (!market::integer(text_of(kTop), top) || top < 1 || top > 100000) {
        error = "Top N must be between 1 and 100000";
        return false;
    }
    filter.top_n = static_cast<size_t>(top);
    return true;
}

bool read_order_settings(simulation::Settings& settings, std::string& error) {
    if (!market::integer(text_of(kShares), settings.shares) ||
        !market::integer(text_of(kOpenCap), settings.opening_cap) ||
        !market::integer(text_of(kCloseCap), settings.closing_cap) ||
        !market::number(text_of(kPct), settings.cushion_pct) ||
        !market::number(text_of(kAbsolute), settings.cushion_abs)) {
        error = "Shares, caps and cushions must be valid non-negative numbers";
        return false;
    }
#ifdef IMBALANCE_LIVE_ENTRY
    // The saved format still carries the preview route index. Live routing
    // uses only the exact PPro8 templates entered in the Auto live section.
    settings.route = g_strategies[g_strategy].route;
#else
    settings.route = static_cast<int>(SendDlgItemMessageA(g_page, kOrderType, CB_GETCURSEL, 0, 0));
#endif
    return simulation::valid_settings(settings, error);
}

bool save_strategy_settings(std::string& error) {
    simulation::Settings settings;
    if (!read_order_settings(settings, error)) return false;
    Strategy& strategy = g_strategies[g_strategy];
    strategy.shares = text_of(kShares);
    strategy.pct = text_of(kPct);
    strategy.absolute = text_of(kAbsolute);
    strategy.route = settings.route;
    return true;
}

void show_all_quotes(bool enabled) {
    if (g_show_all==enabled) return;
    g_show_all=enabled;
    g_captions.set(GetDlgItem(g_page,kShowAll),enabled?L"Use filters":L"Show all");
    g_backdrop_dirty=true;
    const int y=g_expanded?110:316;
    RECT title{26,y,217,y+66};
    InvalidateRect(g_page,&title,FALSE);
    g_dirty.store(true,std::memory_order_release);
}

void show_filter_fields(const Strategy& strategy) {
    const auto& filter=strategy.filter;
#ifdef IMBALANCE_LIVE_ENTRY
    g_symbol_filter_draft = filter.symbol;
#endif
    show_symbol_filter(filter.symbol);
    const int side = filter.side == "B" ? 1 : filter.side == "S" ? 2 :
                     filter.side == "N" ? 3 : 0;
    SendDlgItemMessageA(g_filters, kSide, CB_SETCURSEL, side, 0);
    show_market_selection(filter.market);
    SendDlgItemMessageW(g_filters,kPresetRank,CB_SETCURSEL,static_cast<WPARAM>(filter.sort),0);
    SendDlgItemMessageW(g_filters,kRankDirection,CB_SETCURSEL,filter.descending ? 0 : 1,0);
    const std::string top = std::to_string(filter.top_n);
    SetDlgItemTextA(g_filters, kTop, top.c_str());
    for (size_t i = 0; i < strategy.bounds.size(); ++i)
        SetDlgItemTextA(g_filters, kBounds[i], strategy.bounds[i].c_str());
}

void activate_strategy(size_t index) {
    show_all_quotes(false);
    g_strategy = index;
    const Strategy& strategy = g_strategies[index];
    g_filter = strategy.filter;
    show_filter_fields(strategy);
    SetWindowTextA(field_window(kShares), strategy.shares.c_str());
    SetWindowTextA(field_window(kPct), strategy.pct.c_str());
    SetWindowTextA(field_window(kAbsolute), strategy.absolute.c_str());
#ifndef IMBALANCE_LIVE_ENTRY
    SendDlgItemMessageA(g_page, kOrderType, CB_SETCURSEL, strategy.route, 0);
#endif
    g_dirty.store(true, std::memory_order_release);
}

bool confirm_strategy_switch() {
    std::string error;
    if (!save_strategy_settings(error)) {
        set_status("ERROR: order settings: " + error);
        return false;
    }
    // The popup is modeless so Stop remains accessible. Disable it only for this
    // confirmation, whose owner is the main window, to prevent nested preset changes.
    EnableWindow(g_filters,FALSE);
    const auto choice=panel_language::confirm(g_window,
        std::string("Unapplied filter edits will be discarded. Apply filters first to keep them.\n") + kSharedLimits,
        kStrategyTitle, MB_OKCANCEL | MB_ICONINFORMATION | MB_DEFBUTTON2);
    EnableWindow(g_filters,TRUE);
    SetActiveWindow(g_filters);
    return choice==IDOK;
}

std::vector<market::Row> snapshot_rows() {
    std::vector<market::Row> rows;
    std::lock_guard<std::mutex> lock(g_rows_mutex);
    rows.reserve(g_rows.size());
    for (const auto& entry : g_rows) rows.push_back(entry.second);
    return rows;
}

#ifdef IMBALANCE_LIVE_ENTRY
// The listing suffix is useful for display, but does not identify the auction venue.
std::string_view inferred_listing_market(const market::Row& row) {
    if (!row.mmid.empty() && row.mmid != "UNKNOWN") return {};
    const size_t dot = row.symbol.rfind('.');
    if (dot == std::string::npos) return {};
    const auto suffix = std::string_view(row.symbol).substr(dot);
    if (suffix == ".NQ") return "NASDAQ";
    if (suffix == ".NY") return "NYSE";
    if (suffix == ".AM") return "AMEX";
    return {};
}
#endif

std::vector<market::Row> rank_display_rows(const std::vector<market::Row>& rows, const market::Filter& filter,
                                           size_t* matches=nullptr, bool show_all=false) {
    static thread_local market::SymbolCache symbols;
    symbols.prepare(filter);
#ifdef IMBALANCE_LIVE_ENTRY
    auto unknown_filter = filter;
    unknown_filter.market = "UNKNOWN";
#endif
    std::vector<const market::Row*> picks;
    picks.reserve(rows.size());
    const auto keep=[&](const market::Row& row) {
        if (!show_all && market::display_only_symbol(row.symbol)) return false;
        if (!symbols.contains(row.symbol)) return false;
#ifdef IMBALANCE_LIVE_ENTRY
        const auto listing = inferred_listing_market(row);
        if (!listing.empty() && market::includes_market(filter.market, listing))
            return market::matches_values(row, unknown_filter);
#endif
        return market::matches_values(row,filter);
    };
    for(const auto& row:rows) if(keep(row)) picks.push_back(&row);
    if (matches) *matches=picks.size();
    const auto rank = [&](const market::Row& a, const market::Row& b) {
#ifdef IMBALANCE_LIVE_ENTRY
        if (filter.sort == market::Sort::market) {
            const auto a_listing = inferred_listing_market(a), b_listing = inferred_listing_market(b);
            const auto a_market = a_listing.empty() ? market::market_name(a) : std::string(a_listing);
            const auto b_market = b_listing.empty() ? market::market_name(b) : std::string(b_listing);
            if (a_market != b_market) return filter.descending ? a_market > b_market : a_market < b_market;
            if (a.symbol != b.symbol) return a.symbol < b.symbol;
            return a.mmid < b.mmid;
        }
#endif
        return market::rank_before(a, b, filter);
    };
    const auto count=(std::min)(picks.size(),filter.top_n);
    std::partial_sort(picks.begin(),picks.begin()+count,picks.end(),
        [&](auto x,auto y) {return rank(*x,*y);});
    std::vector<market::Row> result;
    result.reserve(count);
    for(size_t i=0;i<count;++i) result.push_back(*picks[i]);
    return result;
}

bool apply_current_filter(std::string& error) {
    market::Filter filter;
    if (!read_filter(filter, error)) return false;
    show_all_quotes(false);
    g_filter = std::move(filter);
    Strategy& strategy = g_strategies[g_strategy];
    strategy.filter = g_filter;
    for (size_t i = 0; i < strategy.bounds.size(); ++i)
        strategy.bounds[i] = text_of(kBounds[i]);
#ifndef IMBALANCE_LIVE_ENTRY
    if (g_source == "DEMO") {
        g_simulation.cancel_filtered(snapshot_rows(), g_filter, g_strategy);
        refresh_simulation();
    }
#endif
    g_dirty.store(true, std::memory_order_release);
    return true;
}

#ifndef IMBALANCE_LIVE_ENTRY
void refresh_simulation() {
    std::string text = "SIM ONLY - Open attempts: " +
        std::to_string(g_simulation.attempts(simulation::Session::opening)) +
        "   Close attempts: " +
        std::to_string(g_simulation.attempts(simulation::Session::closing)) +
        "   (not saved; reset on exit)\r\n";
    const auto& orders = g_simulation.orders();
    const size_t first = orders.size() > 25 ? orders.size() - 25 : 0;
    for (size_t i = first; i < orders.size(); ++i) {
        const auto& order = orders[i];
        const char* status = order.status == simulation::Status::accepted ? "ACCEPTED" :
            order.status == simulation::Status::rejected ? "REJECTED" :
            order.status == simulation::Status::cancelled ? "CANCELLED" : "FLATTENED";
        char line[256];
        sprintf_s(line, "S%zu %s %s %s %s %lld @ %.4f  type=%d\r\n", order.strategy + 1,
                  order.session == simulation::Session::opening ? "OPEN" : "CLOSE",
                  status, order.symbol.c_str(), order.side.c_str(),
                  order.shares, order.price, order.route + 1);
        text += line;
    }
    SetWindowTextA(g_sim_log, text.c_str());
    SendMessageA(g_sim_log, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendMessageA(g_sim_log, EM_SCROLLCARET, 0, 0);
}
#endif

bool exe_relative_path(const wchar_t* name, std::wstring& path, std::string& error) {
    wchar_t exe[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (length == 0 || length >= std::size(exe)) {
        error = "Cannot find the preview executable directory";
        return false;
    }
    const std::wstring module(exe, length);
    const size_t slash = module.find_last_of(L'\\');
    if (slash == std::wstring::npos) {
        error = "Cannot find the preview executable directory";
        return false;
    }
    path = module.substr(0, slash + 1) + name;
    return true;
}

bool settings_path(std::wstring& path, std::string& error) {
    return exe_relative_path(L"preview_settings.ini", path, error);
}

#ifndef IMBALANCE_LIVE_ENTRY
bool paper_path(std::wstring& path, std::string& error) {
    if (!settings_path(path, error)) return false;
    const size_t slash = path.find_last_of(L'\\');
    path = path.substr(0, slash + 1) + L"paper_demo_ledger.txt";
    return true;
}

bool ensure_paper(std::string& error) {
    if (!g_paper.initialized()) {
        std::wstring path;
        std::string day;
        if (!paper_path(path, error) || !trading_ledger::eastern_day(day, error) ||
            !g_paper.open(path, day, error)) return false;
    }
    if (!g_paper.snapshot().available) { error = "Paper ledger unavailable; restart after storage repair"; return false; }
    return true;
}

void refresh_paper() {
    const auto state = g_paper.snapshot();
    std::string summary = "Not opened. Uses paper_demo_ledger.txt beside the executable.";
    std::string log = "Durable synthetic attempts only. No account or gateway access.\r\n"
                      "Uses shares, caps and order type from the left panel. Scratch reset does not erase this ledger.\r\n";
    if (g_paper.initialized()) {
        summary = state.available ? (state.unresolved ? "LOCKED: unresolved synthetic outcome" :
            state.review_required ? "LOCKED: review restored paper attempts" : "READY: built-in Demo only") :
            "LOCKED: storage error or ledger already in use";
        size_t open = 0, close = 0;
        for (const auto& record : state.records) {
            if (record.session == trading_ledger::Session::opening) ++open;
            else ++close;
        }
        summary += "  /  ET " + state.day + "  /  attempts open=" + std::to_string(open) +
                   " close=" + std::to_string(close);
        log += "Session  Symbol  Attempt outcome (not a position)\r\n";
        const size_t limit = (std::min)(state.records.size(), static_cast<size_t>(200));
        for (size_t i = 0; i < limit; ++i) {
            const auto& record = state.records[i];
            log += std::string(record.session == trading_ledger::Session::opening ? "OPEN  " : "CLOSE  ") +
                   record.symbol + "  " + paper_workspace::state_name(record.state) + "\r\n";
        }
        if (limit < state.records.size()) log += "More records retained in the ledger; display limited to 200.\r\n";
    }
    g_captions.set(g_paper_state, panel_language::widen(summary));
    SetWindowTextA(g_paper_log, log.c_str());
}

void run_paper(bool closing, bool inject_unknown) {
    if (g_source != "DEMO") {
        set_status("ERROR: durable paper runs require built-in Demo data. No ledger attempt recorded.");
        return;
    }
    simulation::Settings settings;
    paper_demo::Report report;
    std::string error, day;
    if (!read_order_settings(settings, error) || !trading_ledger::eastern_day(day, error) ||
        !ensure_paper(error)) {
        refresh_paper();
        set_status("ERROR: paper run blocked: " + error);
        return;
    }
    auto rows = snapshot_rows();
    auto filter = g_filter;
    if (inject_unknown) {
        market::Row row;
        if (!market::parse("Symbol=UNKDEMO.NQ,Side=B,Volume=1,Mmid=Q,AuctionPrice=10", row, error)) return;
        rows = {row};
        filter = market::Filter{};
    }
    const bool ok = g_paper.run(true, rows, filter, closing ? trading_ledger::Session::closing :
        trading_ledger::Session::opening, settings, day, report, error);
    refresh_paper();
    const std::string counts = " accepted=" + std::to_string(report.accepted) +
        " rejected=" + std::to_string(report.rejected) + " duplicate=" + std::to_string(report.duplicate) +
        " invalid=" + std::to_string(report.invalid_quote) + (report.cap_reached ? " cap reached" : "");
    set_status(ok ? "DURABLE PAPER ONLY:" + counts + ". No order sent." :
        "PAPER BLOCKED: " + error + counts);
}

void review_paper() {
    std::string error, day;
    if (!trading_ledger::eastern_day(day, error) || !ensure_paper(error)) {
        refresh_paper();
        set_status("ERROR: paper review: " + error);
        return;
    }
    refresh_paper();
    const auto state = g_paper.snapshot();
    if (state.unresolved) {
        set_status("Paper review blocked: resolve synthetic UNKNOWN records first. No live account is involved.");
        return;
    }
    if (!state.review_required) {
        set_status("No restored paper history needs review. Same-day attempts remain deduplicated.");
        return;
    }
    if (panel_language::confirm(g_window,
        "Review the restored synthetic attempts in the DURABLE PAPER LEDGER panel.\n"
        "Continue this local-only paper session? Today's attempts and accepted counts are retained.\n"
        "An Eastern date rollover clears only the active day's counters; prior events remain on disk.\n\n"
        "This does not review an account or unlock live trading.",
        "Review synthetic paper history", MB_OKCANCEL | MB_ICONINFORMATION | MB_DEFBUTTON2) != IDOK) return;
    // Re-read the date after the modal and let the ledger reject a stale revision.
    if (!trading_ledger::eastern_day(day, error) || !g_paper.review(state.revision, day, error))
        set_status("ERROR: paper review: " + error);
    else set_status("Paper history reviewed. Today's dedup retained. Live orders remain disabled.");
    refresh_paper();
}

void resolve_paper() {
    std::string error;
    if (!ensure_paper(error)) {
        refresh_paper();
        set_status("ERROR: paper resolution: " + error);
        return;
    }
    const auto state = g_paper.snapshot();
    for (const auto& record : state.records) {
        if (record.state != trading_ledger::State::unknown) continue;
        const std::string question = "Synthetic paper record only:\n" + state.day + "  " +
            (record.session == trading_ledger::Session::opening ? "OPEN  " : "CLOSE  ") +
            record.symbol + "\n\nMark this UNKNOWN attempt as REJECTED for this local exercise?\n"
            "The symbol remains deduplicated. No account or live order is changed.";
        if (panel_language::confirm(g_window, question, "Resolve one synthetic outcome",
                        MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
        if (!g_paper.resolve_as_rejected(record.session, record.symbol, state.revision, state.day, error))
            set_status("ERROR: paper resolution: " + error);
        else set_status("Synthetic outcome resolved as rejected. If restart review is required, use Review history.");
        refresh_paper();
        return;
    }
    set_status("No synthetic UNKNOWN attempt to resolve.");
    refresh_paper();
}
#endif

void restore_settings() {
    std::wstring path;
    std::string error;
    if (!settings_path(path, error)) {
        set_status("ERROR: " + error);
        return;
    }
    preview_config::Config config;
    const auto result = preview_config::load(path, config, error);
    if (result == preview_config::LoadResult::missing) return;
    if (result == preview_config::LoadResult::error) {
        set_status("ERROR: cannot load settings: " + error + ". Defaults shown; nothing overwritten.");
        return;
    }
    HWND box = GetDlgItem(g_filters, kStrategies);
    SendMessageA(box, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < config.strategies.size(); ++i) {
        const std::string name = "Preset " + std::to_string(i + 1);
        const LRESULT added = panel_language::add_choice(box, panel_language::widen(name));
        if (added == CB_ERR || added == CB_ERRSPACE) {
            set_status("ERROR: cannot restore preset list.");
            SendMessageA(box, CB_RESETCONTENT, 0, 0);
            panel_language::add_choice(box, L"Preset 1");
            SendMessageA(box, CB_SETCURSEL, 0, 0);
            return;
        }
    }
    g_strategies = std::move(config.strategies);
    const std::string open = std::to_string(config.opening_cap);
    const std::string close = std::to_string(config.closing_cap);
    SetWindowTextA(field_window(kOpenCap), open.c_str());
    SetWindowTextA(field_window(kCloseCap), close.c_str());
    SendMessageA(box, CB_SETCURSEL, config.selected, 0);
    activate_strategy(config.selected);
    set_status(kLoadedSettings);
}

bool collect_settings(preview_config::Config& config, std::string& error) {
    if (!save_strategy_settings(error) || !apply_current_filter(error)) return false;
    config.strategies = g_strategies;
    config.selected = g_strategy;
    if (!market::integer(text_of(kOpenCap), config.opening_cap) ||
        !market::integer(text_of(kCloseCap), config.closing_cap)) {
        error = "Invalid shared caps";
        return false;
    }
    return preview_config::prepare(config, error);
}

bool save_settings(std::string& error) {
    preview_config::Config config;
    if (!collect_settings(config, error)) return false;
    std::wstring path;
    return settings_path(path, error) && preview_config::save(path, config, error);
}

void update_caption(HWND window, const std::string& text) {
    g_captions.set(window, panel_language::widen(text));
}

feed_health::Source health_source() {
#ifndef IMBALANCE_LIVE_ENTRY
    if (g_source == "DEMO") return feed_health::Source::demo;
    if (g_source == "OFFLINE FILE") return feed_health::Source::historical;
#endif
    if (g_source == "UDP LISTEN") return feed_health::Source::udp;
    if (g_source == "AUTO LIVE (shared)" || g_source == "PProAPI") return feed_health::Source::api;
    return feed_health::Source::none;
}

#ifdef IMBALANCE_LIVE_ENTRY
void refresh_exit_reference() {
    const int selected = g_list ? ListView_GetNextItem(g_list, -1, LVNI_SELECTED) : -1;
    const auto index = static_cast<size_t>(selected);
    // Only the preview may use another row. The live worker prices each exit
    // from the same symbol's IOC quote, independently of this display.
    const auto* quote = index < g_visible.size() && market::matches(g_visible[index], g_filter)
        ? &g_visible[index] : nullptr;
    const auto valid_price = [](const market::Row& row) {
        return row.continuous && *row.continuous > 0 && *row.continuous <= 1000000;
    };
    const auto recent = [](size_t i) {
        return i < g_visible_health.size() && g_visible_health[i].state == feed_health::State::recent &&
               !market::display_only_symbol(g_visible[i].symbol);
    };
    if (quote && !recent(index)) quote = nullptr;
    if (selected < 0) {
        for (size_t i = 0; i < g_visible.size(); ++i) {
            if (recent(i) && valid_price(g_visible[i]) && market::matches(g_visible[i], g_filter)) {
                quote = &g_visible[i];
                break;
            }
        }
    }
    auto_live_panel::set_exit_reference(g_auto_live, quote);
}
#endif

bool same_display_row(const market::Row& a, const market::Row& b) {
    return a.symbol == b.symbol && a.side == b.side && a.size == b.size && a.auction == b.auction &&
        a.continuous == b.continuous && a.paired == b.paired && a.mmid == b.mmid &&
        a.market_time == b.market_time && a.receipt_et_ms == b.receipt_et_ms && a.change == b.change;
}

#ifdef IMBALANCE_LIVE_ENTRY
bool same_filter(const market::Filter& a,const market::Filter& b) {
    const auto eq=[](const market::Range& x,const market::Range& y){return x.min==y.min && x.max==y.max;};
    return market::selection_mask(a.market)==market::selection_mask(b.market) &&
        a.symbol==b.symbol && a.side==b.side && a.sort==b.sort &&
        a.descending==b.descending && a.top_n==b.top_n && eq(a.size,b.size) && eq(a.auction,b.auction) &&
        eq(a.continuous,b.continuous) && eq(a.paired,b.paired);
}
void rank_live_view(const std::vector<market::Row>& rows,ULONGLONG now) {
    g_live_top.clear(); g_expire_rank=0;
    if (!g_run || !g_run->start) return;
    const auto& plan=g_run->plan;
    auto& symbols=auto_live::selection_cache(plan);
    std::vector<const market::Row*> eligible;
    const auto consider = [&](const market::Row& r) {
        if (market::display_only_symbol(r.symbol) || r.sequence<=g_run->boundary ||
            symbol_blacklist::blocks(plan.blacklist,r.symbol)) return;
        if (plan.fresh_top && (r.effective_tick<g_run->start || r.effective_tick>now ||
            now-r.effective_tick>auto_live::kFreshMs)) return;
        if (symbols.contains(r.symbol) && auto_live::rank_values(r,plan) &&
            (!plan.budget_top || auto_live::within_budget(r,plan,plan.board_remaining_units)))
            eligible.push_back(&r);
    };
    for (const auto& r : rows) consider(r);
    if (!plan.fresh_top) for (const auto& r : g_rank_quarantined) consider(r);
    const auto keep=(std::min)(plan.filter.top_n,eligible.size());
    std::partial_sort(eligible.begin(),eligible.begin()+keep,eligible.end(),[&](auto x,auto y){
        return market::rank_before(*x,*y,plan.filter);
    });
    for (size_t i=0;i<keep;++i) {
        const auto* r=eligible[i];
        g_live_top.insert(r->symbol);
        const auto expiry=r->effective_tick+auto_live::kFreshMs+1;
        if (plan.fresh_top && (!g_expire_rank || expiry<g_expire_rank)) g_expire_rank=expiry;
    }
}
std::string screening(const market::Row& row, int second = g_screen_second) {
    if (market::display_only_symbol(row.symbol)) return "View only";
    const auto& plan=g_run->plan;
    if (symbol_blacklist::blocks(plan.blacklist,row.symbol)) return "Blacklisted";
    if (!auto_live::matches_venue(row,plan) || !market::matches(row,plan.filter)) return "Filtered";
    if (!g_run->start || row.sequence<=g_run->boundary || row.effective_tick<g_run->start) return "Pre-window";
    if (!plan.budget_top && !g_live_top.count(row.symbol)) return "Outside Top N";
    if (!row.size || row.side=="N") return "No direction";
    if (!live_order::valid_order_symbol(row.symbol)) return "Invalid symbol";
    char price[32];
    long long units = 0;
    if (!auto_live::entry_price(row,plan,price,units)) return "Invalid limit";
    if (plan.max_price_units && units>*plan.max_price_units) return "Price cap";
    if (plan.board_remaining_units>=0 && units>auto_live::entry_ceiling(
        plan.board_remaining_units,plan.settings.shares,plan.max_price_units)) return "Order budget";
    if (!g_live_top.count(row.symbol)) return "Outside Top N";
    const auto* leaf = auto_live::plan_for(plan,row);
    if (!leaf) return "Filtered";
    if (leaf->window.valid() && (second < leaf->window.start_second || second >= leaf->entry_end()))
        return second < 0 ? "Check ET" : "Entry closed";
    std::string exit_limit;
    if (auto_live::exit_price(row,*leaf,exit_limit,leaf->exit_at(second))) return "Exit price";
    return "Shortlisted";
}
#endif

std::string cell(const market::Row& row, int column);
std::string health_cell(size_t index, int column);

bool has_age(feed_health::State state) {
    return state != feed_health::State::synthetic && state != feed_health::State::historical &&
           state != feed_health::State::missing;
}

// Sort outside the feed lock, keeping observations and owner-data selection with each symbol.
bool sort_visible(int& selected) {
    const auto column = g_board_sort.column;
    const auto count = g_visible.size();
    if (column < 0 || count < 2) return false;
    market::Filter order;
    if (column < 6) order.sort = static_cast<market::Sort>(column);
    order.descending = g_board_sort.descending;
    std::vector<size_t> indices(count);
    std::vector<std::wstring> labels;
    const bool text = column == 6 || column == 8;
    if (text) labels.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        indices[i] = i;
        if (text) labels.push_back(panel_language::translate(
            column == 6 ? cell(g_visible[i], column) : health_cell(i, column)));
    }
    const auto before = [&](size_t i, size_t j) {
        if (column < 6)
            return market::rank_before(g_visible[i], g_visible[j], order);
        if (text) {
            if (labels[i] != labels[j]) return order.descending ? labels[i] > labels[j] : labels[i] < labels[j];
        } else {
            const auto& a = g_visible_health[i];
            const auto& b = g_visible_health[j];
            if (has_age(a.state) != has_age(b.state)) return has_age(a.state);
            if (has_age(a.state) && a.age_ms != b.age_ms)
                return order.descending ? a.age_ms > b.age_ms : a.age_ms < b.age_ms;
        }
        return g_visible[i].symbol < g_visible[j].symbol;
    };
    if (std::is_sorted(indices.begin(), indices.end(), before)) return false;
    std::sort(indices.begin(), indices.end(), before);
    std::vector<market::Row> sorted;
    std::vector<feed_health::Observation> health;
    sorted.reserve(count);
    health.reserve(count);
    const auto original = static_cast<size_t>(selected);
    for (const auto i : indices) {
        if (i == original) selected = static_cast<int>(sorted.size());
        sorted.push_back(std::move(g_visible[i]));
        health.push_back(g_visible_health[i]);
    }
    g_visible.swap(sorted);
    g_visible_health.swap(health);
    return true;
}

// UI snapshot only. A recent quote proves neither venue completeness nor
// permission to trade. Never include a quarantined row or infer a venue
// from the symbol alone. The effective tick already includes source lag.
struct BoardMarkets {
    static constexpr unsigned bits[] = {market::kNasdaq,market::kNyse,market::kAmex};
    static constexpr const wchar_t* labels[] = {L"NQ",L"NY",L"AM"};
    ULONGLONG latest[3]{};
    size_t counts[3]{};
    size_t view_only=0;

    void update(const std::vector<market::Row>& rows) {
        *this = {};
        for (const auto& row : rows) {
            using feed_diagnostics::Listing;
            const auto market=feed_diagnostics::listing(row);
            if (market==Listing::view) { ++view_only; continue; }
            if (market==Listing::other) continue;
            const int i = market==Listing::am ? 2 : market==Listing::nq ? 0 : 1;
            ++counts[i];
            latest[i] = (std::max)(latest[i],row.effective_tick);
        }
    }
    std::string age_ms(size_t i, ULONGLONG now) const {
        return latest[i] && latest[i] <= now ? std::to_string(now-latest[i]) : "";
    }
    struct Progress {
        unsigned selected=0, recent=0;
        bool stale=false;
        std::wstring details;
    };
    Progress progress(unsigned mask, ULONGLONG now, bool receiving) const {
        Progress result;
        for (size_t i=0;i<std::size(bits);++i) {
            if (!(mask & bits[i])) continue;
            if (result.selected++) result.details += L"    \u00b7    ";
            result.details += labels[i];
            if (!receiving) continue;
            result.details += L" ";
            if (!latest[i] || latest[i] > now) result.details += panel_language::translate("missing");
            else if (now-latest[i] > auto_live::kFreshMs) {
                result.stale = true;
                result.details += panel_language::translate("stale");
            } else {
                ++result.recent;
                result.details += std::to_wstring((now-latest[i])/1000) + L"s";
            }
        }
        return result;
    }
};

Gdiplus::Color gdip_color(COLORREF color, BYTE alpha = 255);
void round_rect(Gdiplus::Graphics& g, const RECT& rc, float radius, COLORREF fill,
                COLORREF border, bool stroke = true, BYTE alpha = 255);
std::wstring grouped(std::wstring value);
#include "focus_window.h"

void refresh(bool force=false) {
#ifdef IMBALANCE_LIVE_ENTRY
    const char* auto_caption = "Live strategy";
    if (g_auto_live.worker.joinable()) {
        if (g_auto_live.stop) auto_caption = "Live strategy: stopping";
        else if (!g_auto_live.order_run) auto_caption = "Live strategy: checking route";
        else if (!g_auto_live.scheduled_et.empty()) auto_caption = "Live strategy: scheduled";
        else if (g_auto_live.armed) auto_caption = "Live strategy: armed";
        else auto_caption = "Live strategy: starting";
    }
    if (g_auto_live.review) auto_caption = "CHECK POSITION NOW";
    for (const int id : {kListenUdp, kConnect, kStop, kStrategies, kAddStrategy, kSaveSettings, kShowAll})
        EnableWindow(field_window(id), !g_auto_live.worker.joinable());
    if (g_auto_live.worker.joinable()) show_all_quotes(false);
    update_caption(GetDlgItem(g_page, kAutoLive), auto_caption);
#endif
    const size_t old_count = g_visible.size();
    // CountPerPage omits a partially visible last row.
    const int page_first = (std::max)(0, ListView_GetTopIndex(g_list));
    const int page_end = page_first + ListView_GetCountPerPage(g_list) + 1;
    bool rows_changed = g_dirty.exchange(false, std::memory_order_acq_rel) || force;
#ifdef IMBALANCE_LIVE_ENTRY
    auto run=std::atomic_load(&g_published);
    // A quote can remain recent across an auction cutoff without a new packet.
    // Use one ET sample for every displayed row and for the status sort.
    const auto previous_second = g_screen_second;
    g_screen_second = -1;
    if (run && run->start) {
        SYSTEMTIME utc{},et{};
        std::string day,error;
        GetSystemTime(&utc);
        if (trading_ledger::eastern_time(utc,et,day,error)) g_screen_second = auto_live::eastern_second(et);
    }
    if (g_run!=run || (g_expire_rank && GetTickCount64()>=g_expire_rank)) {
        g_run=std::move(run); rows_changed=true;
    }
#endif
    bool redraw_page = force;
    bool redraw_detail=force;
    int previous_selection = -1;
    int next_selection = -1;
    static BoardMarkets markets;
    if (rows_changed) {
        const auto& rows=ranking_snapshot();
        markets.update(rows);
#ifdef IMBALANCE_LIVE_ENTRY
        rank_live_view(rows,GetTickCount64());
        if (g_run) redraw_page=true;
#endif
        market::Filter all;
        if (g_show_all) {
            all.market=market::selection_name(market::kNasdaq|market::kNyse|market::kAmex|market::kUnknown);
            all.top_n=rows.size();
            all.sort=g_filter.sort;
            all.descending=g_filter.descending;
        }
        // Do not truncate to the unbudgeted Top N before showing the live
        // shortlist. Independent board filters and Show all remain independent.
#ifdef IMBALANCE_LIVE_ENTRY
        const bool shortlist=g_run && g_run->start && g_run->plan.budget_top && !g_show_all &&
            same_filter(g_filter,g_run->plan.filter);
        std::vector<market::Row> matching;
        if (shortlist) {
            matching.reserve(g_live_top.size());
            for (const auto& r:rows) if (g_live_top.count(r.symbol)) matching.push_back(r);
        }
        const auto& board_rows=shortlist ? matching : rows;
#else
        const auto& board_rows=rows;
#endif
        auto ranked=rank_display_rows(board_rows,g_show_all?all:g_filter,&g_board_matches,g_show_all);
        if (ranked.size() == old_count) {
            for (int i = page_first; i < page_end && i < static_cast<int>(old_count); ++i) {
                if (!same_display_row(g_visible[i], ranked[i])) {
                    redraw_page = true;
                    break;
                }
            }
        }
        // An owner-data list stores selection by index. Never carry a selection over to a different symbol.
        previous_selection = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
        const auto index = static_cast<size_t>(previous_selection);
        if (index < old_count) {
            const auto& symbol = g_visible[index].symbol;
            if (index < ranked.size() && ranked[index].symbol == symbol) {
                next_selection = previous_selection;
            } else {
                const auto match = std::find_if(ranked.begin(), ranked.end(),
                    [&](const market::Row& row) { return row.symbol == symbol; });
                if (match != ranked.end()) next_selection = static_cast<int>(match - ranked.begin());
            }
        }
        const auto old_detail=previous_selection>=0?static_cast<size_t>(previous_selection):0u;
        const auto new_detail=next_selection>=0?static_cast<size_t>(next_selection):0u;
        if(old_detail>=old_count || new_detail>=ranked.size() ||
           !same_display_row(g_visible[old_detail],ranked[new_detail])) redraw_detail=true;
        g_visible = std::move(ranked);
        long long largest=0;
        for(const auto& row:g_visible)
            largest=(std::max)(largest,static_cast<long long>(row.size));
        if(largest!=g_largest_size) redraw_page=true;
        g_largest_size=largest;
    }
    const bool running = g_running.load();
    const auto source = health_source();
    ULONGLONG now = 0;
    ULONGLONG last = 0;
    size_t symbol_count = 0;
    size_t stale = 0;
    std::uint64_t rejected = 0;
    BoardRx rx;
    const auto active_detail=rows_changed?(next_selection>=0?static_cast<size_t>(next_selection):0u):detail_index();
    bool state_changed = false;
#ifdef IMBALANCE_LIVE_ENTRY
    if (previous_second != g_screen_second) state_changed = redraw_page = true;
#endif
    g_visible_health.resize(g_visible.size());
    {
        std::lock_guard<std::mutex> lock(g_rows_mutex);
        rx=g_board_rx;
        now = GetTickCount64();
        last = g_last_valid_tick.load(std::memory_order_acquire);
        rejected = g_health.rejected();
        symbol_count = g_rows.size();
        if (source == feed_health::Source::api || source == feed_health::Source::udp)
            stale = symbol_count - (running ? g_health.recent_count(now) : 0);
        else if (source == feed_health::Source::none)
            stale = symbol_count;
        for (size_t i = 0; i < g_visible.size(); ++i) {
            auto observation = g_health.observe(source,g_visible[i].symbol,now,running);
            const auto stamp=g_visible[i].effective_tick;
            if (g_visible[i].sequence && observation.state==feed_health::State::recent && stamp<=now) {
                observation.age_ms=now-stamp;
                if (observation.age_ms>auto_live::kFreshMs) observation.state=feed_health::State::stale;
            }
            if (observation.state != g_visible_health[i].state) state_changed = true;
            if(observation.state!=g_visible_health[i].state ||
               observation.age_ms/1000!=g_visible_health[i].age_ms/1000) {
                if(i==active_detail) redraw_detail=true;
                if(static_cast<int>(i)>=page_first && static_cast<int>(i)<page_end) redraw_page=true;
            }
            g_visible_health[i] = observation;
        }
    }
    if (g_board_sort.column >= 0 && (rows_changed || (g_board_sort.column >= 7 && state_changed))) {
        if (!rows_changed)
            previous_selection = next_selection = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
        if (sort_visible(next_selection)) rows_changed = redraw_page = redraw_detail = true;
    }
    const bool wire = source==feed_health::Source::udp || source==feed_health::Source::api;
    const auto mask=market::selection_mask(g_filter.market);
    const auto progress = markets.progress(mask,now,wire && running);
    const bool partial_setup=rx.amex_failed || (rx.mode==BoardMode::standard && (mask & market::kAmex)) ||
        (rx.mode==BoardMode::amex_only && (mask & (market::kNasdaq|market::kNyse)));
    const auto& cadence=rx.counts.cadence;
    const bool silent=rx.port && rx.packets && now>=rx.last_packet && now-rx.last_packet>=10000;
    const bool recent=progress.selected && progress.recent==progress.selected;
    const char* reception=!wire ? "No feed" : !running ? "Feed stopped" :
        !progress.selected ? "UNKNOWN only" : silent ? "No UDP updates" :
        rx.port && !rx.packets && !last ? "Waiting for UDP" :
        recent ? "Recent quotes" : progress.recent ? "Partial feed" :
        progress.stale ? "Stale feed" : "Waiting for quotes";
    const int count_rows = static_cast<int>(g_visible.size());
    if (old_count != g_visible.size() || ListView_GetItemCount(g_list) != count_rows) {
        ListView_SetItemCountEx(g_list,count_rows,old_count>g_visible.size()?0:LVSICF_NOSCROLL);
        if (count_rows && ListView_GetTopIndex(g_list)>=count_rows)
            ListView_EnsureVisible(g_list,0,FALSE);
        RedrawWindow(g_list,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    } else if (redraw_page && page_first < count_rows) {
        ListView_RedrawItems(g_list, page_first, (std::min)(page_end, count_rows) - 1);
    }
#ifdef IMBALANCE_LIVE_ENTRY
    if (board_log && now >= next_board_sample) {
        next_board_sample = now + 5000;
        if (running) log_board_rx(rx,now,false);
        board_event([&](auto& log) {
            return log.write("board_health", {{"source",g_source}, {"running",running?"true":"false"},
            {"auto_state",auto_caption}, {"symbols",std::to_string(symbol_count)},
            {"snapshot_rows",std::to_string(g_rank_data.size())},{"snapshot_nq",std::to_string(markets.counts[0])},
            {"snapshot_ny",std::to_string(markets.counts[1])},{"snapshot_am",std::to_string(markets.counts[2])},
            {"latest_nq_ms",markets.age_ms(0,now)},{"latest_ny_ms",markets.age_ms(1,now)},
            {"latest_am_ms",markets.age_ms(2,now)},{"selected_markets",std::to_string(progress.selected)},
            {"recent_markets",std::to_string(progress.recent)},{"reception",reception},{"setup",rx.setup},
            {"snapshot_view_only",std::to_string(markets.view_only)},{"source_arca",std::to_string(rx.wire.arca)},
            {"nq_observed_seconds",std::to_string(cadence.observed_seconds())},
            {"nq_gap_seconds",std::to_string(cadence.gap_seconds())},
            {"board_mode",g_show_all?"all":"filtered"},
            {"market_filter",g_filter.market.empty()?"NASDAQ+NYSE":g_filter.market},
            {"top_n",std::to_string(g_filter.top_n)},{"matched_before_top",std::to_string(g_board_matches)},
            {"list_count",std::to_string(ListView_GetItemCount(g_list))},
            {"list_top",std::to_string(ListView_GetTopIndex(g_list))},
            {"visible",std::to_string(count_rows)}, {"stale_or_unknown",std::to_string(stale)},
            {"malformed",std::to_string(rejected)},
            {"last_update_age_ms",last && last<=now ? std::to_string(now-last) : ""},
            {"filters_match",g_run ? (same_filter(g_filter,g_run->plan.filter)?"true":"false") : ""},
            {"coverage","unverified"}});
        });
    }
#endif
    if (rows_changed) {
        if (previous_selection != next_selection) {
            ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            if (next_selection >= 0) {
                ListView_SetItemState(g_list, next_selection, LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
            }
        }
    }
    if(redraw_detail) invalidate_detail();
#ifdef IMBALANCE_LIVE_ENTRY
    refresh_exit_reference();
#endif
    const std::string update = last == 0 ? "--" : std::to_string((now - last) / 1000) + "s";
    const std::string age = g_source == "OFFLINE FILE" ? "Historical file; freshness unknown" :
        last == 0 ? "No accepted update" : "Last accepted update " + update + " ago";
    const auto* selected_quote=detail_row();
    std::string line=g_source+"  /  "+age;
    if (wire && selected_quote && selected_quote->receipt_et_ms>=0) {
        const int ms=selected_quote->receipt_et_ms;
        char receipt[24]{};
        sprintf_s(receipt,"%02d:%02d:%02d.%03d",ms/3600000,ms/60000%60,ms/1000%60,ms%1000);
        line="ET  "+selected_quote->symbol+"   |   Market ET  "+selected_quote->market_time+"     Received ET  "+receipt+
            "     Age  "+std::to_string(g_visible_health[detail_index()].age_ms)+" ms";
    }
    auto stats="  /  Rejected: "+std::to_string(rejected);
    if (rx.wire.unknown_source>rx.wire.arca)
        stats+="  /  Unknown source: "+std::to_string(rx.wire.unknown_source-rx.wire.arca);
    update_caption(g_count,line+"\r\nStale/stopped/unknown: "+std::to_string(stale)+stats+
        "  /  Latest quote by market, before filters. Stale after 5s.");
    const auto state=selected_quote?g_visible_health[detail_index()].state:feed_health::State::missing;
    const bool bad=wire && running && (now<g_bad_until.load() ||
        (selected_quote && state!=feed_health::State::recent));
    using panel_language::translate;
    std::wstring flag=translate(source==feed_health::Source::demo ? "DEMO" :
        source==feed_health::Source::historical ? "HISTORICAL" : wire ? "Feed stopped" : "No feed");
    auto color=wire?kDangerText:kMuted;
    auto detail=progress.details;
    if (wire && running) {
        flag=translate(reception);
        if (progress.selected)
            flag+=L"  "+std::to_wstring(progress.recent)+L"/"+std::to_wstring(progress.selected);
        color=bad || (progress.stale && !progress.recent) ? kDangerText :
            recent && !partial_setup && !cadence.gap_seconds() ? kBuy : kWarnText;
        if (bad) detail+=std::wstring(detail.empty()?L"":L"    \u00b7    ")+translate("Data warning");
    }
#ifdef IMBALANCE_LIVE_ENTRY
    if (g_run) {
        const bool aligned=same_filter(g_filter,g_run->plan.filter);
        flag+=L"    \u00b7    "+translate(aligned?"Filters match":"Board changed / Live unchanged");
        if (!aligned && color!=kDangerText) color=kWarnText;
        if (!bad) detail+=std::wstring(detail.empty()?L"":L"    \u00b7    ")+
            (g_run->plan.fresh_top?translate("Fresh Top"):L"Top")+L" "+std::to_wstring(g_run->plan.filter.top_n);
    }
#endif
    if (!detail.empty()) flag+=L"\r\n"+detail;
    if (g_signal_color!=color) { g_signal_color=color; InvalidateRect(g_signal,nullptr,TRUE); }
    g_captions.set(g_signal,flag);
    std::wstring info=translate("Updates do not prove full coverage.");
    if (wire && running) {
        const auto add=[&](const char* label,const std::wstring& value) {
            info+=L"    |    "+translate(label)+L": "+value;
        };
        if (rx.amex_failed) info+=L"    |    "+translate("AMEX subscription failed");
        else if (partial_setup) info+=L"    |    "+translate("Reconnect for selected markets");
        if ((mask & market::kNasdaq) || cadence.observed_seconds())
            add("NQ gaps (s)",cadence.span_seconds()>1 ? std::to_wstring(cadence.gap_seconds()) : L"--");
        if (rx.wire.arca) add("ARCA excluded",std::to_wstring(rx.wire.arca));
        if (markets.view_only) add("View only (Show all)",std::to_wstring(markets.view_only));
        if (rx.wire.plus_rejected) add("View-only excluded",std::to_wstring(rx.wire.plus_rejected));
    }
    g_captions.set(g_feed_info,info);
    update_caption(g_visible_metric, std::to_string(g_visible.size()));
    update_caption(g_held_metric, std::to_string(symbol_count));
    update_caption(g_update_metric, g_source == "OFFLINE FILE" ? "FILE" : update);
    if (g_visible.empty()) {
        // Explain the snapshot we just ranked, not packets queued for the next refresh.
        const char* message="";
        if (markets.view_only && markets.view_only==g_rank_data.size() && !g_show_all)
            message="Only view-only quotes received. Select Show all.";
        else if (!g_rank_data.empty()) message=kFilteredOut;
#ifdef IMBALANCE_LIVE_ENTRY
        else if (running) message=rx.empty_hint();
#else
        else if (running) message="Waiting for valid imbalance updates.";
#endif
        if (g_empty_message!=message) {
            g_empty_message=message;
            InvalidateRect(g_list,nullptr,FALSE);
        }
    } else g_empty_message.clear();
    focus_window::refresh(rows_changed);
}

void refresh_feedback(const char* message,bool warning) {
    g_refresh_warning=warning;
    g_feedback_until=message?GetTickCount64()+2000:0;
    HWND button=GetDlgItem(g_page,kRefreshData);
    update_caption(button,message?message:"Refresh data");
    InvalidateRect(button,nullptr,FALSE);
}

// This feed pushes updates. A manual refresh must never re-register a feed,
// start a worker, write to a gateway or change actual packet arrival times.
void refresh_board_now() {
    if(g_view!=View::board || g_in_scrollbar_loop || g_thumb_position) return;
    bool reloaded=false;
#ifndef IMBALANCE_LIVE_ENTRY
    if(g_source=="OFFLINE FILE" && !g_feed_file.empty() && !g_running.load()) {
        if(!read_feed_file(g_feed_file,true)) {
            refresh_feedback("Reload failed",true);
            return;
        }
        reloaded=true;
    }
#endif
    refresh(true);
    // F5 updates the whole report, including its native child header.
    RedrawWindow(g_list,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    const auto source=health_source();
    const bool stream=source==feed_health::Source::api || source==feed_health::Source::udp;
    if(stream && !g_running.load()) refresh_feedback("Feed stopped",true);
    else if(g_visible.empty()) {
        const bool has_rows=[] {
            std::lock_guard<std::mutex> lock(g_rows_mutex);
            return !g_rows.empty();
        }();
        refresh_feedback(has_rows?"No matches":"No data",true);
    } else if(stream && std::none_of(g_visible_health.begin(),g_visible_health.end(),
            [](const auto& entry){return entry.state==feed_health::State::recent;})) {
        refresh_feedback("No fresh data",true);
    } else refresh_feedback(reloaded?"File reloaded":"Recalculated",false);
}

bool board_shortcut(const MSG& msg) {
    if(msg.message!=WM_KEYDOWN || msg.wParam!=VK_F5 || g_view!=View::board ||
        (msg.hwnd!=g_window && !IsChild(g_window,msg.hwnd)) ||
        GetKeyState(VK_CONTROL)<0 || GetKeyState(VK_SHIFT)<0) return false;
    if(!(msg.lParam & (1L<<30))) refresh_board_now();
    return true;
}

#ifdef IMBALANCE_LIVE_ENTRY
void refresh_local_ppro() {
    const auto local = local_ppro::discover();
    if (g_subscription && g_running.load() &&
        !g_subscription->matches(local,live_session::process_start(g_subscription->endpoint.pid))) {
        const auto old = *g_subscription;
        stop_feed();
        board_event([&](auto& log) {
            return log.write("board_disconnect", {{"reason","api_identity_lost"},
                {"old_pid",std::to_string(old.endpoint.pid)},{"old_port",std::to_string(old.endpoint.port)},
                {"current_pid",std::to_string(local.endpoint.pid)},{"current_port",std::to_string(local.endpoint.port)}});
        });
        set_status(kReconnect);
    }
    const auto caption = local_ppro::describe(local);
    const bool found = local.status == local_ppro::Status::found;
    if (found != g_ppro_found) {
        g_ppro_found = found;
        g_backdrop_dirty = true;
        if (g_ppro_status) InvalidateRect(g_ppro_status, nullptr, TRUE);
        RECT dot = kPproDot;
        InflateRect(&dot, 1, 1);
        InvalidateRect(g_page, &dot, FALSE);
    }
    update_caption(g_ppro_status, caption);
    auto_live_panel::set_endpoint(g_auto_live, caption);
    update_caption(GetDlgItem(g_page, kApiPort), local.status == local_ppro::Status::found
        ? std::to_string(local.endpoint.port) : std::string{"--"});
}

// Keep Stop new orders accessible even when the card is outside the viewport.
void live_stop_menu(bool visible) {
    HMENU menu = GetMenu(g_window);
    if (visible) {
        const auto caption = panel_language::translate("Stop new orders");
        if (menu) {
            ModifyMenuW(menu, kStopRun, MF_BYCOMMAND | MF_STRING, kStopRun, caption.c_str());
        } else {
            menu = CreateMenu();
            if (!menu) return;
            if (!AppendMenuW(menu, MF_STRING, kStopRun, caption.c_str()) || !SetMenu(g_window, menu)) {
                DestroyMenu(menu);
                return;
            }
        }
    } else if (menu && SetMenu(g_window, nullptr)) {
        DestroyMenu(menu);
    }
    DrawMenuBar(g_window);
}

void open_auto_live() {
    switch_view(View::execution);
    // Reveal the complete panel on short desktops whenever it fits.
    RECT client{};
    GetClientRect(g_window,&client);
    const int missing=kAutoLiveY+auto_live_panel::kHeight+8-static_cast<int>(client.bottom);
    scroll_to((std::min)(kAutoLiveY-12,missing));
    auto_live_panel::focus(g_auto_live);
}

void show_strategies() {
    switch_view(View::board);
    open_filters();
}
#endif

std::string cell(const market::Row& row, int column) {
    char buffer[64] = {};
    switch (column) {
    case 0: return row.symbol;
    case 1: return row.side;
    case 2: return std::to_string(row.size);
    case 3: if (row.auction) { sprintf_s(buffer, "%.4f", *row.auction); return buffer; } break;
    case 4: if (row.continuous) { sprintf_s(buffer, "%.4f", *row.continuous); return buffer; } break;
    case 5: if (row.paired) return std::to_string(*row.paired); break;
    case 6:
#ifdef IMBALANCE_LIVE_ENTRY
        if (const auto listing = inferred_listing_market(row); !listing.empty())
            return listing == "NASDAQ" ? "NQ (listing)" : listing == "AMEX" ? "AM (listing)" : "NY (listing)";
        if (row.mmid == "N" && market::amex_display(row.symbol,row.mmid)) return "AM (listing)";
#endif
        return market::market_name(row);
    }
    return "-";
}

std::string health_cell(size_t index, int column) {
    if (index >= g_visible_health.size()) return "UNKNOWN";
    const auto& health = g_visible_health[index];
    if (column==8 && index<g_visible.size() && health.state==feed_health::State::recent &&
        market::display_only_symbol(g_visible[index].symbol)) return "View only";
#ifdef IMBALANCE_LIVE_ENTRY
    if (column==8 && g_run && index<g_visible.size() && health.state==feed_health::State::recent)
        return screening(g_visible[index]);
#endif
    if (column == 8 && health.state == feed_health::State::recent) return "Recent";
    if (column == 8) return feed_health::name(health.state);
    if (!has_age(health.state)) return "--";
    return std::to_string(health.age_ms / 1000) + "s";
}

void combo(int id, int x, int y, int width, const std::vector<const char*>& values, int selected) {
    HWND box = control("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                       x, y, width, 180, id);
    auto& choices = g_combo_choices[id];
    for (const char* value : values) choices.push_back(panel_language::widen(value));
    panel_language::set_choices(box, choices, selected);
}

#ifdef IMBALANCE_LIVE_ENTRY
// The taskbar should identify this copy even when the board is minimized.
void update_live_title() {
    const auto& panel = g_auto_live;
    const char* state = "NOT ARMED";
    if (panel.closing) state = "Exiting - waiting for background tasks";
    else if (panel.review) state = "CHECK POSITION NOW";
    else if (panel.worker.joinable()) {
        if (panel.stop) state = "STOPPING";
        else if (!panel.order_run) state = "READ-ONLY CHECK";
        else if (!panel.scheduled_et.empty()) state = "SCHEDULED";
        else state = panel.armed ? "ARMED - REAL ORDERS" : "Live strategy: starting";
    }
    const std::string caption = std::string_view(state) == "SCHEDULED"
        ? "Scheduled once: " + panel.scheduled_et : state;
    static std::string last_state;
    static bool last_zh = false;
    if (last_state == caption && last_zh == panel_language::simplified_chinese) return;
    const auto title = panel_language::translate(caption) + L"  |  " +
        panel_language::translate("Imbalance Auto Order Next") + L" v2.13.4-dev R64  |  PID " +
        std::to_wstring(GetCurrentProcessId());
    if (SetWindowTextW(g_window, title.c_str())) {
        last_state = caption;
        last_zh = panel_language::simplified_chinese;
    }
}

void log_clock_report() {
    board_event([](auto& log) {
        const auto& report=g_clock.shown;
        const auto state=report.reading.state;
        const bool measured=state!=clock_panel::State::unavailable && state!=clock_panel::State::step;
        return log.write("board_clock",{{"action",clock_panel::status_name(report.sync.status)},
            {"code",std::to_string(report.sync.code)},{"last_check",clock_panel::state_name(state)},
            {"last_server_minus_local_ms",measured ? std::to_string(report.reading.server_minus_pc_ms) : "unavailable"},
            {"age_ms",report.at ? std::to_string(GetTickCount64()-report.at) : "unavailable"},
            {"startup_limit_ms",std::to_string(auto_live_runtime::clock_start_limit_ms())}});
    });
}

void update_clock_panel() {
    const bool checked=g_clock.poll();
    if (checked && !g_clock.cancel) log_clock_report();
    if (checked && g_auto_live.clock_syncing) {
        g_auto_live.clock_syncing=false;
        if (!g_auto_live.closing) auto_live_panel::refresh_exit_hint(g_auto_live);
        else PostMessageW(g_window,WM_CLOSE,0,0);
    }
    const bool idle=!g_clock.busy() && !g_auto_live.worker.joinable() && !g_auto_live.closing;
    const auto enable=[](int id,bool on) {
        const auto control=GetDlgItem(g_page,id);
        if ((IsWindowEnabled(control)!=FALSE)!=on) EnableWindow(control,on);
    };
    enable(kClockCheck,idle);
    enable(kClockSync,idle && auto_live_panel::idle_for_sync(g_auto_live));
    auto caption=clock_panel::describe(g_clock.shown,g_clock.busy() && !g_clock.cancel,g_clock.syncing,
        panel_language::simplified_chinese,GetTickCount64(),auto_live_runtime::clock_start_limit_ms());
    if (caption.title!=g_clock_caption.title || caption.detail!=g_clock_caption.detail ||
        caption.tone!=g_clock_caption.tone) {
        g_clock_caption=std::move(caption);
        const auto field=GetDlgItem(g_page,kClockReading);
        SetWindowTextW(field,(g_clock_caption.title+L"\r\n"+g_clock_caption.detail).c_str());
        InvalidateRect(field,nullptr,FALSE);
    }
}

void begin_clock_check(bool sync) {
    if (g_clock.busy() || g_auto_live.worker.joinable() || g_auto_live.closing || g_auto_live.asking_close) return;
    if (sync) {
        if (!auto_live_panel::idle_for_sync(g_auto_live)) return;
        if (g_running.load()) {
            g_clock.shown.sync={clock_sync::Status::busy};
            log_clock_report();
            update_clock_panel();
            return;
        }
        g_auto_live.clock_syncing=true;
        auto_live_panel::refresh_exit_hint(g_auto_live);
    }
    if (!g_clock.start(sync) && sync) {
        g_auto_live.clock_syncing=false;
        auto_live_panel::refresh_exit_hint(g_auto_live);
    }
    update_clock_panel();
}

void change_language() {
    const LRESULT language = SendDlgItemMessageW(g_page, kLanguage, CB_GETCURSEL, 0, 0);
    if (language == CB_ERR || panel_language::simplified_chinese == (language == 1)) return;
    panel_language::simplified_chinese = language == 1;
    update_live_title();
    g_captions.refresh();
    update_clock_panel();
    for (const auto& entry : g_combo_choices) {
        if (entry.first == kStrategies) continue;
        const HWND box = field_window(entry.first);
        panel_language::set_choices(box, entry.second, SendMessageW(box, CB_GETCURSEL, 0, 0));
    }
    std::vector<std::wstring> strategies;
    for (size_t i = 0; i < g_strategies.size(); ++i) strategies.push_back(L"Preset " + std::to_wstring(i + 1));
    panel_language::set_choices(GetDlgItem(g_filters, kStrategies), strategies, static_cast<LRESULT>(g_strategy));
    update_headings();
    SetWindowTextW(g_filters,panel_language::translate("Board filters").c_str());
    RedrawWindow(g_filters,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    refresh(g_board_sort.column >= 6);
    auto_live_panel::refresh_language(g_auto_live);
    if (g_auto_live.owns_feed) live_stop_menu(true);
    g_backdrop_dirty = true;
    InvalidateRect(g_list, nullptr, FALSE);
    RedrawWindow(g_page,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN);
}
#endif

constexpr int kFilterWidth=792, kFilterHeight=562;
bool g_filter_error=false;
void filter_note(const std::string& problem={}) {
    g_filter_error=!problem.empty();
    const auto note=GetDlgItem(g_filters,kFilterNote);
    g_captions.set(note,g_filter_error ? panel_language::widen(problem) :
#ifdef IMBALANCE_LIVE_ENTRY
        L"Apply updates the board. Save settings also saves this preset and entry settings for the next run.\r\nApply before connecting for AMEX. Board changes do not update a running strategy."
#else
        L"Apply updates the board. Save settings also saves the preset and simulation settings."
#endif
    );
    InvalidateRect(note,nullptr,FALSE);
}

void close_filters(bool discard) {
    if (!g_filters || !IsWindowVisible(g_filters)) return;
    if (discard) show_filter_fields(g_strategies[g_strategy]);
    ShowWindow(g_filters,SW_HIDE);
    if (IsWindowVisible(g_window)) {
        SetActiveWindow(g_window);
        if (g_view==View::board) SetFocus(g_list);
    }
}

void open_filters(int column) {
    if (!g_filters || g_view!=View::board) return;
    if (!IsWindowVisible(g_filters)) {
        RECT owner{},frame{};
        GetWindowRect(g_window,&owner);
        GetWindowRect(g_filters,&frame);
        MONITORINFO monitor{};
        monitor.cbSize=sizeof(monitor);
        if (!GetMonitorInfoW(MonitorFromWindow(g_window,MONITOR_DEFAULTTONEAREST),&monitor)) return;
        const auto& area=monitor.rcWork;
        const LONG width=frame.right-frame.left,height=frame.bottom-frame.top;
        const LONG x=(std::max)(area.left,(std::min)(area.right-width,(owner.left+owner.right-width)/2));
        const LONG y=(std::max)(area.top,(std::min)(area.bottom-height,(owner.top+owner.bottom-height)/2));
        filter_note();
        // A hidden, isolated UI test host must not put a tool window on the user's desktop.
        SetWindowPos(g_filters,HWND_TOP,IsWindowVisible(g_window)?x:-30000,y,0,0,SWP_NOSIZE|SWP_SHOWWINDOW);
    }
    SetActiveWindow(g_filters);
    int target=kStrategies;
    if (column==0) target=GetDlgItem(g_filters,kEditSymbols) ? kEditSymbols : kSymbol;
    else if (column==1) target=kSide;
    else if (column>=2 && column<=5) target=kBounds[(column-2)*2];
    else if (column==6) target=kMarket;
    else if (column>6 || !IsWindowEnabled(GetDlgItem(g_filters,target))) target=kPresetRank;
    const auto field=GetDlgItem(g_filters,target);
    SetFocus(field);
    if (target==kSymbol || (column>=2 && column<=5)) SendMessageW(field,EM_SETSEL,0,-1);
    SendMessageW(g_filters,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
}

LRESULT CALLBACK filter_header_proc(HWND header,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (msg==WM_RBUTTONDOWN || msg==WM_RBUTTONDBLCLK) return 0;
    if (msg==WM_RBUTTONUP || msg==WM_CONTEXTMENU) {
        POINT point{static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};
        if (msg==WM_CONTEXTMENU) ScreenToClient(header,&point);
        // The native hit test maps a few pixels of each cell to the previous
        // resize handle. A context click always belongs to the visible cell.
        int column=-1;
        for (int i=0;l!=-1 && i<Header_GetItemCount(header);++i) {
            RECT bounds{};
            if (Header_GetItemRect(header,i,&bounds) && PtInRect(&bounds,point)) { column=i; break; }
        }
        open_filters(column);
        return 0;
    }
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(header,filter_header_proc,id);
    return DefSubclassProc(header,msg,w,l);
}

LRESULT CALLBACK filter_window_proc(HWND popup,UINT msg,WPARAM w,LPARAM l) {
    switch (msg) {
    case WM_CLOSE: close_filters(true); return 0;
    case WM_COMMAND:
        if (LOWORD(w)==IDCANCEL) { close_filters(true); return 0; }
        if (LOWORD(w)==IDOK && !l) {
            auto target=GetFocus();
            wchar_t cls[16]{};
            GetClassNameW(target,cls,16);
            if (!IsChild(popup,target) || _wcsicmp(cls,L"Button")!=0) target=GetDlgItem(popup,kApply);
            SendMessageW(target,BM_CLICK,0,0);
            return 0;
        }
        if (LOWORD(w)==kClearFilters && HIWORD(w)==BN_CLICKED) {
            // Preserve the selected markets, rank and Top N; no implicit apply.
#ifdef IMBALANCE_LIVE_ENTRY
            g_symbol_filter_draft.clear();
#endif
            show_symbol_filter({});
            SendDlgItemMessageW(popup,kSide,CB_SETCURSEL,0,0);
            for (int id:kBounds) SetDlgItemTextW(popup,id,L"");
            filter_note();
            return 0;
        }
        if (HIWORD(w)==EN_CHANGE) return 0;
        return SendMessageW(g_window,msg,w,l);
    case WM_CTLCOLORSTATIC:
        if (GetDlgCtrlID(reinterpret_cast<HWND>(l))==kFilterNote && g_filter_error) {
            SetTextColor(reinterpret_cast<HDC>(w),kWarnText);
            SetBkColor(reinterpret_cast<HDC>(w),kCard);
            return reinterpret_cast<LRESULT>(g_white_brush);
        }
        [[fallthrough]];
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: case WM_DRAWITEM:
        return SendMessageW(g_window,msg,w,l);
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(popup,&ps);
        FillRect(dc,&ps.rcPaint,g_white_brush);
        for (int y:{69,201,431,488}) input_style::fill(dc,{24,y,768,y+1},kLine);
        input_style::fill(dc,{523,221,524,414},kLine);
        EndPaint(popup,&ps);
        return 0;
    }
    case WM_NCDESTROY: g_filters=nullptr; break;
    }
    return DefWindowProcW(popup,msg,w,l);
}

bool create_filter_window(HWND owner) {
    WNDCLASSW wc{};
    wc.lpfnWndProc=filter_window_proc;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    wc.lpszClassName=L"ImbalanceBoardFilters";
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    constexpr DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN;
    constexpr DWORD ex=WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT;
    RECT r{0,0,kFilterWidth,kFilterHeight};
    if (!AdjustWindowRectEx(&r,style,FALSE,ex)) return false;
    g_filters=CreateWindowExW(ex,wc.lpszClassName,panel_language::translate("Board filters").c_str(),
        style,0,0,r.right-r.left,r.bottom-r.top,owner,nullptr,wc.hInstance,nullptr);
    if (g_filters) apply_window_chrome(g_filters);
    return g_filters!=nullptr;
}

void create_ui() {
    constexpr DWORD button=BS_PUSHBUTTON|WS_TABSTOP;
    constexpr DWORD edit=WS_BORDER|ES_AUTOHSCROLL|WS_TABSTOP;
    control("BUTTON","Market board",button,351,13,168,40,kBoard);
    control("BUTTON","Focus",button,780,15,120,36,kFocus);
#ifdef IMBALANCE_LIVE_ENTRY
    control("BUTTON","Live strategy",button,527,13,232,40,kAutoLive);
    control("BUTTON","Preset catalog",button,907,15,174,36,kCatalog);
    HWND language=control("COMBOBOX","",CBS_DROPDOWNLIST|WS_TABSTOP,1102,19,126,90,kLanguage);
    panel_language::set_choices(language,{L"English",panel_language::kChinese},0);
    g_status=control("STATIC","Waiting for live market data.",SS_OWNERDRAW,58,68,438,42,kStatus);
    control("STATIC","",SS_OWNERDRAW,515,68,215,42,kClockReading);
    control("BUTTON","Recheck",button,733,73,76,32,kClockCheck);
    control("BUTTON","Sync time",button,815,73,88,32,kClockSync);
    g_ppro_status=hint(control("STATIC","Detecting local PProAPI...",SS_NOPREFIX|SS_CENTERIMAGE,934,75,294,28));
#else
    control("BUTTON","Ledger",button,527,13,162,40,kPaperView);
    control("BUTTON","Demo data",button,936,15,124,36,kDemo);
    control("BUTTON","Open feed file",button,1072,15,156,36,kOpenFeed);
    g_status=control("STATIC","No data. Live orders are disabled.",SS_OWNERDRAW,58,68,844,42,kStatus);
#endif
    // One persistent, owned tool window. It never replaces the board or its live stop menu.
    g_build_filters=true;
    label("Preset",24,27,72);
    combo(kStrategies,102,20,190,{"Preset 1"},0);
    control("BUTTON","New preset",button,304,17,136,36,kAddStrategy);
    control("BUTTON","Save settings",button,604,17,164,36,kSaveSettings);

    label("Symbol contains",24,86,425);
    label("Side",586,86,182);
#ifdef IMBALANCE_LIVE_ENTRY
    control("EDIT","",edit|ES_READONLY,24,109,430,32,kSymbol);
    control("BUTTON","Edit...",button,466,108,106,34,kEditSymbols);
#else
    control("EDIT","",edit,24,109,548,32,kSymbol);
#endif
    combo(kSide,586,111,182,{"Any","B","S","N"},0);
    label("Market",24,164,104);
    for (const auto& option : kMarketChecks)
        control("BUTTON",option.name,BS_AUTOCHECKBOX | WS_TABSTOP,option.x,156,option.width,32,option.id);
    hint(control("STATIC","View only",SS_NOPREFIX,635,164,132,20));

    label("Range",24,219,106);
    label("Min",140,219,162);
    label("Max",326,219,162);
    const char* bounds_labels[]={"Size","AucPx","CntPx","PV"};
    for (int i=0;i<4;++i) {
        const int y=244+i*46;
        label(bounds_labels[i],24,y+7,108);
        control("EDIT","",edit,140,y,174,32,kBounds[i*2]);
        control("EDIT","",edit,326,y,174,32,kBounds[i*2+1]);
    }
    label("Preset ranking",546,219,222);
    combo(kPresetRank,546,245,222,{kHeadings[0],kHeadings[1],kHeadings[2],kHeadings[3],
                                  kHeadings[4],kHeadings[5],kHeadings[6]},0);
    combo(kRankDirection,546,291,222,{"Descending","Ascending"},0);
    label("Top N",546,343,86);
    control("EDIT","",edit,634,336,134,32,kTop);
    hint(control("STATIC","Ranking selects the Top N. Header clicks only sort displayed rows.",
                 SS_NOPREFIX,546,381,222,50));
    hint(control("STATIC","",SS_NOPREFIX,24,445,744,40,kFilterNote));
    control("BUTTON","Clear criteria",button,24,505,152,38,kClearFilters);
    control("BUTTON","Cancel",button,468,505,116,38,IDCANCEL);
    control("BUTTON","Apply filters",button,596,505,172,38,kApply);
    show_filter_fields(g_strategies[g_strategy]);
    g_build_filters=false;
    g_creating=View::board;
    control("STATIC","",SS_OWNERDRAW,0,110,424,206,kMix);
    control("STATIC","",SS_OWNERDRAW,424,110,824,206,kBreadth);
    g_count=hint(control("STATIC","No data",SS_NOPREFIX,36,754,767,42,kCount));
    g_signal=hint(control("STATIC","",SS_NOPREFIX|SS_RIGHT,806,754,414,42));
    g_visible_metric=control("STATIC","0",SS_NOPREFIX,kVisibleX,kMetricY,kMetricW,kMetricH);
    g_held_metric=control("STATIC","0",SS_NOPREFIX,kHeldX,kMetricY,kMetricW,kMetricH);
    g_update_metric=control("STATIC","--",SS_NOPREFIX,kUpdatedX,kMetricY,kMetricW,kMetricH);
    for(HWND metric : {g_visible_metric,g_held_metric,g_update_metric})
        SendMessageW(metric,WM_SETFONT,reinterpret_cast<WPARAM>(g_section_font),TRUE);
    control("BUTTON","Show all",button,kShowAllX,kActionsY,kShowAllW,36,kShowAll);
    control("BUTTON","Filters",button,kFiltersX,kActionsY,92,36,kFilters);
    control("BUTTON","Refresh data",button,kRefreshX,kActionsY,kRefreshW,36,kRefreshData);
    control("BUTTON","Expand table",button,1071,kActionsY,151,36,kExpand);
    label("API port",210,819,65);
    label("UDP port",376,819,75);
    control("EDIT","19112",edit,458,811,100,34,kUdpPort);
    control("BUTTON","Listen UDP only",button,695,808,170,40,kListenUdp);
    control("BUTTON","Connect PProAPI",button,877,808,180,40,kConnect);
    control("BUTTON","Stop feed",button,1069,808,151,40,kStop);
    g_feed_info=hint(control("STATIC","",SS_NOPREFIX,36,860,1184,24));
#ifdef IMBALANCE_LIVE_ENTRY
    control("STATIC","--",SS_CENTER|SS_CENTERIMAGE,281,811,74,34,kApiPort);

#else
    control("EDIT","8080",edit,281,811,74,34,kApiPort);

    g_creating=View::execution;
    section_label("Scratch simulation",38,296,260);
    label("Shares", 38, 340, 84);
    label("Open cap", 127, 340, 84);
    label("Close cap", 216, 340, 84);
    control("EDIT", "100", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 38, 362, 80, 29, kShares);
    control("EDIT", "5", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 127, 362, 80, 29, kOpenCap);
    control("EDIT", "5", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 216, 362, 80, 29, kCloseCap);
    label("Pct", 38, 399, 84);
    label("Abs", 127, 399, 84);
    control("EDIT", "0", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 38, 420, 80, 29, kPct);
    control("EDIT", "0", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 127, 420, 80, 29, kAbsolute);
    label("Order type", 38, 456, 150);
    combo(kOrderType, 38, 477, 260,
          {"Limit DAY", "Limit IOC", "EDGA ROUT Limit DAY"}, 0);
    control("BUTTON", "Scratch open", BS_PUSHBUTTON | WS_TABSTOP, 38, 514, 122, 30, kSimOpen);
    control("BUTTON", "Scratch close", BS_PUSHBUTTON | WS_TABSTOP, 176, 514, 122, 30, kSimClose);
    control("BUTTON", "Flatten open", BS_PUSHBUTTON | WS_TABSTOP, 38, 550, 122, 30, kSimFlatOpen);
    control("BUTTON", "Flatten close", BS_PUSHBUTTON | WS_TABSTOP, 176, 550, 122, 30, kSimFlatClose);
    control("BUTTON", "Reset simulation", BS_PUSHBUTTON | WS_TABSTOP, 38, 586, 260, 30, kSimReset);
    g_sim_log = control("EDIT", "", WS_BORDER | ES_MULTILINE | ES_READONLY |
                        ES_AUTOVSCROLL | WS_VSCROLL, 38, 624, 260, 184, kSimLog);
#endif
    g_creating=View::board;
    const DWORD list_style = WS_BORDER | WS_CLIPCHILDREN | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL;
    g_list=control(WC_LISTVIEWA,"",list_style,28,383,1200,360,kList);
    ListView_SetUnicodeFormat(g_list, TRUE);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(g_list, kCard);
    ListView_SetTextBkColor(g_list, kCard);
    ListView_SetTextColor(g_list, kInk);
    SetWindowTheme(g_list, L"DarkMode_Explorer", nullptr);
    SetWindowSubclass(g_list, frame_proc, 2, 0);
    SetWindowSubclass(ListView_GetHeader(g_list),filter_header_proc,10,0);
    g_row_spacing = ImageList_Create(1, 40, ILC_COLOR32, 1, 1);
    if (g_row_spacing) ListView_SetImageList(g_list, g_row_spacing, LVSIL_SMALL);
    SendMessageA(ListView_GetHeader(g_list), WM_SETFONT, reinterpret_cast<WPARAM>(g_value_font), TRUE);
    const int widths[] = {174,104,184,120,120,127,116,76,155};
    for (int i = 0; i < static_cast<int>(std::size(kHeadings)); ++i) {
        auto heading = panel_language::translate(kHeadings[i]);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        col.fmt = i >= 2 && i <= 5 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        col.pszText = heading.data();
        col.cx = widths[i];
        col.iSubItem = i;
        SendMessageW(g_list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&col));
    }
#ifndef IMBALANCE_LIVE_ENTRY
    g_creating=View::execution;
    section_label("Paper ledger   /   Demo only", 352, 297, 800);
    hint(control("STATIC", "Saved attempts, shared caps and restart review. Uses left-panel settings. No live orders.",
          SS_NOPREFIX, 352, 327, 874, 20));
    control("BUTTON", "Paper open", BS_PUSHBUTTON | WS_TABSTOP, 352, 357, 122, 31, kPaperOpen);
    control("BUTTON", "Paper close", BS_PUSHBUTTON | WS_TABSTOP, 484, 357, 122, 31, kPaperClose);
    control("BUTTON", "Review history", BS_PUSHBUTTON | WS_TABSTOP, 616, 357, 142, 31, kPaperReview);
    control("BUTTON", "Inject unknown", BS_PUSHBUTTON | WS_TABSTOP, 768, 357, 146, 31, kPaperUnknown);
    control("BUTTON", "Resolve as rejected", BS_PUSHBUTTON | WS_TABSTOP, 924, 357, 180, 31, kPaperResolve);
    g_paper_state = control("STATIC", "", SS_NOPREFIX, 352, 401, 874, 40, kPaperState);
    g_paper_log = control("EDIT", "", WS_BORDER | ES_MULTILINE | ES_READONLY |
        ES_AUTOVSCROLL | WS_VSCROLL, 352, 448, 856, 193, kPaperLog);
    section_label("Offline safety",352,673,360);
    hint(control("STATIC","Local Demo only. No live orders.\r\nUNKNOWN blocks paper runs. Use free OPEN capacity to inject it.\r\n"
        "Resolve UNKNOWN, then review restored history when requested.\r\nReset keeps durable attempts. Recent data is still unverified.",
        SS_NOPREFIX,352,709,850,92));
    refresh_simulation();
#endif
    g_creating=View::common;
#ifndef IMBALANCE_LIVE_ENTRY
    restore_settings();
    std::wstring path;
    std::string error;
    if (paper_path(path, error)) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        const DWORD code = GetLastError();
        if (attributes != INVALID_FILE_ATTRIBUTES || code != ERROR_FILE_NOT_FOUND) {
            if (!ensure_paper(error)) set_status("ERROR: paper ledger: " + error);
            else if (g_paper.snapshot().review_required)
                set_status("Restored paper attempts require review. Live orders remain disabled.");
        }
    }
    refresh_paper();
#endif
    SetTimer(g_window, kRefreshTimer, 150, nullptr);
#ifdef IMBALANCE_LIVE_ENTRY
    SetTimer(g_window, kLocalPproTimer, 2000, nullptr);
#endif
}

Gdiplus::Color gdip_color(COLORREF color, BYTE alpha) {
    return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
}

void round_path(Gdiplus::GraphicsPath& path, float left, float top, float right, float bottom,
                float radius) {
    const float d = radius * 2.0f;
    path.AddArc(left, top, d, d, 180.0f, 90.0f);
    path.AddArc(right - d, top, d, d, 270.0f, 90.0f);
    path.AddArc(right - d, bottom - d, d, d, 0.0f, 90.0f);
    path.AddArc(left, bottom - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void round_rect(Gdiplus::Graphics& g, const RECT& rc, float radius, COLORREF fill,
                COLORREF border, bool stroke, BYTE alpha) {
    Gdiplus::GraphicsPath path;
    round_path(path, rc.left + 0.5f, rc.top + 0.5f, rc.right - 0.5f, rc.bottom - 0.5f, radius);
    Gdiplus::SolidBrush brush(gdip_color(fill, alpha));
    g.FillPath(&brush, &path);
    if (stroke) {
        Gdiplus::Pen pen(gdip_color(border), 1.0f);
        g.DrawPath(&pen, &path);
    }
}

#include "workspace_visuals.h"

// Empty results belong to the list's own back buffer. Overlapping STATICs
// disappear on list-only repaints and can obscure rows after the count changes.
void paint_empty_results(HDC dc) {
    RECT body{},header{};
    if (!GetClientRect(g_list,&body) || !GetWindowRect(ListView_GetHeader(g_list),&header)) return;
    MapWindowPoints(nullptr,g_list,reinterpret_cast<POINT*>(&header),2);
    body.top=header.bottom;
    if (body.bottom-body.top<154 || !RectVisible(dc,&body)) return;
    using panel_language::translate;
    const bool filtered=g_empty_message==kFilteredOut;
    const auto title=translate(filtered ? kFilteredOut : g_empty_message.empty() ? "No rows to display" : "Waiting for quotes");
    std::wstring detail;
    if (filtered)
        detail=panel_language::simplified_chinese ?
            L"\u53f3\u952e\u70b9\u51fb\u8868\u5934\u8c03\u6574\u7b5b\u9009\u6761\u4ef6\u3002" :
            L"Right-click a column header to adjust the filters.";
    else if (!g_empty_message.empty()) detail=translate(g_empty_message);
#ifdef IMBALANCE_LIVE_ENTRY
    else detail=translate("Connect to PProAPI or listen on the configured UDP port.");
#else
    else detail=translate("Load Demo data or open a feed file to begin.");
#endif
    const LONG center=body.right/2,top=(body.top+body.bottom-154)/2;
    DRAWITEMSTRUCT icon{};
    icon.hDC=dc;
    icon.rcItem={center-85,top,center+85,top+88};
    buffer_item(icon,paint_waiting);
    ink(dc,title,{0,top+97,body.right,top+125},kBody,g_value_font,DT_CENTER);
    ink(dc,detail,{0,top+130,body.right,top+154},kMuted,g_ui_font,DT_CENTER);
}

void paint_market_check(const DRAWITEMSTRUCT& item) {
    const HWND window = item.hwndItem;
    const HDC dc = item.hDC;
    const bool on = SendMessageW(window, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool enabled = IsWindowEnabled(window) != FALSE;
    const bool focus = GetFocus() == window;
    const COLORREF accent = enabled ? kAccent : kAccentDeep;
    FillRect(dc, &item.rcItem, g_white_brush);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        round_rect(g, {2, 7, 20, 25}, 4.0f, on ? accent : kWell,
                   on ? accent : window == g_hover_button ? kAccentHover : kFieldHover);
        if (on) {
            Gdiplus::Pen tick(gdip_color(kOnAccent), 2.2f);
            tick.SetLineJoin(Gdiplus::LineJoinRound);
            const Gdiplus::Point points[]{{6, 16}, {10, 20}, {16, 12}};
            g.DrawLines(&tick, points, 3);
        }
        if (focus && enabled) {
            Gdiplus::Pen ring(gdip_color(kAccent), 1.0f);
            g.DrawRectangle(&ring, 0, 5, 22, 22);
        }
    }
    wchar_t caption[64]{};
    GetWindowTextW(window, caption, static_cast<int>(std::size(caption)));
    ink(dc, caption, {27, 0, item.rcItem.right, item.rcItem.bottom}, !enabled ? kDisabled : on ? kInk : kBody, g_ui_font);
}

void draw_caps(HDC dc, const char* english, RECT rect, COLORREF color, HFONT font,
               UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    HGDIOBJ old_font = SelectObject(dc, font);
    SetTextColor(dc, color);
    const int old_extra = SetTextCharacterExtra(dc, panel_language::simplified_chinese ? 0 : 1);
    panel_language::draw(dc, english, &rect, flags | DT_NOPREFIX);
    SetTextCharacterExtra(dc, old_extra);
    SelectObject(dc, old_font);
}

void paint_backdrop(HDC dc, const RECT& client) {
    HBRUSH canvas = CreateSolidBrush(kCard);
    FillRect(dc, &client, canvas);
    DeleteObject(canvas);

    const int base=g_expanded?110:316;
    RECT header{0,0,client.right,110};
    FillRect(dc,&header,g_header_brush);
    SetBkMode(dc,TRANSPARENT);
    const auto old_font=SelectObject(dc,g_title_font);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        masthead(g);
        rule(g,28,65,1200,1);
#ifdef IMBALANCE_LIVE_ENTRY
        Gdiplus::SolidBrush dot(gdip_color(g_ppro_found?kBuy:kWarnText));
        g.FillEllipse(&dot,916,85,8,8);
        rule(g,504,74,1,30);
#endif
        if(g_view==View::board) {
            rule(g,36,796,1184,1);
            glyph(g,36,818,0);
            rule(g,181,base+17,1,32);
        }
#ifndef IMBALANCE_LIVE_ENTRY
        else {
            glyph(g,38,299,3);
            glyph(g,352,300,2);
            glyph(g,352,676,5);
            rule(g,320,280,1,544);
            rule(g,352,649,850,1);
        }
#endif
    }
    ink(dc,L"Imbalance",{70,0,198,64},kInk,g_title_font);
#ifdef IMBALANCE_LIVE_ENTRY
    draw_caps(dc,"LIVE MODE",{219,0,340,65},kDangerText,g_label_font);
#else
    draw_caps(dc,"PREVIEW",{207,0,340,65},kAccent,g_label_font);
    ink(dc,L"ORDERS OFF",{936,68,1226,109},kAccent,g_label_font,DT_RIGHT);
#endif
    if(g_view==View::board) {

        ink(dc,panel_language::translate(g_show_all?"All held quotes":"Market results"),
            {28,base+9,181,base+35},g_show_all?kAccentHover:kInk,g_section_font);
        ink(dc,panel_language::translate("Right-click a header"),{28,base+34,181,base+57},kMuted,g_small_font);
        draw_caps(dc,"VISIBLE ROWS",{kVisibleX,base+9,kVisibleX+kMetricW,base+33},kMuted,g_label_font);
        draw_caps(dc,"HELD SYMBOLS",{kHeldX,base+9,kHeldX+kMetricW,base+33},kMuted,g_label_font);
        draw_caps(dc,"LAST UPDATE",{kUpdatedX,base+9,kUpdatedX+kMetricW,base+33},kMuted,g_label_font);
        ink(dc,panel_language::translate("Data source"),{65,804,207,849},kInk,g_section_font);
    }
#ifndef IMBALANCE_LIVE_ENTRY
    else {
        draw_banner(dc,client.right,129);
        ink(dc,panel_language::translate("Ledger"),{39,110,831,229},kInk,g_metric_font);
    }
#endif
    SelectObject(dc, g_small_font);
    SetTextColor(dc, kMuted);
    RECT footer{38, footer_y(), 1226, footer_y() + 28};
#ifdef IMBALANCE_LIVE_ENTRY
    panel_language::draw(dc, "After all selected windows end, Enable live schedules the next trading day. Stop does not cancel orders or close positions.",
              &footer, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
#else
    panel_language::draw(dc, "Preview workspace  /  No live orders or schedules  /  Stop does not restore PProAPI output",
              &footer, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
#endif
    SelectObject(dc, old_font);
}

void paint_page(HWND window, HDC target, const RECT& damage) {
    if (IsRectEmpty(&damage)) return;
    RECT client{};
    GetClientRect(window, &client);
    // Cache the static artwork in document coordinates, not once per scroll position.
    if (!g_backdrop.matches(client.right, client.bottom)) {
        if (!g_backdrop.create(target, client.right, client.bottom)) {
            paint_backdrop(target, client);
            return;
        }
        g_backdrop_dirty = true;
    }
    if (g_backdrop_dirty) {
        paint_backdrop(g_backdrop.dc(), client);
        g_backdrop_dirty = false;
    }
    BitBlt(target, damage.left, damage.top, damage.right - damage.left, damage.bottom - damage.top,
           g_backdrop.dc(), damage.left, damage.top, SRCCOPY);
}

LRESULT CALLBACK page_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        paint_page(window, dc, paint.rcPaint);
        EndPaint(window, &paint);
        return 0;
    }
    // Keep the host responsible for commands, owner draw and the trading pane's
    // deferred close. The page only provides coordinates and clipping.
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_DRAWITEM:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return SendMessageW(GetParent(window), message, wparam, lparam);
    case WM_CLOSE:
        PostMessageW(GetParent(window), WM_CLOSE, 0, 0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

// Repaint the exposed controls at their final coordinates rather than copying
// pixels that belonged to a different child window in the old viewport.
constexpr UINT kPageMove = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS;

void invalidate_viewport() {
    RECT visible{};
    GetClientRect(g_window, &visible);
    OffsetRect(&visible, 0, g_scroll_y);
    RedrawWindow(g_page, &visible, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void scroll_to(int requested, bool sync_thumb) {
    const int position = std::clamp(requested, 0, g_scroll_limit);
    if (position != g_scroll_y &&
        SetWindowPos(g_page, nullptr, 0, -position, 0, 0, kPageMove | SWP_NOSIZE)) {
        g_scroll_y = position;
        invalidate_viewport();
    }
    if (sync_thumb && GetScrollPos(g_window, SB_VERT) != g_scroll_y) {
        SCROLLINFO info{sizeof(info), SIF_POS};
        info.nPos = g_scroll_y;
        SetScrollInfo(g_window, SB_VERT, &info, TRUE);
    }
}

void update_scroll_range() {
    RECT client{};
    GetClientRect(g_window, &client);
    const int bottom = footer_y() + 34;
    g_scroll_limit = (std::max)(0, bottom - (std::max)(0, static_cast<int>(client.bottom) - 1));
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
    info.nMax = bottom;
    info.nPage = static_cast<UINT>(client.bottom);
    info.nPos = (std::min)(g_scroll_y, g_scroll_limit);
    SetScrollInfo(g_window, SB_VERT, &info, TRUE);
    // The native scrollbar can change the client width when it first appears.
    GetClientRect(g_window, &client);
    if (SetWindowPos(g_page, nullptr, 0, -info.nPos, client.right,
                     (std::max<LONG>)(bottom + 1, client.bottom), kPageMove)) {
        g_scroll_y = info.nPos;
        invalidate_viewport();
    }
}

// During native capture the controls cannot be used. Print them once, including
// offscreen children, then present each thumb position with a single local blit.
// The real windows keep their focus, values and pending notifications.
void begin_drag_view() {
    if (!g_drag_view) return;
#ifdef IMBALANCE_LIVE_ENTRY
    // An active runner can change status asynchronously. Keep its live controls visible.
    if (g_auto_live.worker.joinable()) return;
#endif
    RECT page{}, client{};
    GetClientRect(g_page, &page);
    GetClientRect(g_window, &client);
    HDC target = GetDC(g_window);
    if (!target) return;
    const bool ready = g_drag_image.create(target, page.right, page.bottom);
    ReleaseDC(g_window, target);
    if (!ready) return;
    paint_page(g_page, g_drag_image.dc(), page);
    SendMessageW(g_page, WM_PRINT, reinterpret_cast<WPARAM>(g_drag_image.dc()),
                 PRF_CLIENT | PRF_NONCLIENT | PRF_CHILDREN);
    if (!SetWindowPos(g_drag_view, HWND_TOP, 0, 0, client.right, client.bottom,
                      SWP_NOACTIVATE | SWP_SHOWWINDOW)) g_drag_image.reset();
}

void track_thumb(int position) {
    position = std::clamp(position, 0, g_scroll_limit);
    if (g_thumb_position == position || (!g_thumb_position && position == g_scroll_y)) return;
    const bool first = !g_thumb_position;
    const int dy = g_thumb_position.value_or(g_scroll_y) - position;
    g_thumb_position = position;
    if (first) begin_drag_view();
    if (g_drag_image.dc()) {
        // This surface has no child HWNDs. Its overlapping pixels can safely
        // move together; only the newly exposed strip needs another bitmap copy.
        if (first || ScrollWindowEx(g_drag_view, 0, dy, nullptr, nullptr, nullptr, nullptr, SW_INVALIDATE) == ERROR)
            InvalidateRect(g_drag_view, nullptr, FALSE);
        UpdateWindow(g_drag_view);
    } else {
        scroll_to(position, false);
    }
}

void finish_thumb(bool commit = true) {
    if (!g_thumb_position) return;
    const int requested = commit ? *g_thumb_position : g_scroll_y;
    scroll_to(requested);
    if (g_drag_image.dc()) {
        ShowWindow(g_drag_view, SW_HIDE);
        g_drag_image.reset();
        invalidate_viewport();
    }
    g_thumb_position.reset();
}

void reveal_keyboard_focus() {
    const HWND focus = GetFocus();
    if (!focus || !IsChild(g_window, focus)) return;
    RECT target{}, client{};
    GetWindowRect(focus, &target);
    MapWindowPoints(nullptr, g_window, reinterpret_cast<POINT*>(&target), 2);
    GetClientRect(g_window, &client);
    if (target.top < 0) scroll_to(g_scroll_y + target.top - 12);
    else if (target.bottom > client.bottom)
        scroll_to(g_scroll_y + target.bottom - client.bottom + 12);
}

void switch_view(View view) {
    const HWND previous=GetFocus();
    const bool restore=previous && IsChild(g_page,previous);
    if (view!=View::board) close_filters(true);
    g_view=view;
    g_backdrop_dirty=true;
    scroll_to(0);
    for(const auto& entry:g_views) {
        const HWND w=entry.first;
        const int id=GetDlgCtrlID(w);
        const bool summary=id==kMix || id==kBreadth;
        const bool show=entry.second==view && (!summary || !g_expanded);
        if(show!=((GetWindowLongPtrW(w,GWL_STYLE)&WS_VISIBLE)!=0)) ShowWindow(w,show?SW_SHOWNA:SW_HIDE);
    }
#ifdef IMBALANCE_LIVE_ENTRY
    ShowWindow(g_auto_live.window,view==View::execution?SW_SHOWNA:SW_HIDE);
#endif
    if(restore && !IsWindowVisible(previous))
        SetFocus(GetDlgItem(g_page,kBoard));
    RedrawWindow(g_page,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

void paint_button(const DRAWITEMSTRUCT& item) {
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool hover = g_hover_button == item.hwndItem;
    const bool primary = item.CtlID == kDemo || item.CtlID == kApply;
    const bool caution = item.CtlID == kPaperUnknown || item.CtlID == kAutoLive;
#ifdef IMBALANCE_LIVE_ENTRY
    // While real automatic orders are armed the Auto live shortcut turns red.
    const bool danger = item.CtlID == kAutoLive && (g_auto_live.review ||
        (g_auto_live.worker.joinable() && g_auto_live.armed && !g_auto_live.stop));
#else
    const bool danger = false;
#endif
    if(item.CtlID==kBoard || item.CtlID==kAutoLive || item.CtlID==kPaperView) {
        const bool active=g_view==(item.CtlID==kBoard?View::board:View::execution);
        const RECT rc=item.rcItem;
        const bool live=item.CtlID==kAutoLive;
        const auto color=danger || active || hover?kInk:kLabel;
        input_style::fill(item.hDC,rc,kHeader);
        if(active || danger || hover || pressed) {
            Gdiplus::Graphics g(item.hDC);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const auto bg=danger?kDanger:pressed?kWell:active?kSoft:kRowHover;
            round_rect(g,rc,7.f,bg,bg,false);
            if(active && !danger) {
                Gdiplus::SolidBrush mark(gdip_color(live?kDangerText:kAccent));
                g.FillRectangle(&mark,rc.right/2-14,rc.bottom-3,28,2);
            }
        }
        wchar_t name[128]{};
        GetWindowTextW(item.hwndItem,name,128);
        ink(item.hDC,name,rc,color,wcslen(name)>22?g_ui_font:g_section_font,DT_CENTER);
        if((item.itemState&ODS_FOCUS) && !(item.itemState&ODS_NOFOCUSRECT)) {
            RECT focus=rc; InflateRect(&focus,-4,-6); DrawFocusRect(item.hDC,&focus);
        }
        return;
    }
    COLORREF fill_color = kSoft, border_color = kField, text_color = kHeaderText;
    if (danger) {
        fill_color = pressed ? RGB(153, 27, 27) : hover ? RGB(239, 68, 68) : kDanger;
        border_color = fill_color;
        text_color = RGB(255, 255, 255);
    } else if (primary) {
        fill_color = pressed ? kAccentDark : hover ? kAccentHover : kAccent;
        border_color = fill_color;
        text_color = kOnAccent;
    } else if(item.CtlID==kRefreshData && g_feedback_until) {
        fill_color=g_refresh_warning?kWarnFill:kAccentTint;
        border_color=g_refresh_warning?kWarnLine:kAccentDeep;
        text_color=g_refresh_warning?kWarnText:kAccentHover;
    } else if(item.CtlID==kConnect) {
        fill_color=pressed?kWell:hover?kSoft:kAccentTint;
        border_color=hover?kAccent:kAccentDeep;
        text_color=kAccentHover;
    } else if(item.CtlID==kCatalog || item.CtlID==kFocus || item.CtlID==kRefreshData ||
              item.CtlID==kShowAll || item.CtlID==kExpand) {
        const auto plane=item.CtlID==kCatalog || item.CtlID==kFocus?kHeader:kCard;
        fill_color=pressed?kWell:hover?kSoft:plane;
        border_color=fill_color;
        text_color=hover?kInk:kBody;
    } else if (caution) {
        fill_color=pressed ? kWell : hover ? RGB(82,38,51) : kDangerFill;
        border_color=hover ? kDangerText : kDangerLine;
        text_color=kDangerText;
    } else {
        fill_color = pressed ? kWell : hover ? kRowHover : kSoft;
        border_color = hover ? kFieldHover : kField;
    }
    if (disabled) {
        fill_color = kCard;
        border_color = kLine;
        text_color = kDisabled;
    }
    // Buttons sit on cards; paint the corners first so rounding is clean.
    const bool nav=item.CtlID==kDemo || item.CtlID==kOpenFeed || item.CtlID==kPaperView ||
        item.CtlID==kAutoLive || item.CtlID==kCatalog || item.CtlID==kFocus ||
        item.CtlID==kClockCheck || item.CtlID==kClockSync;
    FillRect(item.hDC,&item.rcItem,nav?g_header_brush:g_white_brush);
    {
        Gdiplus::Graphics g(item.hDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        RECT body = item.rcItem;
        round_rect(g, body, 6.0f, fill_color, border_color);
        if (item.CtlID==kFocus) {
            Gdiplus::Pen pen(gdip_color(text_color),1.5f);
            g.DrawEllipse(&pen,13,10,15,15);
            g.DrawEllipse(&pen,18,15,5,5);
        } else if (item.CtlID==kCatalog) {
            Gdiplus::Pen pen(gdip_color(text_color),1.5f);
            for(int y : {11,17,23}) {
                g.DrawLine(&pen,19,y,22,y);
                g.DrawLine(&pen,26,y,35,y);
            }
        } else if (item.CtlID==kFilters) {
            Gdiplus::Pen pen(gdip_color(text_color),1.6f);
            pen.SetLineJoin(Gdiplus::LineJoinRound);
            const Gdiplus::Point funnel[]={{12,12},{26,12},{21,18},{21,23},{17,25},{17,18},{12,12}};
            g.DrawLines(&pen,funnel,static_cast<int>(std::size(funnel)));
        } else if(item.CtlID==kShowAll) {
            Gdiplus::Pen pen(gdip_color(text_color),1.45f);
            g.DrawBezier(&pen,9,18,14,10,22,10,27,18);
            g.DrawBezier(&pen,9,18,14,26,22,26,27,18);
            g.DrawEllipse(&pen,15,15,6,6);
            if(g_show_all) g.DrawLine(&pen,10,10,26,26);
        } else if(item.CtlID==kExpand) {
            Gdiplus::Pen pen(gdip_color(text_color),1.55f);
            for(int dx:{-1,1}) for(int dy:{-1,1}) {
                const int edge=g_expanded?2:7;
                const int x=18+edge*dx,y=18+edge*dy;
                const int len=g_expanded?5:-5;
                g.DrawLine(&pen,x,y,x+dx*len,y);
                g.DrawLine(&pen,x,y,x,y+dy*len);
            }
        } else if(item.CtlID==kRefreshData) {
            Gdiplus::Pen pen(gdip_color(text_color),1.7f);
            pen.SetLineCap(Gdiplus::LineCapRound,Gdiplus::LineCapRound,Gdiplus::DashCapRound);
            if(pressed) g.TranslateTransform(0.f,1.f);
            if(!g_feedback_until) {
                g.DrawArc(&pen,14,11,13,13,25,290);
                g.DrawLine(&pen,25,9,25,14);
                g.DrawLine(&pen,20,14,25,14);
            } else if(g_refresh_warning) {
                g.DrawEllipse(&pen,14,11,14,14);
                g.DrawLine(&pen,21,14,21,18);
                g.DrawLine(&pen,21,21,21,22);
            } else {
                g.DrawLine(&pen,14,18,19,23);
                g.DrawLine(&pen,19,23,28,13);
            }
        }
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            Gdiplus::GraphicsPath ring;
            round_path(ring, body.left + 2.5f, body.top + 2.5f, body.right - 3.0f, body.bottom - 3.0f, 6.0f);
            Gdiplus::Pen pen(primary || danger ? Gdiplus::Color(200, 255, 255, 255) : gdip_color(kAccent), 1.5f);
            g.DrawPath(&pen, &ring);
        }
    }
    wchar_t caption[128] = {};
    GetWindowTextW(item.hwndItem, caption, static_cast<int>(std::size(caption)));
    HGDIOBJ old_font=SelectObject(item.hDC,g_ui_font);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, text_color);
    RECT text_rect = item.rcItem;
    if(item.CtlID==kFilters || item.CtlID==kRefreshData || item.CtlID==kCatalog || item.CtlID==kFocus ||
       item.CtlID==kShowAll || item.CtlID==kExpand) text_rect.left+=23;
    if (pressed) OffsetRect(&text_rect, 0, 1);
    DrawTextW(item.hDC, caption, -1, &text_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item.hDC, old_font);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        g_window = window;
        {
            WNDCLASSW page{};
            page.lpfnWndProc = page_proc;
            page.hInstance = GetModuleHandleW(nullptr);
            page.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            page.lpszClassName = L"ImbalanceScrollPage";
            if (!RegisterClassW(&page) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return -1;
            g_page = CreateWindowExW(WS_EX_CONTROLPARENT, page.lpszClassName, nullptr,
                WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                0, 0, 0, 0, window, nullptr, page.hInstance, nullptr);
            if (!g_page) return -1;
            g_drag_view = CreateWindowExW(0, L"STATIC", nullptr,
                WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS | SS_OWNERDRAW,
                0, 0, 0, 0, window, nullptr, page.hInstance, nullptr);
        }
        {
            Gdiplus::GdiplusStartupInput startup;
            if (Gdiplus::GdiplusStartup(&g_gdiplus, &startup, nullptr) != Gdiplus::Ok) g_gdiplus = 0;
        }
        g_ui_font = interface_font(14);
        g_section_font = interface_font(16,FW_SEMIBOLD);
        g_title_font = interface_font(23,FW_SEMIBOLD);
        g_metric_font = interface_font(46,FW_SEMIBOLD);
        g_quote_font = interface_font(33,FW_SEMIBOLD);
        g_table_font = interface_font(15);
        g_label_font = interface_font(13);
        g_small_font = interface_font(13);
        g_value_font = interface_font(20,FW_SEMIBOLD);
        g_white_brush = CreateSolidBrush(kCard);
        g_metric_brush = CreateSolidBrush(kSoft);
        g_header_brush = CreateSolidBrush(kHeader);
        g_well_brush = CreateSolidBrush(kWell);
        ui_theme::apply_window_chrome(window);
        dark_style(window, L"DarkMode_Explorer");
        if (!create_filter_window(window)) return -1;
        create_ui();
        for (int id : {kSymbol,kSide,kMarket,kMarketNyse,kMarketAmex,kMarketUnknown,kTop,
                       kPresetRank,kRankDirection,kStrategies,kApply,kSaveSettings})
            if (!GetDlgItem(g_filters,id)) return -1;
        for (int id:kBounds) if (!GetDlgItem(g_filters,id)) return -1;
#ifdef IMBALANCE_LIVE_ENTRY
        if (!auto_live_panel::create(g_auto_live, g_page, 20, kAutoLiveY, g_ui_font, g_title_font,
                                    show_strategies, save_settings))
            return -1;
    g_auto_live.reload_settings = restore_settings;
    g_auto_live.main_market = [](size_t& preset) -> std::string {
        preset = g_strategy;
        return market_selection();
    };
    g_auto_live.main_short_only = [] {
        return SendDlgItemMessageW(g_filters, kSide, CB_GETCURSEL, 0, 0) == 2;
    };
    g_auto_live.screen_config = [](std::string& encoded, std::string& error) {
        preview_config::Config config;
        if (!collect_settings(config, error)) return false;
        encoded = preview_config::encode(config);
        return true;
    };
    g_auto_live.startup_notice = [](const char* message) { set_status(message); };
    g_auto_live.switch_feed = [](bool starting) {
            live_stop_menu(starting);
            if (starting) {
                stop_feed();
                clear_rows();
                g_source = "AUTO LIVE (shared)";
                set_status("Live strategy controls the feed. Use Stop new orders to stop the run.");
            } else {
                std::atomic_store(&g_published,std::shared_ptr<const AppliedRun>{});
                if (g_auto_live.armed || g_auto_live.review)
                    set_status("Live strategy stopped. Check PPro8 orders, fills and positions.");
            }
            g_running.store(starting);
            refresh();
        };
        g_auto_live.display = display_quote;
        g_auto_live.diagnostics = [](const market::WireStats& wire,const feed_diagnostics::Receipt& counts) {
            std::lock_guard<std::mutex> lock(g_rows_mutex);
            g_board_rx.wire=wire;
            g_board_rx.counts=counts;
            g_board_rx.setup="shared";
        };
        g_auto_live.publish = publish_run;
        g_auto_live.clock_report=[](auto_live_runtime::ClockReading reading) {
            PostMessageW(g_window,kClockReport,static_cast<WPARAM>(reading.state),
                         static_cast<LPARAM>(reading.server_minus_pc_ms));
        };
        update_live_title();
        restore_settings();
        begin_clock_check(false);
#ifndef OFFLINE_UI_CAPTURE
    refresh_local_ppro();
#else
    update_caption(g_ppro_status, "Offline UI test");
    auto_live_panel::set_endpoint(g_auto_live, "Offline UI test - no gateway connected.");
#endif
#endif
        switch_view(View::board);
        update_scroll_range();
        return 0;
#ifdef IMBALANCE_LIVE_ENTRY
    case WM_ACTIVATEAPP:
        if (wparam && g_view == View::execution) auto_live_panel::refresh_exit_hint(g_auto_live);
        break;
#endif
    case WM_SIZE:
        finish_thumb(false);
        if (g_page && wparam != SIZE_MINIMIZED) update_scroll_range();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
        limits->ptMinTrackSize.x = 1280;
        limits->ptMinTrackSize.y = 450;
        limits->ptMaxTrackSize.x = 1280;
        return 0;
    }
    case WM_NCLBUTTONDOWN:
        if (wparam == HTVSCROLL) {
            // DefWindowProc owns native thumb tracking and paints the thumb.
            g_in_scrollbar_loop = true;
            const LRESULT result = DefWindowProcW(window, message, wparam, lparam);
            g_in_scrollbar_loop = false;
            finish_thumb();
            return result;
        }
        break;
    case WM_VSCROLL: {
        if (lparam) break; // A child scroll bar does not move the workspace.
        int next = g_scroll_y;
        switch (LOWORD(wparam)) {
        case SB_LINEUP: next -= 40; break;
        case SB_LINEDOWN: next += 40; break;
        case SB_PAGEUP: {
            RECT client{};
            GetClientRect(window, &client);
            next -= client.bottom;
            break;
        }
        case SB_PAGEDOWN: {
            RECT client{};
            GetClientRect(window, &client);
            next += client.bottom;
            break;
        }
        case SB_TOP: next = 0; break;
        case SB_BOTTOM: next = g_scroll_limit; break;
        case SB_THUMBTRACK:
            track_thumb(HIWORD(wparam));
            return 0;
        case SB_THUMBPOSITION:
            g_thumb_position = HIWORD(wparam);
            [[fallthrough]];
        case SB_ENDSCROLL:
            if (!g_in_scrollbar_loop) finish_thumb();
            return 0;
        default: return 0;
        }
        scroll_to(next);
        return 0;
    }
    case WM_CANCELMODE:
        finish_thumb(false);
        break;
    case WM_MOUSEWHEEL: {
        if (g_thumb_position) return 0;
        const int movement = g_wheel_remainder + GET_WHEEL_DELTA_WPARAM(wparam) * 80;
        g_wheel_remainder = movement % WHEEL_DELTA;
        if (movement / WHEEL_DELTA) scroll_to(g_scroll_y - movement / WHEEL_DELTA);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        const HWND child = reinterpret_cast<HWND>(lparam);
        if (child == g_status) {
            SetBkColor(dc, kHeader);
            SetTextColor(dc, kHeaderText);
            return reinterpret_cast<LRESULT>(g_header_brush);
        }
        bool soft = child == g_visible_metric || child == g_held_metric || child == g_update_metric;
#ifdef IMBALANCE_LIVE_ENTRY
        if(child==g_ppro_status) {
            SetBkColor(dc,kHeader);
            SetTextColor(dc,g_ppro_found?kBuy:kWarnText);
            return reinterpret_cast<LRESULT>(g_header_brush);
        }
        soft = soft || child == GetDlgItem(g_page, kApiPort);
#else
        soft = soft || child == g_sim_log || child == g_paper_log;
#endif
        COLORREF text = kInk;
        if (contains(g_section_labels, child)) {
            text = kInk;
        } else if (contains(g_field_labels, child)) {
            text = kLabel;
        } else if (contains(g_hint_labels, child)) {
            text = kMuted;
#ifdef IMBALANCE_LIVE_ENTRY
            if (child == g_ppro_status) text = g_ppro_found ? kBuy : kWarnText;
#endif
        } else if (soft && child != g_visible_metric && child != g_held_metric && child != g_update_metric) {
            text = kBody;
        }
        if(child==g_signal) text=g_signal_color;
        wchar_t class_name[8]{};
        GetClassNameW(child, class_name, static_cast<int>(std::size(class_name)));
        if (_wcsicmp(class_name, L"Edit") == 0) {
            // Read-only edits report as static controls; keep them styled like inputs.
            SetBkColor(dc, kWell);
            SetTextColor(dc, IsWindowEnabled(child) ? kInk : kDisabled);
            return reinterpret_cast<LRESULT>(g_well_brush);
        }
        if (child==g_visible_metric || child==g_held_metric || child==g_update_metric) soft=false;
        SetBkColor(dc, soft ? kSoft : kCard);
        SetTextColor(dc, text);
        return reinterpret_cast<LRESULT>(soft ? g_metric_brush : g_white_brush);
    }
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, kWell);
        SetTextColor(dc, kInk);
        return reinterpret_cast<LRESULT>(g_well_brush);
    }
    case WM_DRAWITEM: {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
        if (item && item->hwndItem == g_drag_view && g_drag_image.dc() && g_thumb_position) {
            RECT r{};
            if (GetClipBox(item->hDC, &r) == ERROR || !IntersectRect(&r, &r, &item->rcItem)) return TRUE;
            BitBlt(item->hDC, r.left, r.top, r.right - r.left, r.bottom - r.top,
                   g_drag_image.dc(), r.left, r.top + *g_thumb_position, SRCCOPY);
            return TRUE;
        }
#ifdef IMBALANCE_LIVE_ENTRY
        if (item && item->CtlType==ODT_STATIC && item->CtlID==kClockReading) {
            buffer_item(*item,[](const DRAWITEMSTRUCT& area) {
                FillRect(area.hDC,&area.rcItem,g_header_brush);
                using clock_panel::Tone;
                const auto& c=g_clock_caption;
                const auto color=c.tone==Tone::bad ? kDangerText : c.tone==Tone::warn ? kWarnText :
                    c.tone==Tone::good ? kBuy : kBody;
                ink(area.hDC,c.title,{0,1,area.rcItem.right,22},color,g_ui_font);
                ink(area.hDC,c.detail,{0,21,area.rcItem.right,41},c.tone==Tone::bad ? color : kBody,g_small_font);
            });
            return TRUE;
        }
#endif
        if(item && item->CtlType==ODT_STATIC && item->CtlID==kStatus) {
            buffer_item(*item,[](const DRAWITEMSTRUCT& area){
                const auto dc=area.hDC;
                FillRect(dc,&area.rcItem,g_header_brush);
                const auto old=SelectObject(dc,g_ui_font);
                SetBkMode(dc,TRANSPARENT);
                SetTextColor(dc,kHeaderText);
                std::wstring message(static_cast<size_t>(GetWindowTextLengthW(area.hwndItem))+1,L'\0');
                GetWindowTextW(area.hwndItem,message.data(),static_cast<int>(message.size()));
                RECT fit=area.rcItem;
                constexpr UINT flags=DT_NOPREFIX|DT_WORDBREAK;
                DrawTextW(dc,message.c_str(),-1,&fit,flags|DT_CALCRECT);
                RECT dest=area.rcItem;
                dest.top=(std::max)(0L,(dest.bottom-fit.bottom)/2);
                DrawTextW(dc,message.c_str(),-1,&dest,flags|DT_END_ELLIPSIS);
                SelectObject(dc,old);
            });
            return TRUE;
        }
        if (item && item->CtlType==ODT_STATIC && (item->CtlID==kBreadth || item->CtlID==kMix)) {
            buffer_item(*item,paint_symbol_detail);
            return TRUE;
        }
        if (item && item->CtlType == ODT_BUTTON) {
            buffer_item(*item, paint_button);
            return TRUE;
        }
        break;
    }
    case WM_COMMAND:
#ifdef IMBALANCE_LIVE_ENTRY
        if (g_auto_live.closing) return 0;
        if (LOWORD(wparam)==kClockCheck || LOWORD(wparam)==kClockSync) {
            const bool change=LOWORD(wparam)==kClockSync;
            const HWND button=GetDlgItem(g_page,LOWORD(wparam));
            if (HIWORD(wparam)==BN_CLICKED && button && button==reinterpret_cast<HWND>(lparam) &&
                IsWindowEnabled(button) && IsWindowEnabled(window) && (!change || g_sync_action)) {
                g_sync_action=false;
                begin_clock_check(change);
            }
            return 0;
        }
        if (g_auto_live.clock_syncing && (LOWORD(wparam)==kConnect || LOWORD(wparam)==kListenUdp)) return 0;
#endif
        if(LOWORD(wparam)==kFocus && HIWORD(wparam)==BN_CLICKED) {
            focus_window::open();
            return 0;
        }
        if(LOWORD(wparam)==kShowAll && HIWORD(wparam)==BN_CLICKED && g_view==View::board) {
#ifdef IMBALANCE_LIVE_ENTRY
            if (g_auto_live.worker.joinable()) return 0;
#endif
            show_all_quotes(!g_show_all);
            refresh(true);
            if (!g_visible.empty()) ListView_EnsureVisible(g_list,0,FALSE);
            return 0;
        }
        if(LOWORD(wparam)==kRefreshData && HIWORD(wparam)==BN_CLICKED) {
            refresh_board_now();
            return 0;
        }
        if(HIWORD(wparam)==BN_CLICKED && LOWORD(wparam)==kBoard) {
            switch_view(View::board);
            return 0;
        }
        if(HIWORD(wparam)==BN_CLICKED && LOWORD(wparam)==kFilters) {
            open_filters();
            return 0;
        }
        if(LOWORD(wparam)==kExpand && HIWORD(wparam)==BN_CLICKED && g_view==View::board) {
            g_expanded=!g_expanded;
            const int lift=g_expanded?206:0;
            HWND toggle=GetDlgItem(g_page,kExpand);
            g_captions.set(toggle,g_expanded?L"Show summary":L"Expand table");
            MoveWindow(toggle,1071,kActionsY-lift,151,36,FALSE);
            MoveWindow(GetDlgItem(g_page,kRefreshData),kRefreshX,kActionsY-lift,kRefreshW,36,FALSE);
            MoveWindow(GetDlgItem(g_page,kShowAll),kShowAllX,kActionsY-lift,kShowAllW,36,FALSE);
            MoveWindow(GetDlgItem(g_page,kFilters),kFiltersX,kActionsY-lift,92,36,FALSE);
            MoveWindow(g_visible_metric,kVisibleX,kMetricY-lift,kMetricW,kMetricH,FALSE);
            MoveWindow(g_held_metric,kHeldX,kMetricY-lift,kMetricW,kMetricH,FALSE);
            MoveWindow(g_update_metric,kUpdatedX,kMetricY-lift,kMetricW,kMetricH,FALSE);
            MoveWindow(g_list,28,383-lift,1200,360+lift,FALSE);
            switch_view(View::board);
            return 0;
        }
#ifdef IMBALANCE_LIVE_ENTRY
        if (LOWORD(wparam) == kStopRun) {
            auto_live_panel::request_stop(g_auto_live);
            return 0;
        }
        if (LOWORD(wparam) == kLanguage && HIWORD(wparam) == CBN_SELCHANGE) {
            change_language();
            return 0;
        }
        if (LOWORD(wparam)==kCatalog && HIWORD(wparam)==BN_CLICKED) {
            std::wstring path;
            std::string error;
            if (!exe_relative_path(L"ImbalanceCatalog.exe",path,error) ||
                !catalog_launcher::launch(path,panel_language::simplified_chinese))
                set_status("Cannot open preset catalog. Check the matching offline viewer.");
            return 0;
        }
        if (g_auto_live.worker.joinable() && (LOWORD(wparam) == kStrategies || LOWORD(wparam) == kAddStrategy ||
            LOWORD(wparam) == kSaveSettings)) return 0;
        if (g_auto_live.worker.joinable() && (LOWORD(wparam) == kConnect ||
            LOWORD(wparam) == kListenUdp || LOWORD(wparam) == kStop)) {
            set_status("Live strategy controls the feed. Use Stop new orders.");
            return 0;
        }
        if (LOWORD(wparam) == kAutoLive && HIWORD(wparam) == BN_CLICKED) {
            open_auto_live();
            return 0;
        }
#endif
        if (LOWORD(wparam) == kStrategies && HIWORD(wparam) == CBN_SELCHANGE) {
            const LRESULT selection = SendDlgItemMessageA(g_filters, kStrategies, CB_GETCURSEL, 0, 0);
            if (selection < 0 || static_cast<size_t>(selection) >= g_strategies.size()) return 0;
            if (static_cast<size_t>(selection) != g_strategy) {
                if (!confirm_strategy_switch()) {
                    SendDlgItemMessageA(g_filters, kStrategies, CB_SETCURSEL, g_strategy, 0);
                } else {
                    activate_strategy(static_cast<size_t>(selection));
                    filter_note();
                    set_status("Preset changed.");
                }
            }
            return 0;
        }
        if (HIWORD(wparam) != BN_CLICKED) break;
#ifndef IMBALANCE_LIVE_ENTRY
        if (LOWORD(wparam) == kPaperView) {
            switch_view(View::execution);
            SetFocus(GetDlgItem(g_page, kPaperOpen));
        } else if (LOWORD(wparam) == kPaperOpen || LOWORD(wparam) == kPaperClose || LOWORD(wparam) == kPaperUnknown) {
            run_paper(LOWORD(wparam) == kPaperClose, LOWORD(wparam) == kPaperUnknown);
        } else if (LOWORD(wparam) == kPaperReview) {
            review_paper();
        } else if (LOWORD(wparam) == kPaperResolve) {
            resolve_paper();
        } else if (LOWORD(wparam) == kDemo) {
            load_demo();
        } else if (LOWORD(wparam) == kOpenFeed) {
            load_offline_file();
        } else
#endif
        if (LOWORD(wparam) == kApply) {
            std::string error;
            if (!apply_current_filter(error)) {
                filter_note(error);
                set_status("ERROR: " + error + (error == kMissingMarket ? " Previous filters retained." : "; previous filters retained."));
            } else {
                close_filters(false);
                refresh(true);
                set_status(market::includes_market(g_filter.market,"AMEX")
                    ? "Filters applied. Reconnect to request AMEX data. Data availability is not guaranteed." : kAppliedFilter);
            }
#ifdef IMBALANCE_LIVE_ENTRY
        } else if (LOWORD(wparam) == kEditSymbols) {
            const bool editor_open=IsWindowVisible(g_filters)!=FALSE;
            if (editor_open) EnableWindow(g_filters,FALSE);
            if (auto_live_panel::edit_symbol_filter(g_auto_live, g_symbol_filter_draft))
                show_symbol_filter(g_symbol_filter_draft);
            if (editor_open && IsWindow(g_filters)) {
                EnableWindow(g_filters,TRUE);
                SetActiveWindow(g_filters);
                SetFocus(GetDlgItem(g_filters,kEditSymbols));
            }
#endif
        } else if (LOWORD(wparam) == kSaveSettings) {
            std::string error;
            if (save_settings(error)) {
                close_filters(false);
                refresh(true);
                set_status(kSavedSettings);
            } else {
                filter_note(error);
                set_status("ERROR: settings not saved: " + error + (error == kMissingMarket ? "" : ". Current filter may have been applied."));
            }
        } else if (LOWORD(wparam) == kAddStrategy) {
            if (g_strategies.size() >= 64) {
                filter_note("ERROR: maximum of 64 presets reached.");
                set_status("ERROR: maximum of 64 presets reached.");
            } else if (confirm_strategy_switch()) {
                g_strategies.emplace_back();
                const std::string name = "Preset " + std::to_string(g_strategies.size());
                const LRESULT added = panel_language::add_choice(GetDlgItem(g_filters, kStrategies),
                    panel_language::widen(name));
                if (added == CB_ERR || added == CB_ERRSPACE) {
                    g_strategies.pop_back();
                    set_status("ERROR: cannot add preset.");
                } else {
                    const size_t index = g_strategies.size() - 1;
                    SendDlgItemMessageA(g_filters, kStrategies, CB_SETCURSEL, index, 0);
                    activate_strategy(index);
                    filter_note();
                    set_status("New preset selected.");
                }
            }
        } else if (LOWORD(wparam) == kStop) {
            stop_feed();
            set_status(g_source == "UDP LISTEN"
                ? "UDP listener stopped. PProAPI settings were not changed. Rows may be stale."
#ifndef IMBALANCE_LIVE_ENTRY
                : g_source == "OFFLINE FILE"
                    ? "Offline file remains loaded. Historical preview only."
#endif
                : "Feed stopped locally; PProAPI output is not restored. Rows may be stale.");
        } else if (LOWORD(wparam) == kListenUdp) {
            if (g_running.load()) {
                set_status("A feed is already running. Stop it first.");
                return 0;
            }
            unsigned short udp_port = 0;
            if (!port_value(text_of(kUdpPort), udp_port)) {
                set_status("ERROR: UDP port must be between 1024 and 65535.");
                return 0;
            }
            stop_feed();
            clear_rows();
            g_source = "UDP LISTEN";
            g_running.store(true);
            g_worker = std::thread(feed_worker, window, g_generation.load(),
                                   static_cast<unsigned short>(0), udp_port, BoardMode::listen);
            set_status("Listening on loopback UDP only. No API request sent.");
        } else if (LOWORD(wparam) == kConnect) {
            if (g_running.load()) {
                set_status("A feed is already running. Stop it first.");
                return 0;
            }
            unsigned short api_port = 0, udp_port = 0;
            if (!port_value(text_of(kUdpPort), udp_port)) {
                set_status("ERROR: UDP port must be between 1024 and 65535.");
                return 0;
            }
#ifdef IMBALANCE_LIVE_ENTRY
            const auto local = local_ppro::discover();
            if (local.status != local_ppro::Status::found) {
                set_status(local_ppro::describe(local));
                return 0;
            }
            api_port = local.endpoint.port;
            const BoardSubscription selected{local.endpoint,live_session::process_start(local.endpoint.pid)};
            if (!selected.started) {
                set_status("Local PProAPI changed during confirmation. No subscription was sent.");
                return 0;
            }
#else
            if (!port_value(text_of(kApiPort), api_port)) {
                set_status("ERROR: API port must be between 1024 and 65535.");
                return 0;
            }
#endif
            if (!confirm_board_port(udp_port, [&](const std::string& owner, unsigned short busy, unsigned short proposed) {
                const std::wstring prompt = panel_language::translate("UDP port in use: ") +
                    std::to_wstring(busy) + panel_language::widen(owner) + L"\n\n" +
                    panel_language::translate("Use this port for market data instead: ") +
                    std::to_wstring(proposed) + L"?\n" +
                    panel_language::translate("Changing the shared output can interrupt other receivers. Cancel if another strategy is running.");
                return MessageBoxW(window,prompt.c_str(),panel_language::translate("Connect market data").c_str(),
                    MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2)==IDOK;
            })) return 0;
            const auto mode=board_mode(g_filter.market);
            const auto requested=panel_language::widen(requested_markets(mode));
            if (!connect_dialog::confirm(window,api_port,udp_port,panel_language::simplified_chinese,requested.c_str()))
                return 0;
#ifdef IMBALANCE_LIVE_ENTRY
            const auto current = local_ppro::discover();
            if (!selected.matches(current,live_session::process_start(selected.endpoint.pid))) {
                set_status("Local PProAPI changed during confirmation. No subscription was sent.");
                return 0;
            }
#endif
            stop_feed();
            clear_rows();
            SetDlgItemTextA(g_page,kUdpPort,std::to_string(udp_port).c_str());
#ifdef IMBALANCE_LIVE_ENTRY
            board_event([&](auto& log) {
                return log.write("board_connect", {{"udp_port",std::to_string(udp_port)},
                    {"requested_markets",requested_markets(mode)},
                    {"api_pid",std::to_string(selected.endpoint.pid)},{"api_started",std::to_string(selected.started)}});
            });
            g_subscription=selected;
#endif
            g_source = "PProAPI";
            g_running.store(true);
            g_worker = std::thread(feed_worker, window, g_generation.load(), api_port, udp_port, mode);
            set_status("Connecting to PProAPI market data.");
#ifndef IMBALANCE_LIVE_ENTRY
        } else if (LOWORD(wparam) == kSimOpen || LOWORD(wparam) == kSimClose) {
            if (g_source != "DEMO") {
                set_status("ERROR: simulation works only with Demo data, not a PProAPI feed.");
                return 0;
            }
            simulation::Settings settings;
            simulation::RunReport report;
            std::string error;
            if (!read_order_settings(settings, error) ||
                !g_simulation.run(snapshot_rows(), g_filter,
                                  LOWORD(wparam) == kSimOpen ? simulation::Session::opening :
                                                              simulation::Session::closing,
                                  settings, g_strategy, report, error)) {
                set_status("ERROR: simulation: " + error);
            } else {
                refresh_simulation();
                set_status("SIM ONLY: accepted=" + std::to_string(report.accepted) +
                           " rejected=" + std::to_string(report.rejected) +
                           " already attempted=" + std::to_string(report.already_attempted) +
                           " invalid price/side=" + std::to_string(report.invalid_quote) +
                           (report.cap_reached ? " cap reached" : "") + ". No order sent.");
            }
        } else if (LOWORD(wparam) == kSimFlatOpen || LOWORD(wparam) == kSimFlatClose) {
            g_simulation.flatten(LOWORD(wparam) == kSimFlatOpen ? simulation::Session::opening :
                                                                   simulation::Session::closing);
            refresh_simulation();
            set_status("SIMULATION ONLY: no flatten request was sent.");
        } else if (LOWORD(wparam) == kSimReset) {
            if (panel_language::confirm(window, "Reset all simulation records? No live orders are affected.",
                            "Reset simulation", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK) {
                g_simulation.reset();
                refresh_simulation();
                set_status("Simulation reset. No live orders were affected.");
            }
#endif
        }
        return 0;
#ifdef IMBALANCE_LIVE_ENTRY
    case kClockReport:
        if (g_auto_live.clock_syncing) return 0;
        g_clock.preflight({static_cast<clock_panel::State>(wparam),static_cast<long long>(lparam)});
        update_clock_panel();
        return 0;
#endif
    case WM_TIMER:
#ifdef IMBALANCE_LIVE_ENTRY
        if (wparam == kRefreshTimer) {
            update_live_title();
            update_clock_panel();
        }
        if (g_auto_live.closing) {
            if (wparam == kBoardCloseTimer && g_worker.joinable() &&
                WaitForSingleObject(g_worker.native_handle(), 0) == WAIT_OBJECT_0) {
                KillTimer(window, kBoardCloseTimer);
                SendMessageW(window, WM_CLOSE, 0, 0);
            }
            return 0;
        }
#endif
        // Keep periodic presentation work out of the native scrollbar's drag loop.
        if (g_in_scrollbar_loop || g_thumb_position) return 0;
#ifdef IMBALANCE_LIVE_ENTRY
        if (wparam == kLocalPproTimer) { refresh_local_ppro(); return 0; }
#endif
        #ifdef IMBALANCE_LIVE_ENTRY
        // Keep the diagnostic heartbeat alive even while the market board is minimized.
        if (wparam==kRefreshTimer && IsIconic(window) && board_log && GetTickCount64()>=next_board_sample) {
            refresh();
            return 0;
        }
#endif
        if(wparam==kRefreshTimer && !IsIconic(window)) {
            if(g_feedback_until && GetTickCount64()>=g_feedback_until) refresh_feedback(nullptr,false);
            refresh();
        }
        return 0;
    case kStatusMessage: {
        auto* text = reinterpret_cast<std::string*>(lparam);
        if (wparam == g_generation.load()) set_status(*text);
        delete text;
        return 0;
    }
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lparam);
        if (header->hwndFrom == g_list && header->code == NM_DBLCLK) {
            const auto i = static_cast<size_t>(reinterpret_cast<NMITEMACTIVATE*>(lparam)->iItem);
            if (i < g_visible.size()) focus_window::open(g_visible[i].symbol);
            return 0;
        }
        if (header->hwndFrom == g_list && header->code == LVN_COLUMNCLICK) {
            const int column = reinterpret_cast<NMLISTVIEW*>(lparam)->iSubItem;
            if (column >= 0 && column < static_cast<int>(std::size(kHeadings))) {
                g_board_sort.click(column);
                update_headings();
                refresh(true);
            }
            return 0;
        }
        if(header->idFrom==kList && (header->code==LVN_ITEMCHANGED || header->code==LVN_ODSTATECHANGED)) {
            invalidate_detail();
            // The first row carries a subtle marker only while no row is selected.
            if(!g_visible.empty()) ListView_RedrawItems(g_list,0,0);
#ifdef IMBALANCE_LIVE_ENTRY
            refresh_exit_reference();
#endif
        }
        if (header->idFrom == kList && header->code == NM_CUSTOMDRAW) {
            auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(lparam);
            if (draw->nmcd.dwDrawStage == CDDS_PREPAINT)
                return g_visible.empty() ? CDRF_NOTIFYPOSTPAINT : CDRF_NOTIFYITEMDRAW;
            if (draw->nmcd.dwDrawStage == CDDS_POSTPAINT && g_visible.empty()) {
                paint_empty_results(draw->nmcd.hdc);
                return CDRF_DODEFAULT;
            }
            if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                const auto index=static_cast<size_t>(draw->nmcd.dwItemSpec);
                if(index<g_visible.size() && draw_market_row(*draw,index)) {
                    return CDRF_SKIPDEFAULT;
                }
                return CDRF_DODEFAULT;
            }
        }
        if (header->idFrom == kList && header->code == LVN_GETDISPINFOW) {
            auto* info = reinterpret_cast<NMLVDISPINFOW*>(lparam);
            const auto index = static_cast<size_t>(info->item.iItem);
            if ((info->item.mask & LVIF_TEXT) && index < g_visible.size()) {
                const int column = info->item.iSubItem;
                const auto text = column >= 7 ? health_cell(index, column) : cell(g_visible[index], column);
                const auto value = column >= 6 ? panel_language::translate(text) : panel_language::widen(text);
                wcsncpy_s(info->item.pszText, info->item.cchTextMax, value.c_str(), _TRUNCATE);
            }
            return 0;
        }
        if (header->idFrom == kList && header->code == LVN_GETDISPINFOA) {
            auto* info = reinterpret_cast<NMLVDISPINFOA*>(lparam);
            const int index = info->item.iItem;
            if ((info->item.mask & LVIF_TEXT) && index >= 0 &&
                static_cast<size_t>(index) < g_visible.size()) {
                const std::string value = info->item.iSubItem >= 7 ?
                    health_cell(static_cast<size_t>(index), info->item.iSubItem) :
                    cell(g_visible[index], info->item.iSubItem);
                strncpy_s(info->item.pszText, info->item.cchTextMax, value.c_str(), _TRUNCATE);
            }
            return 0;
        }
        break;
    }
    case WM_CLOSE:
#ifdef IMBALANCE_LIVE_ENTRY
        {
            const bool wait = auto_live_panel::defer_parent_close(g_auto_live);
            if (g_auto_live.closing) update_live_title();
            if (g_auto_live.closing) g_clock.cancel=true;
            if (g_auto_live.closing && g_auto_live.clock_syncing) return 0;
            if (wait) return 0;
        }
        // A standalone board may still be in HTTP setup or recv. Signal it
        // only after the live pane releases the feed; keep pumping until done.
        if (g_worker.joinable()) {
            g_running.store(false);
            if (WaitForSingleObject(g_worker.native_handle(), 0) == WAIT_TIMEOUT &&
                SetTimer(window, kBoardCloseTimer, 50, nullptr)) return 0;
        }
#endif
        stop_feed();
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        if (focus_window::host) DestroyWindow(focus_window::host);
        g_art.reset();
        g_drag_image.reset();
        KillTimer(window, kRefreshTimer);
#ifdef IMBALANCE_LIVE_ENTRY
        KillTimer(window, kLocalPproTimer);
        KillTimer(window, kBoardCloseTimer);
        g_clock.shutdown();
#endif
        if (g_ui_font) DeleteObject(g_ui_font);
        if (g_section_font) DeleteObject(g_section_font);
        if (g_title_font) DeleteObject(g_title_font);
        if (g_metric_font) DeleteObject(g_metric_font);
        if (g_quote_font) DeleteObject(g_quote_font);
        if (g_table_font) DeleteObject(g_table_font);
        if (g_label_font) DeleteObject(g_label_font);
        if (g_small_font) DeleteObject(g_small_font);
        if (g_value_font) DeleteObject(g_value_font);
        if (g_white_brush) DeleteObject(g_white_brush);
        if (g_metric_brush) DeleteObject(g_metric_brush);
        if (g_header_brush) DeleteObject(g_header_brush);
        if (g_well_brush) DeleteObject(g_well_brush);
        g_backdrop.reset();
        if (g_row_spacing) ImageList_Destroy(g_row_spacing);
        g_views.clear();
        g_field_labels.clear();
        g_section_labels.clear();
        g_hint_labels.clear();
        if (g_gdiplus) Gdiplus::GdiplusShutdown(g_gdiplus);
        g_gdiplus = 0;
        PostQuitMessage(0);
        return 0;
    }
    return IsWindowUnicode(window) ? DefWindowProcW(window, message, wparam, lparam) :
        DefWindowProcA(window, message, wparam, lparam);
}

} // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR command, int show) {
    INITCOMMONCONTROLSEX init{sizeof(init), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&init)) {
        MessageBoxA(nullptr, "Cannot initialize Windows controls.", "Imbalance Preview", MB_ICONERROR);
        return 1;
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
#ifdef IMBALANCE_LIVE_ENTRY
    const auto app_icon = [instance](int width, int height) {
        return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
            GetSystemMetrics(width), GetSystemMetrics(height), LR_SHARED));
    };
    wc.hIcon = app_icon(SM_CXICON, SM_CYICON);
#endif
    wc.lpszClassName = L"ImbalancePreviewWindow";
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = CreateSolidBrush(kCanvas);
    if (!RegisterClassW(&wc)) {
        MessageBoxA(nullptr, "Cannot register preview window.", "Imbalance Preview", MB_ICONERROR);
        return 1;
    }
    int window_height = 980;
    RECT work{};
    if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0)) {
        const int available = work.bottom - work.top - 20;
        if (available >= 520 && available < window_height) window_height = available;
    }
#ifdef IMBALANCE_LIVE_ENTRY
    constexpr const wchar_t* title = L"Imbalance Auto Order Next v2.13.4-dev R64";
    start_board_log();
#else
    (void)command;
    constexpr const wchar_t* title = L"Imbalance Auto Order - Preview";
#endif
    HWND window = CreateWindowExW(0, wc.lpszClassName, title,
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX |
                                 WS_THICKFRAME | WS_VSCROLL | WS_CLIPCHILDREN,
                                 CW_USEDEFAULT, CW_USEDEFAULT, 1280, window_height,
                                 nullptr, nullptr, instance, nullptr);
    if (!window) {
        MessageBoxA(nullptr, "Cannot create preview window.", "Imbalance Preview", MB_ICONERROR);
        return 1;
    }
#ifdef IMBALANCE_LIVE_ENTRY
    if (auto small_icon = app_icon(SM_CXSMICON, SM_CYSMICON))
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small_icon));
#endif
    ShowWindow(window, show);
#ifdef IMBALANCE_LIVE_ENTRY
    if (command && std::strcmp(command, "--auto-live") == 0) open_auto_live();
#endif
    UpdateWindow(window);
    MSG message{};
    BOOL status = 0;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (focus_window::process(message)) continue;
        if (g_filters && (message.hwnd==g_filters || IsChild(g_filters,message.hwnd))) {
            if (IsDialogMessageW(g_filters,&message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
            continue;
        }
        if(board_shortcut(message)) continue;
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        } else if (message.message == WM_KEYDOWN) reveal_keyboard_focus();
    }
#ifdef IMBALANCE_LIVE_ENTRY
    board_event([&](auto& log) {
        return log.write("board_ended", {{"reason",status < 0 ? "message_error" : "quit"}});
    });
    board_log.reset();
#endif
    return status < 0 ? 1 : static_cast<int>(message.wParam);
}
