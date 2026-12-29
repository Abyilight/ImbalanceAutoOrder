#include "autotrade_config.cpp"

int main() {
    const std::string previous = "09:28:01.560 engine start pid=20256 id=w3\r\n"
                                 "09:28:02.000 wl-clip: source ready locator_pid=12\r\n";
    const std::string current = previous + "09:28:34.832 engine start pid=45892 id=w3\r\n";
    const std::string failed = current + "09:28:35.367 wl-clip: source unavailable; ordering blocked "
                                        "locator_pid=29784 reason=copy did not change clipboard sequence\r\n";
    const std::string recovered = failed + "09:28:36.367 wl-clip: source ready locator_pid=29784\r\n";
    const std::string unsupported = failed + "09:28:46.733 wl-clip: source unavailable; ordering blocked "
                                          "locator_pid=29784 reason=clipboard has an unsupported format; existing data was left alone\r\n";
    const bool log_status_ok =
        std::strcmp(locator_status_from_log(previous, 45892), kLocatorUnknown) == 0 &&
        std::strcmp(locator_status_from_log(current, 45892), "Locator: waiting for a verified copy.") == 0 &&
        std::strcmp(locator_status_from_log(current, 20256), kLocatorUnknown) == 0 &&
        std::strcmp(locator_status_from_log(failed, 45892), "Locator did not update the clipboard; orders blocked.") == 0 &&
        std::strcmp(locator_status_from_log(unsupported, 45892), "Unsupported clipboard format; orders blocked.") == 0 &&
        std::strcmp(locator_status_from_log(recovered, 45892), "Locator: last copy verified. Not an order confirmation.") == 0 &&
        std::strcmp(locator_status_from_log(recovered + "09:29:34.334 stop signal received, exiting\r\n", 45892), kLocatorUnknown) == 0 &&
        std::strcmp(locator_status_from_log(failed + "09:28:46.733 wl-clip: source ready ", 45892),
                    "Locator did not update the clipboard; orders blocked.") == 0;
    std::printf("%s Locator status reflects only complete events in the current process run\n",
                log_status_ok ? "PASS" : "FAIL");
    if (!log_status_ok) return 1;

    const std::string mem_ready = current + "09:28:35.012 wl-mem: source ready locator_pid=29784 version=2 "
                                            "symbols=3 rows=3 read_us=180 added=ABC.NQ removed=-\r\n";
    const std::string mem_wrong_build = current + "09:28:35.012 wl-mem: source unavailable; ordering blocked "
                                                  "locator_pid=29784 reason=Locator build is not the verified Axiom 0.54 image\r\n";
    const std::string mem_no_access = current + "09:28:35.012 wl-mem: source unavailable; ordering blocked "
                                                "locator_pid=29784 reason=cannot open the Locator process for reading (run at the Locator's integrity level)\r\n";
    const std::string mem_lost = mem_ready + "09:28:40.100 wl-mem: source unavailable; ordering blocked "
                                             "locator_pid=29784 reason=Locator process exited\r\n";
    const bool mem_status_ok =
        std::strcmp(locator_status_from_log(mem_ready, 45892), "Locator: list read verified (memory). Not an order confirmation.") == 0 &&
        std::strcmp(locator_status_from_log(mem_wrong_build, 45892), "Locator build not supported for direct reading; orders blocked.") == 0 &&
        std::strcmp(locator_status_from_log(mem_no_access, 45892), "Cannot read the Locator (run as administrator); orders blocked.") == 0 &&
        std::strcmp(locator_status_from_log(mem_lost, 45892), "Locator list read failed; orders blocked. See engine log.") == 0 &&
        std::strcmp(locator_status_from_log(mem_ready, 20256), kLocatorUnknown) == 0;
    std::printf("%s Locator status reports the memory list source\n", mem_status_ok ? "PASS" : "FAIL");
    if (!mem_status_ok) return 1;

    g_engine_id = "close_test";
    g_instance = static_cast<int>(GetCurrentProcessId());
    if (GetFileAttributesA(ini_path().c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
    ini_set("open_preset", "0");
    ini_set("close_preset", "1");
    load_settings();
    const bool close_only_restored = !g_ck_open && g_ck_close;
    const bool removed = DeleteFileA(ini_path().c_str()) != FALSE;
    std::printf("%s close-only preset is restored from the settings file\n",
                close_only_restored && removed ? "PASS" : "FAIL");
    if (!close_only_restored || !removed) return 1;

    HANDLE mutex = CreateMutexA(nullptr, FALSE, mutex_name().c_str());
    if (!mutex) return 1;
    WNDCLASSA wc{};
    wc.lpfnWndProc = main_proc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "TestConfigClose";
    if (!RegisterClassA(&wc)) return 1;
    HWND hwnd = CreateWindowA("TestConfigClose", "", 0, 0, 0, 1, 1,
                              nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return 1;
    g_engine_flatten_known = true;
    g_engine_flatten = true;
    g_ck_flatten = false;
    SendMessageA(hwnd, WM_CLOSE, 0, 0);
    bool ok = !IsWindow(hwnd) &&
              GetFileAttributesA(stop_path().c_str()) == INVALID_FILE_ATTRIBUTES;
    CloseHandle(mutex);
    hwnd = CreateWindowA("TestConfigClose", "", 0, 0, 0, 1, 1,
                         nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return 1;
    g_ck_open = g_ck_close = false;
    start_engine(hwnd);
    const bool no_preset_blocked = edit_text(g_status) ==
        "Select Opening auction or Closing auction before starting.";
    std::printf("%s Start requires a selected auction preset\n", no_preset_blocked ? "PASS" : "FAIL");
    g_engine_flatten_known = false;
    SendMessageA(hwnd, WM_CLOSE, 0, 0);
    ok = ok && no_preset_blocked && !IsWindow(hwnd) &&
         GetFileAttributesA(stop_path().c_str()) == INVALID_FILE_ATTRIBUTES;
    std::string exe = exe_dir() + "imbalance_order.exe";
    std::string command = "\"" + exe +
        "\" --headless --engine-id close_test --gateway 127.0.0.1:18080"
        " --udp-port 0 --no-papiorder";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exe.c_str(), &command[0], nullptr, nullptr, FALSE, 0,
                        nullptr, exe_dir().c_str(), &si, &pi)) return 1;
    CloseHandle(pi.hThread);
    for (int i = 0; i < 100 && !find_engine_pid(); ++i) Sleep(50);
    hwnd = CreateWindowA("TestConfigClose", "", 0, 0, 0, 1, 1,
                         nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd || !find_engine_pid()) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        return 1;
    }
    g_engine_flatten_known = true;
    g_engine_flatten = false;
    g_engine_pid = find_engine_pid();
    g_ck_flatten = true;
    SendMessageA(hwnd, WM_CLOSE, 0, 0);
    ok = ok && !IsWindow(hwnd) && WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0;
    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    std::printf("%s close respects launch-time flatten state\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
