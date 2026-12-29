// autotrade_launcher.cpp — Imbalance Auto Order Control Panel
// Single GUI app that replaces bat/ps1 startup:
//   - detects PPro8 automatically (running process / override file / common dirs)
//   - opens a new Imbalance Locator window + its paired settings window
//   - live status: PPro8, session key, locator windows, engines, order gateway
//   - stop-all-engines button
//   - double-buffered painting, repaint only when status changes (no flicker)
#define WIN32_LEAN_AND_MEAN
#include "gateway_listener.h"
#include "entry_strategy_config.h"
#include "strategy_pair.h"
#include <windowsx.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shellapi.h>
#include <share.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <gdiplus.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdiplus.lib")

static HINSTANCE g_hinst = nullptr;
static HFONT g_font = nullptr, g_font_bold = nullptr, g_font_small = nullptr,
             g_font_title = nullptr, g_font_mono = nullptr;
static HBRUSH g_bg = nullptr, g_white = nullptr, g_soft = nullptr;
static HFONT g_font_caps = nullptr;
static ULONG_PTR g_gdip = 0;

static HWND g_btn_open = nullptr, g_btn_stop = nullptr, g_status = nullptr,
            g_log_view = nullptr;
static std::string g_log_text_prev;
static constexpr int kPreview = 4;

#define CLR_BG RGB(0xF1, 0xF5, 0xF9)
#define CLR_CARD RGB(0xFF, 0xFF, 0xFF)
#define CLR_BORDER RGB(0xE2, 0xE8, 0xF0)
#define CLR_TEXT RGB(0x0F, 0x17, 0x2A)
#define CLR_MUTED RGB(0x64, 0x74, 0x8B)
#define CLR_FIELD RGB(0xCB, 0xD5, 0xE1)
#define CLR_SOFT RGB(0xF8, 0xFA, 0xFC)
#define CLR_HEADER RGB(0x0F, 0x17, 0x2A)
#define CLR_ACCENT RGB(0x25, 0x63, 0xEB)
#define CLR_ACCENT2 RGB(0x1D, 0x4E, 0xD8)
#define CLR_OK RGB(0x16, 0xA3, 0x4A)
#define CLR_WARN RGB(0xB4, 0x53, 0x09)

// -------- live status --------
struct Status {
    bool ppro8_running = false;
    std::string p8_dir;
    std::string session;
    int locators = 0;
    int engines = 0;
    gateway_listener::State gateway = gateway_listener::State::unknown;
};
static Status g_st;
static CRITICAL_SECTION g_st_lock;

// -------- helpers: exe dir --------
static std::string exe_dir() {
    char dir[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    char* slash = strrchr(dir, '\\');
    if (slash) *(slash + 1) = 0;
    return std::string(dir);
}

// -------- process utils --------
static int count_process(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    int n = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) n++;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return n;
}

// PPro8 process pid (first) + its image path
static DWORD find_p8_pid(std::string* path_out) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"PPro8.exe") == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (pid && path_out) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (h) {
            WCHAR buf[MAX_PATH] = {0};
            DWORD sz = MAX_PATH;
            if (QueryFullProcessImageNameW(h, 0, buf, &sz)) {
                char a[MAX_PATH * 2] = {0};
                WideCharToMultiByte(CP_UTF8, 0, buf, -1, a, sizeof(a), nullptr, nullptr);
                *path_out = a;
            }
            CloseHandle(h);
        }
    }
    return pid;
}

