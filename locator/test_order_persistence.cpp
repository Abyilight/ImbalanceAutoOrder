#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS
#include "imbalance_order.cpp"

namespace {
int failures = 0;
int cases = 0;
std::string prefix;

void check(bool condition, const char* name) {
    ++cases;
    if (condition) std::printf("PASS: %s\n", name);
    else {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", name);
    }
}

std::string reset_state(const char* suffix) {
    if (g_fired_f) {
        std::fclose(g_fired_f);
        g_fired_f = nullptr;
    }
    g_fired_day.clear();
    g_persistence_failed.store(false);
    g_cfg.engine_id = prefix + suffix;
    std::string path;
    fired_file_paths(path);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::fprintf(stderr, "FAIL: test state file already exists\n");
        std::exit(1);
    }
    return path;
}

void remove_state(const std::string& path) {
    if (g_fired_f) {
        std::fclose(g_fired_f);
        g_fired_f = nullptr;
    }
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(path.c_str())) {
        std::fprintf(stderr, "FAIL: could not delete test state (%lu)\n", GetLastError());
        ++failures;
    }
}

void test_persist_before_queue() {
    const std::string path = reset_state("_queue");
    std::unordered_set<std::string> loaded;
    check(fired_load(loaded) && loaded.empty(),
          "missing state starts with an empty set");
    MpQueue queue;
    OrderRequest order;
    order.symbol = "SIM.NQ";
    const QueuePushResult result = queue.push_persisted(order);
    loaded.clear();
    const bool present = fired_load(loaded) && loaded.count(order.symbol) == 1;
    OrderRequest popped;
    check(result == QueuePushResult::queued && present && queue.pop(popped) &&
          popped.symbol == order.symbol && popped.fired_day == today_str(),
          "record is present before queued order is consumed");
    remove_state(path);
}

void test_full_queue_does_not_persist() {
    const std::string path = reset_state("_full");
    MpQueue queue;
    OrderRequest order;
    order.symbol = "FULL.NQ";
    bool filled = true;
    for (int i = 0; i < MpQueue::CAP - 1; ++i)
        filled = queue.push(order) && filled;
    const QueuePushResult result = queue.push_persisted(order);
    check(filled && result == QueuePushResult::full &&
          GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
          !g_persistence_failed.load(),
          "full queue leaves symbol unpersisted and re-armable");
    remove_state(path);
}

void test_incomplete_state_blocks() {
    const std::string path = reset_state("_incomplete");
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        check(false, "create incomplete state");
        return;
    }
    const std::string partial = today_str() + "\nSIM.NQ";
    const bool wrote = std::fwrite(partial.data(), 1, partial.size(), file) == partial.size();
    const bool closed = std::fclose(file) == 0;
    std::unordered_set<std::string> loaded;
    MpQueue queue;
    OrderRequest order;
    order.symbol = "OTHER.NQ";
    const bool rejected = !fired_load(loaded) && g_persistence_failed.load();
    check(wrote && closed && rejected &&
          queue.push_persisted(order) == QueuePushResult::persistence_error,
          "incomplete state blocks loading and further enqueue");
    remove_state(path);
}

void test_invalid_symbol_blocks() {
    const std::string path = reset_state("_invalid_symbol");
    MpQueue queue;
    OrderRequest order;
    order.symbol = "BAD SYMBOL";
    OrderRequest popped;
    check(queue.push_persisted(order) == QueuePushResult::persistence_error &&
          g_persistence_failed.load() && !queue.pop(popped),
          "invalid symbol blocks persistence and queue publication");
    remove_state(path);
}

void test_future_date_blocks() {
    const std::string path = reset_state("_future");
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        check(false, "create future-dated state");
        return;
    }
    const bool wrote = std::fputs("9999-12-31\nSIM.NQ\n", file) >= 0;
    const bool closed = std::fclose(file) == 0;
    std::unordered_set<std::string> loaded;
    check(wrote && closed && !fired_load(loaded) && g_persistence_failed.load(),
          "future-dated state blocks ordering");
    remove_state(path);
}

void test_invalid_date_blocks() {
    const std::string path = reset_state("_invalid_date");
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        check(false, "create invalid-dated state");
        return;
    }
    const bool wrote = std::fputs("2000-02-30\nSIM.NQ\n", file) >= 0;
    const bool closed = std::fclose(file) == 0;
    std::unordered_set<std::string> loaded;
    check(wrote && closed && !fired_load(loaded) && g_persistence_failed.load(),
          "invalid calendar date blocks ordering");
    remove_state(path);
}

void test_previous_day_resets() {
    const std::string path = reset_state("_old");
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        check(false, "create previous-day state");
        return;
    }
    const bool wrote = std::fputs("2000-01-01\nOLD.NQ\n", file) >= 0;
    const bool closed = std::fclose(file) == 0;
    std::unordered_set<std::string> loaded;
    const bool empty = fired_load(loaded) && loaded.empty();
    MpQueue queue;
    OrderRequest order;
    order.symbol = "NEW.NQ";
    const bool queued = queue.push_persisted(order) == QueuePushResult::queued;
    loaded.clear();
    check(wrote && closed && empty && queued && fired_load(loaded) &&
          loaded.count("NEW.NQ") == 1 && loaded.count("OLD.NQ") == 0,
          "previous-day state resets only when a new order is persisted");
    remove_state(path);
}

void test_eastern_dates() {
    SYSTEMTIME utc{};
    utc.wYear = 2026;
    utc.wMonth = 3;
    utc.wDay = 8;
    utc.wHour = 4;
    utc.wMinute = 30;
    const bool spring_before_midnight = eastern_day(utc) == "2026-03-07";
    utc.wHour = 5;
    const bool spring_after_midnight = eastern_day(utc) == "2026-03-08";
    utc.wMonth = 11;
    utc.wDay = 1;
    utc.wHour = 3;
    const bool autumn_before_midnight = eastern_day(utc) == "2026-10-31";
    utc.wHour = 4;
    const bool autumn_after_midnight = eastern_day(utc) == "2026-11-01";
    check(spring_before_midnight && spring_after_midnight &&
          autumn_before_midnight && autumn_after_midnight,
          "Eastern date rolls over at midnight on daylight-saving transition days");
}
}

int main() {
    prefix = "sim_persistence_" + std::to_string(GetCurrentProcessId()) +
             "_" + std::to_string(GetTickCount64());
    g_cfg.headless = false;
    test_persist_before_queue();
    test_full_queue_does_not_persist();
    test_incomplete_state_blocks();
    test_invalid_symbol_blocks();
    test_future_date_blocks();
    test_invalid_date_blocks();
    test_previous_day_resets();
    test_eastern_dates();
    std::printf("%d cases, %d failures\n", cases, failures);
    return failures == 0 ? 0 : 1;
}
