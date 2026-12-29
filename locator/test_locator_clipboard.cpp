#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cwchar>
#include <map>
#include <random>
#include <thread>
#include <unordered_map>
#include <vector>

namespace simulated {
const HWND locator_window = reinterpret_cast<HWND>(101);
const HWND foreign_window = reinterpret_cast<HWND>(102);
const HWND restore_window = reinterpret_cast<HWND>(103);
constexpr DWORD locator_pid = 201;
constexpr UINT html_format = 0xC001;
constexpr UINT source_rfh = 0xC002;
constexpr UINT source_url = 0xC003;

struct Clipboard {
    HWND owner = nullptr;
    HWND opener = nullptr;
    std::unordered_map<UINT, HGLOBAL> data;
    DWORD sequence = 10;
    bool open = false;
    bool busy = false;
    bool render_changes_sequence = false;
    bool enumeration_fails = false;
    UINT failed_restore_format = 0;
    unsigned reads = 0;
    unsigned clears = 0;
    std::vector<UINT> formats;

    void clear_data() {
        for (const auto& entry : data) GlobalFree(entry.second);
        data.clear();
        formats.clear();
    }

    void reset() {
        clear_data();
        *this = Clipboard{};
    }

    void add(UINT format, const void* bytes, size_t count) {
        HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, count);
        void* target = GlobalLock(block);
        std::memcpy(target, bytes, count);
        GlobalUnlock(block);
        data.emplace(format, block);
        formats.push_back(format);
    }

    bool contains(UINT format, const void* bytes, size_t count) const {
        if (!data.count(format) || GlobalSize(data.at(format)) < count) return false;
        const auto* target = GlobalLock(data.at(format));
        if (!target) return false;
        const bool same = std::memcmp(target, bytes, count) == 0;
        GlobalUnlock(data.at(format));
        return same;
    }

    void copy(HWND from, const wchar_t* text, bool terminated = true) {
        reset();
        ++sequence;
        owner = from;
        add(CF_UNICODETEXT, text, (std::wcslen(text) + 1) * sizeof(wchar_t));
        if (!terminated) {
            const HGLOBAL block = data.at(CF_UNICODETEXT);
            auto* buffer = static_cast<wchar_t*>(GlobalLock(block));
            std::fill(buffer + std::wcslen(text), buffer + GlobalSize(block) / sizeof(wchar_t), L'X');
            GlobalUnlock(block);
        }
    }
} clip;

BOOL open(HWND window) {
    if (clip.busy || clip.open) return FALSE;
    clip.open = true;
    clip.opener = window;
    return TRUE;
}

BOOL close() {
    clip.open = false;
    clip.opener = nullptr;
    return TRUE;
}

DWORD sequence() { return clip.sequence; }
HWND owner() { return clip.owner; }

int format_name(UINT format, wchar_t* out, int capacity) {
    const wchar_t* name = format == html_format ? L"HTML Format" :
                          format == source_rfh ? L"Chromium internal source RFH token" :
                          format == source_url ? L"Chromium internal source URL" :
                          L"Private OLE example";
    if (wcsncpy_s(out, capacity, name, _TRUNCATE) != 0) return 0;
    return static_cast<int>(std::wcslen(out));
}

DWORD get_pid(HWND window, DWORD* pid) {
    if (window != locator_window && window != foreign_window) return 0;
    if (pid) *pid = window == locator_window ? locator_pid : locator_pid + 1;
    return 42;
}

struct KeyPost {
    HWND window;
    UINT message;
    WPARAM key;
    LPARAM data;
};
std::vector<KeyPost> key_posts;
bool fail_key_down = false;
const HKL locator_layout = reinterpret_cast<HKL>(301);

HKL keyboard_layout(DWORD thread) {
    return thread == 42 ? locator_layout : nullptr;
}