static bool file_exists(const std::string& p) {
    return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Locate PPro8 install dir (contains ImbalanceLocator.exe)
static std::string find_ppro8_dir(const std::string& p8_image) {
    // 1) running PPro8 exe directory
    if (!p8_image.empty()) {
        std::string d = p8_image;
        size_t s = d.find_last_of("\\/");
        if (s != std::string::npos) {
            d = d.substr(0, s);
            if (file_exists(d + "\\ImbalanceLocator.exe")) return d;
        }
    }
    // 2) override file ppro8_dir.txt beside this exe
    {
        FILE* f = nullptr;
        if (fopen_s(&f, (exe_dir() + "ppro8_dir.txt").c_str(), "r") == 0 && f) {
            char line[512] = {0};
            if (fgets(line, sizeof(line), f)) {
                std::string d = line;
                while (!d.empty() && (d.back() == '\r' || d.back() == '\n' || d.back() == ' '))
                    d.pop_back();
                if (!d.empty() && file_exists(d + "\\ImbalanceLocator.exe")) {
                    fclose(f);
                    return d;
                }
            }
            fclose(f);
        }
    }
    // 3) common locations
    const char* cands[] = {
        "C:\\Program Files\\Ralota\\PPro8 Zariri",
        "C:\\Program Files (x86)\\Ralota\\PPro8 Zariri",
        "C:\\PPro8",
        "C:\\PPro8 Zariri",
    };
    for (auto c : cands)
        if (file_exists(std::string(c) + "\\ImbalanceLocator.exe")) return c;
    // 4) scan Program Files subdirs matching Ralota/PPro
    for (auto root : {"C:\\Program Files", "C:\\Program Files (x86)", "D:\\Program Files"}) {
        WIN32_FIND_DATAA fd{};
        HANDLE h = FindFirstFileA((std::string(root) + "\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            std::string nm = fd.cFileName;
            if (nm.find("Ralota") == std::string::npos && nm.find("PPro") == std::string::npos &&
                nm.find("Zariri") == std::string::npos)
                continue;
            std::string base = std::string(root) + "\\" + nm;
            if (file_exists(base + "\\ImbalanceLocator.exe")) {
                FindClose(h);
                return base;
            }
            HANDLE h2 = FindFirstFileA((base + "\\*").c_str(), &fd);
            if (h2 != INVALID_HANDLE_VALUE) {
                WIN32_FIND_DATAA fd2{};
                do {
                    if (!(fd2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                    std::string sub = base + "\\" + fd2.cFileName;
                    if (file_exists(sub + "\\ImbalanceLocator.exe")) {
                        FindClose(h2);
                        FindClose(h);
                        return sub;
                    }
                } while (FindNextFileA(h2, &fd2));
                FindClose(h2);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return "";
}

// session suffix from PPro8 start time = yyyy-MM-dd_HH-mm-ss (local)
static std::string p8_session_suffix(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return "";
    FILETIME c, e, k, u;
    std::string out;
    if (GetProcessTimes(h, &c, &e, &k, &u)) {
        FILETIME lc;
        FileTimeToLocalFileTime(&c, &lc);
        SYSTEMTIME st{};
        FileTimeToSystemTime(&lc, &st);
        char buf[64];
        sprintf_s(buf, "%04d-%02d-%02d_%02d-%02d-%02d", st.wYear, st.wMonth, st.wDay, st.wHour,
                  st.wMinute, st.wSecond);
        out = buf;
    }
    CloseHandle(h);
    return out;
}

// refresh live status (called on timer)
static void refresh_status() {
    std::string p8path;
    DWORD p8pid = find_p8_pid(&p8path);
    Status st;
    st.ppro8_running = p8pid != 0;
    st.p8_dir = find_ppro8_dir(p8path);
    st.session = p8pid ? p8_session_suffix(p8pid) : "";
    st.locators = count_process(L"ImbalanceLocator.exe");
    st.engines = count_process(L"imbalance_order.exe");
    st.gateway = gateway_listener::check_loopback(gateway_listener::ppro_port, true);
    EnterCriticalSection(&g_st_lock);
    g_st = st;
    LeaveCriticalSection(&g_st_lock);
}

// -------- log viewer --------
// logs live in the "logs" subfolder beside this exe
static std::string logs_dir() { return exe_dir() + "logs\\"; }

static void ensure_logs_dir() {
    CreateDirectoryA((exe_dir() + "logs").c_str(), nullptr);
}

// Open the logs folder in Explorer (created first if missing).
static void action_open_logs_folder() {
    ensure_logs_dir();
    ShellExecuteA(nullptr, "open", logs_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Only error/warning lines belong in the panel; normal chatter stays in files.
static bool is_error_line(const std::string& line) {
    std::string l = line;
    for (auto& c : l) c = (char)tolower((unsigned char)c);
    static const char* kws[] = {"error",   "fail",   "warn",   "timeout", "reject",
                                "refus",   "drop",   "lost",   "unable",  "cannot",
                                "invalid", "except", "fatal",  "denied",  "occupied",
                                "already reserved today"};
    for (auto kw : kws)
        if (l.find(kw) != std::string::npos) return true;
    return false;
}

// Read the tail of a log file (last max_lines lines; partial first line is
// dropped when the file is truncated from the front).
static std::string tail_file(const std::string& path, int max_lines) {
    FILE* f = nullptr;
    // _SH_DENYNO: the engine holds its log with _SH_DENYWR; a default-share
    // fopen_s conflicts with it and fails while the engine is running, so the
    // panel must request deny-none explicitly to keep reading live logs.
    f = _fsopen(path.c_str(), "rb", _SH_DENYNO);
    if (!f) return "";
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (size <= 0) {
        fclose(f);
        return "";
    }
    long chunk = size < 65536 ? size : 65536;
    fseek(f, size - chunk, SEEK_SET);
    std::string data(chunk, 0);
    fread(&data[0], 1, chunk, f);
    fclose(f);
    size_t start = 0;
    if (chunk < size) {  // first line is partial
        size_t nl = data.find('\n');
        if (nl == std::string::npos) return "";
        start = nl + 1;
    }
    std::vector<std::string> lines;
    size_t p = start;
    while (p <= data.size()) {
        size_t e = data.find('\n', p);
        std::string ln = data.substr(p, (e == std::string::npos ? data.size() : e) - p);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        if (!ln.empty()) lines.push_back(ln);
        if (e == std::string::npos) break;
        p = e + 1;
    }
    int begin = (int)lines.size() > max_lines ? (int)lines.size() - max_lines : 0;
    std::string out;
    for (int i = begin; i < (int)lines.size(); i++) out += lines[i] + "\r\n";
    return out;
}

// Merge the tail of every order_engine*.log in the logs folder; the panel
// shows error/warning lines only (full text is kept in the files).
static std::string collect_logs(int max_lines_per_file) {
    std::string out;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((logs_dir() + "order_engine*.log").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string name = fd.cFileName;
        std::string text = tail_file(logs_dir() + name, max_lines_per_file * 4);
        // filter: keep only error/warning lines, newest first
        std::vector<std::string> errs;
        size_t p = 0;
        while (p <= text.size()) {
            size_t e = text.find('\n', p);
            std::string ln = text.substr(p, (e == std::string::npos ? text.size() : e) - p);
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            if (!ln.empty() && is_error_line(ln)) errs.push_back(ln);
            if (e == std::string::npos) break;
            p = e + 1;
        }
        if (errs.empty()) continue;
        out += "===== " + name + " =====\r\n";
        int begin = (int)errs.size() > max_lines_per_file
                        ? (int)errs.size() - max_lines_per_file
                        : 0;
        for (int i = begin; i < (int)errs.size(); i++) out += errs[i] + "\r\n";
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return out;
}

// Refresh the log view (timer driven); only touches the control when the
// content actually changed, so scrolling/flicker never happens otherwise.
static void refresh_logs() {
    if (!g_log_view) return;
    std::string text = collect_logs(40);
    if (text.empty()) text = "(no errors so far - full logs are in the logs folder)";
    if (text == g_log_text_prev) return;
    g_log_text_prev = text;
    SetWindowTextA(g_log_view, text.c_str());
    SendMessageA(g_log_view, EM_SETSEL, (WPARAM)-1, -1);
    SendMessageA(g_log_view, EM_SCROLLCARET, 0, 0);
}

// -------- actions --------
static void show_error(const char* msg) {
    MessageBoxA(GetActiveWindow(), msg, "Imbalance Auto Order", MB_OK | MB_ICONERROR);
}

// Waiting for the Locator window belongs to its settings process, not the
// panel's UI thread: another strategy can be opened or stopped meanwhile.
static void launch_pair(const Status& st) {
    if (!st.ppro8_running) {
        show_error("PPro8 is not running.\r\n\r\nStart PPro8 and log in first, then click again.");
        return;
    }
    if (st.p8_dir.empty()) {
        show_error(
            "PPro8 installation folder not found.\r\n\r\nCreate a file \"ppro8_dir.txt\" next to "
            "this program containing the PPro8 install path (the folder with "
            "ImbalanceLocator.exe).");
        return;
    }
    const std::string dir = exe_dir();
    const std::string cfg = dir + "autotrade_config.exe";
    if (!file_exists(cfg)) {
        show_error("autotrade_config.exe not found next to this program.");
        return;
    }
    const std::string tool = st.p8_dir + "\\ImbalanceLocator.exe";
    const int n = strategy_pair::reserve_number(dir);
    if (!n) {
        show_error("Cannot reserve separate strategy settings. Check folder write access.");
        return;
    }
    char cmd[1024];
    sprintf_s(cmd,
              "\"%s\" -session_suffix=%s -logged_in_regions=1^2^3^4 -abandoned_regions= "
              "-environment=Live -language=English -blotter_snapshot= -component_id=ImbalanceLocator_%d "
              "-theme=light -layout=Default -launchByUserClick=1",
              tool.c_str(), st.session.c_str(), n);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::string work = st.p8_dir;
    if (!CreateProcessA(tool.c_str(), cmd, nullptr, nullptr, FALSE, 0, nullptr, work.c_str(), &si, &pi)) {
        show_error("Failed to start ImbalanceLocator.exe.");
        return;
    }
    const DWORD pid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    strategy_pair::Handle locator(pi.hProcess);
    const auto created = strategy_pair::creation_stamp(locator.get());
    if (created.empty() || WaitForSingleObject(locator.get(), 0) != WAIT_TIMEOUT) {
        show_error("Cannot verify the new Locator. No strategy started.");
        return;
    }
    std::string args = "\"" + cfg + "\" --instance " + std::to_string(n) +
        " --pair-pid " + std::to_string(pid) + " --pair-created " + created;
    if (!CreateProcessA(cfg.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        dir.c_str(), &si, &pi)) {
        show_error("Settings failed to start. The new Locator has no auto-order engine.");
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    const auto label = "Opening strategy " + strategy_pair::engine_id(n) +
        "  /  Locator PID " + std::to_string(pid) + "  /  Start in its settings.";
    SetWindowTextA(g_status, label.c_str());
}

static void action_open_pair(HWND hwnd) {
    refresh_status();
    EnterCriticalSection(&g_st_lock);
    const Status st = g_st;
    LeaveCriticalSection(&g_st_lock);
    launch_pair(st);
    refresh_status();
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Stop engines in this launcher's directory without closing UI windows.
static bool stop_local_engines(int& stopped, int& forced, int& failures) {
    struct Engine { DWORD pid; HANDLE process; bool signaled; };
    std::vector<Engine> engines;
    failures = stopped = forced = 0;
    std::string dir = exe_dir();
    WIN32_FIND_DATAA fd{};
    HANDLE files = FindFirstFileA((dir + "engine_*.pid").c_str(), &fd);
    if (files != INVALID_HANDLE_VALUE) {
        do {
            std::string name = fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || name.size() <= 11) continue;
            std::string id = name.substr(7, name.size() - 11);
            FILE* f = nullptr;
            unsigned long pid = 0;
            if (fopen_s(&f, (dir + name).c_str(), "r") != 0 || !f) { ++failures; continue; }
            int parsed = fscanf_s(f, "%lu", &pid);
            fclose(f);
            if (parsed != 1 || !pid) { ++failures; continue; }
            HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION,
                                   FALSE, (DWORD)pid);
            if (!h) {
                if (GetLastError() != ERROR_INVALID_PARAMETER) ++failures;
                continue;
            }
            if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) { CloseHandle(h); continue; }
            char path[MAX_PATH] = {};
            DWORD length = MAX_PATH;
            FILETIME created{}, exited{}, kernel{}, user{};
            if (!QueryFullProcessImageNameA(h, 0, path, &length) ||
                _stricmp(path, (dir + "imbalance_order.exe").c_str()) != 0 ||
                !GetProcessTimes(h, &created, &exited, &kernel, &user) ||
                CompareFileTime(&fd.ftLastWriteTime, &created) < 0) {
                CloseHandle(h);
                ++failures;
                continue;
            }
            FILE* stop = nullptr;
            bool signaled = fopen_s(&stop, (dir + "autotrade_" + id + ".stop").c_str(), "w") == 0 && stop;
            if (stop && fclose(stop) != 0) signaled = false;
            if (!signaled) ++failures;
            engines.push_back({(DWORD)pid, h, signaled});
        } while (FindNextFileA(files, &fd));
        if (GetLastError() != ERROR_NO_MORE_FILES) ++failures;
        FindClose(files);
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        ++failures;
    }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) ++failures;
    else {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (!Process32FirstW(snap, &pe)) ++failures;
        else do {
            if (_wcsicmp(pe.szExeFile, L"imbalance_order.exe") != 0) continue;
            bool found = false;
            for (const auto& engine : engines) if (engine.pid == pe.th32ProcessID) found = true;
            if (found) continue;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!h) { ++failures; continue; }
            char path[MAX_PATH] = {};
            DWORD length = MAX_PATH;
            if (!QueryFullProcessImageNameA(h, 0, path, &length)) ++failures;
            else if (_stricmp(path, (dir + "imbalance_order.exe").c_str()) == 0) ++failures;
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
        CloseHandle(snap);
    }
    ULONGLONG deadline = GetTickCount64() + 5000;
    for (auto& engine : engines) {
        if (engine.signaled) {
            ULONGLONG now = GetTickCount64();
            DWORD wait = now < deadline ? (DWORD)(deadline - now) : 0;
            DWORD result = WaitForSingleObject(engine.process, wait);
            if (result == WAIT_OBJECT_0) ++stopped;
            else if (result == WAIT_TIMEOUT && TerminateProcess(engine.process, 1) &&
                     WaitForSingleObject(engine.process, 1000) == WAIT_OBJECT_0) {
                ++stopped;
                ++forced;
            } else ++failures;
        }
        CloseHandle(engine.process);
    }
    return failures == 0;
}

static void action_stop_all(HWND hwnd) {
    int stopped = 0, forced = 0, failures = 0;
    if (!stop_local_engines(stopped, forced, failures)) {
        char msg[256];
        sprintf_s(msg, "Stopped %d engine(s), %d forced; %d error(s). Windows left open; check manually.",
                  stopped, forced, failures);
        SetWindowTextA(g_status, msg);
        show_error(msg);
        return;
    }
    char msg[160];
    sprintf_s(msg, "Stopped %d engine(s), %d forced. Settings and Locator windows remain open.",
              stopped, forced);
    SetWindowTextA(g_status, msg);
    refresh_status();
    InvalidateRect(hwnd, nullptr, FALSE);
}

// -------- painting helpers (same visual language as the settings window) --------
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
    RECT sh = rc;
    OffsetRect(&sh, 0, 1);
    gdip_round_rect(g, sh, 10, true, RGB(0xEA, 0xED, 0xF3), 0);
    gdip_round_rect(g, rc, 10, true, CLR_CARD, 0);
    gdip_round_rect(g, rc, 10, false, CLR_BORDER, 1);
}

static void draw_text_ex(HDC dc, const char* text, int x, int y, int w, HFONT font,
                         COLORREF color) {
    RECT rc{x, y, x + w, y + 18};
    HGDIOBJ old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextA(dc, text, -1, &rc, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, old);
}

static void draw_caps(HDC dc, const char* text, int x, int y, int w) {
    const int old_extra = SetTextCharacterExtra(dc, 1);
    draw_text_ex(dc, text, x, y, w, g_font_caps ? g_font_caps : g_font_small, CLR_ACCENT2);
    SetTextCharacterExtra(dc, old_extra);
}

// Rounded blue tile with four uneven white bars (same mark as the settings window).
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

// Value shown as a tinted pill: green for healthy, amber for attention.
static void draw_pill(HDC dc, const char* text, int x, int y, bool ok) {
    HGDIOBJ old = SelectObject(dc, g_font_bold ? g_font_bold : g_font);
    SIZE size{};
    GetTextExtentPoint32A(dc, text, (int)strlen(text), &size);
    SelectObject(dc, old);
    RECT pill{x, y - 2, x + size.cx + 30, y + 20};
    {
        Gdiplus::Graphics g(dc);
        gdip_round_rect(g, pill, 22, true, ok ? RGB(0xDC, 0xFC, 0xE7) : RGB(0xFE, 0xF3, 0xC7), 0);
        using namespace Gdiplus;
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        SolidBrush dot(ok ? Color(255, 0x22, 0xC5, 0x5E) : Color(255, 0xF5, 0x9E, 0x0B));
        g.FillEllipse(&dot, (REAL)x + 9.0f, (REAL)y + 6.0f, 6.0f, 6.0f);
    }
    draw_text_ex(dc, text, x + 21, y, size.cx + 6, g_font_bold ? g_font_bold : g_font,
                 ok ? RGB(0x15, 0x80, 0x3D) : RGB(0x92, 0x40, 0x0E));
}

static void paint_all(HDC dc, HWND hwnd) {
    RECT client{0, 0, 560, 860};
    FillRect(dc, &client, g_bg);
    // header: navy band with a blue rule, logo and title
    RECT hdr{0, 0, 560, 72};
    HBRUSH hb = CreateSolidBrush(CLR_HEADER);
    FillRect(dc, &hdr, hb);
    DeleteObject(hb);
    {
        using namespace Gdiplus;
        Graphics g(dc);
        LinearGradientBrush rule(Point(0, 0), Point(560, 0), Color(255, 0x25, 0x63, 0xEB),
                                 Color(255, 0x38, 0xBD, 0xF8));
        g.FillRectangle(&rule, 0, 70, 560, 2);
    }
    draw_logo(dc, 18, 16, 36);
    draw_text_ex(dc, "Imbalance Auto Order", 66, 12, 400, g_font_title, RGB(0xFF, 0xFF, 0xFF));
    draw_text_ex(dc, "v1.9   /   Each strategy has its own Locator, settings and engine.", 66,
                 42, 480, g_font_small, RGB(0xCB, 0xD5, 0xE1));
    // START card
    RECT card1{16, 88, 544, 244};
    draw_card(dc, card1);
    draw_caps(dc, "STRATEGIES", 32, 98, 200);
    draw_text_ex(dc, entry::installed.configured()
                 ? "Choose fixed shares or Use algorithm in each pair's settings."
                 : "Try algorithm entry on sample data. No live strategy is installed.",
                 32, 121, 496, g_font, CLR_TEXT);
    draw_text_ex(dc, "Shared limit: one entry attempt per symbol per Eastern day.", 32, 148, 496, g_font,
                 CLR_MUTED);
    // STATUS card
    RECT card2{16, 264, 544, 472};
    draw_card(dc, card2);
    draw_caps(dc, "STATUS", 32, 274, 200);
    Status st;
    EnterCriticalSection(&g_st_lock);
    st = g_st;
    LeaveCriticalSection(&g_st_lock);
    int y = 304;
    HBRUSH divider = CreateSolidBrush(RGB(0xF1, 0xF5, 0xF9));
    auto rule = [&]() {
        RECT line{32, y - 5, 528, y - 4};
        FillRect(dc, &line, divider);
    };
    auto row = [&](const char* label, const char* value, COLORREF vc) {
        if (y > 304) rule();
        draw_text_ex(dc, label, 32, y, 168, g_font, CLR_MUTED);
        draw_text_ex(dc, value, 208, y, 322, g_font, vc);
        y += 27;
    };
    auto pill_row = [&](const char* label, const char* value, bool ok) {
        if (y > 304) rule();
        draw_text_ex(dc, label, 32, y, 168, g_font, CLR_MUTED);
        draw_pill(dc, value, 208, y, ok);
        y += 27;
    };
    pill_row("PPro8", st.ppro8_running ? "RUNNING" : "NOT RUNNING", st.ppro8_running);
    char buf[600];
    sprintf_s(buf, "%.150s", st.p8_dir.empty() ? "(not found)" : st.p8_dir.c_str());
    row("Install folder", buf, st.p8_dir.empty() ? CLR_WARN : CLR_TEXT);
    row("Session", st.session.empty() ? "-" : st.session.c_str(), CLR_TEXT);
    sprintf_s(buf, "%d open", st.locators);
    row("Locator windows", buf, CLR_TEXT);
    sprintf_s(buf, "%d running", st.engines);
    row("Auto-order engines", buf, st.engines ? CLR_OK : CLR_TEXT);
    using gateway_listener::State;
    const char* gateway_text = "CHECK UNAVAILABLE";
    switch (st.gateway) {
    case State::absent: gateway_text = "NOT LISTENING"; break;
    case State::listening: gateway_text = "PPROAPI LISTENING"; break;
    case State::other_owner: gateway_text = "OTHER PROCESS"; break;
    case State::unknown: break;
    }
    pill_row("Order gateway (8080)", gateway_text, st.gateway == State::listening);
    DeleteObject(divider);
    // LOGS card (engine error viewer sits on top of it as a child EDIT control)
    RECT card3{16, 488, 544, 760};
    draw_card(dc, card3);
    draw_caps(dc, "LOGS", 32, 498, 200);
    draw_text_ex(dc, "Warnings, errors and duplicate symbols", 32, 518, 330, g_font_small,
                 CLR_MUTED);
    // soft rounded well behind the log viewer
    RECT well{32, 540, 528, 748};
    {
        Gdiplus::Graphics g(dc);
        gdip_round_rect(g, well, 12, true, CLR_SOFT, 0);
        gdip_round_rect(g, well, 12, false, CLR_BORDER, 1);
    }
}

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

// -------- main window --------
static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_btn_open = CreateWindowExA(0, "BUTTON", "Open New Locator + Settings",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 32, 180,
                                     292, 46, hwnd, (HMENU)1, g_hinst, nullptr);
        HWND preview = CreateWindowExA(0, "BUTTON", "Algorithm Preview",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 336, 180,
                                      192, 46, hwnd, (HMENU)(INT_PTR)kPreview, g_hinst, nullptr);
        g_btn_stop = CreateWindowExA(0, "BUTTON", "Stop All Engines",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 32, 776,
                                     496, 42, hwnd, (HMENU)2, g_hinst, nullptr);
        {
            HFONT fb = g_font_bold ? g_font_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT fn = g_font ? g_font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            SendMessageA(g_btn_open, WM_SETFONT, (WPARAM)fb, TRUE);
            SendMessageA(preview, WM_SETFONT, (WPARAM)fb, TRUE);
            SendMessageA(g_btn_stop, WM_SETFONT, (WPARAM)fn, TRUE);
            enable_hover(g_btn_open);
            enable_hover(preview);
            enable_hover(g_btn_stop);
        }
        g_status = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_READONLY, 32, 826,
                                   496, 20, hwnd, nullptr, g_hinst, nullptr);
        SendMessageA(g_status, WM_SETFONT,
                     (WPARAM)(g_font ? g_font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        SetWindowTextA(g_status, "Ready.");
        // engine log viewer (read-only multiline edit inside the LOGS card)
        g_log_view = CreateWindowExA(0, "EDIT", "",
                                     WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
                                         WS_VSCROLL | ES_AUTOVSCROLL | ES_NOHIDESEL,
                                     40, 546, 484, 196, hwnd, nullptr, g_hinst, nullptr);
        SendMessageA(g_log_view, WM_SETFONT,
                     (WPARAM)(g_font_mono ? g_font_mono
                                          : (HFONT)GetStockObject(OEM_FIXED_FONT)),
                     TRUE);
        refresh_logs();
        // open-logs-folder button (top-right of the LOGS card)
        {
            HWND b = CreateWindowExA(0, "BUTTON", "Open Logs Folder",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 384,
                                     494, 144, 26, hwnd, (HMENU)3, g_hinst, nullptr);
            HFONT fn = g_font ? g_font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            SendMessageA(b, WM_SETFONT, (WPARAM)fn, TRUE);
            enable_hover(b);
        }
        refresh_status();
        SetTimer(hwnd, 1, 1000, nullptr);
        if (strstr(GetCommandLineA(), "--open"))
            SetTimer(hwnd, 3, 800, nullptr);   // 自动化测试: 启动后自动开一对
        if (strstr(GetCommandLineA(), "--stop"))
            SetTimer(hwnd, 4, 800, nullptr);   // 自动化测试: 启动后自动全停
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc0 = BeginPaint(hwnd, &ps);
        // 双缓冲: 全部画到内存位图, 一次 BitBlt -> 无闪烁
        RECT cr;
        GetClientRect(hwnd, &cr);
        if (cr.right > 0 && cr.bottom > 0) {
            HDC mem = CreateCompatibleDC(dc0);
            HBITMAP bmp = CreateCompatibleBitmap(dc0, cr.right, cr.bottom);
            HGDIOBJ oldb = SelectObject(mem, bmp);
            paint_all(mem, hwnd);
            BitBlt(dc0, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldb);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        auto* dis = (DRAWITEMSTRUCT*)lp;
        if (dis->CtlType != ODT_BUTTON) break;
        int id = (int)dis->CtlID;
        if (id != 1 && id != 2 && id != 3 && id != kPreview) break;
        HDC dc = dis->hDC;
        RECT rc = dis->rcItem;
        bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        bool hover = GetPropA(dis->hwndItem, "hov") != nullptr;
        char text[128] = {0};
        GetWindowTextA(dis->hwndItem, text, 128);
        COLORREF fill, border, textc;
        if (id == 1) {   // primary accent
            fill = pressed ? RGB(0x1E, 0x40, 0xAF) : (hover ? CLR_ACCENT2 : CLR_ACCENT);
            border = fill;
            textc = RGB(0xFF, 0xFF, 0xFF);
        } else if (id == 2) {   // danger outline
            fill = pressed ? RGB(0xFE, 0xE2, 0xE2) : (hover ? RGB(0xFE, 0xF2, 0xF2) : CLR_CARD);
            border = RGB(0xFC, 0xA5, 0xA5);
            textc = RGB(0xB9, 0x1C, 0x1C);
        } else {   // accent outline
            fill = pressed ? RGB(0xE3, 0xEC, 0xFE) : (hover ? RGB(0xEF, 0xF4, 0xFF) : CLR_CARD);
            border = CLR_ACCENT;
            textc = CLR_ACCENT2;
        }
        FillRect(dc, &rc, id == 2 ? g_bg : g_white);   // stop button sits on the canvas
        Gdiplus::Graphics g(dc);
        if (id == 1 && !pressed) {   // soft lift under the primary action
            RECT sh = rc;
            OffsetRect(&sh, 0, 1);
            gdip_round_rect(g, sh, 10, true, RGB(0xBF, 0xC8, 0xD6), 0);
            rc.bottom -= 1;
        }
        gdip_round_rect(g, rc, 10, true, fill, 0);
        gdip_round_rect(g, rc, 10, false, border, 1);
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
        if ((HWND)lp == g_log_view) {   // read-only log viewer inside the soft well
            SetTextColor((HDC)wp, RGB(0x33, 0x41, 0x55));
            SetBkColor((HDC)wp, CLR_SOFT);
            return (LRESULT)g_soft;
        }
        SetTextColor((HDC)wp, CLR_MUTED);
        SetBkColor((HDC)wp, CLR_BG);
        return (LRESULT)g_bg;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, CLR_TEXT);
        SetBkColor((HDC)wp, CLR_CARD);
        return (LRESULT)g_white;
    case WM_CTLCOLORBTN:
        SetTextColor((HDC)wp, CLR_TEXT);
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)g_white;
    case WM_COMMAND:
        if (LOWORD(wp) == 1 && HIWORD(wp) == BN_CLICKED) action_open_pair(hwnd);
        if (LOWORD(wp) == 2 && HIWORD(wp) == BN_CLICKED) action_stop_all(hwnd);
        if (LOWORD(wp) == 3 && HIWORD(wp) == BN_CLICKED) action_open_logs_folder();
        if (LOWORD(wp) == kPreview && HIWORD(wp) == BN_CLICKED) entry_preview::open(hwnd);
        return 0;
    case WM_TIMER:
        if (wp == 1) {
            Status before;
            EnterCriticalSection(&g_st_lock);
            before = g_st;
            LeaveCriticalSection(&g_st_lock);
            refresh_status();
            Status after;
            EnterCriticalSection(&g_st_lock);
            after = g_st;
            LeaveCriticalSection(&g_st_lock);
            // 状态没变化就不重绘 -> 彻底消除每秒闪烁
            bool changed = before.ppro8_running != after.ppro8_running ||
                           before.p8_dir != after.p8_dir || before.session != after.session ||
                           before.locators != after.locators || before.engines != after.engines ||
                           before.gateway != after.gateway;
            if (changed) {
                RECT st_rc{16, 264, 544, 472};
                InvalidateRect(hwnd, &st_rc, FALSE);
            }
            refresh_logs();
        }
        if (wp == 3) {
            KillTimer(hwnd, 3);
            action_open_pair(hwnd);
        }
        if (wp == 4) {
            KillTimer(hwnd, 4);
            action_stop_all(hwnd);
        }
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    g_hinst = hInst;
    InitializeCriticalSection(&g_st_lock);
    WSAStartup(MAKEWORD(2, 2), nullptr);

    g_font = CreateFontA(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                         "Segoe UI");
    g_font_bold = CreateFontA(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_small = CreateFontA(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_title = CreateFontA(-22, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_font_mono = CreateFontA(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              FIXED_PITCH | FF_MODERN, "Consolas");
    g_font_caps = CreateFontA(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                              "Segoe UI");
    g_bg = CreateSolidBrush(CLR_BG);
    g_white = CreateSolidBrush(CLR_CARD);
    g_soft = CreateSolidBrush(CLR_SOFT);
    Gdiplus::GdiplusStartupInput gdip_in;
    Gdiplus::GdiplusStartup(&g_gdip, &gdip_in, nullptr);

    WNDCLASSA wc{};
    wc.lpfnWndProc = main_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = g_bg;
    wc.lpszClassName = "AutoOrderPanelWnd";
    RegisterClassA(&wc);

    RECT rc{0, 0, 560, 860};
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "Imbalance Auto Order v1.9 - Control Panel",
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, 0, 0,
                                rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, hInst,
                                nullptr);
    RECT wr;
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wr, 0);
    SetWindowPos(hwnd, nullptr, (wr.right - (rc.right - rc.left)) / 2,
                 (wr.bottom - (rc.bottom - rc.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(hwnd, nShow);

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0)) {
        if (entry_preview::handle_message(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (g_gdip) Gdiplus::GdiplusShutdown(g_gdip);
    WSACleanup();
    return 0;
}



