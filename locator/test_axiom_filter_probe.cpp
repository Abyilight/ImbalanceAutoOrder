#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace fake {
struct Memory {
    std::unordered_map<uintptr_t, std::vector<unsigned char>> blocks;
    uintptr_t changingNode = 0;
    size_t changingOffset = 0x20;
    bool alternateSnapshots = false;
    unsigned mapReads = 0;
    unsigned ownerReads = 0;
    bool changeOwnerDuringRead = false;
    uintptr_t failingAddress = 0;

    void add(uintptr_t address, size_t size) {
        blocks[address] = std::vector<unsigned char>(size, 0);
    }

    template <typename T>
    void write(uintptr_t address, size_t offset, const T& value) {
        auto& block = blocks.at(address);
        std::memcpy(block.data() + offset, &value, sizeof(value));
    }

    void text(uintptr_t address, size_t offset, const std::string& value) {
        auto& block = blocks.at(address);
        std::memcpy(block.data() + offset, value.data(), value.size());
    }
};

struct Region {
    uintptr_t base;
    SIZE_T size;
    DWORD state;
    DWORD type;
    DWORD protect;
};

constexpr uintptr_t kObject = 0x10000;
constexpr uintptr_t kHead = 0x20000;
constexpr uintptr_t kNode1 = 0x30000;
constexpr uintptr_t kNode2 = 0x31000;
constexpr uintptr_t kLongText = 0x40000;
constexpr uintptr_t kSortedOwner = 0x50000;
constexpr uintptr_t kRow1 = 0x60000;
constexpr uintptr_t kRow2 = 0x61000;
constexpr uintptr_t kRowVtable = 0x10820A88;
const HANDLE kProcess = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x1234));
const HANDLE kSnapshot = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x5678));
Memory memory;
std::vector<Region> regions;
unsigned processCount = 1;
unsigned processIndex = 0;
unsigned openCalls = 0;
DWORD lastOpenPid = 0;
unsigned moduleCalls = 0;
unsigned readCalls = 0;
bool failProcessEnumeration = false;
bool growModuleList = false;
bool invalidModuleListSize = false;
ULONGLONG elapsedMs = 0;
void (*sleepHook)(ULONGLONG) = nullptr;

BOOL WINAPI read_process_memory(HANDLE process, LPCVOID address, LPVOID output,
                                SIZE_T size, SIZE_T* read);
SIZE_T WINAPI virtual_query(HANDLE process, LPCVOID address,
                            PMEMORY_BASIC_INFORMATION info, SIZE_T size);
HANDLE WINAPI create_snapshot(DWORD flags, DWORD pid);
BOOL WINAPI process_first(HANDLE snapshot, LPPROCESSENTRY32W entry);
BOOL WINAPI process_next(HANDLE snapshot, LPPROCESSENTRY32W entry);
HANDLE WINAPI open_process(DWORD access, BOOL inherit, DWORD pid);
BOOL WINAPI query_image(HANDLE process, DWORD flags, LPWSTR path, PDWORD size);
HANDLE WINAPI create_file(LPCWSTR path, DWORD access, DWORD share,
                          LPSECURITY_ATTRIBUTES security, DWORD creation,
                          DWORD flags, HANDLE templateFile);
BOOL WINAPI close_handle(HANDLE handle);
BOOL WINAPI enum_modules(HANDLE process, HMODULE* modules, DWORD bytes,
                         LPDWORD needed, DWORD filter);
DWORD WINAPI module_file_name(HANDLE process, HMODULE module, LPWSTR path,
                             DWORD size);
void WINAPI sleep(DWORD milliseconds);
ULONGLONG WINAPI tick_count();
}

#define ReadProcessMemory fake::read_process_memory
#define VirtualQueryEx fake::virtual_query
#define CreateToolhelp32Snapshot fake::create_snapshot
#define Process32FirstW fake::process_first
#define Process32NextW fake::process_next
#define OpenProcess fake::open_process
#define QueryFullProcessImageNameW fake::query_image
#define CreateFileW fake::create_file
#define CloseHandle fake::close_handle
#undef EnumProcessModulesEx
#define EnumProcessModulesEx fake::enum_modules
#undef GetModuleFileNameExW
#define GetModuleFileNameExW fake::module_file_name
#define Sleep fake::sleep
#define GetTickCount64 fake::tick_count
#define wmain axiom_probe_entry_not_run
#include "axiom_filter_probe.cpp"
#undef wmain
#undef GetTickCount64
#undef Sleep
#undef GetModuleFileNameExW
#undef EnumProcessModulesEx
#undef CloseHandle
#undef CreateFileW
#undef QueryFullProcessImageNameW
#undef OpenProcess
#undef Process32NextW
#undef Process32FirstW
#undef CreateToolhelp32Snapshot
#undef VirtualQueryEx
#undef ReadProcessMemory

