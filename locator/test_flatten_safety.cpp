#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace simulated {
struct Connection {
    std::string response;
    size_t offset = 0;
    bool order = false;
};
std::mutex mutex;
std::condition_variable cv;
std::unordered_map<SOCKET, Connection> connections;
SOCKET nextSocket = 100;
bool holdOrder = false;
bool dropOrder = false;
bool failFlatten = false;
int failFlattenAttempts = 0;
bool flattenHttpError = false;
bool truncateFlatten = false;
bool misleadingFlatten = false;
bool chunkedFlatten = false;
bool failSetupResponse = false;
std::string primarySetupReply;
bool failAlternateSetup = false;
std::vector<std::pair<SOCKET, std::string>> setupRequests;
bool failSocketTimeout = false;
enum class ConnectMode { immediate, pending_success, timeout, refused, restore_failure };
ConnectMode connectMode = ConnectMode::immediate;
int httpSends = 0;
int selectCalls = 0;
int restoreCalls = 0;
int orderSends = 0;
int dialogChoice = IDNO;
int dialogCalls = 0;
void (*dialogHook)() = nullptr;
std::vector<std::string> orderRequests;
std::vector<std::string> flattenRequests;

int WINAPI MessageBoxA(HWND, LPCSTR, LPCSTR, UINT) {
    ++dialogCalls;
    if (dialogHook) dialogHook();
    return dialogChoice;
}

SOCKET WSAAPI socket(int, int, int) {
    std::lock_guard<std::mutex> lock(mutex);
    SOCKET value = nextSocket++;
    connections.emplace(value, Connection{});
    return value;
}
int WSAAPI connect(SOCKET, const sockaddr*, int) {
    std::lock_guard<std::mutex> lock(mutex);
    if (connectMode == ConnectMode::immediate || connectMode == ConnectMode::restore_failure)
        return 0;
    WSASetLastError(WSAEWOULDBLOCK);
    return SOCKET_ERROR;
}
int WSAAPI ioctlsocket(SOCKET, long, u_long* mode) {
    std::lock_guard<std::mutex> lock(mutex);
    if (*mode == 0) {
        ++restoreCalls;
        if (connectMode == ConnectMode::restore_failure) {
            WSASetLastError(WSAEINVAL);
            return SOCKET_ERROR;
        }
    }
    return 0;
}
int WSAAPI select(int, fd_set*, fd_set*, fd_set* failed, const timeval* timeout) {
    bool timedOut;
    {
        std::lock_guard<std::mutex> lock(mutex);
        ++selectCalls;
        timedOut = connectMode == ConnectMode::timeout;
    }
    if (timedOut) {
        Sleep((DWORD)(timeout->tv_sec * 1000 + timeout->tv_usec / 1000));
        return 0;
    }
    FD_ZERO(failed);
    return 1;
}
int WSAAPI getsockopt(SOCKET, int, int, char* value, int* length) {
    std::lock_guard<std::mutex> lock(mutex);
    if (*length < (int)sizeof(int)) return SOCKET_ERROR;
    *reinterpret_cast<int*>(value) = connectMode == ConnectMode::refused ? WSAECONNREFUSED : 0;
    *length = sizeof(int);
    return 0;
}
int WSAAPI setsockopt(SOCKET, int level, int option, const char*, int) {
    std::lock_guard<std::mutex> lock(mutex);
    if (failSocketTimeout && level == SOL_SOCKET &&
        (option == SO_RCVTIMEO || option == SO_SNDTIMEO)) {
        WSASetLastError(WSAEINVAL);
        return SOCKET_ERROR;
    }
    return 0;
}
int WSAAPI WSAIoctl(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD,
                    LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE) { return 0; }