UINT scan_code(UINT key, UINT kind, HKL layout) {
    if (kind != MAPVK_VK_TO_VSC || layout != locator_layout) return 0;
    switch (key) {
        case VK_LCONTROL: return 0x1d;
        case 'A': return 0x1e;
        case 'C': return 0x2e;
    }
    return 0;
}

BOOL post_key(HWND window, UINT message, WPARAM key, LPARAM data) {
    key_posts.push_back({window, message, key, data});
    return !(fail_key_down && message == WM_KEYDOWN && key == 'C');
}

UINT enum_formats(UINT previous) {
    if (clip.enumeration_fails) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    auto it = clip.formats.begin();
    if (previous) {
        it = std::find(it, clip.formats.end(), previous);
        if (it != clip.formats.end()) ++it;
    }
    return it == clip.formats.end() ? 0 : *it;
}

HANDLE get_data(UINT format) {
    ++clip.reads;
    if (clip.render_changes_sequence) ++clip.sequence;
    const auto found = clip.data.find(format);
    return clip.open && found != clip.data.end() ? found->second : nullptr;
}

BOOL empty() {
    if (!clip.open || clip.opener != restore_window) return FALSE;
    ++clip.clears;
    ++clip.sequence;
    clip.clear_data();
    clip.owner = clip.opener;
    return TRUE;
}

HANDLE set_data(UINT format, HANDLE data) {
    if (clip.failed_restore_format == format || !clip.open || clip.owner != clip.opener) return nullptr;
    ++clip.sequence;
    clip.formats.push_back(format);
    clip.data.emplace(format, data);
    return data;
}
}

#define OpenClipboard simulated::open
#define CloseClipboard simulated::close
#define GetClipboardSequenceNumber simulated::sequence
#define GetClipboardOwner simulated::owner
#define GetWindowThreadProcessId simulated::get_pid
#define GetKeyboardLayout simulated::keyboard_layout
#define MapVirtualKeyExW simulated::scan_code
#define PostMessageA simulated::post_key
#define GetClipboardFormatNameW simulated::format_name
#define EnumClipboardFormats simulated::enum_formats
#define GetClipboardData simulated::get_data
#define EmptyClipboard simulated::empty
#define SetClipboardData simulated::set_data
#include "imbalance_order.cpp"

