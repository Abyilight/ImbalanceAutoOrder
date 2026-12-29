#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "Psapi.lib")
#pragma comment(lib, "Bcrypt.lib")

namespace {

constexpr wchar_t kLocatorPath[] =
    L"C:\\Program Files\\Ralota\\PPro8 Axiom\\ImbalanceLocator.exe";
constexpr char kExpectedSha256[] =
    "7FA640E5AB5CDE7C08F1A47564B138D3074D1769156C63C975DFAD5EBDF34B50";
constexpr uintptr_t kMainVtableRva = 0x67BB80;
constexpr uintptr_t kResultMapOffset = 0x650;
constexpr uintptr_t kResultCountOffset = 0x658;
constexpr uintptr_t kModelOwnerOffset = 0xE8;
constexpr uintptr_t kKnownRebuildLockOwnerOffset = 0x6E4;
constexpr uintptr_t kSortedMapOffset = 0x14A0;
constexpr uintptr_t kSortedCountOffset = 0x14A8;
constexpr uintptr_t kDisplayDataVtableRva = 0x820A88;
constexpr uint64_t kMaxScanBytes = 128ULL * 1024 * 1024;
constexpr uint64_t kMaxSymbols = 10000;
constexpr SIZE_T kReadChunkSize = 64 * 1024;
constexpr ULONGLONG kObservationWindowMs = 10000;
constexpr DWORD kObservationWaitMs = 250;
uint64_t gRemoteReadBytes = 0;
bool gReadLimitHit = false;

struct LocatorProcess {
    DWORD pid = 0;
    HANDLE handle = nullptr;
    uintptr_t moduleBase = 0;
};

struct ResultSnapshot {
    uintptr_t owner = 0;
    uintptr_t map = 0;
    uint64_t count = 0;
    std::vector<std::string> symbols;
};

bool read_exact(HANDLE process, uintptr_t address, void* output, SIZE_T size) {
    if (size > kMaxScanBytes - gRemoteReadBytes) {
        gReadLimitHit = true;
        return false;
    }
    gRemoteReadBytes += size;
    SIZE_T read = 0;
    return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address),
                             output, size, &read) &&
           read == size;
}

template <typename T>
bool read_value(HANDLE process, uintptr_t address, T& value) {
    return read_exact(process, address, &value, sizeof(value));
}

std::wstring process_image_path(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) {
        return {};
    }
    path.resize(size);
    return path;
}

bool hash_file_sha256(const wchar_t* path, std::string& hex, DWORD& error) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    HANDLE file = INVALID_HANDLE_VALUE;
    std::vector<UCHAR> hashObject;
    std::vector<UCHAR> digest;
    bool ok = false;

    NTSTATUS status = BCryptOpenAlgorithmProvider(
        &algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (status < 0) {
        error = static_cast<DWORD>(status);
        goto cleanup;
    }

    {
        ULONG objectLength = 0;
        ULONG hashLength = 0;
        ULONG returned = 0;
        status = BCryptGetProperty(
            algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength),
            &returned, 0);
        if (status < 0) {
            error = static_cast<DWORD>(status);
            goto cleanup;
        }
        status = BCryptGetProperty(
            algorithm, BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&hashLength), sizeof(hashLength),
            &returned, 0);
        if (status < 0 || hashLength != 32) {
            error = static_cast<DWORD>(status);
            goto cleanup;
        }
        hashObject.resize(objectLength);
        digest.resize(hashLength);
    }

    status = BCryptCreateHash(algorithm, &hash, hashObject.data(),
                              static_cast<ULONG>(hashObject.size()), nullptr, 0, 0);
    if (status < 0) {
        error = static_cast<DWORD>(status);
        goto cleanup;
    }

    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE |
                       FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        goto cleanup;
    }

    {
        std::array<UCHAR, 64 * 1024> buffer{};
        for (;;) {
            DWORD bytesRead = 0;
            if (!ReadFile(file, buffer.data(),
                          static_cast<DWORD>(buffer.size()), &bytesRead, nullptr)) {
                error = GetLastError();
                goto cleanup;
            }
            if (bytesRead == 0) break;
            status = BCryptHashData(hash, buffer.data(), bytesRead, 0);
            if (status < 0) {
                error = static_cast<DWORD>(status);
                goto cleanup;
            }
        }
    }

    status = BCryptFinishHash(hash, digest.data(),
                              static_cast<ULONG>(digest.size()), 0);
    if (status < 0) {
        error = static_cast<DWORD>(status);
        goto cleanup;
    }

    {
        static constexpr char digits[] = "0123456789ABCDEF";
        hex.clear();
        hex.reserve(digest.size() * 2);
        for (UCHAR byte : digest) {
            hex.push_back(digits[byte >> 4]);
            hex.push_back(digits[byte & 0x0F]);
        }
    }
    ok = true;