namespace fake {

BOOL WINAPI read_process_memory(HANDLE process, LPCVOID address, LPVOID output,
                                SIZE_T size, SIZE_T* read) {
    ++readCalls;
    if (process != kProcess) return FALSE;
    uintptr_t requested = reinterpret_cast<uintptr_t>(address);
    if (requested == memory.failingAddress) return FALSE;
    if (requested == kObject + kModelOwnerOffset &&
        memory.changeOwnerDuringRead && ++memory.ownerReads == 2) {
        const uintptr_t changedOwner = kSortedOwner + 0x10000;
        if (size != sizeof(changedOwner)) return FALSE;
        std::memcpy(output, &changedOwner, size);
        if (read) *read = size;
        return TRUE;
    }
    if (requested == kObject + kResultMapOffset ||
        requested == kSortedOwner + kSortedMapOffset) {
        ++memory.mapReads;
        if (memory.alternateSnapshots && (memory.mapReads % 2) == 1) {
            const char ch = ((memory.mapReads / 2) % 2 == 0) ? 'A' : 'B';
            memory.write(memory.changingNode, memory.changingOffset, ch);
        }
    }
    for (const auto& pair : memory.blocks) {
        const uintptr_t start = pair.first;
        const auto& bytes = pair.second;
        if (requested >= start && requested - start <= bytes.size() &&
            size <= bytes.size() - (requested - start)) {
            std::memcpy(output, bytes.data() + (requested - start), size);
            if (read) *read = size;
            return TRUE;
        }
    }
    if (read) *read = 0;
    return FALSE;
}

SIZE_T WINAPI virtual_query(HANDLE process, LPCVOID address,
                            PMEMORY_BASIC_INFORMATION info, SIZE_T size) {
    if (process != kProcess || size < sizeof(*info)) return 0;
    const uintptr_t requested = reinterpret_cast<uintptr_t>(address);
    for (const Region& region : regions) {
        if (requested >= region.base && requested - region.base < region.size) {
            *info = MEMORY_BASIC_INFORMATION{};
            info->BaseAddress = reinterpret_cast<LPVOID>(region.base);
            info->RegionSize = region.size;
            info->State = region.state;
            info->Type = region.type;
            info->Protect = region.protect;
            return sizeof(*info);
        }
    }
    return 0;
}

HANDLE WINAPI create_snapshot(DWORD, DWORD) {
    processIndex = 0;
    return kSnapshot;
}

void set_process_entry(LPPROCESSENTRY32W entry) {
    entry->th32ProcessID = 100 + processIndex;
    wcscpy_s(entry->szExeFile, L"ImbalanceLocator.exe");
}

BOOL WINAPI process_first(HANDLE snapshot, LPPROCESSENTRY32W entry) {
    if (snapshot != kSnapshot) return FALSE;
    if (processCount == 0) {
        entry->th32ProcessID = 999;
        wcscpy_s(entry->szExeFile, L"unrelated.exe");
    } else {
        set_process_entry(entry);
    }
    return TRUE;
}

BOOL WINAPI process_next(HANDLE snapshot, LPPROCESSENTRY32W entry) {
    if (failProcessEnumeration) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (snapshot != kSnapshot || ++processIndex >= processCount) {
        SetLastError(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    set_process_entry(entry);
    return TRUE;
}

HANDLE WINAPI open_process(DWORD access, BOOL, DWORD pid) {
    ++openCalls;
    lastOpenPid = pid;
    if (access != (PROCESS_QUERY_INFORMATION | PROCESS_VM_READ)) return nullptr;
    return kProcess;
}

BOOL WINAPI query_image(HANDLE process, DWORD, LPWSTR path, PDWORD size) {
    if (process != kProcess) return FALSE;
    const size_t length = wcslen(kLocatorPath);
    if (*size <= length) return FALSE;
    std::memcpy(path, kLocatorPath, (length + 1) * sizeof(wchar_t));
    *size = static_cast<DWORD>(length);
    return TRUE;
}

HANDLE WINAPI create_file(LPCWSTR path, DWORD access, DWORD share,
                          LPSECURITY_ATTRIBUTES security, DWORD creation,
                          DWORD flags, HANDLE templateFile) {
    if (_wcsicmp(path, kLocatorPath) != 0) return INVALID_HANDLE_VALUE;
    wchar_t executable[32768]{};
    DWORD length = GetModuleFileNameW(nullptr, executable,
                                     static_cast<DWORD>(std::size(executable)));
    if (length == 0 || length >= std::size(executable)) return INVALID_HANDLE_VALUE;
    return CreateFileW(executable, access, share, security, creation,
                       flags, templateFile);
}

BOOL WINAPI close_handle(HANDLE handle) {
    if (handle == kProcess || handle == kSnapshot) return TRUE;
    return CloseHandle(handle);
}

BOOL WINAPI enum_modules(HANDLE process, HMODULE* modules, DWORD bytes,
                         LPDWORD needed, DWORD) {
    ++moduleCalls;
    if (process == kProcess && invalidModuleListSize) {
        *needed = 1;
        return TRUE;
    }
    if (process == kProcess && growModuleList) {
        std::memset(modules, 0, bytes);
        const DWORD count = moduleCalls == 1 ? 257 : 259;
        *needed = count * sizeof(HMODULE);
        return TRUE;
    }
    return FALSE;
}

DWORD WINAPI module_file_name(HANDLE, HMODULE, LPWSTR, DWORD) {
    return 0;
}

void WINAPI sleep(DWORD milliseconds) {
    elapsedMs += milliseconds;
    if (sleepHook) sleepHook(elapsedMs);
}

ULONGLONG WINAPI tick_count() {
    return elapsedMs;
}

void reset() {
    memory = Memory{};
    regions.clear();
    processCount = 1;
    processIndex = 0;
    openCalls = 0;
    lastOpenPid = 0;
    moduleCalls = 0;
    readCalls = 0;
    gRemoteReadBytes = 0;
    gReadLimitHit = false;
    failProcessEnumeration = false;
    growModuleList = false;
    invalidModuleListSize = false;
    elapsedMs = 0;
    sleepHook = nullptr;
}

void tree(uint64_t count, uintptr_t root) {
    memory.add(kObject, kResultCountOffset + sizeof(uint64_t));
    memory.add(kHead, 32);
    memory.write(kObject, kResultMapOffset, kHead);
    memory.write(kObject, kResultCountOffset, count);
    memory.write(kHead, 8, root);
    const unsigned char marker = 1;
    memory.write(kHead, 25, marker);
}

void node(uintptr_t address, uintptr_t left, uintptr_t right,
          const std::string& symbol) {
    memory.add(address, 80);
    memory.write(address, 0, left);
    memory.write(address, 0x10, right);
    const uint64_t length = symbol.size();
    const uint64_t capacity = symbol.size() <= 15 ? 15 : symbol.size();
    memory.write(address, 0x30, length);
    memory.write(address, 0x38, capacity);
    if (capacity > 15) {
        memory.add(kLongText, symbol.size());
        memory.text(kLongText, 0, symbol);
        memory.write(address, 0x20, kLongText);
    } else {
        memory.text(address, 0x20, symbol);
    }
}

void sorted_tree(uint64_t count, uintptr_t root) {
    memory.add(kObject, kKnownRebuildLockOwnerOffset + sizeof(DWORD));
    memory.add(kSortedOwner, kSortedCountOffset + sizeof(uint64_t));
    memory.add(kHead, 32);
    memory.write(kObject, kModelOwnerOffset, kSortedOwner);
    memory.write(kSortedOwner, kSortedMapOffset, kHead);
    memory.write(kSortedOwner, kSortedCountOffset, count);
    memory.write(kHead, 8, root);
    const unsigned char marker = 1;
    memory.write(kHead, 25, marker);
}

void sorted_node(uintptr_t address, uintptr_t left, uintptr_t right,
                 uintptr_t rowAddress, const std::string& key) {
    memory.add(address, 0x48);
    memory.write(address, 0, left);
    memory.write(address, 0x10, right);
    memory.write(address, 0x40, rowAddress);
    memory.add(rowAddress, 40);
    memory.write(rowAddress, 0, kRowVtable);
    const uint64_t length = key.size();
    const uint64_t capacity = key.size() <= 15 ? 15 : key.size();
    memory.write(rowAddress, 0x18, length);
    memory.write(rowAddress, 0x20, capacity);
    if (capacity > 15) {
        memory.add(kLongText, key.size());
        memory.text(kLongText, 0, key);
        memory.write(rowAddress, 8, kLongText);
    } else {
        memory.text(rowAddress, 8, key);
    }
}

}  // namespace fake

namespace {
int failures = 0;
int cases = 0;

void check(bool condition, const char* name) {
    ++cases;
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", name);
    } else {
        std::printf("PASS: %s\n", name);
    }
}

void test_empty_and_populated() {
    fake::reset();
    fake::tree(0, fake::kHead);
    ResultSnapshot snapshot;
    std::string error;
    check(read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          snapshot.count == 0 && snapshot.symbols.empty(),
          "empty result is a valid empty snapshot");

    fake::reset();
    fake::tree(2, fake::kNode1);
    fake::node(fake::kNode1, fake::kHead, fake::kNode2, "ABC.NQ");
    fake::node(fake::kNode2, fake::kHead, fake::kHead, "LONGSYMBOL123456.NQ");
    snapshot = ResultSnapshot{};
    error.clear();
    const std::vector<std::string> expected{"ABC.NQ", "LONGSYMBOL123456.NQ"};
    check(read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          snapshot.symbols == expected,
          "stable result includes short and long keys");
}

void test_corruption_and_read_failure() {
    ResultSnapshot snapshot;
    std::string error;

    fake::reset();
    fake::tree(0, fake::kHead);
    const unsigned char invalidMarker = 0;
    fake::memory.write(fake::kHead, 25, invalidMarker);
    check(!read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Result-map sentinel marker is not valid",
          "invalid sentinel is rejected");

    fake::reset();
    fake::tree(1, fake::kNode1);
    fake::node(fake::kNode1, fake::kNode1, fake::kHead, "ABC.NQ");
    error.clear();
    check(!read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Invalid or cyclic result-map tree",
          "cyclic tree is rejected");

    fake::reset();
    fake::tree(1, fake::kNode1);
    fake::node(fake::kNode1, fake::kHead, fake::kHead, "ABC.NQ");
    const uint64_t badLength = 65;
    fake::memory.write(fake::kNode1, 0x30, badLength);
    error.clear();
    check(!read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Result-map key string is outside validated bounds",
          "oversized key is rejected");

    fake::reset();
    fake::tree(2, fake::kNode1);
    fake::node(fake::kNode1, fake::kHead, fake::kNode2, "ABC.NQ");
    fake::node(fake::kNode2, fake::kHead, fake::kHead, "ABC.NQ");
    error.clear();
    check(!read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Duplicate ticker in result map",
          "duplicate keys are rejected");

    fake::reset();
    fake::tree(1, fake::kNode1);
    fake::node(fake::kNode1, fake::kHead, fake::kHead, "ABC.NQ");
    fake::memory.failingAddress = fake::kNode1;
    error.clear();
    check(!read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Could not read a result-map node",
          "read failure is not treated as an empty result");

    fake::reset();
    fake::tree(kMaxSymbols + 1, fake::kHead);
    error.clear();
    check(!read_tree_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Result-map pointer or entry count is outside validated bounds",
          "excessive entry count is rejected");
}

void test_changing_snapshot() {
    fake::reset();
    fake::tree(1, fake::kNode1);
    fake::node(fake::kNode1, fake::kHead, fake::kHead, "ABC.NQ");
    fake::memory.changingNode = fake::kNode1;
    fake::memory.alternateSnapshots = true;
    ResultSnapshot snapshot;
    std::string error;
    check(!read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error) &&
          error == "Could not obtain two consistent result-map reads",
          "same-count ticker changes are rejected as unstable");
}

void test_sorted_model_candidate() {
    ResultSnapshot snapshot;
    std::string error;
    fake::reset();
    fake::sorted_tree(0, fake::kHead);
    check(read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                               fake::kRowVtable) && snapshot.symbols.empty(),
          "candidate sorted model accepts a structurally valid empty tree");

