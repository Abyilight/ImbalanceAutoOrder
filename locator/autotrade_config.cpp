// autotrade_config.cpp — Auto-order control window (simplified)
//
// The paired Locator authorizes the universe. Optional compiled strategies
// can further select rows and size them instead of using fixed shares.
// This window only controls:
//   1. Fixed shares or algorithm selection and sizing; offline preview
//   2. Order type (route)
//   3. Time window (from HH:MM:SS to HH:MM:SS)
//   4. Start / Stop auto-ordering
//
// Pairs with one original Imbalance Locator window by process PID:
//   - sits next to it, follows it when dragged (both directions)
//   - closing either window closes its mate; preserve armed/unknown flatten
//
#include "gateway_listener.h"
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <uiautomation.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <share.h>
#include <string>
#include <string_view>
#include "input_validation.h"
#include "entry_strategy_config.h"
#include "locator_order_types.h"
#include "strategy_pair.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdiplus.lib")
#include <gdiplus.h>

static HINSTANCE g_hinst = nullptr;
static HFONT g_font = nullptr;        // Segoe UI 9pt
static HFONT g_font_bold = nullptr;   // bold for group titles / start button
static HFONT g_font_small = nullptr;  // 8pt small caps labels
static HFONT g_font_title = nullptr;  // 15pt window title
static HBRUSH g_bg = nullptr;         // window background brush
static HBRUSH g_white = nullptr;      // card background brush
static HBRUSH g_soft = nullptr;       // disabled field background
static HFONT g_font_caps = nullptr;   // bold small caps for card titles
static ULONG_PTR g_gdip = 0;          // GDI+ token

// Modern palette
#define CLR_BG      RGB(0xF1, 0xF5, 0xF9)
#define CLR_CARD    RGB(0xFF, 0xFF, 0xFF)
#define CLR_BORDER  RGB(0xE2, 0xE8, 0xF0)
#define CLR_TEXT    RGB(0x0F, 0x17, 0x2A)
#define CLR_MUTED   RGB(0x64, 0x74, 0x8B)
#define CLR_FIELD   RGB(0xCB, 0xD5, 0xE1)
#define CLR_SOFT    RGB(0xF8, 0xFA, 0xFC)
#define CLR_HEADER  RGB(0x0F, 0x17, 0x2A)
#define CLR_WARN    RGB(0xF5, 0x9E, 0x0B)
#define CLR_ACCENT  RGB(0x25, 0x63, 0xEB)
#define CLR_ACCENT2 RGB(0x1D, 0x4E, 0xD8)
#define CLR_DANGER  RGB(0xB9, 0x1C, 0x1C)
#define CLR_OK      RGB(0x16, 0xA3, 0x4A)
static int g_instance = 0;               // display number of the paired window
static DWORD g_pair_pid = 0;             // pid of the paired original tool window
static std::string g_engine_id = "default";
static strategy_pair::Handle g_locator_process;
static strategy_pair::Handle g_engine_process;
static std::string g_pair_created;
static HWND g_pair_window = nullptr;
static bool g_dragging = false;
// 侧栏收纳: 最小化时缩成贴在 Locator 右边缘的细条
static bool g_collapsed = false;
static RECT g_restore_rect{0, 0, 0, 0};
static const int COLLAPSED_W = 28;
static bool g_orig_was_right = true;
static DWORD g_engine_pid = 0;
static bool g_engine_flatten_known = false;
static bool g_engine_flatten = false;
static constexpr char kLocatorIdle[] = "Orders require a verified copy from the paired Locator.";
static constexpr char kLocatorUnknown[] = "Locator status unavailable. Check the engine log.";
static const char* g_locator_status = kLocatorIdle;
enum class EngineStatus { idle, running, unknown };
static EngineStatus g_engine_status = EngineStatus::idle;

static std::string settings_title() {
    if (!g_pair_pid) return "Auto Order v1.9 - Settings";
    const char* state = g_engine_status == EngineStatus::running ? "Engine running" :
                        g_engine_status == EngineStatus::unknown ? "Check engine" : "Idle";
    return g_engine_id + " - " + state + " - Locator PID " +
           std::to_string(g_pair_pid) + " - Auto Order v1.9";
}

static HWND g_shares = nullptr;
static HWND g_shares_label = nullptr, g_algo_check = nullptr;
static bool g_use_algo = false;  // explicit per panel; never read from an INI
static constexpr int kPreview = 18;

static int g_route_index = 0;  // Fixed-share route; the only one saved to the INI.
static int g_algorithm_route = -1;  // Explicit selection in this panel, never inherited.
static int selected_route_index() {
    return g_use_algo ? g_algorithm_route : g_route_index;
}
static RECT g_rc_shares_field{200, 127, 460, 157};
static RECT g_rc_route_field{200, 167, 460, 197};
static RECT g_rc_cushion_field{200, 203, 272, 233};       // Percent 缓冲
static RECT g_rc_cushion_abs_field{200, 241, 272, 271};   // Fixed 缓冲

static RECT g_rc_open_start_field{200, 350, 276, 380};
static RECT g_rc_open_end_field{296, 350, 372, 380};
static RECT g_rc_close_start_field{200, 384, 276, 414};
static RECT g_rc_close_end_field{296, 384, 372, 414};
static HWND g_cushion_pct_edit = nullptr, g_cushion_abs_edit = nullptr;
static HWND g_chk_pct = nullptr, g_chk_abs = nullptr;
static bool g_ck_cushion_pct = false, g_ck_cushion_abs = false;
static HWND g_open_start_edit = nullptr, g_open_end_edit = nullptr;
static HWND g_close_start_edit = nullptr, g_close_end_edit = nullptr;
static HWND g_status = nullptr, g_start_btn = nullptr;
static HWND g_close_preset = nullptr;
static HWND g_open_preset = nullptr;
// ownerdraw 按钮不维护 BM_SETCHECK 状态 -> 自行保存勾选态
static bool g_ck_open = false, g_ck_close = false, g_ck_flatten = false;
static HWND g_flatten_chk = nullptr;
static bool g_route_active = false;   // route dropdown open (highlight border)
static bool* chk_state(HWND c) {
    if (c == g_algo_check) return &g_use_algo;
    if (c == g_open_preset) return &g_ck_open;
    if (c == g_close_preset) return &g_ck_close;
    if (c == g_flatten_chk) return &g_ck_flatten;
    if (c == g_chk_pct) return &g_ck_cushion_pct;
    if (c == g_chk_abs) return &g_ck_cushion_abs;
    static bool dummy = false;
    return &dummy;
}

// ---------------- helpers ----------------
static std::string edit_text(HWND h) {
    int n = GetWindowTextLengthA(h);
    std::string s(n, 0);
    GetWindowTextA(h, &s[0], n + 1);
    return s;
}

static void set_edit(HWND h, const std::string& s) {
    SetWindowTextA(h, s.c_str());
}

static std::string exe_dir() {
    char dir[MAX_PATH];
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    char* slash = strrchr(dir, '\\');
    if (slash) *(slash + 1) = 0;
    return dir;
}

static std::string ini_path() {
    if (g_instance > 0)
        return exe_dir() + "autotrade_" + std::to_string(g_instance) + ".ini";
    return exe_dir() + "autotrade.ini";
}

static std::string mutex_name() {
    return strategy_pair::engine_mutex(g_engine_id);
}

static std::string stop_path() {
    return exe_dir() + "autotrade_" + g_engine_id + ".stop";
}

static std::string pid_path() {
    return exe_dir() + "engine_" + g_engine_id + ".pid";
}

static std::string ini_get(const char* key, const char* def) {
    char buf[512];
    GetPrivateProfileStringA("autotrade", key, def, buf, sizeof(buf), ini_path().c_str());
    return buf;
}

static void ini_set(const char* key, const std::string& v) {
    WritePrivateProfileStringA("autotrade", key, v.c_str(), ini_path().c_str());
}

static bool engine_running() {
    const auto name = mutex_name();
    strategy_pair::Handle m(OpenMutexA(SYNCHRONIZE, FALSE, name.c_str()));
    return m || GetLastError() != ERROR_FILE_NOT_FOUND;
}

static bool locator_alive() {
    return g_locator_process && WaitForSingleObject(g_locator_process.get(), 0) == WAIT_TIMEOUT;
}

// 按本实例的 PID 文件找自己的引擎(多开时不会误杀别的实例)
static DWORD find_engine_pid() {
    FILE* f = nullptr;
    if (fopen_s(&f, pid_path().c_str(), "r") != 0 || !f) return 0;
    unsigned long pid = 0;
    fscanf_s(f, "%lu", &pid);
    fclose(f);
    if (!pid) return 0;
    if (g_pair_pid) {
        return g_engine_process && GetProcessId(g_engine_process.get()) == pid &&
               WaitForSingleObject(g_engine_process.get(), 0) == WAIT_TIMEOUT ? pid : 0;
    }
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
    if (!h) return 0;
    DWORD r = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return (r == WAIT_OBJECT_0) ? 0 : (DWORD)pid;
}

// Keep the halt latched even if the Locator later reports a good read.
struct LocatorRunStatus {
    bool current = false;
    bool algo_halted = false;
    const char* status = kLocatorUnknown;

    void append(std::string_view log, DWORD pid);
    const char* text() const {
        return current && algo_halted ? "Algorithm halted. New entries blocked. Check the log." : status;
    }
};