cleanup:
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}

bool find_locator_pid(DWORD& pid, std::string& error, DWORD requestedPid = 0) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        error = "CreateToolhelp32Snapshot failed (win32=" +
                std::to_string(code) + ")";
        return false;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot, &entry)) {
        const DWORD code = GetLastError();
        CloseHandle(snapshot);
        error = "Process32FirstW failed (win32=" + std::to_string(code) + ")";
        return false;
    }

    unsigned matches = 0;
    do {
        if ((!requestedPid || requestedPid == entry.th32ProcessID) &&
            _wcsicmp(entry.szExeFile, L"ImbalanceLocator.exe") == 0) {
            pid = entry.th32ProcessID;
            ++matches;
        }
    } while (Process32NextW(snapshot, &entry));
    const DWORD enumerationError = GetLastError();
    CloseHandle(snapshot);

    if (enumerationError != ERROR_NO_MORE_FILES) {
        error = "Process32NextW failed during enumeration (win32=" +
                std::to_string(enumerationError) + ")";
        return false;
    }
    if (matches == 0) {
        error = requestedPid ? "Requested PID is not a running ImbalanceLocator.exe"
                             : "ImbalanceLocator.exe is not running";
        return false;
    }
    if (matches != 1) {
        error = "Multiple Locator processes found; refusing ambiguous target";
        return false;
    }
    return true;
}

bool find_locator_module(HANDLE process, uintptr_t& base, std::string& error) {
    constexpr DWORD kMaxModuleListBytes = 16 * 1024 * 1024;
    std::vector<HMODULE> modules(256);
    DWORD needed = 0;
    if (!EnumProcessModulesEx(process, modules.data(),
                              static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                              &needed, LIST_MODULES_64BIT)) {
        error = "EnumProcessModulesEx failed";
        return false;
    }
    if (needed > kMaxModuleListBytes || needed % sizeof(HMODULE) != 0) {
        error = "Invalid module list size";
        return false;
    }
    if (needed > modules.size() * sizeof(HMODULE)) {
        modules.resize(needed / sizeof(HMODULE) + 1);
        if (!EnumProcessModulesEx(process, modules.data(),
                                  static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                                  &needed, LIST_MODULES_64BIT)) {
            error = "EnumProcessModulesEx retry failed";
            return false;
        }
        if (needed > kMaxModuleListBytes || needed % sizeof(HMODULE) != 0) {
            error = "Invalid module list size";
            return false;
        }
        if (needed > modules.size() * sizeof(HMODULE)) {
            error = "Module list grew during enumeration";
            return false;
        }
    }

    const size_t count = needed / sizeof(HMODULE);
    std::vector<wchar_t> path(32768);
    for (size_t i = 0; i < count; ++i) {
        DWORD length = GetModuleFileNameExW(process, modules[i], path.data(),
                                            static_cast<DWORD>(path.size()));
        if (length == 0 || length >= path.size()) continue;
        if (_wcsicmp(path.data(), kLocatorPath) == 0) {
            base = reinterpret_cast<uintptr_t>(modules[i]);
            return true;
        }
    }

    error = "Expected Locator module not found in target process";
    return false;
}