int WSAAPI closesocket(SOCKET value) {
    std::lock_guard<std::mutex> lock(mutex);
    connections.erase(value);
    return 0;
}
int WSAAPI send(SOCKET value, const char* data, int length, int) {
    std::lock_guard<std::mutex> lock(mutex);
    ++httpSends;
    const std::string request(data, length);
    Connection& connection = connections.at(value);
    connection.order = request.find("GET /ExecuteOrder?") == 0;
    const bool flatten = request.find("GET /Flatten?") == 0;
    const bool setup = request.find("GET /SetJSonOn ") == 0;
    const bool alternateSetup = request.find("GET /SetJSonON ") == 0;
    if (setup || alternateSetup) setupRequests.emplace_back(value, request);
    if (connection.order) {
        ++orderSends;
        orderRequests.push_back(request);
    }
    if (flatten) flattenRequests.push_back(request);
    const std::string body = flatten && misleadingFlatten
        ? "{\"Other\":{\"Success\":\"true\"},\"Responce\":{\"Success\":\"false\"}}"
        : flatten && (failFlatten || flattenRequests.size() <= static_cast<size_t>(failFlattenAttempts))
            ? "{\"Responce\":{\"Success\":\"false\"}}"
            : "{\"Responce\":{\"Success\":\"true\",\"Content\":\"SIM_1\"}}";
    const std::string status = flatten && flattenHttpError
        ? "HTTP/1.1 500 Server Error\r\n" : "HTTP/1.1 200 OK\r\n";
    if (setup && !primarySetupReply.empty()) {
        connection.response = primarySetupReply;
    } else if ((setup && failSetupResponse) || (alternateSetup && failAlternateSetup)) {
        connection.response = status + "\r\n" + body;
    } else if (flatten && chunkedFlatten) {
        const size_t split = body.find("Success") + 3;
        char size1[32], size2[32];
        sprintf_s(size1, "%llX", static_cast<unsigned long long>(split));
        sprintf_s(size2, "%llX", static_cast<unsigned long long>(body.size() - split));
        connection.response = status + "Transfer-Encoding: chunked\r\n\r\n" +
                              size1 + "\r\n" + body.substr(0, split) + "\r\n" +
                              size2 + "\r\n" + body.substr(split) + "\r\n0\r\n\r\n";
    } else {
        const size_t declared = body.size() + (flatten && truncateFlatten ? 20 : 0);
        connection.response = status + "Content-Length: " +
                              std::to_string(declared) + "\r\n\r\n" + body;
    }
    connection.offset = 0;
    cv.notify_all();
    return length;
}
int WSAAPI recv(SOCKET value, char* data, int length, int) {
    std::unique_lock<std::mutex> lock(mutex);
    if (connections.at(value).order)
        cv.wait(lock, [] { return !holdOrder; });
    Connection& connection = connections.at(value);
    if (connection.order && dropOrder) return 0;
    const size_t count = (std::min)(static_cast<size_t>(length),
                                    connection.response.size() - connection.offset);
    if (!count) return 0;
    std::memcpy(data, connection.response.data() + connection.offset, count);
    connection.offset += count;
    return static_cast<int>(count);
}
void reset() {
    std::lock_guard<std::mutex> lock(mutex);
    connections.clear();
    holdOrder = false;
    dropOrder = false;
    failFlatten = false;
    failFlattenAttempts = 0;
    flattenHttpError = false;
    truncateFlatten = false;
    misleadingFlatten = false;
    chunkedFlatten = false;
    failSetupResponse = false;
    failSocketTimeout = false;
    primarySetupReply.clear();
    failAlternateSetup = false;
    setupRequests.clear();
    connectMode = ConnectMode::immediate;
    httpSends = 0;
    selectCalls = 0;
    restoreCalls = 0;
    dialogChoice = IDNO;
    dialogCalls = 0;
    dialogHook = nullptr;
    orderSends = 0;
    orderRequests.clear();
    flattenRequests.clear();
}
}

#define socket simulated::socket
#define MessageBoxA simulated::MessageBoxA
#define connect simulated::connect
#define ioctlsocket simulated::ioctlsocket
#define select simulated::select
#define getsockopt simulated::getsockopt
#define closesocket simulated::closesocket
#define setsockopt simulated::setsockopt
#define WSAIoctl simulated::WSAIoctl
#define send simulated::send
#define recv simulated::recv
#include "imbalance_order.cpp"
#undef recv
#undef send
#undef WSAIoctl
#undef setsockopt
#undef getsockopt
#undef select
#undef ioctlsocket
#undef closesocket
#undef connect
#undef socket
#undef MessageBoxA

namespace {
int failures = 0;
int cases = 0;
int sequence = 0;
std::string prefix;

void check(bool condition, const char* name) {
    ++cases;
    if (condition) std::printf("PASS: %s\n", name);
    else {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", name);
    }
}

std::string reset_state() {
    simulated::reset();
    g_cfg = Config{};
    g_cfg.headless = false;
    g_cfg.flatten = true;
    g_cfg.gateway_port = 18080;
    g_cfg.engine_id = prefix + "_" + std::to_string(sequence++);
    g_persistence_failed.store(false);
    g_review_notification.store(false);
    g_review_guard.store(false);
    g_fired_day.clear();
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.active = false;
        g_flatten_lifecycle.source_ready = false;
        g_flatten_lifecycle.reconciliation_required = false;
        g_flatten_lifecycle.revision = 0;
        g_flatten_lifecycle.pending = 0;
        g_flatten_lifecycle.accepted.clear();
        g_flatten_lifecycle.uncertain.clear();
    }
    OrderRequest order;
    while (g_app.queue.pop(order)) {}
    TrackItem item;
    while (g_trk_q.pop(item)) {}
    g_app.running.store(true);
    std::string path;
    fired_file_paths(path);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::fprintf(stderr, "FAIL: test state file already exists\n");
        std::exit(2);
    }
    return path;
}

