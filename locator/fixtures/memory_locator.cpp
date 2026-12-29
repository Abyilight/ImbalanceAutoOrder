// memory_locator.cpp - isolated stand-in for the Axiom 0.54 ImbalanceLocator, for end-to-end
// tests of the engine's memory list source. Built as ImbalanceLocator.exe in a test folder.
// It publishes a private IMBAL_SNAP_ISOLATED_<pid> section and keeps the Locator's display
// set layout (main object -> model -> std::map of display rows) in its own heap, with the
// vtable values the engine expects relative to this exe's module base. A churn thread keeps
// changing non-symbol rows (and rebuilds them under the lock) so the reader always races
// live writes. Flag files in the working folder drive the visible list:
//   remove.flag  removes QA001.NY     add.flag  adds QA003.NY
//   series.flag  adds QA004..QA009, one every 250 ms     quit.flag  exits
// Every list change prints "ADD|REMOVE <symbol> us=<UTC microseconds>".
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr uintptr_t kMainVtableRva = 0x67BB80;
constexpr uintptr_t kRowVtableRva = 0x820A88;
constexpr size_t kModelOffset = 0xE8;
constexpr size_t kLockOffset = 0x6E4;
constexpr size_t kMapOffset = 0x14A0;

struct Row {
    uintptr_t vtable;
    std::string key;
};
using DisplayMap = std::map<std::string, Row*>;
struct Model {
    unsigned char pad[kMapOffset];
    DisplayMap map;
};
static_assert(offsetof(Model, map) == kMapOffset, "display map offset");
struct alignas(16) MainObject {
    unsigned char bytes[0x700] = {};
};

uintptr_t g_base = 0;
MainObject* g_main = nullptr;
Model* g_model = nullptr;
std::mutex g_writers;   // serializes this process's own writers; the engine never takes it
std::atomic<bool> g_quit{false};

unsigned long long utc_us() {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    return ((static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10;
}

void set_lock(DWORD owner) { std::memcpy(g_main->bytes + kLockOffset, &owner, sizeof(owner)); }

void add_row(const std::string& key) {
    if (g_model->map.count(key)) return;
    g_model->map[key] = new Row{g_base + kRowVtableRva, key};
}

void erase_row(const std::string& key) {
    auto it = g_model->map.find(key);
    if (it == g_model->map.end()) return;
    Row* row = it->second;
    g_model->map.erase(it);
    delete row;   // freed like a live table's row
}

void show(const char* what, const std::string& symbol) {
    {
        std::lock_guard<std::mutex> lk(g_writers);
        if (std::strcmp(what, "ADD") == 0) add_row(symbol + "_NYSE");
        else erase_row(symbol + "_NYSE");
    }
    std::printf("%s %s us=%llu\n", what, symbol.c_str(), utc_us());
    std::fflush(stdout);
}

bool take_flag(const char* name) {
    if (GetFileAttributesA(name) == INVALID_FILE_ATTRIBUTES) return false;
    DeleteFileA(name);
    return true;
}

void churn() {
    unsigned step = 0;
    while (!g_quit.load()) {
        {
            std::lock_guard<std::mutex> lk(g_writers);
            const std::string key = "ZZ" + std::to_string(step % 40) + "_JUNK";   // never a symbol
            if (++step % 400 == 0) {
                set_lock(GetCurrentThreadId());
                for (int i = 0; i < 40; ++i) erase_row("ZZ" + std::to_string(i) + "_JUNK");
                for (int i = 0; i < 40; i += 3) add_row("ZZ" + std::to_string(i) + "_JUNK");
                set_lock(0);
            } else if (g_model->map.count(key)) {
                erase_row(key);
            } else {
                add_row(key);
            }
        }
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(500);
        while (std::chrono::steady_clock::now() < until) YieldProcessor();   // ~2,000 changes/s
    }
}
}  // namespace

int main() {
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const std::string name = "IMBAL_SNAP_ISOLATED_" + std::to_string(GetCurrentProcessId());
    HANDLE mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4 << 20, name.c_str());
    if (!mapping || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    auto* view = static_cast<unsigned char*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 4 << 20));
    if (!view) return 2;
    for (int i = 0; i < 10; ++i) {
        char symbol[16];
        std::snprintf(symbol, sizeof(symbol), "QA%03d.NY", i);
        unsigned char* row = view + i * 0x1000;
        std::memcpy(row, symbol, std::strlen(symbol));
        const long long size = 1000 + i;
        const long long price = 1050000000LL + 1000000LL * i;
        std::memcpy(row + 0x60, &size, sizeof(size));
        std::memcpy(row + 0x70, &price, sizeof(price));
        row[0x69] = i == 0 ? 'S' : 'B';
    }

    g_main = new MainObject();
    g_model = new Model();
    const uintptr_t main_vtable = g_base + kMainVtableRva;
    std::memcpy(g_main->bytes, &main_vtable, sizeof(main_vtable));
    std::memcpy(g_main->bytes + kModelOffset, &g_model, sizeof(g_model));
    {
        std::lock_guard<std::mutex> lk(g_writers);
        add_row("QA000.NY_NYSE");
        add_row("QA001.NY_NYSE");
    }
    std::printf("memory locator ready pid=%lu snapshot=%s\n", GetCurrentProcessId(), name.c_str());
    std::fflush(stdout);
    std::thread writer(churn);

    const auto stop_at = std::chrono::steady_clock::now() + std::chrono::seconds(150);
    while (std::chrono::steady_clock::now() < stop_at && !take_flag("quit.flag")) {
        if (take_flag("remove.flag")) show("REMOVE", "QA001.NY");
        if (take_flag("add.flag")) show("ADD", "QA003.NY");
        if (take_flag("series.flag")) {
            for (int i = 4; i <= 9; ++i) {
                char symbol[16];
                std::snprintf(symbol, sizeof(symbol), "QA%03d.NY", i);
                show("ADD", symbol);
                Sleep(250);
            }
        }
        Sleep(5);
    }
    g_quit.store(true);
    writer.join();
    UnmapViewOfFile(view);
    CloseHandle(mapping);
    return 0;
}