bool open_locator(LocatorProcess& locator, std::string& error, DWORD requestedPid = 0) {
    if (!find_locator_pid(locator.pid, error, requestedPid)) return false;

    locator.handle = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ,
                                 FALSE, locator.pid);
    if (!locator.handle) {
        const DWORD code = GetLastError();
        error = "Read-only OpenProcess failed (win32=" + std::to_string(code) +
                "); run probe at Locator integrity level";
        return false;
    }

    const std::wstring path = process_image_path(locator.handle);
    if (path.empty() || _wcsicmp(path.c_str(), kLocatorPath) != 0) {
        error = "Locator image path does not match the verified Axiom install";
        return false;
    }

    std::string actualHash;
    DWORD hashError = 0;
    if (!hash_file_sha256(path.c_str(), actualHash, hashError)) {
        error = "Could not hash Locator image (status=" +
                std::to_string(hashError) + ")";
        return false;
    }
    if (actualHash != kExpectedSha256) {
        error = "Unsupported Locator image hash; refusing unknown memory layout";
        return false;
    }

    if (!find_locator_module(locator.handle, locator.moduleBase, error)) return false;
    return true;
}

bool find_unique_main_object(HANDLE process, uintptr_t targetVtable,
                             uintptr_t& object, std::string& error) {
    std::array<BYTE, kReadChunkSize> buffer{};
    uint64_t scanned = 0;
    uintptr_t address = 0x10000;
    unsigned hits = 0;
    uintptr_t found = 0;
    constexpr uintptr_t kMaxAddress = 0x00007FFFFFFF0000ULL;

    while (address < kMaxAddress) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQueryEx(process, reinterpret_cast<LPCVOID>(address),
                           &mbi, sizeof(mbi)) == 0) {
            error = "VirtualQueryEx failed during bounded object lookup";
            return false;
        }

        const uintptr_t regionBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t regionEnd = regionBase + mbi.RegionSize;
        if (regionEnd <= address) {
            error = "Invalid memory region returned by VirtualQueryEx";
            return false;
        }

        const DWORD protection = mbi.Protect & 0xFF;
        const bool readablePrivate = mbi.State == MEM_COMMIT &&
            mbi.Type == MEM_PRIVATE &&
            (protection == PAGE_READWRITE || protection == PAGE_WRITECOPY) &&
            (mbi.Protect & PAGE_GUARD) == 0;

        if (readablePrivate && mbi.RegionSize != 0) {
            uintptr_t cursor = regionBase;
            while (cursor < regionEnd) {
                const uint64_t remainingBudget = kMaxScanBytes - scanned;
                if (remainingBudget == 0) {
                    error = "Object lookup exceeded its 128 MiB read budget";
                    return false;
                }
                const SIZE_T request = static_cast<SIZE_T>(
                    std::min<uint64_t>(
                        std::min<uint64_t>(buffer.size(), regionEnd - cursor),
                        remainingBudget));
                if (!read_exact(process, cursor, buffer.data(), request)) {
                    error = "ReadProcessMemory failed during bounded object lookup";
                    return false;
                }

                uintptr_t first = cursor + ((8 - (cursor & 7)) & 7);
                for (uintptr_t current = first;
                     current + sizeof(uintptr_t) <= cursor + request;
                     current += sizeof(uintptr_t)) {
                    uintptr_t value = 0;
                    std::memcpy(&value, buffer.data() + (current - cursor),
                                sizeof(value));
                    if (value == targetVtable) {
                        found = current;
                        if (++hits > 1) {
                            error = "Multiple Locator objects match the verified vtable";
                            return false;
                        }
                    }
                }

                cursor += request;
                scanned += request;
            }
        }

        address = regionEnd;
    }

    if (hits != 1) {
        error = "Could not uniquely locate the verified Locator object";
        return false;
    }
    object = found;
    return true;
}