void cleanup(const std::string& path) {
    if (g_fired_f) {
        if (std::fclose(g_fired_f) != 0) ++failures;
        g_fired_f = nullptr;
    }
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(path.c_str())) ++failures;
    const std::string marker = path + ".review";
    if (GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(marker.c_str())) ++failures;
}

bool wait_active() {
    for (int i = 0; i < 300; ++i) {
        {
            std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
            if (g_flatten_lifecycle.active) return true;
        }
        Sleep(10);
    }
    return false;
}

bool wait_order() {
    std::unique_lock<std::mutex> lock(simulated::mutex);
    return simulated::cv.wait_for(lock, std::chrono::seconds(3),
                                  [] { return simulated::orderSends > 0; });
}

void test_inflight_and_cutoff() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest order;
    order.symbol = "FIRST.NQ";
    order.side = "Buy";
    order.price = 10.0;
    order.size = 100;
    const bool queued = g_app.queue.push_persisted(order) == QueuePushResult::queued;
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::holdOrder = true;
    }
    std::thread worker(order_worker_main, 0);
    const bool sent = wait_order();
    std::atomic<bool> finished{false};
    FlattenResult result = FlattenResult::retry;
    std::thread flatten([&] {
        result = run_flatten_session("09:30:00");
        finished.store(true);
    });
    const bool active = wait_active();
    OrderRequest late = order;
    late.symbol = "LATE.NQ";
    const bool blocked = g_app.queue.push_persisted(late) == QueuePushResult::flatten_blocked;
    fired.clear();
    const bool persisted = fired_load(fired) && fired.count(late.symbol) == 1;
    Sleep(1300);
    const bool waited = !finished.load();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::holdOrder = false;
    }
    simulated::cv.notify_all();
    flatten.join();
    g_app.running.store(false);
    worker.join();
    std::lock_guard<std::mutex> lock(simulated::mutex);
    bool flattened = simulated::flattenRequests.size() == 1;
    for (const std::string& request : simulated::flattenRequests)
        flattened = flattened && request.find("symbol=FIRST.NQ") != std::string::npos;
    check(loaded && queued && sent && active && blocked && persisted && waited &&
          result == FlattenResult::complete && simulated::orderSends == 1 && flattened,
          "in-flight acknowledgement is awaited and late orders are blocked");
    cleanup(path);
}

void test_failed_gateway_setup() {
    const std::string path = reset_state();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::failSetupResponse = true;
    }
    Gateway gateway(g_cfg);
    const bool connected = gateway.connect_gateway();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        check(!connected && simulated::orderSends == 0 && simulated::setupRequests.size() == 1,
              "incomplete JSON setup response prevents order connection");
    }
    cleanup(path);

    const std::string invalidPath = reset_state();
    g_cfg.gateway_host = "invalid";
    Gateway invalidGateway(g_cfg);
    const bool invalidConnected = invalidGateway.connect_gateway();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        check(!invalidConnected && simulated::httpSends == 0,
              "invalid gateway address prevents HTTP requests");
    }
    cleanup(invalidPath);

    const std::string timeoutPath = reset_state();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::failSocketTimeout = true;
    }
    Gateway timeoutGateway(g_cfg);
    const bool timeoutConnected = timeoutGateway.connect_gateway();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        check(!timeoutConnected && simulated::httpSends == 0,
              "socket timeout configuration failure prevents HTTP requests");
    }
    cleanup(timeoutPath);
}

void test_bounded_connections() {
    const simulated::ConnectMode modes[] = {
        simulated::ConnectMode::pending_success,
        simulated::ConnectMode::timeout,
        simulated::ConnectMode::refused,
        simulated::ConnectMode::restore_failure
    };
    const char* names[] = {
        "pending connection succeeds only after completion and restoring blocking mode",
        "connection timeout prevents all HTTP requests",
        "asynchronous connection refusal prevents all HTTP requests",
        "failure to restore blocking mode prevents all HTTP requests"
    };
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        const std::string path = reset_state();
        {
            std::lock_guard<std::mutex> lock(simulated::mutex);
            simulated::connectMode = modes[i];
        }
        Gateway gateway(g_cfg);
        const ULONGLONG start = GetTickCount64();
        const bool connected = gateway.connect_gateway();
        const ULONGLONG elapsed = GetTickCount64() - start;
        {
            std::lock_guard<std::mutex> lock(simulated::mutex);
            const bool success = modes[i] == simulated::ConnectMode::pending_success;
            check(connected == success &&
                  simulated::httpSends == (success ? 1 : 0) &&
                  simulated::restoreCalls == (success || modes[i] == simulated::ConnectMode::restore_failure ? 1 : 0) &&
                  simulated::selectCalls == (modes[i] == simulated::ConnectMode::restore_failure ? 0 : 1) &&
                  (modes[i] != simulated::ConnectMode::timeout || (elapsed >= 1400 && elapsed < 4000)),
                  names[i]);
        }
        cleanup(path);
    }
    const std::string path = reset_state();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::connectMode = simulated::ConnectMode::timeout;
    }
    bool valid = true;
    const ULONGLONG start = GetTickCount64();
    const std::string response = plain_get_t("/Flatten?symbol=SIM.NQ", 100, &valid);
    const ULONGLONG elapsed = GetTickCount64() - start;
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        check(!valid && response.empty() && simulated::selectCalls == 1 &&
              simulated::httpSends == 0 && elapsed >= 80 && elapsed < 1000,
              "flatten connection timeout cannot send or authorize success");
    }
    cleanup(path);
}

