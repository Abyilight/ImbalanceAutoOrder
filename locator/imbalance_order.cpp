// imbalance_order.cpp 閳?C++ 韫囶偊鈧喍绗呴崰顔肩穿閹?+ PPro8 妫般劍鐗搁悾宀勬桨(Win32 閼奉亞韬悰銊︾壐)
//
// 閻旇精鐭惧?閺堚偓韫囶偄顦婚柈銊ㄧ熅瀵?娑撳秴褰堥悾宀勬桨瑜伴亶鐔?:
//   UDP 鐞涘本鍎?娴滃娆㈤崰姘跺晪) -> 鐟欏摜娅︾憰蹇撳 -> 閻掞繝甯?MPSC 娴ｅ洤鍨?
//   -> keep-alive 閹镐椒绠?HTTP + /SetJSonOn JSON (~0.5-2ms 閺堫剚顭?
//
// 閻ｅ矂娼? 鐎瑰苯鍙忔禒璺ㄥ弾 PPro8 ImbalanceLocator
//   - 濡瑩顢?"<prefix> Imbalance Locator (N)" + 閽樺秷澹婇崷鎾宠埌閸︽牜銇?
//   - 娑擃厾浼嗗Ο娆撶墵(#A0A0A0)姒涙垵鐡х純顔昏厬閵嗕胶娅ч懝鑼剁。閺傛瑥鍨妴渚€绮﹂懝鑼獥缂嶅弶鐗哥欢?濮?閻?
//   - 濞嗗嫪缍?Sym Side Size AucPx CntPx PV Src; 缁屽搫鍏愭い顖溿仛 '-'閵嗕甫 閺嶇厧绱?
//   - 閻掞繝浼曢崰顔煎灙; 濡瑩鐗犳鐐存惓閹烘帒绨? 閸欐娊宓夐柆绋挎焾(闁孩鐑?閼奉亣鈻?娑撳鏌?閸栴垰鍤?閺傛媽顩荤粣?
//
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <uiautomation.h>
#include <oleauto.h>
#include <oleacc.h>
#include <windows.graphics.imaging.h>
#include <windows.media.ocr.h>
#include <windows.storage.streams.h>
#include <windows.globalization.h>
#include <roapi.h>
#include <ntstatus.h>
#include <wrl.h>
#include <bcrypt.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <ctime>
#include <fstream>
#include <iterator>
#include <io.h>
#include <memory>
#include <mutex>
#include <type_traits>
#include <set>
#include <share.h>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "input_validation.h"
#include "strategy_pair.h"
#include "entry_strategy_config.h"
#include "locator_order_types.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "oleacc.lib")
#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "psapi.lib")

#ifndef SIO_LOOPBACK_FAST_PATH
#define SIO_LOOPBACK_FAST_PATH 0x9800000C
#endif
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

// ---------------- 閸忋劌鐪懛顓炵暰 ----------------
struct Config {
    int udp_port = 9100;
    std::string gateway_host = "127.0.0.1";
    int gateway_port = 8080;
    std::string route = "NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen";
    std::string short_route;       // Sell->Short route (auto-selected for sell-side data)
    std::string side = "";      // empty = both sides (follow mode orders B and S rows)
    long long min_size = 0;      // real-time min imbalance size filter (0 = off; also UDP gate)
    double price_min = 0.0;
    double price_max = 1e9;
    std::string window = "";
    int shares = 100;
    const entry::Strategy* strategy = nullptr;
    bool json_mode = true;
    bool track = false;
    bool headless = false;   // 瀵板苯褰撮悞陇顩荤粣妤伳佸?缁嬪绨懛顏勫珚娑撳鏌?
    bool follow_window = false;
    bool wl_clipboard = false;   // Locator filter -> Ctrl+A/Ctrl+C clipboard -> whitelist -> RT orders
    std::string wl_source = "auto";  // Locator-filter list source: auto | memory | clipboard
    int locator_mem_ms = 2;          // memory source poll interval inside the order window (ms)
    int follow_instance = 0;      // only follow original window instance N (0 = all)
    int follow_pid = 0;           // only follow the original tool process with this pid
    std::string follow_created;    // creation FILETIME passed down by the paired settings window
    bool feed_direct = false;     // --feed-direct: subscribe IMBALANCE feed from the gateway,
                                  // local top-N selection; no Locator, no Ctrl+E export
    int top_n = 20;               // --top-n N: only the N largest qualifying imbalances per tick (0 = all)
    bool dump_snap = false;       // debug: print SNAP keys once
    bool flatten = false;         // auto-flatten auction fills when a window ends
    std::string flatten_times;    // explicit auction end times "HH:MM:SS;HH:MM:SS" (local)
    std::string watch_csv;        // CSV export watch mode (Ctrl+E export file)
    std::string cushion_mode = "pct";  // legacy: pct / abs
    double cushion_value = 0.0;        // legacy single value
    double cushion_pct = 0.0;          // percent cushion (e.g. 2 = 2%)
    double cushion_abs = 0.0;          // fixed price cushion (e.g. 0.05)
    std::string auto_export_csv;  // auto-trigger Ctrl+E export into this path
    int export_interval = 30;     // seconds between auto exports
    int poll_us = 500;           // realtime snapshot poll interval (microseconds)
    int submit_threads = 4;      // concurrent submit connections (1 in-flight order each)
    int api_region = 1;          // PProApi region for PAPIORDER/OSTAT (1=NCSA)
    int papiorder_port = -1;     // -1 = mode default, 0 = off, positive = explicit UDP port
    bool whitelist_uia = true;   // refresh whitelist from the Locator table via UIA
    int whitelist_uia_ms = 100;  // UIA whitelist poll interval
    int uia_export_interval = 300;  // validation export while UIA is live (0 = never)
    std::string engine_id = "default";  // per-pair id for mutex/stop file
    std::string title_prefix = "JTO";
};

static Config g_cfg;
// Installed before starting any workers, held until process exit. The
// flatten watcher may outlive the Locator, but no new entries may use it.
static strategy_pair::Handle g_bound_locator;
static bool bound_locator_alive() {
    return !g_bound_locator || WaitForSingleObject(g_bound_locator.get(), 0) == WAIT_TIMEOUT;
}
static std::mutex g_wl_mtx;
static std::unordered_set<std::string> g_whitelist;   // symbols from last export (filter result)
static std::atomic<bool> g_whitelist_ready{false};
static std::atomic<unsigned> g_wl_ver{0};   // bumped on every whitelist swap
static std::atomic<unsigned> g_wl_clip_ver{0}; // latest version confirmed by a successful Locator copy
static std::atomic<long long> g_wl_clip_started_us{0};
static constexpr long long kClipboardCopyMaxAgeUs = 2000000;
// The memory source refreshes every few ms, so its authorization may be much younger.
static constexpr long long kLocatorMemoryMaxAgeUs = 1000000;
static std::atomic<long long> g_wl_auth_max_age_us{kClipboardCopyMaxAgeUs};
static std::atomic<bool> g_wl_uia_stale{true};   // true until the first successful UIA read
static std::atomic<long long> g_wl_uia_last_us{0};
static std::atomic<int> g_csv_last_rows{0};     // data rows in the most recent export

// A missing memory row cannot authorize a new order. Only cancellation waits
// for the absence to persist across two verified reads at least 30 ms apart.
static constexpr long long kRemovalConfirmUs = 30000;
struct LocatorRemovalConfirmation {
    std::unordered_map<std::string, std::pair<long long, int>> pending;

    void update(const std::vector<std::string>& removed,
                const std::unordered_set<std::string>& current, long long read_us) {
        for (const auto& symbol : removed) pending.try_emplace(symbol, read_us, 0);
        for (auto it = pending.begin(); it != pending.end();) {
            auto& [first_read, reads] = it->second;
            if (current.count(it->first) || (++reads >= 2 && read_us - first_read >= kRemovalConfirmUs))
                it = pending.erase(it);
            else
                ++it;
        }
    }
};
static LocatorRemovalConfirmation g_wl_cancel_removals;  // guarded by g_wl_mtx

static bool locator_excludes_for_cancel(const std::string& symbol) {
    return !g_whitelist.count(symbol) && !g_wl_cancel_removals.pending.count(symbol);
}

// ================= IMBAL_CIRC(実時更新環形緩衝)完整解碼 =================
// 記錄固定 135 字節, 全緩衝 ~13805 條:
//   +0x00  int32  記錄大小(135)
//   +0x04  int32  序號
//   +0x08  int32  ?
//   +0x0C  int32  ?
//   +0x10  int32  1
//   +0x14  u32    0x82 標志(與 SNAP 相同)
//   +0x19  char   Side ('B'/'S'/'N')
//   +0x20  int64  AucPx   ×1e8
//   +0x28  int64  CntPx   ×1e8
//   +0x30  int64  第三價  ×1e8
//   +0x38  char[] 符號 (如 "FLGB.AM")
//   +0x48  char[] 交易所 ("ARCA"/"NYSE"/...)
//   +0x78  int64  Size(失衡股數)
//   +0x88 is outside a 135-byte record. Do not treat the next record as PV.
struct CircInfo {
    long long size = 0;
};

static std::mutex g_log_mtx;
static FILE* g_log_f = nullptr;

// 日志放在 exe 同目录的 logs 子文件夹(可移植); 每个实例独立文件, 多开时互不抢锁
static std::string log_path(const char* prefix = "order_engine_") {
    char dir[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    char* slash = strrchr(dir, '\\');
    if (slash) *(slash + 1) = 0;
    std::string logs = std::string(dir) + "logs";
    CreateDirectoryA(logs.c_str(), nullptr);   // 不存在则创建; 已存在则静默忽略
    std::string id = g_cfg.engine_id.empty() ? "default" : g_cfg.engine_id;
    return logs + "\\" + prefix + id + ".log";
}

// flush=false is used by the realtime scan thread during an auction burst: lines
// are formatted into the CRT buffer, and one flush happens after the whole batch
// instead of one fopen/fflush per symbol.
static void dlog_v(bool flush, const char* fmt, va_list ap) {
    char msg[512];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[600];
    sprintf_s(buf, "%02d:%02d:%02d.%03d %s", st.wHour, st.wMinute, st.wSecond,
              st.wMilliseconds, msg);
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");
    if (!g_cfg.headless) return;
    std::lock_guard<std::mutex> lk(g_log_mtx);
    if (!g_log_f) {
        g_log_f = _fsopen(log_path().c_str(), "a", _SH_DENYWR);
        if (!g_log_f) return;   // _SH_DENYWR keeps the log readable while the engine runs
    }
    fprintf(g_log_f, "%s\n", buf);
    if (flush) fflush(g_log_f);   // CRT buffer -> OS cache, so a killed engine keeps its log
}

static void dlog(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    dlog_v(true, fmt, ap);
    va_end(ap);
}

static void dlog_defer(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    dlog_v(false, fmt, ap);
    va_end(ap);
}

static void dlog_flush() {
    if (!g_cfg.headless) return;
    std::lock_guard<std::mutex> lk(g_log_mtx);
    if (g_log_f) fflush(g_log_f);
}

static size_t write_trace_text(FILE* file, const std::string& text) {
    static constexpr size_t max_bytes = 4096;
    static constexpr char hex[] = "0123456789ABCDEF";
    const size_t logged = (std::min)(max_bytes, text.size());
    std::string escaped;
    escaped.reserve(logged);
    for (size_t i = 0; i < logged; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c >= 0x7f || c == '"' || c == '\\') {
            escaped += "\\x";
            escaped += hex[c >> 4];
            escaped += hex[c & 15];
        } else {
            escaped += static_cast<char>(c);
        }
    }
    std::fprintf(file, "\"%s\"", escaped.c_str());
    return logged;
}

// ---------------- 鐟峰牊妾?----------------
static long long qpc_ticks_to_us(long long ticks, long long frequency) {
    return (ticks / frequency) * 1000000LL +
           (ticks % frequency) * 1000000LL / frequency;
}

static long long now_us() {
    static const long long freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return qpc_ticks_to_us(c.QuadPart, freq);
}

static bool clipboard_read_is_recent(long long started_us, long long current_us) {
    return started_us > 0 && current_us >= started_us &&
           current_us - started_us < g_wl_auth_max_age_us.load(std::memory_order_relaxed);
}

// Used at dispatch with g_wl_mtx held; this bounds authorization age, not feed latency.
static bool clipboard_whitelist_is_current() {
    return bound_locator_alive() && g_whitelist_ready.load(std::memory_order_acquire) &&
           g_wl_ver.load(std::memory_order_acquire) ==
               g_wl_clip_ver.load(std::memory_order_acquire) &&
           clipboard_read_is_recent(g_wl_clip_started_us.load(std::memory_order_acquire), now_us());
}

// ---------------- 鐞涘本鍎忕亸浣稿瘶鐟欙絾鐎?----------------
struct Quote {
    std::string symbol;
    std::string side;      // B/S/N
    long long size = 0;
    double auc_px = 0.0;
    double cont_px = 0.0;
    std::string source;
    std::string market_time;
    double pair_volume = 0;
    double px_var = 0.0;
    long long recv_us = 0;
};

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static bool parse_packet(const std::string& text, std::vector<Quote>& out) {
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find_first_of("\n;", pos);
        std::string rec = trim(text.substr(pos, end == std::string::npos
                                            ? std::string::npos : end - pos));
        pos = (end == std::string::npos) ? text.size() : end + 1;
        if (rec.empty()) continue;
        Quote q;
        size_t fpos = 0;
        while (fpos < rec.size()) {
            size_t fend = rec.find(',', fpos);
            std::string field = trim(rec.substr(fpos, fend == std::string::npos
                                                 ? std::string::npos : fend - fpos));
            fpos = (fend == std::string::npos) ? rec.size() : fend + 1;
            size_t eq = field.find('=');
            if (eq == std::string::npos) continue;
            std::string key = field.substr(0, eq);
            std::string val = trim(field.substr(eq + 1));
            if (key == "Symbol" || key == "Sym") q.symbol = val;
            else if (key == "Side") q.side = val;
            else if (key == "Volume" || key == "Size") q.size = _atoi64(val.c_str());
            else if (key == "AucPx" || key == "AuctionPrice") q.auc_px = atof(val.c_str());
            else if (key == "ContPx" || key == "ContinuousPrice") q.cont_px = atof(val.c_str());
            else if (key == "Source" || key == "Src") q.source = val;
            else if (key == "MarketTime") q.market_time = val;
            else if (key == "PairVolume" || key == "PV") q.pair_volume = atof(val.c_str());
            else if (key == "PxVar") q.px_var = atof(val.c_str());
        }
        if (!q.symbol.empty()) {
            q.recv_us = now_us();
            out.push_back(q);
        }
    }
    return true;
}

// ---------------- 閻掞繝甯?MPSC 娴ｅ洤鍨?----------------
struct OrderRequest {
    std::string symbol;
    std::string side;
    std::string fired_day;
    double price = 0.0;
    long long size = 0;
    long long t0_us = 0;
    time_t window_deadline = 0;  // end of the active window when this order entered the queue
};

static time_t order_window_deadline(time_t now, const std::string& windows);
static bool in_window(const std::string& now_hms, const std::string& window);
static std::string now_hms(time_t now = time(nullptr));

// 价格缓冲: Percent 和 Fixed 可同时配置, 由 either/both 决定组合方式
//   either: 满足任一缓冲即可发单 -> 用较小的缓冲(更容易达成的条件)
//   both  : 两个缓冲需同时满足   -> 用较大的缓冲(更狠的价格, 一次性满足两者)
//   买价向上取整到分, 卖价向下取整到分
static double apply_cushion(double base, bool buy) {
    if (base <= 0) return base;
    double pct = g_cfg.cushion_pct;
    double absv = g_cfg.cushion_abs;
    // 兼容旧参数 --cushion-mode/--cushion-value
    if (pct <= 0 && g_cfg.cushion_mode == "pct" && g_cfg.cushion_value > 0)
        pct = g_cfg.cushion_value;
    if (absv <= 0 && g_cfg.cushion_mode == "abs" && g_cfg.cushion_value > 0)
        absv = g_cfg.cushion_value;
    if (pct <= 0 && absv <= 0) return base;
    double pp = pct > 0 ? (buy ? base * (1.0 + pct / 100.0) : base * (1.0 - pct / 100.0)) : 0.0;
    double ap = absv > 0 ? (buy ? base + absv : base - absv) : 0.0;
    double p;
    if (pp > 0 && ap > 0) {
        // 两个缓冲都启用 -> 两个条件须同时满足: 取更严的缓冲(买更高/卖更低)
        if (buy)
            p = (std::max)(pp, ap);
        else
            p = (std::min)(pp, ap);
    } else {
        p = pp > 0 ? pp : ap;
    }
    p = buy ? ceil(p * 100.0 - 1e-9) / 100.0 : floor(p * 100.0 + 1e-9) / 100.0;
    if (p <= 0) {
        // Strategy polls price every candidate, even on a wait. Don't flush
        // thousands of identical diagnostics per second on the RT thread.
        static thread_local long long next_clamp_log = 0;
        const auto now = now_us();
        if (!g_cfg.strategy || now >= next_clamp_log) {
            dlog("cushion: clamped to 0.01 (base=%.3f, pct=%.2f abs=%.3f)%s",
                 base, pct, absv, g_cfg.strategy ? " (strategy log limited to once per 5s)" : "");
            if (g_cfg.strategy) next_clamp_log = now + 5000000;
        }
        p = 0.01;
    }
    return p;
}


static std::atomic<bool> g_persistence_failed{false};
static std::atomic<bool> g_review_notification{false};
static std::atomic<bool> g_review_guard{false};
static std::mutex g_fired_file_mtx;
static std::string today_str();
static bool fired_append(const std::string& sym, std::string& day,
                         const std::string& reserved_day = {});
enum class SharedClaim { reserved, duplicate, error };
static SharedClaim reserve_shared_fired(const std::string& symbol, std::string& day);

static bool reconciliation_enabled(const Config& cfg) {
    return cfg.flatten || cfg.wl_clipboard ||
           g_review_guard.load(std::memory_order_acquire);
}

static void request_review_notification() {
    g_review_notification.store(true, std::memory_order_release);
}

struct FlattenLifecycle {
    // Lock order: lifecycle, fired file, then whitelist.
    std::mutex mtx;
    bool active = false;
    bool source_ready = false;
    bool reconciliation_required = false;
    unsigned long long revision = 0;
    size_t pending = 0;
    std::unordered_set<std::string> accepted;
    std::unordered_set<std::string> uncertain;
};
static FlattenLifecycle g_flatten_lifecycle;

enum class QueuePushResult { queued, full, persistence_error, flatten_blocked, duplicate };
enum class SubmissionOutcome { blocked, accepted, uncertain };

static void flatten_submission_finished(const std::string& symbol, SubmissionOutcome outcome) {
    if (!reconciliation_enabled(g_cfg)) return;
    std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
    if (g_flatten_lifecycle.pending == 0) {
        g_flatten_lifecycle.uncertain.insert(symbol);
        ++g_flatten_lifecycle.revision;
        request_review_notification();
        dlog("ERROR flatten: missing pending submission for %s; manual reconciliation required",
             symbol.c_str());
        return;
    }
    --g_flatten_lifecycle.pending;
    ++g_flatten_lifecycle.revision;
    if (outcome == SubmissionOutcome::accepted)
        g_flatten_lifecycle.accepted.insert(symbol);
    else if (outcome == SubmissionOutcome::uncertain) {
        g_flatten_lifecycle.uncertain.insert(symbol);
        request_review_notification();
        dlog("ERROR flatten: %s submission outcome unresolved; manual reconciliation required",
             symbol.c_str());
    }
    if (g_flatten_lifecycle.reconciliation_required || !g_flatten_lifecycle.uncertain.empty())
        request_review_notification();
}

struct MpQueue {
    static const int CAP = 4096;
    OrderRequest buf[CAP];
    std::atomic<int> head{0};
    std::atomic<int> tail{0};
    HANDLE evt = nullptr;   // auto-reset event: wakes the order thread instantly
    std::mutex mtx;
    bool push(const OrderRequest& r) {
        return push_impl(r, false) == QueuePushResult::queued;
    }
    QueuePushResult push_persisted(const OrderRequest& r) {
        return push_impl(r, true);
    }
    QueuePushResult push_impl(const OrderRequest& r, bool persist) {
        const time_t deadline = persist && !g_cfg.window.empty()
            ? order_window_deadline(time(nullptr), g_cfg.window) : 0;
        std::lock_guard<std::mutex> lk(mtx);
        std::unique_lock<std::mutex> flatten_lock;
        if (persist && reconciliation_enabled(g_cfg)) {
            flatten_lock = std::unique_lock<std::mutex>(g_flatten_lifecycle.mtx);
            if (g_flatten_lifecycle.active || g_flatten_lifecycle.reconciliation_required ||
                !g_flatten_lifecycle.uncertain.empty()) {
                std::string day;
                if (!fired_append(r.symbol, day)) return QueuePushResult::persistence_error;
                dlog("flatten: blocked %s before enqueue; symbol remains fired", r.symbol.c_str());
                return QueuePushResult::flatten_blocked;
            }
        }
        int h = head.load(std::memory_order_relaxed);
        int t = tail.load(std::memory_order_acquire);
        if ((h + 1) % CAP == t) return QueuePushResult::full;
        std::string day;
        if (persist) {
            std::string reserved_day;
            switch (reserve_shared_fired(r.symbol, reserved_day)) {
            case SharedClaim::duplicate:
                dlog("shared fired-state: %s already reserved today", r.symbol.c_str());
                return QueuePushResult::duplicate;
            case SharedClaim::error: return QueuePushResult::persistence_error;
            case SharedClaim::reserved: break;
            }
            if (!fired_append(r.symbol, day, reserved_day)) return QueuePushResult::persistence_error;
        }
        buf[h] = r;
        if (persist) {
            buf[h].fired_day = std::move(day);
            // A strategy started evaluating in a specific window. Do not
            // extend it if the thread was suspended before reservation.
            buf[h].window_deadline = r.window_deadline > 0
                ? (std::min)(r.window_deadline, deadline) : deadline;
        }
        if (persist && reconciliation_enabled(g_cfg)) {
            ++g_flatten_lifecycle.pending;
            ++g_flatten_lifecycle.revision;
        }
        head.store((h + 1) % CAP, std::memory_order_release);
        if (evt) SetEvent(evt);
        return QueuePushResult::queued;
    }
    bool pop(OrderRequest& r) {
        std::lock_guard<std::mutex> lk(mtx);
        int t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        r = buf[t];
        tail.store((t + 1) % CAP, std::memory_order_release);
        return true;
    }
};

// ---------------- 閺堚偓鐏?JSON/XML 閹绘劕褰?----------------
static std::string json_field(const std::string& body, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t i = body.find(pat);
    if (i == std::string::npos) return "";
    i += pat.size();
    i = body.find(':', i);
    if (i == std::string::npos) return "";
    i++;
    while (i < body.size() && (body[i] == ' ' || body[i] == '"')) i++;
    size_t e = i;
    while (e < body.size() && body[e] != '"' && body[e] != ',' &&
           body[e] != '}' && body[e] != '\r' && body[e] != '\n') e++;
    return body.substr(i, e - i);
}

static std::string xml_field(const std::string& body, const std::string& tag) {
    std::string open = "<" + tag + ">";
    std::string close = "</" + tag + ">";
    size_t i = body.find(open);
    if (i == std::string::npos) return "";
    i += open.size();
    size_t e = body.find(close, i);
    if (e == std::string::npos) return "";
    return body.substr(i, e - i);
}

static bool decode_http_chunks(const std::string& wire, std::string& decoded);
static bool ppro_json_envelope(const std::string& payload);
static bool ppro_json_success(const std::string& body, std::string* content);
static bool ppro_json_content_field(const std::string& body, const char* field,
                                    std::string& result);

static bool connect_until(SOCKET sock, const sockaddr_in& addr, long long deadline_ms) {
    if (deadline_ms <= now_us() / 1000) {
        WSASetLastError(WSAETIMEDOUT);
        return false;
    }
    u_long nonblocking = 1;
    if (ioctlsocket(sock, FIONBIO, &nonblocking) != 0) return false;
    if (connect(sock, (const sockaddr*)&addr, sizeof(addr)) != 0) {
        const int error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK && error != WSAEINPROGRESS &&
            error != WSAEALREADY) return false;
        const long long remaining = deadline_ms - now_us() / 1000;
        if (remaining <= 0) {
            WSASetLastError(WSAETIMEDOUT);
            return false;
        }
        fd_set writable, failed;
        FD_ZERO(&writable);
        FD_ZERO(&failed);
        FD_SET(sock, &writable);
        FD_SET(sock, &failed);
        timeval timeout{(long)(remaining / 1000), (long)((remaining % 1000) * 1000)};
        const int ready = select(0, nullptr, &writable, &failed, &timeout);
        if (ready == 0) {
            WSASetLastError(WSAETIMEDOUT);
            return false;
        }
        if (ready == SOCKET_ERROR) return false;
        int socket_error = 0;
        int error_size = sizeof(socket_error);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&socket_error, &error_size) != 0)
            return false;
        if (socket_error != 0) {
            WSASetLastError(socket_error);
            return false;
        }
        if (!FD_ISSET(sock, &writable) || FD_ISSET(sock, &failed)) {
            WSASetLastError(WSAECONNABORTED);
            return false;
        }
    }
    if (deadline_ms <= now_us() / 1000) {
        WSASetLastError(WSAETIMEDOUT);
        return false;
    }
    nonblocking = 0;
    return ioctlsocket(sock, FIONBIO, &nonblocking) == 0;
}

// ---------------- keep-alive HTTP 闂佹﹢浜?----------------
class Gateway {
public:
    Gateway(const Config& cfg) : cfg_(cfg) {}
    ~Gateway() { close_conn(); }

    bool connect_gateway() {
        if (!open_transport()) return false;
        if (!cfg_.json_mode) return true;

        // Preserve the spelling known to work on Axiom. Try the documented
        // spelling only after the exact, framed PProAPI unknown-path rejection.
        const char* path = "/SetJSonOn";
        std::string reply;
        long long rtt_us = 0;
        bool sent = http_get(path);
        bool complete = read_traced_reply(path, sent, reply, rtt_us, true);
        if (complete && last_status_ == 200 && ppro_json_success(reply, nullptr)) return true;

        if (complete && last_status_ == 404 && axiom_json_setup_rejected(reply)) {
            dlog("gateway: /SetJSonOn returned Invalid path; trying documented /SetJSonON");
            if (!open_transport()) return false;
            path = "/SetJSonON";
            reply.clear();
            sent = http_get(path);
            complete = read_traced_reply(path, sent, reply, rtt_us);
            if (complete && last_status_ == 200 && ppro_json_success(reply, nullptr)) return true;
        }
        dlog("ERROR gateway: JSON setup failed path=%s http=%d framed=%d; connection not ready",
             path, last_status_, complete);
        close_conn();
        return false;
    }

private:
    static constexpr char kAxiomJsonSetupRejected[] =
        "<Response><Success>false</Success><Content></Content><Errors>"
        "<Error>Invalid path: SetJSonOn</Error></Errors></Response>";

    static bool axiom_json_setup_rejected(const std::string& reply) {
        const size_t end = reply.find("\r\n\r\n");
        return end != std::string::npos && trim(reply.substr(end + 4)) == kAxiomJsonSetupRejected;
    }

    bool open_transport() {
        close_conn();
        sock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock_ == INVALID_SOCKET) return false;
        int yes = 1;
        setsockopt(sock_, IPPROTO_TCP, TCP_NODELAY, (char*)&yes, sizeof(yes));
        // 读写超时: 网关卡死时下单线程不能被永久阻塞(否则队列塞满, 全部漏单)
        DWORD tv_ms = 1500;
        if (setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, (char*)&tv_ms, sizeof(tv_ms)) != 0 ||
            setsockopt(sock_, SOL_SOCKET, SO_SNDTIMEO, (char*)&tv_ms, sizeof(tv_ms)) != 0) {
            dlog("ERROR gateway: cannot configure socket timeout (%d)", WSAGetLastError());
            close_conn();
            return false;
        }
        // Opt into the loopback fast path (kernel bypass for 127.0.0.1 TCP).
        // Silently ignored when the OS/registry does not support it.
        DWORD nbytes = 0;
        WSAIoctl(sock_, SIO_LOOPBACK_FAST_PATH, nullptr, 0, nullptr, 0, &nbytes,
                 nullptr, nullptr);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons((u_short)cfg_.gateway_port);
        if (inet_pton(AF_INET, cfg_.gateway_host.c_str(), &addr.sin_addr) != 1) {
            dlog("ERROR gateway: invalid IPv4 address");
            close_conn();
            return false;
        }
        if (!connect_until(sock_, addr, now_us() / 1000 + 1500)) {
            dlog("ERROR gateway: connect failed (%d)", WSAGetLastError());
            close_conn();
            return false;
        }
        return true;
    }

public:
    bool http_get(const std::string& path) {
        std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + cfg_.gateway_host +
                          ":" + std::to_string(cfg_.gateway_port) +
                          "\r\nConnection: keep-alive\r\n\r\n";
        last_send_expected_ = static_cast<int>(req.size());
        const long long start_us = now_us();
        last_send_bytes_ = send(sock_, req.c_str(), last_send_expected_, 0);
        last_send_error_ = last_send_bytes_ == SOCKET_ERROR ? WSAGetLastError() : 0;
        last_send_us_ = now_us() - start_us;
        return last_send_bytes_ == last_send_expected_;
    }

    bool read_response(std::string& body, long long& rtt_us, bool axiom_setup = false) {
        long long t0 = now_us();
        char buf[8192];
        body.clear();
        last_status_ = 0;
        last_read_error_ = 0;
        const long long deadline = t0 / 1000 + 5000;
        auto receive_bounded = [&]() {
            const long long remaining = deadline - now_us() / 1000;
            if (remaining <= 0) {
                last_read_error_ = WSAETIMEDOUT;
                return 0;
            }
            DWORD timeout = (DWORD)(std::min)(remaining, 1500LL);
            if (setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout,
                           sizeof(timeout)) != 0) {
                last_read_error_ = WSAGetLastError();
                return 0;
            }
            const int received = recv(sock_, buf, sizeof(buf), 0);
            if (received == SOCKET_ERROR) last_read_error_ = WSAGetLastError();
            return received;
        };
        // 1) 收齐响应头(支持被拆包的头部; 超时/断链 -> 返回 false = 状态未知)
        size_t hdr_end = std::string::npos;
        while (hdr_end == std::string::npos) {
            int n = receive_bounded();
            if (n <= 0) { rtt_us = now_us() - t0; return false; }
            body.append(buf, n);
            // An Axiom response can append one CRLF outside its declared JSON length.
            // Consume any delayed bytes before parsing a new response on this connection.
            if (ppro_tail_ == PproTail::optional_crlf) {
                ppro_tail_ = body.front() == '\r' ? PproTail::needs_lf : PproTail::none;
                if (ppro_tail_ == PproTail::needs_lf) body.erase(0, 1);
            }
            if (ppro_tail_ == PproTail::needs_lf) {
                if (body.empty()) continue;
                if (body.front() != '\n') { rtt_us = now_us() - t0; return false; }
                body.erase(0, 1);
                ppro_tail_ = PproTail::none;
            }
            hdr_end = body.find("\r\n\r\n");
            if (body.size() > 64 * 1024) { rtt_us = now_us() - t0; return false; }
        }
        if (body.compare(0, 5, "HTTP/") == 0) {
            size_t sp = body.find(' ');
            if (sp != std::string::npos) last_status_ = atoi(body.c_str() + sp + 1);
        }
        // 2) 解析长度(chunked 或 Content-Length, 头部大小写不敏感)
        std::string head = body.substr(0, hdr_end);
        std::string lhead = head;
        for (auto& c : lhead) c = (char)tolower((unsigned char)c);
        bool chunked = lhead.find("\r\ntransfer-encoding: chunked") != std::string::npos;
        size_t p = lhead.find("\r\ncontent-length:");
        if (chunked && p != std::string::npos) {
            rtt_us = now_us() - t0;
            return false;
        }
        size_t need = body.size();
        if (!chunked) {
            if (p == std::string::npos ||
                lhead.find("\r\ncontent-length:", p + 1) != std::string::npos) {
                rtt_us = now_us() - t0;
                return false;
            }
            const char* number = lhead.c_str() + p + strlen("\r\ncontent-length:");
            while (*number == ' ' || *number == '\t') ++number;
            if (*number < '0' || *number > '9') {
                rtt_us = now_us() - t0;
                return false;
            }
            char* end = nullptr;
            errno = 0;
            unsigned long long cl = strtoull(number, &end, 10);
            while (*end == ' ' || *end == '\t') ++end;
            if (errno != 0 || (*end != '\r' && *end != '\0') || cl > 1024 * 1024) {
                rtt_us = now_us() - t0;
                return false;
            }
            need = hdr_end + 4 + (size_t)cl;
        }
        // 3) 收齐响应体(总时限 5 秒)
        for (;;) {
            bool done;
            if (chunked) {
                done = body.find("\r\n0\r\n\r\n") != std::string::npos ||
                       (body.size() >= hdr_end + 8 &&
                        body.compare(body.size() - 5, 5, "\r\n0\r\n") == 0) ||
                       (body.size() >= hdr_end + 4 && body.compare(body.size() - 4, 4, "0\r\n\r\n") == 0);
            } else {
                done = body.size() >= need;
            }
            if (done) break;
            if (now_us() / 1000 > deadline) { rtt_us = now_us() - t0; return false; }
            int n = receive_bounded();
            if (n <= 0) { rtt_us = now_us() - t0; return false; }
            body.append(buf, n);
            if (body.size() > 1024 * 1024 + 65536) {
                rtt_us = now_us() - t0;
                return false;
            }
        }
        if (!chunked) {
            constexpr char type_header[] = "\r\ncontent-type:";
            const size_t type = lhead.find(type_header);
            bool axiom_json = false;
            bool axiom_xml_rejection = false;
            if (cfg_.json_mode && type != std::string::npos &&
                lhead.find(type_header, type + 1) == std::string::npos) {
                const size_t value = type + sizeof(type_header) - 1;
                const size_t end = lhead.find("\r\n", value);
                const std::string content_type = trim(lhead.substr(value, end == std::string::npos ? end : end - value));
                axiom_json = last_status_ == 200 && content_type == "text/json" &&
                             ppro_json_envelope(body.substr(hdr_end + 4, need - hdr_end - 4));
                axiom_xml_rejection = axiom_setup && last_status_ == 404 && content_type == "text/xml" &&
                    need - hdr_end - 4 == sizeof(kAxiomJsonSetupRejected) - 1 &&
                    body.compare(hdr_end + 4, need - hdr_end - 4, kAxiomJsonSetupRejected) == 0;
            }
            const size_t extra = body.size() - need;
            if (extra && ((!axiom_json && !axiom_xml_rejection) ||
                          extra > 2 || body.compare(need, extra, "\r\n", extra) != 0)) {
                rtt_us = now_us() - t0;
                return false;
            }
            if (axiom_json && extra < 2)
                ppro_tail_ = extra == 0 ? PproTail::optional_crlf : PproTail::needs_lf;
        }
        rtt_us = now_us() - t0;
        return true;
    }

    bool execute_order(const std::string& symbol, const std::string& side,
                       double price, long long shares, const std::string& order_name,
                       std::string& result, long long& rtt_us,
                       const std::string& fired_day = {}, time_t window_deadline = 0,
                       long long decision_started_us = 0) {
        (void)side;   // 官方 ExecuteOrder 无 Side 参数, 买卖方向包含在 ordername 里
        if (name_cache_ != order_name) {   // route is fixed: encode once, not per order
            name_cache_ = order_name;
            name_enc_ = url_encode(order_name);
        }
        std::string sym_enc = url_encode(symbol);
        char path[1024];
        // 严格按官方文档的参数: symbol + limitprice + ordername + shares
        sprintf_s(path, "/ExecuteOrder?symbol=%s&limitprice=%.2f&ordername=%s&shares=%lld",
                  sym_enc.c_str(), price, name_enc_.c_str(), shares);
        last_rid_.clear();
        std::unique_lock<std::mutex> flatten_lock;
        if (reconciliation_enabled(cfg_) && !fired_day.empty()) {
            flatten_lock = std::unique_lock<std::mutex>(g_flatten_lifecycle.mtx);
            if (g_flatten_lifecycle.active || g_flatten_lifecycle.reconciliation_required ||
                !g_flatten_lifecycle.uncertain.empty()) {
                result = "blocked before dispatch: flatten active or outcome unresolved";
                rtt_us = 0;
                return false;
            }
        }
        std::unique_lock<std::mutex> persistence_lock(g_fired_file_mtx);
        if (g_persistence_failed.load(std::memory_order_acquire)) {
            result = "blocked before dispatch: fired-state persistence failed";
            rtt_us = 0;
            return false;
        }
        if (!fired_day.empty()) {
            const std::string today = today_str();
            if (today.empty()) {
                g_persistence_failed.store(true, std::memory_order_release);
                request_review_notification();
                dlog("ERROR fired-state: cannot determine Eastern trading date; ordering blocked");
                result = "blocked before dispatch: cannot determine Eastern trading date";
                rtt_us = 0;
                return false;
            }
            if (fired_day != today) {
                result = "blocked before dispatch: fired-state trading date changed";
                rtt_us = 0;
                return false;
            }
        }
        std::unique_lock<std::mutex> whitelist_lock;
        if (cfg_.wl_clipboard) {
            whitelist_lock = std::unique_lock<std::mutex>(g_wl_mtx);
            if (!clipboard_whitelist_is_current() || g_whitelist.count(symbol) == 0) {
                result = "blocked before dispatch: Locator whitelist is stale or excludes symbol";
                rtt_us = 0;
                return false;
            }
        }
        // 只发一次: 发送/响应失败都视为"状态未知", 绝不重发(重发可能变成两张单)
        if (!fired_day.empty() && !cfg_.window.empty()) {
            const time_t now = time(nullptr);
            if (now < 0 || window_deadline <= 0 || now > window_deadline ||
                !in_window(now_hms(now), cfg_.window)) {
                result = "blocked before dispatch: original order window expired or unavailable";
                rtt_us = 0;
                return false;
            }
        }
        if (cfg_.strategy && (fired_day.empty() || !clipboard_read_is_recent(decision_started_us, now_us()))) {
            result = "blocked before dispatch: missing or expired strategy decision";
            rtt_us = 0;
            return false;
        }
        bool sent = http_get(path);
        if (whitelist_lock.owns_lock()) whitelist_lock.unlock();
        persistence_lock.unlock();
        if (flatten_lock.owns_lock()) flatten_lock.unlock();
        std::string body;
        if (!read_traced_reply(path, sent, body, rtt_us)) {
            result = sent ? "no valid response (state UNKNOWN, not retried)"
                          : "send failed (state UNKNOWN, not retried)";
            close_conn();
            return false;
        }
        // 官方文档: ExecuteOrder 返回 <requestId> -> 用服务器返回的作为跟踪ID
        std::string content;
        const bool json_ok = cfg_.json_mode && ppro_json_success(body, &content);
        if (!cfg_.json_mode) content = xml_field(body, "Content");
        if (!content.empty()) {
            // Content 必须是简单 id; 若返回的是标记/嵌套(形状不符)则丢弃, 避免脏ID进入查询
            bool okid = content.size() <= 64;
            for (char ch : content) {
                if (!(isalnum((unsigned char)ch) || ch == '_' || ch == '-' || ch == '.')) {
                    okid = false;
                    break;
                }
            }
            if (okid) last_rid_ = content;
        }
        std::string okv = cfg_.json_mode ? json_field(body, "Success") : xml_field(body, "Success");
        if (json_ok) okv = "true";
        std::string idv = cfg_.json_mode ? json_field(body, "ID") : xml_field(body, "ID");
        std::string errs = cfg_.json_mode ? json_field(body, "Errors") : xml_field(body, "Errors");
        bool ok = (cfg_.json_mode ? json_ok : okv == "true") && last_status_ == 200;
        result = "Success=" + okv + " ID=" + idv;
        if (!ok) {
            // 失败时记录 HTTP 状态 + Errors + 响应原文片段 + 请求URL, 便于定位拒单原因
            char st[48];
            sprintf_s(st, " http=%d", last_status_);
            result += st;
            if (cfg_.json_mode && okv == "true" && !json_ok)
                result += " err=invalid success envelope";
            if (!errs.empty()) result += " err=" + errs;
            std::string snip = body.substr(0, (std::min)((size_t)240, body.size()));
            for (auto& ch : snip)
                if (ch == '\r' || ch == '\n') ch = ' ';
            result += " resp=" + snip;
            result += " url=" + std::string(path, (std::min)((size_t)300, strlen(path)));
        }
        return ok;
    }

    const std::string& last_request_id() const { return last_rid_; }
    long long last_send_us() const { return last_send_us_; }

    std::string query_order_number(const std::string& request_id) {
        if (request_id.empty() || request_id.size() > 128) return "";
        std::string enc = url_encode(request_id);
        char path[512];
        sprintf_s(path, "/GetOrderNumber?requestid=%s", enc.c_str());
        const bool sent = http_get(path);
        std::string body;
        long long rtt;
        if (!read_traced_reply(path, sent, body, rtt)) return "";
        std::string num;
        if (cfg_.json_mode) {
            if (last_status_ != 200 ||
                !ppro_json_content_field(body, "OrderNumber", num)) return "";
            for (unsigned char ch : num)
                if (!(isalnum(ch) || ch == '_' || ch == '-' || ch == '.')) return "";
        } else num = xml_field(body, "OrderNumber");
        if (num.empty())
            dlog("track: GetOrderNumber(%s) empty resp=%.180s", request_id.c_str(), body.c_str());
        return num;
    }

    std::string query_order_state(const std::string& order_number) {
        if (order_number.empty() || order_number.size() > 128) return "";
        std::string enc = url_encode(order_number);
        char path[512];
        sprintf_s(path, "/GetOrderState?ordernumber=%s", enc.c_str());
        const bool sent = http_get(path);
        std::string body;
        long long rtt;
        if (!read_traced_reply(path, sent, body, rtt)) return "";
        std::string s;
        if (cfg_.json_mode) {
            if (last_status_ != 200 ||
                !ppro_json_content_field(body, "OrderState", s)) return "Unknown";
        } else s = xml_field(body, "OrderState");
        if (s.empty() && !cfg_.json_mode) s = xml_field(body, "State");
        return s.empty() ? "Unknown" : s;
    }

    bool cancel_order(const std::string& order_number, const std::string& symbol,
                      std::string& result, long long& rtt_us) {
        if (order_number.empty() || order_number.size() > 128) {
            result = "invalid order number";
            rtt_us = 0;
            return false;
        }
        std::string enc = url_encode(order_number);
        char path[512];
        sprintf_s(path, "/CancelOrder?type=ordernumber&ordernumber=%s", enc.c_str());
        std::unique_lock<std::mutex> whitelist_lock;
        if (cfg_.wl_clipboard) {
            whitelist_lock = std::unique_lock<std::mutex>(g_wl_mtx);
            if (!clipboard_whitelist_is_current() || !locator_excludes_for_cancel(symbol)) {
                result = "cancel blocked before dispatch: Locator whitelist no longer confirms exclusion";
                rtt_us = 0;
                return false;
            }
        }
        bool sent = http_get(path);
        if (whitelist_lock.owns_lock()) whitelist_lock.unlock();
        std::string body;
        if (!read_traced_reply(path, sent, body, rtt_us)) {
            result = sent ? "no valid cancel response (outcome UNKNOWN, not retried)"
                          : "cancel send failed (outcome UNKNOWN, not retried)";
            close_conn();
            return false;
        }
        std::string okv = cfg_.json_mode ? json_field(body, "Success") : xml_field(body, "Success");
        std::string errs = cfg_.json_mode ? json_field(body, "Errors") : xml_field(body, "Errors");
        const bool accepted = last_status_ == 200 &&
            (cfg_.json_mode ? ppro_json_success(body, nullptr) : okv == "true");
        result = accepted ? "Success=true" : "cancel not confirmed (not retried)";
        result += " http=" + std::to_string(last_status_);
        if (!errs.empty()) result += " err=" + errs;
        return accepted;
    }