bool read_tree_snapshot_at(HANDLE process, uintptr_t mapAddress,
                           uintptr_t countAddress, uintptr_t rowVtable,
                           ResultSnapshot& snapshot, std::string& error) {
    if (!read_value(process, mapAddress, snapshot.map) ||
        !read_value(process, countAddress, snapshot.count)) {
        error = "Could not read the verified result-map header";
        return false;
    }
    if (snapshot.map == 0 || snapshot.count > kMaxSymbols) {
        error = "Result-map pointer or entry count is outside validated bounds";
        return false;
    }

    std::array<BYTE, 32> head{};
    if (!read_exact(process, snapshot.map, head.data(), head.size())) {
        error = "Could not read result-map sentinel";
        return false;
    }
    if (head[25] != 1) {
        error = "Result-map sentinel marker is not valid";
        return false;
    }

    uintptr_t current = 0;
    std::memcpy(&current, head.data() + 8, sizeof(current));
    std::vector<uintptr_t> stack;
    std::unordered_set<uintptr_t> visited;
    snapshot.symbols.clear();
    snapshot.symbols.reserve(static_cast<size_t>(snapshot.count));

    while (current != snapshot.map || !stack.empty()) {
        while (current != snapshot.map) {
            if (current == 0 || !visited.insert(current).second ||
                visited.size() > snapshot.count) {
                error = "Invalid or cyclic result-map tree";
                return false;
            }
            std::array<BYTE, 80> node{};
            const SIZE_T nodeSize = rowVtable ? 0x48 : node.size();
            if (!read_exact(process, current, node.data(), nodeSize)) {
                error = "Could not read a result-map node";
                return false;
            }
            if (node[25] != 0) {
                error = "Unexpected sentinel inside result-map tree";
                return false;
            }
            stack.push_back(current);
            std::memcpy(&current, node.data(), sizeof(current));
        }

        if (stack.empty()) break;
        const uintptr_t nodeAddress = stack.back();
        stack.pop_back();
        std::array<BYTE, 80> node{};
        const SIZE_T nodeSize = rowVtable ? 0x48 : node.size();
        if (!read_exact(process, nodeAddress, node.data(), nodeSize)) {
            error = "Could not reread a result-map node";
            return false;
        }

        std::array<BYTE, 40> row{};
        const BYTE* key = node.data() + 0x20;
        if (rowVtable) {
            uintptr_t rowAddress = 0;
            std::memcpy(&rowAddress, node.data() + 0x40, sizeof(rowAddress));
            if (rowAddress == 0 ||
                !read_exact(process, rowAddress, row.data(), row.size())) {
                error = "Could not read a sorted-map display row";
                return false;
            }
            uintptr_t actualVtable = 0;
            std::memcpy(&actualVtable, row.data(), sizeof(actualVtable));
            if (actualVtable != rowVtable) {
                error = "Sorted-map display row has an unexpected vtable";
                return false;
            }
            key = row.data() + 8;
        }
        uint64_t length = 0;
        uint64_t capacity = 0;
        std::memcpy(&length, key + 0x10, sizeof(length));
        std::memcpy(&capacity, key + 0x18, sizeof(capacity));
        if (length == 0 || length > 64 || capacity < length || capacity > 4096) {
            error = "Result-map key string is outside validated bounds";
            return false;
        }

        std::string symbol(static_cast<size_t>(length), '\0');
        if (capacity > 15) {
            uintptr_t textAddress = 0;
            std::memcpy(&textAddress, key, sizeof(textAddress));
            if (textAddress == 0 ||
                !read_exact(process, textAddress, symbol.data(),
                            static_cast<SIZE_T>(length))) {
                error = "Could not read a long result-map key";
                return false;
            }
        } else {
            std::memcpy(symbol.data(), key, static_cast<size_t>(length));
        }
        for (unsigned char ch : symbol) {
            if (ch < 0x21 || ch > 0x7E) {
                error = "Result-map key is not printable ASCII";
                return false;
            }
        }
        snapshot.symbols.push_back(std::move(symbol));
        std::memcpy(&current, node.data() + 0x10, sizeof(current));
    }

    if (snapshot.symbols.size() != snapshot.count) {
        error = "Result-map traversal count does not match its stored count";
        return false;
    }
    std::sort(snapshot.symbols.begin(), snapshot.symbols.end());
    if (std::adjacent_find(snapshot.symbols.begin(), snapshot.symbols.end()) !=
        snapshot.symbols.end()) {
        error = rowVtable ? "Duplicate row key in sorted map"
                          : "Duplicate ticker in result map";
        return false;
    }

    uintptr_t mapAfter = 0;
    uint64_t countAfter = 0;
    if (!read_value(process, mapAddress, mapAfter) ||
        !read_value(process, countAddress, countAfter) ||
        mapAfter != snapshot.map || countAfter != snapshot.count) {
        error = "Result map changed during read";
        return false;
    }
    return true;
}

bool read_tree_snapshot(HANDLE process, uintptr_t object,
                        ResultSnapshot& snapshot, std::string& error) {
    snapshot.owner = object;
    return read_tree_snapshot_at(process, object + kResultMapOffset,
                                 object + kResultCountOffset, 0,
                                 snapshot, error);
}

