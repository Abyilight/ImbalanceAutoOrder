// Run in a clean scratch directory. Hidden panel; capture launch parameters
// in-process without inspecting a real listener or starting any executable.
#include "gateway_listener.h"
#include <shellapi.h>
#include <string>

namespace gateway_listener {
static State fake_listener(unsigned short port, bool require_owner) {
    return port == 18080 && !require_owner ? State::listening : State::absent;
}
}
static std::string parameters;
static BOOL WINAPI capture_launch(SHELLEXECUTEINFOA* info) {
    parameters = info->lpParameters;
    return FALSE;
}
static int menus = 0, items = 0;
static UINT first_item = 0;
static BOOL WINAPI capture_menu(HMENU menu, UINT, int, int, int, HWND, const RECT*) {
    ++menus;
    items = GetMenuItemCount(menu);
    first_item = GetMenuItemID(menu, 0);
    return FALSE;
}
#define check_loopback fake_listener
#define ShellExecuteExA capture_launch
#define TrackPopupMenu capture_menu
#include "autotrade_config.cpp"
#undef TrackPopupMenu
#undef ShellExecuteExA
#undef check_loopback

#define CHECK(expr) do { if (!(expr)) { std::printf("FAIL line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static bool shown(HWND h) {
    return (GetWindowLongA(h, GWL_STYLE) & WS_VISIBLE) != 0;
}

