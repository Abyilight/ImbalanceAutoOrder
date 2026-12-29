#include "autotrade_launcher.cpp"

int main() {
    std::string dir = exe_dir();
    std::string exe = dir + "imbalance_order.exe";
    std::string command = "\"" + exe +
        "\" --headless --engine-id stop_test --gateway 127.0.0.1:18080"
        " --udp-port 0 --no-papiorder";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exe.c_str(), &command[0], nullptr, nullptr, FALSE, 0,
                        nullptr, dir.c_str(), &si, &pi)) {
        std::puts("FAIL start engine");
        return 1;
    }
    CloseHandle(pi.hThread);
    std::string pidfile = dir + "engine_stop_test.pid";
    for (int i = 0; i < 100 && !file_exists(pidfile); ++i) Sleep(50);
    if (!file_exists(pidfile)) {
        std::puts("FAIL engine did not publish PID");
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        return 1;
    }
    int stopped = 0, forced = 0, failures = 0;
    bool ok = stop_local_engines(stopped, forced, failures) &&
              stopped == 1 && forced == 0 && failures == 0 &&
              WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0;
    if (!ok) {
        std::printf("FAIL stop: stopped=%d forced=%d errors=%d\n", stopped, forced, failures);
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    } else std::puts("PASS graceful stop");
    CloseHandle(pi.hProcess);
    std::string bad_pid = dir + "engine_invalid_test.pid";
    FILE* f = nullptr;
    if (fopen_s(&f, bad_pid.c_str(), "w") != 0 || !f) return 1;
    std::fputs("invalid", f);
    if (fclose(f) != 0) return 1;
    bool rejected = !stop_local_engines(stopped, forced, failures) && failures > 0;
    DeleteFileA(bad_pid.c_str());
    std::printf("%s invalid PID is reported\n", rejected ? "PASS" : "FAIL");
    ok = ok && rejected;
    return ok ? 0 : 1;
}