constexpr char kRebuildBusy[] = "Known rebuild lock is held; discarding this sample";

bool check_known_rebuild_idle(HANDLE process, uintptr_t object, std::string& error) {
    // This is a rejection check for a verified writer, not a coherence guarantee.
    // An update can finish between reads; other writers may not use this lock.
    DWORD owner = 0;
    if (!read_value(process, object + kKnownRebuildLockOwnerOffset, owner)) {
        error = "Could not read the known rebuild lock state";
        return false;
    }
    if (owner != 0) {
        error = kRebuildBusy;
        return false;
    }
    return true;
}

bool read_sorted_tree_snapshot(HANDLE process, uintptr_t object,
                               uintptr_t rowVtable, ResultSnapshot& snapshot,
                               std::string& error) {
    if (!check_known_rebuild_idle(process, object, error)) return false;
    uintptr_t owner = 0;
    if (!read_value(process, object + kModelOwnerOffset, owner) || owner == 0) {
        error = "Could not read the candidate sorted-model owner";
        return false;
    }
    snapshot.owner = owner;
    if (!read_tree_snapshot_at(process, owner + kSortedMapOffset,
                               owner + kSortedCountOffset, rowVtable,
                               snapshot, error)) return false;
    uintptr_t ownerAfter = 0;
    if (!read_value(process, object + kModelOwnerOffset, ownerAfter) ||
        ownerAfter != owner) {
        error = "Candidate sorted-model owner changed during read";
        return false;
    }
    return check_known_rebuild_idle(process, object, error);
}

bool read_stable_snapshot(HANDLE process, uintptr_t object,
                          ResultSnapshot& result, std::string& error,
                          uintptr_t rowVtable = 0, bool* rebuildBusy = nullptr) {
    if (rebuildBusy) *rebuildBusy = false;
    bool onlyBusy = rowVtable != 0;
    std::string lastReadError;
    for (int attempt = 0; attempt < 3; ++attempt) {
        ResultSnapshot first;
        ResultSnapshot second;
        std::string firstError;
        const bool firstRead = rowVtable
            ? read_sorted_tree_snapshot(process, object, rowVtable, first, firstError)
            : read_tree_snapshot(process, object, first, firstError);
        if (!firstRead) {
            onlyBusy = onlyBusy && firstError == kRebuildBusy;
            lastReadError = firstError;
            Sleep(50);
            continue;
        }
        Sleep(50);
        std::string secondError;
        const bool secondRead = rowVtable
            ? read_sorted_tree_snapshot(process, object, rowVtable, second, secondError)
            : read_tree_snapshot(process, object, second, secondError);
        if (!secondRead) {
            onlyBusy = onlyBusy && secondError == kRebuildBusy;
            lastReadError = secondError;
            Sleep(50);
            continue;
        }
        if (first.owner == second.owner && first.map == second.map &&
            first.count == second.count &&
            first.symbols == second.symbols) {
            result = std::move(second);
            return true;
        }
        onlyBusy = false;
        lastReadError.clear();
    }
    error = "Could not obtain two consistent result-map reads";
    if (!lastReadError.empty()) error += ": " + lastReadError;
    if (rebuildBusy) *rebuildBusy = onlyBusy;
    return false;
}

bool read_observation(HANDLE process, uintptr_t object, uintptr_t mainVtable,
                      uintptr_t rowVtable, ResultSnapshot& snapshot,
                      std::string& error, bool& rebuildBusy) {
    rebuildBusy = false;
    uintptr_t actualVtable = 0;
    if (!read_value(process, object, actualVtable) ||
        actualVtable != mainVtable) {
        error = "Could not verify Locator object identity before observation";
        return false;
    }
    if (!read_stable_snapshot(process, object, snapshot, error, rowVtable, &rebuildBusy)) {
        return false;
    }
    if (!read_value(process, object, actualVtable) ||
        actualVtable != mainVtable) {
        error = "Could not verify Locator object identity after observation";
        return false;
    }
    return true;
}

constexpr char kSortedCaptureHeader[] =
    "Candidate sorted-model row keys (not verified as complete or filtered): ";