private:
    bool read_traced_reply(const std::string& path, bool sent,
                           std::string& body, long long& rtt_us, bool axiom_setup = false) {
        if (!sent) {
            last_status_ = 0;
            last_read_error_ = 0;
            rtt_us = 0;
        }
        const bool complete = sent && read_response(body, rtt_us, axiom_setup);
        if (!cfg_.headless) return complete;

        // Do not write trace records while holding the whitelist or persistence locks.
        static std::mutex trace_mtx;
        static FILE* trace = nullptr;
        static bool trace_disabled = false;
        bool failed = false;
        {
            std::lock_guard<std::mutex> lk(trace_mtx);
            if (trace_disabled) return complete;
            if (!trace) trace = _fsopen(log_path("gateway_trace_").c_str(), "ab", _SH_DENYWR);
            if (trace) {
                SYSTEMTIME utc{};
                GetSystemTime(&utc);
                std::fprintf(trace, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu thread=%lu "
                             "target=%s:%d transport=%s sent=%d/%d send_wsa=%d reply_wsa=%d "
                             "http=%d send_us=%lld reply_read_us=%lld path=",
                             utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute,
                             utc.wSecond, utc.wMilliseconds, GetCurrentProcessId(),
                             GetCurrentThreadId(), cfg_.gateway_host.c_str(), cfg_.gateway_port,
                             !sent ? "send_failed" : complete ? "framed" : "reply_invalid_or_incomplete",
                             last_send_bytes_, last_send_expected_, last_send_error_, last_read_error_,
                             last_status_, last_send_us_, rtt_us);
                write_trace_text(trace, path);
                std::fprintf(trace, " reply_bytes=%zu reply=", body.size());
                const size_t logged = write_trace_text(trace, body);
                std::fprintf(trace, " omitted_bytes=%zu\n", body.size() - logged);
                failed = std::fflush(trace) != 0 || std::ferror(trace);
            } else {
                failed = true;
            }
            trace_disabled = failed;
        }
        if (failed) dlog("ERROR gateway trace: cannot open or write trace file; see order engine log");
        return complete;
    }

    static std::string url_encode(const std::string& s) {
        std::string out;
        for (char c : s) {
            if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
            else { char hex[8]; sprintf_s(hex, "%%%02X", (unsigned char)c); out += hex; }
        }
        return out;
    }
    void close_conn() {
        if (sock_ != INVALID_SOCKET) { closesocket(sock_); sock_ = INVALID_SOCKET; }
        ppro_tail_ = PproTail::none;
    }
    enum class PproTail { none, optional_crlf, needs_lf };
    PproTail ppro_tail_ = PproTail::none;
    const Config& cfg_;
    SOCKET sock_ = INVALID_SOCKET;
    std::string last_rid_;
    int last_status_ = 0;
    int last_send_expected_ = 0;
    int last_send_bytes_ = 0;
    int last_send_error_ = 0;
    int last_read_error_ = 0;
    long long last_send_us_ = 0;
    std::string name_cache_, name_enc_;
};

// ---------------- 閺呭倿鏋旂粣妤€鍨介弬?----------------
// The scanner compares fixed-width local times lexically. A malformed start
// must not look like a valid window spanning midnight after ET conversion.
static bool valid_order_windows(std::string_view windows) {
    const auto valid_hms = [](std::string_view s) {
        if (s.size() != 8 || s[2] != ':' || s[5] != ':') return false;
        for (size_t i : {0, 1, 3, 4, 6, 7})
            if (s[i] < '0' || s[i] > '9') return false;
        return s.substr(0, 2) <= "23" && s[3] <= '5' && s[6] <= '5';
    };
    for (;;) {
        if (windows.size() < 17 || windows[8] != '-') return false;
        const auto start = windows.substr(0, 8), end = windows.substr(9, 8);
        if (!valid_hms(start) || !valid_hms(end) || start == end) return false;
        if (windows.size() == 17) return true;
        if (windows[17] != ';') return false;
        windows.remove_prefix(18);
    }
}

static std::string active_window_end(const std::string& now_hms, const std::string& window,
                                     bool& next_day) {
    next_day = false;
    if (now_hms.empty() || !valid_order_windows(window)) return {};
    const std::string_view times(window), now(now_hms);
    std::string_view latest;
    // Overlapping windows may have different deadlines, including tomorrow.
    for (size_t pos = 0; pos < times.size(); pos += 18) {
        const auto start = times.substr(pos, 8), end = times.substr(pos + 9, 8);
        const bool overnight = start > end;
        const bool active = overnight ? now >= start || now <= end : now >= start && now <= end;
        const bool tomorrow = overnight && now >= start;
        if (active && (latest.empty() || (tomorrow == next_day ? end > latest : tomorrow))) {
            latest = end;
            next_day = tomorrow;
        }
    }
    return std::string(latest);
}

static bool in_window(const std::string& now_hms, const std::string& window) {
    bool next_day;
    return window.empty() || !active_window_end(now_hms, window, next_day).empty();
}

static std::string now_hms(time_t now) {
    struct tm tm_now{};
    if (localtime_s(&tm_now, &now) != 0) return {};
    char buf[16];
    strftime(buf, sizeof(buf), "%H:%M:%S", &tm_now);
    return buf;
}

static time_t order_window_deadline(time_t now, const std::string& windows) {
    struct tm end{};
    if (localtime_s(&end, &now) != 0) return 0;
    bool next_day;
    const std::string hms = active_window_end(now_hms(now), windows, next_day);
    if (hms.size() != 8 || hms[2] != ':' || hms[5] != ':' ||
        hms.find_first_not_of("0123456789:") != std::string::npos ||
        sscanf_s(hms.c_str(), "%2d:%2d:%2d", &end.tm_hour, &end.tm_min, &end.tm_sec) != 3 ||
        end.tm_hour < 0 || end.tm_hour > 23 || end.tm_min < 0 || end.tm_min > 59 ||
        end.tm_sec < 0 || end.tm_sec > 59) return 0;
    if (next_day) ++end.tm_mday;
    end.tm_isdst = -1;
    const time_t deadline = mktime(&end);
    return deadline >= now ? deadline : 0;
}

// ---------------- 瀵洘鎼搁崗銊ョ湰閻欌偓閹?----------------
struct AppState {
    MpQueue queue;
    std::atomic<bool> running{true};
    std::atomic<long long> total_orders{0}, ok_orders{0};
    std::mutex snap_mtx;
    std::unordered_map<std::string, Quote> snapshot;   // symbol|side -> quote
    std::atomic<int> win_counter{0};
    std::vector<HWND> windows;
    std::mutex windows_mtx;
};

static AppState g_app;

// ---------------- 濞嗗嫪缍呯€规氨浜?閼?PPro8 娑撯偓閼? ----------------
struct ColDef {
    const char* key;
    const char* header;     // 閻厼鎮?
    int width;
    int align;              // 0 瀹?1 娑?2 閸?
};
static const ColDef COLS[] = {
    {"symbol",   "Sym",   95, 0},
    {"side",     "Side",  40, 1},
    {"size",     "Size",  80, 0},
    {"auc_px",   "AucPx", 60, 1},
    {"cont_px",  "CntPx", 60, 1},
    {"pair_vol", "PV",    56, 2},
    {"source",   "Src",   48, 0},
};
static const int NCOLS = 7;

// ---------------- 闁孩鐑ら崳?----------------
enum FilterKind { F_NONE, F_ALPHA, F_GREATER, F_LESS, F_BETWEEN, F_REGEX };

struct ColFilter {
    FilterKind kind = F_NONE;
    std::vector<std::string> values;
    double n1 = 0, n2 = 0;
    std::string pattern;
    bool ignore_case = true;
    bool match(const Quote& q) const {
        switch (kind) {
        case F_NONE: return true;
        case F_ALPHA: {
            std::string v = col_value(q);
            if (values.empty()) return true;
            return std::find(values.begin(), values.end(), v) != values.end();
        }
        case F_GREATER: return num_value(q) > n1;
        case F_LESS: return num_value(q) < n1;
        case F_BETWEEN: return num_value(q) >= n1 && num_value(q) <= n2;
        case F_REGEX: {
            std::string v = col_value(q);
            if (pattern.empty()) return true;
            std::string pat = pattern, sv = v;
            if (ignore_case) {
                std::transform(pat.begin(), pat.end(), pat.begin(), ::tolower);
                std::transform(sv.begin(), sv.end(), sv.begin(), ::tolower);
            }
            return sv.find(pat) != std::string::npos;
        }
        }
        return true;
    }
private:
    // 閻㈣精顩荤粣妤佸絹娓氭稒鐟掓担宥呪偓? 闁繘浜风€涙ê鍔滈惃鍕憭娴?key
    std::string key_of(const Quote&) const;
    std::string col_value(const Quote& q) const;
    double num_value(const Quote& q) const;
};

// 濞嗗嫪缍呴崐鍏煎絹閸?閸?WindowCfg 娑擃厼顕涢悵?濮濄倛妾块崗鍫ｄ紙閺?
static std::string quote_col(const Quote& q, const char* key);
static double quote_num(const Quote& q, const char* key);

// ---------------- 鐟曟牜鐛ラ柊宥囩枂(濮ｅ繐顕涙笟? ----------------
struct WindowCfg {
    int instance_no = 1;
    bool cols_visible[NCOLS];
    int sort_col = -1;              // -1 娑撳秵甯撴惔?
    bool sort_desc = false;
    int sel_row = -1;
    int scroll_y = 0;
    int scroll_x = 0;
    std::string filter_keys[NCOLS];
    ColFilter filters[NCOLS];
    WindowCfg() {
        for (int i = 0; i < NCOLS; i++) {
            cols_visible[i] = true;
            filter_keys[i] = COLS[i].key;
        }
    }
};

// 闁孩鐑ら崳銊︾憭娴ｅ秴鈧?
static std::string quote_col(const Quote& q, const char* key) {
    std::string k(key);
    if (k == "symbol") return q.symbol;
    if (k == "side") return q.side;
    if (k == "size") return std::to_string(q.size);
    char buf[64];
    if (k == "auc_px") { sprintf_s(buf, "%.2f", q.auc_px); return buf; }
    if (k == "cont_px") { sprintf_s(buf, "%.2f", q.cont_px); return buf; }
    if (k == "pair_vol") { sprintf_s(buf, "%.0f", q.pair_volume); return buf; }
    if (k == "source") return q.source;
    return "";
}

static double quote_num(const Quote& q, const char* key) {
    std::string k(key);
    if (k == "size") return (double)q.size;
    if (k == "auc_px") return q.auc_px;
    if (k == "cont_px") return q.cont_px;
    if (k == "pair_vol") return q.pair_volume;
    return 0;
}

// ---------------- 妞ゎ垳銇氶弽鐓庣础(閼?PPro8 娑撯偓閼? ----------------
static std::string fmt_size(long long v) {
    char buf[32];
    if (v >= 10000) sprintf_s(buf, "%.2fK", v / 1000.0);
    else if (v >= 1000) sprintf_s(buf, "%.3fK", v / 1000.0);
    else sprintf_s(buf, "%lld", v);
    return buf;
}

static std::string fmt_px(double v) {
    char buf[32];
    if (v > 0) sprintf_s(buf, "%.2f", v);
    else buf[0] = 0;
    return buf;
}

static std::string fmt_int(long long v) {
    char buf[32];
    sprintf_s(buf, "%lld", v);
    return buf;
}

// 閺佹潙鍨い顖溿仛鐎涙ぞ瑕?
static std::string cell_text(const Quote& q, int col) {
    switch (col) {
    case 0: return q.symbol;
    case 1: return q.side;
    case 2: return fmt_size(q.size);
    case 3: { std::string s = fmt_px(q.auc_px); return s.empty() ? "-" : s; }
    case 4: { std::string s = fmt_px(q.cont_px); return s.empty() ? "-" : s; }
    case 5: return fmt_int((long long)q.pair_volume);
    case 6: return q.source;
    }
    return "";
}

// ---------------- 閹烘帒绨В鏃囩磾 ----------------
static bool row_less(const Quote& a, const Quote& b, int col, bool desc) {
    bool less;
    switch (col) {
    case 2: less = a.size < b.size; break;
    case 3: less = a.auc_px < b.auc_px; break;
    case 4: less = a.cont_px < b.cont_px; break;
    case 5: less = a.pair_volume < b.pair_volume; break;
    default: less = quote_col(a, COLS[col].key) < quote_col(b, COLS[col].key); break;
    }
    return desc ? !less : less;
}

// ---------------- 閽樺秷澹婇崷鎾宠埌閸︽牜銇?閼?PPro8 妫般劍鐗告稉鈧懛? ----------------
static HICON make_icon() {
    const int S = 32;
    HDC hdc = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(hdc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = S;
    bi.bmiHeader.biHeight = -S;    // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto* px = (DWORD*)bits;
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            double dx = x + 0.5 - S / 2.0, dy = y + 0.5 - S / 2.0;
            double d = sqrt(dx * dx + dy * dy);
            DWORD c = (d <= S / 2.0) ? 0xFFD96F1E : 0x00000000;   // ARGB 閽?#1E6FD9
            // 閻у€熷閺岃京濯?4 閺嶉€涚瑝閸氬矂鐝?
            if (d <= S / 2.0) {
                int bars[4][2] = {{9, 17}, {13, 13}, {17, 10}, {21, 15}};
                for (auto& b : bars) {
                    if (x >= b[0] && x <= b[0] + 3 && y >= b[1] && y <= 25)
                        c = 0xFFFFFFFF;
                }
            }
            px[y * S + x] = c;
        }
    }
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = hbmp;
    ii.hbmMask = nullptr;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(hbmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, hdc);
    return icon;
}

// ---------------- 娑撳鏌堢亸宥堚攳濡?----------------
struct OrderDlgCtx {
    Quote quote;
    std::string result_text;
    int route_idx = 0;
};

static const char* ROUTES[] = {
    "NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen",
    "NSDQ Sell->Short NSDQ LOO ImbalanceOnly OnOpen",
    "NSDQ Buy NSDQ LOC ImbalanceOnly DAY",
    "NSDQ Sell->Short NSDQ LOC ImbalanceOnly DAY",
    "EDGA Buy ROUT Limit DAY",
    "EDGA Sell->Short ROUT Limit DAY",
};
static const char* MANUAL_ROUTE_LABELS[] = {
    "Buy (LOO)", "Sell->Short (LOO)", "Buy (LOC)", "Sell->Short (LOC)",
    "Buy (EDGA)", "Sell->Short (EDGA)",
};

static HWND g_od_symbol = nullptr, g_od_route = nullptr, g_od_shares = nullptr,
            g_od_price = nullptr, g_od_status = nullptr, g_od_place = nullptr;

static std::string edit_text(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring w(n, 0);
    GetWindowTextW(h, &w[0], n + 1);
    int m = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(m - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], m, nullptr, nullptr);
    return s;
}

static void set_text(HWND h, const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    SetWindowTextW(h, w.c_str());
}

static void append_status(const std::string& s) {
    std::string cur = edit_text(g_od_status);
    set_text(g_od_status, (cur.empty() ? "" : cur + "\r\n") + s);
    int lines = (int)SendMessageA(g_od_status, EM_GETLINECOUNT, 0, 0);
    SendMessageA(g_od_status, EM_LINESCROLL, 0, lines);
}

static void od_place_order(HWND dlg, OrderDlgCtx& ctx) {
    int route_idx = (int)SendMessageW(g_od_route, CB_GETCURSEL, 0, 0);
    if (route_idx < 0) route_idx = ctx.route_idx;
    char shares_buf[64];
    GetWindowTextA(g_od_shares, shares_buf, sizeof(shares_buf));
    long long shares = _atoi64(shares_buf);
    double price = atof(edit_text(g_od_price).c_str());
    if (price <= 0 || shares <= 0) {
        append_status("invalid price/shares");
        return;
    }
    std::string order_name = ROUTES[route_idx];
    std::string side = (route_idx % 2 == 0) ? "Buy" : "Sell";
    append_status("> " + ctx.quote.symbol + " " + side + " " + std::to_string(shares) +
                  "@" + edit_text(g_od_price));
    EnableWindow(g_od_place, FALSE);
    // 闂堢偛鎮撳銉ょ瑓閸?娑撳秹妯嗘繅?UI)
    std::thread([dlg, ctx, side, price, shares, order_name]() {
        Gateway gw(g_cfg);
        std::string result;
        long long rtt_us = 0;
        if (gw.connect_gateway()) {
            gw.execute_order(ctx.quote.symbol, side, price, shares, order_name, result, rtt_us);
        } else {
            result = "gateway connect failed";
        }
        std::string line = "Submit: " + result + " (http " +
                           std::to_string((int)(rtt_us / 1000)) + "ms)";
        if (result.find("Success=true") != std::string::npos) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            std::string num = gw.query_order_number(gw.last_request_id());
            if (!num.empty())
                line += "\r\nOrder Number: " + num +
                        "\r\nOrder State: " + gw.query_order_state(num);
        }
        g_app.total_orders++;
        PostMessageW(dlg, WM_APP + 1, 0, 0);
        // 闁繘浜烽弳顐㈢摠閹跺﹦绁奸弸婊冧粯閸?UI
        static std::mutex mtx;
        static std::string pending;
        { std::lock_guard<std::mutex> lk(mtx); pending = line; }
        PostMessageW(dlg, WM_APP + 2, 0, 0);
    }).detach();
}

static LRESULT CALLBACK order_dlg_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = (OrderDlgCtx*)GetWindowLongPtrW(dlg, GWLP_USERDATA);
    switch (msg) {
    case WM_INITDIALOG: {
        ctx = (OrderDlgCtx*)lp;
        SetWindowLongPtrW(dlg, GWLP_USERDATA, (LONG_PTR)ctx);
        SetWindowTextW(dlg, L"Place Order");
        // 娴ｅ牆鐪?
        int y = 12;
        auto add_label = [&](const wchar_t* text) {
            HWND h = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
                                     12, y + 3, 90, 18, dlg, nullptr, nullptr, nullptr);
            return h;
        };
        add_label(L"Symbol:");
        g_od_symbol = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE |
                                      ES_READONLY, 105, y, 200, 22, dlg, nullptr, nullptr, nullptr);
        set_text(g_od_symbol, ctx->quote.symbol);
        y += 30;
        add_label(L"Route:");
        g_od_route = CreateWindowExW(WS_EX_CLIENTEDGE, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE |
                                     CBS_DROPDOWNLIST | WS_VSCROLL, 105, y, 200, 200, dlg, nullptr, nullptr, nullptr);
        for (const char* lbl : MANUAL_ROUTE_LABELS) {
            int n = MultiByteToWideChar(CP_UTF8, 0, lbl, -1, nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, lbl, -1, &w[0], n);
            SendMessageW(g_od_route, CB_ADDSTRING, 0, (LPARAM)w.c_str());
        }
        SendMessageW(g_od_route, CB_SETCURSEL, ctx->route_idx, 0);
        y += 30;
        add_label(L"Shares:");
        g_od_shares = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"100", WS_CHILD | WS_VISIBLE |
                                      ES_NUMBER, 105, y, 200, 22, dlg, nullptr, nullptr, nullptr);
        y += 30;
        add_label(L"Limit Price:");
        g_od_price = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE,
                                     105, y, 200, 22, dlg, nullptr, nullptr, nullptr);
        char px[32];
        double p = ctx->quote.auc_px > 0 ? ctx->quote.auc_px : ctx->quote.cont_px;
        sprintf_s(px, "%.2f", p);
        set_text(g_od_price, px);
        y += 30;
        add_label(L"Order Name:");
        HWND od_name = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                       105, y + 3, 240, 18, dlg, nullptr, nullptr, nullptr);
        set_text(od_name, ROUTES[ctx->route_idx]);
        y += 34;
        g_od_status = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE |
                                      ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL,
                                      12, y, 320, 90, dlg, nullptr, nullptr, nullptr);
        y += 100;
        g_od_place = CreateWindowExW(0, L"BUTTON", L"Place Order", WS_CHILD | WS_VISIBLE |
                                     BS_PUSHBUTTON, 12, y, 100, 24, dlg, nullptr, nullptr, nullptr);
        HWND close = CreateWindowExW(0, L"BUTTON", L"Close", WS_CHILD | WS_VISIBLE |
                                     BS_PUSHBUTTON, 232, y, 100, 24, dlg, nullptr, nullptr, nullptr);
        // 鐟曟牜鐛ユ径褍鐨?
        RECT rc{0, 0, 348, y + 40};
        AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
        SetWindowPos(dlg, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == BN_CLICKED && (HWND)lp == g_od_place) {
            od_place_order(dlg, *ctx);
        } else if (LOWORD(wp) == BN_CLICKED) {
            DestroyWindow(dlg);
        } else if (HIWORD(wp) == CBN_SELCHANGE && (HWND)lp == g_od_route) {
            int idx = (int)SendMessageW(g_od_route, CB_GETCURSEL, 0, 0);
            if (idx >= 0) ctx->route_idx = idx;
        }
        return TRUE;
    case WM_APP + 2: {
        static std::mutex mtx;
        static std::string pending;
        std::string line;
        { std::lock_guard<std::mutex> lk(mtx); line = pending; }
        append_status(line);
        EnableWindow(g_od_place, TRUE);
        return TRUE;
    }
    case WM_CLOSE:
        DestroyWindow(dlg);
        return TRUE;
    case WM_DESTROY:
        return TRUE;
    }
    return DefWindowProcW(dlg, msg, wp, lp);
}

// ---------------- 闁孩鐑ょ亸宥堚攳濡?--------------
struct WinData;
struct FilterDlgCtx {
    WinData* win = nullptr;
    int col = 0;
};

static LRESULT CALLBACK filter_dlg_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp);

// ---------------- 娑撴槒顩荤粣?----------------
struct WinData {
    WindowCfg cfg;
    HFONT font = nullptr;
    HFONT header_font = nullptr;
    HICON icon = nullptr;
    std::vector<const Quote*> rows;   // 闁孩鐑?閹烘帒绨宀€娈戦崣顖濐洶閸?閹稿洤鎮?snapshot)
    std::mutex rows_mtx;
};

static HINSTANCE g_hinst = nullptr;
static const wchar_t* MAIN_CLASS = L"ImbalanceLocatorWnd";

static void rebuild_rows(WinData* wd) {
    std::vector<const Quote*> all;
    {
        std::lock_guard<std::mutex> lock(g_app.snap_mtx);
        all.reserve(g_app.snapshot.size());
        for (const auto& kv : g_app.snapshot) all.push_back(&kv.second);
    }
    std::vector<const Quote*> filtered;
    for (const Quote* q : all) {
        bool ok = true;
        for (int c = 0; c < NCOLS; c++) {
            if (!wd->cfg.cols_visible[c]) continue;
            const ColFilter& f = wd->cfg.filters[c];
            if (f.kind == F_NONE) continue;
            std::string v = quote_col(*q, wd->cfg.filter_keys[c].c_str());
            double num = quote_num(*q, wd->cfg.filter_keys[c].c_str());
            bool pass;
            switch (f.kind) {
            case F_ALPHA:
                pass = f.values.empty() ||
                       std::find(f.values.begin(), f.values.end(), v) != f.values.end();
                break;
            case F_GREATER: pass = num > f.n1; break;
            case F_LESS: pass = num < f.n1; break;
            case F_BETWEEN: pass = num >= f.n1 && num <= f.n2; break;
            case F_REGEX: {
                if (f.pattern.empty()) { pass = true; break; }
                std::string sv = v, pat = f.pattern;
                if (f.ignore_case) {
                    std::transform(sv.begin(), sv.end(), sv.begin(), ::tolower);
                    std::transform(pat.begin(), pat.end(), pat.begin(), ::tolower);
                }
                pass = sv.find(pat) != std::string::npos;
                break;
            }
            default: pass = true;
            }
            if (!pass) { ok = false; break; }
        }
        if (ok) filtered.push_back(q);
    }
    if (wd->cfg.sort_col >= 0) {
        int col = wd->cfg.sort_col;
        bool desc = wd->cfg.sort_desc;
        std::stable_sort(filtered.begin(), filtered.end(),
                         [col, desc](const Quote* a, const Quote* b) {
                             return row_less(*a, *b, col, desc);
                         });
    }
    {
        std::lock_guard<std::mutex> lock(wd->rows_mtx);
        wd->rows = std::move(filtered);
    }
}