    fake::reset();
    fake::sorted_tree(2, fake::kNode1);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kNode2,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::sorted_node(fake::kNode2, fake::kHead, fake::kHead,
                      fake::kRow2, "LONGSYMBOL123456.NQ_SOURCE");
    snapshot = ResultSnapshot{};
    error.clear();
    const std::vector<std::string> expected{
        "ABC.NQ_SOURCE", "LONGSYMBOL123456.NQ_SOURCE"};
    check(read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                               fake::kRowVtable) &&
          snapshot.symbols == expected && snapshot.owner == fake::kSortedOwner,
          "candidate sorted model returns raw short and long row keys");

    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    const uintptr_t wrongVtable = 0x1234;
    fake::memory.write(fake::kRow1, 0, wrongVtable);
    error.clear();
    check(!read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                                fake::kRowVtable) &&
          error.find("unexpected vtable") != std::string::npos,
          "candidate sorted model rejects an unexpected row type");

    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::memory.failingAddress = fake::kRow1;
    error.clear();
    check(!read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                                fake::kRowVtable) &&
          error.find("Could not read a sorted-map display row") != std::string::npos,
          "candidate sorted model reports unreadable rows");

    fake::reset();
    fake::sorted_tree(0, fake::kHead);
    fake::memory.changeOwnerDuringRead = true;
    error.clear();
    check(!read_sorted_tree_snapshot(fake::kProcess, fake::kObject,
                                     fake::kRowVtable, snapshot, error) &&
          error == "Candidate sorted-model owner changed during read",
          "candidate sorted model rejects an owner changed during traversal");

    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::memory.changingNode = fake::kRow1;
    fake::memory.changingOffset = 8;
    fake::memory.alternateSnapshots = true;
    error.clear();
    check(!read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                                fake::kRowVtable),
          "candidate sorted model rejects same-count row changes");
}