bool observe_sorted_candidate(HANDLE process, uintptr_t object,
                              uintptr_t mainVtable, uintptr_t rowVtable,
                              FILE* output, std::string& error) {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    const ULONGLONG start = GetTickCount64();
    ResultSnapshot previous;
    std::fprintf(output, "OBSERVATION ONLY: keys may be incomplete or stale; "
                         "not for order authorization.\n");
    std::fprintf(output, "Times are observation times, not event times. "
                         "Changes between samples may be missed.\n");
    std::fprintf(output, "Approximate start UTC: %04u-%02u-%02u %02u:%02u:%02u.%03u\n",
                 utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute,
                 utc.wSecond, utc.wMilliseconds);
    if (std::fflush(output) == EOF || std::ferror(output)) {
        error = "Could not write observation output";
        return false;
    }

    size_t samples = 0;
    size_t skipped = 0;
    bool gap = false;
    bool first = true;
    for (;;) {
        const ULONGLONG elapsed = GetTickCount64() - start;
        if (elapsed >= kObservationWindowMs) break;
        if (!first) {
            const DWORD wait = static_cast<DWORD>(
                std::min<ULONGLONG>(kObservationWaitMs, kObservationWindowMs - elapsed));
            Sleep(wait);
            if (GetTickCount64() - start >= kObservationWindowMs) break;
        }
        first = false;

        ResultSnapshot current;
        bool rebuildBusy;
        if (!read_observation(process, object, mainVtable, rowVtable,
                              current, error, rebuildBusy)) {
            if (!rebuildBusy || gReadLimitHit) return false;
            ++skipped;
            if (!gap) {
                std::fprintf(output, "T+%llums GAP known rebuild lock held; no rows observed\n",
                             static_cast<unsigned long long>(GetTickCount64() - start));
                if (std::fflush(output) == EOF || std::ferror(output)) {
                    error = "Could not write observation output";
                    return false;
                }
            }
            gap = true;
            continue;
        }
        if (samples && current.owner != previous.owner) {
            error = "Candidate sorted-model owner changed during observation";
            return false;
        }
        const bool mapChanged = current.map != previous.map;
        const bool rowsChanged = current.symbols != previous.symbols;
        if (!samples || gap) {
            std::fprintf(output, "T+%llums %s %llu\n",
                         static_cast<unsigned long long>(GetTickCount64() - start),
                         gap ? "RESUME BASELINE" : "BASELINE",
                         static_cast<unsigned long long>(current.count));
            for (const std::string& key : current.symbols)
                std::fprintf(output, "  %s\n", key.c_str());
        } else if (mapChanged || rowsChanged) {
            std::fprintf(output, "T+%llums OBSERVED %llu%s\n",
                         static_cast<unsigned long long>(GetTickCount64() - start),
                         static_cast<unsigned long long>(current.count),
                         mapChanged ? " (map changed)" : "");
            for (const std::string& key : current.symbols) {
                if (!std::binary_search(previous.symbols.begin(),
                                        previous.symbols.end(), key)) {
                    std::fprintf(output, "+ %s\n", key.c_str());
                }
            }
            for (const std::string& key : previous.symbols) {
                if (!std::binary_search(current.symbols.begin(),
                                        current.symbols.end(), key)) {
                    std::fprintf(output, "- %s\n", key.c_str());
                }
            }
        }
        if ((!samples || gap || mapChanged || rowsChanged) &&
            (std::fflush(output) == EOF || std::ferror(output))) {
            error = "Could not write observation output";
            return false;
        }
        gap = false;
        ++samples;
        previous = std::move(current);
    }

    if (samples < 2) {
        error = "Observation window elapsed before a second sample";
        return false;
    }
    std::fprintf(output, "Observation window complete: %llu samples, %llu skipped (rebuild busy); "
                         "results remain unverified.\n",
                 static_cast<unsigned long long>(samples),
                 static_cast<unsigned long long>(skipped));
    if (std::fflush(output) == EOF || std::ferror(output)) {
        error = "Could not write observation output";
        return false;
    }
    error.clear();
    return true;
}

enum class SavedKeysKind { candidate, reference };