// 缁活亣锛濈悰銊︾壐(閼奉亞韬? 姒涙垹鎭弽?+ 閻忕増顬块棆?
static void paint_table(HWND hwnd, WinData* wd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;

    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, W, H);
    HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
    SelectObject(mem, wd->font);

    // 閼冲本娅?
    HBRUSH white = (HBRUSH)GetStockObject(WHITE_BRUSH);
    FillRect(mem, &rc, white);

    const int ROW_H = 19;
    const int HDR_H = 20;

    // 鐟峰牏鐣婚崣顖濐洶濞嗗嫪缍?x
    int xpos[NCOLS + 1];
    xpos[0] = 0;
    int nvis = 0;
    int vis_idx[NCOLS];
    for (int c = 0; c < NCOLS; c++) {
        if (wd->cfg.cols_visible[c]) {
            vis_idx[nvis++] = c;
            xpos[nvis] = xpos[nvis - 1] + COLS[c].width;
        }
    }
    int table_w = xpos[nvis];

    // 濡瑩鐗?
    RECT hr = {0, 0, max(table_w, W), HDR_H};
    HBRUSH hdr_brush = CreateSolidBrush(RGB(0xA0, 0xA0, 0xA0));
    FillRect(mem, &hr, hdr_brush);
    DeleteObject(hdr_brush);
    SelectObject(mem, wd->header_font);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, RGB(0, 0, 0));
    for (int i = 0; i < nvis; i++) {
        int c = vis_idx[i];
        RECT tr = {xpos[i] - wd->cfg.scroll_x, 0, xpos[i + 1] - wd->cfg.scroll_x, HDR_H};
        std::string text = COLS[c].header;
        if (wd->cfg.sort_col == c) text += wd->cfg.sort_desc ? " \xE2\x96\xBC" : " \xE2\x96\xB2";
        int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
        std::wstring w(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &w[0], n);
        DrawTextW(mem, w.c_str(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    // 鐠╁洦鏋￠崚?
    std::vector<const Quote*> rows;
    {
        std::lock_guard<std::mutex> lock(wd->rows_mtx);
        rows = wd->rows;
    }
    SetTextColor(mem, RGB(0, 0, 0));
    int first = wd->cfg.scroll_y;
    int max_rows = (H - HDR_H) / ROW_H;
    for (int r = first; r < (int)rows.size() && r < first + max_rows; r++) {
        int y = HDR_H + (r - first) * ROW_H;
        RECT rowrc = {0, y, max(table_w, W), y + ROW_H};
        if (r == wd->cfg.sel_row) {
            HBRUSH sel = CreateSolidBrush(RGB(51, 153, 255));
            FillRect(mem, &rowrc, sel);
            DeleteObject(sel);
            SetTextColor(mem, RGB(255, 255, 255));
        } else {
            SetTextColor(mem, RGB(0, 0, 0));
        }
        const Quote& q = *rows[r];
        for (int i = 0; i < nvis; i++) {
            int c = vis_idx[i];
            std::string text = cell_text(q, c);
            int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &w[0], n);
            RECT tr = {xpos[i] - wd->cfg.scroll_x + 4, y,
                       xpos[i + 1] - wd->cfg.scroll_x - 4, y + ROW_H};
            UINT fmt = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
            if (COLS[c].align == 0) fmt |= DT_LEFT;
            else if (COLS[c].align == 1) fmt |= DT_CENTER;
            else fmt |= DT_RIGHT;
            DrawTextW(mem, w.c_str(), -1, &tr, fmt);
        }
    }

    // 缂嶅弶鐗哥欢?姒涙垹绐楃欢? 濮?閻?
    HPEN grid_pen = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    HGDIOBJ old_pen = SelectObject(mem, grid_pen);
    // 濮樻潙閽╃欢?
    for (int r = 0; r <= max_rows; r++) {
        int y = HDR_H + r * ROW_H;
        MoveToEx(mem, 0, y, nullptr);
        LineTo(mem, max(table_w, W), y);
    }
    // 閸ㄥ倻娲跨欢?濞嗗嫪缍呴崚鍡涙 + 濡瑩鐗犻崚鍡涙)
    for (int i = 0; i <= nvis; i++) {
        int x = xpos[i] - wd->cfg.scroll_x;
        MoveToEx(mem, x, 0, nullptr);
        LineTo(mem, x, HDR_H + max_rows * ROW_H);
    }
    // 濡瑩鐗犳惔鏇㈠劥缁?
    MoveToEx(mem, 0, HDR_H, nullptr);
    LineTo(mem, max(table_w, W), HDR_H);
    SelectObject(mem, old_pen);
    DeleteObject(grid_pen);

    BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static int header_hit(WinData* wd, int x) {
    int acc = 0;
    for (int c = 0; c < NCOLS; c++) {
        if (!wd->cfg.cols_visible[c]) continue;
        if (x >= acc && x < acc + COLS[c].width) return c;
        acc += COLS[c].width;
    }
    return -1;
}

static void update_scrollbars(HWND hwnd, WinData* wd) {
    std::vector<const Quote*> rows;
    { std::lock_guard<std::mutex> lock(wd->rows_mtx); rows = wd->rows; }
    RECT rc;
    GetClientRect(hwnd, &rc);
    const int ROW_H = 19, HDR_H = 20;
    int max_rows = (rc.bottom - HDR_H) / ROW_H;
    int total = (int)rows.size();
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = max(total - 1, 0);
    si.nPage = max_rows;
    si.nPos = min(wd->cfg.scroll_y, si.nMax);
    SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
    wd->cfg.scroll_y = si.nPos;
    // 濮樻潙閽?7 濞嗗嫮闄勭€殿剛纾?439,鐟曟牜鐛ョ敮姝岀Т闁?缁ㄢ€冲: 妞ゎ垳銇氭担鍡曠瑝鐢摜鏁?
    int table_w = 0;
    for (int c = 0; c < NCOLS; c++)
        if (wd->cfg.cols_visible[c]) table_w += COLS[c].width;
    si.nMax = max(table_w - rc.right, 0);
    si.nPage = rc.right;
    si.nPos = min(wd->cfg.scroll_x, si.nMax);
    SetScrollInfo(hwnd, SB_HORZ, &si, TRUE);
    wd->cfg.scroll_x = si.nPos;
}

static void open_order_dialog(HWND parent, const Quote& q) {
    static OrderDlgCtx ctx;
    ctx.quote = q;
    ctx.route_idx = (q.side == "S") ? 1 : 0;
    DialogBoxParamW(g_hinst, nullptr, parent, (DLGPROC)order_dlg_proc, (LPARAM)&ctx);
}

static void export_csv(HWND parent, WinData* wd) {
    wchar_t path[MAX_PATH] = L"ImbalanceData.csv";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = parent;
    ofn.lpstrFilter = L"ImbalanceData (*.csv)\0*.csv\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&ofn)) return;
    FILE* f = nullptr;
    _wfopen_s(&f, path, L"w, ccs=UTF-8");
    if (!f) return;
    fwprintf(f, L"\xFEFF");
    for (int i = 0; i < NCOLS; i++) {
        if (!wd->cfg.cols_visible[i]) continue;
        int n = MultiByteToWideChar(CP_UTF8, 0, COLS[i].header, -1, nullptr, 0);
        std::wstring w(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, COLS[i].header, -1, &w[0], n);
        fwprintf(f, L"%s%s", w.c_str(), (i == NCOLS - 1) ? L"\n" : L",");
    }
    std::vector<const Quote*> rows;
    { std::lock_guard<std::mutex> lock(wd->rows_mtx); rows = wd->rows; }
    for (const Quote* q : rows) {
        for (int i = 0; i < NCOLS; i++) {
            if (!wd->cfg.cols_visible[i]) continue;
            std::string s = cell_text(*q, i);
            int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
            fwprintf(f, L"%s%s", w.c_str(), (i == NCOLS - 1) ? L"\n" : L",");
        }
    }
    fclose(f);
}

static void show_header_menu(HWND hwnd, WinData* wd, int col, POINT pt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Filter This Column...");
    AppendMenuW(menu, MF_STRING, 2, L"Customize...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3, L"New Window");
    AppendMenuW(menu, MF_STRING, 4, L"Export CSV");
    AppendMenuW(menu, MF_STRING, 5, L"Clear Table");
    SetWindowLongPtrW(hwnd, GWLP_USERDATA + 8, col);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) {
        // 闁孩鐑ょ亸宥堚攳濡?缁ㄢ€冲: 瑜板牆鍤?MessageBox 閹绘劗銇?+ 閻劍顬块棆顓炲礁闁搁潧鍨悙娲悍濠电偓鐟掓担?
        DialogBoxParamW(g_hinst, nullptr, hwnd, (DLGPROC)filter_dlg_proc, (LPARAM)wd);
    } else if (cmd == 2) {
        MessageBoxW(hwnd, L"Customize: columns/filters (鐟曞顬块棆顓炲礁闁?Filter)", L"Imbalance Locator", MB_OK);
    } else if (cmd == 3) {
        // New Window
        HWND w2 = CreateWindowExW(0, MAIN_CLASS, L"", WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 800, 500,
                                  nullptr, nullptr, g_hinst, nullptr);
        ShowWindow(w2, SW_SHOW);
    } else if (cmd == 4) {
        export_csv(hwnd, wd);
    } else if (cmd == 5) {
        std::lock_guard<std::mutex> lock(g_app.snap_mtx);
        { std::lock_guard<std::mutex> lk(g_app.snap_mtx); g_app.snapshot.clear(); }
        rebuild_rows(wd);
        InvalidateRect(hwnd, nullptr, TRUE);
    }
}

static void show_row_menu(HWND hwnd, WinData* wd, int row, POINT pt) {
    std::vector<const Quote*> rows;
    { std::lock_guard<std::mutex> lock(wd->rows_mtx); rows = wd->rows; }
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Place Order...");
    AppendMenuW(menu, MF_STRING, 2, L"Copy Symbol");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3, L"Customize...");
    AppendMenuW(menu, MF_STRING, 4, L"Export CSV");
    AppendMenuW(menu, MF_STRING, 5, L"Clear Table");
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (row < 0 || row >= (int)rows.size()) return;
    Quote q = *rows[row];
    if (cmd == 1) {
        open_order_dialog(hwnd, q);
    } else if (cmd == 2) {
        if (OpenClipboard(hwnd)) {
            EmptyClipboard();
            int n = MultiByteToWideChar(CP_UTF8, 0, q.symbol.c_str(), -1, nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, q.symbol.c_str(), -1, &w[0], n);
            HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
            memcpy(GlobalLock(hg), w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(hg);
            SetClipboardData(CF_UNICODETEXT, hg);
            CloseClipboard();
        }
    } else if (cmd == 4) {
        export_csv(hwnd, wd);
    } else if (cmd == 5) {
        std::lock_guard<std::mutex> lock(g_app.snap_mtx);
        { std::lock_guard<std::mutex> lk(g_app.snap_mtx); g_app.snapshot.clear(); }
        rebuild_rows(wd);
        InvalidateRect(hwnd, nullptr, TRUE);
    }
}

static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* wd = (WinData*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE: {
        wd = new WinData();
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)wd);
        wd->cfg.instance_no = ++g_app.win_counter;
        wd->font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        wd->header_font = wd->font;
        wd->icon = make_icon();
        {
            std::lock_guard<std::mutex> lock(g_app.windows_mtx);
            g_app.windows.push_back(hwnd);
        }
        std::wstring title = L"Imbalance Locator";
        if (!g_cfg.title_prefix.empty()) {
            int n = MultiByteToWideChar(CP_UTF8, 0, g_cfg.title_prefix.c_str(), -1, nullptr, 0);
            std::wstring p(n - 1, 0);   // 娑撳秴鎯堢亸?NUL,闁灝鍘ゆ稉鍙夊复閹搭亝鏌?
            MultiByteToWideChar(CP_UTF8, 0, g_cfg.title_prefix.c_str(), n - 1, &p[0], n - 1);
            title = p + L" " + title;
        }
        wchar_t buf[128];
        swprintf_s(buf, L"%s (%d)", title.c_str(), wd->cfg.instance_no);
        SetWindowTextW(hwnd, buf);
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)wd->icon);
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)wd->icon);
        SetTimer(hwnd, 1, 500, nullptr);
        return TRUE;
    }
    case WM_CREATE:
        return 0;
    case WM_TIMER:
        rebuild_rows(wd);
        update_scrollbars(hwnd, wd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_PAINT:
        paint_table(hwnd, wd);
        return 0;
    case WM_SIZE:
        update_scrollbars(hwnd, wd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos--; break;
        case SB_LINEDOWN: pos++; break;
        case SB_PAGEUP: pos -= si.nPage; break;
        case SB_PAGEDOWN: pos += si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        pos = max(0, min(pos, si.nMax));
        wd->cfg.scroll_y = pos;
        SetScrollPos(hwnd, SB_VERT, pos, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_HSCROLL: {
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_HORZ, &si);
        int pos = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINELEFT: pos -= 10; break;
        case SB_LINERIGHT: pos += 10; break;
        case SB_PAGELEFT: pos -= si.nPage; break;
        case SB_PAGERIGHT: pos += si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        pos = max(0, min(pos, si.nMax));
        wd->cfg.scroll_x = pos;
        SetScrollPos(hwnd, SB_HORZ, pos, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
        wd->cfg.scroll_y = max(0, wd->cfg.scroll_y - delta * 3);
        update_scrollbars(hwnd, wd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const int HDR_H = 20, ROW_H = 19;
        if (y < HDR_H) {
            int col = header_hit(wd, x);
            if (col >= 0) {
                if (wd->cfg.sort_col == col) wd->cfg.sort_desc = !wd->cfg.sort_desc;
                else { wd->cfg.sort_col = col; wd->cfg.sort_desc = false; }
                rebuild_rows(wd);
                InvalidateRect(hwnd, nullptr, TRUE);
            }
        } else {
            int row = wd->cfg.scroll_y + (y - HDR_H) / ROW_H;
            std::vector<const Quote*> rows;
            { std::lock_guard<std::mutex> lock(wd->rows_mtx); rows = wd->rows; }
            if (row >= 0 && row < (int)rows.size()) {
                wd->cfg.sel_row = row;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }
    case WM_RBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const int HDR_H = 20, ROW_H = 19;
        POINT pt{x, y};
        ClientToScreen(hwnd, &pt);
        if (y < HDR_H) {
            int col = header_hit(wd, x);
            if (col >= 0) show_header_menu(hwnd, wd, col, pt);
        } else {
            int row = wd->cfg.scroll_y + (y - HDR_H) / ROW_H;
            show_row_menu(hwnd, wd, row, pt);
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: {
        {
            std::lock_guard<std::mutex> lock(g_app.windows_mtx);
            g_app.windows.erase(std::remove(g_app.windows.begin(), g_app.windows.end(), hwnd),
                                g_app.windows.end());
        }
        if (g_app.windows.empty()) PostQuitMessage(0);
        return 0;
    }
    case WM_NCDESTROY:
        if (wd) { delete wd; SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- 闁孩鐑ょ亸宥堚攳濡?缁ㄢ剝妲楅悧? ----------------
static HWND g_fd_kind = nullptr, g_fd_value = nullptr, g_fd_value2 = nullptr, g_fd_list = nullptr;
static FilterDlgCtx g_fd_ctx;

static LRESULT CALLBACK filter_dlg_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        g_fd_ctx.win = (WinData*)lp;
        g_fd_ctx.col = (int)GetWindowLongPtrW(GetParent(dlg), GWLP_USERDATA + 8);
        if (g_fd_ctx.col < 0) g_fd_ctx.col = 0;
        SetWindowTextW(dlg, L"Filter");
        int y = 10;
        HWND lbl = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                   10, y, 260, 20, dlg, nullptr, nullptr, nullptr);
        {
            int n = MultiByteToWideChar(CP_UTF8, 0, COLS[g_fd_ctx.col].header, -1, nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, COLS[g_fd_ctx.col].header, -1, &w[0], n);
            SetWindowTextW(lbl, (L"Column: " + w).c_str());
        }
        y += 26;
        g_fd_kind = CreateWindowExW(WS_EX_CLIENTEDGE, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE |
                                    CBS_DROPDOWNLIST, 10, y, 260, 200, dlg, nullptr, nullptr, nullptr);
        const wchar_t* kinds[] = {L"Discrete values", L"Numeric >", L"Numeric <",
                                  L"Numeric between", L"Regular expression", L"No filter"};
        for (const wchar_t* k : kinds) SendMessageW(g_fd_kind, CB_ADDSTRING, 0, (LPARAM)k);
        SendMessageW(g_fd_kind, CB_SETCURSEL, 0, 0);
        y += 30;
        g_fd_list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE |
                                    LBS_MULTIPLESEL | WS_VSCROLL, 10, y, 260, 130,
                                    dlg, nullptr, nullptr, nullptr);
        // 婵夘偄鍙嗛梿銏℃殠閸?
        std::unordered_set<std::string> vals;
        {
            std::lock_guard<std::mutex> lock(g_app.snap_mtx);
            for (const auto& kv : g_app.snapshot)
                vals.insert(quote_col(kv.second, g_fd_ctx.win->cfg.filter_keys[g_fd_ctx.col].c_str()));
        }
        std::vector<std::string> sorted(vals.begin(), vals.end());
        std::sort(sorted.begin(), sorted.end());
        for (const std::string& v : sorted) {
            int n = MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, &w[0], n);
            SendMessageW(g_fd_list, LB_ADDSTRING, 0, (LPARAM)w.c_str());
        }
        y += 140;
        g_fd_value = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE,
                                     10, y, 125, 22, dlg, nullptr, nullptr, nullptr);
        g_fd_value2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE,
                                      145, y, 125, 22, dlg, nullptr, nullptr, nullptr);
        ShowWindow(g_fd_value, SW_HIDE);
        ShowWindow(g_fd_value2, SW_HIDE);
        y += 32;
        HWND ok = CreateWindowExW(0, L"BUTTON", L"Apply", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  10, y, 120, 24, dlg, nullptr, nullptr, nullptr);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                      150, y, 120, 24, dlg, nullptr, nullptr, nullptr);
        RECT rc{0, 0, 290, y + 36};
        AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
        SetWindowPos(dlg, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == BN_CLICKED) {
            char cls[16];
            GetClassNameA((HWND)lp, cls, sizeof(cls));
            if (strcmp(cls, "Button") == 0) {
                char txt[16] = {0};
                GetWindowTextA((HWND)lp, txt, sizeof(txt));
                if (strcmp(txt, "Cancel") == 0) {
                    DestroyWindow(dlg);
                } else {
                    // Apply
                    int kind = (int)SendMessageW(g_fd_kind, CB_GETCURSEL, 0, 0);
                    ColFilter& f = g_fd_ctx.win->cfg.filters[g_fd_ctx.col];
                    if (kind == 5) {
                        f.kind = F_NONE;
                    } else if (kind == 0) {
                        f.kind = F_ALPHA;
                        f.values.clear();
                        for (int i = 0; i < SendMessageW(g_fd_list, LB_GETCOUNT, 0, 0); i++) {
                            if (SendMessageW(g_fd_list, LB_GETSEL, i, 0)) {
                                int n = SendMessageW(g_fd_list, LB_GETTEXTLEN, i, 0);
                                std::wstring w(n, 0);
                                SendMessageW(g_fd_list, LB_GETTEXT, i, (LPARAM)w.data());
                                int m = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1,
                                                            nullptr, 0, nullptr, nullptr);
                                std::string s(m - 1, 0);
                                WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], m,
                                                    nullptr, nullptr);
                                f.values.push_back(s);
                            }
                        }
                    } else {
                        f.kind = (kind == 1) ? F_GREATER : (kind == 2) ? F_LESS : (kind == 3) ? F_BETWEEN : F_REGEX;
                        if (f.kind == F_REGEX) {
                            f.pattern = edit_text(g_fd_value);
                        } else {
                            f.n1 = atof(edit_text(g_fd_value).c_str());
                            f.n2 = atof(edit_text(g_fd_value2).c_str());
                        }
                    }
                    g_fd_ctx.win = nullptr;
                    rebuild_rows((WinData*)GetWindowLongPtrW(GetParent(dlg), GWLP_USERDATA));
                    InvalidateRect(GetParent(dlg), nullptr, TRUE);
                    DestroyWindow(dlg);
                }
            }
        } else if (HIWORD(wp) == CBN_SELCHANGE && (HWND)lp == g_fd_kind) {
            int kind = (int)SendMessageW(g_fd_kind, CB_GETCURSEL, 0, 0);
            ShowWindow(g_fd_list, kind == 0 ? SW_SHOW : SW_HIDE);
            ShowWindow(g_fd_value, (kind >= 1 && kind <= 4) ? SW_SHOW : SW_HIDE);
            ShowWindow(g_fd_value2, kind == 3 ? SW_SHOW : SW_HIDE);
        }
        return TRUE;
    case WM_CLOSE:
        DestroyWindow(dlg);
        return TRUE;
    }
    return DefWindowProcW(dlg, msg, wp, lp);
}

// ---------------- 瀵洘鎼搁崺鐤攽缁?----------------
// forward declarations: fired_* helpers defined later (used by UDP / snapshot threads)
static bool fired_load(std::unordered_set<std::string>& fired);

// 免導出模式: recv 線程把最新饋送行緩存到這裡, feed_topn 線程取 top-N 下單
struct FeedRow {
    Quote q;
    long long ts_us = 0;
};
static std::mutex g_feed_mtx;
static std::unordered_map<std::string, FeedRow> g_feed_rows;
static HANDLE g_feed_evt = nullptr;   // 新行到達即喚醒 feed_topn (事件驅動, 無 1s 輪詢延遲)

static void recv_thread_main() {
    SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int rcv = 4 * 1024 * 1024;
    setsockopt(udp, SOL_SOCKET, SO_RCVBUF, (char*)&rcv, sizeof(rcv));
    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons((u_short)g_cfg.udp_port);
    bind_addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(udp, (sockaddr*)&bind_addr, sizeof(bind_addr)) != 0) {
        dlog("UDP bind port %d failed", g_cfg.udp_port);
        return;
    }
    dlog("listening imbalance feed on UDP %d", g_cfg.udp_port);
    char buf[65536];
    std::unordered_set<std::string> fired;
    if (!g_cfg.feed_direct && !fired_load(fired)) { closesocket(udp); return; }
    while (g_app.running.load() && !g_persistence_failed.load()) {
        int n = recv(udp, buf, sizeof(buf) - 1, 0);
        if (n <= 0) continue;
        buf[n] = 0;
        std::vector<Quote> quotes;
        parse_packet(buf, quotes);
        std::string hms = now_hms();
        {
            std::lock_guard<std::mutex> lock(g_app.snap_mtx);
            for (const Quote& q : quotes)
                g_app.snapshot[q.symbol + "|" + q.side] = q;
        }
        if (g_cfg.feed_direct) {
            // 免導出模式: 只緩存最新行(同標的後到覆蓋), 由 feed_topn 線程統一取 top-N 下單
            {
                std::lock_guard<std::mutex> lk(g_feed_mtx);
                long long ts = now_us();
                for (const Quote& q : quotes)
                    g_feed_rows[q.symbol] = FeedRow{q, ts};
            }
            if (g_feed_evt) SetEvent(g_feed_evt);   // 事件驅動喚醒, 消除輪詢延遲
            continue;
        }
        if (!in_window(hms, g_cfg.window)) continue;
        for (const Quote& q : quotes) {
            if (q.side != "B" && q.side != "S") continue;   // N 側(無方向)绝不下单
            if (q.size < g_cfg.min_size) continue;
            if (!g_cfg.side.empty() && q.side != g_cfg.side) continue;
            double px = q.auc_px > 0 ? q.auc_px : q.cont_px;
            if (px < g_cfg.price_min || px > g_cfg.price_max) continue;
            if (fired.count(q.symbol)) continue;
            fired.insert(q.symbol);
            OrderRequest r;
            r.symbol = q.symbol;
            r.side = q.side == "S" ? "Sell" : "Buy";
            r.price = apply_cushion(px, q.side != "S");   // 與快照/CIRC 路徑一致: 套用價格緩衝
            r.size = g_cfg.shares;
            r.t0_us = now_us();
            QueuePushResult pushed = g_app.queue.push_persisted(r);
            if (pushed == QueuePushResult::full) {
                fired.erase(q.symbol);
                dlog("queue full, drop %s (re-armed)", q.symbol.c_str());
            } else if (pushed == QueuePushResult::persistence_error) break;
        }
    }
    closesocket(udp);
}

// ---------------- 鐠虹喖姣冮崢鐔哄鐟曟牜鐛ュΟ鈥崇础: UI Automation 鐠佲偓閸欐牜顕為柆绋跨乏閻ㄥ嫬褰茬憰瀣灙 --------------
// Qt 鐞涖劍鐗搁崣顏呮瘹闂囧眰鈧瞼娲伴崜宥呭讲鐟曞鈧秶娈戦崚?-> 娴ｇ姴婀崢鐔哄鐟佲€冲礁闁哥數顕為柆? 闁瑨锛佺拋鈧崚鎵畱鐏忚鲸妲哥弧鈺呬紩缁叉劖鐏?

static const long CTID_TABLE = 50036;   // UIA_TableControlTypeId
static const long CTID_DATAITEM = 50029;
static const long CTID_LISTITEM = 50007;
static const long CTID_CUSTOM = 50025;

static std::wstring bstr_to_w2(BSTR b) {
    return b ? std::wstring(b, SysStringLen(b)) : std::wstring();
}

static std::string w_to_utf8_2(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

struct FwRow {
    double price2 = 0;   // CntPx (for price-based lookup)
    std::string symbol;
    std::string side;
    double price = 0;
};

// 閹电偓澧嶉張澶婂斧閻?Imbalance Locator 鐟曟牜鐛?閻?UIA 濡楀矂娼板Ο?閸欘垵娉曞▎濠囨鐏炪倗绀?
static bool collect_rows_from_element(IUIAutomation* uia, IUIAutomationElement* win, std::vector<FwRow>& out);

// 閹电偓澧嶉張澶婂斧閻?Imbalance Locator 鐟曟牜鐛?瀵洘鎼搁幓鎰憼瀵?EnumWindows 閸欘垳婀呴崚?
static void find_original_windows(std::vector<HWND>& out, int instance, DWORD pair_pid) {
    struct Ctx { std::vector<HWND>* v; int inst; DWORD pid; };
    Ctx ctx{&out, instance, pair_pid};
    const size_t before = out.size();
    const BOOL complete = EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* ctx = (Ctx*)lp;
        wchar_t title[256] = {0};
        GetWindowTextW(h, title, 256);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (ctx->pid && pid != ctx->pid) return TRUE;
        // Title filter applies even when the pid is known: one PPro8 process can
        // host several tool windows and only the Locator rows are relevant.
        if (ctx->inst > 0) {
            wchar_t want[64];
            swprintf_s(want, L"Imbalance Locator (%d)", ctx->inst);
            if (wcscmp(title, want) != 0) return TRUE;
        } else {
            if (wcsncmp(title, L"Imbalance Locator", 17) != 0) return TRUE;
        }
        // 妞规鐡戦柅鑼柤閸?= ImbalanceLocator.exe
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hp) {
            wchar_t name[256] = {0};
            DWORD sz = 256;
            bool ok = false;
            if (QueryFullProcessImageNameW(hp, 0, name, &sz)) {
                const wchar_t* filename = std::wcsrchr(name, L'\\');
                ok = filename && _wcsicmp(filename + 1, L"ImbalanceLocator.exe") == 0;
            }
            CloseHandle(hp);
            if (ok) ctx->v->push_back(h);
        }
        return TRUE;
    }, (LPARAM)&ctx);
    if (!complete) out.resize(before);
}

// ================= MSAA(IAccessible)鐠佲偓閸欐牕甯悧鍫ｃ€冮弽?=================
// AccessibleObjectFromWindow 閺堝啫鐨憰鏍崶閻?WM_GETOBJECT,鐟欏摜娅?Qt 閻ㄥ嫬褰茬懛顏勬櫛閹勵煩

static std::string acc_name(IAccessible* a, long child) {
    BSTR b = nullptr;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = child;
    if (a && a->get_accName(v, &b) == S_OK && b) {
        std::string s = w_to_utf8_2(bstr_to_w2(b));
        SysFreeString(b);
        VariantClear(&v);
        return s;
    }
    VariantClear(&v);
    return "";
}

static long acc_role(IAccessible* a) {
    VARIANT v, r;
    VariantInit(&v);
    VariantInit(&r);
    v.vt = VT_I4;
    v.lVal = CHILDID_SELF;
    if (a && a->get_accRole(v, &r) == S_OK && r.vt == VT_I4) {
        long res = r.lVal;
        VariantClear(&r);
        VariantClear(&v);
        return res;
    }
    VariantClear(&r);
    VariantClear(&v);
    return 0;
}

static IAccessible* acc_child(IAccessible* a, long i) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = i;
    IDispatch* d = nullptr;
    IAccessible* c = nullptr;
    if (a && a->get_accChild(v, &d) == S_OK && d) {
        d->QueryInterface(IID_IAccessible, (void**)&c);
        d->Release();
    }
    VariantClear(&v);
    return c;
}

// 鐠佲偓閸欐牔绔撮崐瀣€冮弽鐓庡帗缁辩姷娈戦幍鈧張澶婃焾閸忓啯鐗搁弬鍥х摟(Qt: 楠炴娊瀚?row-major;Win32: 鐞?>閺?
static void read_table_cells(IAccessible* table, std::vector<std::string>& cells) {
    long n = 0;
    table->get_accChildCount(&n);
    if (n <= 0 || n > 20000) return;
    // 閸掋倖鏌楃徊鎰潗: 缁楊兛绔撮崐瀣摍閺勵垰鎯侀張顒冮煩閺堝鐡欓崗鍐(鐞涘苯顔愰崳?
    IAccessible* first = acc_child(table, 1);
    long first_kids = 0;
    if (first) {
        first->get_accChildCount(&first_kids);
        first->Release();
    }
    if (first_kids > 0) {
        // 鐞?-> 閺?
        for (long i = 1; i <= n && (long)cells.size() < 20000; i++) {
            IAccessible* row = acc_child(table, i);
            if (!row) continue;
            long m = 0;
            row->get_accChildCount(&m);
            for (long j = 1; j <= m && j <= 20; j++) {
                IAccessible* cell = acc_child(row, j);
                if (!cell) break;
                cells.push_back(acc_name(cell, CHILDID_SELF));
                cell->Release();
            }
            row->Release();
        }
    } else {
        // 楠炴娊瀚崰顔煎帗閺?
        for (long i = 1; i <= n && (long)cells.size() < 20000; i++) {
            IAccessible* cell = acc_child(table, i);
            if (!cell) continue;
            cells.push_back(acc_name(cell, CHILDID_SELF));
            cell->Release();
        }
    }
}

// BFS 閹垫崘銆冮弽鑹邦潡閼规彃鍘撶槐?
static void collect_msaa_rows(HWND hwnd, std::vector<FwRow>& out, IUIAutomation* uia) {
    // 鐟欏摜娅?Qt 閸欘垵铆閸熷繑鈧? 閸忓牏娅?WM_GETOBJECT(OBJID_CLIENT 閼?UiaRootObjectId)
    DWORD_PTR ret = 0;
    SendMessageTimeoutA(hwnd, WM_GETOBJECT, 0, OBJID_CLIENT, SMTO_ABORTIFHUNG, 500, &ret);
    SendMessageTimeoutA(hwnd, WM_GETOBJECT, 0xFFFFFF00 /*UiaRootObjectId*/, 0,
                        SMTO_ABORTIFHUNG, 500, &ret);

    // 鐟风儤鏌? UIA FindAll 閸忋劍眉鏉炲鍔?娑撯偓濞嗏€虫嚑閸?閻掞繝鈧劕鍘撶槐鐘卞敩閻炲棝浜跺?
    {
        static bool dumped = false;
        IUIAutomationElement* elroot = nullptr;
        if (!dumped && SUCCEEDED(uia->ElementFromHandle(hwnd, &elroot)) && elroot) {
            dumped = true;
            IUIAutomationCondition* tc = nullptr;
            if (SUCCEEDED(uia->CreateTrueCondition(&tc)) && tc) {
                IUIAutomationElementArray* arr = nullptr;
                HRESULT hr = elroot->FindAll(TreeScope_Descendants, tc, &arr);
                tc->Release();
                if (SUCCEEDED(hr) && arr) {
                    int len = 0;
                    arr->get_Length(&len);
                    dlog("follow-window: FindAll %d descendants", len);
                    for (int i = 0; i < len && i < 150; i++) {
                        IUIAutomationElement* e = nullptr;
                        if (FAILED(arr->GetElement(i, &e)) || !e) continue;
                        CONTROLTYPEID t = 0;
                        BSTR nm = nullptr;
                        e->get_CurrentControlType(&t);
                        e->get_CurrentName(&nm);
                        std::string n = w_to_utf8_2(bstr_to_w2(nm));
                        SysFreeString(nm);
                        if (n.size() > 45) n = n.substr(0, 45);
                        dlog("  el#%d type=%ld '%s'", i, (long)t, n.c_str());
                        e->Release();
                    }
                    arr->Release();
                } else {
                    dlog("follow-window: FindAll failed hr=0x%X", (unsigned)hr);
                }
            }
            elroot->Release();
        }
    }

    IAccessible* root = nullptr;
    if (AccessibleObjectFromWindow(hwnd, OBJID_CLIENT, IID_IAccessible, (void**)&root) != S_OK || !root)
        return;
    long root_kids = 0;
    root->get_accChildCount(&root_kids);
    static bool dumped_msaa = false;
    if (!dumped_msaa) {
        dumped_msaa = true;
        dlog("follow-window: MSAA root role=%ld children=%ld", acc_role(root), root_kids);
    }
    std::vector<IAccessible*> queue;
    queue.push_back(root);
    static bool dumped = false;
    int scanned = 0;
    for (size_t idx = 0; idx < queue.size() && idx < 300; idx++) {
        IAccessible* el = queue[idx];
        long role = acc_role(el);
        if (role == ROLE_SYSTEM_TABLE || role == ROLE_SYSTEM_OUTLINE) {
            std::vector<std::string> cells;
            read_table_cells(el, cells);
            if (!dumped) {
                dumped = true;
                dlog("follow-window: MSAA table found, role=%ld cells=%d", role, (int)cells.size());
            }
            // 濮?7 閸婂鏌堥崗鍐╃壐 = 娑撯偓閸?Sym, Side, Size, AucPx, CntPx, PV, Src)
            const int NCOL = 7;
            for (size_t i = 0; i + 4 <= cells.size(); i += NCOL) {
                const std::string& sym = cells[i];
                if (sym.empty()) continue;
                FwRow r;
                r.symbol = sym;
                r.side = cells[i + 1];
                double p = 0;
                if (cells[i + 3] != "-" && !cells[i + 3].empty()) p = atof(cells[i + 3].c_str());
                if (p <= 0 && i + 5 <= cells.size() && cells[i + 4] != "-" && !cells[i + 4].empty())
                    p = atof(cells[i + 4].c_str());
                r.price = p;
                out.push_back(r);
            }
            for (auto* e : queue) e->Release();
            return;
        }
        if (role == ROLE_SYSTEM_LIST) {
            // 閸欘垵鍏橀弰顖氶挬闁额亣銆冮弽? 鐠佲偓閸戝搫鍟€閹?7 閺嶅ジ顭寸拃?
            std::vector<std::string> cells;
            read_table_cells(el, cells);
            if (cells.size() >= 7 && cells.size() % 7 == 0) {
                const int NCOL = 7;
                for (size_t i = 0; i + 4 <= cells.size(); i += NCOL) {
                    const std::string& sym = cells[i];
                    if (sym.empty()) continue;
                    FwRow r;
                    r.symbol = sym;
                    r.side = cells[i + 1];
                    double p = 0;
                    if (cells[i + 3] != "-" && !cells[i + 3].empty()) p = atof(cells[i + 3].c_str());
                    if (p <= 0 && i + 5 <= cells.size() && cells[i + 4] != "-" && !cells[i + 4].empty())
                        p = atof(cells[i + 4].c_str());
                    r.price = p;
                    out.push_back(r);
                }
                for (auto* e : queue) e->Release();
                return;
            }
        }
        // 鐏炴洟鏋婄€涙劕鍘撶槐?
        long n = 0;
        el->get_accChildCount(&n);
        if (n > 0 && n < 200) {
            for (long i = 1; i <= n; i++) {
                IAccessible* c = acc_child(el, i);
                if (c) {
                    queue.push_back(c);
                    scanned++;
                }
            }
        }
    }
    if (!dumped) {
        dumped = true;
        dlog("follow-window: MSAA scanned %d elements, no table found", scanned);
    }
    for (auto* e : queue) e->Release();
}

static void collect_all_original_rows(IUIAutomation* uia, std::vector<FwRow>& out) {
    // 瀹稿弶鏁奸悽?EnumWindows + ElementFromHandle 閻ㄥ嫮娲块柅锝堢熅瀵?鐟?follow_window_thread_main)
    (void)uia;
    (void)out;
}

// 閺€鍫曟肠娑撯偓閸婂顩荤粣妤€鍘撶槐鐘辫厬閹碘偓閺堝褰茬憰瀣灙: symbol / side / price
static bool collect_rows_from_element(IUIAutomation* uia, IUIAutomationElement* win, std::vector<FwRow>& out) {
    static bool no_table_noted = false;
    // 閻?FindFirst 濮婃繀娆㈤幖婊呭偍閻╁瓨甯寸€规矮缍呯悰銊︾壐(閹兼粎鍌ㄩ崷?provider 闁尙鈻奸崗褍鐓肩悰?
    // 闁灝鍘ら柅鎰帗缁辩姳鍞悶鍡涗憾濮濈兘鈧姵鍨氶惃鍕紘濠с垹鍤?
    static const long TRY_TYPES[] = {CTID_TABLE, 50028 /*DataGrid*/, 50023 /*Tree*/,
                                     50008 /*List*/};
    IUIAutomationElement* table = nullptr;
    for (long tt : TRY_TYPES) {
        VARIANT var;
        var.vt = VT_I4;
        var.lVal = tt;
        IUIAutomationCondition* cond = nullptr;
        if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, var, &cond)) && cond) {
            HRESULT hr = win->FindFirst(TreeScope_Descendants, cond, &table);
            cond->Release();
            if (SUCCEEDED(hr) && table) {
                no_table_noted = false;
                static long last_container = -2;
                if (tt != last_container) {
                    last_container = tt;
                    dlog("follow-window: found container type=%ld", tt);
                }
                break;
            }
        }
    }
    if (!table) {
        static bool dumped = false;
        if (!dumped) {
            dumped = true;
            // 鐟风儤鏌? 閸掓鍤憰鏍崶閻ㄥ嫮娲块幒銉ョ摍閸忓啰绀屾い鐐茬€?閸嶅懍绔村▎?
            IUIAutomationTreeWalker* cw = nullptr;
            if (SUCCEEDED(uia->get_ControlViewWalker(&cw)) && cw) {
                IUIAutomationElement* child = nullptr;
                int i = 0;
                if (SUCCEEDED(cw->GetFirstChildElement(win, &child)) && child) {
                    do {
                        CONTROLTYPEID t = 0;
                        BSTR nm = nullptr;
                        child->get_CurrentControlType(&t);
                        child->get_CurrentName(&nm);
                        std::string n = w_to_utf8_2(bstr_to_w2(nm));
                        SysFreeString(nm);
                        if (n.size() > 40) n = n.substr(0, 40);
                        dlog("  child #%d type=%ld '%s'", i++, (long)t, n.c_str());
                        IUIAutomationElement* next = nullptr;
                        cw->GetNextSiblingElement(child, &next);
                        child->Release();
                        child = next;
                    } while (child && i < 30);
                }
                cw->Release();
            }
        }
        if (!no_table_noted) {
            no_table_noted = true;
            dlog("follow-window: no Table element found");
        }
        return false;
    }

    IUIAutomationTreeWalker* cw = nullptr;
    if (FAILED(uia->get_ControlViewWalker(&cw)) || !cw) { table->Release(); return false; }

    // 鐟风儤鏌? 鏉炲鍔滅€圭懓娅掗惃鍕纯閹恒儱鐡欓崗鍐(閸嶅懍绔村▎?
    {
        static bool dumped = false;
        if (!dumped) {
            dumped = true;
            IUIAutomationElement* c0 = nullptr;
            int i = 0;
            if (SUCCEEDED(cw->GetFirstChildElement(table, &c0)) && c0) {
                do {
                    CONTROLTYPEID t = 0;
                    BSTR nm = nullptr;
                    c0->get_CurrentControlType(&t);
                    c0->get_CurrentName(&nm);
                    std::string n = w_to_utf8_2(bstr_to_w2(nm));
                    SysFreeString(nm);
                    if (n.size() > 40) n = n.substr(0, 40);
                    dlog("  container-child #%d type=%ld '%s'", i++, (long)t, n.c_str());
                    IUIAutomationElement* next = nullptr;
                    cw->GetNextSiblingElement(c0, &next);
                    c0->Release();
                    c0 = next;
                } while (c0 && i < 40);
            }
        }
    }

    // 閺€鍫曟肠鐞涖劍鐗搁惃鍕閺堝鎲犵€涙劖鏋冪€?娓氭繂绨?: Qt 鐞涖劍鐗?= 楠炴娊瀚崰顔煎帗閺? Win32 = 鐞?>閺?
    std::vector<std::string> cells;
    std::vector<IUIAutomationElement*> pending;
    IUIAutomationElement* child = nullptr;
    if (SUCCEEDED(cw->GetFirstChildElement(table, &child)) && child) {
        do {
            pending.push_back(child);
            IUIAutomationElement* next = nullptr;
            cw->GetNextSiblingElement(child, &next);
            child->Release();
            child = next;
        } while (child);
    }
    for (IUIAutomationElement* row : pending) {
        CONTROLTYPEID rt = 0;
        row->get_CurrentControlType(&rt);
        long t = (long)rt;
        if (t != CTID_DATAITEM && t != CTID_LISTITEM && t != CTID_CUSTOM) {
            // 閸欘垵鍏橀惄瀛樺复閺勵垰鏌堥崗鍐╃壐(Qt 楠炴娊瀚?
            BSTR name = nullptr;
            row->get_CurrentName(&name);
            cells.push_back(w_to_utf8_2(bstr_to_w2(name)));
            SysFreeString(name);
            continue;
        }
        // 鐞涘苯鍘撶槐? 閸欐牕鍙剧€涙劕鏌堥崗鍐╃壐
        std::vector<std::string> row_cells;
        IUIAutomationElement* cell = nullptr;
        if (SUCCEEDED(cw->GetFirstChildElement(row, &cell)) && cell) {
            do {
                BSTR name = nullptr;
                cell->get_CurrentName(&name);
                row_cells.push_back(w_to_utf8_2(bstr_to_w2(name)));
                SysFreeString(name);
                IUIAutomationElement* next = nullptr;
                cw->GetNextSiblingElement(cell, &next);
                cell->Release();
                cell = next;
            } while (cell && row_cells.size() < 8);
        }
        if (!row_cells.empty()) cells.insert(cells.end(), row_cells.begin(), row_cells.end());
    }
    for (auto* e : pending) e->Release();
    cw->Release();
    table->Release();

    static int last_cells = -1;
    if ((int)cells.size() != last_cells) {
        last_cells = (int)cells.size();
        dlog("follow-window: cells=%d rows=%d", (int)cells.size(), (int)out.size());
    }
    // 濮?7 閸婂鏌堥崗鍐╃壐 = 娑撯偓閸?Sym, Side, Size, AucPx, CntPx, PV, Src)
    const int NCOL = 7;
    for (size_t i = 0; i + 4 <= cells.size(); i += NCOL) {
        const std::string& sym = cells[i];
        if (sym.empty()) continue;
        FwRow r;
        r.symbol = sym;
        r.side = cells[i + 1];
        double p = 0;
        if (cells[i + 3] != "-" && !cells[i + 3].empty()) p = atof(cells[i + 3].c_str());
        if (p <= 0 && i + 5 <= cells.size() && cells[i + 4] != "-" && !cells[i + 4].empty())
            p = atof(cells[i + 4].c_str());
        r.price = p;
        out.push_back(r);
    }
    // A container with no cells is not a table: report failure instead of an
    // "empty filter", otherwise a wrong container would clear the whitelist.
    return !cells.empty();
}

// ---------------- whitelist from the Locator table (UIA, ~250ms) ----------------
// The CSV export is driven by modal dialogs and only refreshes every
// --export-interval seconds. Reading the Locator table through UIA lets the
// filtered set drive the whitelist in near real time; the CSV stays the fallback.
static void whitelist_uia_thread_main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* uia = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IUIAutomation), (void**)&uia)) || !uia) {
        dlog("wl-uia: init failed, csv whitelist stays authoritative");
        CoUninitialize();
        return;
    }
    dlog("wl-uia: refresh every %dms (pid=%d inst=%d), csv is the fallback",
         g_cfg.whitelist_uia_ms, g_cfg.follow_pid, g_cfg.follow_instance);
    std::unordered_set<std::string> last;
    int empty_runs = 0;
    bool have_set = false;
    while (g_app.running.load()) {
        std::vector<FwRow> rows;
        std::vector<HWND> wins;
        find_original_windows(wins, g_cfg.follow_instance, g_cfg.follow_pid);
        bool table_found = false;
        for (HWND h : wins) {
            IUIAutomationElement* win = nullptr;
            if (FAILED(uia->ElementFromHandle(h, &win)) || !win) continue;
            if (collect_rows_from_element(uia, win, rows)) table_found = true;
            win->Release();
        }
        std::unordered_set<std::string> syms;
        for (const FwRow& r : rows)
            if (!r.symbol.empty()) syms.insert(r.symbol);
        int csv_rows = g_csv_last_rows.load();
        if (!syms.empty()) {
            static int last_warned = -1;
            if (csv_rows > (int)syms.size() + 2 && csv_rows != last_warned) {
                last_warned = csv_rows;
                dlog("wl-uia: WARNING UIA=%d but export=%d (UIA may be partial)",
                     (int)syms.size(), csv_rows);
            }
        }
        bool apply = !syms.empty();
        if (table_found && syms.empty()) {
            if (csv_rows > 0) {
                // UIA read a container but no symbols while the export still has
                // rows: a failed read must never clear a live whitelist.
                empty_runs = 0;
                if (!g_wl_uia_stale.exchange(true))
                    dlog("wl-uia: empty read but export has %d rows, csv takes over", csv_rows);
            } else if (++empty_runs >= 3) {
                // The filter really has no rows (and the export agrees).
                apply = true;
            }
        } else {
            empty_runs = 0;
        }
        if (apply) {
            bool changed = !have_set || syms != last;
            if (changed) {
                {
                    std::lock_guard<std::mutex> lk(g_wl_mtx);
                    g_whitelist = syms;
                    g_whitelist_ready = true;
                    g_wl_ver.fetch_add(1, std::memory_order_release);
                }
                last = syms;
                have_set = true;
                dlog("wl-uia: whitelist %d symbols", (int)syms.size());
            }
            g_wl_uia_last_us.store(now_us());
            g_wl_uia_stale.store(false);
        } else {
            long long last_ok = g_wl_uia_last_us.load();
            if (last_ok == 0 || now_us() - last_ok > 5000000LL) {
                if (!g_wl_uia_stale.exchange(true))
                    dlog("wl-uia: no rows for 5s, csv whitelist takes over");
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(g_cfg.whitelist_uia_ms));
    }
    uia->Release();
    CoUninitialize();
}

// ---------------- whitelist from the Locator's own clipboard (Ctrl+A / Ctrl+C) ----------------
struct FreeClipboardData {
    void operator()(HGLOBAL data) const { GlobalFree(data); }
};

using ClipboardData = std::unique_ptr<std::remove_pointer_t<HGLOBAL>, FreeClipboardData>;

struct ClipboardFormatCopy {
    UINT format;
    ClipboardData data;
};

struct ClipboardBackup {
    DWORD sequence = 0;
    std::vector<ClipboardFormatCopy> formats;
};

struct CloseClipboardOnExit {
    ~CloseClipboardOnExit() { CloseClipboard(); }
};

struct ReleaseClipboardMutexOnExit {
    HANDLE mutex;
    ~ReleaseClipboardMutexOnExit() { ReleaseMutex(mutex); }
};

static bool open_clipboard_bounded(HWND window) {
    for (int i = 0; i < 6; ++i) {
        if (OpenClipboard(window)) return true;
        if (i < 5) Sleep(15);
    }
    return false;
}

// Called with the clipboard open. Do not trust a NUL beyond the allocated block.
static bool read_clipboard_text(std::wstring& out) {
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (!data) return false;
    const SIZE_T bytes = GlobalSize(data);
    if (bytes < sizeof(wchar_t) || bytes > 4 * 1024 * 1024) return false;
    const auto* text = static_cast<const wchar_t*>(GlobalLock(data));
    if (!text) return false;
    const wchar_t* end = std::wmemchr(text, L'\0', bytes / sizeof(wchar_t));
    if (end) out.assign(text, end);
    GlobalUnlock(data);
    return end != nullptr;
}