bool rebuildStarted = false;
bool rebuildFinished = false;

void rebuild_rows_on_sleep(ULONGLONG now) {
    if (now >= 50 && !rebuildStarted) {
        const uint64_t count = 1;
        fake::memory.write(fake::kNode1, 0x10, fake::kHead);
        fake::memory.write(fake::kSortedOwner, kSortedCountOffset, count);
        rebuildStarted = true;
    }
    if (now >= 250 && !rebuildFinished) {
        const uint64_t count = 2;
        fake::memory.write(fake::kNode1, 0x10, fake::kNode2);
        fake::memory.write(fake::kSortedOwner, kSortedCountOffset, count);
        rebuildFinished = true;
    }
}

void test_partial_rebuild_counterexample() {
    fake::reset();
    fake::sorted_tree(2, fake::kNode1);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kNode2,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::sorted_node(fake::kNode2, fake::kHead, fake::kHead,
                      fake::kRow2, "XYZ.NQ_SOURCE");
    rebuildStarted = false;
    rebuildFinished = false;
    fake::sleepHook = rebuild_rows_on_sleep;
    ResultSnapshot snapshot;
    std::string error;
    const bool accepted = read_stable_snapshot(fake::kProcess, fake::kObject,
                                                snapshot, error, fake::kRowVtable);
    const std::vector<std::string> partial{"ABC.NQ_SOURCE"};
    check(accepted && rebuildStarted && !rebuildFinished &&
          fake::elapsedMs == 100 && snapshot.symbols == partial,
          "counterexample: two matching reads accept an unfinished rebuild");

    fake::sleep(150);
    snapshot = ResultSnapshot{};
    error.clear();
    const std::vector<std::string> complete{"ABC.NQ_SOURCE", "XYZ.NQ_SOURCE"};
    check(rebuildFinished &&
          read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                               fake::kRowVtable) && snapshot.symbols == complete,
          "simulated rebuild eventually publishes the complete tree");
}