bool parse_saved_keys(std::string_view input, SavedKeysKind kind,
                     std::vector<std::string>& keys, std::string& error) {
    if (input.substr(0, 3) == "\xef\xbb\xbf") input.remove_prefix(3);
    auto line = [&]() {
        const size_t end = input.find('\n');
        if (end == std::string_view::npos) return std::string_view{};
        auto result = input.substr(0, end);
        input.remove_prefix(end + 1);
        if (!result.empty() && result.back() == '\r') result.remove_suffix(1);
        return result;
    };
    auto read_number = [](std::string_view row, std::string_view prefix, uint64_t& value) {
        if (row.substr(0, prefix.size()) != prefix) return false;
        row.remove_prefix(prefix.size());
        if (row.empty()) return false;
        const auto end = row.data() + row.size();
        const auto result = std::from_chars(row.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end;
    };
    if (kind == SavedKeysKind::candidate) {
        uint64_t pid = 0;
        if (!read_number(line(), "Locator PID: ", pid) || pid == 0 || pid > MAXDWORD) {
            error = "Missing or invalid saved Locator PID";
            return false;
        }
    }
    uint64_t count = 0;
    const char* header = kind == SavedKeysKind::candidate ? kSortedCaptureHeader : "AXIOM_REFERENCE_KEYS_V1 count=";
    if (!read_number(line(), header, count) || count > kMaxSymbols) {
        error = "Invalid result header or row count";
        return false;
    }

    std::vector<std::string> parsed;
    parsed.reserve(static_cast<size_t>(count));
    for (uint64_t i = 0; i < count; ++i) {
        const auto key = line();
        if (key.empty() || key.size() > 64 ||
            !std::all_of(key.begin(), key.end(), [](unsigned char ch) { return ch >= 0x21 && ch <= 0x7e; })) {
            error = "Missing or invalid raw row key";
            return false;
        }
        parsed.emplace_back(key);
    }
    if (!input.empty()) {
        error = "Unexpected data after declared rows";
        return false;
    }
    std::sort(parsed.begin(), parsed.end());
    if (std::adjacent_find(parsed.begin(), parsed.end()) != parsed.end()) {
        error = "Duplicate raw row key";
        return false;
    }
    keys = std::move(parsed);
    return true;
}

bool load_saved_keys(const wchar_t* path, SavedKeysKind kind,
                    std::vector<std::string>& keys, std::string& error) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path, L"rb") != 0 || !file) {
        error = "Could not open capture";
        return false;
    }
    constexpr size_t maxBytes = kMaxSymbols * 66 + 256;
    std::string bytes(maxBytes + 1, '\0');
    const size_t size = std::fread(bytes.data(), 1, bytes.size(), file);
    const bool readFailed = std::ferror(file) != 0;
    if (std::fclose(file) != 0 || readFailed || size > maxBytes) {
        error = "Could not read bounded capture";
        return false;
    }
    bytes.resize(size);
    return parse_saved_keys(bytes, kind, keys, error);
}

int compare_saved_keys(const wchar_t* candidatePath, const wchar_t* referencePath) {
    std::vector<std::string> candidate, reference;
    std::string error;
    if (!load_saved_keys(candidatePath, SavedKeysKind::candidate, candidate, error)) {
        std::fprintf(stderr, "ERROR: Candidate: %s\n", error.c_str());
        return 2;
    }
    if (!load_saved_keys(referencePath, SavedKeysKind::reference, reference, error)) {
        std::fprintf(stderr, "ERROR: Reference: %s\n", error.c_str());
        return 2;
    }
    std::printf("OFFLINE COMPARISON ONLY: matching does not verify timing, completeness, or order authorization.\n");
    size_t missing = 0, extra = 0;
    for (const auto& key : reference) {
        if (!std::binary_search(candidate.begin(), candidate.end(), key)) {
            std::printf("MISSING %s\n", key.c_str());
            ++missing;
        }
    }
    for (const auto& key : candidate) {
        if (!std::binary_search(reference.begin(), reference.end(), key)) {
            std::printf("EXTRA %s\n", key.c_str());
            ++extra;
        }
    }
    std::printf("Candidate: %zu; reference: %zu; missing: %zu; extra: %zu\n",
                candidate.size(), reference.size(), missing, extra);
    if (std::fflush(stdout) == EOF || std::ferror(stdout)) return 2;
    return missing == 0 && extra == 0 ? 0 : 1;
}