void test_queued_before_cutoff() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest order;
    order.symbol = "QUEUED.NQ";
    order.side = "Buy";
    order.price = 10.0;
    order.size = 100;
    const bool queued = g_app.queue.push_persisted(order) == QueuePushResult::queued;
    FlattenResult result = FlattenResult::retry;
    std::thread flatten([&] { result = run_flatten_session("09:30:00"); });
    const bool active = wait_active();
    std::thread worker(order_worker_main, 0);
    flatten.join();
    g_app.running.store(false);
    worker.join();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        check(loaded && queued && active && result == FlattenResult::complete &&
              simulated::orderSends == 0,
              "previously queued but unsent order is blocked at flatten cutoff");
    }
    cleanup(path);
}

void test_expired_order_drained_without_send() {
    const std::string path = reset_state();
    g_cfg.window = "00:00:00-23:59:59";
    std::unordered_set<std::string> fired;
    bool queued = fired_load(fired);
    OrderRequest order;
    order.symbol = "EXPIRED.NQ";
    order.side = "Buy";
    order.price = 10.0;
    order.size = 1;
    queued = queued && g_app.queue.push_persisted(order) == QueuePushResult::queued;
    OrderRequest delayed;
    const time_t now = time(nullptr);
    queued = queued && g_app.queue.pop(delayed) && delayed.window_deadline >= now;
    delayed.window_deadline = now - 1;
    queued = queued && g_app.queue.push(delayed);
    order.symbol = "CURRENT.NQ";
    queued = queued && g_app.queue.push_persisted(order) == QueuePushResult::queued;

    std::thread worker(order_worker_main, 0);
    const bool sent = wait_order();
    g_app.running.store(false);
    worker.join();
    const auto& requests = simulated::orderRequests;
    check(queued && sent && requests.size() == 1 &&
          requests[0].find("symbol=CURRENT.NQ") != std::string::npos,
          "worker drops an expired persisted order before sending the current one");
    cleanup(path);
}

void test_concurrent_cutoff() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    bool queued = true;
    for (int i = 0; i < 20; ++i) {
        OrderRequest order;
        order.symbol = "C" + std::to_string(i) + ".NQ";
        order.side = "Buy";
        order.price = 10.0;
        order.size = 100;
        queued = queued && g_app.queue.push_persisted(order) == QueuePushResult::queued;
    }
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::holdOrder = true;
    }
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) workers.emplace_back(order_worker_main, i);
    bool fourSent;
    {
        std::unique_lock<std::mutex> lock(simulated::mutex);
        fourSent = simulated::cv.wait_for(lock, std::chrono::seconds(3),
                                          [] { return simulated::orderSends == 4; });
    }
    FlattenResult result = FlattenResult::retry;
    std::thread flatten([&] { result = run_flatten_session("09:30:00"); });
    const bool active = wait_active();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::holdOrder = false;
    }
    simulated::cv.notify_all();
    flatten.join();
    g_app.running.store(false);
    for (std::thread& worker : workers) worker.join();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        bool covered = !simulated::flattenRequests.empty();
        for (const std::string& request : simulated::orderRequests) {
            const size_t start = request.find("symbol=");
            const size_t end = request.find('&', start);
            if (start == std::string::npos || end == std::string::npos) {
                covered = false;
                break;
            }
            const std::string symbol = request.substr(start + 7, end - start - 7);
            bool found = false;
            for (const std::string& flat : simulated::flattenRequests)
                if (flat.find(symbol) != std::string::npos) found = true;
            covered = covered && found;
        }
        check(loaded && queued && fourSent && active &&
              result == FlattenResult::complete && simulated::orderSends == 4 && covered,
              "four concurrent submissions drain safely at flatten cutoff");
    }
    cleanup(path);
}