namespace {
int failures = 0;
int cases = 0;

void check(bool condition, const char* name) {
    ++cases;
    if (condition) std::printf("PASS: %s\n", name);
    else {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", name);
    }
}

// ---- Axiom 0.54 display-set memory source ----
// The fake builds the Locator's layout from real MSVC containers in this process and is
// read through the production code with real ReadProcessMemory/VirtualQueryEx calls.
namespace memfake {
constexpr uintptr_t kBase = 0x13A5C0000000ULL;   // stands in for the Locator module base
struct Row {   // ImbalanceLocatorDisplayData prefix: vtable, then the row key
    uintptr_t vtable = kBase + locator_mem::kRowVtableRva;
    std::string key;
    explicit Row(std::string k) : key(std::move(k)) {}
};
static_assert(offsetof(Row, key) == 8 && sizeof(std::string) == 32, "MSVC release string layout");
using DisplayMap = std::map<std::string, Row*>;
static_assert(sizeof(DisplayMap) == 16, "MSVC release map layout");
struct Model {
    unsigned char pad[locator_mem::kDisplayMapOffset];
    DisplayMap map;
};
static_assert(offsetof(Model, map) == locator_mem::kDisplayMapOffset, "display map offset");
struct alignas(16) MainObject {
    unsigned char bytes[0x700] = {};
};

struct Fake {
    MainObject main;
    Model* model = new Model();
    std::vector<Row*> rows;
    Fake() {
        set<uintptr_t>(0, kBase + locator_mem::kMainVtableRva);
        set<Model*>(locator_mem::kModelOffset, model);
    }
    ~Fake() {
        model->map.clear();
        for (Row* r : rows) delete r;
        delete model;
        SecureZeroMemory(main.bytes, sizeof(main.bytes));   // leave no stale candidate behind
    }
    template <typename T>
    void set(size_t offset, T value) { std::memcpy(main.bytes + offset, &value, sizeof(value)); }
    Row* add(const std::string& key) {
        Row* row = new Row(key);
        rows.push_back(row);
        model->map[key] = row;
        return row;
    }
    void lock(DWORD owner) { set<DWORD>(locator_mem::kRebuildLockOffset, owner); }
    uintptr_t object() const { return reinterpret_cast<uintptr_t>(main.bytes); }
    uint64_t* size_field() { return reinterpret_cast<uint64_t*>(reinterpret_cast<unsigned char*>(&model->map) + 8); }
};

locator_mem::Target self_target() {
    return {GetCurrentProcess(), locator_mem::process_read, locator_mem::process_query, kBase};
}
}  // namespace memfake

void memory_source_tests() {
    using namespace locator_mem;
    using Set = std::unordered_set<std::string>;
    const Target target = memfake::self_target();
    Set symbols;
    size_t rows = 0;
    {
        memfake::Fake fake;
        fake.add("ABC.NQ_NSDQ");
        fake.add("XYZ.NQ_NSDQ");
        fake.add("APUS.AM_NYSE");
        memfake::Row* long_row = fake.add("LONGERNAME.NQ_SOURCEX");
        fake.add("NOTASYMBOL_X");
        const char* error = read_display_symbols(target, fake.object(), symbols, &rows);
        check(!error && rows == 5 && symbols == Set{"ABC.NQ", "XYZ.NQ", "APUS.AM", "LONGERNAME.NQ"},
              "memory source reads the Locator display set, including heap-stored keys");

        fake.lock(4242);
        check(read_display_symbols(target, fake.object(), symbols) == kBusy,
              "a held Locator rebuild lock is reported as busy, not as a list");
        fake.lock(0);

        fake.set<uintptr_t>(0, memfake::kBase + 0x10);
        error = read_display_symbols(target, fake.object(), symbols);
        check(error && !is_transient(error), "an object of the wrong type is a hard failure");
        fake.set<uintptr_t>(0, memfake::kBase + kMainVtableRva);

        fake.rows[1]->vtable = memfake::kBase;
        check(read_display_symbols(target, fake.object(), symbols) == kTorn,
              "a display row of the wrong type is rejected");
        fake.rows[1]->vtable = memfake::kBase + kRowVtableRva;

        const uint64_t real_size = *fake.size_field();
        *fake.size_field() = real_size + 1;
        check(read_display_symbols(target, fake.object(), symbols) == kTorn,
              "a stored count that does not match the tree is rejected");
        *fake.size_field() = kMaxRows + 1;
        error = read_display_symbols(target, fake.object(), symbols);
        check(error && !is_transient(error), "an out-of-range count is a hard failure");
        *fake.size_field() = real_size;

        long_row->key[3] = '\n';
        check(read_display_symbols(target, fake.object(), symbols) == kTorn,
              "a non-printable row key is rejected");
        long_row->key[3] = 'G';

        fake.set<memfake::Model*>(kModelOffset, nullptr);
        error = read_display_symbols(target, fake.object(), symbols);
        check(error && !is_transient(error), "a missing display model is a hard failure");
        fake.set<memfake::Model*>(kModelOffset, fake.model);
        check(!read_display_symbols(target, fake.object(), symbols, &rows) && rows == 5,
              "the reader recovers once the layout is valid again");
    }
    {
        memfake::Fake empty;
        check(!read_display_symbols(target, empty.object(), symbols, &rows) && rows == 0 && symbols.empty(),
              "an empty display set is a valid empty list");
    }
    {
        struct Counting { unsigned reads = 0; } counter;
        Target counted = target;
        counted.ctx = &counter;
        counted.read = [](void* ctx, uintptr_t address, void* out, size_t size) {
            ++static_cast<Counting*>(ctx)->reads;
            return process_read(GetCurrentProcess(), address, out, size);
        };
        memfake::Fake fake;
        fake.add("ABC.NQ_NSDQ");
        fake.add("XYZ.NQ_NSDQ");
        ReadCache cache;
        const bool first = !read_display_symbols(counted, fake.object(), symbols, &rows, &cache);
        const unsigned confirm_reads = counter.reads;
        counter.reads = 0;
        const bool again = !read_display_symbols(counted, fake.object(), symbols, &rows, &cache);
        const unsigned steady_reads = counter.reads;
        counter.reads = 0;
        fake.add("NEW.NQ_NSDQ");
        const bool changed = !read_display_symbols(counted, fake.object(), symbols, &rows, &cache);
        const unsigned change_reads = counter.reads;
        check(first && again && changed && cache.valid && symbols.count("NEW.NQ") == 1 &&
                  steady_reads * 2 == confirm_reads && change_reads > steady_reads * 2 - 1,
              "an unchanged list needs one traversal; a changed list is confirmed by two");
    }
    std::string sym;
    check(key_symbol("MRVL.NQ_NSDQ", sym) && sym == "MRVL.NQ" && key_symbol("BRK.B.NY_NYSE", sym) &&
              sym == "BRK.B.NY" && key_symbol("ABC.NQ", sym) && sym == "ABC.NQ",
          "row keys map to the same symbols as the IMBAL_SNAP index");
    check(!key_symbol("NODOT_NSDQ", sym) && !key_symbol("ABCDEFGHIJKLMNO.NQ_X", sym) &&
              !key_symbol("AB^C.NQ_X", sym) && !key_symbol("A_X", sym),
          "row keys that are not order symbols are ignored");
    {
        memfake::Fake fake;
        fake.add("ABC.NQ_NSDQ");
        memfake::MainObject decoy;   // vtable value only, as a stale copy would have
        const uintptr_t vtable = memfake::kBase + kMainVtableRva;
        std::memcpy(decoy.bytes, &vtable, sizeof(vtable));
        DWORD junk_lock = 7;
        std::memcpy(decoy.bytes + kRebuildLockOffset, &junk_lock, sizeof(junk_lock));
        uintptr_t found = 0;
        const char* error = find_main_object(target, found);
        check(!error && found == fake.object(),
              "the object search picks the single candidate with a valid display set");
        fake.lock(99);
        check(find_main_object(target, found) == kBusy,
              "the object search waits while the valid candidate is locked");
        fake.lock(0);
        memfake::MainObject* clone = new memfake::MainObject(fake.main);
        error = find_main_object(target, found);
        check(error && std::strstr(error, "multiple"), "two valid Locator objects are refused as ambiguous");
        SecureZeroMemory(clone->bytes, sizeof(clone->bytes));
        delete clone;
        SecureZeroMemory(decoy.bytes, sizeof(decoy.bytes));
    }
    {
        auto publish = [](Set symbols, long long started) {
            unsigned version = 0;
            std::vector<std::string> added, removed;
            publish_memory_whitelist(symbols, started, version, added, removed);
        };
        publish({"A.NQ", "B.NQ"}, 100);
        check(g_whitelist == Set{"A.NQ", "B.NQ"},
              "new symbols are published on the first verified read");
        publish({"A.NQ"}, 1000);
        check(g_whitelist == Set{"A.NQ"} && !locator_excludes_for_cancel("B.NQ"),
              "first verified absence blocks a new order but notifies no cancellation");
        publish({"A.NQ"}, 1000 + kRemovalConfirmUs - 1);
        check(!locator_excludes_for_cancel("B.NQ"), "cancellation waits for the confirmation time");
        const unsigned first_version = g_wl_ver.load();
        publish({"A.NQ"}, 1000 + kRemovalConfirmUs);
        check(locator_excludes_for_cancel("B.NQ") && g_wl_ver.load() != first_version,
              "confirmed absence wakes cancellation monitoring without a list change");
        publish({}, 50000);
        publish({"A.NQ"}, 60000);
        publish({}, 70000);
        publish({}, 85000);
        check(g_whitelist.empty() && !locator_excludes_for_cancel("A.NQ"),
              "a restored symbol restarts its cancellation timer on the next absence");
        publish({"A.NQ"}, 100000);
        g_whitelist_ready.store(false);
        g_wl_clip_started_us.store(0);
        publish({}, 150000);
        check(g_whitelist.empty() && !locator_excludes_for_cancel("A.NQ"),
              "first verified absence after a read outage still defers cancellation");
        g_wl_cancel_removals.pending.clear();
    }
    {
        // A writer keeps changing the map the way a live table does while the reader polls.
        // Every accepted read must be made only of real keys and contain the rows the writer
        // never touches.
        memfake::Fake fake;
        std::vector<std::string> fixed = {"FIX1.NQ_NSDQ", "FIX2.NQ_NSDQ", "FIX3.NY_NYSE"};
        for (const auto& key : fixed) fake.add(key);
        std::vector<std::string> pool;
        for (int i = 0; i < 60; ++i) pool.push_back("P" + std::to_string(i) + ".NQ_NSDQ");
        std::atomic<bool> stop{false};
        std::atomic<int> pace_us{0};   // 0 = hammer the map; otherwise one change per pace_us
        std::thread writer([&] {
            std::mt19937 rng(12345);
            auto& map = fake.model->map;
            auto erase = [&](const std::string& k) {   // rows are freed like a live table's
                auto it = map.find(k);
                if (it == map.end()) return;
                memfake::Row* row = it->second;
                map.erase(it);
                delete row;
            };
            unsigned step = 0;
            while (!stop.load()) {
                const std::string& key = pool[rng() % pool.size()];
                if (++step % 50 == 0) {   // whole-table rebuild under the lock
                    fake.lock(1);
                    for (const auto& p : pool) erase(p);
                    for (int i = 0; i < 20; ++i) {
                        const std::string& k = pool[rng() % pool.size()];
                        if (!map.count(k)) map[k] = new memfake::Row(k);
                    }
                    fake.lock(0);
                } else if (map.count(key)) {
                    erase(key);   // unlocked single-row change
                } else {
                    map[key] = new memfake::Row(key);
                }
                if (const int pace = pace_us.load()) {
                    const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(pace);
                    while (std::chrono::steady_clock::now() < until) YieldProcessor();
                }
            }
            for (const auto& p : pool) erase(p);
        });
        Set allowed;
        for (const auto& key : fixed) { key_symbol(key, sym); allowed.insert(sym); }
        const Set fixed_symbols = allowed;
        for (const auto& key : pool) { key_symbol(key, sym); allowed.insert(sym); }
        struct Tally { unsigned accepted = 0, retried = 0, foreign = 0, missing_fixed = 0, hard = 0; };
        auto race = [&](int seconds) {
            Tally tally;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
            while (std::chrono::steady_clock::now() < deadline) {
                const char* error = read_display_symbols(target, fake.object(), symbols);
                if (!error) {
                    ++tally.accepted;
                    for (const auto& s : symbols) tally.foreign += !allowed.count(s);
                    for (const auto& s : fixed_symbols) tally.missing_fixed += !symbols.count(s);
                } else if (is_transient(error)) {
                    ++tally.retried;
                } else {
                    ++tally.hard;
                }
            }
            return tally;
        };
        const Tally hammer = race(2);          // writer at full CPU speed
        pace_us.store(100);                    // 10,000 changes per second
        const Tally paced = race(2);
        stop.store(true);
        writer.join();
        for (const Tally* t : {&hammer, &paced})
            std::printf("    %s writer: accepted=%u retried=%u hard=%u foreign=%u missing_fixed=%u\n",
                        t == &hammer ? "unpaced" : "10k/s", t->accepted, t->retried, t->hard,
                        t->foreign, t->missing_fixed);
        check(hammer.foreign == 0 && hammer.missing_fixed == 0 && hammer.hard == 0 &&
                  paced.foreign == 0 && paced.missing_fixed == 0 && paced.hard == 0,
              "reads racing a live writer never accept foreign keys or drop untouched rows");
        check(paced.accepted > 1000, "a writer changing 10,000 times a second still leaves frequent verified reads");
    }
}
}