void LocatorRunStatus::append(std::string_view log, DWORD pid) {
    const std::string start = "engine start pid=" + std::to_string(pid) + " ";
    for (size_t end = log.find('\n'); end != std::string_view::npos; end = log.find('\n')) {
        std::string_view line = log.substr(0, end);
        log.remove_prefix(end + 1);
        if (line.size() < 13 || line[2] != ':' || line[5] != ':' ||
            line[8] != '.' || line[12] != ' ') continue;
        line.remove_prefix(13);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.find("engine start pid=") == 0) {
            current = line.find(start) == 0;
            algo_halted = false;
            status = current ? "Locator: waiting for a verified copy." : kLocatorUnknown;
        } else if (current && line == "stop signal received, exiting") {
            current = false;
            algo_halted = false;
            status = kLocatorUnknown;
        } else if (current && line.find("ERROR entry-api-v1: new entries halted") == 0) {
            algo_halted = true;
        } else if (current && line.find("wl-mem: source ready ") == 0) {
            status = "Locator: list read verified (memory). Not an order confirmation.";
        } else if (current && line.find("wl-mem: source unavailable;") == 0) {
            if (line.find("not the verified Axiom 0.54") != std::string_view::npos)
                status = "Locator build not supported for direct reading; orders blocked.";
            else if (line.find("cannot open the Locator process") != std::string_view::npos)
                status = "Cannot read the Locator (run as administrator); orders blocked.";
            else
                status = "Locator list read failed; orders blocked. See engine log.";
        } else if (current && line.find("wl-clip: source ready ") == 0) {
            status = "Locator: last copy verified. Not an order confirmation.";
        } else if (current && line.find("wl-clip: source unavailable;") == 0) {
            constexpr std::string_view key = " reason=";
            const auto pos = line.find(key);
            const auto reason = pos == std::string_view::npos ? std::string_view{} : line.substr(pos + key.size());
            if (reason == "copy did not change clipboard sequence")
                status = "Locator did not update the clipboard; orders blocked.";
            else if (reason == "clipboard owner is not the selected Locator process")
                status = "Clipboard came from another process; orders blocked.";
            else if (reason.find("clipboard has an unsupported format") == 0)
                status = "Unsupported clipboard format; orders blocked.";
            else
                status = "Locator copy failed; orders blocked. See engine log.";
        } else if (current && (line.find("ERROR wl-clip:") == 0 || line.find("ERROR wl-mem:") == 0)) {
            status = "Locator reader failed to start; orders blocked.";
        }
    }
}

static const char* locator_status_from_log(std::string_view log, DWORD pid) {
    if (!pid) return kLocatorUnknown;
    LocatorRunStatus run;
    run.append(log, pid);
    return run.text();
}

// Read only new complete lines, not a tail which may lose the start or halt.
struct LocatorLogCursor {
    DWORD pid = 0;
    BY_HANDLE_FILE_INFORMATION file{};
    LONGLONG offset = 0;
    bool skip_fragment = false;
    LocatorRunStatus run;
};
static LocatorLogCursor g_log_cursor;

static strategy_pair::Handle open_locator_log(BY_HANDLE_FILE_INFORMATION& info) {
    const std::string path = exe_dir() + "logs\\order_engine_" + g_engine_id + ".log";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    strategy_pair::Handle file(h);
    if (!GetFileInformationByHandle(h, &info)) return {};
    return file;
}

static LONGLONG locator_log_size(const BY_HANDLE_FILE_INFORMATION& info) {
    return (static_cast<LONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

// The log is append-only across starts. A reused PID must not revive an old run.
static void begin_locator_log() {
    g_log_cursor = {};
    if (open_locator_log(g_log_cursor.file))
        g_log_cursor.offset = locator_log_size(g_log_cursor.file);
}

static const char* read_locator_status(DWORD pid) {
    if (!pid) return kLocatorUnknown;
    auto& c = g_log_cursor;
    if (c.pid && c.pid != pid) c = {};
    BY_HANDLE_FILE_INFORMATION info{};
    auto file = open_locator_log(info);
    if (!file) return c.run.algo_halted ? c.run.text() : kLocatorUnknown;
    const LONGLONG size = locator_log_size(info);
    if (size < c.offset || info.dwVolumeSerialNumber != c.file.dwVolumeSerialNumber ||
        info.nFileIndexHigh != c.file.nFileIndexHigh || info.nFileIndexLow != c.file.nFileIndexLow)
        c = {};
    c.pid = pid;
    c.file = info;
    char block[32768];
    while (c.offset < size) {
        LARGE_INTEGER pos{};
        pos.QuadPart = c.offset;
        const DWORD want = static_cast<DWORD>((std::min<LONGLONG>)(sizeof(block), size - c.offset));
        DWORD got = 0;
        if (!SetFilePointerEx(file.get(), pos, nullptr, FILE_BEGIN) ||
            !ReadFile(file.get(), block, want, &got, nullptr) || !got)
            return c.run.algo_halted ? c.run.text() : kLocatorUnknown;
        std::string_view text(block, got);
        const auto end = text.rfind('\n');
        if (end == text.npos) {
            if (got < sizeof(block)) break;  // retry the unfinished line next tick
            c.skip_fragment = true;  // malformed, longer than any engine line
            c.offset += got;
            continue;
        }
        c.offset += end + 1;
        text = text.substr(0, end + 1);
        if (c.skip_fragment) {
            text.remove_prefix(text.find('\n') + 1);
            c.skip_fragment = false;
        }
        c.run.append(text, pid);
    }
    return c.run.text();
}

static void update_locator_status(HWND hwnd, bool running) {
    const DWORD pid = running ? find_engine_pid() : 0;
    const auto state = !running ? EngineStatus::idle :
                       pid ? EngineStatus::running : EngineStatus::unknown;
    if (state != g_engine_status) {
        g_engine_status = state;
        SetWindowTextA(hwnd, settings_title().c_str());
        const RECT dot{24, 524, 48, 548};
        InvalidateRect(hwnd, &dot, FALSE);
    }
    const char* status = running ? read_locator_status(pid) : kLocatorIdle;
    if (std::strcmp(status, g_locator_status) == 0) return;
    g_locator_status = status;
    const RECT subtitle{20, 40, 482, 68};
    InvalidateRect(hwnd, &subtitle, FALSE);
}

// ---------------- settings ----------------
static void save_settings() {
    if (!g_use_algo) {
        ini_set("shares", edit_text(g_shares));
        ini_set("route_index", std::to_string(g_route_index));
    }
    ini_set("cushion_pct", edit_text(g_cushion_pct_edit));
    ini_set("cushion_abs", edit_text(g_cushion_abs_edit));
    ini_set("cushion_pct_on", g_ck_cushion_pct ? "1" : "0");
    ini_set("cushion_abs_on", g_ck_cushion_abs ? "1" : "0");


    ini_set("flatten_on", g_ck_flatten ? "1" : "0");
    ini_set("open_start", edit_text(g_open_start_edit));
    ini_set("open_end", edit_text(g_open_end_edit));
    ini_set("close_start", edit_text(g_close_start_edit));
    ini_set("close_end", edit_text(g_close_end_edit));
    ini_set("close_preset", g_ck_close ? "1" : "0");
    ini_set("open_preset", g_ck_open ? "1" : "0");
}

static void load_settings() {
    set_edit(g_shares, ini_get("shares", "100"));

    g_route_index = atoi(ini_get("route_index", "0").c_str());
    int route_count = (int)(sizeof(ROUTE_LABELS) / sizeof(ROUTE_LABELS[0]));
    if (g_route_index < 0 || g_route_index >= route_count) g_route_index = 0;
    std::string legacy_mode = ini_get("cushion_mode", "pct");
    std::string legacy_val = ini_get("cushion_value", "0");
    set_edit(g_cushion_pct_edit, ini_get("cushion_pct", legacy_mode == "pct" ? legacy_val.c_str() : "0"));
    set_edit(g_cushion_abs_edit, ini_get("cushion_abs", legacy_mode == "abs" ? legacy_val.c_str() : "0"));
    g_ck_cushion_pct = ini_get("cushion_pct_on", "0") == "1";
    g_ck_cushion_abs = ini_get("cushion_abs_on", "0") == "1";
    EnableWindow(g_cushion_pct_edit, g_ck_cushion_pct);
    EnableWindow(g_cushion_abs_edit, g_ck_cushion_abs);
    InvalidateRect(g_chk_pct, nullptr, TRUE);
    InvalidateRect(g_chk_abs, nullptr, TRUE);
    g_ck_flatten = ini_get("flatten_on", "0") == "1";
    InvalidateRect(g_flatten_chk, nullptr, TRUE);

    g_ck_open = ini_get("open_preset", "0") == "1";
    g_ck_close = ini_get("close_preset", "0") == "1";
    InvalidateRect(g_open_preset, nullptr, TRUE);
    InvalidateRect(g_close_preset, nullptr, TRUE);
    set_edit(g_open_start_edit, ini_get("open_start", "09:25:00"));
    set_edit(g_open_end_edit, ini_get("open_end", "09:30:00"));
    set_edit(g_close_start_edit, ini_get("close_start", "15:50:00"));
    set_edit(g_close_end_edit, ini_get("close_end", "16:00:00"));
}

static void et_to_local(int eh, int em, int* oh, int* om);
// 生成一个预设的本地时间窗字符串 "HH:MM:SS-HH:MM:SS" (美东 -> 本地, 含冬夏令时)
static std::string preset_win_str(int eh1, int em1, int eh2, int em2) {
    int a1 = 0, a2 = 0, b1 = 0, b2 = 0;
    et_to_local(eh1, em1, &a1, &a2);
    et_to_local(eh2, em2, &b1, &b2);
    char buf[32];
    sprintf_s(buf, "%02d:%02d:00-%02d:%02d:00", a1, a2, b1, b2);
    return std::string(buf);
}

// ET 时间输入解析(用户可在界面直接改); 非法/越界退回默认
static void parse_et_hms(const std::string& s, int defh, int defm, int* h, int* m) {
    int a = -1, b = -1;
    if (sscanf_s(s.c_str(), "%d:%d", &a, &b) >= 2 && a >= 0 && a < 24 && b >= 0 && b < 60) {
        *h = a;
        *m = b;
        return;
    }
    *h = defh;
    *m = defm;
}

static int et_hm(const std::string& s, int which, int defh, int defm) {
    int h = defh, m = defm;
    parse_et_hms(s, defh, defm, &h, &m);
    return which == 0 ? h : m;
}

// 所有勾选的预设合成的窗口串(分号分隔, 引擎支持多窗口), 时间取自界面(ET)
static std::string active_preset_windows() {
    std::string w;
    if (g_ck_open) {
        std::string s = edit_text(g_open_start_edit), e = edit_text(g_open_end_edit);
        w += preset_win_str(et_hm(s, 0, 9, 25), et_hm(s, 1, 9, 25),
                            et_hm(e, 0, 9, 30), et_hm(e, 1, 9, 30));
    }
    if (g_ck_close) {
        std::string s = edit_text(g_close_start_edit), e = edit_text(g_close_end_edit);
        if (!w.empty()) w += ";";
        w += preset_win_str(et_hm(s, 0, 15, 50), et_hm(s, 1, 15, 50),
                            et_hm(e, 0, 16, 0), et_hm(e, 1, 16, 0));
    }
    return w;
}

// 竞价结束时刻的本地时间串(用于自动平仓), 结束时间取自界面(ET)
static std::string flatten_times_str() {
    std::string w;
    bool both = (!g_ck_open && !g_ck_close);
    auto end_of = [](const std::string& s, int defh, int defm) -> std::string {
        int eh = defh, em = defm;
        parse_et_hms(s, defh, defm, &eh, &em);
        int oh = 0, om = 0;
        et_to_local(eh, em, &oh, &om);
        char b[16];
        sprintf_s(b, "%02d:%02d:00", oh, om);
        return std::string(b);
    };
    if (both || g_ck_open) w = end_of(edit_text(g_open_end_edit), 9, 30);
    if (both || g_ck_close) {
        if (!w.empty()) w += ';';
        w += end_of(edit_text(g_close_end_edit), 16, 0);
    }
    return w;
}

// ---------------- pair window (original tool) ----------------
static HWND locate_main_window() {
    if (!locator_alive()) return nullptr;
    struct Ctx {
        HWND best;
        DWORD pid;
    };
    Ctx ctx{nullptr, g_pair_pid};
    const BOOL complete = EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto* c = (Ctx*)lp;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != c->pid || !IsWindowVisible(h)) return TRUE;
            wchar_t cls[64] = {0};
            GetClassNameW(h, cls, 64);
            if (wcsncmp(cls, L"Qt", 2) == 0) {
                wchar_t title[256] = {0};
                GetWindowTextW(h, title, 256);
                if (std::wcsstr(title, L"Imbalance Locator")) {
                    if (c->best) return FALSE;
                    c->best = h;
                }
            }
            return TRUE;
        },
        (LPARAM)&ctx);
    return complete ? ctx.best : nullptr;
}