static bool supported_clipboard_format(UINT format) {
    if (format == CF_UNICODETEXT || format == CF_TEXT ||
        format == CF_OEMTEXT || format == CF_LOCALE) return true;
    // These registered formats are self-contained byte blocks. Do not replay arbitrary
    // application formats that can refer to an OLE object or the old owner process.
    if (format < 0xC000 || format > 0xFFFF) return false;
    wchar_t name[256]{};
    if (GetClipboardFormatNameW(format, name, _countof(name)) <= 0) return false;
    return std::wcscmp(name, L"HTML Format") == 0 ||
           std::wcscmp(name, L"Rich Text Format") == 0 ||
           std::wcscmp(name, L"Chromium internal source RFH token") == 0 ||
           std::wcscmp(name, L"Chromium internal source URL") == 0 ||
           std::wcscmp(name, L"Chromium Web Custom MIME Data Format") == 0 ||
           std::wcscmp(name, L"CanIncludeInClipboardHistory") == 0 ||
           std::wcscmp(name, L"CanUploadToCloudClipboard") == 0 ||
           std::wcscmp(name, L"ExcludeClipboardContentFromMonitor") == 0;
}

static const char* backup_clipboard(ClipboardBackup& backup) {
    if (!open_clipboard_bounded(nullptr)) return "clipboard is busy or could not be opened for backup";
    const CloseClipboardOnExit close;
    ClipboardBackup snapshot;
    snapshot.sequence = GetClipboardSequenceNumber();
    if (snapshot.sequence == 0) return "clipboard sequence is unavailable during backup";
    UINT format = 0;
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        format = EnumClipboardFormats(format);
        if (!format) {
            if (GetLastError() != ERROR_SUCCESS) return "clipboard formats could not be enumerated";
            break;
        }
        if (!supported_clipboard_format(format))
            return "clipboard has an unsupported format; existing data was left alone";
        if (snapshot.formats.size() >= 32) return "clipboard has too many formats to back up";
        snapshot.formats.push_back({format, {}});
    }
    SIZE_T remaining_bytes = 16 * 1024 * 1024;
    for (auto& entry : snapshot.formats) {
        const auto source = static_cast<HGLOBAL>(GetClipboardData(entry.format));
        const SIZE_T bytes = source ? GlobalSize(source) : 0;
        if (bytes == 0) return "clipboard format data could not be backed up";
        if (bytes > remaining_bytes) return "clipboard is too large to back up";
        entry.data.reset(GlobalAlloc(GMEM_MOVEABLE, bytes));
        if (!entry.data) return "clipboard backup allocation failed";
        void* target = GlobalLock(entry.data.get());
        if (!target) return "clipboard backup storage could not be locked";
        const void* data = GlobalLock(source);
        if (data) {
            std::memcpy(target, data, bytes);
            GlobalUnlock(source);
        }
        GlobalUnlock(entry.data.get());
        if (!data) return "clipboard format data could not be locked for backup";
        remaining_bytes -= bytes;
    }
    if (GetClipboardSequenceNumber() != snapshot.sequence)
        return "clipboard changed during backup";
    backup = std::move(snapshot);
    return nullptr;
}

static bool restore_open_clipboard(ClipboardBackup& backup) {
    if (!EmptyClipboard()) return false;
    bool restored = true;
    for (auto& entry : backup.formats) {
        if (SetClipboardData(entry.format, entry.data.get())) entry.data.release();
        else restored = false;
    }
    return restored;
}

enum class ClipboardCopyRetry { none, unavailable, unchanged };

// A null error indicates a verified copy.
static const char* read_locator_copy(HWND restoreWindow, DWORD locatorPid,
                                    ClipboardBackup& backup, std::wstring& result,
                                    ClipboardCopyRetry& retry) {
    retry = ClipboardCopyRetry::none;
    if (!restoreWindow || !locatorPid || !backup.sequence) return "clipboard copy has no verified target";
    if (!open_clipboard_bounded(restoreWindow)) {
        retry = ClipboardCopyRetry::unavailable;
        return "clipboard could not be opened for verification";
    }
    const CloseClipboardOnExit close;
    const DWORD sequence = GetClipboardSequenceNumber();
    const HWND owner = GetClipboardOwner();
    DWORD ownerPid = 0;
    if (sequence == 0 || sequence == backup.sequence) {
        retry = ClipboardCopyRetry::unchanged;
        return "copy did not change clipboard sequence";
    }
    if (!owner || !GetWindowThreadProcessId(owner, &ownerPid) || ownerPid != locatorPid)
        return "clipboard owner is not the selected Locator process";
    std::wstring text;
    const bool has_text = read_clipboard_text(text);
    if (GetClipboardSequenceNumber() != sequence || GetClipboardOwner() != owner)
        return "clipboard changed while the verified copy was read";
    if (!restore_open_clipboard(backup)) return "could not restore saved clipboard content";
    if (!has_text) return "clipboard Unicode data is missing or invalid";
    result = std::move(text);
    return nullptr;
}
static bool post_ctrl_key(HWND window, UINT key) {
    const DWORD thread = GetWindowThreadProcessId(window, nullptr);
    if (!thread) return false;
    const HKL layout = GetKeyboardLayout(thread);
    if (!layout) return false;
    const UINT control_scan = MapVirtualKeyExW(VK_LCONTROL, MAPVK_VK_TO_VSC, layout);
    const UINT key_scan = MapVirtualKeyExW(key, MAPVK_VK_TO_VSC, layout);
    if (!control_scan || !key_scan || control_scan > 0xff || key_scan > 0xff) return false;

    const DWORD control_down = (control_scan << 16) | 1;
    const DWORD key_down = (key_scan << 16) | 1;
    constexpr DWORD key_released = 0xc0000000u; // Previous state down, transition up.
    if (!PostMessageA(window, WM_KEYDOWN, VK_CONTROL, control_down)) return false;
    const bool posted_key = PostMessageA(window, WM_KEYDOWN, key, key_down) &&
                            PostMessageA(window, WM_KEYUP, key, key_down | key_released);
    const bool released_control =
        PostMessageA(window, WM_KEYUP, VK_CONTROL, control_down | key_released) != 0;
    // Queueing key messages does not prove that the Locator processed the shortcut.
    return posted_key && released_control;
}
static void parse_symbols_from_clip(const std::wstring& txt, std::unordered_set<std::string>& out) {
    out.clear();
    std::string cur;
    for (wchar_t wc : txt + L'\n') {
        if (wc == L'\n' || wc == L'\r') {
            if (!cur.empty()) {
                size_t e = cur.find_first_of("\t ;,");
                std::string s = cur.substr(0, e == std::string::npos ? cur.size() : e);
                while (!s.empty() && (s.back() == '\'' || s.back() == '"')) s.pop_back();
                bool ok = s.size() >= 2 && s.size() <= 14 && s.find('.') != std::string::npos;
                for (char c : s)
                    if (!(isalnum((unsigned char)c) || c == '.' || c == '-' || c == '/')) { ok = false; break; }
                if (ok && s != "Sym" && s != "SYM") out.insert(s);
                cur.clear();
            }
        } else {
            if (wc < 128) cur += (char)wc;
            else cur += '?';
        }
    }
}
static void wl_clipboard_thread_main(HWND restoreWindow) {
    dlog("wl-clip: harvest Locator filter via Ctrl+A/Ctrl+C (clipboard restored)");
    const std::unique_ptr<void, decltype(&CloseHandle)> clipboard_mutex(
        CreateMutexW(nullptr, FALSE, L"Local\\ImbalanceAutoOrderLocatorClipboard"), CloseHandle);
    if (!clipboard_mutex) {
        dlog("ERROR wl-clip: cannot create clipboard mutex (%lu); ordering blocked", GetLastError());
        return;
    }
    bool have_successful_read = false;
    bool stale_blocked = false;
    unsigned failed_reads = 0;
    const char* last_failure = nullptr;
    auto block_stale_whitelist = [&](const char* reason, DWORD locatorPid) {
        ++failed_reads;
        if (have_successful_read && !stale_blocked) {
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                g_whitelist.clear();
                g_whitelist_ready.store(false);
                g_wl_clip_started_us.store(0, std::memory_order_release);
                g_wl_ver.fetch_add(1, std::memory_order_release);
            }
            g_wl_uia_last_us.store(0);
            g_wl_uia_stale.store(true);
            stale_blocked = true;
        }
        if (!last_failure || std::strcmp(last_failure, reason) != 0) {
            last_failure = reason;
            dlog("wl-clip: source unavailable; ordering blocked locator_pid=%lu configured_pid=%d instance=%d reason=%s",
                 locatorPid, g_cfg.follow_pid, g_cfg.follow_instance, reason);
        }
    };
    while (g_app.running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(
            in_window(now_hms(), g_cfg.window) ? 400 : 1200));
        if (!g_app.running.load()) break;
        if (!bound_locator_alive()) {
            block_stale_whitelist("Locator process exited", g_cfg.follow_pid);
            break;
        }
        std::vector<HWND> wins;
        find_original_windows(wins, g_cfg.follow_pid > 0 ? 0 : g_cfg.follow_instance, g_cfg.follow_pid);
        if (wins.size() != 1) {
            block_stale_whitelist("no unique Locator window", 0);
            continue;
        }
        const HWND h = wins[0];
        DWORD locatorPid = 0;
        if (!GetWindowThreadProcessId(h, &locatorPid) || !locatorPid) {
            block_stale_whitelist("could not resolve Locator window PID", 0);
            continue;
        }
        if (g_cfg.follow_pid <= 0 && g_cfg.follow_instance > 0) {
            std::vector<HWND> allInProcess;
            find_original_windows(allInProcess, 0, locatorPid);
            if (allInProcess.size() != 1 || allInProcess.front() != h) {
                block_stale_whitelist("selected Locator process has ambiguous windows", locatorPid);
                continue;
            }
        }
        const DWORD acquired = WaitForSingleObject(clipboard_mutex.get(), 200);
        if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) {
            block_stale_whitelist("could not reserve the clipboard copy cycle", locatorPid);
            continue;
        }
        const ReleaseClipboardMutexOnExit release{clipboard_mutex.get()};
        if (acquired == WAIT_ABANDONED) {
            block_stale_whitelist("previous clipboard copy cycle was interrupted", locatorPid);
            continue;
        }
        ClipboardBackup backup;
        if (const char* error = backup_clipboard(backup)) {
            block_stale_whitelist(error, locatorPid);
            continue;
        }
        const long long copy_started_us = now_us();
        DWORD before_select = 0;
        if (!GetWindowThreadProcessId(h, &before_select) || before_select != locatorPid ||
            !bound_locator_alive() || !post_ctrl_key(h, 'A')) {
            block_stale_whitelist("could not post Ctrl+A to Locator", locatorPid);
            continue;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        if (!g_app.running.load()) break;
        DWORD copy_target_pid = 0;
        if (!GetWindowThreadProcessId(h, &copy_target_pid) || copy_target_pid != locatorPid ||
            !bound_locator_alive()) {
            block_stale_whitelist("Locator window identity changed before copy", locatorPid);
            continue;
        }
        if (GetClipboardSequenceNumber() != backup.sequence) {
            block_stale_whitelist("clipboard changed before Ctrl+C", locatorPid);
            continue;
        }
        const bool posted = post_ctrl_key(h, 'C');
        if (!posted)
            block_stale_whitelist("could not post Ctrl+C to Locator", locatorPid);
        std::this_thread::sleep_for(std::chrono::milliseconds(90));
        std::wstring txt;
        std::unordered_set<std::string> syms;
        ClipboardCopyRetry retry;
        const char* error = read_locator_copy(restoreWindow, locatorPid, backup, txt, retry);
        long long stop_deadline = 0;
        // Never take a new backup over the Locator's own copy while restoration is pending.
        // A late restoration can preserve the clipboard, but cannot extend order authorization.
        while (retry != ClipboardCopyRetry::none) {
            block_stale_whitelist(error, locatorPid);
            const long long now = now_us();
            if (retry == ClipboardCopyRetry::unchanged &&
                !clipboard_read_is_recent(copy_started_us, now)) break;
            if (!g_app.running.load()) {
                if (!stop_deadline) stop_deadline = now + 750000;
                if (now >= stop_deadline) break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(35));
            error = read_locator_copy(restoreWindow, locatorPid, backup, txt, retry);
        }
        if (!g_app.running.load() || !posted) continue;
        if (!error) {
            parse_symbols_from_clip(txt, syms);
            if (syms.empty()) error = "verified copy contains no readable symbol rows";
            else if (!clipboard_read_is_recent(copy_started_us, now_us()))
                error = "clipboard result exceeded authorization age before publication";
        }
        if (!error) {
            have_successful_read = true;
            stale_blocked = false;
            bool changed = false;
            unsigned version = 0;
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                changed = !g_whitelist_ready.load(std::memory_order_acquire) || g_whitelist != syms;
                if (changed) {
                    g_whitelist = syms;
                    g_whitelist_ready = true;
                    g_wl_ver.fetch_add(1, std::memory_order_release);
                }
                version = g_wl_ver.load(std::memory_order_acquire);
                g_wl_clip_ver.store(version, std::memory_order_release);
                g_wl_clip_started_us.store(copy_started_us, std::memory_order_release);
            }
            g_wl_uia_last_us.store(now_us());
            g_wl_uia_stale.store(false);
            if (changed || failed_reads)
                dlog("wl-clip: source ready locator_pid=%lu version=%u symbols=%zu clipboard_chars=%zu "
                     "read_us=%lld consecutive_failures_before_ready=%u",
                     locatorPid, version, syms.size(), txt.size(), now_us() - copy_started_us,
                     failed_reads);
            failed_reads = 0;
            last_failure = nullptr;
        } else {
            block_stale_whitelist(error, locatorPid);
        }
    }
}

// ================= Axiom 0.54 Locator display set, read from memory =================
// PPro8 Axiom 0.54 ImbalanceLocator.exe imports no clipboard API at all (no QClipboard and
// no USER32 clipboard calls), so Ctrl+A/Ctrl+C can never copy its table. Its own Export
// (right-click > Export: ImbalanceLocator::ExportDataSlot -> ImbalanceLocatorTable::Export)
// writes one CSV row per entry of the table's display container. The table is built with
// that container at model+0x1468 (model = ImbalanceLocator+0xE8); the container keeps its
// std::map head/size at +0x38/+0x40 (model+0x14A0/+0x14A8). Each map value (node+0x40) is
// an ImbalanceLocatorDisplayData row whose key string ("MRVL.NQ_NSDQ") is at row+0x08.
// Reading that map gives exactly the rows the Locator displays and exports, without any
// input, focus change or dialog. Read-only: the process is opened with VM_READ only.
// Offsets come from the image below; any other build is refused, never guessed.
namespace locator_mem {
constexpr char kAxiom054Sha256[] =
    "7FA640E5AB5CDE7C08F1A47564B138D3074D1769156C63C975DFAD5EBDF34B50";
constexpr DWORD kAxiom054TimeDateStamp = 0x6AFBB430;
constexpr DWORD kAxiom054SizeOfImage = 0x9FB000;
constexpr uintptr_t kMainVtableRva = 0x67BB80;   // sage::tool::imbalanceLocator::ImbalanceLocator
constexpr uintptr_t kRowVtableRva = 0x820A88;    // sage::lib::imbalanceLocator::ImbalanceLocatorDisplayData
constexpr uintptr_t kModelOffset = 0xE8;
constexpr uintptr_t kRebuildLockOffset = 0x6E4;
constexpr uintptr_t kDisplayMapOffset = 0x14A0;
constexpr uintptr_t kDisplayCountOffset = 0x14A8;
constexpr uint64_t kMaxRows = 10000;
constexpr uint64_t kMaxScanBytes = 1024ULL * 1024 * 1024;
constexpr size_t kMaxCandidates = 64;
constexpr int kSearchAttempts = 20;   // reads per candidate during the object search
// A symbol that leaves the display set is withdrawn after it stays absent this long
// (and for two reads), so a transient intermediate map state cannot trigger a cancel.
static constexpr char kBusy[] = "Locator display set is being rebuilt";
static constexpr char kTorn[] = "Locator display set changed during the read";

struct Target {
    void* ctx = nullptr;
    bool (*read)(void* ctx, uintptr_t address, void* out, size_t size) = nullptr;
    bool (*query)(void* ctx, uintptr_t address, MEMORY_BASIC_INFORMATION& mbi) = nullptr;
    uintptr_t module_base = 0;
};

template <typename T>
static bool rd(const Target& t, uintptr_t address, T& value) {
    return t.read(t.ctx, address, &value, sizeof(value));
}

// Same key -> symbol rule as the IMBAL_SNAP index (drop the last "_EXCH" part), plus the
// symbol checks the clipboard parser applied.
static bool key_symbol(const std::string& key, std::string& sym) {
    const size_t us = key.rfind('_');
    sym = (us != std::string::npos && us > 2) ? key.substr(0, us) : key;
    if (sym.size() < 2 || sym.size() > 14 || sym.find('.') == std::string::npos) return false;
    for (char c : sym)
        if (!(isalnum((unsigned char)c) || c == '.' || c == '-' || c == '/')) return false;
    return true;
}

// One traversal. Returns nullptr on success, kBusy/kTorn for states worth retrying at
// once, or another reason. Keys come back sorted and unique.
static const char* read_keys_once(const Target& t, uintptr_t object,
                                  std::vector<std::string>& keys, uintptr_t& model_out,
                                  uintptr_t& head_out, uint64_t& count_out) {
    uintptr_t vtable = 0, model = 0, head = 0;
    uint64_t count = 0;
    DWORD lock = 0;
    // Structure first, lock last: a stray copy of the vtable value must fail as invalid,
    // never look "busy" (which would stall the object search).
    if (!rd(t, object, vtable) || vtable != t.module_base + kMainVtableRva)
        return "Locator object identity check failed";
    if (!rd(t, object + kModelOffset, model) || !model) return "could not read the Locator display model";
    if (!rd(t, model + kDisplayMapOffset, head) || !rd(t, model + kDisplayCountOffset, count))
        return "could not read the display-set header";
    if (!head || count > kMaxRows) return "display-set header is outside validated bounds";
    BYTE sentinel[0x20];
    if (!t.read(t.ctx, head, sentinel, sizeof(sentinel))) return kTorn;
    if (sentinel[0x19] != 1) return kTorn;
    if (!rd(t, object + kRebuildLockOffset, lock)) return "could not read the Locator rebuild lock";
    if (lock) return kBusy;
    uintptr_t root = 0;
    std::memcpy(&root, sentinel + 8, sizeof(root));
    keys.clear();
    keys.reserve(static_cast<size_t>(count));
    std::vector<uintptr_t> stack;
    if (root != head) stack.push_back(root);
    uint64_t visited = 0;
    while (!stack.empty()) {
        const uintptr_t at = stack.back();
        stack.pop_back();
        if (!at || ++visited > count) return kTorn;
        BYTE node[0x48];
        if (!t.read(t.ctx, at, node, sizeof(node)) || node[0x19] != 0) return kTorn;
        uintptr_t left = 0, right = 0, row = 0;
        std::memcpy(&left, node, sizeof(left));
        std::memcpy(&right, node + 0x10, sizeof(right));
        std::memcpy(&row, node + 0x40, sizeof(row));
        BYTE r[0x28];
        if (!row || !t.read(t.ctx, row, r, sizeof(r))) return kTorn;
        uintptr_t row_vtable = 0;
        uint64_t length = 0, capacity = 0;
        std::memcpy(&row_vtable, r, sizeof(row_vtable));
        std::memcpy(&length, r + 0x18, sizeof(length));
        std::memcpy(&capacity, r + 0x20, sizeof(capacity));
        if (row_vtable != t.module_base + kRowVtableRva) return kTorn;
        if (length == 0 || length > 64 || capacity < length || capacity > 4096) return kTorn;
        std::string key(static_cast<size_t>(length), '\0');
        if (capacity > 15) {
            uintptr_t text = 0;
            std::memcpy(&text, r + 0x08, sizeof(text));
            if (!text || !t.read(t.ctx, text, key.data(), key.size())) return kTorn;
        } else {
            std::memcpy(key.data(), r + 0x08, key.size());
        }
        for (unsigned char ch : key)
            if (ch < 0x21 || ch > 0x7E) return kTorn;
        keys.push_back(std::move(key));
        if (left != head) stack.push_back(left);
        if (right != head) stack.push_back(right);
    }
    if (visited != count) return kTorn;
    uintptr_t model_after = 0, head_after = 0;
    uint64_t count_after = 0;
    DWORD lock_after = 0;
    if (!rd(t, object + kModelOffset, model_after) || model_after != model ||
        !rd(t, model + kDisplayMapOffset, head_after) || head_after != head ||
        !rd(t, model + kDisplayCountOffset, count_after) || count_after != count)
        return kTorn;
    if (!rd(t, object + kRebuildLockOffset, lock_after)) return "could not read the Locator rebuild lock";
    if (lock_after) return kBusy;
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    model_out = model;
    head_out = head;
    count_out = count;
    return nullptr;
}

// The last confirmed read. An unchanged map needs one traversal; any difference needs two.
struct ReadCache {
    bool valid = false;
    uintptr_t model = 0, head = 0;
    uint64_t count = 0;
    std::vector<std::string> keys;
};

// A new set is trusted only after two back-to-back traversals agree.
static const char* read_display_symbols(const Target& t, uintptr_t object,
                                        std::unordered_set<std::string>& symbols,
                                        size_t* rows = nullptr, ReadCache* cache = nullptr) {
    std::vector<std::string> first, second;
    uintptr_t model1 = 0, head1 = 0, model2 = 0, head2 = 0;
    uint64_t count1 = 0, count2 = 0;
    if (const char* error = read_keys_once(t, object, first, model1, head1, count1)) return error;
    const bool unchanged = cache && cache->valid && cache->model == model1 && cache->head == head1 &&
                           cache->count == count1 && cache->keys == first;
    if (!unchanged) {
        if (const char* error = read_keys_once(t, object, second, model2, head2, count2)) return error;
        if (model1 != model2 || head1 != head2 || count1 != count2 || first != second) return kTorn;
    }
    symbols.clear();
    for (const std::string& key : first) {
        std::string sym;
        if (key_symbol(key, sym)) symbols.insert(std::move(sym));
    }
    if (rows) *rows = first.size();
    if (cache && !unchanged) {
        cache->valid = true;
        cache->model = model1;
        cache->head = head1;
        cache->count = count1;
        cache->keys = std::move(first);
    }
    return nullptr;
}

static bool is_transient(const char* error) { return error == kBusy || error == kTorn; }

// Finds the single ImbalanceLocator object: every aligned pointer to its vtable in private
// read/write memory is a candidate, and exactly one candidate must hold a valid display set.
static const char* find_main_object(const Target& t, uintptr_t& object) {
    const uintptr_t vtable = t.module_base + kMainVtableRva;
    std::vector<BYTE> buffer(1 << 20);
    std::vector<uintptr_t> candidates;
    uint64_t scanned = 0;
    for (uintptr_t address = 0x10000; address < 0x00007FFFFFFF0000ULL;) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!t.query(t.ctx, address, mbi)) break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t end = base + mbi.RegionSize;
        if (end <= address) return "invalid memory region while locating the Locator object";
        const DWORD protection = mbi.Protect & 0xFF;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && !(mbi.Protect & PAGE_GUARD) &&
            (protection == PAGE_READWRITE || protection == PAGE_WRITECOPY)) {
            for (uintptr_t cursor = base; cursor < end;) {
                const size_t size = static_cast<size_t>(
                    std::min<uint64_t>(buffer.size(), end - cursor));
                if (scanned + size > kMaxScanBytes) return "Locator object search exceeded its read budget";
                scanned += size;
                if (t.read(t.ctx, cursor, buffer.data(), size)) {
                    for (size_t offset = (8 - (cursor & 7)) & 7; offset + 8 <= size; offset += 8) {
                        uintptr_t value = 0;
                        std::memcpy(&value, buffer.data() + offset, sizeof(value));
                        if (value != vtable) continue;
                        if (candidates.size() >= kMaxCandidates)
                            return "too many Locator object candidates; refusing ambiguous target";
                        candidates.push_back(cursor + offset);
                    }
                }
                cursor += size;
            }
        }
        address = end;
    }
    std::vector<uintptr_t> valid;
    bool busy = false;
    for (uintptr_t candidate : candidates) {
        // The live table is edited and rebuilt while it is read. Re-read a torn or locked
        // candidate a few times so one unlucky moment does not hide the real object; a stray
        // copy that stays torn is still rejected.
        const char* error = nullptr;
        for (int attempt = 0; attempt < kSearchAttempts; ++attempt) {
            std::vector<std::string> keys;
            uintptr_t model = 0, head = 0;
            uint64_t count = 0;
            error = read_keys_once(t, candidate, keys, model, head, count);
            if (!is_transient(error)) break;
            Sleep(1);
        }
        if (!error) valid.push_back(candidate);
        else if (error == kBusy) busy = true;   // structurally valid, only locked
    }
    if (busy) return kBusy;   // never pick while a valid-looking candidate cannot be judged
    if (valid.size() == 1) {
        object = valid.front();
        return nullptr;
    }
    return valid.empty() ? "no verified Locator display object found"
                         : "multiple Locator display objects; refusing ambiguous target";
}

static bool process_read(void* ctx, uintptr_t address, void* out, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(static_cast<HANDLE>(ctx), reinterpret_cast<LPCVOID>(address),
                             out, size, &got) && got == size;
}

static bool process_query(void* ctx, uintptr_t address, MEMORY_BASIC_INFORMATION& mbi) {
    return VirtualQueryEx(static_cast<HANDLE>(ctx), reinterpret_cast<LPCVOID>(address),
                          &mbi, sizeof(mbi)) == sizeof(mbi);
}

static bool sha256_file(const wchar_t* path, std::string& hex) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        std::vector<UCHAR> chunk(1 << 20);
        ok = true;
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(file, chunk.data(), static_cast<DWORD>(chunk.size()), &got, nullptr)) { ok = false; break; }
            if (!got) break;
            if (BCryptHashData(hash, chunk.data(), got, 0) < 0) { ok = false; break; }
        }
        UCHAR digest[32];
        if (ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0) {
            static constexpr char digits[] = "0123456789ABCDEF";
            hex.clear();
            for (UCHAR b : digest) {
                hex.push_back(digits[b >> 4]);
                hex.push_back(digits[b & 15]);
            }
        } else {
            ok = false;
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return ok;
}

static std::string expected_image_sha256(bool& check_header) {
    check_header = true;
#ifdef IMBALANCE_LOCATOR_LAYOUT_TEST
    // Isolated end-to-end tests only (never set by build.ps1): accept a fake Locator image.
    char text[80] = {};
    if (GetEnvironmentVariableA("IMBALANCE_TEST_LOCATOR_SHA256", text, sizeof(text)) == 64) {
        check_header = false;
        return text;
    }
#endif
    return kAxiom054Sha256;
}

// Opens the Locator read-only and proves it runs the exact image the offsets belong to.
static const char* open_verified(DWORD pid, HANDLE& process, uintptr_t& module_base) {
    process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!process) return "cannot open the Locator process for reading (run at the Locator's integrity level)";
    auto fail = [&](const char* reason) {
        CloseHandle(process);
        process = nullptr;
        return reason;
    };
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &length)) return fail("cannot read the Locator image path");
    path.resize(length);
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (_wcsicmp(name.c_str(), L"ImbalanceLocator.exe") != 0) return fail("selected process is not ImbalanceLocator.exe");
    bool check_header = true;
    const std::string expected = expected_image_sha256(check_header);
    std::string actual;
    if (!sha256_file(path.c_str(), actual)) return fail("cannot hash the Locator image");
    if (actual != expected) return fail("Locator build is not the verified Axiom 0.54 image");
    std::vector<HMODULE> modules(1024);
    DWORD needed = 0;
    if (!EnumProcessModulesEx(process, modules.data(), static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                              &needed, LIST_MODULES_64BIT))
        return fail("cannot list the Locator modules");
    module_base = 0;
    std::wstring module_path(32768, L'\0');
    for (size_t i = 0; i < std::min<size_t>(modules.size(), needed / sizeof(HMODULE)); ++i) {
        const DWORD n = GetModuleFileNameExW(process, modules[i], module_path.data(),
                                             static_cast<DWORD>(module_path.size()));
        if (n && n < module_path.size() && _wcsicmp(module_path.c_str(), path.c_str()) == 0) {
            module_base = reinterpret_cast<uintptr_t>(modules[i]);
            break;
        }
    }
    if (!module_base) return fail("cannot find the Locator image in its process");
    if (check_header) {
        const Target t{process, process_read, process_query, module_base};
        LONG pe = 0;
        DWORD stamp = 0, image_size = 0;
        if (!rd(t, module_base + 0x3C, pe) || pe <= 0 || pe > 4096 ||
            !rd(t, module_base + pe + 8, stamp) || !rd(t, module_base + pe + 24 + 56, image_size) ||
            stamp != kAxiom054TimeDateStamp || image_size != kAxiom054SizeOfImage)
            return fail("running Locator image does not match the verified Axiom 0.54 header");
    }
    return nullptr;
}

static bool is_verified_axiom_locator(DWORD pid, std::string& reason) {
    HANDLE process = nullptr;
    uintptr_t base = 0;
    const char* error = open_verified(pid, process, base);
    if (process) CloseHandle(process);
    reason = error ? error : "";
    return !error;
}
}  // namespace locator_mem

static std::string join_limited(const std::vector<std::string>& items, size_t max_chars) {
    std::string out;
    for (const std::string& s : items) {
        if (out.size() + s.size() + 1 > max_chars) { out += " ..."; break; }
        if (!out.empty()) out += ' ';
        out += s;
    }
    return out.empty() ? "-" : out;
}

// Publish the exact verified display set for new orders. Keep removal timing
// separate so a short-lived absence does not cancel a previously sent order.
static bool publish_memory_whitelist(std::unordered_set<std::string>& current, long long started,
                                     unsigned& version, std::vector<std::string>& added,
                                     std::vector<std::string>& removed) {
    added.clear();
    removed.clear();
    std::lock_guard<std::mutex> lk(g_wl_mtx);
    const size_t pending_before = g_wl_cancel_removals.pending.size();
    const bool changed = !g_whitelist_ready.load(std::memory_order_acquire) || g_whitelist != current;
    if (changed) {
        for (const auto& symbol : current)
            if (!g_whitelist.count(symbol)) added.push_back(symbol);
        for (const auto& symbol : g_whitelist)
            if (!current.count(symbol)) removed.push_back(symbol);
    }
    g_wl_cancel_removals.update(removed, current, started);
    if (changed) {
        g_whitelist.swap(current);
        g_whitelist_ready.store(true, std::memory_order_release);
    }
    if (changed || pending_before != g_wl_cancel_removals.pending.size())
        g_wl_ver.fetch_add(1, std::memory_order_release);
    version = g_wl_ver.load(std::memory_order_acquire);
    g_wl_clip_ver.store(version, std::memory_order_release);
    g_wl_clip_started_us.store(started, std::memory_order_release);
    return changed;
}

// Read-only: no keys, clipboard, or window focus changes.
static void wl_locator_memory_thread_main() {
    using namespace locator_mem;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    timeBeginPeriod(1);
    const DWORD pid = g_cfg.follow_pid > 0 ? static_cast<DWORD>(g_cfg.follow_pid) : 0;
    dlog("wl-mem: read the Locator display set from memory (read-only, no input) locator_pid=%lu poll_ms=%d max_age_ms=%lld",
         pid, g_cfg.locator_mem_ms, kLocatorMemoryMaxAgeUs / 1000);
    HANDLE process = nullptr;
    Target target;
    uintptr_t object = 0;
    ReadCache cache;
    bool have_successful_read = false;
    bool blocked = false;
    unsigned failed_reads = 0;
    const char* last_failure = nullptr;
    long long retry_since_us = 0;
    unsigned long long reads_ok = 0, reads_retry = 0, read_us_total = 0;
    long long read_us_max = 0, last_stats_us = now_us();
    auto block = [&](const char* reason) {
        ++failed_reads;
        if (have_successful_read && !blocked) {
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                // Preserve history for cancellation confirmation after the next
                // good read. A non-ready list cannot authorize either action.
                g_whitelist_ready.store(false);
                g_wl_clip_started_us.store(0, std::memory_order_release);
                g_wl_ver.fetch_add(1, std::memory_order_release);
            }
            g_wl_uia_last_us.store(0);
            g_wl_uia_stale.store(true);
            blocked = true;
        }
        if (!last_failure || std::strcmp(last_failure, reason) != 0) {
            last_failure = reason;
            dlog("wl-mem: source unavailable; ordering blocked locator_pid=%lu reason=%s", pid, reason);
        }
    };
    auto close_process = [&] {
        if (process) CloseHandle(process);
        process = nullptr;
        object = 0;
    };
    while (g_app.running.load()) {
        const bool hot = g_cfg.window.empty() || in_window(now_hms(), g_cfg.window);
        if (!bound_locator_alive()) {
            block("Locator process exited");
            break;
        }
        if (!pid) {
            block("memory source needs --follow-pid");
            Sleep(1000);
            continue;
        }
        if (!process) {
            uintptr_t base = 0;
            if (const char* error = open_verified(pid, process, base)) {
                block(error);
                Sleep(1000);
                continue;
            }
            target = Target{process, process_read, process_query, base};
        }
        if (WaitForSingleObject(process, 0) != WAIT_TIMEOUT) {
            block("Locator process exited");
            break;
        }
        if (!object) {
            const long long t0 = now_us();
            const char* error = find_main_object(target, object);
            if (error == kBusy) { Sleep(2); continue; }
            if (error) {
                block(error);
                Sleep(500);
                continue;
            }
            dlog("wl-mem: Locator display object verified locator_pid=%lu search_ms=%lld", pid, (now_us() - t0) / 1000);
            cache = ReadCache{};
        }
        const long long started = now_us();
        std::unordered_set<std::string> current;
        size_t rows = 0;
        const char* error = read_display_symbols(target, object, current, &rows, &cache);
        const long long finished = now_us();
        if (error) {
            if (!retry_since_us) retry_since_us = started;
            if (is_transient(error) && finished - retry_since_us < kLocatorMemoryMaxAgeUs) {
                ++reads_retry;
                Sleep(1);   // keep the last verified set; dispatch still enforces its age
                continue;
            }
            block(error);
            if (is_transient(error)) {
                Sleep(hot ? 20 : 250);
            } else {
                object = 0;   // re-verify the object before trusting it again
                Sleep(500);
            }
            continue;
        }
        retry_since_us = 0;
        ++reads_ok;
        read_us_total += static_cast<unsigned long long>(finished - started);
        read_us_max = (std::max)(read_us_max, finished - started);
        std::vector<std::string> added, removed;
        const size_t symbols = current.size();
        unsigned version = 0;
        const bool changed = publish_memory_whitelist(current, started, version, added, removed);
        g_wl_uia_last_us.store(finished);
        g_wl_uia_stale.store(false);
        if (changed || failed_reads) {
            std::sort(added.begin(), added.end());
            std::sort(removed.begin(), removed.end());
            dlog("wl-mem: source ready locator_pid=%lu version=%u symbols=%zu rows=%zu read_us=%lld added=%s removed=%s",
                 pid, version, symbols, rows, finished - started,
                 join_limited(added, 180).c_str(), join_limited(removed, 120).c_str());
        }
        have_successful_read = true;
        blocked = false;
        failed_reads = 0;
        last_failure = nullptr;
        if (hot && finished - last_stats_us > 30000000) {
            dlog("wl-mem: stats reads=%llu retries=%llu avg_read_us=%llu max_read_us=%lld symbols=%zu",
                 reads_ok, reads_retry, reads_ok ? read_us_total / reads_ok : 0ULL, read_us_max, symbols);
            last_stats_us = finished;
            reads_ok = reads_retry = read_us_total = 0;
            read_us_max = 0;
        }
        Sleep(hot ? static_cast<DWORD>(g_cfg.locator_mem_ms) : 100);
    }
    close_process();
    timeEndPeriod(1);
}
// ================= OCR 鐠佲偓閸欐牕甯悧鍫ｎ浕缁?=================
// 閸樼喓澧楃悰銊︾壐閺勵垵鍤滅换顏呭付娴?閸欘垵铆閸熷繑鈧?API 鐠佲偓娑撳秴鍩? -> PrintWindow 閹搭亜婀?+ Windows 閸徰冪紦 OCR
// 閸欘垵顩伴崚?= 娴ｈ法鏁ら懓鍛躬閸樼喓澧楃憗锛勵嚍闁绶﹂惃鍕ゼ閺?濮濓絾妲哥憰浣界闂呫劋绗呴崰顔炬畱闂嗗棗鎮?

using namespace Microsoft::WRL;
using namespace Microsoft::WRL::Wrappers;
using namespace ABI::Windows::Media::Ocr;
using namespace ABI::Windows::Graphics::Imaging;
using namespace ABI::Windows::Storage::Streams;
using namespace ABI::Windows::Foundation;

MIDL_INTERFACE("905a0fef-bc53-11df-8c49-001e4fc686da")
IBufferByteAccess : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Buffer(BYTE** value) = 0;
};

struct OcrToken {
    std::string text;
    float x, y, w, h;
};

static bool ocr_recognize(const BYTE* bgra, int width, int height, std::vector<OcrToken>& words) {
    words.clear();
    static bool dumped = false;
    auto fail = [](const char* step, HRESULT hr) {
        static bool w = false;
        if (!w) { w = true; dlog("follow-window: OCR fail at %s hr=0x%X", step, (unsigned)hr); }
    };
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) { fail("RoInitialize", hr); return false; }

    ComPtr<IOcrEngineStatics> statics;
    HString hso;
    hso.Set(RuntimeClass_Windows_Media_Ocr_OcrEngine);
    hr = RoGetActivationFactory(hso.Get(), IID_PPV_ARGS(&statics));
    if (FAILED(hr) || !statics) { fail("OcrEngine factory", hr); return false; }
    ComPtr<IOcrEngine> engine;
    ComPtr<ABI::Windows::Globalization::ILanguageFactory> lf;
    HString hlangcls;
    hlangcls.Set(RuntimeClass_Windows_Globalization_Language);
    hr = RoGetActivationFactory(hlangcls.Get(), IID_PPV_ARGS(&lf));
    ComPtr<ABI::Windows::Globalization::ILanguage> lang;
    HString hlang;
    hlang.Set(L"en-US");
    hr = lf->CreateLanguage(hlang.Get(), &lang);
    if (SUCCEEDED(hr) && lang)
        hr = statics->TryCreateFromLanguage(lang.Get(), &engine);
    if (FAILED(hr) || !engine) {
        statics->TryCreateFromUserProfileLanguages(&engine);
        if (!engine) { fail("Create OcrEngine", hr); return false; }
    }

    ComPtr<ISoftwareBitmapStatics> sbStatics;
    HString hsb;
    hsb.Set(RuntimeClass_Windows_Graphics_Imaging_SoftwareBitmap);
    hr = RoGetActivationFactory(hsb.Get(), IID_PPV_ARGS(&sbStatics));
    if (FAILED(hr)) { fail("SoftwareBitmap factory", hr); return false; }

    ComPtr<IBufferFactory> bufFactory;
    HString hbf;
    hbf.Set(RuntimeClass_Windows_Storage_Streams_Buffer);
    hr = RoGetActivationFactory(hbf.Get(), IID_PPV_ARGS(&bufFactory));
    if (FAILED(hr)) { fail("Buffer factory", hr); return false; }

    UINT32 size = (UINT32)width * height * 4;
    ComPtr<IBuffer> buf;
    hr = bufFactory->Create(size, &buf);
    if (FAILED(hr) || !buf) { fail("Buffer create", hr); return false; }
    ComPtr<IBufferByteAccess> bba;
    buf.As(&bba);
    BYTE* data = nullptr;
    bba->Buffer(&data);
    memcpy(data, bgra, size);
    buf->put_Length(size);

    ComPtr<ISoftwareBitmap> sb;
    hr = sbStatics->CreateCopyFromBuffer(buf.Get(), BitmapPixelFormat_Bgra8, width, height, &sb);
    if (FAILED(hr) || !sb) { fail("CreateCopyFromBuffer", hr); return false; }

    ComPtr<IAsyncOperation<OcrResult*>> op;
    hr = engine->RecognizeAsync(sb.Get(), &op);
    if (FAILED(hr) || !op) { fail("RecognizeAsync", hr); return false; }
    ComPtr<IAsyncInfo> info;
    op.As(&info);
    AsyncStatus st;
    info->get_Status(&st);
    while (st == AsyncStatus::Started) { Sleep(20); info->get_Status(&st); }
    if (st != AsyncStatus::Completed) { fail("Recognize wait", (HRESULT)st); return false; }
    ComPtr<IOcrResult> result;
    op->GetResults(&result);

    // 鐢?MIDL 鐢熸垚鐨勯泦鍚堜粙闈㈢壒鍖?閬垮厤 IVectorView<T> 妯℃澘鐗瑰寲鍟忛)
    typedef ABI::Windows::Foundation::Collections::__FIVectorView_1_Windows__CMedia__COcr__COcrLine_t OcrLineVector;
    typedef ABI::Windows::Foundation::Collections::__FIVectorView_1_Windows__CMedia__COcr__COcrWord_t OcrWordVector;
    ComPtr<OcrLineVector> lines;
    result->get_Lines(&lines);
    UINT32 nlines = 0;
    lines->get_Size(&nlines);
    for (UINT32 li = 0; li < nlines; li++) {
        ComPtr<IOcrLine> line;
        lines->GetAt(li, &line);
        ComPtr<OcrWordVector> ws;
        line->get_Words(&ws);
        UINT32 nw = 0;
        ws->get_Size(&nw);
        for (UINT32 wi = 0; wi < nw; wi++) {
            ComPtr<IOcrWord> w;
            ws->GetAt(wi, &w);
            HString txt;
            w->get_Text(txt.GetAddressOf());
            ABI::Windows::Foundation::Rect rc{};
            w->get_BoundingRect(&rc);
            OcrToken o;
            o.text = w_to_utf8_2(txt.GetRawBuffer(nullptr));
            o.x = rc.X;
            o.y = rc.Y;
            o.w = rc.Width;
            o.h = rc.Height;
            words.push_back(o);
        }
    }
    return true;
}