int main() {
    using namespace simulated;
    const auto is_post = [](size_t index, UINT message, WPARAM key, DWORD data) {
        const auto& post = key_posts[index];
        return post.window == locator_window && post.message == message &&
               post.key == key && post.data == data;
    };
    const bool selected = post_ctrl_key(locator_window, 'A');
    const bool copied_keys = post_ctrl_key(locator_window, 'C');
    check(selected && copied_keys && key_posts.size() == 8 &&
          is_post(0, WM_KEYDOWN, VK_CONTROL, 0x001d0001) &&
          is_post(1, WM_KEYDOWN, 'A', 0x001e0001) &&
          is_post(2, WM_KEYUP, 'A', 0xc01e0001) &&
          is_post(3, WM_KEYUP, VK_CONTROL, 0xc01d0001) &&
          is_post(4, WM_KEYDOWN, VK_CONTROL, 0x001d0001) &&
          is_post(5, WM_KEYDOWN, 'C', 0x002e0001) &&
          is_post(6, WM_KEYUP, 'C', 0xc02e0001) &&
          is_post(7, WM_KEYUP, VK_CONTROL, 0xc01d0001),
          "select and copy use their own scan codes in the target keyboard layout");
    key_posts.clear();
    fail_key_down = true;
    check(!post_ctrl_key(locator_window, 'C') && key_posts.size() == 3 &&
          is_post(2, WM_KEYUP, VK_CONTROL, 0xc01d0001),
          "a failed copy key-down still releases the posted Control key");
    key_posts.clear();
    fail_key_down = false;
    check(!post_ctrl_key(locator_window, 'E') && !post_ctrl_key(nullptr, 'C') && key_posts.empty(),
          "unmapped keys or missing target windows do not post keyboard messages");

    ClipboardBackup backup;
    clip.copy(foreign_window, L"previous");
    check(!backup_clipboard(backup) && backup.formats.size() == 1 &&
          clip.clears == 0 && !clip.open, "backup reads plain text without modifying clipboard");

    std::wstring result;
    ClipboardCopyRetry retry;
    const auto read = [&] {
        return read_locator_copy(restore_window, locator_pid, backup, result, retry) == nullptr;
    };
    clip.copy(locator_window, L"Sym\tSide\nABC.NQ\tB\n");
    ++clip.sequence;
    bool copied = read();
    std::unordered_set<std::string> symbols;
    parse_symbols_from_clip(result, symbols);
    check(copied && symbols.size() == 1 && symbols.count("ABC.NQ") == 1 &&
          clip.contains(CF_UNICODETEXT, L"previous", sizeof(L"previous")) &&
          clip.owner == restore_window && clip.clears == 1 && !clip.open,
          "changed Locator text yields symbols and restores previous plain text");

    result.clear();
    clip.copy(foreign_window, L"WRONG.NQ\tB\n");
    ++clip.sequence;
    check(!read() && result.empty() && clip.reads == 0 && clip.clears == 0 &&
          clip.owner == foreign_window, "changed clipboard from another process is untouched");

    clip.copy(locator_window, L"OLD.NQ\tB\n");
    check(!read() && clip.sequence == backup.sequence && clip.reads == 0 && clip.clears == 0,
          "unchanged Locator clipboard cannot authorize an order");

    ++clip.sequence;
    clip.busy = true;
    check(!read() && retry == ClipboardCopyRetry::unavailable && clip.clears == 0 && !clip.open,
          "busy clipboard is not modified and the same backup can be retried");
    const char* backup_error = backup_clipboard(backup);
    check(backup_error && std::strstr(backup_error, "busy") && clip.clears == 0,
          "busy clipboard reports a distinct backup failure");

    clip.copy(foreign_window, L"keep me");
    const bool saved = !backup_clipboard(backup);
    clip.copy(locator_window, L"PARTIAL.NQ", false);
    ++clip.sequence;
    check(saved && !read() && result.empty() && clip.clears == 1 && !clip.open &&
          clip.contains(CF_UNICODETEXT, L"keep me", sizeof(L"keep me")),
          "malformed Locator text blocks authorization but still restores the backup");

    clip.copy(locator_window, L"ABC.NQ\tB\n");
    ++clip.sequence;
    clip.render_changes_sequence = true;
    check(!read() && result.empty() && clip.clears == 0,
          "sequence changing during data retrieval does not authorize or overwrite");

    clip.copy(foreign_window, L"rich text");
    const char markup[] = "<b>rich text</b>";
    const unsigned char token[] = {0xAA, 0x00, 0xBB};
    const char url[] = "https://example.invalid/";
    const DWORD locale = 0x0409;
    clip.add(html_format, markup, sizeof(markup));
    clip.add(source_rfh, token, sizeof(token));
    clip.add(source_url, url, sizeof(url));
    clip.add(CF_LOCALE, &locale, sizeof(locale));
    const auto expected_formats = clip.formats;
    const bool rich_saved = !backup_clipboard(backup);
    clip.copy(locator_window, L"ABC.NQ\tB\n");
    ++clip.sequence;
    clip.busy = true;
    const bool retained = !read() && retry == ClipboardCopyRetry::unavailable && clip.clears == 0;
    clip.busy = false;
    check(rich_saved && retained && read() && clip.formats == expected_formats &&
          clip.contains(CF_UNICODETEXT, L"rich text", sizeof(L"rich text")) &&
          clip.contains(html_format, markup, sizeof(markup)) &&
          clip.contains(source_rfh, token, sizeof(token)) && clip.contains(source_url, url, sizeof(url)) &&
          clip.contains(CF_LOCALE, &locale, sizeof(locale)),
          "HTML, Chromium metadata and text survive a busy verification and are restored byte-for-byte");

    result.clear();
    const bool saved_again = !backup_clipboard(backup);
    clip.copy(locator_window, L"ABC.NQ\tB\n");
    clip.sequence = backup.sequence + 1;
    clip.failed_restore_format = html_format;
    check(saved_again && !read() && result.empty() && !clip.open &&
          !clip.data.count(html_format) && clip.contains(source_rfh, token, sizeof(token)) &&
          clip.contains(source_url, url, sizeof(url)),
          "partial restore blocks authorization but does not discard later formats");

    clip.copy(foreign_window, L"rich text");
    clip.formats.push_back(CF_BITMAP);
    backup_error = backup_clipboard(backup);
    check(backup_error && std::strstr(backup_error, "unsupported") &&
          clip.reads == 0 && clip.clears == 0,
          "existing non-text clipboard formats are not overwritten");

    clip.copy(foreign_window, L"rich text");
    clip.formats.push_back(source_url);
    backup_error = backup_clipboard(backup);
    check(backup_error && std::strstr(backup_error, "could not be backed up") && clip.clears == 0,
          "a supported but unreadable format blocks the copy without discarding data");

    clip.reset();
    clip.enumeration_fails = true;
    check(backup_clipboard(backup) && clip.clears == 0 && !clip.open,
          "format enumeration failure is not treated as empty");

    clip.reset();
    check(!backup_clipboard(backup) && backup.formats.empty() && backup.sequence == clip.sequence,
          "empty clipboard can be saved");
    clip.copy(locator_window, L"ABC.NQ\tB\n");
    ++clip.sequence;
    check(read() && clip.formats.empty() && clip.clears == 1 && !clip.open,
          "previously empty clipboard is restored only after a valid copy");

    clip.reset();
    memory_source_tests();
    std::printf("%d clipboard and memory-source checks, %d failure(s)\n", cases, failures);
    return failures ? 1 : 0;
}