void test_unknown_response() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest order;
    order.symbol = "UNKNOWN.NQ";
    order.side = "Buy";
    order.price = 10.0;
    order.size = 100;
    const bool queued = g_app.queue.push_persisted(order) == QueuePushResult::queued;
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::dropOrder = true;
    }
    std::thread worker(order_worker_main, 0);
    const bool sent = wait_order();
    bool unknown = false;
    for (int i = 0; i < 300 && !unknown; ++i) {
        {
            std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
            unknown = g_flatten_lifecycle.uncertain.count(order.symbol) != 0;
        }
        if (!unknown) Sleep(10);
    }
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.accepted.insert("KNOWN.NQ");
    }
    const FlattenResult result = run_flatten_session("09:30:00");
    OrderRequest next = order;
    next.symbol = "NEXT.NQ";
    const bool blocked = g_app.queue.push_persisted(next) == QueuePushResult::flatten_blocked;
    g_app.running.store(false);
    worker.join();
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        bool knownOnly = simulated::flattenRequests.size() == 1;
        for (const std::string& request : simulated::flattenRequests)
            knownOnly = knownOnly && request.find("symbol=KNOWN.NQ") != std::string::npos;
        check(loaded && queued && sent && unknown && result == FlattenResult::manual_review &&
              blocked && simulated::orderSends == 1 && knownOnly,
              "known symbol is flattened but unknown outcome requires reconciliation");
    }
    cleanup(path);
}

void test_prior_fired_state() {
    const std::string path = reset_state();
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        check(false, "create prior fired state");
        return;
    }
    const std::string contents = today_str() + "\nPREVIOUS.NQ\n";
    const bool wrote = std::fwrite(contents.data(), 1, contents.size(), file) == contents.size();
    const bool closed = std::fclose(file) == 0;
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    const FlattenResult result = run_flatten_session("09:30:00");
    check(wrote && closed && loaded && fired.count("PREVIOUS.NQ") == 1 &&
          result == FlattenResult::manual_review,
          "prior fired state after restart is not assumed to be flat");
    cleanup(path);
}

void test_flatten_without_acknowledged_orders() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    const FlattenResult result = run_flatten_session("16:00:00");
    check(loaded && fired.empty() && result == FlattenResult::complete &&
          simulated::httpSends == 0 && !g_flatten_lifecycle.active &&
          !g_flatten_lifecycle.reconciliation_required,
          "flatten with no acknowledged or pending orders does not send any HTTP request");
    cleanup(path);
}

void test_paired_locator_tracks_over_http_by_default() {
    Config cfg;
    cfg.udp_port = 9100;
    const bool legacy_default = papiorder_listener_port(cfg) == 9101;
    cfg.wl_clipboard = true;
    const bool paired_default = papiorder_listener_port(cfg) == 0;
    cfg.papiorder_port = 19101;
    const bool explicit_port = papiorder_listener_port(cfg) == 19101;
    cfg.papiorder_port = 0;
    check(legacy_default && paired_default && explicit_port && papiorder_listener_port(cfg) == 0,
          "paired Locator mode skips the shared UDP default, while explicit and legacy settings still work");
}

void test_cross_day_review() {
    const std::string path = reset_state();
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        check(false, "create previous-day review state");
        return;
    }
    const bool wrote = std::fputs("2000-01-01\nOLD.NQ\n", file) >= 0;
    const bool closed = std::fclose(file) == 0;
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest order;
    order.symbol = "NEW.NQ";
    const bool blocked = g_app.queue.push_persisted(order) == QueuePushResult::flatten_blocked;
    if (g_fired_f) {
        if (std::fclose(g_fired_f) != 0) ++failures;
        g_fired_f = nullptr;
    }
    g_fired_day.clear();
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.source_ready = false;
        g_flatten_lifecycle.reconciliation_required = false;
        g_flatten_lifecycle.uncertain.clear();
    }
    fired.clear();
    const bool reloaded = fired_load(fired);
    bool stillBlocked;
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        stillBlocked = g_flatten_lifecycle.reconciliation_required;
    }
    check(wrote && closed && loaded && blocked && reloaded && stillBlocked &&
          fired.count("NEW.NQ") == 1 &&
          GetFileAttributesA((path + ".review").c_str()) != INVALID_FILE_ATTRIBUTES,
          "prior-day unresolved state remains blocked after daily file rollover and restart");
    cleanup(path);
}

void test_locator_review_without_flatten() {
    const std::string path = reset_state();
    g_cfg.flatten = false;
    g_cfg.wl_clipboard = true;
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest first;
    first.symbol = "FIRST.NQ";
    const bool queued = g_app.queue.push_persisted(first) == QueuePushResult::queued;
    OrderRequest popped;
    const bool removed = g_app.queue.pop(popped);
    flatten_submission_finished(first.symbol, SubmissionOutcome::uncertain);
    OrderRequest next;
    next.symbol = "NEXT.NQ";
    const bool blocked = g_app.queue.push_persisted(next) == QueuePushResult::flatten_blocked;
    check(loaded && queued && removed && blocked &&
          GetFileAttributesA((path + ".review").c_str()) != INVALID_FILE_ATTRIBUTES,
          "Locator mode blocks unresolved orders even when auto-flatten is disabled");
    cleanup(path);
}