void test_known_rebuild_is_rejected() {
    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::memory.write(fake::kObject, kKnownRebuildLockOwnerOffset, DWORD{22});
    ResultSnapshot snapshot;
    std::string error;
    check(!read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                                fake::kRowVtable) && error.find("lock is held") != std::string::npos,
          "two reads cannot accept a partial result with the known rebuild lock held");
    fake::memory.write(fake::kObject, kKnownRebuildLockOwnerOffset, DWORD{0});
    fake::memory.failingAddress = fake::kObject + kKnownRebuildLockOwnerOffset;
    check(!read_stable_snapshot(fake::kProcess, fake::kObject, snapshot, error,
                                fake::kRowVtable) && error.find("lock state") != std::string::npos,
          "an unreadable rebuild lock cannot be treated as idle");
}

bool addedRow = false;
bool removedRow = false;
bool budgetApplied = false;
bool transientRow = false;

void change_rows_on_sleep(ULONGLONG now) {
    if (now >= 300 && !addedRow) {
        const uint64_t count = 2;
        fake::memory.write(fake::kNode1, 0x10, fake::kNode2);
        fake::memory.write(fake::kSortedOwner, kSortedCountOffset, count);
        addedRow = true;
    }
    if (now >= 600 && !removedRow) {
        const uint64_t count = 1;
        fake::memory.write(fake::kHead, 8, fake::kNode2);
        fake::memory.write(fake::kSortedOwner, kSortedCountOffset, count);
        removedRow = true;
    }
}

void fail_row_on_sleep(ULONGLONG now) {
    if (now >= 300) fake::memory.failingAddress = fake::kRow1;
}

void rebuild_on_sleep(ULONGLONG now) {
    if (now >= 700) {
        fake::memory.write(fake::kHead, 8, fake::kNode2);
        fake::memory.write(fake::kObject, kKnownRebuildLockOwnerOffset, DWORD{0});
    } else if (now >= 300) {
        fake::memory.write(fake::kObject, kKnownRebuildLockOwnerOffset, DWORD{22});
    }
}

void exhaust_budget_on_sleep(ULONGLONG now) {
    if (now >= 300 && !budgetApplied) {
        gRemoteReadBytes = kMaxScanBytes - sizeof(uintptr_t);
        budgetApplied = true;
    }
}

void exhaust_window_on_sleep(ULONGLONG) {
    fake::elapsedMs = kObservationWindowMs + 1;
    fake::sleepHook = nullptr;
}

void transient_row_on_sleep(ULONGLONG now) {
    if (now >= 300 && !transientRow) {
        const uint64_t addedCount = 2;
        const uint64_t originalCount = 1;
        fake::memory.write(fake::kNode1, 0x10, fake::kNode2);
        fake::memory.write(fake::kSortedOwner, kSortedCountOffset, addedCount);
        fake::memory.write(fake::kNode1, 0x10, fake::kHead);
        fake::memory.write(fake::kSortedOwner, kSortedCountOffset, originalCount);
        transientRow = true;
    }
}