static bool capture_window(HWND hwnd, std::vector<BYTE>& px, int& w, int& h) {
    RECT rc;
    if (!GetClientRect(hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return false;
    HDC hdc = GetWindowDC(hwnd);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    // WM_PRINT path first: Qt renders to any DC, so this works even when the
    // window is MINIMIZED or covered. Fall back to the DWM surface if blank.
    PrintWindow(hwnd, mem, 0);
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = rc.right;
    bi.biHeight = -rc.bottom;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    {
        std::vector<BYTE> probe((size_t)rc.right * rc.bottom * 4);
        GetDIBits(mem, bmp, 0, rc.bottom, probe.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);
        bool blank = true;
        for (size_t i = 0; i < probe.size(); i += 101) {
            if (probe[i] != 0) { blank = false; break; }
        }
        if (blank)
            PrintWindow(hwnd, mem, PW_RENDERFULLCONTENT);
    }
    // 3x upscale before OCR: dots and single letters become reliably readable
    // Crop: skip the title bar (top 6%) and the Src column (right 20%) to speed up OCR
    const int SCALE = 5;
    int src_x = 0;
    int src_y = (int)(rc.bottom * 0.06);
    int src_w = (int)(rc.right * 0.80);
    int src_h = rc.bottom - src_y;
    int bigw = src_w * SCALE;
    int bigh = src_h * SCALE;
    HDC mem2 = CreateCompatibleDC(hdc);
    bi.biWidth = bigw;
    bi.biHeight = -bigh;
    void* bits = nullptr;
    HBITMAP bmp2 = CreateDIBSection(mem2, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old2 = SelectObject(mem2, bmp2);
    SetStretchBltMode(mem2, HALFTONE);
    StretchBlt(mem2, 0, 0, bigw, bigh, mem, src_x, src_y, src_w, src_h, SRCCOPY);
    px.resize((size_t)bigw * bigh * 4);
    GetDIBits(mem2, bmp2, 0, bigh, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);
    {
        static bool dbg_saved = false;
        if (!dbg_saved) {
            dbg_saved = true;
            BITMAPFILEHEADER fh{};
            fh.bfType = 0x4D42;
            fh.bfOffBits = sizeof(fh) + sizeof(bi);
            fh.bfSize = fh.bfOffBits + (DWORD)px.size();
            FILE* fp = nullptr;
            fopen_s(&fp, "cap_debug.bmp", "wb");
            if (fp) {
                fwrite(&fh, sizeof(fh), 1, fp);
                bi.biHeight = -bigh;
                fwrite(&bi, sizeof(bi), 1, fp);
                fwrite(px.data(), px.size(), 1, fp);
                fclose(fp);
                dlog("capture debug: saved cap_debug.bmp %dx%d", bigw, bigh);
            }
        }
    }
    memcpy(px.data(), bits, px.size());
    w = bigw;
    h = bigh;
    SelectObject(mem2, old2);
    DeleteObject(bmp2);
    DeleteDC(mem2);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(hwnd, hdc);
    // all zero -> fall back to screen capture (window must be visible)
    bool all_zero = true;
    for (size_t i = 0; i < px.size(); i += 101) {
        if (px[i] != 0) { all_zero = false; break; }
    }
    if (all_zero) {
        POINT p{0, 0};
        ClientToScreen(hwnd, &p);
        HDC sdc = GetDC(nullptr);
        HDC smem = CreateCompatibleDC(sdc);
        HBITMAP sbmp = CreateCompatibleBitmap(sdc, rc.right, rc.bottom);
        HGDIOBJ sold = SelectObject(smem, sbmp);
        BitBlt(smem, 0, 0, rc.right, rc.bottom, sdc, p.x, p.y, SRCCOPY);
        HDC smem2 = CreateCompatibleDC(sdc);
        void* bits2 = nullptr;
        HBITMAP sbmp2 = CreateDIBSection(smem2, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits2, nullptr, 0);
        HGDIOBJ sold2 = SelectObject(smem2, sbmp2);
        SetStretchBltMode(smem2, HALFTONE);
        StretchBlt(smem2, 0, 0, bigw, bigh, smem, src_x, src_y, src_w, src_h, SRCCOPY);
        memcpy(px.data(), bits2, px.size());
        SelectObject(smem2, sold2);
        DeleteObject(sbmp2);
        DeleteDC(smem2);
        SelectObject(smem, sold);
        DeleteObject(sbmp);
        DeleteDC(smem);
        ReleaseDC(nullptr, sdc);
    }
    return true;
}

static bool is_symbol_text(const std::string& s) {
    if (s.size() < 3 || s.size() > 14) return false;
    if (!isalpha((unsigned char)s[0])) return false;   // must start with a letter
    size_t us = s.find('_');
    if (us == std::string::npos) us = s.find('.');
    if (us == std::string::npos) return false;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || c == '_' || c == '.' || c == '^' || c == '-'))
            return false;
    return true;
}

static bool is_price_text(const std::string& s) {
    if (s.empty() || s.size() > 12) return false;
    bool dot = false;
    int digits = 0;
    for (char c : s) {
        if (isdigit((unsigned char)c)) { digits++; continue; }
        if (c == '.' && !dot) { dot = true; continue; }
        return false;
    }
    return digits > 0 && dot;   // require decimal point for a price
}

// 娓氭繃鐟掓担宥嗙槷娓? Sym 0-0.216, Side 0.216-0.308, AucPx 0.490-0.626, CntPx 0.626-0.763
// ---- 畫面變化偵測: 只在視窗內容改變時才跑 OCR ----
static std::unordered_map<HWND, uint64_t> g_last_hash;

static uint64_t image_hash(const std::vector<BYTE>& px, int w, int h) {
    uint64_t hsh = 1469598103934665603ull;
    const int G = 24;
    for (int gy = 0; gy < G; gy++) {
        for (int gx = 0; gx < G; gx++) {
            int x0 = gx * w / G, y0 = gy * h / G;
            int x1 = (gx + 1) * w / G, y1 = (gy + 1) * h / G;
            unsigned sum = 0, n = 0;
            for (int y = y0; y < y1; y += 2)
                for (int x = x0; x < x1; x += 2) {
                    const BYTE* p = &px[(size_t)((size_t)y * w + x) * 4];
                    sum += p[0] + p[1] + p[2];
                    n += 3;
                }
            unsigned char lum = (unsigned char)(sum / (n ? n : 1));
            hsh ^= lum;
            hsh *= 1099511628211ull;
        }
    }
    return hsh;
}

static void collect_ocr_rows(HWND hwnd, std::vector<FwRow>& out) {
    std::vector<BYTE> px;
    int w = 0, h = 0;
    if (!capture_window(hwnd, px, w, h)) return;
    // 畫面沒變 -> 不跑 OCR(常態零開銷,有變化才識別)
    uint64_t hsh = image_hash(px, w, h);
    auto it = g_last_hash.find(hwnd);
    if (it != g_last_hash.end() && it->second == hsh) return;
    g_last_hash[hwnd] = hsh;
    std::vector<OcrToken> words;
    if (!ocr_recognize(px.data(), w, h, words)) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            dlog("follow-window: OCR recognize failed on %dx%d", w, h);
        }
        return;
    }
    static bool dumped = false;
    if (!dumped) {
        dumped = true;
        dlog("follow-window: OCR got %d words from %dx%d capture", (int)words.size(), w, h);
        for (const OcrToken& t : words)
            dlog("  w '%s' x=%.0f y=%.0f w=%.0f h=%.0f", t.text.c_str(), t.x, t.y, t.w, t.h);
    }
    // 绗﹁櫉鍊欓伕鎸夎鍒嗙祫, 姣忚鍙栨渶闀风殑涓€鍊?鎺掗櫎 OCR 纰庣墖)
    // 娉ㄦ剰: 绗﹁櫉鍒楀湪瑕栫獥鏈€宸﹀伌; 瑕栫獥琚媺瀵檪鍒楁槸鍥哄畾鍍忕礌, 鏀惧鍒板乏鍗婂崁閬垮厤鎴柗
    struct SymCand { const OcrToken* t; bool used; };
    std::vector<SymCand> cands;
    for (const OcrToken& sw : words) {
        if (sw.x > 0.5f * w) continue;
        if (!is_symbol_text(sw.text)) continue;
        cands.push_back({&sw, false});
    }
    auto parse_one_row = [&](const OcrToken* best_sym, float cy) {
        float tol = best_sym->h * 0.9f + 4;
        std::string side;
        auto extract_price = [&](float xmin, float xmax) -> double {
            std::vector<const OcrToken*> frags;
            for (const OcrToken& ow : words) {
                float oy = ow.y + ow.h / 2;
                if (fabs(oy - cy) > tol) continue;
                if (ow.x < xmin * w || ow.x >= xmax * w) continue;
                bool digits = !ow.text.empty();
                for (char c : ow.text)
                    if (!isdigit((unsigned char)c)) { digits = false; break; }
                if (digits) frags.push_back(&ow);
            }
            if (frags.empty()) return 0.0;
            std::sort(frags.begin(), frags.end(),
                      [](const OcrToken* a, const OcrToken* b) { return a->x < b->x; });
            std::string d;
            for (auto* f : frags) d += f->text;
            if (d.size() < 3) return 0.0;
            if (d.find('.') != std::string::npos) return atof(d.c_str());
            if (d.size() == 3) d.insert(1, ".");
            else d.insert(d.size() - 2, ".");
            return atof(d.c_str());
        };
        for (const OcrToken& ow : words) {
            float oy = ow.y + ow.h / 2;
            if (fabs(oy - cy) > tol) continue;
            if (ow.x >= 0.25f * w && ow.x < 0.4125f * w &&
                (ow.text == "B" || ow.text == "S" || ow.text == "N"))
                side = ow.text;
        }
        double price = extract_price(0.5875f, 0.8125f);      // AucPx column
        if (price <= 0) price = extract_price(0.75f, 1.0f);  // CntPx column
        FwRow r;
        r.symbol = best_sym->text;
        r.side = side;
        r.price = price;
        out.push_back(r);
    };
    for (size_t i = 0; i < cands.size(); i++) {
        if (cands[i].used) continue;
        const OcrToken* best_sym = cands[i].t;
        float gy = best_sym->y + best_sym->h / 2;
        for (size_t j = i + 1; j < cands.size(); j++) {
            if (cands[j].used) continue;
            float oy = cands[j].t->y + cands[j].t->h / 2;
            if (fabs(oy - gy) <= best_sym->h * 0.9f + 4) {
                cands[j].used = true;
                if (cands[j].t->text.size() > best_sym->text.size()) best_sym = cands[j].t;
            }
        }
        parse_one_row(best_sym, gy);
    }
}
// 鐩存帴璁€鍙栧師鐗堝伐鍏风殑澶辫　蹇収瀛楀吀: 涓嶄緷璩寸暙闈?閬搵/鏈€灏忓寲鐒″奖闊?, 姣绱氬欢閬?
//
// 绲愭(瀵︽脯瑙ｇ⒓):
//   閸? "SYM.REGION_EXCHANGE\0" (濡?"MRVL.NQ_NSDQ")
//   閸?0x69: Side ('B'/'S'/'N')
//   閸?0x70: AucPx  (int64, 鍊?1e8 = 鍍规牸)
//   閸?0x78: CntPx  (int64, /1e8)
//   閸?0x80: 閬犲児   (int64, /1e8)

typedef NTSTATUS(NTAPI* pNtQSI2)(ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS(NTAPI* pNtQO2)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS(NTAPI* pNtQS2)(HANDLE, ULONG, PVOID, ULONG, PULONG);

// SystemExtendedHandleInformation (class 64) layout. The legacy class 16 table
// stores the process id and handle value as 16-bit fields, so a Locator whose
// PID is above 65535 never matched and IMBAL_SNAP was never mapped (no orders).
typedef struct _SH_TABLE_ENTRY_EX {
    PVOID Object;
    ULONG_PTR UniqueProcessId;
    ULONG_PTR HandleValue;
    ULONG GrantedAccess;
    USHORT CreatorBackTraceIndex;
    USHORT ObjectTypeIndex;
    ULONG HandleAttributes;
    ULONG Reserved;
} SH_TABLE_ENTRY_EX;

typedef struct _SH_INFORMATION_EX {
    ULONG_PTR NumberOfHandles;
    ULONG_PTR Reserved;
    SH_TABLE_ENTRY_EX Handles[1];
} SH_INFORMATION_EX;
static const ULONG kSystemExtendedHandleInformation = 64;
#ifdef _WIN64
static_assert(sizeof(SH_TABLE_ENTRY_EX) == 40, "SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX layout (x64)");
static_assert(offsetof(SH_INFORMATION_EX, Handles) == 16, "SYSTEM_HANDLE_INFORMATION_EX layout (x64)");
#endif

typedef struct _USTR2 {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
} USTR2;

typedef struct _OBJ_NAME_INFO {
    USTR2 Name;
} OBJ_NAME_INFO;

typedef struct _SECTION_BASIC_INFO {
    PVOID BaseAddress;
    ULONG AllocationAttributes;
    LARGE_INTEGER MaximumSize;
} SECTION_BASIC_INFO;

// 鎵鹃厤灏嶅伐鍏烽€茬▼鎸佹湁鐨?IMBAL_SNAP 绡€鍗€,鏄犲皠寰屽偝鍥炶鍦?鍛煎彨鑰?Unmap)
static bool map_section_by_name(DWORD pid, const wchar_t* name_part, void** view_out,
                                size_t* size_out) {
    *view_out = nullptr;
    *size_out = 0;
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    auto NtQSI = (pNtQSI2)GetProcAddress(ntdll, "NtQuerySystemInformation");
    auto NtQO = (pNtQO2)GetProcAddress(ntdll, "NtQueryObject");
    auto NtQS = (pNtQS2)GetProcAddress(ntdll, "NtQuerySection");
    if (!NtQSI || !NtQO || !NtQS) return false;

    ULONG size = 1 << 20;
    std::vector<BYTE> buf(size);
    ULONG need = 0;
    NTSTATUS st = NtQSI(kSystemExtendedHandleInformation, buf.data(), size, &need);
    while (st == 0xC0000004) {
        size = need + (1 << 20);
        buf.resize(size);
        st = NtQSI(kSystemExtendedHandleInformation, buf.data(), size, &need);
    }
    if (st != 0) return false;
    auto* info = (SH_INFORMATION_EX*)buf.data();
    const size_t max_entries =
        (buf.size() - offsetof(SH_INFORMATION_EX, Handles)) / sizeof(SH_TABLE_ENTRY_EX);
    const size_t count = (size_t)info->NumberOfHandles < max_entries
                             ? (size_t)info->NumberOfHandles : max_entries;
    bool ok = false;
    for (size_t i = 0; i < count; i++) {
        auto& h = info->Handles[i];
        if (h.UniqueProcessId != (ULONG_PTR)pid) continue;
        HANDLE proc = OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid);
        if (!proc) continue;
        HANDLE dup = nullptr;
        BOOL d = DuplicateHandle(proc, (HANDLE)(ULONG_PTR)h.HandleValue,
                                 GetCurrentProcess(), &dup, FILE_MAP_READ | SECTION_QUERY, FALSE, 0);
        CloseHandle(proc);
        if (!d || !dup) continue;
        ULONG nsize = 0;
        std::vector<BYTE> nbuf(512);
        st = NtQO(dup, 1 /*ObjectNameInformation*/, nbuf.data(), (ULONG)nbuf.size(), &nsize);
        if (st == 0xC0000004 || nsize > nbuf.size()) {
            nbuf.resize(nsize);
            st = NtQO(dup, 1, nbuf.data(), (ULONG)nbuf.size(), &nsize);
        }
        if (st == 0) {
            auto* oi = (OBJ_NAME_INFO*)nbuf.data();
            if (oi->Name.Length > 0) {
                std::wstring n(oi->Name.Buffer, oi->Name.Length / 2);
                if (n.find(name_part) != std::wstring::npos) {
                    SECTION_BASIC_INFO sbi{};
                    ULONG ret = 0;
                    if (NtQS(dup, 0 /*SectionBasicInformation*/, &sbi, sizeof(sbi), &ret) == 0 &&
                        sbi.MaximumSize.QuadPart > 0) {
                        long long want = sbi.MaximumSize.QuadPart;
                        if (want > 64 * 1024 * 1024) want = 64 * 1024 * 1024;
                        void* view = MapViewOfFile(dup, FILE_MAP_READ, 0, 0, (size_t)want);
                        if (view) {
                            *view_out = view;
                            *size_out = (size_t)want;
                            ok = true;
                        }
                    }
                }
            }
        }
        CloseHandle(dup);
        if (ok) break;
    }
    return ok;
}

// 鎺冩弿蹇収, 瑙ｆ瀽鎵€鏈夊け琛¤閷?

static bool map_imbal_snap(DWORD pid, void** view_out, size_t* size_out) {
    return map_section_by_name(pid, L"IMBAL_SNAP", view_out, size_out);
}
static void parse_snap_rows(const BYTE* p, size_t size, std::vector<FwRow>& rows) {
    for (size_t i = 0; i + 0x90 < size; i++) {
        if (!isupper((unsigned char)p[i])) continue;
        // 閸? 鍙垪鍗扮铏熷瓧鍏?
        size_t j = i;
        while (j < i + 20 &&
               (isalnum((unsigned char)p[j]) || p[j] == '.' || p[j] == '_' ||
                p[j] == '^' || p[j] == '-'))
            j++;
        size_t klen = j - i;
        if (klen < 5 || klen > 15) continue;
        bool has_sep = false;
        for (size_t k = i; k < j; k++)
            if (p[k] == '.' || p[k] == '_') { has_sep = true; break; }
        if (!has_sep) continue;
        char side = (char)p[i + 0x69];
        if (side != 'B' && side != 'S' && side != 'N') continue;
        long long auc_raw;
        memcpy(&auc_raw, p + i + 0x70, 8);
        double auc = auc_raw / 1e8;
        if (auc <= 0 || auc > 1e6) continue;
        long long cnt_raw = 0;
        memcpy(&cnt_raw, p + i + 0x78, 8);
        double cnt = cnt_raw / 1e8;
        // 绗﹁櫉 = 閸电涓€娈?鍒扮涓€鍊?'.' 鎴?'_')
        // 符號 = 鍵去掉最後一段 _EXCH (MRVL.NQ_NSDQ -> MRVL.NQ, APUS.AM_NYSE -> APUS.AM)
        std::string key((const char*)p + i, klen);
        size_t us = key.rfind('_');
        std::string sym = (us != std::string::npos && us > 2) ? key.substr(0, us) : key;
        if (sym.size() < 2 || sym.size() > 14) continue;
        FwRow r;
        r.symbol = sym;
        r.side = std::string(1, side);
        r.price = auc;
        r.price2 = (cnt > 0 && cnt < 1e6) ? cnt : 0;
        rows.push_back(r);
    }
}

// 鏁告摎椹呭嫊璺熼毃绶氱▼: 鐩存帴璁€蹇収涓嬪柈(鐒＄暙闈緷璩?
static void snapshot_follow_thread_main() {
    dlog("snapshot-follow: reading IMBAL_SNAP shared memory (no screen dependency)");
    std::unordered_set<std::string> fired;
    if (!fired_load(fired)) return;
    std::unordered_set<std::string> logged_keys;
    while (g_app.running.load() && !g_persistence_failed.load()) {
        if (g_cfg.follow_pid <= 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        void* view = nullptr;
        size_t size = 0;
        if (!map_imbal_snap((DWORD)g_cfg.follow_pid, &view, &size)) {
            if (logged_keys.empty())
                dlog("snapshot-follow: cannot map IMBAL_SNAP for pid %d", g_cfg.follow_pid);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        std::vector<FwRow> rows;
        parse_snap_rows((const BYTE*)view, size, rows);
        static int poll_n = 0;
        if (++poll_n % 10 == 0)
            dlog("snapshot-follow: parsed %d imbalance rows", (int)rows.size());
        int enqueued = 0;
        for (const FwRow& r : rows) {
            if (!in_window(now_hms(), g_cfg.window)) continue;   // outside time window: skip
            if (r.price <= 0) continue;
            if (fired.count(r.symbol)) continue;
            if (!g_cfg.side.empty() && r.side != g_cfg.side) continue;
            std::string os = (r.side == "S") ? "Sell" : "Buy";
            if (r.side != "B" && r.side != "S") continue;
            fired.insert(r.symbol);
            OrderRequest q;
            q.symbol = r.symbol;
            q.side = os;
            q.price = apply_cushion(r.price, os == "Buy");
            q.size = g_cfg.shares;
            q.t0_us = now_us();
            QueuePushResult pushed = g_app.queue.push_persisted(q);
            if (pushed == QueuePushResult::queued) enqueued++;
            else if (pushed == QueuePushResult::full) {
                fired.erase(r.symbol);
                dlog("snapshot-follow: queue full, drop %s", r.symbol.c_str());
            } else if (pushed == QueuePushResult::persistence_error) break;
        }
        if (enqueued)
            dlog("snapshot-follow: enqueued %d new order(s)", enqueued);
        UnmapViewOfFile(view);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}
// ================= 鐗堟ā鍖归厤绗﹁櫉璀樺垾(涓嶄緷璩?OCR) =================
// 鐢ㄥ伐鍏疯嚜韬殑瀛楅珨(MS Shell Dlg 2, 8pt)娓叉煋鍊欓伕绗﹁櫉, 鑸囪绐楁埅鍦栭€愬儚绱犳瘮灏?
// PrintWindow(WM_PRINT) 灏嶆渶灏忓寲/琚伄鎿嬭绐楀悓妯ｆ湁鏁?
struct GlyphTmpl {
    int w, h;                       // template bitmap size (1x px)
    std::vector<POINT> dark;        // dark pixel offsets
    int x0, y0;                     // bbox origin inside bitmap
};

struct TmplBitmap {
    int w = 0, h = 0;
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;   // dark bbox
    int dark_total = 0;
    std::vector<BYTE> m;            // 0/1 mask
};

static const TmplBitmap* render_text_mask(const std::string& text, int fontH) {
    static std::unordered_map<std::string, TmplBitmap> cache;
    std::string key = text + "#" + std::to_string(fontH);
    auto it = cache.find(key);
    if (it != cache.end()) return &it->second;
    HDC dc = CreateCompatibleDC(nullptr);
    int w = 160, h = fontH + 10;
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = w;
    bi.biHeight = -h;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    RECT rc{0, 0, w, h};
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &rc, white);
    DeleteObject(white);
    HFONT font = CreateFontA(-fontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, "MS Shell Dlg 2");
    HGDIOBJ oldf = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    TextOutA(dc, 2, 2, text.c_str(), (int)text.size());
    SelectObject(dc, oldf);
    DeleteObject(font);
    TmplBitmap tb;
    tb.w = w;
    tb.h = h;
    tb.m.assign((size_t)w * h, 0);
    const BYTE* p = (const BYTE*)bits;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const BYTE* q = p + ((size_t)y * w + x) * 4;
            int lum = (q[0] + q[1] + q[2]) / 3;
            if (lum < 128) {
                tb.m[(size_t)y * w + x] = 1;
                tb.dark_total++;
                if (tb.x1 < 0) { tb.x0 = tb.x1 = x; tb.y0 = tb.y1 = y; }
                else {
                    if (x < tb.x0) tb.x0 = x;
                    if (x > tb.x1) tb.x1 = x;
                    if (y < tb.y0) tb.y0 = y;
                    if (y > tb.y1) tb.y1 = y;
                }
            }
        }
    }
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    auto res = cache.emplace(key, std::move(tb));
    return &res.first->second;
}

// 灏嶅叐寮?0/1 mask 鍋氭渶浣充綅绉婚噸鐤婅鍒?浣嶇Щ鎼滅储 卤2)
static float mask_score(const BYTE* cell, int cw, int ch, const BYTE* tm, int tw, int th,
                        int ox, int oy) {
    int inter = 0, tcount = 0;
    for (int y = 0; y < th; y++) {
        int cy = y + oy;
        for (int x = 0; x < tw; x++) {
            if (!tm[(size_t)y * tw + x]) continue;
            tcount++;
            if (cy < 0 || cy >= ch) continue;
            int cx = x + ox;
            bool hit = false;
            for (int dy = -1; dy <= 1 && !hit; dy++) {
                int yy = cy + dy;
                if (yy < 0 || yy >= ch) continue;
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = cx + dx;
                    if (xx < 0 || xx >= cw) continue;
                    if (cell[(size_t)yy * cw + xx]) { hit = true; break; }
                }
            }
            if (hit) inter++;
        }
    }
    return tcount ? (float)inter / (float)tcount : 0.0f;
}

// 鎺冩弿瑕栫獥绗﹁櫉鍒? 鐢ㄧ増妯″尮閰嶅緱鍑烘瘡涓€琛岀殑绗﹁櫉.
// lexicon = 鍏变韩瑷樻喍楂斾腑鐨勫叏閮ㄧ铏?鍊欓伕闆?. 杩斿洖鍖归厤鍒扮殑琛?
static void collect_symbols_template(HWND hwnd,
                                     const std::unordered_map<std::string, FwRow>& lexicon,
                                     std::vector<FwRow>& out) {
    if (lexicon.empty()) return;
    RECT rc;
    if (!GetClientRect(hwnd, &rc) || rc.right < 120 || rc.bottom < 40) return;
    HDC hdc = GetWindowDC(hwnd);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    std::vector<BYTE> px((size_t)rc.right * rc.bottom * 4);
    auto grab = [&](UINT flag) {
        PrintWindow(hwnd, mem, flag);
        BITMAPINFOHEADER bi{};
        bi.biSize = sizeof(bi);
        bi.biWidth = rc.right;
        bi.biHeight = -rc.bottom;
        bi.biPlanes = 1;
        bi.biBitCount = 32;
        bi.biCompression = BI_RGB;
        GetDIBits(mem, bmp, 0, rc.bottom, px.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);
    };
    grab(0);
    {
        bool blank = true;
        for (size_t i = 0; i < px.size(); i += 4001) {
            if (px[i] != 0) { blank = false; break; }
        }
        if (blank) {
            grab(PW_RENDERFULLCONTENT);   // 被遮挡/最小化: flag0 可能空白, 再试 FULLCONTENT
            blank = true;
            for (size_t i = 0; i < px.size(); i += 4001) {
                if (px[i] != 0) { blank = false; break; }
            }
        }
        if (blank) return;
    }
    // 蹇€熻畩鍖栧伒娓?璺抽亷鏈畩鐣潰)
    static std::unordered_map<HWND, size_t> last_hash;
    size_t h = 1469598103934665603ull;
    for (size_t i = 0; i < px.size(); i += 37) {
        h ^= px[i];
        h *= 1099511628211ull;
    }
    auto lh = last_hash.find(hwnd);
    if (lh != last_hash.end() && lh->second == h) return;
    last_hash[hwnd] = h;

    int W = rc.right, H = rc.bottom;
    auto lum_at = [&](int x, int y) -> int {
        const BYTE* q = px.data() + ((size_t)y * W + x) * 4;
        return (q[0] + q[1] + q[2]) / 3;
    };
    // 琛屽垎娈? 鍦ㄧ铏熷垪(x=4..96)鎵炬殫鍍忕礌琛?
    int sym_w = 100;   // XML: Column Width=100
    if (sym_w > W - 8) sym_w = W - 8;
    std::vector<int> rowcnt(H, 0);
    for (int y = 0; y < H; y++) {
        int c = 0;
        for (int x = 4; x < sym_w - 4; x++)
            if (lum_at(x, y) < 110) c++;
        rowcnt[y] = c;
    }
    std::vector<std::pair<int, int>> bands;
    int y0 = -1;
    for (int y = 0; y < H; y++) {
        if (rowcnt[y] >= 2) {
            if (y0 < 0) y0 = y;
        } else if (y0 >= 0) {
            if (y - y0 >= 5) bands.push_back({y0, y});
            y0 = -1;
        }
    }
    if (y0 >= 0 && H - y0 >= 5) bands.push_back({y0, H});
    if (bands.size() <= 1) return;   // 鍙湁琛ㄩ牠鎴栫┖鐧?
    bands.erase(bands.begin());      // 鍘绘帀琛ㄩ牠("Sym")
    // 娓叉煋鍊欓伕鐗堟ā(瀛楅珮鑸囧闅涜楂樺尮閰? 8pt 鈮?11px @96dpi)
    int fontH = 11;
    int est = bands[0].second - bands[0].first;
    if (est > 0) fontH = est + 3;
    // 鍊欓伕: 鍙湁鍚?'.' 鐨勫畬鏁寸铏?
    std::vector<std::pair<const std::string*, const TmplBitmap*>> cands;
    for (const auto& kv : lexicon) {
        if (kv.first.size() < 3 || kv.first.size() > 12) continue;
        if (kv.first.find('.') == std::string::npos) continue;
        cands.push_back({&kv.first, render_text_mask(kv.first, fontH)});
    }
    // 姣忚: 鍙栫铏熷垪鍦栧儚, 鐗堟ā鍖归厤
    int cellx = 2, cellw = sym_w - 4;
    for (auto& bd : bands) {
        int ry0 = bd.first - 1, ry1 = bd.second + 1;
        if (ry0 < 0) ry0 = 0;
        if (ry1 > H) ry1 = H;
        int ch = ry1 - ry0;
        if (ch < 6) continue;
        std::vector<BYTE> cell((size_t)cellw * ch, 0);
        int dark_total = 0;
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cellw; x++) {
                if (lum_at(cellx + x, ry0 + y) < 110) {
                    cell[(size_t)y * cellw + x] = 1;
                    dark_total++;
                }
            }
        if (dark_total < 8) continue;
        // 儲存格暗像素包圍盒
        int cx0 = cellw, cy0 = ch, cx1 = -1, cy1 = -1;
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cellw; x++)
                if (cell[(size_t)y * cellw + x]) {
                    if (x < cx0) cx0 = x;
                    if (x > cx1) cx1 = x;
                    if (y < cy0) cy0 = y;
                    if (y > cy1) cy1 = y;
                }
        if (cx1 < 0) continue;
        const std::string* best = nullptr;
        float best_sc = 0;
        float second_sc = 0;
        for (const auto& c : cands) {
            const TmplBitmap* tm = c.second;
            if (tm->x1 < 0 || tm->dark_total < 4) continue;
            // 寬度前置篩選: 符號串寬度差 >3px 直接淘汰
            int tw_w = tm->x1 - tm->x0;
            int c_w = cx1 - cx0;
            if (tw_w > c_w + 3 || c_w > tw_w + 3) continue;
            // 以暗像素包圍盒左上角對齊, 再搜索 ±1 微調
            int base_ox = cx0 - tm->x0;
            int base_oy = cy0 - tm->y0;
            float sc = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    float s = mask_score(cell.data(), cellw, ch, tm->m.data(), tm->w, tm->h,
                                         base_ox + dx, base_oy + dy);
                    if (s > sc) sc = s;
                }
            if (sc > best_sc) {
                second_sc = best_sc;
                best_sc = sc;
                best = c.first;
            } else if (sc > second_sc) {
                second_sc = sc;
            }
        }
        if (best && best_sc >= 0.60f && best_sc - second_sc >= 0.04f) {
            FwRow r;
            r.symbol = *best;
            r.side = "";
            r.price = 0;
            out.push_back(r);
        }
        dlog("template: band y=%d-%d dark=%d best='%s' score=%.2f second=%.2f",
             bd.first, bd.second, dark_total, best ? best->c_str() : "-", best_sc, second_sc);
    }
}
// ================= CSV 灏庡嚭鐩ｆ帶妯″紡(Ctrl+E / Export Imbalance Data) =================
// 鐢ㄦ埗鍦ㄥ師鐗?Imbalance Locator 涓彸閸?-> Export Imbalance Data (Ctrl+E),
// 灏庡嚭鐨?CSV 灏辨槸"绡╅伕寰岀殑鏁告摎". 寮曟搸鐩ｆ帶瑭叉枃浠? 涓€鏈夋洿鏂扮珛鍗虫寜琛屼笅鍠?
// 鏂瑰悜/鍍规牸鐩存帴鍙栬嚜 CSV(AucPx 娆?, 涓嶄緷璩寸暙闈? 閬搵/鏈€灏忓寲鍧囩劇褰遍熆.
struct CsvCols {
    int sym = -1, side = -1, auc = -1, cnt = -1, size = -1, pv = -1;
};

static std::string csv_trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '"')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '"')) b--;
    return s.substr(a, b - a);
}

static void csv_split(const std::string& line, std::vector<std::string>& out) {
    out.clear();
    std::string cur;
    bool inq = false;
    for (char c : line) {
        if (c == '"') { inq = !inq; continue; }
        if (c == ',' && !inq) { out.push_back(csv_trim(cur)); cur.clear(); continue; }
        cur += c;
    }
    out.push_back(csv_trim(cur));
}

static bool csv_find_columns(const std::vector<std::string>& hdr, CsvCols& cols) {
    for (size_t i = 0; i < hdr.size(); i++) {
        std::string h;
        for (char c : hdr[i]) h += (char)tolower((unsigned char)c);
        if (cols.sym < 0 && h.find("sym") != std::string::npos) { cols.sym = (int)i; continue; }
        if (cols.side < 0 && h.find("side") != std::string::npos) { cols.side = (int)i; continue; }
        if (cols.auc < 0 && h.find("auc") != std::string::npos) { cols.auc = (int)i; continue; }
        if (cols.cnt < 0 && h.find("cnt") != std::string::npos) { cols.cnt = (int)i; continue; }
        if (cols.size < 0 && h.find("size") != std::string::npos) { cols.size = (int)i; continue; }
        if (cols.pv < 0 && (h == "pv" || h.find("pv") == 0)) { cols.pv = (int)i; continue; }
    }
    return cols.sym >= 0 && (cols.auc >= 0 || cols.cnt >= 0);
}

static void csv_watch_thread_main() {
    const std::string path = g_cfg.watch_csv;
    dlog("csv-watch: watching '%s' (export via Ctrl+E in Imbalance Locator)", path.c_str());
    std::unordered_set<std::string> fired;
    FILETIME last_write{};
    long long last_size = -1;
    bool first_seen = false;
    while (g_app.running.load()) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            continue;
        }
        bool changed = !first_seen ||
                       CompareFileTime(&fad.ftLastWriteTime, &last_write) != 0 ||
                       ((long long)fad.nFileSizeLow != last_size);
        if (!changed) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }
        // 绛夋枃浠跺瀹?澶у皬绌╁畾)
        long long s1 = (long long)fad.nFileSizeLow;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        WIN32_FILE_ATTRIBUTE_DATA fad2{};
        if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad2)) continue;
        if ((long long)fad2.nFileSizeLow != s1) continue;
        first_seen = true;
        last_write = fad2.ftLastWriteTime;
        last_size = (long long)fad2.nFileSizeLow;

        std::ifstream in(path, std::ios::binary);
        if (!in) {
            dlog("csv-watch: cannot open '%s'", path.c_str());
            continue;
        }
        std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        // 绲变竴鎻涜涓﹂€愯瑙ｆ瀽
        std::vector<std::string> lines;
        {
            std::string cur;
            for (char c : data) {
                if (c == '\n') { lines.push_back(cur); cur.clear(); }
                else if (c != '\r') cur += c;
            }
            if (!cur.empty()) lines.push_back(cur);
        }
        CsvCols cols;
        size_t start = 0;
        bool have_hdr = false;
        for (size_t i = 0; i < lines.size() && i < 5; i++) {
            std::vector<std::string> f;
            csv_split(lines[i], f);
            if (csv_find_columns(f, cols)) { start = i + 1; have_hdr = true; break; }
        }
        if (!have_hdr) {
            dlog("csv-watch: header not recognized (%d lines)", (int)lines.size());
            continue;
        }
        // 導出只更新"符號白名單"(篩選結果的票), 下單由實時快照線程按白名單即時觸發
        std::unordered_set<std::string> wl;
        for (size_t i = start; i < lines.size(); i++) {
            if (lines[i].empty()) continue;
            std::vector<std::string> f;
            csv_split(lines[i], f);
            if (cols.sym < 0 || cols.sym >= (int)f.size()) continue;
            std::string sym = f[cols.sym];
            if (!sym.empty()) wl.insert(sym);
        }
        g_csv_last_rows.store((int)lines.size() - (int)start);
        bool uia_on = g_cfg.whitelist_uia && g_cfg.follow_pid > 0;
        if (uia_on && !g_wl_uia_stale.load()) {
            size_t uia_n = 0;
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                uia_n = g_whitelist.size();
            }
            if (uia_n == 0 && !wl.empty()) {
                dlog("csv-watch: UIA whitelist empty but export has %d rows -> applying export",
                     (int)wl.size());
            } else {
                if (wl.size() > uia_n + 2)
                    dlog("csv-watch: WARNING export rows=%d but UIA whitelist=%d (UIA may be partial)",
                         (int)wl.size(), (int)uia_n);
                else
                    dlog("csv-watch: export ignored, UIA whitelist is live (rows=%d)",
                         (int)wl.size());
                continue;
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_wl_mtx);
            g_whitelist.swap(wl);
            g_whitelist_ready = true;
            g_wl_ver.fetch_add(1, std::memory_order_release);
        }
        dlog("csv-watch: whitelist updated: %d symbols (from export rows=%d)",
             (int)g_whitelist.size(), (int)lines.size() - (int)start);
    }
}

