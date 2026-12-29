// Isolated allocation race: no GUI, live process inspection, or gateway.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

// Keep the simulated engine and settings mutexes out of the live namespace.
static std::string private_name(const char* name) {
    const auto* last = std::strrchr(name, '\\');
    return "Local\\sim_pair_" + std::to_string(GetCurrentProcessId()) + "_" +
           (last ? last + 1 : name);
}
static HANDLE create_test_mutex(LPSECURITY_ATTRIBUTES a, BOOL own, const char* name) {
    const auto key = private_name(name);
    return CreateMutexA(a, own, key.c_str());
}
static HANDLE open_test_mutex(DWORD access, BOOL inherit, const char* name) {
    const auto key = private_name(name);
    return OpenMutexA(access, inherit, key.c_str());
}
#define CreateMutexA create_test_mutex
#define OpenMutexA open_test_mutex
#include "strategy_pair.h"
#undef OpenMutexA
#undef CreateMutexA

int main() {
    using namespace strategy_pair;
    char base[MAX_PATH]{};
    if (!GetModuleFileNameA(nullptr, base, MAX_PATH) || !std::strrchr(base, '\\')) return 1;
    std::strrchr(base, '\\')[1] = 0;
    const std::string dir = std::string(base) + "sim_pairs_" + std::to_string(GetCurrentProcessId()) +
                            "_" + std::to_string(GetTickCount64()) + "\\";
    if (!CreateDirectoryA(dir.c_str(), nullptr)) return 1;
    if (reserve_number(dir + "missing\\") != 0) return 1;
    const auto settings = claim(settings_mutex("w2"));
    const auto engine = claim(engine_mutex("w4"));
    if (!settings || !engine || claim(settings_mutex("w2"))) return 1;
    if (reserve_number(dir) != 1 || reserve_number(dir) != 3) return 1;
    std::puts("PASS missing directory blocked, unsaved pairs and occupied IDs skipped");

    constexpr int workers = 8, per_worker = 16;
    Handle ready(CreateEventA(nullptr, TRUE, FALSE, nullptr));
    if (!ready) return 1;
    std::vector<int> ids(workers * per_worker);
    std::vector<std::thread> threads;
    for (int i = 0; i < workers; ++i) {
        threads.emplace_back([&, i] {
            if (WaitForSingleObject(ready.get(), 5000) != WAIT_OBJECT_0) return;
            for (int j = 0; j < per_worker; ++j)
                ids[i * per_worker + j] = reserve_number(dir);
        });
    }
    SetEvent(ready.get());
    for (auto& thread : threads) thread.join();
    std::sort(ids.begin(), ids.end());
    for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
        if (ids[i] != 5 + i) {
            std::printf("FAIL expected %d got %d\n", 5 + i, ids[i]);
            return 1;
        }
    }
    std::puts("PASS 128 simultaneous reservations are unique including 100 and higher");
    if (bind_locator(GetCurrentProcessId(), creation_stamp(GetCurrentProcess()))) return 1;
    std::puts("PASS a matching PID and creation time alone do not qualify a non-Locator");
    return 0;
}