void test_review_marker_failure() {
    const std::string path = reset_state();
    const std::string marker = path + ".review";
    const bool created = CreateDirectoryA(marker.c_str(), nullptr) != 0;
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    const bool blocked = !loaded && g_persistence_failed.load();
    const bool removed = created && RemoveDirectoryA(marker.c_str()) != 0;
    check(created && blocked && removed,
          "invalid durable review marker blocks startup");
    cleanup(path);
}

void test_manual_review_confirmation() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest first, second;
    first.symbol = "FIRST.NQ";
    second.symbol = "SECOND.NQ";
    const bool queued = g_app.queue.push_persisted(first) == QueuePushResult::queued &&
                        g_app.queue.push_persisted(second) == QueuePushResult::queued;
    OrderRequest popped;
    const bool poppedBoth = g_app.queue.pop(popped) && g_app.queue.pop(popped);
    flatten_submission_finished(first.symbol, SubmissionOutcome::uncertain);
    unsigned long long revision;
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        revision = g_flatten_lifecycle.revision;
    }
    const bool pendingRejected = !reconcile_after_confirmation(revision);
    flatten_submission_finished(second.symbol, SubmissionOutcome::uncertain);
    const bool staleRejected = !reconcile_after_confirmation(revision);
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        revision = g_flatten_lifecycle.revision;
    }
    g_app.running.store(false);
    const bool stoppedRejected = !reconcile_after_confirmation(revision);
    g_app.running.store(true);
    const bool markerRetained =
        GetFileAttributesA((path + ".review").c_str()) != INVALID_FILE_ATTRIBUTES;
    simulated::dialogChoice = IDNO;
    show_review_notification();
    const bool noRetained =
        GetFileAttributesA((path + ".review").c_str()) != INVALID_FILE_ATTRIBUTES;
    simulated::dialogChoice = IDYES;
    show_review_notification();
    const bool markerRemoved =
        GetFileAttributesA((path + ".review").c_str()) == INVALID_FILE_ATTRIBUTES;
    bool cleared;
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        cleared = !g_flatten_lifecycle.reconciliation_required &&
                  g_flatten_lifecycle.uncertain.empty();
    }
    fired.clear();
    const bool preserved = fired_load(fired) && fired.count("FIRST.NQ") == 1 &&
                           fired.count("SECOND.NQ") == 1;
    check(loaded && queued && poppedBoth && pendingRejected && staleRejected && stoppedRejected &&
          markerRetained && noRetained && markerRemoved && cleared && preserved &&
          simulated::dialogCalls == 3,
          "manual review rejects pending, stale or stopped confirmation and preserves fired symbols");
    cleanup(path);
}

void new_issue_during_dialog() {
    std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
    g_flatten_lifecycle.uncertain.insert("LATER.NQ");
    ++g_flatten_lifecycle.revision;
    simulated::dialogHook = nullptr;
}

void test_stale_dialog_confirmation() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest order;
    order.symbol = "FIRST.NQ";
    const bool queued = g_app.queue.push_persisted(order) == QueuePushResult::queued;
    OrderRequest popped;
    const bool removed = g_app.queue.pop(popped);
    flatten_submission_finished(order.symbol, SubmissionOutcome::uncertain);
    simulated::dialogChoice = IDYES;
    simulated::dialogHook = new_issue_during_dialog;
    show_review_notification();
    bool blocked;
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        blocked = g_flatten_lifecycle.uncertain.count("LATER.NQ") == 1;
    }
    check(loaded && queued && removed && blocked && simulated::dialogCalls == 2 &&
          GetFileAttributesA((path + ".review").c_str()) != INVALID_FILE_ATTRIBUTES,
          "dialog confirmation cannot clear a newer unresolved outcome");
    cleanup(path);
}

void test_marker_write_failure_blocks_queue() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    const std::string marker = path + ".review";
    const bool created = CreateDirectoryA(marker.c_str(), nullptr) != 0;
    OrderRequest order;
    order.symbol = "SIM.NQ";
    const bool blocked = g_app.queue.push_persisted(order) == QueuePushResult::persistence_error;
    OrderRequest popped;
    const bool empty = !g_app.queue.pop(popped);
    const bool removed = created && RemoveDirectoryA(marker.c_str()) != 0;
    check(loaded && created && blocked && empty && removed && g_persistence_failed.load(),
          "review marker write failure prevents order publication");
    cleanup(path);
}