std::string read_output(FILE* file) {
    std::rewind(file);
    std::string contents;
    std::array<char, 1024> buffer{};
    size_t read = 0;
    while ((read = std::fread(buffer.data(), 1, buffer.size(), file)) != 0) {
        contents.append(buffer.data(), read);
    }
    return contents;
}

void test_sorted_observation() {
    constexpr uintptr_t mainVtable = 0x1067BB80;
    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::memory.write(fake::kObject, 0, mainVtable);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::sorted_node(fake::kNode2, fake::kHead, fake::kHead,
                      fake::kRow2, "XYZ.NQ_SOURCE");
    addedRow = false;
    removedRow = false;
    fake::sleepHook = change_rows_on_sleep;
    FILE* output = std::tmpfile();
    std::string error;
    if (!output) {
        check(false, "temporary output for observation test is available");
        return;
    }
    const bool ok = observe_sorted_candidate(fake::kProcess, fake::kObject,
                                              mainVtable, fake::kRowVtable,
                                              output, error);
    const std::string contents = read_output(output);
    std::fclose(output);
    check(ok && addedRow && removedRow &&
          contents.find("OBSERVATION ONLY") != std::string::npos &&
          contents.find("BASELINE 1") != std::string::npos &&
          contents.find("+ XYZ.NQ_SOURCE") != std::string::npos &&
          contents.find("- ABC.NQ_SOURCE") != std::string::npos &&
          contents.find("Observation window complete") != std::string::npos &&
          fake::elapsedMs == kObservationWindowMs,
          "observation reports simulated additions and removals within its window");

    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::memory.write(fake::kObject, 0, mainVtable);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::sorted_node(fake::kNode2, fake::kHead, fake::kHead,
                      fake::kRow2, "XYZ.NQ_SOURCE");
    transientRow = false;
    fake::sleepHook = transient_row_on_sleep;
    output = std::tmpfile();
    error.clear();
    if (!output) {
        check(false, "temporary output for transient observation test is available");
        return;
    }
    const bool transientOk = observe_sorted_candidate(fake::kProcess, fake::kObject,
                                                       mainVtable, fake::kRowVtable,
                                                       output, error);
    const std::string transientOutput = read_output(output);
    std::fclose(output);
    check(transientOk && transientRow &&
          transientOutput.find("+ XYZ.NQ_SOURCE") == std::string::npos &&
          transientOutput.find("- XYZ.NQ_SOURCE") == std::string::npos,
          "counterexample: a transient row between samples is not observed");

    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::memory.write(fake::kObject, 0, mainVtable);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::sorted_node(fake::kNode2, fake::kHead, fake::kHead,
                      fake::kRow2, "XYZ.NQ_SOURCE");
    fake::sleepHook = rebuild_on_sleep;
    output = std::tmpfile();
    if (!output) {
        check(false, "temporary output for rebuild observation test is available");
        return;
    }
    const bool resumed = observe_sorted_candidate(fake::kProcess, fake::kObject,
                                                   mainVtable, fake::kRowVtable,
                                                   output, error);
    const std::string gapOutput = read_output(output);
    std::fclose(output);
    check(resumed && error.empty() && gapOutput.find("GAP known rebuild lock held") != std::string::npos &&
          gapOutput.find("RESUME BASELINE 1\n  XYZ.NQ_SOURCE") != std::string::npos &&
          gapOutput.find("+ XYZ.NQ_SOURCE") == std::string::npos &&
          gapOutput.find("- ABC.NQ_SOURCE") == std::string::npos,
          "observation recovers after a known rebuild without reporting changes across the gap");

    fake::reset();
    fake::sorted_tree(1, fake::kNode1);
    fake::memory.write(fake::kObject, 0, mainVtable);
    fake::sorted_node(fake::kNode1, fake::kHead, fake::kHead,
                      fake::kRow1, "ABC.NQ_SOURCE");
    fake::sleepHook = fail_row_on_sleep;
    output = std::tmpfile();
    error.clear();
    if (!output) {
        check(false, "temporary output for observation failure test is available");
        return;
    }
    const bool failed = !observe_sorted_candidate(fake::kProcess, fake::kObject,
                                                   mainVtable, fake::kRowVtable,
                                                   output, error);
    const std::string failureOutput = read_output(output);
    std::fclose(output);
    check(failed && error.find("Could not read a sorted-map display row") !=
                        std::string::npos &&
          failureOutput.find("Observation window complete") == std::string::npos,
          "observation stops explicitly on a simulated remote read failure");

    fake::reset();
    fake::sorted_tree(0, fake::kHead);
    fake::memory.write(fake::kObject, 0, mainVtable);
    budgetApplied = false;
    fake::sleepHook = exhaust_budget_on_sleep;
    output = std::tmpfile();
    error.clear();
    if (!output) {
        check(false, "temporary output for observation budget test is available");
        return;
    }
    const bool limited = !observe_sorted_candidate(fake::kProcess, fake::kObject,
                                                    mainVtable, fake::kRowVtable,
                                                    output, error);
    std::fclose(output);
    check(limited && budgetApplied && gReadLimitHit &&
          gRemoteReadBytes == kMaxScanBytes,
          "observation stops when repeated samples exhaust the total read budget");

    fake::reset();
    fake::sorted_tree(0, fake::kHead);
    fake::memory.write(fake::kObject, 0, mainVtable);
    fake::sleepHook = exhaust_window_on_sleep;
    output = std::tmpfile();
    error.clear();
    if (!output) {
        check(false, "temporary output for observation window test is available");
        return;
    }
    const bool noSecondSample =
        !observe_sorted_candidate(fake::kProcess, fake::kObject, mainVtable,
                                  fake::kRowVtable, output, error);
    std::fclose(output);
    check(noSecondSample && error == "Observation window elapsed before a second sample",
          "observation rejects a window containing only the baseline");
}

