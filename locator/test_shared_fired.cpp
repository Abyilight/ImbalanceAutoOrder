#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS
#include "imbalance_order.cpp"

// Child exit codes report queue publication; no gateway or engine threads are started.
static int child(const char* directory, const char* event_name, const char* symbol) {
    g_cfg.engine_id = "sim_shared_" + std::to_string(GetCurrentProcessId()) +
                      "_" + std::to_string(GetTickCount64());
    if (!initialize_shared_fired(directory)) return 12;
    HANDLE event = OpenEventA(SYNCHRONIZE, FALSE, event_name);
    if (!event) return 13;
    const bool ready = WaitForSingleObject(event, 10000) == WAIT_OBJECT_0;
    CloseHandle(event);
    if (!ready) return 14;

    OrderRequest order, popped;
    order.symbol = symbol;
    const auto result = g_app.queue.push_persisted(order);
    const bool published = g_app.queue.pop(popped);
    if (result == QueuePushResult::queued && published && popped.symbol == symbol) return 10;
    if (result == QueuePushResult::duplicate && !published) return 11;
    return 15;
}

static HANDLE start_child(const std::string& exe, const std::string& directory,
                          const std::string& event_name, const char* symbol) {
    std::string command = "\"" + exe + "\" child \"" + directory +
                          "\" " + event_name + " " + symbol;
    STARTUPINFOA start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, nullptr, &start, &process)) return nullptr;
    CloseHandle(process.hThread);
    return process.hProcess;
}

static DWORD finish(HANDLE process) {
    if (!process) return 99;
    DWORD code = 99;
    if (WaitForSingleObject(process, 15000) == WAIT_OBJECT_0) GetExitCodeProcess(process, &code);
    CloseHandle(process);
    return code;
}

int main(int argc, char** argv) {
    if (argc == 5 && strcmp(argv[1], "child") == 0)
        return child(std::string(argv[2]).append("\\").c_str(), argv[3], argv[4]);
    if (argc != 1) return 1;
    char path[MAX_PATH];
    const DWORD size = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (!size || size >= MAX_PATH) return 1;
    const std::string exe(path, size);
    const size_t slash = exe.find_last_of('\\');
    if (slash == std::string::npos) return 1;
    const std::string key = "sim_claims_" + std::to_string(GetCurrentProcessId()) +
                            "_" + std::to_string(GetTickCount64());
    const std::string directory = exe.substr(0, slash + 1) + key;
    const std::string event_name = "Local\\" + key;
    if (!CreateDirectoryA(directory.c_str(), nullptr)) return 1;
    FILE* legacy = nullptr;
    if (fopen_s(&legacy, (directory + "\\fired_legacy.txt").c_str(), "wb") != 0 || !legacy)
        return 1;
    const bool legacy_written = fprintf(legacy, "%s\nLEGACY.NQ\n", today_str().c_str()) > 0;
    if (fclose(legacy) != 0 || !legacy_written) return 1;

    HANDLE event = CreateEventA(nullptr, TRUE, FALSE, event_name.c_str());
    if (!event) return 1;
    HANDLE first = start_child(exe, directory, event_name, "PAIR.NQ");
    HANDLE second = start_child(exe, directory, event_name, "pair.nq");
    SetEvent(event);
    const DWORD a = finish(first), b = finish(second);
    const bool one = (a == 10 && b == 11) || (a == 11 && b == 10);
    const bool restart = finish(start_child(exe, directory, event_name, "PAIR.NQ")) == 11;
    const bool imported = finish(start_child(exe, directory, event_name, "LEGACY.NQ")) == 11;
    const bool different = finish(start_child(exe, directory, event_name, "OTHER.NQ")) == 10;
    CloseHandle(event);

    g_shared_fired_root = directory + "\\missing\\order_claims";
    MpQueue queue;
    OrderRequest order, popped;
    order.symbol = "IOFAIL.NQ";
    const bool failed_closed = queue.push_persisted(order) == QueuePushResult::persistence_error &&
                               !queue.pop(popped) && g_persistence_failed.load();
    std::printf("%s shared claim (children %lu, %lu)\n", one ? "PASS" : "FAIL", a, b);
    std::printf("%s claim survives process exit\n", restart ? "PASS" : "FAIL");
    std::printf("%s old per-engine records imported\n", imported ? "PASS" : "FAIL");
    std::printf("%s different symbol stays eligible\n", different ? "PASS" : "FAIL");
    std::printf("%s unavailable shared state blocks enqueue\n", failed_closed ? "PASS" : "FAIL");
    return one && restart && imported && different && failed_closed ? 0 : 1;
}