void test_marker_restored_after_removal() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    const std::string marker = path + ".review";
    OrderRequest first, second, third;
    first.symbol = "KEEP1.NQ";
    second.symbol = "KEEP2.NQ";
    third.symbol = "KEEP3.NQ";
    const bool queuedFirst = g_app.queue.push_persisted(first) == QueuePushResult::queued;
    const bool written = GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool queuedSecond = g_app.queue.push_persisted(second) == QueuePushResult::queued;
    const bool kept = GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool removed = DeleteFileA(marker.c_str()) != 0;
    const bool queuedThird = g_app.queue.push_persisted(third) == QueuePushResult::queued;
    const bool restored = GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
    OrderRequest popped;
    while (g_app.queue.pop(popped)) {}
    check(loaded && queuedFirst && written && queuedSecond && kept && removed &&
          queuedThird && restored && !g_persistence_failed.load(),
          "review marker removed outside the engine is rewritten before the next order");
    cleanup(path);
}

void test_marker_mode_change() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    OrderRequest order;
    order.symbol = "SIM.NQ";
    const bool queued = g_app.queue.push_persisted(order) == QueuePushResult::queued;
    OrderRequest popped;
    const bool removed = g_app.queue.pop(popped);
    flatten_submission_finished(order.symbol, SubmissionOutcome::uncertain);
    if (g_fired_f) {
        if (std::fclose(g_fired_f) != 0) ++failures;
        g_fired_f = nullptr;
    }
    g_fired_day.clear();
    g_cfg.flatten = false;
    g_cfg.wl_clipboard = false;
    g_review_guard.store(false);
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.source_ready = false;
        g_flatten_lifecycle.reconciliation_required = false;
        g_flatten_lifecycle.uncertain.clear();
    }
    fired.clear();
    const bool reloaded = fired_load(fired);
    OrderRequest next;
    next.symbol = "NEXT.NQ";
    const bool blocked = g_app.queue.push_persisted(next) == QueuePushResult::flatten_blocked;
    check(loaded && queued && removed && reloaded && blocked,
          "durable review cannot be bypassed by restarting in another order mode");
    cleanup(path);
}

void test_initial_load_pending() {
    const std::string path = reset_state();
    std::atomic<bool> finished{false};
    FlattenResult result = FlattenResult::retry;
    std::thread flatten([&] {
        result = run_flatten_session("09:30:00");
        finished.store(true);
    });
    const bool active = wait_active();
    Sleep(1300);
    const bool waited = !finished.load();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    flatten.join();
    check(active && waited && loaded && result == FlattenResult::complete,
          "flatten waits for initial fired-state loading");
    cleanup(path);
}

void test_batching() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        for (int i = 0; i < 41; ++i)
            g_flatten_lifecycle.accepted.insert("SIM" + std::to_string(i) + ".NQ");
    }
    const FlattenResult result = run_flatten_session("09:30:00");
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        bool batches = simulated::flattenRequests.size() == 2;
        if (batches) {
            for (size_t i = 0; i < simulated::flattenRequests.size(); ++i) {
                const std::string& req = simulated::flattenRequests[i];
                const int commas = static_cast<int>(std::count(req.begin(), req.end(), ','));
                batches = batches && commas == (i == 0 ? 39 : 0);
            }
        }
        check(loaded && result == FlattenResult::complete && batches,
              "41 acknowledged symbols use two batches with one successful attempt each");
    }
    cleanup(path);
}

void test_retry_until_success() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.accepted.insert("RETRY.NQ");
    }
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::failFlattenAttempts = 2;
    }
    const FlattenResult result = run_flatten_session("09:30:00");
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        check(loaded && result == FlattenResult::complete &&
              simulated::flattenRequests.size() == 3,
              "failed Flatten attempts retry but stop after first success");
    }
    cleanup(path);
}

void test_response_parser() {
    const std::string valid = "{\"Responce\":{\"\\u0053uccess\":true,\"Content\":[1,null]}}";
    const std::string duplicate = "{\"Responce\":{\"Success\":\"true\",\"Success\":\"false\"}}";
    const std::string nested = "{\"Other\":{\"Success\":\"true\"},\"Responce\":{\"Success\":\"false\"}}";
    const std::string truncated = "{\"Responce\":{\"Success\":\"true\"";
    const std::string inconsistent = "{\"Responce\":{\"Success\":\"true\",\"Errors\":\"denied\"}}";
    check(PproJsonReader{valid}.succeeded() &&
          !PproJsonReader{duplicate}.succeeded() &&
          !PproJsonReader{nested}.succeeded() &&
          !PproJsonReader{truncated}.succeeded() &&
          !PproJsonReader{inconsistent}.succeeded(),
          "only a complete unambiguous response envelope authorizes flatten success");
}

