// In-process only: synthetic SNAP/CIRC, unique local state, no gateway or worker threads.
#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace fake_wire {
std::vector<std::string> requests;
int WSAAPI send(SOCKET, const char* data, int count, int) {
    requests.emplace_back(data, count);
    return count;
}
int WSAAPI recv(SOCKET, char*, int, int) { return 0; } // lost reply
int WSAAPI setsockopt(SOCKET, int, int, const char*, int) { return 0; }
}
#define send fake_wire::send
#define recv fake_wire::recv
#define setsockopt fake_wire::setsockopt
#include "imbalance_order.cpp"
#undef setsockopt
#undef recv
#undef send

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char* label) {
    ++checks;
    if (!ok) ++failures;
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
}

std::vector<entry::Pick> picks;
void (*during_callback)() = nullptr;
int calls = 0;
std::vector<entry::Pick> select_rows(const entry::Snapshot&) {
    ++calls;
    if (during_callback) during_callback();
    return picks;
}
constexpr entry::Strategy fixture{"fixture", 10000, select_rows};

void test_api() {
    entry::Snapshot market{100, 105, 10000, {
        {"SIM1.NQ", 'B', 1000000000, {}, 1200, 1000},
        {"SIM2.NQ", 'S', 2500000000, {}, {}, 2500}
    }};
    const auto rejected = [&] {
        const auto plan = entry::evaluate(fixture, market);
        return plan.error && plan.decisions.empty();
    };
    check(!entry::Strategy{}.configured() && entry::evaluate({}, market).error, "no implicit strategy");
    check(!entry::Strategy{"unsafe id", 1, select_rows}.configured() &&
          !entry::Strategy{"valid", 0, select_rows}.configured(), "valid name and budget required");
    picks = {};
    const auto wait = entry::evaluate(fixture, market);
    check(!wait.error && wait.decisions.empty(), "empty selection waits");
    picks = {{"SIM2.NQ", 2}, {"SIM1.NQ", 5}};
    const auto ok = entry::evaluate(fixture, market);
    check(!ok.error && ok.decisions.size() == 2 && ok.decisions[0].row == 1 &&
          ok.decisions[0].cost_cents == 5000 && ok.decisions[1].shares == 5,
          "callback order and variable shares within exact budget");
    market.remaining_cents = 9999;
    check(rejected(), "one cent over combined budget rejects entire batch");
    market.remaining_cents = 10000;
    market.rows[0].already_attempted = true;
    check(rejected(), "already attempted symbol cannot be selected again");
    market.rows[0].already_attempted = false;
    for (const auto qty : {0LL, -1LL, INT_MAX + 1LL, LLONG_MAX}) {
        picks = {{"SIM1.NQ", 1}, {"SIM2.NQ", qty}};
        check(rejected(), "invalid quantity rejects all rows before multiplication");
    }
    picks = {{"SIM1.NQ", 1}, {"SIM1.NQ", 2}};
    check(rejected(), "duplicate response");
    picks = {{"SIM1.NQ", 1}, {"OUT.NQ", 1}};
    check(rejected(), "out-of-universe response");
    picks = {{"SIM1.NQ", 1}};
    during_callback = [] { throw 1; };
    check(rejected(), "exception cannot release a previous plan");
    during_callback = nullptr;
    market.now = 106;
    check(rejected(), "expired window");
    market.now = 101;
    market.rows[1].symbol = "SIM1.NQ";
    check(rejected(), "ambiguous input");
    market.rows.pop_back();
    market.rows.front().limit_cents = 0;
    check(rejected(), "zero limit");
}

bool parse(std::wstring args, const entry::Strategy& strategy) {
    g_cfg = Config{};
    int count = 0;
    auto argv = CommandLineToArgvW((L"sim " + args).c_str(), &count);
    const bool ok = argv && parse_args(count, argv, strategy);
    if (argv) LocalFree(argv);
    return ok;
}