// Size is the only volume field within the known CIRC record bounds.
static void parse_circ_sizes(const BYTE* p, size_t size,
                             std::unordered_map<std::string, CircInfo>& out) {
    const size_t REC = 135;
    size_t n = size / REC;
    for (size_t k = 0; k < n; k++) {
        const BYTE* r = p + k * REC;
        char sym[25] = {0};
        for (int j = 0; j < 24; j++) {
            BYTE c = r[0x38 + j];
            if (c < 32 || c >= 127) break;
            sym[j] = (char)c;
        }
        if (!sym[0]) continue;
        // 校驗: 含 '.' 的符號 + 價格合理
        bool sep = false;
        for (int j = 0; sym[j]; j++)
            if (sym[j] == '.') { sep = true; break; }
        if (!sep) continue;
        long long px;
        memcpy(&px, r + 0x20, 8);
        if (px <= 0 || px > (long long)1e13) continue;
        long long sz;
        memcpy(&sz, r + 0x78, 8);
        if (sz <= 0 || sz > (long long)1e10) continue;
        CircInfo ci;
        ci.size = sz;
        out[std::string(sym)] = ci;   // 同一符號多條時以較新的為準(掃描順序即時間序)
    }
}

// ================= 實時快照下單(毫秒級) =================
// 高頻輪詢 IMBAL_SNAP 共享記憶體; 篩選白名單內的符號一出現就立即下單.
// 數據源與原版工具同源, 遮擋/最小化無影響, 延遲 ≈ 輪詢間隔.
// 寤虹珛绗﹁櫉 -> SNAP 閸靛亸绉?绱㈠紩(鍏ㄦ巸涓€娆? ~5s 鎴栫敤鎴跺悕鍠畩鏇存檪閲嶅缓)
// The index and both real-time paths must agree on exact key boundaries.
// Offsets come from a byte scan, not a trusted table of record starts.
static std::string_view snap_symbol_at(const BYTE* p, size_t size, size_t off) {
    const auto key_char = [](BYTE c) {
        return isalnum(c) || c == '.' || c == '_' || c == '^' || c == '-' || c == '/';
    };
    if (off >= size || size - off < 0x80 || !isupper(p[off]) ||
        (off && key_char(p[off - 1]))) return {};
    size_t len = 0;
    while (len <= 15 && key_char(p[off + len])) ++len;
    if (len < 5 || len > 15 || p[off + len] != 0) return {};
    const std::string_view key(reinterpret_cast<const char*>(p + off), len);
    const auto sep = key.rfind('_');
    const auto symbol = key.substr(0, sep);
    if (symbol.find('.') == symbol.npos || key.find('/') != key.npos) return {};
    return symbol;
}

static bool snap_price(const BYTE* row, long long& raw) {
    memcpy(&raw, row + 0x70, sizeof(raw));
    return raw > 0 && raw <= 100000000000000LL;
}

// Never let record order choose between actionable quotes, even if their
// last "_EXCH" components differ. Retain N-only slots for fast transitions.
static std::unordered_set<std::string> rebuild_snap_index(const BYTE* p, size_t size,
                                                         std::unordered_map<std::string, size_t>& idx) {
    idx.clear();
    std::unordered_set<std::string> conflicts;
    std::unordered_map<std::string, size_t> neutral;
    for (size_t i = 0; i + 0x80 <= size; ++i) {
        const char side = static_cast<char>(p[i + 0x69]);
        if (side != 'B' && side != 'S' && side != 'N') continue;
        const auto sym = snap_symbol_at(p, size, i);
        long long raw;
        if (sym.empty() || !snap_price(p + i, raw)) continue;
        if (side == 'N') neutral.emplace(sym, i);
        else if (!idx.emplace(sym, i).second) conflicts.emplace(sym);
    }
    idx.merge(neutral);
    for (const auto& sym : conflicts) idx.erase(sym);
    return conflicts;
}

// ================= 瀵︽檪蹇収涓嬪柈(寰绱氳畝鍙? =================
// 鐧藉悕鍠铏熷厛寤虹珛 鍋忕Щ绱㈠紩, 鐔卞惊鐠板彧鍋?2 娆″収瀛樿畝鍙?鍋?鍍?, 杓 2ms.
// ================= 已下單去重持久化 =================
// 防止 Stop/Start、引擎重啟導致同一票重複下單; 每個交易日(美東日期)自動重置.
// 注意: 必須用美東交易日, 否則非美東時區的設備會在美東盤中重置去重記錄,
// 導致收盤競價時對開盤已下過的票重複下單.
static std::string eastern_day(const SYSTEMTIME& utc) {
    struct EasternZone {
        DYNAMIC_TIME_ZONE_INFORMATION info{};
        bool found = false;
    };
    static const EasternZone zone = [] {
        EasternZone result;
        for (DWORD i = 0;; ++i) {
            const DWORD status = EnumDynamicTimeZoneInformation(i, &result.info);
            if (status != ERROR_SUCCESS) break;
            if (wcscmp(result.info.TimeZoneKeyName, L"Eastern Standard Time") == 0) {
                result.found = true;
                break;
            }
        }
        return result;
    }();
    SYSTEMTIME eastern{};
    if (!zone.found || !SystemTimeToTzSpecificLocalTimeEx(&zone.info, &utc, &eastern))
        return {};
    char buf[16];
    sprintf_s(buf, "%04u-%02u-%02u", eastern.wYear, eastern.wMonth, eastern.wDay);
    return std::string(buf);
}

static std::string today_str() {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    return eastern_day(utc);
}

static void fired_file_paths(std::string& file) {
    char dir[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    char* slash = strrchr(dir, '\\');
    if (slash) *(slash + 1) = 0;
    file = std::string(dir) + "fired_" + g_cfg.engine_id + ".txt";
}

static std::string reconciliation_marker_path() {
    std::string fired_path;
    fired_file_paths(fired_path);
    return fired_path + ".review";
}

static FILE* g_fired_f = nullptr;
static std::string g_fired_day;

static bool fired_error(const char* reason, const std::string& path) {
    g_persistence_failed.store(true, std::memory_order_release);
    request_review_notification();
    dlog("ERROR fired-state: %s (%s); ordering blocked", reason, path.c_str());
    return false;
}

// Path of the review marker this process has already written and flushed. Only
// reconcile_after_confirmation deletes the marker, so while that file still exists it is
// already durable and rewriting it before every order would only add a disk flush.
// Guarded by g_fired_file_mtx, like every caller.
static std::string g_review_marker_committed;

static bool ensure_reconciliation_marker() {
    const std::string path = reconciliation_marker_path();
    if (!g_review_marker_committed.empty()) {
        const DWORD attributes = GetFileAttributesA(path.c_str());
        if (g_review_marker_committed == path && attributes != INVALID_FILE_ATTRIBUTES &&
            !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            return true;
        g_review_marker_committed.clear();
    }
    HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL |
                              FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return fired_error("cannot open review marker", path);
    static const char marker[] = "REVIEW\n";
    DWORD written = 0;
    const bool wrote = WriteFile(file, marker, sizeof(marker) - 1, &written, nullptr) != 0 &&
                       written == sizeof(marker) - 1;
    const bool flushed = wrote && FlushFileBuffers(file) != 0;
    const bool closed = CloseHandle(file) != 0;
    if (!flushed || !closed) return fired_error("cannot commit review marker", path);
    g_review_marker_committed = path;
    return true;
}

static bool fired_read(const std::string& path, std::string& day,
                       std::unordered_set<std::string>* fired, bool all_days = false) {
    day.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        DWORD attr = GetFileAttributesA(path.c_str());
        DWORD error = GetLastError();
        if (attr == INVALID_FILE_ATTRIBUTES && error == ERROR_FILE_NOT_FOUND)
            return true;
        return fired_error("cannot open state file", path);
    }
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > 16 * 1024 * 1024)
        return fired_error("invalid state file size", path);
    in.seekg(-1, std::ios::end);
    char last = 0;
    if (!in.get(last) || last != '\n')
        return fired_error("incomplete state file", path);
    in.seekg(0, std::ios::beg);
    if (!std::getline(in, day)) return fired_error("cannot read trading date", path);
    if (!day.empty() && day.back() == '\r') day.pop_back();
    if (day.size() != 10 || day[4] != '-' || day[7] != '-')
        return fired_error("invalid trading date", path);
    for (size_t i = 0; i < day.size(); ++i) {
        if (i != 4 && i != 7 && (day[i] < '0' || day[i] > '9'))
            return fired_error("invalid trading date", path);
    }
    const int year = (day[0] - '0') * 1000 + (day[1] - '0') * 100 +
                     (day[2] - '0') * 10 + day[3] - '0';
    const int month = (day[5] - '0') * 10 + day[6] - '0';
    const int date = (day[8] - '0') * 10 + day[9] - '0';
    static const int days_in_month[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1 || month < 1 || month > 12)
        return fired_error("invalid trading date", path);
    int days = days_in_month[month - 1];
    if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))
        ++days;
    if (date < 1 || date > days) return fired_error("invalid trading date", path);
    const std::string today = today_str();
    if (today.empty()) return fired_error("cannot determine Eastern trading date", path);
    if (day > today) return fired_error("state date is in the future", path);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        for (unsigned char ch : line) {
            if (ch < 0x21 || ch > 0x7e)
                return fired_error("invalid symbol in state file", path);
        }
        if (fired && (all_days || day == today) && !line.empty()) fired->insert(line);
    }
    if (in.bad()) return fired_error("cannot read complete state file", path);
    return true;
}

// Shared by all updated engine instances beside this executable.
static std::string g_shared_fired_root;

static SharedClaim write_shared_claim(const std::string& root, const std::string& day,
                                      const std::string& symbol) {
    if (symbol.empty() || symbol.size() > 64) {
        fired_error("invalid shared claim symbol", root);
        return SharedClaim::error;
    }
    static const char hex[] = "0123456789ABCDEF";
    std::string path = root + "\\" + day + "_";
    for (unsigned char ch : symbol) {
        if (ch < 0x21 || ch > 0x7e) {
            fired_error("invalid shared claim symbol", root);
            return SharedClaim::error;
        }
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
        path += hex[ch >> 4];
        path += hex[ch & 15];
    }
    HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
            return SharedClaim::duplicate;
        fired_error("cannot create shared claim", path);
        return SharedClaim::error;
    }
    DWORD written = 0;
    const bool committed = WriteFile(file, "1", 1, &written, nullptr) && written == 1 &&
                           FlushFileBuffers(file);
    const bool closed = CloseHandle(file) != 0;
    if (committed && closed) return SharedClaim::reserved;
    // Do not erase a claim after an uncertain write. A later engine must skip it.
    fired_error("cannot commit shared claim", path);
    return SharedClaim::error;
}

static SharedClaim reserve_shared_fired(const std::string& symbol, std::string& day) {
    std::lock_guard<std::mutex> lock(g_fired_file_mtx);
    if (g_persistence_failed.load(std::memory_order_acquire)) return SharedClaim::error;
    // In-process test entry points can exercise the local persistence layer in isolation.
    if (g_shared_fired_root.empty()) return SharedClaim::reserved;
    day = today_str();
    if (day.empty()) {
        fired_error("cannot determine Eastern trading date", g_shared_fired_root);
        return SharedClaim::error;
    }
    return write_shared_claim(g_shared_fired_root, day, symbol);
}

static bool import_local_fired(const std::string& directory, const std::string& root) {
    const std::string today = today_str();
    if (today.empty()) return fired_error("cannot determine Eastern trading date", root);
    WIN32_FIND_DATAA item{};
    const std::string pattern = directory + "fired_*.txt";
    HANDLE files = FindFirstFileA(pattern.c_str(), &item);
    if (files == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) return true;
        return fired_error("cannot enumerate prior fired records", pattern);
    }
    bool ok = true;
    for (;;) {
        const std::string path = directory + item.cFileName;
        if (item.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
            ok = fired_error("invalid prior fired record", path);
            break;
        }
        std::string day;
        std::unordered_set<std::string> symbols;
        if (!fired_read(path, day, &symbols, true) || day.empty()) {
            ok = fired_error("cannot import prior fired record", path);
            break;
        }
        if (day == today) {
            for (const auto& symbol : symbols) {
                if (write_shared_claim(root, today, symbol) == SharedClaim::error) {
                    ok = false;
                    break;
                }
            }
        }
        if (!ok) break;
        if (!FindNextFileA(files, &item)) {
            if (GetLastError() != ERROR_NO_MORE_FILES)
                ok = fired_error("incomplete enumeration of prior fired records", pattern);
            break;
        }
    }
    FindClose(files);
    if (ok && today_str() != today) return fired_error("trading date changed during import", root);
    return ok;
}

static bool initialize_shared_fired(const std::string& directory) {
    const std::string root = directory + "order_claims";
    if (!CreateDirectoryA(root.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return fired_error("cannot create shared claim directory", root);
    const DWORD attr = GetFileAttributesA(root.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
        (attr & FILE_ATTRIBUTE_REPARSE_POINT))
        return fired_error("invalid shared claim directory", root);

    // Take exclusive access so no engine can queue an order before migration completes.
    const std::string migration = root + "\\import-v1";
    HANDLE file = INVALID_HANDLE_VALUE;
    const ULONGLONG start = GetTickCount64();
    do {
        file = CreateFileA(migration.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (file != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_SHARING_VIOLATION) break;
        Sleep(10);
    } while (GetTickCount64() - start < 5000);
    if (file == INVALID_HANDLE_VALUE) return fired_error("cannot open shared migration state", migration);

    char marker[2];
    DWORD read = 0;
    bool ok = ReadFile(file, marker, sizeof(marker), &read, nullptr) != 0;
    if (ok && read == 0) {
        DWORD written = 0;
        ok = import_local_fired(directory, root) &&
             WriteFile(file, "1", 1, &written, nullptr) && written == 1 && FlushFileBuffers(file);
    } else if (ok) {
        ok = read == 1 && marker[0] == '1';
    }
    const bool closed = CloseHandle(file) != 0;
    if (!ok || !closed) return fired_error("cannot verify shared migration state", migration);
    g_shared_fired_root = root;
    return true;
}

static bool fired_load(std::unordered_set<std::string>& fired) {
    std::lock_guard<std::mutex> flatten_lock(g_flatten_lifecycle.mtx);
    std::lock_guard<std::mutex> lk(g_fired_file_mtx);
    if (g_persistence_failed.load(std::memory_order_acquire)) return false;
    std::string path, day;
    fired_file_paths(path);
    std::unordered_set<std::string> history;
    if (!fired_read(path, day, &history, true)) return false;
    if (day == today_str()) fired.insert(history.begin(), history.end());
    const std::string marker = reconciliation_marker_path();
    const DWORD attributes = GetFileAttributesA(marker.c_str());
    const DWORD error = GetLastError();
    if (attributes == INVALID_FILE_ATTRIBUTES && error != ERROR_FILE_NOT_FOUND)
        return fired_error("cannot inspect review marker", marker);
    if (attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        return fired_error("invalid review marker", marker);
    if (attributes != INVALID_FILE_ATTRIBUTES)
        g_review_guard.store(true, std::memory_order_release);
    if (reconciliation_enabled(g_cfg) && !g_flatten_lifecycle.source_ready) {
        const bool review_needed = attributes != INVALID_FILE_ATTRIBUTES || !history.empty();
        if (review_needed && !ensure_reconciliation_marker()) return false;
        if (review_needed) g_flatten_lifecycle.reconciliation_required = true;
        g_flatten_lifecycle.uncertain.insert(history.begin(), history.end());
        g_flatten_lifecycle.source_ready = true;
        if (review_needed) {
            ++g_flatten_lifecycle.revision;
            request_review_notification();
            dlog("ERROR review: prior order outcomes require manual reconciliation before further orders");
        }
    }
    dlog("rt-order: loaded %d previously fired symbols for today", (int)fired.size());
    return true;
}

static bool fired_append(const std::string& sym, std::string& day, const std::string& reserved_day) {
    std::lock_guard<std::mutex> lk(g_fired_file_mtx);
    if (g_persistence_failed.load(std::memory_order_acquire)) return false;
    if (reconciliation_enabled(g_cfg) && !ensure_reconciliation_marker()) return false;
    std::string path;
    fired_file_paths(path);
    if (sym.empty()) return fired_error("invalid symbol", path);
    for (unsigned char ch : sym) {
        if (ch < 0x21 || ch > 0x7e) return fired_error("invalid symbol", path);
    }
    const std::string today = today_str();
    if (today.empty()) return fired_error("cannot determine Eastern trading date", path);
    if (!reserved_day.empty() && today != reserved_day)
        return fired_error("trading date changed while reserving an order", path);
    if (!g_fired_f || g_fired_day != today) {
        if (g_fired_f) {
            const int closed = fclose(g_fired_f);
            g_fired_f = nullptr;
            if (closed != 0) return fired_error("cannot close state file", path);
        }
        std::string day;
        if (!fired_read(path, day, nullptr)) return false;
        g_fired_f = _fsopen(path.c_str(), day == today ? "ab" : "wb", _SH_DENYWR);
        if (!g_fired_f) return fired_error("cannot open state file for writing", path);
        if (day != today && fprintf(g_fired_f, "%s\n", today.c_str()) < 0)
            return fired_error("cannot write trading date", path);
        g_fired_day = today;
    }
    if (fprintf(g_fired_f, "%s\n", sym.c_str()) < 0 ||
        fflush(g_fired_f) != 0 || _commit(_fileno(g_fired_f)) != 0)
        return fired_error("cannot durably write state", path);
    day = today;
    return true;
}

static bool reconcile_after_confirmation(unsigned long long revision) {
    std::lock_guard<std::mutex> lifecycle_lock(g_flatten_lifecycle.mtx);
    std::lock_guard<std::mutex> fired_lock(g_fired_file_mtx);
    if (!g_app.running.load() || g_persistence_failed.load(std::memory_order_acquire) ||
        !g_flatten_lifecycle.source_ready || g_flatten_lifecycle.active ||
        g_flatten_lifecycle.pending != 0 ||
        g_flatten_lifecycle.revision != revision ||
        (!g_flatten_lifecycle.reconciliation_required &&
         g_flatten_lifecycle.uncertain.empty())) {
        dlog("ERROR review: confirmation refused; state changed or is not ready");
        return false;
    }
    const std::string marker = reconciliation_marker_path();
    g_review_marker_committed.clear();
    if (!DeleteFileA(marker.c_str())) {
        dlog("ERROR review: cannot remove review marker (%lu); ordering remains blocked",
             GetLastError());
        return false;
    }
    g_flatten_lifecycle.uncertain.clear();
    g_flatten_lifecycle.reconciliation_required = false;
    ++g_flatten_lifecycle.revision;
    dlog("review: user confirmed manual reconciliation; today's fired symbols remain recorded");
    return true;
}

static void show_review_notification() {
    unsigned long long revision = 0;
    bool ready = false;
    bool review_needed = false;
    const bool persistence_error = g_persistence_failed.load(std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
        revision = g_flatten_lifecycle.revision;
        review_needed = g_flatten_lifecycle.reconciliation_required ||
                        !g_flatten_lifecycle.uncertain.empty();
        ready = g_flatten_lifecycle.source_ready && !g_flatten_lifecycle.active &&
                g_flatten_lifecycle.pending == 0 && review_needed;
    }
    if (!persistence_error && !review_needed) return;
    const std::string title = "Imbalance Auto Order - Review required (" + g_cfg.engine_id + ")";
    if (persistence_error) {
        if (!MessageBoxA(nullptr,
                    "Order state could not be saved or read. Automatic orders are blocked.\n"
                    "Check orders, fills and positions in PPro8, then inspect the engine log.\n"
                    "This error cannot be cleared from this dialog.",
                    title.c_str(), MB_OK | MB_ICONERROR | MB_TOPMOST))
            dlog("ERROR review: unable to display state error dialog (%lu)", GetLastError());
    } else if (!ready) {
        if (!MessageBoxA(nullptr,
                    "An order or flatten outcome needs review. Automatic orders are blocked.\n"
                    "Wait for in-flight work to finish, then check orders, fills and positions.\n"
                    "This notice will appear again while review is required.",
                    title.c_str(), MB_OK | MB_ICONWARNING | MB_TOPMOST))
            dlog("ERROR review: unable to display pending-work dialog (%lu)", GetLastError());
    } else {
        const int choice = MessageBoxA(nullptr,
                    "Automatic orders are blocked because prior outcomes need review.\n\n"
                    "Check ALL account orders, fills and positions since the last known safe "
                    "state, including earlier days. If you cannot establish their status, "
                    "select No. This program cannot verify your review or guarantee that "
                    "another fill will not occur.\n\n"
                    "Select Yes ONLY after completing that review to allow NEW orders. "
                    "Today's recorded symbols will not be resent; other safety checks remain. "
                    "Select No to remain blocked.",
                    title.c_str(), MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING | MB_TOPMOST);
        if (choice == IDYES) {
            if (!reconcile_after_confirmation(revision)) {
                if (!MessageBoxA(nullptr,
                                 "Review state changed, work is still in flight, or the state "
                                 "file could not be updated. Ordering remains blocked; check again.",
                                 title.c_str(), MB_OK | MB_ICONERROR | MB_TOPMOST))
                    dlog("ERROR review: unable to display confirmation failure (%lu)", GetLastError());
            } else {
                if (!MessageBoxA(nullptr,
                                 "Manual review acknowledged. Recorded symbols will not be "
                                 "resent today. Other order safety checks still apply.",
                                 title.c_str(), MB_OK | MB_ICONINFORMATION | MB_TOPMOST))
                    dlog("ERROR review: unable to display confirmation result (%lu)", GetLastError());
            }
        } else if (choice == 0) {
            dlog("ERROR review: unable to display confirmation dialog (%lu)", GetLastError());
        }
    }
}

static void review_notification_thread_main() {
    long long next_reminder = 0;
    while (g_app.running.load()) {
        bool review_needed = g_persistence_failed.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
            review_needed = review_needed || g_flatten_lifecycle.reconciliation_required ||
                            !g_flatten_lifecycle.uncertain.empty();
        }
        const long long now = now_us() / 1000;
        if (g_review_notification.exchange(false, std::memory_order_acq_rel) ||
            (review_needed && now >= next_reminder)) {
            show_review_notification();
            next_reminder = now_us() / 1000 + 30000;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

// ================= realtime scan path v2 =================
// Heavy work (1.36MB snapshot index rebuild, 1.86MB CIRC parse) is moved off the
// realtime thread. The RT thread only walks a precomputed symbol->offset list, so
// a poll costs a few microseconds and never stalls on a full-buffer scan.
struct ScanEnt {
    std::string sym;
    size_t off = 0;
};

static std::atomic<void*> g_snap_view{nullptr};
static std::atomic<size_t> g_snap_size{0};

static std::mutex g_idx_mtx;
static std::unordered_map<std::string, size_t> g_idx_pub;
static std::atomic<unsigned> g_idx_ver{0};
static std::atomic<bool> g_idx_stale{true};

// Another slot can become actionable between index publications, including
// while a callback runs. Search only at a proposed reservation (not per poll)
// and re-read the selected slot after the search. No locks or I/O here.
static bool snap_has_competitor(const BYTE* data, size_t size, const ScanEnt& source) {
    if (size < 0x80 || source.sym.empty() || source.sym.size() > 15) return true;
    const BYTE* end = data + size - 0x80 + 1;
    const BYTE* cursor = data;
    while (cursor < end) {
        const auto* row = static_cast<const BYTE*>(std::memchr(cursor, source.sym.front(), end - cursor));
        if (!row) break;
        cursor = row + 1;
        const auto offset = static_cast<size_t>(row - data);
        if (offset == source.off || (row[0x69] != 'B' && row[0x69] != 'S') ||
            std::memcmp(row, source.sym.data(), source.sym.size()) != 0) continue;
        long long raw;
        if (snap_symbol_at(data, size, offset) == source.sym && snap_price(row, raw)) {
            g_idx_stale.store(true);
            return true;
        }
    }
    return false;
}

static std::mutex g_circ_mtx;
static std::unordered_map<std::string, CircInfo> g_circ_sizes;

static HANDLE g_rt_timer = nullptr;

// High-resolution waitable timer (Win10 1803+): ~0.5-1ms granularity instead of
// the ~2-2.5ms a Sleep(2)+timeBeginPeriod(1) poll actually costs.
static void rt_wait_us(int us) {
    if (us <= 0) return;
    if (g_rt_timer) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)us * 10LL;   // negative = relative, 100ns units
        if (SetWaitableTimer(g_rt_timer, &due, 0, nullptr, nullptr, FALSE)) {
            WaitForSingleObject(g_rt_timer, 2000);
            return;
        }
    }
    Sleep((DWORD)((us + 999) / 1000));
}

// Off-RT index builder: full scan, then publish (map copy) with a version bump.
static void snap_index_thread_main() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    std::unordered_map<std::string, size_t> idx;
    std::unordered_set<std::string> conflicts;
    unsigned seen_wl = 0;
    long long last_full = 0;
    while (g_app.running.load()) {
        void* view = g_snap_view.load(std::memory_order_acquire);
        size_t size = g_snap_size.load(std::memory_order_relaxed);
        if (!view) { Sleep(100); continue; }
        long long now_ms = now_us() / 1000;
        unsigned wlv = g_wl_ver.load(std::memory_order_acquire);
        bool stale = g_idx_stale.exchange(false);
        const int refresh_ms = conflicts.empty() ? 5000 : 250;
        if ((!idx.empty() || !conflicts.empty()) && !stale && wlv == seen_wl &&
            now_ms - last_full <= refresh_ms) {
            Sleep(2);
            continue;
        }
        auto blocked = rebuild_snap_index((const BYTE*)view, size, idx);
        {
            std::lock_guard<std::mutex> lk(g_idx_mtx);
            g_idx_pub = idx;
        }
        g_idx_ver.fetch_add(1, std::memory_order_release);
        if (blocked != conflicts) {
            conflicts.swap(blocked);
            std::vector<std::string> names(conflicts.begin(), conflicts.end());
            std::sort(names.begin(), names.end());
            dlog("rt-order: %sambiguous SNAP quotes excluded: count=%zu symbols=%s",
                 names.empty() ? "" : "WARN ", names.size(), join_limited(names, 220).c_str());
        }
        last_full = now_ms;
        seen_wl = wlv;
        Sleep(2);
    }
}

// Off-RT CIRC parser: IMBAL_CIRC -> symbol -> Size, refreshed every 250ms.
static void circ_watch_thread_main() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    void* view = nullptr;
    size_t size = 0;
    while (g_app.running.load()) {
        if (!view) {
            if (g_cfg.follow_pid > 0)
                map_section_by_name((DWORD)g_cfg.follow_pid, L"IMBAL_CIRC", &view, &size);
            if (!view) { Sleep(300); continue; }
        }
        std::unordered_map<std::string, CircInfo> m;
        parse_circ_sizes((const BYTE*)view, size, m);
        {
            std::lock_guard<std::mutex> lk(g_circ_mtx);
            g_circ_sizes.swap(m);
        }
        Sleep(250);
    }
    if (view) UnmapViewOfFile(view);
}

// Match the two decimal places used by Gateway::execute_order, including
// half-cent rounding when no cushion was requested.
static long long entry_limit_cents(double price) {
    if (!std::isfinite(price) || price <= 0 || price > 1e6) return 0;
    char wire[32];
    if (sprintf_s(wire, "%.2f", price) <= 0) return 0;
    long long cents = 0;
    for (const char* p = wire; *p; ++p) {
        if (*p == '.') continue;
        if (*p < '0' || *p > '9') return 0;
        cents = cents * 10 + (*p - '0');
    }
    return cents;
}

static bool read_entry_row(const BYTE* data, size_t size, const ScanEnt& source, entry::Row& row) {
    if (source.sym.empty() || snap_symbol_at(data, size, source.off) != source.sym) {
        g_idx_stale.store(true);
        return false;
    }
    const BYTE* p = data + source.off;
    row.symbol = source.sym;
    row.side = static_cast<char>(p[0x69]);
    if ((row.side != 'B' && row.side != 'S') ||
        (!g_cfg.side.empty() && row.side != g_cfg.side[0])) return false;
    long long continuous = 0;
    if (!snap_price(p, row.auction_e8)) return false;
    memcpy(&continuous, p + 0x78, 8);
    if (continuous > 0 && continuous < 100000000000000LL) row.continuous_e8 = continuous;
    const double price = row.auction_e8 / 1e8;
    if (price < g_cfg.price_min || price > g_cfg.price_max) return false;
    row.limit_cents = entry_limit_cents(apply_cushion(price, row.side == 'B'));
    return row.limit_cents > 0;
}

// Lives on the one existing RT producer. No locks are held during strategy
// code. There is no fallback to fixed shares on a wait, bad result or fault.
struct LocatorEntryRun {
    entry::Snapshot frame;
    std::vector<size_t> sources;
    bool halted = false;

    explicit LocatorEntryRun(const entry::Strategy* strategy) {
        if (strategy) frame.remaining_cents = strategy->run_budget_cents;
    }

    static std::optional<long long> observed_size(const std::string& symbol) {
        const auto ci = g_circ_sizes.find(symbol);  // caller holds g_circ_mtx
        if (ci == g_circ_sizes.end()) return {};
        return ci->second.size;
    }

    int poll(const BYTE* data, size_t size, const std::vector<ScanEnt>& scan, unsigned version,
             std::unordered_set<std::string>& fired) {
        if (halted || frame.remaining_cents <= 0 || !g_cfg.strategy) return 0;
        const auto started = now_us();
        frame.now = time(nullptr);
        frame.window_end = order_window_deadline(frame.now, g_cfg.window);
        if (frame.window_end <= 0) return 0;
        {
            std::lock_guard<std::mutex> lk(g_wl_mtx);
            if (!g_cfg.wl_clipboard || !clipboard_whitelist_is_current() ||
                version != g_wl_ver.load()) return 0;
        }
        frame.rows.clear();
        sources.clear();
        for (size_t i = 0; i < scan.size(); ++i) {
            entry::Row row;
            if (!read_entry_row(data, size, scan[i], row)) continue;
            row.already_attempted = fired.count(row.symbol) != 0;
            frame.rows.push_back(std::move(row));
            sources.push_back(i);
        }
        {
            std::lock_guard<std::mutex> lk(g_circ_mtx);
            for (auto& row : frame.rows) row.imbalance = observed_size(row.symbol);
        }
        const auto plan = entry::evaluate(*g_cfg.strategy, frame);
        if (plan.error) {
            dlog("ERROR entry-api-v1: new entries halted for this run: %s", plan.error);
            halted = true;
            return 0;
        }
        int queued = 0;
        for (const auto& d : plan.decisions) {
            const auto& row = frame.rows[d.row];
            if (g_cfg.min_size > 0 && (!row.imbalance || *row.imbalance < g_cfg.min_size)) continue;
            // Re-read the selected row after the callback and any earlier
            // durable reservations. Never transplant its quantity to a new quote.
            entry::Row current;
            const auto& source = scan[sources[d.row]];
            if (snap_has_competitor(data, size, source) ||
                !read_entry_row(data, size, source, current) ||
                current.side != row.side || current.auction_e8 != row.auction_e8 ||
                current.continuous_e8 != row.continuous_e8 || current.limit_cents != row.limit_cents)
                break;
            {
                std::lock_guard<std::mutex> lk(g_circ_mtx);
                if (observed_size(row.symbol) != row.imbalance) break;
            }
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                if (!clipboard_whitelist_is_current() || version != g_wl_ver.load() ||
                    !g_whitelist.count(row.symbol)) break;
            }
            const auto now = time(nullptr);
            if (!g_app.running.load() || g_persistence_failed.load() ||
                !clipboard_read_is_recent(started, now_us()) || now < frame.now ||
                order_window_deadline(now, g_cfg.window) != frame.window_end) break;
            OrderRequest q;
            q.symbol = row.symbol;
            q.side = row.side == 'S' ? "Sell" : "Buy";
            q.price = row.limit_cents / 100.0;
            q.size = d.shares;
            q.t0_us = started;
            q.window_deadline = frame.window_end;
            if (!fired.insert(q.symbol).second) continue;
            const auto result = g_app.queue.push_persisted(q);
            if (result == QueuePushResult::full) {
                fired.erase(q.symbol);
                break;
            }
            if (result == QueuePushResult::duplicate) continue;
            if (result != QueuePushResult::queued) break;
            frame.remaining_cents -= d.cost_cents;
            ++queued;
            dlog_defer("entry-api-v1: queued %s %s %lld@%.2f remaining_cents=%lld",
                       q.symbol.c_str(), q.side.c_str(), q.size, q.price, frame.remaining_cents);
        }
        return queued;
    }
};

static void snapshot_rt_thread_main() {
    timeBeginPeriod(1);
    // One notch below the submit thread: on SetEvent the order thread (TIME_CRITICAL)
    // preempts the scanner immediately instead of waiting for a scheduling slot.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    SetThreadPriorityBoost(GetCurrentThread(), TRUE);
    g_rt_timer = CreateWaitableTimerExW(nullptr, nullptr,
                                        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_ALL_ACCESS);
    dlog("rt-order: %dus poll%s, precomputed scan, high priority", g_cfg.poll_us,
         g_rt_timer ? " (hi-res timer)" : " (Sleep fallback)");
    std::unordered_set<std::string> fired;
    if (!fired_load(fired)) {
        if (g_rt_timer) { CloseHandle(g_rt_timer); g_rt_timer = nullptr; }
        timeEndPeriod(1);
        return;
    }
    std::unordered_map<std::string, size_t> idx_local;
    std::vector<ScanEnt> scan;
    LocatorEntryRun algo(g_cfg.strategy);
    unsigned seen_idx = 0;
    unsigned seen_wl = 0;
    int last_scan_n = -1;
    long long last_wl_log = 0;
    while (g_app.running.load() && !g_persistence_failed.load()) {
        if (!g_whitelist_ready.load()) {
            rt_wait_us(20000);
            continue;
        }
        if (!g_snap_view.load(std::memory_order_relaxed) && g_cfg.follow_pid > 0) {
            void* v = nullptr;
            size_t s = 0;
            if (map_imbal_snap((DWORD)g_cfg.follow_pid, &v, &s)) {
                g_snap_size.store(s, std::memory_order_relaxed);
                g_snap_view.store(v, std::memory_order_release);
                g_idx_stale.store(true);
                dlog("rt-order: IMBAL_SNAP mapped (%d bytes)", (int)s);
            }
        }
        if (!g_snap_view.load(std::memory_order_acquire)) {
            rt_wait_us(200000);
            continue;
        }
        // Consume published index / whitelist versions; rebuild the scan list only
        // when one of them actually changed.
        unsigned iv = g_idx_ver.load(std::memory_order_acquire);
        unsigned wv = g_wl_ver.load(std::memory_order_acquire);
        if (iv != seen_idx) {
            {
                std::lock_guard<std::mutex> lk(g_idx_mtx);
                idx_local = g_idx_pub;
            }
            seen_idx = iv;
            seen_wl = wv + 1;   // force scan rebuild below
            if (g_cfg.dump_snap) {
                std::string s;
                int n = 0;
                for (auto& kv : idx_local) {
                    s += kv.first;
                    s += ' ';
                    if (++n >= 40) break;
                }
                dlog("SNAP dump: count=%d keys: %s", (int)idx_local.size(), s.c_str());
                g_cfg.dump_snap = false;
            }
        }
        if (wv != seen_wl) {
            scan.clear();
            size_t wl_n = 0;
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                wl_n = g_whitelist.size();
                scan.reserve(wl_n);
                for (const std::string& sym : g_whitelist) {
                    auto it = idx_local.find(sym);
                    if (it != idx_local.end()) scan.push_back(ScanEnt{sym, it->second});
                }
            }
            if (g_cfg.strategy)
                std::sort(scan.begin(), scan.end(), [](const ScanEnt& a, const ScanEnt& b) {
                    return a.sym < b.sym;
                });
            seen_wl = wv;
            if ((int)scan.size() != last_scan_n) {
                last_scan_n = (int)scan.size();
                dlog("rt-order: scan rebuilt: %d/%d whitelisted symbols resolved",
                     (int)scan.size(), (int)wl_n);
            }
            // 未解析标的诊断(5s 节流): SNAP 每次更新都会触发索引重建, 若逐次
            // 记录会刷爆日志(实测 ~15ms 一条); 只在结果实际变化时记录 + 定期提示缺失名单
            if ((int)scan.size() != (int)wl_n) {
                static long long last_miss_log = 0;
                long long now = now_us();
                if (now - last_miss_log > 5000000) {
                    last_miss_log = now;
                    std::string miss;
                    {
                        std::lock_guard<std::mutex> lk(g_wl_mtx);
                        for (const std::string& sym : g_whitelist) {
                            if (!idx_local.count(sym)) {
                                if (miss.size() + sym.size() + 2 < 240) {
                                    if (!miss.empty()) miss += ' ';
                                    miss += sym;
                                }
                            }
                        }
                    }
                    dlog("rt-order: %d/%d symbols unresolved or ambiguous in SNAP: %s",
                         (int)wl_n - (int)scan.size(), (int)wl_n, miss.c_str());
                }
            }
        }
        // Time window is evaluated once per poll, not once per symbol (localtime_s
        // + strftime per symbol was the single largest per-poll cost).
        bool win_ok = g_cfg.window.empty() || in_window(now_hms(), g_cfg.window);
        int enqueued = 0;
        if (win_ok && !scan.empty()) {
            const BYTE* p = (const BYTE*)g_snap_view.load(std::memory_order_relaxed);
            const size_t size = g_snap_size.load(std::memory_order_relaxed);
            if (g_cfg.strategy) {
                enqueued = algo.poll(p, size, scan, seen_wl, fired);
            } else for (const ScanEnt& e : scan) {
                if (g_cfg.wl_clipboard &&
                    (!g_whitelist_ready.load(std::memory_order_acquire) ||
                     g_wl_ver.load(std::memory_order_acquire) != seen_wl))
                    break;
                if (fired.count(e.sym)) continue;
                if (e.sym.empty() || snap_symbol_at(p, size, e.off) != e.sym) {
                    g_idx_stale.store(true);
                    continue;
                }
                char side = (char)p[e.off + 0x69];
                if (side != 'B' && side != 'S') continue;
                long long raw;
                if (!snap_price(p + e.off, raw)) continue;
                double px = raw / 1e8;
                if (!g_cfg.side.empty() && side != g_cfg.side[0]) continue;
                CircInfo ci;
                bool have_ci = false;
                if (g_cfg.min_size > 0) {
                    std::lock_guard<std::mutex> lk(g_circ_mtx);
                    auto it = g_circ_sizes.find(e.sym);
                    if (it != g_circ_sizes.end()) { ci = it->second; have_ci = true; }
                    if (have_ci && ci.size < g_cfg.min_size) continue;
                }
                long long current_raw;
                if (snap_has_competitor(p, size, e) ||
                    snap_symbol_at(p, size, e.off) != e.sym || p[e.off + 0x69] != side ||
                    !snap_price(p + e.off, current_raw) || current_raw != raw) continue;
                OrderRequest q;
                q.symbol = e.sym;
                q.side = (side == 'S') ? "Sell" : "Buy";
                q.price = apply_cushion(px, side != 'S');
                q.size = g_cfg.shares;
                q.t0_us = now_us();
                if (g_cfg.wl_clipboard &&
                    (!bound_locator_alive() ||
                     !clipboard_read_is_recent(g_wl_clip_started_us.load(std::memory_order_acquire),
                                               q.t0_us))) break;
                fired.insert(e.sym);
                QueuePushResult pushed = g_app.queue.push_persisted(q);
                if (pushed == QueuePushResult::queued) {
                    enqueued++;
                    if (!have_ci) {
                        std::lock_guard<std::mutex> lk(g_circ_mtx);
                        auto it = g_circ_sizes.find(e.sym);
                        if (it != g_circ_sizes.end()) { ci = it->second; have_ci = true; }
                    }
                    if (have_ci)
                        dlog_defer("rt-order: NEW %s %s %lld@%.2f (imbSize=%lld pv=unavailable)",
                                   e.sym.c_str(), q.side.c_str(), q.size, px, ci.size);
                    else
                        dlog_defer("rt-order: NEW %s %s %lld@%.2f", e.sym.c_str(),
                                   q.side.c_str(), q.size, px);
                } else if (pushed == QueuePushResult::full) {
                    fired.erase(e.sym);
                } else if (pushed == QueuePushResult::persistence_error) break;
            }
        }
        long long now_ms = now_us() / 1000;
        if (enqueued) {
            dlog_flush();
        }
        if (enqueued || now_ms - last_wl_log > 10000) {
            last_wl_log = now_ms;
            dlog("rt-order: scan=%d fired=%d", (int)scan.size(), (int)fired.size());
        }
        if (enqueued) continue;   // auction burst: keep scanning instead of sleeping
        // Outside the configured window, or with nothing to watch, back off: a
        // 500us hi-res timer poll costs ~4% of a core, a 5ms one is near-free.
        rt_wait_us((!win_ok || scan.empty()) ? 5000 : g_cfg.poll_us);
    }
    if (g_rt_timer) { CloseHandle(g_rt_timer); g_rt_timer = nullptr; }
    timeEndPeriod(1);
}