static HWND find_pair_window() {
    DWORD pid = 0;
    if (!g_pair_window || !locator_alive() ||
        !GetWindowThreadProcessId(g_pair_window, &pid) || pid != g_pair_pid) return nullptr;
    return g_pair_window;
}

static RECT work_area_for(HWND window) {
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    return monitor.rcWork;
}

// Place this window next to the original (right side; left if no room; top aligned)
static void snap_next_to_pair(HWND hwnd) {
    HWND pair = find_pair_window();
    if (!pair) return;
    if (IsIconic(pair)) return;
    RECT pr, sr;
    if (FAILED(DwmGetWindowAttribute(pair, DWMWA_EXTENDED_FRAME_BOUNDS, &pr, sizeof(pr)))) {
        if (!GetWindowRect(pair, &pr)) return;
    }
    if (!GetWindowRect(hwnd, &sr)) return;
    int sw = sr.right - sr.left;
    int sh = sr.bottom - sr.top;
    const RECT wa = work_area_for(pair);
    int x = pr.right;
    int y = pr.top;
    if (x + sw > wa.right) x = pr.left - sw - 8;
    if (x < wa.left) x = wa.left + 4;
    if (y + sh > wa.bottom) y = wa.bottom - sh;
    if (y < wa.top) y = wa.top;
    if (abs(sr.left - x) <= 4 && abs(sr.top - y) <= 4) return;
    SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Move the original next to this window (drag this window -> original follows)
static void move_pair_next_to(HWND hwnd) {
    HWND pair = find_pair_window();
    if (!pair) return;
    if (IsIconic(pair)) return;
    RECT sr, pr;
    if (!GetWindowRect(hwnd, &sr)) return;
    if (FAILED(DwmGetWindowAttribute(pair, DWMWA_EXTENDED_FRAME_BOUNDS, &pr, sizeof(pr)))) {
        if (!GetWindowRect(pair, &pr)) return;
    }
    int pw = pr.right - pr.left;
    int ph = pr.bottom - pr.top;
    const RECT wa = work_area_for(hwnd);
    int x = g_orig_was_right ? sr.right : (sr.left - pw);
    int y = sr.top;
    if (x + pw > wa.right) x = sr.left - pw;
    if (x < wa.left) x = sr.right;
    if (y + ph > wa.bottom) y = wa.bottom - ph;
    if (y < wa.top) y = wa.top;
    if (abs(pr.left - x) <= 4 && abs(pr.top - y) <= 4) return;   // 已就位, 避免抖动
    SetWindowPos(pair, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Linked close: stop engine then close ourselves
static void close_settings_window(HWND hwnd) {
    PostMessageA(hwnd, WM_CLOSE, 0, 0);
}

// Original process exited -> close ourselves too
static void check_pair_alive(HWND hwnd) {
    if (g_pair_pid && !locator_alive()) close_settings_window(hwnd);
}

// ---------------- engine start / stop ----------------
static void start_engine(HWND hwnd) {
    if (engine_running() || (g_engine_process &&
        WaitForSingleObject(g_engine_process.get(), 0) != WAIT_OBJECT_0)) {
        SetWindowTextA(g_status, "Auto order is already running. Stop it first.");
        return;
    }
    if (!g_ck_open && !g_ck_close) {
        SetWindowTextA(g_status, "Select Opening auction or Closing auction before starting.");
        return;
    }
    if (!find_pair_window() || !g_instance || g_pair_created.empty()) {
        SetWindowTextA(g_status, "No verified pair. Open a new strategy from the control panel.");
        return;
    }
    int shares = 0;
    if (g_use_algo) {
        if (!entry::installed.configured() || !g_pair_pid) {
            SetWindowTextA(g_status, "Algorithm unavailable or Locator not paired.");
            return;
        }
        if (g_algorithm_route != kLocatorLimitDay) {
            SetWindowTextA(g_status, "Select EDGA ROUT Limit DAY for algorithm entry.");
            return;
        }
    } else if (!positive_shares(edit_text(g_shares), shares)) {
        SetWindowTextA(g_status, "Shares must be a positive whole number.");
        return;
    }
    const int ri = selected_route_index();
    if (ri < 0 || ri >= (int)_countof(ROUTE_LABELS)) {
        SetWindowTextA(g_status, "Choose an order type before starting.");
        return;
    }
    if (g_ck_cushion_pct && !nonnegative_number(edit_text(g_cushion_pct_edit))) {
        SetWindowTextA(g_status, "Invalid percent cushion value.");
        return;
    }
    if (g_ck_cushion_abs && !nonnegative_number(edit_text(g_cushion_abs_edit))) {
        SetWindowTextA(g_status, "Invalid fixed cushion value.");
        return;
    }
    int start = 0, end = 0;
    if ((g_ck_open && (!valid_et_time(edit_text(g_open_start_edit), start) ||
                       !valid_et_time(edit_text(g_open_end_edit), end) || start >= end)) ||
        (g_ck_close && (!valid_et_time(edit_text(g_close_start_edit), start) ||
                        !valid_et_time(edit_text(g_close_end_edit), end) || start >= end))) {
        SetWindowTextA(g_status, "Invalid ET time. Use HH:MM or HH:MM:00; start must precede end.");
        return;
    }
    std::string host = ini_get("gateway_host", "127.0.0.1");
    std::string port = ini_get("gateway_port", "8080");
    int port_number = 0;
    IN_ADDR address{};
    if (InetPtonA(AF_INET, host.c_str(), &address) != 1 ||
        !positive_shares(port, port_number) || port_number > 65535) {
        SetWindowTextA(g_status, "Use a numeric IPv4 gateway address and a port from 1 to 65535.");
        return;
    }
    if (address.S_un.S_addr == htonl(INADDR_LOOPBACK)) {
        const bool default_port = port_number == gateway_listener::ppro_port;
        const auto listener = gateway_listener::check_loopback(static_cast<unsigned short>(port_number),
                                                               default_port);
        using gateway_listener::State;
        if (listener != State::listening) {
            const char* message = "Could not verify the local gateway listener. Try again.";
            if (listener == State::absent) {
                message = default_port ? "PProAPI not listening. Check -pproapi_port=8080 and API Access."
                                       : "The configured local gateway port is not listening.";
            } else if (listener == State::other_owner) {
                message = "Port 8080 is in use by another process. PProAPI was not detected.";
            }
            SetWindowTextA(g_status, message);
            return;
        }
    }
    save_settings();
    std::string gw = host + ":" + port;
    std::string args = "--headless --engine-id " + g_engine_id;
    // The launch-time process identity must still match in the engine.
    args += " --wl-clipboard";
    args += " --follow-pid " + std::to_string(g_pair_pid) + " --follow-created " + g_pair_created;
    args += " --follow-instance " + std::to_string(g_instance);
    args += " --gateway " + gw;
    args += " --shares " + (g_use_algo ? entry::launch_token(entry::installed) : std::to_string(shares));
    // 价格缓冲: 勾选的条目才启用; 两个都勾 -> 两个条件同时满足(取更严)
    if (g_ck_cushion_pct) {
        args += " --cushion-pct ";
        args += edit_text(g_cushion_pct_edit).empty() ? "0" : edit_text(g_cushion_pct_edit);
    }
    if (g_ck_cushion_abs) {
        args += " --cushion-abs ";
        args += edit_text(g_cushion_abs_edit).empty() ? "0" : edit_text(g_cushion_abs_edit);
    }
    // 集合竞价结束后自动平仓(到点立即市价平掉, 无参数)
    if (g_ck_flatten) {
        args += " --flatten";
        std::string ft = flatten_times_str();
        if (!ft.empty()) args += " --flatten-times \"" + ft + "\"";
    }
    // 方向不再由下拉决定: 买/卖各一条真实路由, 引擎按数据方向自动选择
    args += " --route \"" + std::string(ROUTE_NAMES_BUY[ri]) + "\"";
    args += " --short-route \"" + std::string(ROUTE_NAMES_SELL[ri]) + "\"";
    // 時間窗: 只由勾選的競價預設生成(時間可在界面直接改, ET->本地)
    std::string preset_windows = active_preset_windows();
    if (!preset_windows.empty()) args += " --window \"" + preset_windows + "\"";
    args += " --track";

    std::string directory = exe_dir();
    std::string exe = directory + "imbalance_order.exe";
    // Elevated launch: same level as the original tool so the engine can read its window
    SHELLEXECUTEINFOA sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = "runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.lpDirectory = directory.c_str();
    sei.nShow = SW_HIDE;
    begin_locator_log();
    if (ShellExecuteExA(&sei) && (INT_PTR)sei.hInstApp > 32) {
        g_engine_process.reset(sei.hProcess);
        Sleep(1500);
        g_engine_pid = find_engine_pid();
        DWORD launched_pid = sei.hProcess ? GetProcessId(sei.hProcess) : 0;
        bool confirmed = sei.hProcess && WaitForSingleObject(sei.hProcess, 0) == WAIT_TIMEOUT &&
                         g_engine_pid != 0 && g_engine_pid == launched_pid && engine_running();
        g_engine_flatten_known = confirmed;
        g_engine_flatten = g_ck_flatten;
        if (!confirmed) {
            g_engine_pid = 0;
            SetWindowTextA(g_status, "Engine start not confirmed. Check the engine log.");
            return;
        }
        char st[256];
        sprintf_s(st, "Engine PID %lu started. See Locator status above.", g_engine_pid);
        SetWindowTextA(g_status, st);
        update_locator_status(hwnd, true);
    } else {
        char st[256];
        sprintf_s(st, "Failed to start engine (error %lu).", GetLastError());
        SetWindowTextA(g_status, st);
    }
}

static bool stop_engine() {
    // 只停本实例的引擎; 先发 stop 文件让引擎优雅退出(落盘去重记录), 5 秒不退出才强杀
    const bool running = engine_running();
    if (!running && g_engine_process && WaitForSingleObject(g_engine_process.get(), 0) != WAIT_OBJECT_0) {
        SetWindowTextA(g_status, "Engine identity pending. Stop not confirmed; check again.");
        return false;
    }
    if (running) {
        DWORD pid = find_engine_pid();
        if (!pid) {
            SetWindowTextA(g_status, "Cannot identify engine; stop was not requested.");
            return false;
        }
        HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION,
                               FALSE, pid);
        char path[MAX_PATH] = {};
        DWORD length = MAX_PATH;
        FILETIME created{}, exited{}, kernel{}, user{};
        WIN32_FILE_ATTRIBUTE_DATA attrs{};
        if (!h || !QueryFullProcessImageNameA(h, 0, path, &length) ||
            _stricmp(path, (exe_dir() + "imbalance_order.exe").c_str()) != 0 ||
            !GetProcessTimes(h, &created, &exited, &kernel, &user) ||
            !GetFileAttributesExA(pid_path().c_str(), GetFileExInfoStandard, &attrs) ||
            CompareFileTime(&attrs.ftLastWriteTime, &created) < 0 ||
            (g_pair_pid && (strategy_pair::creation_stamp(h) !=
                            strategy_pair::creation_stamp(g_engine_process.get()) ||
                            find_engine_pid() != pid))) {
            if (h) CloseHandle(h);
            SetWindowTextA(g_status, "Cannot verify engine identity; stop was not requested.");
            return false;
        }
        FILE* f = nullptr;
        if (fopen_s(&f, stop_path().c_str(), "w") != 0 || !f || fclose(f) != 0) {
            CloseHandle(h);
            SetWindowTextA(g_status, "Cannot write stop signal; engine may still be running.");
            return false;
        }
        DWORD result = WaitForSingleObject(h, 5000);
        bool forced = false;
        if (result == WAIT_TIMEOUT && TerminateProcess(h, 1)) {
            forced = true;
            result = WaitForSingleObject(h, 1000);
        }
        CloseHandle(h);
        if (result != WAIT_OBJECT_0) {
            SetWindowTextA(g_status, "Engine did not stop; manual intervention required.");
            return false;
        }
        g_engine_process.reset();
        if (forced) {
            g_engine_pid = 0;
            g_engine_flatten_known = false;
            SetWindowTextA(g_status, "Engine forced to stop. Review orders and positions.");
            MessageBoxA(nullptr, "Engine was forced to stop. Review orders and positions manually.",
                        "Imbalance Auto Order", MB_OK | MB_ICONWARNING);
            return true;
        }
    }
    g_engine_pid = 0;
    g_engine_flatten_known = false;
    SetWindowTextA(g_status, "Auto order stopped.");
    return true;
}

// ---------------- icon ----------------
static HICON make_icon() {
    const int S = 32;
    HDC hdc = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(hdc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = S;
    bi.bmiHeader.biHeight = -S;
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
            DWORD c = (d <= S / 2.0) ? 0xFFD96F1E : 0x00000000;
            if (d <= S / 2.0) {
                int bars[4][2] = {{9, 17}, {13, 13}, {17, 10}, {21, 15}};
                for (auto& b : bars)
                    if (x >= b[0] && x <= b[0] + 3 && y >= b[1] && y <= 25)
                        c = 0xFFFFFFFF;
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

// ---------------- layout helpers ----------------
struct Layout {
    int x = 12;
    int y = 8;
    HWND parent;
    Layout(HWND p) : parent(p) {}

    void group(const char* title, int height) {
        HWND g = CreateWindowExA(0, "BUTTON", title, WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                                 x, y, 452, height, parent, nullptr, g_hinst, nullptr);
        SendMessageA(g, WM_SETFONT, (WPARAM)(g_font_bold ? g_font_bold : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        y += 16;
    }
    void label(const char* text) {
        HWND l = CreateWindowExA(0, "STATIC", text, WS_CHILD | WS_VISIBLE, x + 10, y + 4, 130, 18,
                                 parent, nullptr, g_hinst, nullptr);
        SendMessageA(l, WM_SETFONT, (WPARAM)(g_font ? g_font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    }
    HWND edit(const char* def, int width) {
        HWND e = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", def,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 x + 150, y, width, 22, parent, nullptr, g_hinst, nullptr);
        SendMessageA(e, WM_SETFONT, (WPARAM)(g_font ? g_font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        y += 30;
        return e;
    }
    HWND combo(int width) {
        HWND c = CreateWindowExA(WS_EX_CLIENTEDGE, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                                 CBS_DROPDOWNLIST | WS_VSCROLL,
                                 x + 150, y, width, 300, parent, nullptr, g_hinst, nullptr);
        SendMessageA(c, WM_SETFONT, (WPARAM)(g_font ? g_font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        y += 30;
        return c;
    }
    HWND checkbox(const char* text, int width) {
        HWND c = CreateWindowExA(0, "BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                 x + 10, y, width, 18, parent, nullptr, g_hinst, nullptr);
        SendMessageA(c, WM_SETFONT, (WPARAM)(g_font ? g_font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        y += 26;
        return c;
    }
    void end_group() { y += 8; }
};

// ---------------- ET (US Eastern) <-> local time helpers ----------------
#include <ctime>
static int dow_of_day(int y, int m, int d) {
    struct tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_hour = 12;
    mktime(&t);
    return t.tm_wday;
}
// 今日(本地日期)美東是否處於夏令時: 3月第二個周日 02:00 ~ 11月第一個周日 02:00
static bool et_in_dst(const SYSTEMTIME& st) {
    int y = st.wYear;
    int mar1 = dow_of_day(y, 3, 1);
    int dst_start = 1 + ((7 - mar1) % 7) + 7;
    int nov1 = dow_of_day(y, 11, 1);
    int dst_end = 1 + ((7 - nov1) % 7);
    int key = st.wMonth * 100 + st.wDay;
    return key >= 300 + dst_start && key < 1100 + dst_end;
}
// 給定美東時:分, 換算成本地時間:分(自動處理本地與美東的時區/夏令時差異)
static void et_to_local(int eh, int em, int* oh, int* om) {
    TIME_ZONE_INFORMATION tzi{};
    DWORD r = GetTimeZoneInformation(&tzi);
    int bias = (int)tzi.Bias +
               (int)((r == TIME_ZONE_ID_DAYLIGHT) ? tzi.DaylightBias : tzi.StandardBias);
    int local_off = -bias;   // 本地相對 UTC 的分鐘數(東正)
    SYSTEMTIME st{};
    GetLocalTime(&st);
    int et_off = et_in_dst(st) ? -240 : -300;   // EDT=-4h, EST=-5h
    int total = eh * 60 + em + (local_off - et_off);
    total = ((total % 1440) + 1440) % 1440;
    *oh = total / 60;
    *om = total % 60;
}

// ---------------- modern painting helpers (GDI+) ----------------
static void gdip_round_rect(Gdiplus::Graphics& g, const RECT& rc, int radius, bool fill,
                            COLORREF color, int stroke_w = 1) {
    using namespace Gdiplus;
    GraphicsPath path;
    REAL r = (REAL)radius, l = (REAL)rc.left + 0.5f, t = (REAL)rc.top + 0.5f;
    REAL rr = (REAL)rc.right - 0.5f, b = (REAL)rc.bottom - 0.5f;
    path.AddArc(l, t, r, r, 180, 90);
    path.AddArc(rr - r, t, r, r, 270, 90);
    path.AddArc(rr - r, b - r, r, r, 0, 90);
    path.AddArc(l, b - r, r, r, 90, 90);
    path.CloseFigure();
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    Color c(255, GetRValue(color), GetGValue(color), GetBValue(color));
    if (fill) {
        SolidBrush br(c);
        g.FillPath(&br, &path);
    }
    if (stroke_w > 0) {
        Pen pen(c, (REAL)stroke_w);
        g.DrawPath(&pen, &path);
    }
}

static void draw_card(HDC dc, RECT rc) {
    using namespace Gdiplus;
    Graphics g(dc);
    // soft shadow
    RECT sh = rc;
    OffsetRect(&sh, 0, 1);
    gdip_round_rect(g, sh, 10, true, RGB(0xEA, 0xED, 0xF3), 0);
    gdip_round_rect(g, rc, 10, true, CLR_CARD, 0);
    gdip_round_rect(g, rc, 10, false, CLR_BORDER, 1);
}

static void draw_dot(HDC dc, int cx, int cy, int r, COLORREF color) {
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    SolidBrush br(Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
    g.FillEllipse(&br, cx - r, cy - r, r * 2, r * 2);
}

static void draw_label(HDC dc, const char* text, int x, int y, int w, HFONT font,
                       COLORREF color, UINT fmt = DT_LEFT) {
    RECT rc{x, y, x + w, y + 18};
    HGDIOBJ old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextA(dc, text, -1, &rc, fmt | DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, old);
}

static void draw_chevron(HDC dc, int cx, int cy) {
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    Pen pen(Color(255, 0x6B, 0x72, 0x80), 1.6f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, (REAL)cx - 4.0f, (REAL)cy - 2.0f, (REAL)cx, (REAL)cy + 2.2f);
    g.DrawLine(&pen, (REAL)cx, (REAL)cy + 2.2f, (REAL)cx + 4.0f, (REAL)cy - 2.0f);
}

// 现代输入框容器: 白色圆角 + 细边框, 聚焦时蓝色描边
static void draw_field(HDC dc, RECT rc, bool focused, bool disabled = false) {
    using namespace Gdiplus;
    Graphics g(dc);
    // 白色圆角填充(抗锯齿)
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    if (focused) {   // soft focus halo
        RECT halo = rc;
        InflateRect(&halo, 3, 3);
        gdip_round_rect(g, halo, 12, true, RGB(0xDB, 0xEA, 0xFE), 0);
    }
    gdip_round_rect(g, rc, 8, true, disabled ? CLR_SOFT : CLR_CARD, 0);
    // 边框用经典 GDI RoundRect: 四边+圆角连成一整圈, 不会出现断线/顶边发虚
    COLORREF bc = focused ? CLR_ACCENT : disabled ? CLR_BORDER : CLR_FIELD;
    HPEN pen = CreatePen(PS_SOLID, focused ? 2 : 1, bc);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, 16, 16);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(pen);
}

// Card titles: small bold caps with a little letter spacing.
static void draw_caps(HDC dc, const char* text, int x, int y, int w, COLORREF color) {
    const int old_extra = SetTextCharacterExtra(dc, 1);
    draw_label(dc, text, x, y, w, g_font_caps ? g_font_caps : g_font_small, color);
    SetTextCharacterExtra(dc, old_extra);
}

// Rounded blue tile with four uneven white bars (same mark as the Next window).
static void draw_logo(HDC dc, int x, int y, int size) {
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    GraphicsPath path;
    const REAL l = (REAL)x, t = (REAL)y, r = (REAL)(x + size), b = (REAL)(y + size), d = 18.0f;
    path.AddArc(l, t, d, d, 180, 90);
    path.AddArc(r - d, t, d, d, 270, 90);
    path.AddArc(r - d, b - d, d, d, 0, 90);
    path.AddArc(l, b - d, d, d, 90, 90);
    path.CloseFigure();
    LinearGradientBrush fill(Point(x, y), Point(x + size, y + size), Color(255, 0x60, 0xA5, 0xFA),
                             Color(255, 0x1D, 0x4E, 0xD8));
    g.FillPath(&fill, &path);
    SolidBrush bar(Color(240, 255, 255, 255));
    const int heights[] = {9, 16, 7, 12};
    for (int i = 0; i < 4; i++) {
        const REAL bx = (REAL)(x + 8 + i * 5.5f), by = (REAL)(y + size - 8);
        g.FillRectangle(&bar, bx, by - heights[i], 3.5f, (REAL)heights[i]);
    }
}

static void draw_header(HDC dc, int width, int height, const char* title) {
    RECT hdr{0, 0, width, height};
    HBRUSH hb = CreateSolidBrush(CLR_HEADER);
    FillRect(dc, &hdr, hb);
    DeleteObject(hb);
    {
        using namespace Gdiplus;
        Graphics g(dc);
        LinearGradientBrush rule(Point(0, 0), Point(width, 0), Color(255, 0x25, 0x63, 0xEB),
                                 Color(255, 0x38, 0xBD, 0xF8));
        g.FillRectangle(&rule, 0, height - 2, width, 2);
    }
    draw_logo(dc, 18, 16, 36);
    draw_label(dc, title, 66, 12, 400, g_font_title, RGB(0xFF, 0xFF, 0xFF));
}

// Locator status tone for the header dot: green verified, red blocked, amber waiting.
static COLORREF locator_tone(const char* status) {
    if (strstr(status, "verified.") && strstr(status, "last copy")) return CLR_OK;
    if (strstr(status, "blocked") || strstr(status, "failed")) return RGB(0xEF, 0x44, 0x44);
    if (strstr(status, "waiting") || strstr(status, "unavailable")) return CLR_WARN;
    return RGB(0x94, 0xA3, 0xB8);
}

// ---------------- collapse / restore (sidebar dock) ----------------
static HWND g_strip = nullptr;   // 独立的收纳细条窗口(不再改造主窗, 无残影)

// Raise only the mate of the foreground window. Multiple always-on-top
// pairs would otherwise cover other strategies and the control panel.
static void z_sync(HWND hwnd, HWND pair) {
    if (!pair || IsIconic(pair)) return;
    HWND active = GetForegroundWindow();
    HWND mate = active == pair ? hwnd : active == hwnd ? pair : nullptr;
    if (mate && GetWindow(active, GW_HWNDNEXT) != mate &&
        !(GetWindowLongPtrA(active, GWL_EXSTYLE) & WS_EX_TOPMOST))
        SetWindowPos(mate, active, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// 细条贴到 Locator 右边缘: 严丝合缝(0 间隙), 高度一致; Locator 最小化时隐藏
static void position_strip(HWND hwnd) {
    if (!g_strip) return;
    HWND pair = find_pair_window();
    if (!pair || IsIconic(pair)) {
        if (IsWindowVisible(g_strip)) ShowWindow(g_strip, SW_HIDE);
        return;
    }
    z_sync(g_strip, pair);
    RECT pr;
    if (FAILED(DwmGetWindowAttribute(pair, DWMWA_EXTENDED_FRAME_BOUNDS, &pr, sizeof(pr))))
        GetWindowRect(pair, &pr);
    int h = pr.bottom - pr.top;
    if (h < 60) h = 60;
    RECT cur;
    GetWindowRect(g_strip, &cur);
    // 位置/尺寸没变就不动(避免每 60ms 重复 SetWindowPos 造成闪烁)
    if (IsWindowVisible(g_strip) && cur.left == pr.right && cur.top == pr.top &&
        cur.right - cur.left == COLLAPSED_W && cur.bottom - cur.top == h)
        return;
    SetWindowPos(g_strip, nullptr, pr.right, pr.top, COLLAPSED_W, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    if (!IsWindowVisible(g_strip)) ShowWindow(g_strip, SW_SHOWNOACTIVATE);
}

static void do_collapse(HWND hwnd) {
    if (g_collapsed) {
        // 展开: 隐藏细条, 恢复主窗口
        g_collapsed = false;
        if (g_strip) ShowWindow(g_strip, SW_HIDE);
        SetWindowPos(hwnd, nullptr, g_restore_rect.left, g_restore_rect.top,
                     g_restore_rect.right - g_restore_rect.left,
                     g_restore_rect.bottom - g_restore_rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        SetForegroundWindow(hwnd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return;
    }
    // 收纳: 隐藏主窗口, 显示细条
    GetWindowRect(hwnd, &g_restore_rect);
    g_collapsed = true;
    ShowWindow(hwnd, SW_HIDE);
    position_strip(hwnd);
}

// 细条窗口过程: 蓝色圆角 + 白色双箭头, 双击/单击展开, 双缓冲无闪烁
static LRESULT CALLBACK strip_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right > 0 ? cr.right : 1,
                                             cr.bottom > 0 ? cr.bottom : 1);
        HGDIOBJ ob = SelectObject(mem, bmp);
        FillRect(mem, &cr, g_bg);
        {
            Gdiplus::Graphics g(mem);
            gdip_round_rect(g, cr, 9, true, CLR_ACCENT, 0);
            gdip_round_rect(g, cr, 9, false, CLR_ACCENT2, 1);
            const auto number = std::to_string(g_instance);
            SelectObject(mem, g_font_small);
            SetTextColor(mem, CLR_CARD);
            SetBkMode(mem, TRANSPARENT);
            RECT badge{1, 6, cr.right - 1, 26};
            DrawTextA(mem, number.c_str(), -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            using namespace Gdiplus;
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            Pen pen(Color(255, 255, 255, 255), 1.8f);
            pen.SetStartCap(LineCapRound);
            pen.SetEndCap(LineCapRound);
            int cx = cr.right / 2, cy = cr.bottom / 2;
            g.DrawLine(&pen, (REAL)cx + 3, (REAL)cy - 10, (REAL)cx - 3, (REAL)cy - 5);
            g.DrawLine(&pen, (REAL)cx - 3, (REAL)cy - 5, (REAL)cx + 3, (REAL)cy);
            g.DrawLine(&pen, (REAL)cx + 3, (REAL)cy, (REAL)cx - 3, (REAL)cy + 5);
            g.DrawLine(&pen, (REAL)cx - 3, (REAL)cy + 5, (REAL)cx + 3, (REAL)cy + 10);
        }
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        HWND main = (HWND)GetPropA(h, "main");
        if (main) do_collapse(main);
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursor(nullptr, IDC_HAND));
        return TRUE;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------- main window ----------------
static LRESULT CALLBACK btn_hover_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC base = (WNDPROC)(LONG_PTR)GetPropA(h, "oldproc");
    if (m == WM_MOUSEMOVE) {
        if (!GetPropA(h, "hov")) {
            SetPropA(h, "hov", (HANDLE)1);
            InvalidateRect(h, nullptr, TRUE);
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
            TrackMouseEvent(&tme);
        }
    } else if (m == WM_MOUSELEAVE) {
        RemovePropA(h, "hov");
        InvalidateRect(h, nullptr, TRUE);
    }
    return CallWindowProcA(base ? base : DefWindowProcA, h, m, w, l);
}

static void enable_hover(HWND b) {
    WNDPROC old = (WNDPROC)SetWindowLongPtrA(b, GWLP_WNDPROC, (LONG_PTR)btn_hover_proc);
    SetPropA(b, "oldproc", (HANDLE)(LONG_PTR)old);
}

#include "entry_preview_window.h"

static void toggle_algorithm(HWND hwnd) {
    if (engine_running() || (g_engine_process &&
        WaitForSingleObject(g_engine_process.get(), 0) != WAIT_OBJECT_0)) {
        SetWindowTextA(g_status, "Stop the engine before changing entry mode.");
        return;
    }
    g_use_algo = !g_use_algo;
    const bool preview_only = g_use_algo && !entry::installed.configured();
    ShowWindow(g_shares, g_use_algo ? SW_HIDE : SW_SHOWNA);
    ShowWindow(g_shares_label, g_use_algo ? SW_HIDE : SW_SHOWNA);
    SetWindowTextA(g_start_btn, g_use_algo ? "Start Algorithm" : "Start Auto Order");
    EnableWindow(g_start_btn, !preview_only);
    SetWindowTextA(g_status, preview_only ? "Try Algorithm Preview to see symbols and share counts." :
                   !g_use_algo ? "Fixed shares for every eligible Locator symbol." :
                   g_algorithm_route != kLocatorLimitDay ? "Select EDGA ROUT Limit DAY for algorithm entry." :
                   "The algorithm selects symbols and sizes each order.");
    InvalidateRect(hwnd, nullptr, TRUE);
    InvalidateRect(g_algo_check, nullptr, TRUE);
    InvalidateRect(g_start_btn, nullptr, TRUE);
}

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        HFONT fn = g_font ? g_font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        auto mk_edit = [&](int x, int y, int w, const char* def) -> HWND {
            HWND e = CreateWindowExA(0, "EDIT", def, WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                     x, y + 4, w, 20, hwnd, nullptr, g_hinst, nullptr);
            SendMessageA(e, WM_SETFONT, (WPARAM)fn, TRUE);
            SendMessageA(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(9, 6));
            return e;
        };
        auto mk_label = [&](const char* text, int x, int y, int w) -> HWND {
            HWND l = CreateWindowExA(0, "STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                     x, y, w, 18, hwnd, nullptr, g_hinst, nullptr);
            SendMessageA(l, WM_SETFONT, (WPARAM)fn, TRUE);
            return l;
        };
        auto mk_check = [&](const char* text, int x, int y, int w, int id) -> HWND {
            HWND c = CreateWindowExA(0, "BUTTON", text,
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     x, y, w, 24, hwnd, (HMENU)(INT_PTR)id, g_hinst, nullptr);
            SendMessageA(c, WM_SETFONT, (WPARAM)fn, TRUE);
            enable_hover(c);
            return c;
        };

        // ---- ORDER card ----：输入框去边框，由父窗口画圆角描边
        g_use_algo = false;
        g_algorithm_route = -1;
        g_shares_label = mk_label("Shares per order", 32, 132, 160);
        g_shares = mk_edit(202, 129, 256, "100");
        g_algo_check = mk_check("Use algorithm", 335, 95, 135, 17);
        mk_label("Order type", 32, 170, 160);
        
        // 价格缓冲: 行首勾选框启用; 勾两个 = 两个条件同时满足(取更严缓冲)
        g_chk_pct = mk_check("", 32, 205, 24, 15);
        mk_label("Percent cushion", 62, 208, 140);
        g_cushion_pct_edit = mk_edit(202, 205, 68, "0");
        mk_label("%", 276, 208, 18);
        g_chk_abs = mk_check("", 32, 243, 24, 16);
        mk_label("Fixed cushion", 62, 246, 140);
        g_cushion_abs_edit = mk_edit(202, 243, 68, "0");
        mk_label("$", 276, 246, 18);

        HWND preview = CreateWindowExA(0, "BUTTON", "Algorithm Preview",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            312, 211, 148, 32, hwnd, (HMENU)(INT_PTR)kPreview, g_hinst, nullptr);
        if (!g_algo_check || !g_shares || !preview) return -1;
        SendMessageA(preview, WM_SETFONT, (WPARAM)(g_font_bold ? g_font_bold : fn), TRUE);
        enable_hover(preview);

        // ---- AUTO-ORDER TIME card: 竞价时间(ET)可在界面直接修改 ----
        g_open_preset = mk_check("Opening auction", 32, 352, 140, 6);
        mk_label("ET", 176, 355, 22);
        g_open_start_edit = mk_edit(202, 351, 72, "09:25:00");
        mk_label("-", 280, 355, 12);
        g_open_end_edit = mk_edit(298, 351, 72, "09:30:00");
        g_close_preset = mk_check("Closing auction", 32, 386, 140, 5);
        mk_label("ET", 176, 389, 22);
        g_close_start_edit = mk_edit(202, 385, 72, "15:50:00");
        mk_label("-", 280, 389, 12);
        g_close_end_edit = mk_edit(298, 385, 72, "16:00:00");

        // 集合竞价结束后自动平仓(到点立即全部市价平掉, 不设延迟/缓冲)
        g_flatten_chk = mk_check("Auto flatten at auction end (market)", 32, 420, 430, 8);
        
        // ---- buttons (owner-drawn) ----
        g_start_btn = CreateWindowExA(0, "BUTTON", "Start Auto Order",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                      16, 466, 170, 40, hwnd, (HMENU)2, g_hinst, nullptr);
        HWND btn_stop = CreateWindowExA(0, "BUTTON", "Stop",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                        198, 466, 110, 40, hwnd, (HMENU)3, g_hinst, nullptr);
        HWND btn_save = CreateWindowExA(0, "BUTTON", "Save Settings",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                        320, 466, 164, 40, hwnd, (HMENU)4, g_hinst, nullptr);
        {
            HFONT fb = g_font_bold ? g_font_bold : fn;
            SendMessageA(g_start_btn, WM_SETFONT, (WPARAM)fb, TRUE);
            SendMessageA(btn_stop, WM_SETFONT, (WPARAM)fn, TRUE);
            SendMessageA(btn_save, WM_SETFONT, (WPARAM)fn, TRUE);
            enable_hover(g_start_btn);
            enable_hover(btn_stop);
            enable_hover(btn_save);
        }

        // ---- status pill text (blends into painted pill) ----
        g_status = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_READONLY,
                                   48, 526, 420, 22, hwnd, nullptr, g_hinst, nullptr);
        SendMessageA(g_status, WM_SETFONT, (WPARAM)fn, TRUE);

        load_settings();
        if (engine_running()) {
            SetWindowTextA(g_status, "Engine running. See Locator status above.");
            update_locator_status(hwnd, true);
        }
        else
            SetWindowTextA(g_status, "Choose fixed shares or Use algorithm, then set type and time.");

        // 内进程序自检: 验证预设换算 + 多窗口字符串生成(等价用户真实点击路径)
        if (wcsstr(GetCommandLineW(), L"--selftest")) {
            g_ck_open = true;
            g_ck_close = true;
            std::string pw = active_preset_windows();
            FILE* fp = nullptr;
            fopen_s(&fp, "selftest.txt", "w");
            if (fp) {
                fprintf(fp, "open=%s-%s close=%s-%s\n",
                        edit_text(g_open_start_edit).c_str(), edit_text(g_open_end_edit).c_str(),
                        edit_text(g_close_start_edit).c_str(), edit_text(g_close_end_edit).c_str());
                fprintf(fp, "windows=%s\n", pw.c_str());
                fprintf(fp, "pct=%s(on=%d) abs=%s(on=%d)\n",
                        edit_text(g_cushion_pct_edit).c_str(), (int)g_ck_cushion_pct,
                        edit_text(g_cushion_abs_edit).c_str(), (int)g_ck_cushion_abs);

                fprintf(fp, "flatten_times=%s\n", flatten_times_str().c_str());
                fclose(fp);
            }
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }

        RECT rc{0, 0, 500, 572};
        AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
        SetWindowPos(hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER);
        if (g_pair_pid > 0) {
            snap_next_to_pair(hwnd);   // sit next to the paired original window
        } else {
            RECT wr;
            SystemParametersInfoA(SPI_GETWORKAREA, 0, &wr, 0);
            SetWindowPos(hwnd, nullptr, (wr.right - (rc.right - rc.left)) / 2,
                         (wr.bottom - (rc.bottom - rc.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        }

        SetTimer(hwnd, 1, 1000, nullptr);   // engine status + linked close check
        SetTimer(hwnd, 2, 60, nullptr);     // follow timer (smooth dragging)
        if (strstr(GetCommandLineA(), "--collapse-test"))
            SetTimer(hwnd, 9, 1500, nullptr);   // 自动化测试: 收纳->展开 循环
        if (strstr(GetCommandLineA(), "--stay-collapsed"))
            SetTimer(hwnd, 12, 1500, nullptr);  // 自动化测试: 保持收纳(截图用)
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc0 = BeginPaint(hwnd, &ps);
        // 双缓冲: 全部画到内存位图再一次 BitBlt (重叠窗口露出时也不闪)
        RECT cr0;
        GetClientRect(hwnd, &cr0);
        HDC dc = CreateCompatibleDC(dc0);
        HBITMAP bmp = CreateCompatibleBitmap(dc0, cr0.right > 0 ? cr0.right : 1,
                                             cr0.bottom > 0 ? cr0.bottom : 1);
        HGDIOBJ ob = SelectObject(dc, bmp);
        RECT client{0, 0, 500, 572};
        FillRect(dc, &client, g_bg);
        // header: navy band, logo, title, Locator status with a tone dot
        const std::string heading = g_pair_pid
            ? "Strategy " + g_engine_id + "   /   Locator PID " + std::to_string(g_pair_pid)
            : "Imbalance Auto Order";
        draw_header(dc, 500, 72, heading.c_str());
        draw_dot(dc, 70, 51, 3, locator_tone(g_locator_status));
        draw_label(dc, g_locator_status, 80, 42, 402,
                   g_font_small, RGB(0xCB, 0xD5, 0xE1));
        // cards
        RECT card1{16, 88, 484, 300};
        RECT card2{16, 316, 484, 456};
        RECT pill{16, 516, 484, 556};
        draw_card(dc, card1);
        draw_card(dc, card2);
        draw_card(dc, pill);
        draw_caps(dc, g_use_algo ? "ALGORITHM ENTRY" : "FIXED SHARES", 32, 98, 270, CLR_ACCENT2);
        draw_label(dc, "Sample data only", 312, 248, 148, g_font_small, CLR_MUTED, DT_CENTER);
        draw_caps(dc, "AUTO-ORDER TIME WINDOW (ET, editable)", 32, 326, 400, CLR_ACCENT2);
        // modern input fields (edits are borderless children on top)
        HWND focus = GetFocus();
        if (g_use_algo && entry::installed.configured()) {
            const auto limit = "Run limit: " + entry_preview::usd(entry::installed.run_budget_cents);
            draw_label(dc, std::string(entry::installed.id).c_str(), 32, 121, 425, g_font_bold, CLR_TEXT);
            draw_label(dc, limit.c_str(), 32, 141, 425, g_font, CLR_MUTED);
        } else if (g_use_algo) {
            Gdiplus::Graphics g(dc);
            gdip_round_rect(g, {32, 126, 460, 157}, 9, true, RGB(255, 247, 225), 0);
            draw_label(dc, "No live strategy installed", 44, 132, 248, g_font_bold, RGB(146, 64, 14));
            draw_caps(dc, "PREVIEW ONLY", 337, 132, 120, RGB(146, 64, 14));
        } else {
            draw_field(dc, g_rc_shares_field, focus == g_shares);
        }
        draw_field(dc, g_rc_cushion_field, focus == g_cushion_pct_edit,
                   !IsWindowEnabled(g_cushion_pct_edit));
        draw_field(dc, g_rc_cushion_abs_field, focus == g_cushion_abs_edit,
                   !IsWindowEnabled(g_cushion_abs_edit));



        draw_field(dc, g_rc_open_start_field, focus == g_open_start_edit);
        draw_field(dc, g_rc_open_end_field, focus == g_open_end_edit);
        draw_field(dc, g_rc_close_start_field, focus == g_close_start_edit);
        draw_field(dc, g_rc_close_end_field, focus == g_close_end_edit);
        const bool preview_only = g_use_algo && !entry::installed.configured();
        const int route = selected_route_index();
        draw_field(dc, g_rc_route_field, g_route_active, preview_only);
        draw_label(dc, preview_only ? "Not used in preview" :
                       route < 0 ? "Select Limit DAY..." : ROUTE_LABELS[route],
                   g_rc_route_field.left + 12,
                   g_rc_route_field.top + 6,
                   g_rc_route_field.right - g_rc_route_field.left - 46, g_font,
                   route < 0 ? CLR_MUTED : CLR_TEXT);
        if (!preview_only) draw_chevron(dc, g_rc_route_field.right - 19, g_rc_route_field.top + 15);
        // status dot
        draw_dot(dc, 36, 536, 4, g_engine_status == EngineStatus::running ? CLR_OK :
                 g_engine_status == EngineStatus::unknown ? CLR_WARN : RGB(0x94, 0xA3, 0xB8));
        BitBlt(dc0, 0, 0, cr0.right, cr0.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_DRAWITEM: {
        auto* dis = (DRAWITEMSTRUCT*)lp;
        if (dis->CtlType != ODT_BUTTON) break;
        int id = (int)dis->CtlID;
        HDC dc = dis->hDC;
        RECT rc = dis->rcItem;
        char text[128] = {0};
        GetWindowTextA(dis->hwndItem, text, 128);
        bool hover = GetPropA(dis->hwndItem, "hov") != nullptr;
        // ---- modern checkbox (ids 5/6/7) ----
        if ((id >= 5 && id <= 8) || id == 15 || id == 16 || id == 17) {
            FillRect(dc, &rc, g_white);
            bool checked = *chk_state(dis->hwndItem);
            int bh = 18;
            RECT box{rc.left, rc.top + (rc.bottom - rc.top - bh) / 2, rc.left + bh,
                     rc.top + (rc.bottom - rc.top - bh) / 2 + bh};
            Gdiplus::Graphics g(dc);
            COLORREF fill = checked ? (hover ? CLR_ACCENT2 : CLR_ACCENT)
                                    : (hover ? RGB(0xF3, 0xF4, 0xF6) : CLR_CARD);
            COLORREF border = checked ? fill : RGB(0xCB, 0xD5, 0xE1);
            gdip_round_rect(g, box, 5, true, fill, 0);
            gdip_round_rect(g, box, 5, false, border, 1);
            if (checked) {
                using namespace Gdiplus;
                Pen pen(Color(255, 255, 255, 255), 2.0f);
                pen.SetStartCap(LineCapRound);
                pen.SetEndCap(LineCapRound);
                REAL x0 = (REAL)box.left + 4.5f, y0 = (REAL)box.top + 9.5f;
                g.DrawLine(&pen, x0, y0, x0 + 3.2f, y0 + 3.2f);
                g.DrawLine(&pen, x0 + 3.2f, y0 + 3.2f, x0 + 8.5f, y0 - 4.5f);
            }
            RECT tr{box.right + 9, rc.top, rc.right, rc.bottom};
            HFONT f = (HFONT)SendMessageA(dis->hwndItem, WM_GETFONT, 0, 0);
            HGDIOBJ old = SelectObject(dc, f ? f : GetStockObject(DEFAULT_GUI_FONT));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, CLR_TEXT);
            DrawTextA(dc, text, -1, &tr, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
            SelectObject(dc, old);
            if (dis->itemState & ODS_FOCUS) DrawFocusRect(dc, &rc);
            return TRUE;
        }
        if ((id < 2 || id > 4) && id != kPreview) break;
        bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        // per-button palette
        COLORREF fill, border, textc;
        if (id == kPreview) {
            fill = pressed ? RGB(219, 234, 254) : hover ? RGB(239, 246, 255) : CLR_CARD;
            border = CLR_ACCENT;
            textc = CLR_ACCENT2;
        } else if (id == 2 && (dis->itemState & ODS_DISABLED)) {
            fill = border = CLR_BORDER;
            textc = CLR_MUTED;
        } else if (id == 2) {   // Start - accent filled
            fill = pressed ? RGB(0x1E, 0x40, 0xAF) : (hover ? CLR_ACCENT2 : CLR_ACCENT);
            border = fill;
            textc = RGB(0xFF, 0xFF, 0xFF);
        } else if (id == 3) {   // Stop - danger outline
            fill = pressed ? RGB(0xFE, 0xE2, 0xE2) : (hover ? RGB(0xFE, 0xF2, 0xF2) : CLR_CARD);
            border = RGB(0xFC, 0xA5, 0xA5);
            textc = CLR_DANGER;
        } else {   // Save - neutral outline
            fill = pressed ? RGB(0xEE, 0xF0, 0xF4) : (hover ? RGB(0xF7, 0xF8, 0xFA) : CLR_CARD);
            border = RGB(0xD1, 0xD5, 0xDB);
            textc = RGB(0x37, 0x41, 0x51);
        }
        FillRect(dc, &rc, id == kPreview ? g_white : g_bg);
        Gdiplus::Graphics g(dc);
        if (id == 2 && !pressed && !(dis->itemState & ODS_DISABLED)) {
            RECT sh = rc;
            OffsetRect(&sh, 0, 1);
            gdip_round_rect(g, sh, 9, true, RGB(0xBF, 0xC8, 0xD6), 0);
            rc.bottom -= 1;
        }
        gdip_round_rect(g, rc, 9, true, fill, 0);
        gdip_round_rect(g, rc, 9, false, border, 1);
        HFONT f = (HFONT)SendMessageA(dis->hwndItem, WM_GETFONT, 0, 0);
        HGDIOBJ old = SelectObject(dc, f ? f : GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, textc);
        DrawTextA(dc, text, -1, &rc, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        SelectObject(dc, old);
        if (dis->itemState & ODS_FOCUS) {
            RECT fr = rc;
            InflateRect(&fr, -3, -3);
            DrawFocusRect(dc, &fr);
        }
        return TRUE;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND ctl = (HWND)lp;
        if (ctl == g_status) {
            SetTextColor(dc, CLR_MUTED);
            SetBkColor(dc, CLR_CARD);
            return (LRESULT)g_white;
        }
        if (!IsWindowEnabled(ctl)) {   // disabled cushion edits
            SetTextColor(dc, CLR_MUTED);
            SetBkColor(dc, CLR_SOFT);
            return (LRESULT)g_soft;
        }
        // STATIC labels sit on white cards
        SetTextColor(dc, CLR_TEXT);
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)g_white;
    }
    case WM_CTLCOLORBTN: {
        // checkboxes on white cards
        SetTextColor((HDC)wp, CLR_TEXT);
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)g_white;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, CLR_TEXT);
        SetBkColor(dc, CLR_CARD);
        return (LRESULT)g_white;
    }
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) {
            do_collapse(hwnd);   // 最小化 -> 吸附成 Locator 右侧细条
            return 0;
        }
        break;   // 其他命令交给默认处理
    case WM_LBUTTONDOWN: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (pt.y < 72) {   // 顶部标题区按下 -> 直接拖动整窗(客户区也能拖)
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        if (PtInRect(&g_rc_route_field, pt)) {
            if (g_use_algo && !entry::installed.configured()) return 0;
            HMENU m = CreatePopupMenu();
            int n = (int)(sizeof(ROUTE_LABELS) / sizeof(ROUTE_LABELS[0]));
            for (int i = 0; i < n; i++) {
                if (g_use_algo && i != kLocatorLimitDay) continue;
                AppendMenuA(m, MF_STRING | (i == selected_route_index() ? MF_CHECKED : 0), 100 + i,
                            ROUTE_LABELS[i]);
            }
            g_route_active = true;
            InvalidateRect(hwnd, &g_rc_route_field, FALSE);
            ClientToScreen(hwnd, &pt);
            TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(m);
            g_route_active = false;
            InvalidateRect(hwnd, &g_rc_route_field, FALSE);
        }
        return 0;
    }
    case WM_COMMAND:
        // route dropdown selection (menu ids 100+)
        if (LOWORD(wp) >= 100 && LOWORD(wp) < 100 + _countof(ROUTE_LABELS)) {
            const int index = (int)LOWORD(wp) - 100;
            if (g_use_algo) {
                if (!entry::installed.configured() || index != kLocatorLimitDay) return 0;
                g_algorithm_route = index;
                SetWindowTextA(g_status, "The algorithm selects symbols and sizes each order.");
            } else {
                g_route_index = index;
                save_settings();
            }
            InvalidateRect(hwnd, &g_rc_route_field, FALSE);
            return 0;
        }
        // edit focus ring
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
            HWND e = (HWND)lp;
            if (e == g_shares)
                InvalidateRect(hwnd, &g_rc_shares_field, FALSE);

            else if (e == g_open_start_edit)
                InvalidateRect(hwnd, &g_rc_open_start_field, FALSE);
            else if (e == g_open_end_edit)
                InvalidateRect(hwnd, &g_rc_open_end_field, FALSE);
            else if (e == g_close_start_edit)
                InvalidateRect(hwnd, &g_rc_close_start_field, FALSE);
            else if (e == g_close_end_edit)
                InvalidateRect(hwnd, &g_rc_close_end_field, FALSE);
            else if (e == g_cushion_pct_edit)
                InvalidateRect(hwnd, &g_rc_cushion_field, FALSE);
            else if (e == g_cushion_abs_edit)
                InvalidateRect(hwnd, &g_rc_cushion_abs_field, FALSE);
            return 0;
        }
        switch (LOWORD(wp)) {
        case 2:
            if (HIWORD(wp) == BN_CLICKED && (!g_use_algo || entry::installed.configured()))
                start_engine(hwnd);
            break;
        case 3:
            if (stop_engine()) update_locator_status(hwnd, false);
            break;
        case 17:
            if (HIWORD(wp) == BN_CLICKED && g_algo_check) toggle_algorithm(hwnd);
            break;
        case kPreview:
            if (HIWORD(wp) == BN_CLICKED) entry_preview::open(hwnd, g_use_algo);
            break;
        case 4:
            save_settings();
            SetWindowTextA(g_status, g_use_algo ? "Shared settings saved. Algorithm mode and route not saved."
                                                : "Settings saved.");
            break;
        case 8:   // 集合竞价后自动平仓开关
            if (HIWORD(wp) == BN_CLICKED) {
                g_ck_flatten = !g_ck_flatten;
                InvalidateRect(g_flatten_chk, nullptr, TRUE);
                SetWindowTextA(g_status, g_ck_flatten
                                             ? "Auto flatten armed: filled auction positions are closed right after the auction."
                                             : "Auto flatten off.");
            }
            break;
        case 15:  // Percent 缓冲勾选
        case 16:  // Fixed 缓冲勾选
            if (HIWORD(wp) == BN_CLICKED) {
                bool* st = (LOWORD(wp) == 15) ? &g_ck_cushion_pct : &g_ck_cushion_abs;
                *st = !*st;
                EnableWindow(g_cushion_pct_edit, g_ck_cushion_pct);
                EnableWindow(g_cushion_abs_edit, g_ck_cushion_abs);
                InvalidateRect(hwnd, &g_rc_cushion_field, FALSE);
                InvalidateRect(hwnd, &g_rc_cushion_abs_field, FALSE);
                InvalidateRect(g_chk_pct, nullptr, TRUE);
                InvalidateRect(g_chk_abs, nullptr, TRUE);
                if (g_ck_cushion_pct && g_ck_cushion_abs)
                    SetWindowTextA(g_status, "Cushion: BOTH percent and fixed conditions must be met.");
                else if (g_ck_cushion_pct)
                    SetWindowTextA(g_status, "Cushion: percent condition only.");
                else if (g_ck_cushion_abs)
                    SetWindowTextA(g_status, "Cushion: fixed condition only.");
                else
                    SetWindowTextA(g_status, "Cushion: off.");
            }
            break;

        case 5:   // 收盤時間預設
        case 6:   // opening auction preset
            if (HIWORD(wp) == BN_CLICKED) {
                HWND chk = (LOWORD(wp) == 5) ? g_close_preset : g_open_preset;
                bool* st = chk_state(chk);
                *st = !*st;
                InvalidateRect(chk, nullptr, TRUE);
                if (*st) {
                    if (g_ck_open && g_ck_close)
                        SetWindowTextA(g_status,
                                       "Presets: opening + closing windows active (ET times as entered).");
                    else
                        SetWindowTextA(g_status,
                                       "Preset active: ET window converted to local time.");
                }
            }
            break;
        }
        return 0;
    case WM_TIMER:
        if (wp == 2 && g_pair_pid > 0) {
            if (g_collapsed) {
                position_strip(hwnd);   // 细条跟随 Locator; Locator 最小化时自动隐藏
            } else if (g_dragging)
                move_pair_next_to(hwnd);    // dragging this window: original follows live
            else {
                snap_next_to_pair(hwnd);    // original moved: this window follows
                z_sync(hwnd, find_pair_window());
            }
        }
        if (wp == 1) {
            bool running_now = engine_running();
            update_locator_status(hwnd, running_now);
            if (running_now && g_engine_pid == 0)
                SetWindowTextA(g_status, "Engine detected. Verify its PID and log.");
            else if (!running_now && g_engine_pid != 0)
                SetWindowTextA(g_status, "Auto order stopped.");
            if (!running_now && g_engine_process &&
                WaitForSingleObject(g_engine_process.get(), 0) == WAIT_OBJECT_0) {
                g_engine_process.reset();
                g_engine_pid = 0;
                g_engine_flatten_known = false;
            }
            check_pair_alive(hwnd);          // original closed: close this window too
        }
        if (wp == 9) {
            KillTimer(hwnd, 9);
            do_collapse(hwnd);
            SetTimer(hwnd, 10, 600, nullptr);   // 稍后记录收纳后的窗口位置
        }
#ifdef _DEBUG   // test-only hooks: not in release builds

        if (wp == 10) {
            KillTimer(hwnd, 10);
            RECT r;
            if (g_collapsed && g_strip)
                GetWindowRect(g_strip, &r);
            else
                GetWindowRect(hwnd, &r);
            RECT pr{};
            HWND pair = find_pair_window();
            if (pair) GetWindowRect(pair, &pr);
            FILE* f = nullptr;
            fopen_s(&f, "collapse_test.txt", "w");
            if (f) {
                fprintf(f, "hwnd rect=(%ld,%ld)-(%ld,%ld) w=%ld h=%ld collapsed=%d\n", r.left,
                        r.top, r.right, r.bottom, r.right - r.left, r.bottom - r.top,
                        (int)g_collapsed);
                fprintf(f, "pair rect=(%ld,%ld)-(%ld,%ld)\n", pr.left, pr.top, pr.right,
                        pr.bottom);
                fclose(f);
            }
            do_collapse(hwnd);                  // 自动展开
            SetTimer(hwnd, 11, 600, nullptr);
        }
        if (wp == 12) {
            KillTimer(hwnd, 12);
            do_collapse(hwnd);
        }
        if (wp == 11) {
            KillTimer(hwnd, 11);
            RECT r;
            GetWindowRect(hwnd, &r);
            if (r.right - r.left < 100) {       // 展开失败, 再试一次
                do_collapse(hwnd);
                Sleep(200);
                GetWindowRect(hwnd, &r);
            }
            FILE* f = nullptr;
            fopen_s(&f, "collapse_test.txt", "a");
            if (f) {
                fprintf(f, "restored w=%ld h=%ld collapsed=%d\n", r.right - r.left,
                        r.bottom - r.top, (int)g_collapsed);
                fclose(f);
            }
        }
#endif
        return 0;
    case WM_ENTERSIZEMOVE: {
        HWND pair = find_pair_window();
        if (pair) {
            RECT pr, sr;
            if (GetWindowRect(pair, &pr) && GetWindowRect(hwnd, &sr))
                g_orig_was_right = ((pr.left + pr.right) >= (sr.left + sr.right));
        }
        g_dragging = true;
        return 0;
    }
    case WM_EXITSIZEMOVE:
        g_dragging = false;
        if (g_pair_pid > 0) move_pair_next_to(hwnd);
        return 0;
    case WM_CLOSE: {
        if (g_engine_flatten_known && find_engine_pid() != g_engine_pid)
            g_engine_flatten_known = false;
        if (engine_running() && g_engine_flatten_known && !g_engine_flatten && !stop_engine()) {
            MessageBoxA(hwnd, "Engine could not be stopped. Check its status before closing.",
                        "Imbalance Auto Order", MB_OK | MB_ICONERROR);
            return 0;
        }
        HWND pair = find_pair_window();
        if (pair) PostMessageW(pair, WM_CLOSE, 0, 0);
        if (g_strip) DestroyWindow(g_strip);
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static bool parse_pair_args(int argc, wchar_t** argv) {
    for (int i = 1; i < argc; i++) {
        const std::wstring_view key(argv[i]);
        if (key != L"--instance" && key != L"--pair-pid" && key != L"--pair-created") continue;
        if (++i >= argc) return false;
        const std::wstring_view value(argv[i]);
        if (value.empty() || value.size() > 20 || value.find_first_not_of(L"0123456789") != value.npos)
            return false;
        std::string digits;
        for (wchar_t digit : value) digits.push_back(static_cast<char>(digit));
        if (key == L"--pair-created") {
            if (!g_pair_created.empty()) return false;
            g_pair_created = digits;
        } else {
            int n = 0;
            if (!positive_shares(digits, n)) return false;
            if (key == L"--instance") {
                if (g_instance) return false;
                g_instance = n;
                g_engine_id = strategy_pair::engine_id(n);
            } else {
                if (g_pair_pid) return false;
                g_pair_pid = n;
            }
        }
    }
    return g_pair_pid ? g_instance > 0 : g_pair_created.empty();
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    g_hinst = hInst;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const bool valid = argv && parse_pair_args(argc, argv);
    LocalFree(argv);
    auto fail = [](const char* reason) {
        const auto title = "Auto Order - Strategy " + g_engine_id;
        MessageBoxA(nullptr, reason, title.c_str(), MB_OK | MB_ICONERROR);
        return 1;
    };
    if (!valid) return fail("Invalid strategy or Locator identity.");
    auto settings = strategy_pair::claim(strategy_pair::settings_mutex(g_engine_id));
    if (!settings || engine_running())
        return fail("This strategy ID is in use or unavailable. No settings were changed.");
    strategy_pair::Handle pair_guard;
    if (g_pair_pid) {
        g_locator_process = strategy_pair::bind_locator(g_pair_pid, g_pair_created);
        if (!g_locator_process) return fail("The requested Locator is not running or has changed.");
        g_pair_created = strategy_pair::creation_stamp(g_locator_process.get());
        pair_guard = strategy_pair::claim("Local\\ImbalanceAutoOrderPair_" + std::to_string(g_pair_pid));
        if (!pair_guard || g_pair_created.empty()) return fail("Cannot reserve a unique Locator pair.");
        for (int i = 0; i < 100; ++i) {
            g_pair_window = locate_main_window();
            if (g_pair_window || WaitForSingleObject(g_locator_process.get(), 100) != WAIT_TIMEOUT)
                break;
        }
        if (!find_pair_window()) return fail("The paired Locator window did not open. No engine started.");
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSA wc{};
    wc.lpfnWndProc = main_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = make_icon();
    // Modern font + light background
    g_font = CreateFontA(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_bold = CreateFontA(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_small = CreateFontA(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_title = CreateFontA(-22, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_caps = CreateFontA(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_bg = CreateSolidBrush(CLR_BG);
    g_white = CreateSolidBrush(CLR_CARD);
    g_soft = CreateSolidBrush(CLR_SOFT);
    Gdiplus::GdiplusStartupInput gdip_in;
    Gdiplus::GdiplusStartup(&g_gdip, &gdip_in, nullptr);
    wc.hbrBackground = g_bg;
    wc.lpszClassName = "AutotradeConfigWnd";
    RegisterClassA(&wc);

    // Collapsed strip follows this pair only.
    WNDCLASSW wcs{};
    wcs.lpfnWndProc = strip_proc;
    wcs.hInstance = hInst;
    wcs.hCursor = LoadCursor(nullptr, IDC_HAND);
    wcs.lpszClassName = L"AutoOrderStripWnd";
    RegisterClassW(&wcs);

    const std::string title = settings_title();
    HWND hwnd = CreateWindowExA(WS_EX_COMPOSITED, wc.lpszClassName, title.c_str(),
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                0, 0, 500, 400, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return fail("Cannot create the settings window.");
    g_strip = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              L"AutoOrderStripWnd", L"", WS_POPUP, 0, 0, COLLAPSED_W, 200,
                              nullptr, nullptr, hInst, nullptr);
    if (g_strip) SetPropA(g_strip, "main", (HANDLE)hwnd);
    ShowWindow(hwnd, nShow);

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0)) {
        if (entry_preview::handle_message(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (g_gdip) Gdiplus::GdiplusShutdown(g_gdip);
    return 0;
}






