void test_process_and_version_guards() {
    DWORD pid = 0;
    std::string error;
    fake::reset();
    wchar_t executable[] = L"axiom_filter_probe.exe";
    wchar_t badOption[] = L"--invalid";
    wchar_t* args[] = {executable, badOption};
    check(axiom_probe_entry_not_run(2, args) == 2 && fake::openCalls == 0,
          "invalid options are rejected before opening a process");

    fake::reset();
    fake::processCount = 0;
    check(!find_locator_pid(pid, error) &&
          error == "ImbalanceLocator.exe is not running",
          "missing Locator is reported");

    fake::reset();
    fake::failProcessEnumeration = true;
    LocatorProcess incomplete;
    error.clear();
    check(!open_locator(incomplete, error) && fake::openCalls == 0 &&
          error == "Process32NextW failed during enumeration (win32=5)",
          "incomplete process enumeration is rejected before opening");

    fake::reset();
    fake::processCount = 2;
    LocatorProcess ambiguous;
    error.clear();
    check(!open_locator(ambiguous, error) && fake::openCalls == 0 &&
          error == "Multiple Locator processes found; refusing ambiguous target",
          "multiple Locator processes are rejected before opening");

    fake::reset();
    LocatorProcess unknownVersion;
    error.clear();
    const bool opened = open_locator(unknownVersion, error);
    check(!opened && fake::openCalls == 1 && fake::moduleCalls == 0 &&
          error == "Unsupported Locator image hash; refusing unknown memory layout",
          "mismatched image hash is rejected before memory lookup");
    if (unknownVersion.handle) fake::close_handle(unknownVersion.handle);
}

void test_growing_module_list() {
    fake::reset();
    fake::growModuleList = true;
    uintptr_t base = 0;
    std::string error;
    check(!find_locator_module(fake::kProcess, base, error) &&
          fake::moduleCalls == 2 &&
          error == "Module list grew during enumeration",
          "growing module list is rejected before examining incomplete data");

    fake::reset();
    fake::invalidModuleListSize = true;
    error.clear();
    check(!find_locator_module(fake::kProcess, base, error) &&
          fake::moduleCalls == 1 && error == "Invalid module list size",
          "invalid module list size is rejected");
}

void test_explicit_process_selection() {
    wchar_t executable[] = L"axiom_filter_probe.exe";
    wchar_t selection[] = L"--pid";
    wchar_t sorted[] = L"--candidate-sorted";
    wchar_t selectedPid[] = L"101";
    wchar_t otherPid[] = L"999";
    wchar_t invalidPid[] = L"4294967296";
    wchar_t* valid[] = {executable, sorted, selection, selectedPid};
    wchar_t* wrong[] = {executable, selection, otherPid, sorted};
    wchar_t* invalid[] = {executable, sorted, selection, invalidPid};

    fake::reset();
    fake::processCount = 2;
    check(axiom_probe_entry_not_run(4, valid) == 1 && fake::openCalls == 1 &&
          fake::lastOpenPid == 101 && fake::moduleCalls == 0 && fake::readCalls == 0,
          "explicit PID selects the requested instance but still rejects its unknown image hash");

    fake::reset();
    fake::processCount = 0;
    check(axiom_probe_entry_not_run(4, wrong) == 1 && fake::openCalls == 0,
          "a PID matching an unrelated process is rejected before opening");

    fake::reset();
    fake::processCount = 2;
    fake::failProcessEnumeration = true;
    check(axiom_probe_entry_not_run(4, valid) == 1 && fake::openCalls == 0,
          "explicit PID does not bypass incomplete process enumeration");

    fake::reset();
    check(axiom_probe_entry_not_run(4, invalid) == 2 && fake::openCalls == 0,
          "overflowing PID is rejected before enumeration");
}