enum class ProbeMode { ticker_candidate, sorted_candidate, watch_sorted };

bool parse_probe_options(int argc, wchar_t** argv, ProbeMode& mode, DWORD& pid) {
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view option = argv[i];
        if (option == L"--candidate-sorted" || option == L"--watch-sorted") {
            if (mode != ProbeMode::ticker_candidate) return false;
            mode = option == L"--watch-sorted" ? ProbeMode::watch_sorted : ProbeMode::sorted_candidate;
        } else if (option == L"--pid") {
            if (pid || ++i == argc) return false;
            uint64_t value = 0;
            for (wchar_t ch : std::wstring_view(argv[i])) {
                if (ch < L'0' || ch > L'9') return false;
                value = value * 10 + (ch - L'0');
                if (value > MAXDWORD) return false;
            }
            if (!value) return false;
            pid = static_cast<DWORD>(value);
        } else {
            return false;
        }
    }
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && std::wcscmp(argv[1], L"--compare-saved") == 0) {
        return compare_saved_keys(argv[2], argv[3]);
    }
    ProbeMode mode = ProbeMode::ticker_candidate;
    DWORD requestedPid = 0;
    if (!parse_probe_options(argc, argv, mode, requestedPid)) {
        std::fprintf(stderr, "Usage: axiom_filter_probe.exe "
                             "[--candidate-sorted | --watch-sorted] [--pid <pid>]\n"
                             "       axiom_filter_probe.exe --compare-saved <candidate> <reference>\n");
        return 2;
    }
    const bool watchSorted = mode == ProbeMode::watch_sorted;
    const bool sortedCandidate = mode != ProbeMode::ticker_candidate;
    LocatorProcess locator;
    std::string error;
    if (!open_locator(locator, error, requestedPid)) {
        std::fprintf(stderr, "ERROR: %s\n", error.c_str());
        if (locator.handle) CloseHandle(locator.handle);
        return 1;
    }

    const uintptr_t vtable = locator.moduleBase + kMainVtableRva;
    uintptr_t object = 0;
    if (!find_unique_main_object(locator.handle, vtable, object, error)) {
        std::fprintf(stderr, "ERROR: %s%s\n", error.c_str(),
                     gReadLimitHit ? " (128 MiB total remote-read limit exceeded)" : "");
        CloseHandle(locator.handle);
        return 1;
    }

    uintptr_t actualVtable = 0;
    if (!read_value(locator.handle, object, actualVtable) ||
        actualVtable != vtable) {
        std::fprintf(stderr, "ERROR: Could not verify Locator object identity%s\n",
                     gReadLimitHit ? " (128 MiB total remote-read limit exceeded)" : "");
        CloseHandle(locator.handle);
        return 1;
    }

    ResultSnapshot result;
    const uintptr_t rowVtable = sortedCandidate
        ? locator.moduleBase + kDisplayDataVtableRva : 0;
    if (watchSorted) {
        std::printf("Locator PID: %lu\n", locator.pid);
        const bool ok = observe_sorted_candidate(locator.handle, object, vtable,
                                                  rowVtable, stdout, error);
        if (!ok) {
            std::fprintf(stderr, "ERROR: Observation stopped: %s%s\n",
                         error.c_str(), gReadLimitHit
                             ? " (128 MiB total remote-read limit exceeded)" : "");
        }
        CloseHandle(locator.handle);
        return ok ? 0 : 1;
    }
    if (!read_stable_snapshot(locator.handle, object, result, error, rowVtable)) {
        std::fprintf(stderr, "ERROR: %s%s\n", error.c_str(),
                     gReadLimitHit ? " (128 MiB total remote-read limit exceeded)" : "");
        CloseHandle(locator.handle);
        return 1;
    }
    CloseHandle(locator.handle);

    std::printf("Locator PID: %lu\n", locator.pid);
    if (sortedCandidate) {
        std::printf("%s%llu\n", kSortedCaptureHeader,
                    static_cast<unsigned long long>(result.count));
    } else {
        std::printf("Candidate ticker map (not verified as filtered rows): %llu\n",
                    static_cast<unsigned long long>(result.count));
    }
    for (const std::string& symbol : result.symbols) {
        std::printf("%s\n", symbol.c_str());
    }
    return 0;
}