static int test_log_reader() {
    const auto logs = exe_dir() + "logs";
    CHECK(CreateDirectoryA(logs.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);
    const auto path = logs + "\\order_engine_" + g_engine_id + ".log";
    CHECK(GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES);
    begin_locator_log();
    FILE* writer = _fsopen(path.c_str(), "ab", _SH_DENYWR);
    CHECK(writer);
    const auto append = [writer](const std::string& s) {
        return std::fwrite(s.data(), 1, s.size(), writer) == s.size() && !std::fflush(writer);
    };
    const std::string start = "10:00:00.000 engine start pid=99 id=mock\r\n";
    const std::string ready = "10:00:01.100 wl-mem: source ready locator_pid=77\r\n";
    const std::string halt = "10:00:02.000 ERROR entry-api-v1: new entries halted for this run: invalid shares";
    std::string burst;
    for (int n = 0; n < 2000; ++n) burst += "10:00:01.500 rt-order: scan=2 fired=0\r\n";
    CHECK(append(start + ready + burst + halt + "\r"));
    CHECK(std::strstr(read_locator_status(99), "verified (memory)"));
    CHECK(append("\n" + burst + ready));
    CHECK(std::strstr(read_locator_status(99), "Algorithm halted"));
    CHECK(append(burst + ready));
    CHECK(std::strstr(read_locator_status(99), "Algorithm halted"));
    CHECK(read_locator_status(100) == kLocatorUnknown);
    CHECK(std::strstr(read_locator_status(99), "Algorithm halted"));
    // The next engine can receive the same numeric PID as a previous one.
    begin_locator_log();
    CHECK(read_locator_status(99) == kLocatorUnknown);
    CHECK(append(start + ready));
    CHECK(std::strstr(read_locator_status(99), "verified (memory)"));
    CHECK(append(halt + "\n10:00:03.000 stop signal received, exiting\r\n"));
    CHECK(read_locator_status(99) == kLocatorUnknown);
    CHECK(append(start + halt + "\n" + start + ready));
    CHECK(std::strstr(read_locator_status(99), "verified (memory)"));
    CHECK(!std::fclose(writer));
    std::puts("PASS: halt survives long log and new reads; split line, PID, restart and stop isolation");
    return 0;
}

int main() {
    using namespace entry_preview;
    CHECK(sample_cents("0.01") == 1 && sample_cents("2.1") == 210);
    CHECK(sample_cents("999999999.99") == 99999999999LL);
    CHECK(usd(99999999999LL) == "$999,999,999.99");
    for (const auto* bad : {"", "0", "0.00", "-1", "1.", "9..1", "2.345", "2e1", "1000000000", " 1"})
        CHECK(!sample_cents(bad));
    std::puts("PASS: exact cents, precision and bounds");

    g_hinst = GetModuleHandleA(nullptr);
    g_instance = (int)GetCurrentProcessId();
    g_engine_id = "ui_test_" + std::to_string(g_instance);
    CHECK(GetFileAttributesA(ini_path().c_str()) == INVALID_FILE_ATTRIBUTES);
    CHECK(!test_log_reader());
    WNDCLASSA wc{};
    wc.hInstance = g_hinst;
    wc.lpfnWndProc = main_proc;
    wc.lpszClassName = "EntrySettingsTest";
    CHECK(RegisterClassA(&wc));
    HWND host = CreateWindowA(wc.lpszClassName, "", 0, 0, 0, 500, 572, nullptr, nullptr, g_hinst, nullptr);
    CHECK(host && !g_use_algo && g_algo_check && shown(g_algo_check) && shown(g_shares));
    CHECK(GetDlgItem(host, kPreview) && IsWindowEnabled(g_start_btn));
    set_edit(g_shares, "73");
    auto click = [](HWND h) { SendMessageA(h, BM_CLICK, 0, 0); };
    {
        strategy_pair::Handle running(CreateMutexA(nullptr, FALSE, mutex_name().c_str()));
        CHECK(running);
        click(g_algo_check);
        CHECK(!g_use_algo && shown(g_shares));
    }
    click(g_algo_check);
    CHECK(g_use_algo && !shown(g_shares) && !shown(g_shares_label));
    CHECK(edit_text(g_start_btn) == "Start Algorithm");
    CHECK(!!IsWindowEnabled(g_start_btn) == entry::installed.configured());
    const int route = g_route_index;
    SendMessageA(host, WM_LBUTTONDOWN, 0, MAKELPARAM(233, 176));
    CHECK(menus == (entry::installed.configured() ? 1 : 0));
    if (menus) CHECK(items == 1 && first_item == 100 + kLocatorLimitDay);
    SendMessageA(host, WM_COMMAND, 101, 0);
    CHECK(g_route_index == route && selected_route_index() == -1);
    if (!entry::installed.configured()) {
        const auto status = edit_text(g_status);
        SendMessageA(host, WM_COMMAND, 100 + kLocatorLimitDay, 0);
        CHECK(g_route_index == route && selected_route_index() == -1);
        SendMessageA(host, WM_COMMAND, 2, (LPARAM)g_start_btn);
        CHECK(status == edit_text(g_status) && !g_engine_process);
    }
    std::puts("PASS: visible mode, running-engine lock, fixed shares hidden, start and route gating");

    click(GetDlgItem(host, kPreview));
    const HWND preview = window;
    CHECK(preview && GetWindow(preview, GW_OWNER) == host && IsWindowEnabled(host));
    CHECK(result.installed == entry::installed.configured());
    auto choose = [&](int id, int index) {
        SendDlgItemMessageA(preview, id, CB_SETCURSEL, index, 0);
        SendMessageA(preview, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), (LPARAM)GetDlgItem(preview, id));
    };
    if (result.installed) {
        CHECK(!shown(GetDlgItem(preview, budget_id)) && !shown(GetDlgItem(preview, count_id)));
        CHECK(result.market.remaining_cents == entry::installed.run_budget_cents);
        choose(model_id, 0);
        CHECK(!result.installed);
    }
    CHECK(shown(GetDlgItem(preview, budget_id)) && shown(GetDlgItem(preview, count_id)));
    const auto& picks = result.plan.decisions;
    CHECK(!result.plan.error && picks.size() == 2);
    CHECK(picks[0].row == 1 && picks[0].shares == 2 && picks[0].cost_cents == 5000);
    CHECK(picks[1].row == 0 && picks[1].shares == 5 && picks[1].cost_cents == 5000);
    choose(count_id, 0);
    CHECK(picks.size() == 1 && picks[0].row == 1 && picks[0].shares == 4);
    choose(count_id, 2);
    CHECK(picks.size() == 3 && picks[0].shares == 1 && picks[1].shares == 3 && picks[2].shares == 8);
    const HWND budget = GetDlgItem(preview, budget_id);
    set_edit(budget, "30.01");
    CHECK(picks.size() == 2 && picks[0].row == 0 && picks[0].shares == 1 && picks[1].shares == 2);
    set_edit(budget, "0.01");
    CHECK(!result.plan.error && picks.empty());
    for (const auto* bad : {"", "0", "-1", "12.345", "abc", "1234567890123456789012345678901234"}) {
        set_edit(budget, bad);
        CHECK(result.plan.error && picks.empty());
    }
    click(GetDlgItem(preview, reset_id));
    CHECK(!result.plan.error && result.slots == 2 && result.market.remaining_cents == 10000 && picks.size() == 2);
    std::puts("PASS: sample selection, dollar sizing, Top 1/2/3, too small, invalid, reset");
    click(GetDlgItem(host, kPreview));
    CHECK(window == preview);
    CHECK(result.installed == entry::installed.configured());
    MSG other{host, WM_KEYDOWN, VK_ESCAPE};
    CHECK(!handle_message(other));
    click(GetDlgItem(preview, IDCANCEL));
    CHECK(!window && IsWindow(host) && g_use_algo && !shown(g_shares));
    click(g_algo_check);
    CHECK(!g_use_algo && shown(g_shares) && shown(g_shares_label) && edit_text(g_shares) == "73");
    CHECK(IsWindowEnabled(g_start_btn) && edit_text(g_start_btn) == "Start Auto Order");
    click(GetDlgItem(host, kPreview));
    CHECK(window && !result.installed && !g_use_algo && shown(g_shares));
    CHECK(!g_engine_process && g_route_index == route);
    CHECK(GetFileAttributesA(ini_path().c_str()) == INVALID_FILE_ATTRIBUTES);
    MSG escape{GetDlgItem(window, budget_id), WM_KEYDOWN, VK_ESCAPE};
    CHECK(handle_message(escape) && !window && IsWindow(host) && parameters.empty());
    std::puts("PASS: single modeless preview, Escape, unchanged manual settings, no INI or engine");

    // Simulate a bound pair in this process. Both launch and listener APIs
    // above are stubs, even in a fixture with an installed strategy.
    g_pair_pid = GetCurrentProcessId();
    g_pair_window = host;
    g_locator_process.reset(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_pair_pid));
    CHECK(g_locator_process);
    g_pair_created = strategy_pair::creation_stamp(g_locator_process.get());
    CHECK(!g_pair_created.empty());
    g_ck_open = true;
    ini_set("gateway_port", "18080");
    // An identical manual DAY route is not an explicit algorithm selection.
    SendMessageA(host, WM_COMMAND, 100 + kLocatorLimitDay, 0);
    CHECK(selected_route_index() == kLocatorLimitDay);
    click(g_algo_check);
    CHECK(selected_route_index() == -1);
    click(g_start_btn);
    CHECK(parameters.empty());
    click(g_algo_check);
    const int manual = 1;
    SendMessageA(host, WM_COMMAND, 100 + manual, 0);
    CHECK(ini_get("route_index", "") == std::to_string(manual));
    click(g_algo_check);
    click(g_start_btn);
    CHECK(parameters.empty());
    SendMessageA(host, WM_COMMAND, 100 + kLocatorLimitDay, 0);
    CHECK(selected_route_index() == (entry::installed.configured() ? kLocatorLimitDay : -1));
    CHECK(g_route_index == manual && ini_get("route_index", "") == std::to_string(manual));
    set_edit(g_shares, "");  // Hidden value must not overwrite manual settings.
    click(GetDlgItem(host, 4));  // Save Settings
    CHECK(ini_get("route_index", "") == std::to_string(manual) && ini_get("shares", "") == "73");
    const auto routed = [](int index) {
        const auto pair = " --route \"" + std::string(ROUTE_NAMES_BUY[index]) + "\" --short-route \"" +
                          ROUTE_NAMES_SELL[index] + "\"";
        return parameters.find(pair) != std::string::npos;
    };
    click(g_start_btn);
    CHECK(ini_get("route_index", "") == std::to_string(manual) && ini_get("shares", "") == "73");
    if (entry::installed.configured()) {
        CHECK(routed(kLocatorLimitDay));
        CHECK(parameters.find(" --shares " + entry::launch_token(entry::installed) + " ") != std::string::npos);
        CHECK(parameters.find(" --follow-created " + g_pair_created) != std::string::npos);
        CHECK(parameters.find(" --track") != std::string::npos);
        std::puts("PASS: registered strategy requires explicit route and supplies its token, not shares");
    } else {
        CHECK(parameters.empty());
        std::puts("PASS: no installed strategy cannot launch, even with a valid route and pair");
    }
    parameters.clear();
    click(g_algo_check);
    CHECK(selected_route_index() == manual);
    click(g_start_btn);
    CHECK(parameters.empty());
    set_edit(g_shares, "73");
    click(g_start_btn);
    CHECK(parameters.find(" --shares 73 ") != std::string::npos);
    CHECK(parameters.find("algo:") == std::string::npos && routed(manual));
    std::puts("PASS: algorithm route isolated from manual route, INI and both launch arguments");
    click(GetDlgItem(host, kPreview));
    CHECK(window);
    DestroyWindow(host);
    CHECK(!window);
    std::puts("PASS: manual mode still requires positive shares, preview closes with owner");
    return 0;
}