void test_cli() {
    const std::wstring paired = L"--headless --gateway 127.0.0.1:18080 --track --wl-clipboard "
        L"--follow-pid 1 --follow-instance 1 --follow-created 123 --engine-id w1";
    const std::wstring sizing = L" --shares algo:fixture:10000";
    const std::wstring routes =
        L" --route \"EDGA Buy ROUT Limit DAY\" --short-route \"EDGA Sell->Short ROUT Limit DAY\"";
    const auto common = paired + L" --window 00:00:00-23:59:59" + sizing;
    const auto enabled = common + routes;
    check(!parse_args(0, nullptr), "missing argument vector rejected");
    check(parse(L"--headless --gateway 127.0.0.1:18080", {}) && !g_cfg.strategy &&
          g_cfg.shares == 100, "legacy unpaired size default retained");
    check(parse(L"--shares 37", fixture) && !g_cfg.strategy && g_cfg.shares == 37, "manual remains manual");
    check(!parse(L"--shares 0", fixture) && !parse(L"--shares", fixture), "invalid manual quantity");
    const auto fixed = paired + routes + L" --window 09:25:00-09:30:00";
    check(parse(fixed + L" --shares 73", {}) && !g_cfg.strategy && g_cfg.shares == 73,
          "paired positive fixed shares");
    check(!parse(fixed, {}) && !parse(fixed, fixture), "paired sizing cannot default to 100");
    for (const auto bad : {L" \"--shares algo:not-installed:10000\"", L" --shares:algo:not-installed:10000",
                           L" --shares=algo:fixture:10000", L" --shares \"\"", L" --shares", L" --shares 0",
                           L" --shares 12 --shares 12", L" --shares 12 --shares:algo:fixture:10000",
                           L" --shares 12 algo:fixture:10000", L" --shares 12 --unknown-flag",
                           L" --shares 12 --cushion-pct --shares 5", L" --shares 12 --prefix algo:fixture:10000"}) {
        check(!parse(fixed + bad, {}) && !parse(fixed + bad, fixture),
              "bad paired arguments rejected with or without registration");
    }
    check(!parse(L"\"--shares algo:fixture:10000\"", {}) &&
          !parse(L"--shares:algo:fixture:10000", {}) &&
          !parse(L"--prefix --follow-created 123", {}), "malformed sizing or pairing cannot become legacy");
    check(!parse(common, fixture), "default auction route rejected for algorithm");
    check(!parse(enabled, {}), "unregistered callback rejected");
    check(!parse(enabled, {"fixture", 10001, select_rows}), "mismatched budget rejected");
    check(!parse(enabled + L" --shares 50", fixture), "no second sizing mode");
    check(!parse(enabled + L" --watch-csv test", fixture) &&
          !parse(enabled + L" --feed-direct", fixture), "no competing order producers");
    const auto algo = paired + routes + sizing;
    check(!parse(algo, fixture) && !parse(algo + L" --window \"\"", fixture), "algorithm requires a window");
    check(!parse(enabled + L" --window 09:25:00-09:30:00", fixture), "duplicate window rejected");
    check(!in_window("08:00:00", "9:25:00-09:30:00") &&
          !in_window("08:00:00", "00:00:00-09:30:00;bad-09:30:00") &&
          !order_window_deadline(time(nullptr), "99:99:99-23:59:59"),
          "invalid segments cannot authorize a scan or a queued window even outside the CLI");
    for (const auto bad : {L"9:25:00-09:30:00", L"99:99:99-23:59:59", L"bad-09:30:00",
                           L"24:00:00-09:30:00", L"09:60:00-09:30:00", L"09:25:60-09:30:00",
                           L"09:25:00-24:00:00", L"09:25:00-09:30:5", L"09:25:00-09:30:60",
                           L"09:25:00-09:30:00;", L";09:25:00-09:30:00", L"09:25:00-09:25:00",
                           L"09:25:00-09:30:00;;15:50:00-16:00:00", L"09:25:00-09:30:00;bad-16:00:00",
                           L"09:25:00-09:30:00x", L"09:25:00-09:30:00-09:40:00"}) {
        const auto opt = std::wstring(L" --window ") + bad;
        check(!parse(algo + opt, fixture) && !parse(paired + L" --shares 73" + opt, {}),
              "bad window rejected for both algorithm and fixed-share modes");
    }
    check(parse(algo + L" --window 09:25:00-09:30:00;23:59:59-00:00:01", fixture) &&
          !in_window("08:00:00", g_cfg.window) && in_window("09:25:00", g_cfg.window) &&
          in_window("23:59:59", g_cfg.window) && in_window("00:00:01", g_cfg.window) &&
          !in_window("00:00:02", g_cfg.window), "multiple windows and midnight rollover retained");
    check(parse(enabled, fixture) && g_cfg.strategy == &fixture, "explicit matching strategy and pair");
}

BYTE data[1024]{};
void put(size_t offset, const char* symbol, char side, long long price) {
    std::memcpy(data + offset, symbol, std::strlen(symbol) + 1);
    data[offset + 0x69] = side;
    std::memcpy(data + offset + 0x70, &price, 8);
}