static HWND find_tool_hwnd(DWORD pid) {
    struct Ctx {
        DWORD pid;
        HWND best;
    } ctx{pid, nullptr};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto* c = (Ctx*)lp;
            DWORD wp = 0;
            GetWindowThreadProcessId(h, &wp);
            if (wp == c->pid && IsWindowVisible(h)) {
                wchar_t cls[64] = {0};
                GetClassNameW(h, cls, 64);
                if (wcsncmp(cls, L"Qt", 2) == 0) {
                    c->best = h;
                    return FALSE;
                }
            }
            return TRUE;
        },
        (LPARAM)&ctx);
    return ctx.best;
}

static HWND find_save_dialog(DWORD pid, HWND exclude) {
    struct Ctx {
        DWORD pid;
        HWND exclude;
        HWND found;
    } ctx{pid, exclude, nullptr};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto* c = (Ctx*)lp;
            DWORD wp = 0;
            GetWindowThreadProcessId(h, &wp);
            if (wp != c->pid || h == c->exclude) return TRUE;
            wchar_t cls[64] = {0};
            GetClassNameW(h, cls, 64);
            if (wcscmp(cls, L"#32770") == 0 && IsWindowVisible(h)) {
                c->found = h;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&ctx);
    return ctx.found;
}

static HWND find_child_class(HWND parent, const wchar_t* cls) {
    struct Ctx {
        const wchar_t* cls;
        HWND found;
    } ctx{cls, nullptr};
    EnumChildWindows(
        parent,
        [](HWND h, LPARAM lp) -> BOOL {
            auto* c = (Ctx*)lp;
            wchar_t cn[64] = {0};
            GetClassNameW(h, cn, 64);
            if (wcscmp(cn, c->cls) == 0) {
                c->found = h;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&ctx);
    return ctx.found;
}

static void key_ev(BYTE vk, bool up) {
    keybd_event(vk, (BYTE)MapVirtualKeyA(vk, 0), up ? KEYEVENTF_KEYUP : 0, 0);
}

static void press_enter_key() {
    key_ev(VK_RETURN, false);
    Sleep(60);
    key_ev(VK_RETURN, true);
}

static void send_ctrl_e_keys() {
    key_ev(VK_CONTROL, false);
    Sleep(60);
    key_ev('E', false);
    Sleep(60);
    key_ev('E', true);
    Sleep(60);
    key_ev(VK_CONTROL, true);
}

static bool uia_click_dialog_default(HWND hwnd) {
    bool clicked = false;
    IUIAutomation* uia = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IUIAutomation), (void**)&uia)) ||
        !uia)
        return false;
    IUIAutomationElement* dlg = nullptr;
    if (SUCCEEDED(uia->ElementFromHandle(hwnd, &dlg)) && dlg) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_I4;
        v.lVal = UIA_ButtonControlTypeId;
        IUIAutomationCondition* cond = nullptr;
        if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) && cond) {
            IUIAutomationElementArray* arr = nullptr;
            if (SUCCEEDED(dlg->FindAll(TreeScope_Descendants, cond, &arr)) && arr) {
                int n = 0;
                arr->get_Length(&n);
                for (int i = 0; i < n && !clicked; i++) {
                    IUIAutomationElement* b = nullptr;
                    if (FAILED(arr->GetElement(i, &b)) || !b) continue;
                    BSTR name = nullptr;
                    b->get_CurrentName(&name);
                    BSTR aid = nullptr;
                    b->get_CurrentAutomationId(&aid);
                    bool hit = false;
                    if (name) {
                        std::wstring nm(name);
                        if (nm.find(L"\u4FDD\u5B58") != std::wstring::npos ||
                            nm.find(L"Save") != std::wstring::npos ||
                            nm.find(L"\u662F") != std::wstring::npos ||
                            nm.find(L"Yes") != std::wstring::npos)
                            hit = true;
                    }
                    if (!hit && aid && std::wstring(aid) == L"1") hit = true;
                    if (hit) {
                        IUIAutomationInvokePattern* inv = nullptr;
                        if (SUCCEEDED(b->GetCurrentPatternAs(
                                UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern),
                                (void**)&inv)) &&
                            inv) {
                            if (SUCCEEDED(inv->Invoke())) clicked = true;
                            inv->Release();
                        }
                    }
                    if (name) SysFreeString(name);
                    if (aid) SysFreeString(aid);
                    b->Release();
                }
                arr->Release();
            }
            cond->Release();
        }
        dlg->Release();
    }
    uia->Release();
    return clicked;
}

static bool handle_export_dialog(HWND dlg) {
    if (!dlg) return false;
    std::string path = g_cfg.auto_export_csv;
    std::wstring wpath(path.begin(), path.end());
    HWND combo = find_child_class(dlg, L"ComboBox");
    if (combo) {
        SendMessageW(combo, WM_SETTEXT, 0, (LPARAM)wpath.c_str());
    } else {
        HWND ed = GetDlgItem(dlg, 1001);
        if (ed) SetWindowTextW(ed, wpath.c_str());
    }
    Sleep(200);
    if (!uia_click_dialog_default(dlg)) {
        SetForegroundWindow(dlg);
        Sleep(120);
        press_enter_key();
    }
    Sleep(900);
    DWORD pid = 0;
    GetWindowThreadProcessId(dlg, &pid);
    HWND confirm = find_save_dialog(pid, dlg);
    if (confirm) {
        if (!uia_click_dialog_default(confirm)) {
            SetForegroundWindow(confirm);
            Sleep(150);
            press_enter_key();
        }
        Sleep(500);
    }
    return true;
}
static void auto_export_thread_main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    dlog("auto-export: fallback every %ds, UIA-live validation every %ds -> %s",
         g_cfg.export_interval, g_cfg.uia_export_interval, g_cfg.auto_export_csv.c_str());
    long long last = 0;
    bool uia_was_live = false;
    while (g_app.running.load()) {
        long long now = now_us();
        // While UIA drives the whitelist the modal export is not needed; keep a
        // slow validation export (0 = never) so the CSV fallback stays usable.
        bool uia_live = g_cfg.whitelist_uia && g_cfg.follow_pid > 0 && !g_wl_uia_stale.load();
        if (uia_was_live && !uia_live) {
            last = 0;   // UIA just went stale: refresh the fallback export at once
            dlog("auto-export: UIA went stale, refreshing fallback now");
        }
        uia_was_live = uia_live;
        int interval = g_cfg.export_interval;
        if (uia_live) {
            if (g_cfg.uia_export_interval <= 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            interval = g_cfg.uia_export_interval;
        }
        if (now - last < (long long)interval * 1000000LL) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        if (!g_cfg.window.empty() && !in_window(now_hms(), g_cfg.window)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        DWORD pid = (DWORD)g_cfg.follow_pid;
        HWND hwnd = pid ? find_tool_hwnd(pid) : nullptr;
        if (!hwnd) {
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            continue;
        }
        last = now;
        // 涓婁竴杓畼鐣欑殑淇濆瓨灏嶈┍妗嗗厛铏曠悊鎺?
        HWND stale = find_save_dialog(pid, nullptr);
        if (stale) {
            handle_export_dialog(stale);
            continue;
        }
        bool was_min = IsIconic(hwnd) != 0;
        // 瑙ｉ帠鍓嶅彴闄愬埗(妯℃摤涓€娆?Alt)寰岃仛鐒?
        key_ev(VK_MENU, false);
        key_ev(VK_MENU, true);
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        Sleep(180);
        // 绲﹁〃鏍奸嵉鐩ょ劍榛?浠?PostMessage 榛炴搳, 涓嶇Щ鍕曠墿鐞嗘粦榧?
        RECT rc{};
        GetClientRect(hwnd, &rc);
        LPARAM lp = MAKELPARAM((rc.right * 4) / 10, (rc.bottom * 45) / 100);
        PostMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
        PostMessage(hwnd, WM_LBUTTONUP, 0, lp);
        Sleep(150);
        send_ctrl_e_keys();
        Sleep(700);
        HWND dlg = find_save_dialog(pid, nullptr);
        if (dlg) {
            handle_export_dialog(dlg);
            dlog("auto-export: export triggered (dialog automated)");
        } else {
            dlog("auto-export: no save dialog appeared (window unfocused?)");
        }
        if (was_min) ShowWindow(hwnd, SW_MINIMIZE);
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
    }
}
static void follow_window_thread_main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* uia = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IUIAutomation), (void**)&uia)) || !uia) {
        dlog("follow-window: UIA init failed");
        return;
    }
    std::unordered_set<std::string> fired;
    if (!fired_load(fired)) {
        uia->Release();
        CoUninitialize();
        return;
    }
    dlog("follow-window: watching original Imbalance Locator windows (adaptive poll 10ms in-window / 50ms idle, data-priced)");
    // Hybrid mode: which symbols = VISIBLE (filtered) rows from the window;
    // side/price = authoritative values from IMBAL_SNAP shared memory.
    void* snap_view = nullptr;
    size_t snap_size = 0;
    int poll_ms = 50;   // adaptive: 10ms inside order windows, 50ms outside
    while (g_app.running.load() && !g_persistence_failed.load()) {
        long long t_cap = now_us();
        std::vector<FwRow> rows;
        std::vector<HWND> wins;
        find_original_windows(wins, g_cfg.follow_instance, g_cfg.follow_pid);

        static std::vector<FwRow> last_visible;   // last known filtered set
        static bool wins_logged = false;
        if (!wins_logged && !wins.empty()) {
            wins_logged = true;
            for (HWND h : wins) {
                RECT r{};
                GetClientRect(h, &r);
                wchar_t title[128] = {0};
                GetWindowTextW(h, title, 128);
                dlog("follow-window: candidate hwnd=%p size=%dx%d iconic=%d title='%S'",
                     (void*)h, (int)(r.right - r.left), (int)(r.bottom - r.top),
                     (int)IsIconic(h), title);
            }
        }
        // ---- 1) build lexicon from shared memory (authoritative values) ----
        if (!snap_view && g_cfg.follow_pid > 0)   // lazy map, re-maps after tool restart
            map_imbal_snap((DWORD)g_cfg.follow_pid, &snap_view, &snap_size);
        std::unordered_map<std::string, FwRow> snap_map;
        if (snap_view) {
            static int parse_tick = 0;
            static std::vector<FwRow> snap_rows;
            if (parse_tick++ % 4 == 0) {   // refresh ~200ms
                snap_rows.clear();
                parse_snap_rows((const BYTE*)snap_view, snap_size, snap_rows);
            }
            for (const FwRow& s : snap_rows) snap_map.emplace(s.symbol, s);
        }
        // ---- 2) which symbols are visible (filtered) ----
        if (!wins.empty()) {
            // Minimized windows are still attempted (PW_RENDERFULLCONTENT sometimes
            // renders them); if the capture comes back empty the last-visible
            // fallback below keeps ordering the user's current filter set.
            for (HWND h : wins) {
                collect_symbols_template(h, snap_map, rows);   // template matching first
                if (rows.empty()) collect_ocr_rows(h, rows);   // OCR fallback
            }
            if (!rows.empty()) last_visible = rows;
        }
        if (rows.empty() && !last_visible.empty()) {
            // Minimized (or capture glitch): filters cannot change while minimized,
            // so the last visible (filtered) set is still the user's current filter result.
            rows = last_visible;
            static bool noted_min = false;
            if (!noted_min) {
                noted_min = true;
                dlog("follow-window: window minimized/hidden - keeping last known filtered set");
            }
        }
        // ---- 3) merge visible rows with authoritative side/price ----
        if (!rows.empty() && !snap_map.empty()) {
                int overridden = 0;
                // 匹配策略: 精確 -> 基名唯一前綴 -> 基名編輯距離<=1 唯一(容忍 OCR 誤讀)
                auto base_of = [](const std::string& s) {
                    std::string t;
                    for (char c : s) {
                        if (c == '.' || c == '_') break;
                        t += c;
                    }
                    return t;
                };
                auto near1 = [](const std::string& a, const std::string& b) {
                    size_t la = a.size(), lb = b.size();
                    if (la > lb + 1 || lb > la + 1) return false;
                    size_t i = 0, j = 0, diff = 0;
                    while (i < la && j < lb) {
                        if (a[i] == b[j]) { i++; j++; continue; }
                        if (++diff > 1) return false;
                        if (la > lb) i++;
                        else if (lb > la) j++;
                        else { i++; j++; }
                    }
                    diff += (la - i) + (lb - j);
                    return diff <= 1;
                };
                auto find_snap = [&](const std::string& ocr_sym) -> const FwRow* {
                    auto it = snap_map.find(ocr_sym);
                    if (it != snap_map.end()) return &it->second;
                    std::string base = base_of(ocr_sym);
                    while (!base.empty() && !isalnum((unsigned char)base.back())) base.pop_back();
                    if (base.size() < 3) return nullptr;
                    // 基名唯一前綴
                    const FwRow* found = nullptr;
                    for (const auto& kv : snap_map) {
                        std::string kb = base_of(kv.first);
                        if (kb.size() > base.size() && kb.compare(0, base.size(), base) == 0) {
                            if (found) { found = nullptr; break; }
                            found = &kv.second;
                        }
                    }
                    if (found) return found;
                    // 基名編輯距離<=1, 唯一才用
                    for (const auto& kv : snap_map) {
                        std::string kb = base_of(kv.first);
                        if (near1(kb, base)) {
                            if (found) return nullptr;
                            found = &kv.second;
                        }
                    }
                    return found;
                };
                for (FwRow& r : rows) {
                    const FwRow* s = find_snap(r.symbol);
                    if (!s && r.price > 0) {
                        // 價格反查: 數字 OCR 遠比字母可靠(AucPx/CntPx 近乎唯一)
                        const FwRow* byp = nullptr;
                        int dup = 0;
                        for (const auto& kv : snap_map) {
                            double a = kv.second.price;
                            double c = kv.second.price2;
                            if ((a > 0 && fabs(a - r.price) / r.price <= 0.005) ||
                                (c > 0 && fabs(c - r.price) / r.price <= 0.005)) {
                                if (++dup > 1) { byp = nullptr; break; }
                                byp = &kv.second;
                            }
                        }
                        if (byp) s = byp;
                    }
                    if (s) {
                        r.symbol = s->symbol;   // 權威符號
                        r.side = s->side;
                        r.price = s->price;
                        overridden++;
                    }
                }
                static int merge_n = 0;
                if (++merge_n % 40 == 1)
                    dlog("follow-window: merged %d/%d visible rows with shared-memory data",
                         overridden, (int)rows.size());
        }
        long long cap_us = now_us() - t_cap;   // read+match time this scan
        int enqueued = 0;
        static int last_row_dump = 0;
        if (rows.size() > 0 && ++last_row_dump % 5 == 1) {
            for (const FwRow& r : rows)
                dlog("follow-window: row sym='%s' side='%s' price=%.2f",
                     r.symbol.c_str(), r.side.c_str(), r.price);
        }
        for (const FwRow& r : rows) {
            if (!in_window(now_hms(), g_cfg.window)) continue;
            if (r.price <= 0) continue;
            if (fired.count(r.symbol)) continue;
            if (!g_cfg.side.empty() && r.side != g_cfg.side) continue;
            std::string os = (r.side == "S") ? "Sell" : "Buy";
            if (r.side != "B" && r.side != "S") continue;
            fired.insert(r.symbol);
            OrderRequest q;
            q.symbol = r.symbol;
            q.side = os;
            q.price = apply_cushion(r.price, os == "Buy");
            q.size = g_cfg.shares;
            q.t0_us = now_us();
            QueuePushResult pushed = g_app.queue.push_persisted(q);
            if (pushed == QueuePushResult::queued) enqueued++;
            else if (pushed == QueuePushResult::full) {
                fired.erase(r.symbol);
                dlog("follow-window: queue full, drop %s", r.symbol.c_str());
            } else if (pushed == QueuePushResult::persistence_error) break;
        }
        if (enqueued) dlog("follow-window: rows=%d enqueued=%d scan %.1fms + poll %dms", (int)rows.size(), enqueued, cap_us / 1000.0, poll_ms);
        poll_ms = in_window(now_hms(), g_cfg.window) ? 10 : 50;
        std::this_thread::sleep_for(std::chrono::milliseconds(poll_ms));
    }
    if (snap_view) UnmapViewOfFile(snap_view);
    uia->Release();
    CoUninitialize();
}

static bool order_state_is_terminal(const std::string& state) {
    std::string compact;
    for (unsigned char ch : state) {
        if (isalnum(ch)) compact += (char)tolower(ch);
    }
    if (compact.empty()) return false;
    bool numeric = true;
    for (char ch : compact)
        if (!isdigit((unsigned char)ch)) { numeric = false; break; }
    if (numeric) {
        long value = strtol(compact.c_str(), nullptr, 10);
        return value >= 5 && value <= 10;
    }
    return compact == "filled" || compact == "multifilled" ||
           compact == "cancelled" || compact == "canceled" ||
           compact == "partcancelled" || compact == "partcanceled" ||
           compact == "partiallycancelled" || compact == "partiallycanceled" ||
           compact == "rejected" || compact == "erejected" ||
           compact == "rejectedorderclosed" || compact == "ejunked" ||
           compact == "eapc" || compact == "eapf" || compact == "eaf" ||
           compact == "eac" ||
           compact == "junked" || compact == "expired" ||
           compact == "closed" || compact == "done" || compact == "complete" ||
           compact == "completed";
}

// ---------------- concurrent submit pool ----------------
// PProApi does not support HTTP pipelining (a second request on the same socket
// is answered with 404), so each worker keeps exactly one request in flight.
// Concurrency comes from N independent keep-alive connections.
struct TrackItem {
    std::string symbol;
    std::string side;
    long long qty = 0;
    double price = 0.0;
    std::string rid;
};

struct TrackQueue {
    static const int CAP = 4096;
    TrackItem buf[CAP];
    std::atomic<int> head{0};
    std::atomic<int> tail{0};
    HANDLE evt = nullptr;
    std::mutex mtx;   // 多提交线程会并发 push: 必须加锁(SPSC 环形队列在这里会丢单)
    bool push(const TrackItem& r) {
        std::lock_guard<std::mutex> lk(mtx);
        int h = head.load(std::memory_order_relaxed);
        int t = tail.load(std::memory_order_acquire);
        if ((h + 1) % CAP == t) return false;
        buf[h] = r;
        head.store((h + 1) % CAP, std::memory_order_release);
        if (evt) SetEvent(evt);
        return true;
    }
    bool pop(TrackItem& r) {
        std::lock_guard<std::mutex> lk(mtx);
        int t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        r = buf[t];
        tail.store((t + 1) % CAP, std::memory_order_release);
        return true;
    }
};
static TrackQueue g_trk_q;

// ---------------- PAPIORDER / OSTAT event feed ----------------
// PProApi publishes RequestID -> OrderNumber (PAPIORDER) and order-state updates
// (OSTAT) to a localhost UDP port. That removes the 50ms settle wait and the
// GetOrderNumber / GetOrderState polling from the tracking path.
static std::string plain_get_t(const std::string& path, DWORD timeout_ms,
                               bool* valid_response = nullptr);

static std::mutex g_papi_mtx;
static std::condition_variable g_papi_cv;
static std::unordered_map<std::string, std::string> g_rid2num;
static std::unordered_map<std::string, std::string> g_num2state;
static std::atomic<long long> g_papi_rid_last_us{0};
static std::atomic<bool> g_papi_ready{false};

static bool papi_live() {
    long long t = g_papi_rid_last_us.load();
    return t != 0 && now_us() - t < 120000000LL;   // feed seen within 120s
}

static std::string kv_field(const std::string& line, const char* key) {
    std::string pat = std::string(key) + "=";
    size_t p = line.find(pat);
    if (p == std::string::npos) return "";
    p += pat.size();
    size_t e = line.find(',', p);
    return line.substr(p, e == std::string::npos ? std::string::npos : e - p);
}

static void papi_setup(int port) {
    std::string region = std::to_string(g_cfg.api_region);
    std::string p = std::to_string(port);
    // Short timeout: this runs on the feed thread and must never block for long.
    plain_get_t("/Register?region=" + region + "&feedtype=PAPIORDER", 1000);
    plain_get_t("/SetOutput?region=" + region + "&feedtype=PAPIORDER&output=" + p +
                "&status=on", 1000);
    plain_get_t("/Register?region=" + region + "&feedtype=OSTAT", 1000);
    plain_get_t("/SetOutput?region=" + region + "&feedtype=OSTAT&output=" + p +
                "&status=on", 1000);
}

// ---------------- 免導出模式 (--feed-direct) ----------------
// 原版做法: 直接訂閱 IMBALANCE 饋送 -> 本機 UDP, 本地按 Size 取 top-N 下單,
// 完全不依賴 Imbalance Locator 視窗與 Ctrl+E 導出(該表為 Qt 自繪控制項,
// UIA 讀不到行數據, 導出是舊路徑唯一來源)。
static void feed_topn_thread_main() {
    dlog("feed-direct: top-%d mode, feed udp %d, window '%s', min_size %lld",
         g_cfg.top_n, g_cfg.udp_port, g_cfg.window.c_str(), g_cfg.min_size);
    g_feed_evt = CreateEventA(nullptr, TRUE, FALSE, nullptr);   // manual-reset: 批次到達期間保持信號
    std::string region = std::to_string(g_cfg.api_region);
    std::string port = std::to_string(g_cfg.udp_port);
    long long last_resub = 0;
    std::unordered_set<std::string> fired;
    if (!fired_load(fired)) return;
    while (g_app.running.load() && !g_persistence_failed.load()) {
        // 事件驅動: 有新行立即醒; 1s 超時僅用於 60s 重訂閱保活
        DWORD wr = WaitForSingleObject(g_feed_evt, 1000);
        long long now = now_us();
        if (now - last_resub > 60LL * 1000000) {
            // 与 PAPIORDER 同样的 Register+SetOutput; 每 60s 重订一次, 网关重启后自动恢复
            last_resub = now;
            plain_get_t("/Register?region=" + region + "&feedtype=IMBALANCE", 1000);
            plain_get_t("/SetOutput?region=" + region + "&feedtype=IMBALANCE&output=" +
                            port + "&status=on", 1000);
            dlog("feed-direct: subscribed IMBALANCE -> udp %s (region %s)",
                 port.c_str(), region.c_str());
        }
        if (wr != WAIT_OBJECT_0) continue;   // 超時無數據
        // 防抖 20ms: 讓同一批快照的其余封包落齊后再選股, 避免用半張表算 top-N
        Sleep(20);
        ResetEvent(g_feed_evt);
        if (!in_window(now_hms(), g_cfg.window)) continue;
        // 收集近 15s 活跃行, 过滤后按 size 降序, 取前 N 名未下过的标的
        std::vector<Quote> cand;
        {
            std::lock_guard<std::mutex> lk(g_feed_mtx);
            long long cutoff = now_us() - 15000000;
            for (auto& kv : g_feed_rows) {
                if (kv.second.ts_us < cutoff) continue;
                const Quote& q = kv.second.q;
                if (q.side != "B" && q.side != "S") continue;   // N 側(無方向)绝不下单
                if (q.size < g_cfg.min_size) continue;
                if (!g_cfg.side.empty() && q.side != g_cfg.side) continue;
                double px = q.auc_px > 0 ? q.auc_px : q.cont_px;
                if (px < g_cfg.price_min || px > g_cfg.price_max) continue;
                cand.push_back(q);
            }
        }
        std::sort(cand.begin(), cand.end(),
                  [](const Quote& a, const Quote& b) { return a.size > b.size; });
        if (g_cfg.top_n > 0 && (int)cand.size() > g_cfg.top_n) cand.resize(g_cfg.top_n);
        int enq = 0;
        int skipped = 0;
        for (const Quote& q : cand) {
            if (fired.count(q.symbol)) { skipped++; continue; }
            fired.insert(q.symbol);
            OrderRequest r;
            r.symbol = q.symbol;
            r.side = q.side == "S" ? "Sell" : "Buy";
            double px = q.auc_px > 0 ? q.auc_px : q.cont_px;
            r.price = apply_cushion(px, q.side != "S");
            r.size = g_cfg.shares;
            r.t0_us = now_us();
            QueuePushResult pushed = g_app.queue.push_persisted(r);
            if (pushed == QueuePushResult::queued) {
                enq++;
            } else if (pushed == QueuePushResult::full) {
                fired.erase(q.symbol);
                dlog("feed-direct: queue full, drop %s (re-armed)", q.symbol.c_str());
                break;
            } else if (pushed == QueuePushResult::persistence_error) break;
        }
        if (enq > 0) {
            dlog("feed-direct: %d candidate(s), %d already fired, enqueued %d",
                 (int)cand.size(), skipped, enq);
        }
    }
}

static void papiorder_thread_main(int port) {
    while (g_app.running.load()) {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) { Sleep(5000); continue; }
        int rcv = 4 * 1024 * 1024;
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, (char*)&rcv, sizeof(rcv));
        DWORD tv = 500;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&tv, sizeof(tv));
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)port);
        a.sin_addr.s_addr = INADDR_ANY;
        if (bind(s, (sockaddr*)&a, sizeof(a)) != 0) {
            // Another engine owns the feed port: retry so we take over if it exits.
            dlog("papiorder: bind udp %d failed (%d), retry in 30s", port, WSAGetLastError());
            closesocket(s);
            for (int i = 0; i < 30 && g_app.running.load(); i++) Sleep(1000);
            continue;
        }
        papi_setup(port);
        g_papi_ready.store(true);
        dlog("papiorder: listening udp %d (region %d)", port, g_cfg.api_region);
    long long last_setup = now_us();
    char buf[8192];
    while (g_app.running.load()) {
        int n = recv(s, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = 0;
            std::string data(buf, n);
            size_t pos = 0;
            while (pos < data.size()) {
                size_t e = data.find('\n', pos);
                std::string line =
                    data.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
                pos = (e == std::string::npos) ? data.size() : e + 1;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                std::string rid = kv_field(line, "PProApiIndex");
                std::string num = kv_field(line, "OrderNumber");
                std::string st = kv_field(line, "OrderState");
                if (!rid.empty() && !num.empty()) {
                    {
                        std::lock_guard<std::mutex> lk(g_papi_mtx);
                        if (g_rid2num.size() > 4096) g_rid2num.clear();
                        g_rid2num[rid] = num;
                    }
                    g_papi_rid_last_us.store(now_us());
                    g_papi_cv.notify_all();
                } else if (!num.empty() && !st.empty()) {
                    {
                        std::lock_guard<std::mutex> lk(g_papi_mtx);
                        if (g_num2state.size() > 4096) g_num2state.clear();
                        g_num2state[num] = st;
                    }
                    g_papi_cv.notify_all();
                }
            }
        }
        // Until the first mapping arrives retry often (PProApi may still be starting);
        // after that only re-arm when the feed has been silent for a while.
        long long interval = (g_papi_rid_last_us.load() == 0) ? 5000000LL : 60000000LL;
        if (!papi_live() && now_us() - last_setup > interval) {
            papi_setup(port);   // PProApi may have restarted: re-arm the feeds
            last_setup = now_us();
        }
    }
    g_papi_ready.store(false);
    closesocket(s);
    }
}

// Tracking (order number / state, flatten bookkeeping) runs on its own connection
// so the settle wait never blocks the submit workers.
static void track_thread_main() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    Gateway gw(g_cfg);
    bool connected = false;
    struct CancelWatchOrder {
        std::string number;
        std::string symbol;
    };
    std::vector<CancelWatchOrder> cancel_watch;
    unsigned last_cancel_wl_ver = g_wl_ver.load(std::memory_order_acquire);
    bool cancel_retry_pending = false;
    auto review_cancel_watch = [&](bool force) {
        if (!g_cfg.wl_clipboard) return;
        std::vector<CancelWatchOrder> invalidated;
        {
            std::lock_guard<std::mutex> lk(g_wl_mtx);
            if (!clipboard_whitelist_is_current()) return;
            unsigned ver = g_wl_ver.load(std::memory_order_acquire);
            if (!force && !cancel_retry_pending && ver == last_cancel_wl_ver) return;
            last_cancel_wl_ver = ver;
            cancel_retry_pending = false;
            for (auto it = cancel_watch.begin(); it != cancel_watch.end();) {
                if (locator_excludes_for_cancel(it->symbol)) {
                    invalidated.push_back(*it);
                    it = cancel_watch.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (const CancelWatchOrder& order : invalidated) {
            std::string state = gw.query_order_state(order.number);
            if (order_state_is_terminal(state)) {
                dlog("CANCEL-SKIP %s order=%s state=%s (already terminal)",
                     order.symbol.c_str(), order.number.c_str(), state.c_str());
                continue;
            }
            if (!gw.connect_gateway()) {
                connected = false;
                cancel_watch.push_back(order);
                cancel_retry_pending = true;
                dlog("CANCEL-WARN %s order=%s state=%s: reconnect failed; cancel not sent",
                     order.symbol.c_str(), order.number.c_str(), state.c_str());
                continue;
            }
            connected = true;
            std::string result;
            long long rtt_us = 0;
            bool ok = gw.cancel_order(order.number, order.symbol, result, rtt_us);
            if (result.find("cancel blocked before dispatch:") == 0) {
                cancel_watch.push_back(order);
                cancel_retry_pending = true;
                dlog("CANCEL-DEFER %s order=%s: %s",
                     order.symbol.c_str(), order.number.c_str(), result.c_str());
                continue;
            }
            dlog("CANCEL %s order=%s state=%s -> %s (%s) %.2fms | one-shot; fill/partial-fill race remains",
                 order.symbol.c_str(), order.number.c_str(), state.c_str(),
                 ok ? "accepted" : "failed", result.c_str(), rtt_us / 1000.0);
            if (!ok && result.find("UNKNOWN") != std::string::npos) connected = false;
        }
    };
    while (g_app.running.load()) {
        if (!connected) {
            connected = gw.connect_gateway();
            if (!connected) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }
        }
        review_cancel_watch(false);
        TrackItem t;
        if (!g_trk_q.pop(t)) {
            if (g_trk_q.evt) {
                if (WaitForSingleObject(g_trk_q.evt, 100) == WAIT_TIMEOUT) continue;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            continue;
        }
        bool feed = papi_live();
        // First tracked order: the feed may be armed but no PAPIORDER line has
        // arrived yet (the mapping for this very order is still in flight).
        static bool first_try = true;
        if (!feed && first_try && g_papi_ready.load()) feed = true;
        first_try = false;
        std::string number;
        if (feed) {
            std::unique_lock<std::mutex> lk(g_papi_mtx);
            g_papi_cv.wait_for(lk, std::chrono::milliseconds(1500),
                               [&] { return g_rid2num.count(t.rid) != 0; });
            auto it = g_rid2num.find(t.rid);
            if (it != g_rid2num.end()) {
                number = it->second;
                g_rid2num.erase(it);
            }
        }
        if (number.empty()) {
            if (!feed) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            number = gw.query_order_number(t.rid);
            if (number.empty()) {
                if (g_cfg.wl_clipboard)
                    dlog("CANCEL-WARN %s request=%s: order number unresolved; cannot monitor for filter invalidation",
                         t.symbol.c_str(), t.rid.c_str());
                connected = gw.connect_gateway();   // stale connection: rebuild for next item
                continue;
            }
        }
        std::string state;
        {
            std::lock_guard<std::mutex> lk(g_papi_mtx);
            auto it = g_num2state.find(number);
            if (it != g_num2state.end()) {
                state = it->second;
                g_num2state.erase(it);
            }
        }
        if (state.empty() && feed) {
            // OSTAT usually lands a few ms after PAPIORDER; give it a short window.
            std::unique_lock<std::mutex> lk(g_papi_mtx);
            g_papi_cv.wait_for(lk, std::chrono::milliseconds(300),
                               [&] { return g_num2state.count(number) != 0; });
            auto it = g_num2state.find(number);
            if (it != g_num2state.end()) {
                state = it->second;
                g_num2state.erase(it);
            }
        }
        if (state.empty()) state = gw.query_order_state(number);
        dlog("TRACK %s order=%s state=%s", t.symbol.c_str(), number.c_str(), state.c_str());
        if (g_cfg.wl_clipboard && !order_state_is_terminal(state)) {
            cancel_watch.push_back({number, t.symbol});
            bool copy_confirmed = false;
            {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                copy_confirmed = clipboard_whitelist_is_current();
            }
            if (!copy_confirmed)
                dlog("CANCEL-WARN %s order=%s: no fresh successful Locator copy; cancel monitoring waits for source recovery",
                     t.symbol.c_str(), number.c_str());
            review_cancel_watch(true);
        }
    }
}

static void order_worker_main(int idx) {
    // Submit legs must preempt everything else in this process.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    SetThreadPriorityBoost(GetCurrentThread(), TRUE);
    Gateway gw(g_cfg);
    while (g_app.running.load()) {
        if (!gw.connect_gateway()) {
            dlog("submit[%d]: gateway connect failed, retry in 1s", idx);
            std::this_thread::sleep_for(std::chrono::seconds(1));
            continue;
        }
        dlog("submit[%d]: gateway connected (keep-alive%s)", idx,
             g_cfg.json_mode ? ", JSON" : "");
        OrderRequest r;
        while (g_app.running.load()) {
            if (!g_app.queue.pop(r)) {
                // event-driven wait: push() wakes one worker immediately
                if (g_app.queue.evt) {
                    if (WaitForSingleObject(g_app.queue.evt, 20) == WAIT_TIMEOUT) continue;
                } else {
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                }
                continue;
            }
            bool whitelist_allows_order = true;
            if (g_cfg.wl_clipboard) {
                std::lock_guard<std::mutex> lk(g_wl_mtx);
                whitelist_allows_order = clipboard_whitelist_is_current() &&
                                         g_whitelist.count(r.symbol) != 0;
            }
            if (!whitelist_allows_order) {
                dlog("submit[%d]: discarded queued %s; Locator whitelist is stale or changed",
                     idx, r.symbol.c_str());
                flatten_submission_finished(r.symbol, SubmissionOutcome::blocked);
                continue;
            }
            std::string result;
            long long rtt_us = 0;
            long long t_pop = now_us();   // detection -> dequeue (event wake) is logged below
            long long t0 = r.t0_us;
            const std::string& on = (r.side == "Sell" && !g_cfg.short_route.empty()) ? g_cfg.short_route : g_cfg.route;
            if (r.fired_day.empty()) {
                dlog("submit[%d]: discarded %s; fired-state trading date is missing",
                     idx, r.symbol.c_str());
                flatten_submission_finished(r.symbol, SubmissionOutcome::blocked);
                continue;
            }
            bool ok = gw.execute_order(r.symbol, r.side, r.price, r.size, on, result,
                                        rtt_us, r.fired_day, r.window_deadline, r.t0_us);
            if (!ok && result.find("blocked before dispatch:") == 0) {
                dlog("submit[%d]: %s %s", idx, r.symbol.c_str(), result.c_str());
                flatten_submission_finished(r.symbol, SubmissionOutcome::blocked);
                continue;
            }
            flatten_submission_finished(r.symbol, ok ? SubmissionOutcome::accepted
                                                      : SubmissionOutcome::uncertain);
            g_app.total_orders++;
            if (ok) g_app.ok_orders++;
            dlog("ORDER %s %s %lld@%.2f request_id=%s fired_day=%s w%d "
                 "queue_ms=%.2f send_us=%lld reply_read_us=%lld total_ms=%.2f on=[%.96s] -> %.200s",
                 r.symbol.c_str(), r.side.c_str(), r.size, r.price, gw.last_request_id().c_str(),
                 r.fired_day.c_str(), idx, (t_pop - t0) / 1000.0, gw.last_send_us(), rtt_us,
                 (now_us() - t0) / 1000.0, on.c_str(), result.c_str());
            if (!ok)
                dlog("submit[%d]: %s remains fired for today; no retry", idx, r.symbol.c_str());
            if (ok && (g_cfg.track || g_cfg.flatten)) {
                TrackItem ti;
                ti.symbol = r.symbol;
                ti.side = r.side;
                ti.qty = r.size;
                ti.price = r.price;
                ti.rid = gw.last_request_id();
                if (!g_trk_q.push(ti)) {
                    if (g_cfg.wl_clipboard)
                        dlog("CANCEL-WARN %s: track queue full; post-send cancel monitoring unavailable",
                             r.symbol.c_str());
                    else
                        dlog("track queue full, drop %s", r.symbol.c_str());
                }
            }
            // 只有连接层失败才重连此 worker: HTTP 4xx/5xx/Success=false 时 keep-alive
            // 连接仍然健康, 重连反而在竞价爆发期造成连接风暴(实测 w3 日志)。
            if (!ok && result.find(" http=") == std::string::npos)
                break;   // reconnect this worker; other workers keep submitting
        }
    }
}

static int papiorder_listener_port(const Config& cfg) {
    if (cfg.papiorder_port >= 0) return cfg.papiorder_port;
    // Locator pairs can coexist. Do not contend for one port or change the shared
    // PProAPI UDP output as a side effect of starting a pair. HTTP tracking is per engine.
    return cfg.wl_clipboard ? 0 : cfg.udp_port + 1;
}

static void start_submit_pool() {
    if (!g_trk_q.evt) g_trk_q.evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    int n = g_cfg.submit_threads;
    if (n < 1) n = 1;
    if (n > 16) n = 16;
    dlog("submit pool: %d connection(s), track=%d flatten=%d", n, (int)g_cfg.track,
         (int)g_cfg.flatten);
    for (int i = 0; i < n; i++) std::thread(order_worker_main, i).detach();
    if (g_cfg.track || g_cfg.flatten) {
        const int port = papiorder_listener_port(g_cfg);
        if (port > 0) {
            std::thread(papiorder_thread_main, port).detach();
        } else {
            dlog("track: using HTTP order queries; PAPIORDER UDP listener disabled");
        }
        std::thread(track_thread_main).detach();
    }
}

// ---------------- 閸欏啯鏆╃憴锝嗙€?----------------
// ================= post-auction auto flatten =================
// 集合竞价结束后: 用 GetTransactions 统计我们已成交数量, 反向发出 EDGA 限价单平掉.
static bool decode_http_chunks(const std::string& wire, std::string& decoded) {
    decoded.clear();
    size_t pos = 0;
    for (;;) {
        size_t end = wire.find("\r\n", pos);
        if (end == std::string::npos) return false;
        size_t digits_end = wire.find(';', pos);
        if (digits_end == std::string::npos || digits_end > end) digits_end = end;
        if (digits_end == pos) return false;
        size_t size = 0;
        for (size_t i = pos; i < digits_end; ++i) {
            unsigned char c = (unsigned char)wire[i];
            unsigned digit;
            if (c >= '0' && c <= '9') digit = c - '0';
            else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
            else return false;
            if (size > (1024 * 1024 - digit) / 16) return false;
            size = size * 16 + digit;
        }
        pos = end + 2;
        if (size == 0) {
            if (wire.compare(pos, 2, "\r\n") == 0) return pos + 2 == wire.size();
            size_t trailers = wire.find("\r\n\r\n", pos);
            return trailers != std::string::npos && trailers + 4 == wire.size();
        }
        if (size > 1024 * 1024 - decoded.size() ||
            size > wire.size() - pos || wire.size() - pos - size < 2 ||
            wire.compare(pos + size, 2, "\r\n") != 0) return false;
        decoded.append(wire, pos, size);
        pos += size + 2;
    }
}

static std::string plain_get_t(const std::string& path, DWORD timeout_ms,
                               bool* valid_response) {
    if (valid_response) *valid_response = false;
    const long long start = now_us() / 1000;
    const long long deadline = start + (valid_response ? timeout_ms : 8000);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return "";
    DWORD tv = timeout_ms;
    if (setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&tv, sizeof(tv)) != 0 ||
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&tv, sizeof(tv)) != 0) {
        dlog("ERROR gateway: cannot configure socket timeout (%d)", WSAGetLastError());
        closesocket(s);
        return "";
    }
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)g_cfg.gateway_port);
    if (inet_pton(AF_INET, g_cfg.gateway_host.c_str(), &a.sin_addr) != 1) {
        dlog("ERROR gateway: invalid IPv4 address");
        closesocket(s);
        return "";
    }
    if (!connect_until(s, a, (std::min)(deadline, start + timeout_ms))) {
        dlog("ERROR gateway: connect failed (%d)", WSAGetLastError());
        closesocket(s);
        return "";
    }
    if (valid_response) {
        const long long remaining = deadline - now_us() / 1000;
        if (remaining <= 0) {
            closesocket(s);
            return "";
        }
        DWORD send_timeout = (DWORD)(std::min)(remaining, (long long)timeout_ms);
        if (setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&send_timeout,
                       sizeof(send_timeout)) != 0) {
            dlog("ERROR gateway: cannot configure send timeout (%d)", WSAGetLastError());
            closesocket(s);
            return "";
        }
    }
    std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + g_cfg.gateway_host +
                      ":" + std::to_string(g_cfg.gateway_port) +
                      "\r\nConnection: close\r\n\r\n";
    const bool sent = send(s, req.c_str(), (int)req.size(), 0) == (int)req.size();
    if (!sent) {
        dlog("ERROR gateway: request send failed or partial; outcome unknown");
        closesocket(s);
        return "";
    }
    std::string out;
    char buf[8192];
    size_t need = std::string::npos;
    bool oversized = false;
    bool receive_error = false;
    for (;;) {
        if (valid_response) {
            long long remaining = deadline - now_us() / 1000;
            if (remaining <= 0) break;
            DWORD receive_timeout = (DWORD)(std::min)(remaining, (long long)timeout_ms);
            if (setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&receive_timeout,
                           sizeof(receive_timeout)) != 0) {
                dlog("ERROR gateway: cannot configure receive timeout (%d)", WSAGetLastError());
                receive_error = true;
                break;
            }
        }
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out.append(buf, n);
        if (out.size() > 1024 * 1024 + 65536) {
            oversized = true;
            break;
        }
        if (need == std::string::npos) {
            size_t h = out.find("\r\n\r\n");
            if (h != std::string::npos) {
                std::string head = out.substr(0, h);
                size_t p = head.find("Content-Length:");
                if (p == std::string::npos) p = head.find("content-length:");
                if (p != std::string::npos) need = h + 4 + (size_t)atoll(head.c_str() + p + 15);
            }
        }
        if (need != std::string::npos && out.size() >= need) break;
        size_t h = out.find("\r\n\r\n");
        if (h != std::string::npos && need == std::string::npos) {
            std::string head = out.substr(0, h);
            for (char& ch : head) ch = (char)tolower((unsigned char)ch);
            if (head.find("\r\ntransfer-encoding: chunked") != std::string::npos) {
                std::string decoded;
                if (decode_http_chunks(out.substr(h + 4), decoded)) break;
            }
        }
        if (now_us() / 1000 > deadline) break;
    }
    closesocket(s);
    size_t p = out.find("\r\n\r\n");
    std::string body = p == std::string::npos ? out : out.substr(p + 4);
    if (valid_response && !oversized && !receive_error && p != std::string::npos) {
        int status = 0;
        const bool status_ok = sscanf_s(out.c_str(), "HTTP/%*d.%*d %d", &status) == 1 &&
                               status == 200;
        std::string head = out.substr(0, p);
        for (char& ch : head) ch = (char)tolower((unsigned char)ch);
        const size_t cl = head.find("\r\ncontent-length:");
        const bool chunked = head.find("\r\ntransfer-encoding: chunked") != std::string::npos;
        bool complete = false;
        if (chunked && cl == std::string::npos) {
            std::string decoded;
            complete = decode_http_chunks(body, decoded);
            if (complete) body.swap(decoded);
        } else if (cl != std::string::npos) {
            const char* number = head.c_str() + cl + strlen("\r\ncontent-length:");
            while (*number == ' ' || *number == '\t') ++number;
            char* end = nullptr;
            errno = 0;
            const unsigned long long length = strtoull(number, &end, 10);
            while (*end == ' ' || *end == '\t') ++end;
            complete = !chunked && head.find("\r\ncontent-length:", cl + 1) == std::string::npos &&
                       number != end && errno == 0 && (*end == '\r' || *end == '\0') &&
                       length == body.size();
        }
        *valid_response = status_ok && complete && now_us() / 1000 <= deadline;
    }
    return body;
}

