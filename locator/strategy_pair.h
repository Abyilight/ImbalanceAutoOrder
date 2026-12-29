#pragma once

#include <windows.h>
#include <climits>
#include <cwchar>
#include <memory>
#include <string>

namespace strategy_pair {

struct Close {
    void operator()(HANDLE h) const { CloseHandle(h); }
};
using Handle = std::unique_ptr<void, Close>;

inline std::string engine_id(int number) { return "w" + std::to_string(number); }
inline std::string engine_mutex(const std::string& id) {
    return "ImbalanceAutoOrderEngineMutex_" + id;
}
inline std::string settings_mutex(const std::string& id) {
    return "Local\\ImbalanceAutoOrderSettings_" + id;
}

// Existence, not ownership by a particular thread, is the lifetime guard.
inline Handle claim(const std::string& name) {
    Handle h(CreateMutexA(nullptr, FALSE, name.c_str()));
    if (!h || GetLastError() == ERROR_ALREADY_EXISTS) return {};
    return h;
}

// Called before starting the Locator. CREATE_NEW wins even if two panels
// open pairs concurrently and neither settings window has saved anything.
inline int reserve_number(const std::string& dir) {
    for (int n = 1; n < INT_MAX; ++n) {
        const auto ini = dir + "autotrade_" + std::to_string(n) + ".ini";
        if (GetFileAttributesA(ini.c_str()) != INVALID_FILE_ATTRIBUTES) continue;
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return 0;
        const auto id = engine_id(n);
        bool busy = false;
        for (const auto& name : {settings_mutex(id), engine_mutex(id)}) {
            Handle in_use(OpenMutexA(SYNCHRONIZE, FALSE, name.c_str()));
            if (in_use) { busy = true; break; }
            if (GetLastError() != ERROR_FILE_NOT_FOUND) return 0;
        }
        if (busy) continue;
        HANDLE file = CreateFileA(ini.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) return CloseHandle(file) ? n : 0;
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return 0;
    }
    return 0;
}

inline std::string creation_stamp(HANDLE process) {
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process, &creation, &exit, &kernel, &user)) return {};
    return std::to_string((static_cast<ULONGLONG>(creation.dwHighDateTime) << 32) |
                          creation.dwLowDateTime);
}

// Keep the original process object alive. Never follow a replacement process
// just because Windows has assigned it the same numeric PID.
inline Handle bind_locator(DWORD pid, const std::string& expected_creation) {
    Handle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) return {};
    wchar_t path[32768];
    DWORD length = _countof(path);
    if (!QueryFullProcessImageNameW(process.get(), 0, path, &length)) return {};
    const auto* name = std::wcsrchr(path, L'\\');
    if (!name || _wcsicmp(name + 1, L"ImbalanceLocator.exe") != 0) return {};
    const auto actual = creation_stamp(process.get());
    if (actual.empty() || (!expected_creation.empty() && expected_creation != actual) ||
        WaitForSingleObject(process.get(), 0) != WAIT_TIMEOUT) return {};
    return process;
}

} // namespace strategy_pair