void test_index() {
    std::unordered_map<std::string, size_t> index;
    for (bool reverse : {false, true}) {
        const size_t buy = reverse ? 200 : 0;
        const size_t other = reverse ? 0 : 200;
        std::memset(data, 0, sizeof(data));
        put(buy, "SIM1.NQ_X", 'B', 1000000000LL);
        put(other, "SIM1.NQ_X", 'S', 2500000000LL);
        put(400, "SIM2.NQ", 'B', 1250000000LL);
        auto blocked = rebuild_snap_index(data, sizeof(data), index);
        check(blocked.count("SIM1.NQ") && !index.count("SIM1.NQ") &&
              index.count("SIM2.NQ") && index.at("SIM2.NQ") == 400,
              "same-key opposite sides excluded without blocking other symbols");
        put(other, "SIM1.NQ_Y", 'B', 1100000000LL);
        put(600, "SIM1.NQ_Z", 'B', 1000000000LL);
        rebuild_snap_index(data, sizeof(data), index);
        check(!index.count("SIM1.NQ"), "source suffix and third row cannot mask a conflict");
        put(other, "SIM1.NQ_Y", 'N', 1100000000LL);
        put(600, "SIM1.NQ_Z", 'S', 0);
        blocked = rebuild_snap_index(data, sizeof(data), index);
        check(blocked.empty() && index.count("SIM1.NQ") && index.at("SIM1.NQ") == buy &&
              !snap_has_competitor(data, sizeof(data), {"SIM1.NQ", buy}),
              "one remaining actionable quote recovers regardless of neutral or bad rows");
        data[other + 0x69] = 'S';
        check(snap_has_competitor(data, sizeof(data), {"SIM1.NQ", buy}),
              "second row becoming active between index refreshes is not ignored");
    }
    std::memset(data, 0, sizeof(data));
    put(1, "SIM1.NQ", 'B', 1000000000LL);
    data[0] = 'X';
    check(snap_symbol_at(data, sizeof(data), 1).empty() &&
          snap_symbol_at(data, 127, 0).empty() && snap_symbol_at(data, sizeof(data), SIZE_MAX).empty(),
          "no partial keys or truncated/recycled record offsets");
    std::memset(data, 0, sizeof(data));
}