void test_object_lookup() {
    fake::reset();
    constexpr uintptr_t vtable = 0xABCDEF00;
    constexpr uintptr_t end = 0x00007FFFFFFF0000ULL;
    fake::regions.push_back({fake::kObject, 0x1000, MEM_COMMIT,
                             MEM_PRIVATE, PAGE_READWRITE});
    fake::regions.push_back({fake::kObject + 0x1000,
                             end - (fake::kObject + 0x1000),
                             MEM_FREE, 0, 0});
    fake::memory.add(fake::kObject, 0x1000);
    fake::memory.write(fake::kObject, 0x80, vtable);
    uintptr_t object = 0;
    std::string error;
    check(find_unique_main_object(fake::kProcess, vtable, object, error) &&
          object == fake::kObject + 0x80,
          "unique object is found in simulated private memory");

    fake::memory.write(fake::kObject, 0x100, vtable);
    error.clear();
    check(!find_unique_main_object(fake::kProcess, vtable, object, error) &&
          error == "Multiple Locator objects match the verified vtable",
          "multiple object matches are rejected");

    fake::memory.failingAddress = fake::kObject;
    error.clear();
    check(!find_unique_main_object(fake::kProcess, vtable, object, error) &&
          error == "ReadProcessMemory failed during bounded object lookup",
          "object lookup read failure is rejected");

    fake::regions.clear();
    error.clear();
    check(!find_unique_main_object(fake::kProcess, vtable, object, error) &&
          error == "VirtualQueryEx failed during bounded object lookup",
          "object lookup query failure is rejected");
}

void test_total_remote_read_limit() {
    fake::reset();
    fake::memory.add(fake::kObject, 16);
    gRemoteReadBytes = kMaxScanBytes - 8;
    std::array<unsigned char, 8> buffer{};
    const bool first = read_exact(fake::kProcess, fake::kObject,
                                  buffer.data(), buffer.size());
    const bool second = read_exact(fake::kProcess, fake::kObject,
                                   buffer.data(), 1);
    check(first && !second && gRemoteReadBytes == kMaxScanBytes &&
          gReadLimitHit && fake::readCalls == 1,
          "all remote reads share a strict 128 MiB limit");
}

void test_offline_comparison_input() {
    std::vector<std::string> keys;
    std::string error;
    const std::string candidate = std::string("Locator PID: 123\r\n") +
        kSortedCaptureHeader + "2\r\nXYZ.NQ_NSDQ\r\nABC.NQ_NSDQ\r\n";
    check(parse_saved_keys(candidate, SavedKeysKind::candidate, keys, error) &&
          keys == std::vector<std::string>{"ABC.NQ_NSDQ", "XYZ.NQ_NSDQ"},
          "offline comparison accepts sorted-mode output in any row order");
    check(!parse_saved_keys("Locator PID: 123\nCandidate ticker map "
                            "(not verified as filtered rows): 0\n",
                            SavedKeysKind::candidate, keys, error),
          "offline comparison refuses output from the viewport-dependent map");
    check(parse_saved_keys("\xef\xbb\xbf" "AXIOM_REFERENCE_KEYS_V1 count=0\n",
                           SavedKeysKind::reference, keys, error) && keys.empty(),
          "an explicitly empty reference with a UTF-8 BOM is accepted");
    check(!parse_saved_keys("AXIOM_REFERENCE_KEYS_V1 count=1\nABC.NQ_NSDQ",
                            SavedKeysKind::reference, keys, error),
          "unterminated final row is rejected");
    check(!parse_saved_keys("AXIOM_REFERENCE_KEYS_V1 count=2\nABC.NQ_NSDQ\n",
                            SavedKeysKind::reference, keys, error),
          "an incomplete reference cannot count as a match");
    check(!parse_saved_keys("AXIOM_REFERENCE_KEYS_V1 count=1\nABC.NQ_NSDQ\nEXTRA.NQ_NSDQ\n",
                            SavedKeysKind::reference, keys, error),
          "unexpected rows after the declared count are rejected");
    check(!parse_saved_keys("AXIOM_REFERENCE_KEYS_V1 count=2\nABC.NQ_NSDQ\nABC.NQ_NSDQ\n",
                            SavedKeysKind::reference, keys, error),
          "duplicate reference keys are rejected");
}
}  // namespace

int main() {
    test_empty_and_populated();
    test_corruption_and_read_failure();
    test_changing_snapshot();
    test_sorted_model_candidate();
    test_partial_rebuild_counterexample();
    test_known_rebuild_is_rejected();
    test_sorted_observation();
    test_process_and_version_guards();
    test_explicit_process_selection();
    test_growing_module_list();
    test_object_lookup();
    test_total_remote_read_limit();
    test_offline_comparison_input();
    std::printf("%d cases, %d failures\n", cases, failures);
    return failures == 0 ? 0 : 1;
}