static std::string plain_get(const std::string& path) { return plain_get_t(path, 5000); }

static std::string jget(const std::string& s, const char* key) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = s.find(pat);
    if (p == std::string::npos) return "";
    p = s.find(':', p + pat.size());
    if (p == std::string::npos) return "";
    p++;
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) p++;
    if (p < s.size() && s[p] == '"') {
        size_t e = s.find('"', p + 1);
        return e == std::string::npos ? "" : s.substr(p + 1, e - p - 1);
    }
    size_t e = p;
    while (e < s.size() && s[e] != ',' && s[e] != '}' && s[e] != '\n') e++;
    std::string v = s.substr(p, e - p);
    while (!v.empty() && v.back() == ' ') v.pop_back();
    return v;
}

struct PproJsonReader {
    const std::string& text;
    size_t pos = 0;
    std::string content;
    std::string content_object;

    void whitespace() {
        while (pos < text.size() &&
               (text[pos] == ' ' || text[pos] == '\t' ||
                text[pos] == '\r' || text[pos] == '\n')) ++pos;
    }

    bool take(char ch) {
        whitespace();
        if (pos == text.size() || text[pos] != ch) return false;
        ++pos;
        return true;
    }

    bool string(std::string& value) {
        whitespace();
        if (pos == text.size() || text[pos++] != '"') return false;
        value.clear();
        while (pos < text.size()) {
            unsigned char ch = (unsigned char)text[pos++];
            if (ch == '"') return true;
            if (ch < 0x20) return false;
            if (ch != '\\') {
                value += (char)ch;
                continue;
            }
            if (pos == text.size()) return false;
            ch = (unsigned char)text[pos++];
            if (ch == '"' || ch == '\\' || ch == '/') value += (char)ch;
            else if (ch == 'b') value += '\b';
            else if (ch == 'f') value += '\f';
            else if (ch == 'n') value += '\n';
            else if (ch == 'r') value += '\r';
            else if (ch == 't') value += '\t';
            else if (ch == 'u') {
                unsigned code = 0;
                for (int i = 0; i < 4; ++i) {
                    if (pos == text.size()) return false;
                    char c = text[pos++];
                    code <<= 4;
                    if (c >= '0' && c <= '9') code += c - '0';
                    else if (c >= 'a' && c <= 'f') code += c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') code += c - 'A' + 10;
                    else return false;
                }
                value += code <= 0x7f ? (char)code : (char)0x80;
            } else return false;
        }
        return false;
    }

    bool value(unsigned depth) {
        if (depth > 32) return false;
        whitespace();
        if (pos == text.size()) return false;
        if (text[pos] == '"') {
            std::string ignored;
            return string(ignored);
        }
        if (text[pos] == '{' || text[pos] == '[') {
            const bool object = text[pos++] == '{';
            const char close = object ? '}' : ']';
            if (take(close)) return true;
            for (;;) {
                if (object) {
                    std::string ignored;
                    if (!string(ignored) || !take(':')) return false;
                }
                if (!value(depth + 1)) return false;
                if (take(close)) return true;
                if (!take(',')) return false;
            }
        }
        for (const char* literal : {"true", "false", "null"}) {
            const size_t n = strlen(literal);
            if (text.compare(pos, n, literal) == 0) {
                pos += n;
                return true;
            }
        }
        if (text[pos] == '-') ++pos;
        if (pos == text.size()) return false;
        if (text[pos] == '0') ++pos;
        else {
            if (text[pos] < '1' || text[pos] > '9') return false;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
        }
        if (pos < text.size() && text[pos] == '.') {
            ++pos;
            size_t start = pos;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
            if (start == pos) return false;
        }
        if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
            ++pos;
            if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) ++pos;
            size_t start = pos;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
            if (start == pos) return false;
        }
        return true;
    }

    bool response(bool& success) {
        if (!take('{')) return false;
        bool seen = false;
        bool seen_content = false;
        bool seen_errors = false;
        bool has_errors = false;
        if (take('}')) return false;
        for (;;) {
            std::string key;
            if (!string(key) || !take(':')) return false;
            if (key == "Success") {
                if (seen) return false;
                seen = true;
                whitespace();
                if (pos < text.size() && text[pos] == '"') {
                    std::string result;
                    if (!string(result)) return false;
                    success = result == "true";
                } else if (text.compare(pos, 4, "true") == 0) {
                    pos += 4;
                    success = true;
                } else {
                    if (!value(0)) return false;
                    success = false;
                }
            } else if (key == "Content") {
                if (seen_content) return false;
                seen_content = true;
                whitespace();
                if (pos < text.size() && text[pos] == '"') {
                    if (!string(content)) return false;
                } else {
                    const size_t start = pos;
                    const bool object = pos < text.size() && text[pos] == '{';
                    if (!value(0)) return false;
                    if (object) content_object = text.substr(start, pos - start);
                    else if (pos - start <= 64) {
                        const auto first = text.begin() + start;
                        const auto last = text.begin() + pos;
                        if (std::all_of(first, last, [](char ch) { return ch >= '0' && ch <= '9'; }))
                            content.assign(first, last);
                    }
                }
            } else if (key == "Errors") {
                if (seen_errors) return false;
                seen_errors = true;
                whitespace();
                if (pos < text.size() && text[pos] == '"') {
                    std::string errors;
                    if (!string(errors)) return false;
                    has_errors = !errors.empty();
                } else if (text.compare(pos, 4, "null") == 0) {
                    pos += 4;
                } else {
                    if (!value(0)) return false;
                    has_errors = true;
                }
            } else if (!value(0)) return false;
            if (take('}')) {
                success = success && !has_errors;
                return seen;
            }
            if (!take(',')) return false;
        }
    }

    bool envelope(bool& success) {
        if (text.size() > 1024 * 1024 || !take('{')) return false;
        bool seen = false;
        if (take('}')) return false;
        for (;;) {
            std::string key;
            if (!string(key) || !take(':')) return false;
            if (key == "Responce") {
                if (seen || !response(success)) return false;
                seen = true;
            } else if (!value(0)) return false;
            if (take('}')) {
                whitespace();
                return seen && pos == text.size();
            }
            if (!take(',')) return false;
        }
    }

    bool succeeded() {
        bool success = false;
        return envelope(success) && success;
    }
};

static bool ppro_json_envelope(const std::string& payload) {
    bool success = false;
    PproJsonReader reader{payload};
    return reader.envelope(success);
}

static bool ppro_json_payload(const std::string& body, std::string& payload) {
    const size_t header_end = body.find("\r\n\r\n");
    if (header_end == std::string::npos) return false;
    std::string header = body.substr(0, header_end);
    for (char& ch : header) ch = (char)tolower((unsigned char)ch);
    payload = body.substr(header_end + 4);
    if (header.find("\r\ntransfer-encoding: chunked") != std::string::npos) {
        std::string decoded;
        if (!decode_http_chunks(payload, decoded)) return false;
        payload.swap(decoded);
    }
    return true;
}

static bool ppro_json_success(const std::string& body, std::string* content) {
    std::string payload;
    if (!ppro_json_payload(body, payload)) return false;
    PproJsonReader reader{payload};
    if (!reader.succeeded()) return false;
    if (content) *content = reader.content;
    return true;
}

static bool ppro_json_content_field(const std::string& body, const char* field,
                                    std::string& result) {
    std::string payload;
    if (!ppro_json_payload(body, payload)) return false;
    PproJsonReader envelope{payload};
    if (!envelope.succeeded() || envelope.content_object.empty()) return false;
    PproJsonReader object{envelope.content_object};
    if (!object.take('{')) return false;
    bool seen = false;
    if (object.take('}')) return false;
    for (;;) {
        std::string key;
        if (!object.string(key) || !object.take(':')) return false;
        if (key == field) {
            if (seen) return false;
            seen = true;
            object.whitespace();
            if (object.pos < object.text.size() && object.text[object.pos] == '"') {
                if (!object.string(result)) return false;
            } else {
                const size_t start = object.pos;
                if (!object.value(0)) return false;
                result = object.text.substr(start, object.pos - start);
                if (result.empty()) return false;
                for (unsigned char ch : result)
                    if (!isdigit(ch)) return false;
            }
        } else if (!object.value(0)) return false;
        if (object.take('}')) {
            object.whitespace();
            return seen && !result.empty() && result.size() <= 128 &&
                   object.pos == object.text.size();
        }
        if (!object.take(',')) return false;
    }
}

static int hms_to_sec(const std::string& hms) {
    int h = 0, m = 0, s = 0;
    sscanf_s(hms.c_str(), "%d:%d:%d", &h, &m, &s);
    return h * 3600 + m * 60 + s;
}

static std::string flatten_user() {
    static std::string u;
    if (!u.empty()) return u;
    std::string b = plain_get("/GetEnvironment?");
    u = jget(b, "User");
    return u;
}

enum class FlattenResult { complete, retry, manual_review };

static FlattenResult run_flatten_session(const std::string& end_hms) {
    static auto urlenc = [](const std::string& s) {
        std::string o;
        for (char c : s) {
            if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') o += c;
            else { char h[8]; sprintf_s(h, "%%%02X", (unsigned char)c); o += h; }
        }
        return o;
    };
    {
        std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.active = true;
        ++g_flatten_lifecycle.revision;
    }
    const long long start = now_us() / 1000;
    const long long deadline = start + 90000;
    std::set<std::string> completed;
    for (int round = 0;; round++) {
        std::set<std::string> syms;
        {
            std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
            for (const std::string& sym : g_flatten_lifecycle.accepted) {
                if (!completed.count(sym)) syms.insert(sym);
            }
        }
        if (!syms.empty())
            dlog("flatten: session round %d at %s, %d symbol(s)", round + 1,
                 end_hms.c_str(), (int)syms.size());
        bool all_ok = true;
        int batches = 0;
        for (auto it = syms.begin(); it != syms.end();) {
            if (!g_app.running.load() || now_us() / 1000 >= deadline) {
                all_ok = false;
                break;
            }
            std::string list;
            std::vector<std::string> batch;
            int cnt = 0;
            for (; it != syms.end() && cnt < 40; ++it, ++cnt) {
                if (!list.empty()) list += ',';
                list += urlenc(*it);
                batch.push_back(*it);
            }
            batches++;
            bool batch_ok = false;
            for (int n = 0; n < 5; n++) {
                const long long remaining = deadline - now_us() / 1000;
                if (!g_app.running.load() || remaining <= 0) break;
                const DWORD timeout = (DWORD)(std::min)(remaining, 5000LL);
                bool response_valid = false;
                std::string b = plain_get_t("/Flatten?symbol=" + list, timeout,
                                            &response_valid);
                if (response_valid && PproJsonReader{b}.succeeded()) {
                    batch_ok = true;
                    break;
                } else {
                    dlog("flatten: batch %d (%d syms) attempt %d FAILED resp=%.160s", batches,
                         cnt, n + 1, b.c_str());
                }
                const long long wait = deadline - now_us() / 1000;
                if (wait > 0 && g_app.running.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds((std::min)(wait, 500LL)));
            }
            if (batch_ok) completed.insert(batch.begin(), batch.end());
            else all_ok = false;
        }
        {
            std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
            bool all_accounted = g_flatten_lifecycle.source_ready &&
                                 g_flatten_lifecycle.pending == 0;
            for (const std::string& sym : g_flatten_lifecycle.accepted)
                if (!completed.count(sym)) all_accounted = false;
            if (all_accounted && now_us() / 1000 >= start + 1000) {
                g_flatten_lifecycle.active = false;
                ++g_flatten_lifecycle.revision;
                if (g_persistence_failed.load() ||
                    g_flatten_lifecycle.reconciliation_required ||
                    !g_flatten_lifecycle.uncertain.empty()) {
                    g_flatten_lifecycle.reconciliation_required = true;
                    request_review_notification();
                    dlog("ERROR flatten: incomplete; unresolved submissions or state error require manual reconciliation");
                    return FlattenResult::manual_review;
                }
                if (completed.empty())
                    dlog("flatten: no acknowledged symbols; no Flatten requests sent");
                else
                    dlog("flatten: all acknowledged symbols received successful Flatten responses");
                return FlattenResult::complete;
            }
        }
        if (!g_app.running.load() || now_us() / 1000 > deadline) {
            std::lock_guard<std::mutex> lk(g_flatten_lifecycle.mtx);
            g_flatten_lifecycle.active = false;
            g_flatten_lifecycle.reconciliation_required = true;
            ++g_flatten_lifecycle.revision;
            request_review_notification();
            dlog("ERROR flatten: incomplete or timed out; manual reconciliation required");
            return FlattenResult::retry;
        }
        if (!all_ok) {
            dlog("flatten: %d batch(es) attempted; failed batches retry in 3s", batches);
            const long long remaining = deadline - now_us() / 1000;
            if (remaining > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds((std::min)(remaining, 3000LL)));
        } else {
            const long long remaining = deadline - now_us() / 1000;
            if (remaining > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds((std::min)(remaining, 100LL)));
        }
    }
}

// 监听竞价结束: 优先用 --flatten-times 指定的结束时刻; 否则取 --window 各窗口的结束时刻
static void flatten_thread_main() {
    dlog("flatten: watcher on (immediate, times='%s' window='%s')",
         g_cfg.flatten_times.c_str(), g_cfg.window.c_str());
    std::string done_key;
    std::string manual_key;
    while (g_app.running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::vector<std::string> ends;
        if (!g_cfg.flatten_times.empty()) {
            size_t p = 0;
            while (p <= g_cfg.flatten_times.size()) {
                size_t semi = g_cfg.flatten_times.find(';', p);
                std::string t = g_cfg.flatten_times.substr(
                    p, semi == std::string::npos ? std::string::npos : semi - p);
                if (!t.empty()) ends.push_back(t);
                if (semi == std::string::npos) break;
                p = semi + 1;
            }
        } else if (!g_cfg.window.empty()) {
            size_t pos = 0;
            while (pos < g_cfg.window.size()) {
                size_t semi = g_cfg.window.find(';', pos);
                std::string seg = g_cfg.window.substr(
                    pos, semi == std::string::npos ? std::string::npos : semi - pos);
                pos = (semi == std::string::npos) ? g_cfg.window.size() : semi + 1;
                size_t dash = seg.find('-');
                if (dash == std::string::npos) continue;
                ends.push_back(seg.substr(dash + 1));
            }
        }
        if (ends.empty()) continue;
        std::string now = now_hms();
        int now_sec = hms_to_sec(now);
        std::string today = today_str();
        if (today.empty()) {
            dlog("ERROR flatten: cannot determine Eastern trading date");
            continue;
        }
        for (auto& end_hms : ends) {
            int end_sec = hms_to_sec(end_hms);
            // 到点(±0 延迟)立即平仓; 结束时刻后 30 秒内仍可补触发
            if (now_sec < end_sec || now_sec > end_sec + 120) continue;
            std::string key = today + "|" + end_hms;
            if (key == done_key || key == manual_key) continue;
            FlattenResult result = run_flatten_session(end_hms);
            if (result == FlattenResult::complete) done_key = key;
            else if (result == FlattenResult::manual_review) manual_key = key;
        }
    }
}

static bool strategy_mode_valid(const Config& cfg) {
    return cfg.strategy && cfg.strategy->configured() &&
           cfg.headless && cfg.wl_clipboard && cfg.follow_pid > 0 && !cfg.follow_created.empty() &&
           valid_order_windows(cfg.window) && cfg.track && cfg.json_mode &&
           !cfg.feed_direct && !cfg.follow_window && cfg.watch_csv.empty() &&
           cfg.auto_export_csv.empty() && (cfg.side.empty() || cfg.side == "B" || cfg.side == "S") &&
           cfg.route == ROUTE_NAMES_BUY[kLocatorLimitDay] &&
           cfg.short_route == ROUTE_NAMES_SELL[kLocatorLimitDay];
}

static bool parse_args(int argc, wchar_t** argv, const entry::Strategy& available = entry::installed) {
    if (argc < 1 || !argv || !argv[0]) return false;
    bool valid = true;
    bool sizing_seen = false;
    bool unknown_argument = false;
    auto argument = [&](const wchar_t* value) -> std::string {
        const int n = value ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1,
                                                  nullptr, 0, nullptr, nullptr) : 0;
        std::string s(n, '\0');
        if (!n || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1,
                                       s.data(), n, nullptr, nullptr) != n) {
            valid = false;
            return {};
        }
        s.pop_back();
        return s;
    };
    for (int i = 1; i < argc; i++) {
        const auto a = argument(argv[i]);
        auto next = [&]() -> std::string {
            auto s = i + 1 < argc ? argument(argv[++i]) : std::string{};
            // A missing option value must not consume the following switch
            // or accidentally turn an algorithm token into unrelated data.
            if (s.rfind("--", 0) == 0 || (a != "--shares" && s.rfind("algo:", 0) == 0))
                valid = false;
            if (s.empty()) unknown_argument = true;
            return s;
        };
        if (a == "--udp-port") g_cfg.udp_port = atoi(next().c_str());
        else if (a == "--gateway") {
            std::string v = next();
            size_t c = v.find(':');
            g_cfg.gateway_host = v.substr(0, c);
            g_cfg.gateway_port = c == std::string::npos ? 8080 : atoi(v.c_str() + c + 1);
        } else if (a == "--route") g_cfg.route = next();
        else if (a == "--short-route") g_cfg.short_route = next();
        else if (a == "--side") g_cfg.side = next();
        else if (a == "--min-size") g_cfg.min_size = _atoi64(next().c_str());
        else if (a == "--price-min") g_cfg.price_min = atof(next().c_str());
        else if (a == "--price-max") g_cfg.price_max = atof(next().c_str());
        else if (a == "--window") {
            if (!g_cfg.window.empty()) return false;
            g_cfg.window = next();
            if (!valid_order_windows(g_cfg.window)) return false;
        }
        else if (a == "--shares") {
            const auto value = next();
            if (sizing_seen) valid = false;
            sizing_seen = true;
            if (available.configured() && value == entry::launch_token(available))
                g_cfg.strategy = &available;
            else if (!positive_shares(value, g_cfg.shares))
                valid = false;
        }
        else if (a == "--no-json") g_cfg.json_mode = false;
        else if (a == "--track") g_cfg.track = true;
        else if (a == "--headless") g_cfg.headless = true;
        else if (a == "--follow-window") g_cfg.follow_window = true;
        else if (a == "--wl-clipboard") g_cfg.wl_clipboard = true;
        else if (a == "--wl-source") {
            g_cfg.wl_source = next();
            if (g_cfg.wl_source != "auto" && g_cfg.wl_source != "memory" &&
                g_cfg.wl_source != "clipboard") valid = false;
        }
        else if (a == "--locator-mem-ms") {
            g_cfg.locator_mem_ms = atoi(next().c_str());
            if (g_cfg.locator_mem_ms < 1) g_cfg.locator_mem_ms = 1;
            if (g_cfg.locator_mem_ms > 1000) g_cfg.locator_mem_ms = 1000;
        }
        else if (a == "--follow-instance") {
            if (g_cfg.follow_instance || !positive_shares(next(), g_cfg.follow_instance)) return false;
        }
        else if (a == "--follow-pid") {
            if (g_cfg.follow_pid || !positive_shares(next(), g_cfg.follow_pid)) return false;
        }
        else if (a == "--follow-created") {
            if (!g_cfg.follow_created.empty()) return false;
            g_cfg.follow_created = next();
            if (g_cfg.follow_created.empty() || g_cfg.follow_created.size() > 20 ||
                g_cfg.follow_created.find_first_not_of("0123456789") != std::string::npos) return false;
        }
        else if (a == "--feed-direct") g_cfg.feed_direct = true;
        else if (a == "--top-n") {
            g_cfg.top_n = atoi(next().c_str());
            if (g_cfg.top_n < 0) g_cfg.top_n = 0;
            if (g_cfg.top_n > 200) g_cfg.top_n = 200;
        }
        else if (a == "--dump-snap") g_cfg.dump_snap = true;
        else if (a == "--cushion-mode") g_cfg.cushion_mode = next();
        else if (a == "--cushion-value") g_cfg.cushion_value = atof(next().c_str());
        else if (a == "--cushion-pct") g_cfg.cushion_pct = atof(next().c_str());
        else if (a == "--cushion-abs") g_cfg.cushion_abs = atof(next().c_str());
        else if (a == "--flatten") g_cfg.flatten = true;
        else if (a == "--flatten-times") g_cfg.flatten_times = next();
        else if (a == "--watch-csv") g_cfg.watch_csv = next();
        else if (a == "--auto-export") g_cfg.auto_export_csv = next();
        else if (a == "--export-interval") g_cfg.export_interval = atoi(next().c_str());
        else if (a == "--poll-us") {
            g_cfg.poll_us = atoi(next().c_str());
            if (g_cfg.poll_us < 100) g_cfg.poll_us = 100;
            if (g_cfg.poll_us > 20000) g_cfg.poll_us = 20000;
        }
        else if (a == "--submit-threads") {
            g_cfg.submit_threads = atoi(next().c_str());
            if (g_cfg.submit_threads < 1) g_cfg.submit_threads = 1;
            if (g_cfg.submit_threads > 16) g_cfg.submit_threads = 16;
        }
        else if (a == "--api-region") g_cfg.api_region = atoi(next().c_str());
        else if (a == "--papiorder-port") g_cfg.papiorder_port = atoi(next().c_str());
        else if (a == "--no-papiorder") g_cfg.papiorder_port = 0;
        else if (a == "--no-whitelist-uia") g_cfg.whitelist_uia = false;
        else if (a == "--whitelist-uia-ms") {
            g_cfg.whitelist_uia_ms = atoi(next().c_str());
            if (g_cfg.whitelist_uia_ms < 100) g_cfg.whitelist_uia_ms = 100;
            if (g_cfg.whitelist_uia_ms > 5000) g_cfg.whitelist_uia_ms = 5000;
        }
        else if (a == "--uia-export-interval") {
            g_cfg.uia_export_interval = atoi(next().c_str());
            if (g_cfg.uia_export_interval < 0) g_cfg.uia_export_interval = 0;
            if (g_cfg.uia_export_interval > 3600) g_cfg.uia_export_interval = 3600;
        }
        else if (a == "--engine-id") g_cfg.engine_id = next();
        else if (a == "--prefix") g_cfg.title_prefix = next();
        else if (a.rfind("--shares", 0) == 0 || a.rfind("algo:", 0) == 0 ||
                 a.rfind("--window", 0) == 0 || a.rfind("--follow-created", 0) == 0)
            return false;
        else unknown_argument = true;
    }
    // The paired launch protocol always supplies one explicit size. Only
    // legacy, unpaired modes may omit it and use the historical default.
    if (!g_cfg.follow_created.empty() &&
        (!sizing_seen || unknown_argument ||
         !g_cfg.headless || !g_cfg.wl_clipboard || g_cfg.follow_pid <= 0 ||
         g_cfg.follow_instance <= 0 || g_cfg.engine_id != strategy_pair::engine_id(g_cfg.follow_instance) ||
         g_cfg.follow_window || !g_cfg.watch_csv.empty() || !g_cfg.auto_export_csv.empty())) return false;
    return valid && (g_cfg.strategy ? strategy_mode_valid(g_cfg) : g_cfg.shares > 0);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    g_hinst = hInst;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!parse_args(argc, argv)) {
        dlog("ERROR: invalid arguments (check shares, installed algorithm, Locator mode, routes and window)");
        return 1;
    }

    if (g_cfg.headless && g_cfg.feed_direct &&
        (g_cfg.wl_clipboard || g_cfg.follow_window ||
         !g_cfg.watch_csv.empty() || !g_cfg.auto_export_csv.empty())) {
        dlog("ERROR: --feed-direct cannot be combined with Locator or CSV order modes");
        return 1;
    }

    // 閸狀喕绶ユ禍鎺撴灱闁? 鐟奉厼鐣剧憰鏍崶閻劌鎮撻崥宥囨畱 mutex 閸掋倖鏌楀鏇熸惛閺勵垰鎯侀崷銊╀罕鐞?
    static HANDLE g_mutex = nullptr;
    std::string mutex_n = strategy_pair::engine_mutex(g_cfg.engine_id);
    g_mutex = CreateMutexA(nullptr, TRUE, mutex_n.c_str());
    const DWORD mutex_error = GetLastError();
    if (!g_mutex) {
        dlog("ERROR: cannot create engine mutex (%lu)", mutex_error);
        return 1;
    }
    if (mutex_error == ERROR_ALREADY_EXISTS) return 0;

    strategy_pair::Handle locator_guard;
    if (g_cfg.headless && g_cfg.wl_clipboard && g_cfg.follow_pid > 0) {
        g_bound_locator = strategy_pair::bind_locator(g_cfg.follow_pid, g_cfg.follow_created);
        if (!g_bound_locator) {
            dlog("ERROR: paired Locator identity changed or unavailable; engine not started");
            return 1;
        }
        locator_guard = strategy_pair::claim("Local\\ImbalanceAutoOrderSource_" +
                                             std::to_string(g_cfg.follow_pid));
        if (!locator_guard) {
            dlog("ERROR: Locator source is already in use or unavailable");
            return 1;
        }
    }

    char dir[MAX_PATH];
    const DWORD path_size = GetModuleFileNameA(nullptr, dir, MAX_PATH);
    if (path_size == 0 || path_size >= MAX_PATH) {
        dlog("ERROR: cannot determine engine directory");
        return 1;
    }
    char* slash = strrchr(dir, '\\');
    if (!slash) return 1;
    *(slash + 1) = 0;
    if (!initialize_shared_fired(dir)) return 1;

    std::string stop_path, pid_path;
    if (g_cfg.headless) {
        stop_path = std::string(dir) + "autotrade_" + g_cfg.engine_id + ".stop";
        pid_path = std::string(dir) + "engine_" + g_cfg.engine_id + ".pid";
        if (!DeleteFileA(stop_path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
            dlog("ERROR: cannot clear stale stop signal");
            return 1;
        }
        FILE* pf = nullptr;
        if (fopen_s(&pf, pid_path.c_str(), "w") != 0 || !pf) {
            dlog("ERROR: cannot create engine PID file");
            return 1;
        }
        bool pid_ok = fprintf(pf, "%lu", (unsigned long)GetCurrentProcessId()) > 0;
        if (fclose(pf) != 0) pid_ok = false;
        if (!pid_ok) {
            dlog("ERROR: cannot write engine PID file");
            DeleteFileA(pid_path.c_str());
            return 1;
        }
    }

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    // Auto-reset event: MpQueue::push() signals it so the submit thread wakes in
    // microseconds instead of falling back to the 100us sleep-poll path.
    g_app.queue.evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    if (g_cfg.headless) {
        std::thread clipboard_worker;
        std::thread(review_notification_thread_main).detach();
        // Compete with the Qt tool for CPU during bursts; all our threads are
        // event/timer driven, so this does not starve the desktop.
        SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
        // 瀵板苯褰村Ο鈥崇础: 娑撳秴缂撴禒璁崇秿鐟曟牜鐛?閸樼喓澧?PPro8 鐟曟牜鐛ョ挩鐘洪搨妞ゎ垳銇?,缁辨棁鍤滈崟鏇氱瑓閸?
        const std::string sizing = g_cfg.strategy ? entry::launch_token(*g_cfg.strategy) : std::to_string(g_cfg.shares);
        dlog("engine start pid=%lu id=%s gateway=%s:%d locator_pid=%d instance=%d shares=%s "
             "wl_clipboard=%d track=%d flatten=%d json=%d window='%s'",
             GetCurrentProcessId(), g_cfg.engine_id.c_str(), g_cfg.gateway_host.c_str(), g_cfg.gateway_port,
             g_cfg.follow_pid, g_cfg.follow_instance, sizing.c_str(), g_cfg.wl_clipboard, g_cfg.track,
             g_cfg.flatten, g_cfg.json_mode, g_cfg.window.c_str());
        dlog("engine build: v1.9 " __DATE__ " " __TIME__ " (isolated Locator strategies; HTTP tracking; Axiom 0.54 display-set memory source) route='%s' short='%s'",
             g_cfg.route.c_str(), g_cfg.short_route.c_str());
        if (!g_cfg.auto_export_csv.empty() && g_cfg.watch_csv.empty())
            g_cfg.watch_csv = g_cfg.auto_export_csv;
        if (!g_cfg.auto_export_csv.empty())
            std::thread(auto_export_thread_main).detach();
        if (!g_cfg.watch_csv.empty()) {
            // CSV export watch mode: export refreshes the symbol whitelist;
            // ordering itself is driven by the real-time snapshot thread.
            dlog("engine: WHITELIST+RT mode (export sets filter, memory drives orders)");
            std::thread(csv_watch_thread_main).detach();
            // Heavy snapshot scans run on their own low-priority threads.
            std::thread(snap_index_thread_main).detach();
            std::thread(circ_watch_thread_main).detach();
            if (g_cfg.whitelist_uia && g_cfg.follow_pid > 0)
                std::thread(whitelist_uia_thread_main).detach();
            std::thread(snapshot_rt_thread_main).detach();
        } else if (g_cfg.wl_clipboard) {
            // Locator-filter mode: the Locator owns the filter. Axiom 0.54 cannot copy its
            // table, so its display set is read from memory; other builds keep the clipboard.
            bool use_memory = g_cfg.wl_source == "memory";
            if (g_cfg.wl_source == "auto" && g_cfg.follow_pid > 0) {
                std::string reason;
                use_memory = locator_mem::is_verified_axiom_locator((DWORD)g_cfg.follow_pid, reason);
                dlog("engine: Locator list source auto -> %s (%s)", use_memory ? "memory" : "clipboard",
                     use_memory ? "verified Axiom 0.54 Locator" : reason.c_str());
            }
            std::thread(snap_index_thread_main).detach();
            std::thread(circ_watch_thread_main).detach();
            std::thread(snapshot_rt_thread_main).detach();
            if (use_memory) {
                g_wl_auth_max_age_us.store(kLocatorMemoryMaxAgeUs);
                dlog("engine: LOCATOR-FILTER mode (Locator display-set memory whitelist + shared-memory RT)");
                clipboard_worker = std::thread(wl_locator_memory_thread_main);
            } else {
                dlog("engine: LOCATOR-FILTER mode (clipboard whitelist + shared-memory RT)");
                const HWND clipboardWindow = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
                                                             HWND_MESSAGE, nullptr, hInst, nullptr);
                if (clipboardWindow) clipboard_worker = std::thread(wl_clipboard_thread_main, clipboardWindow);
                else dlog("ERROR wl-clip: could not create clipboard window; ordering blocked");
            }
        } else if (g_cfg.follow_window) {
            // Hybrid mode: visible (filtered) rows from the window + authoritative
            // side/price from IMBAL_SNAP shared memory. Falls back to pure OCR
            // pricing if the snapshot cannot be mapped.
            dlog("engine: HYBRID mode (window filter + shared-memory prices)");
            std::thread(follow_window_thread_main).detach();
        } else
            std::thread(recv_thread_main).detach();
        // 免導出模式: 本地 top-N 選股 + 自己訂閱 IMBALANCE 饋送
        if (g_cfg.feed_direct)
            std::thread(feed_topn_thread_main).detach();
        // flatten watcher runs in every mode (previously only WHITELIST+RT mode):
        // a UDP-mode engine with --flatten silently never flattened.
        if (g_cfg.flatten)
            std::thread(flatten_thread_main).detach();
        start_submit_pool();
        // 缁涘绶熼柅鈧崙楦库枙閾?stop 濡炬梹顢嶉悽杈嶇€规俺顩荤粣妤€顕犻崗? 閹存牔鎹㈡担鏇♀枙閹?
        MSG msg;
        for (;;) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) break;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (GetFileAttributesA(stop_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
                dlog("stop signal received, exiting");
                break;
            }
            Sleep(300);
        }
        g_app.running = false;
        if (clipboard_worker.joinable()) clipboard_worker.join();
        DeleteFileA(stop_path.c_str());   // 退出时清理 stop 信号文件
        DeleteFileA(pid_path.c_str());
        WSACleanup();
        return 0;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = main_wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = make_icon();
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(0, MAIN_CLASS, L"Imbalance Locator", WS_OVERLAPPEDWINDOW,
                                100, 100, 800, 500, nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nShow);

    std::thread(recv_thread_main).detach();
    start_submit_pool();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_app.running = false;
    WSACleanup();
    return 0;
}





