void test_engine() {
    // The CLI was parsed, not launched. No live template is sent even to the stub.
    g_cfg.gateway_port = 18080;
    g_cfg.route = "SIM BUY";
    g_cfg.short_route = "SIM SELL";
    g_cfg.headless = false;
    g_cfg.cushion_abs = 0.05;
    g_cfg.engine_id = "sim_entry_" + std::to_string(GetCurrentProcessId()) + "_" +
                      std::to_string(GetTickCount64());
    std::string path;
    fired_file_paths(path);
    std::unordered_set<std::string> fired;
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA(reconciliation_marker_path().c_str()) != INVALID_FILE_ATTRIBUTES ||
        !fired_load(fired) || !g_cfg.strategy) {
        check(false, "fresh isolated state");
        return;
    }
    put(0, "SIM1.NQ_TEST", 'B', 1000000000);
    put(200, "SIM2.NQ", 'S', 2500000000);
    put(400, "SIM3.NQ", 'N', 1000000000);
    put(600, "XSIM4.NQ", 'B', 1000000000);
    put(800, "SIM5.NQ", 'B', 0);
    const std::vector<ScanEnt> scan = {{"SIM1.NQ", 0}, {"SIM2.NQ", 200}, {"SIM3.NQ", 400},
                                       {"SIM4.NQ", 601}, {"SIM5.NQ", 800}};
    for (const auto& s : scan) g_whitelist.insert(s.sym);
    g_wl_ver = g_wl_clip_ver = 9;
    g_whitelist_ready = true;
    BYTE circ[135]{};
    std::memcpy(circ + 0x38, "SIM1.NQ", 7);
    const long long px = 1000000000, vol = 12345;
    std::memcpy(circ + 0x20, &px, 8);
    std::memcpy(circ + 0x78, &vol, 8);
    parse_circ_sizes(circ, sizeof(circ), g_circ_sizes);
    LocatorEntryRun run(g_cfg.strategy);
    const auto poll = [&] { return run.poll(data, sizeof(data), scan, 9, fired); };
    calls = 0;
    picks.clear();
    g_wl_clip_started_us = now_us() - kClipboardCopyMaxAgeUs;
    check(!poll() && !calls, "no callback on stale whitelist");
    g_wl_clip_started_us = now_us();
    check(!poll() && calls == 1 && run.frame.rows.size() == 2 &&
          run.frame.rows[0].imbalance == vol && !run.frame.rows[1].imbalance &&
          fired.empty(), "neutral, partial key and bad price excluded; missing size not invented");
    picks = {{"SIM1.NQ", 3}, {"SIM2.NQ", 0}};
    LocatorEntryRun bad(g_cfg.strategy);
    check(!bad.poll(data, sizeof(data), scan, 9, fired) && bad.halted && fired.empty(),
          "bad second row halts without partial reservation or fixed-share fallback");
    picks = {{"SIM1.NQ", 3}, {"SIM2.NQ", 2}};
    during_callback = [] { g_wl_ver = 10; };
    check(!poll() && fired.empty(), "whitelist changed in callback");
    g_wl_ver = 9;
    during_callback = [] { data[0x69] = 'S'; };
    check(!poll() && fired.empty(), "direction changed during callback");
    data[0x69] = 'B';
    during_callback = [] { ++g_circ_sizes["SIM1.NQ"].size; };
    check(!poll() && fired.empty(), "observed size changed during callback");
    during_callback = [] { put(800, "SIM1.NQ_DUP", 'S', 2500000000LL); };
    check(!poll() && fired.empty() && run.frame.remaining_cents == 10000 &&
          GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES,
          "new SNAP conflict during callback blocks before any reservation or debit");
    put(800, "SIM5.NQ", 'B', 0);
    during_callback = nullptr;
    g_app.queue.head = MpQueue::CAP - 1;
    check(!poll() && fired.empty() && run.frame.remaining_cents == 10000 &&
          GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES, "queue full, no claim or debit");
    g_app.queue.head = 0;
    g_wl_clip_started_us = now_us();
    check(poll() == 2 && fired.size() == 2 && run.frame.remaining_cents == 1995,
          "only persisted requests consume budget at the cushioned limit");
    OrderRequest b, s;
    std::unordered_set<std::string> disk;
    check(fired_load(disk) && disk == fired && disk.size() == 2 && g_app.queue.pop(b) &&
          g_app.queue.pop(s) && b.side == "Buy" && b.size == 3 && b.price == 10.05 &&
          s.side == "Sell" && s.size == 2 && s.price == 24.95 && s.window_deadline > 0,
          "direction, cushioned limit, shares and window survive durable enqueue");
    picks.clear();
    check(!poll() && run.frame.rows[0].already_attempted && run.frame.rows[1].already_attempted,
          "attempted symbols stay visible to ranking without a resend");

    Gateway gw(g_cfg);
    std::string reply;
    long long rtt = 0;
    const auto dispatch = [&](const OrderRequest& r, long long started) {
        return gw.execute_order(r.symbol, r.side, r.price, r.size, r.side == "Sell" ?
            g_cfg.short_route : g_cfg.route, reply, rtt, r.fired_day, r.window_deadline, started);
    };
    g_wl_clip_started_us = now_us();
    check(!dispatch(s, now_us() - kClipboardCopyMaxAgeUs) && fake_wire::requests.empty(),
          "newer whitelist cannot revive an expired decision");
    g_whitelist.erase(s.symbol);
    check(!dispatch(s, s.t0_us) && fake_wire::requests.empty(), "final Locator exclusion blocks dispatch");
    check(!dispatch(b, b.t0_us) && fake_wire::requests.size() == 1 &&
          fake_wire::requests[0].find("symbol=SIM1.NQ&limitprice=10.05&ordername=SIM%20BUY&shares=3 ") !=
              std::string::npos && reply.find("UNKNOWN") != std::string::npos,
          "mock wire gets computed quantity exactly once on lost reply");
    if (g_fired_f) std::fclose(g_fired_f);

    // Use only the isolated test log; no workers or external handles.
    g_cfg.headless = true;
    g_cfg.cushion_abs = 0.50;
    put(0, "CHEAP.NQ", 'S', 40000000LL);
    bool limits_ok = true;
    for (int i = 0; i < 500; ++i) {
        entry::Row row;
        if (!read_entry_row(data, sizeof(data), {"CHEAP.NQ", 0}, row) ||
            row.limit_cents != 1) limits_ok = false;
    }
    check(limits_ok && g_log_f && _ftelli64(g_log_f) > 0 && _ftelli64(g_log_f) < 1024,
          "500 clamped strategy quotes retain the one-cent limit without flooding the log");
    if (g_log_f) { std::fclose(g_log_f); g_log_f = nullptr; }
    g_cfg.headless = false;
}
}
int main() {
    test_api();
    test_cli();
    test_index();
    test_engine();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