void test_chunked_flatten() {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.accepted.insert("CHUNK.NQ");
    }
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::chunkedFlatten = true;
    }
    const FlattenResult result = run_flatten_session("09:30:00");
    check(loaded && result == FlattenResult::complete,
          "complete chunked response with split JSON is decoded");
    cleanup(path);
}

void test_failed_flatten(int mode) {
    const std::string path = reset_state();
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        g_flatten_lifecycle.accepted.insert("FAIL.NQ");
    }
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::failFlatten = mode == 0;
        simulated::flattenHttpError = mode == 1;
        simulated::truncateFlatten = mode == 2;
        simulated::misleadingFlatten = mode == 3;
    }
    FlattenResult result = FlattenResult::complete;
    std::thread flatten([&] { result = run_flatten_session("09:30:00"); });
    {
        std::unique_lock<std::mutex> lock(simulated::mutex);
        simulated::cv.wait_for(lock, std::chrono::seconds(8),
                               [] { return simulated::flattenRequests.size() >= 5; });
    }
    g_app.running.store(false);
    flatten.join();
    bool latched;
    {
        std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
        latched = g_flatten_lifecycle.reconciliation_required;
    }
    const char* name = mode == 0 ? "negative Flatten response blocks completion"
                     : mode == 1 ? "HTTP 500 Flatten response blocks completion"
                     : mode == 2 ? "truncated Flatten response blocks completion"
                                 : "unrelated success field cannot authorize completion";
    check(loaded && result != FlattenResult::complete && latched, name);
    cleanup(path);
}
}

static void test_setup_path_compatibility() {
    const std::string missingPath =
        "<Response><Success>false</Success><Content></Content><Errors>"
        "<Error>Invalid path: SetJSonOn</Error></Errors></Response>";
    const std::string header =
        "HTTP/1.1 404 Not Found\r\nContent-Type: text/xml\r\nContent-Length: " +
        std::to_string(missingPath.size()) + "\r\n\r\n";

    for (int test = 0; test < 5; ++test) {
        const std::string path = reset_state();
        if (test == 0 || test == 1) {
            simulated::primarySetupReply = header + missingPath + "\r\n";
            simulated::failAlternateSetup = test == 1;
        } else if (test == 2) {
            simulated::primarySetupReply = header + missingPath.substr(0, missingPath.size() - 1);
        } else if (test == 3) {
            simulated::primarySetupReply = header + missingPath + "\r\nUnexpected data";
        } else {
            std::string unrelated = missingPath;
            unrelated.replace(unrelated.find("SetJSonOn"), 9, "OtherPath");
            simulated::primarySetupReply = header + unrelated;
        }
        Gateway gateway(g_cfg);
        const bool connected = gateway.connect_gateway();
        const auto& requests = simulated::setupRequests;
        if (test < 2) {
            check(connected == (test == 0) && simulated::orderSends == 0 &&
                  requests.size() == 2 && requests[0].first != requests[1].first &&
                  requests[1].second.find("GET /SetJSonON ") == 0,
                  test == 0 ? "recorded Axiom 404 tries official spelling on a fresh connection"
                            : "documented spelling still requires a complete successful JSON reply");
        } else {
            check(!connected && simulated::orderSends == 0 && requests.size() == 1,
                  test == 2 ? "truncated 404 cannot trigger alternate JSON setup" :
                  test == 3 ? "unexpected extra 404 bytes cannot trigger alternate JSON setup" :
                              "unrelated complete 404 cannot trigger alternate JSON setup");
        }
        cleanup(path);
    }
}

int main() {
    prefix = "sim_flatten_" + std::to_string(GetCurrentProcessId()) +
             "_" + std::to_string(GetTickCount64());
    test_inflight_and_cutoff();
    test_failed_gateway_setup();
    test_setup_path_compatibility();
    test_bounded_connections();
    test_queued_before_cutoff();
    test_expired_order_drained_without_send();
    test_concurrent_cutoff();
    test_unknown_response();
    test_flatten_without_acknowledged_orders();
    test_paired_locator_tracks_over_http_by_default();
    test_prior_fired_state();
    test_cross_day_review();
    test_locator_review_without_flatten();
    test_review_marker_failure();
    test_manual_review_confirmation();
    test_stale_dialog_confirmation();
    test_marker_write_failure_blocks_queue();
    test_marker_restored_after_removal();
    test_marker_mode_change();
    test_initial_load_pending();
    test_batching();
    test_retry_until_success();
    test_response_parser();
    test_chunked_flatten();
    test_failed_flatten(0);
    test_failed_flatten(1);
    test_failed_flatten(2);
    test_failed_flatten(3);
    std::printf("%d cases, %d failures\n", cases, failures);
    return failures == 0 ? 0 : 1;
}
