#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS
#include "imbalance_order.cpp"

struct TestGateway {
    SOCKET listener = INVALID_SOCKET;
    std::atomic<bool> stop{false};
    std::atomic<bool> failed{false};
    std::mutex mtx;
    std::condition_variable cv;
    bool order_seen = false;
    bool release_order = false;
    bool hold_flatten = false;
    bool order_actions = false;
    std::string expected_host;
    int order_count = 0;
    int flatten_count = 0;
    int cancel_count = 0;
    std::vector<std::thread> clients;
    std::thread acceptor;

    std::string action_response(const std::string& request) {
        if (request.find("GET /SetJSonOn HTTP/1.1\r\n") == 0) return "\"JSON\"";
        if (request.find("GET /ExecuteOrder?symbol=SOCKET.NQ&limitprice=10.25"
                         "&ordername=SIM%20BUY&shares=1 HTTP/1.1\r\n") == 0 && order_count == 0) {
            ++order_count;
            return "\"MOCK_REQUEST_1\"";
        }
        if (request.find("GET /GetOrderNumber?requestid=MOCK_REQUEST_1 HTTP/1.1\r\n") == 0 &&
            order_count == 1) return "{\"OrderNumber\":\"MOCK_ORDER_1\"}";
        if (request.find("GET /GetOrderState?ordernumber=MOCK_ORDER_1 HTTP/1.1\r\n") == 0 &&
            order_count == 1) {
            return cancel_count == 1 ? "{\"OrderState\":\"Canceled\"}" : "{\"OrderState\":\"Accepted\"}";
        }
        if (request.find("GET /CancelOrder?type=ordernumber&ordernumber=MOCK_ORDER_1 HTTP/1.1\r\n") == 0 &&
            order_count == 1 && cancel_count == 0) {
            ++cancel_count;
            return "\"Cancel accepted\"";
        }
        failed.store(true);
        return "null";
    }

    bool start(unsigned short& port) {
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == INVALID_SOCKET) return false;
        BOOL exclusive = TRUE;
        if (setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       (const char*)&exclusive, sizeof(exclusive)) != 0) return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(listener, (sockaddr*)&addr, sizeof(addr)) != 0) return false;
        int size = sizeof(addr);
        if (getsockname(listener, (sockaddr*)&addr, &size) != 0) return false;
        port = ntohs(addr.sin_port);
        if (port == 0 || port == 8080 || listen(listener, 8) != 0) return false;
        expected_host = "\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\n";
        acceptor = std::thread([this] {
            while (!stop.load()) {
                fd_set readset;
                FD_ZERO(&readset);
                FD_SET(listener, &readset);
                timeval wait{0, 100000};
                const int ready = select(0, &readset, nullptr, nullptr, &wait);
                if (ready == SOCKET_ERROR) { failed.store(true); break; }
                if (!ready) continue;
                SOCKET client = accept(listener, nullptr, nullptr);
                if (client == INVALID_SOCKET) { failed.store(true); break; }
                clients.emplace_back([this, client] { serve(client); });
            }
        });
        return true;
    }

    void serve(SOCKET client) {
        DWORD timeout = 500;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
        std::string input;
        char buffer[2048];
        while (!stop.load()) {
            int n = recv(client, buffer, sizeof(buffer), 0);
            if (n <= 0) {
                if (n == SOCKET_ERROR && WSAGetLastError() == WSAETIMEDOUT) continue;
                break;
            }
            input.append(buffer, n);
            size_t end;
            while ((end = input.find("\r\n\r\n")) != std::string::npos) {
                std::string request = input.substr(0, end + 4);
                input.erase(0, end + 4);
                if (request.find(expected_host) == std::string::npos) failed.store(true);
                std::string content = "\"SIM_1\"";
                if (order_actions) {
                    content = action_response(request);
                } else if (request.find("GET /ExecuteOrder?") == 0) {
                    std::unique_lock<std::mutex> lock(mtx);
                    ++order_count;
                    order_seen = true;
                    cv.notify_all();
                    cv.wait(lock, [this] { return release_order || stop.load(); });
                    if (stop.load()) break;
                } else if (request.find("GET /Flatten?") == 0) {
                    std::unique_lock<std::mutex> lock(mtx);
                    if (request.find("symbol=SOCKET.NQ") == std::string::npos)
                        failed.store(true);
                    ++flatten_count;
                    if (hold_flatten) {
                        cv.wait(lock, [this] { return stop.load(); });
                        break;
                    }
                } else if (request.find("GET /SetJSonOn ") != 0) {
                    failed.store(true);
                }
                const std::string body =
                    "{\"Responce\":{\"Success\":\"true\",\"Content\":" + content + ",\"Errors\":\"\"}}";
                const std::string response =
                    "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                    "\r\nConnection: keep-alive\r\n" +
                    (order_actions ? "Content-Type: text/json\r\n" : "") +
                    "\r\n" + body + (order_actions ? "\r\n" : "");
                if (order_actions) {
                    std::printf("MOCK TCP t_us=%lld request_bytes=%zu response_bytes=%zu\n%s%s\n",
                                now_us(), request.size(), response.size(), request.c_str(),
                                response.c_str());
                }
                int sent = 0;
                while (sent < (int)response.size()) {
                    n = send(client, response.data() + sent, (int)response.size() - sent, 0);
                    if (n <= 0) { failed.store(true); break; }
                    sent += n;
                }
            }
        }
        closesocket(client);
    }

    void finish() {
        stop.store(true);
        cv.notify_all();
        if (acceptor.joinable()) acceptor.join();
        if (listener != INVALID_SOCKET) closesocket(listener);
        for (std::thread& client : clients) client.join();
    }
};

static bool exercise_order_actions(unsigned short port) {
    Config cfg;
    cfg.headless = true;
    g_cfg.engine_id = "mock_trace_" + std::to_string(GetCurrentProcessId()) +
                      "_" + std::to_string(GetTickCount64());
    cfg.gateway_host = "127.0.0.1";
    cfg.gateway_port = port;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    if (!gateway.connect_gateway()) return false;

    const std::string symbol = "SOCKET.NQ";
    {
        std::lock_guard<std::mutex> lock(g_wl_mtx);
        g_whitelist.insert(symbol);
        g_whitelist_ready.store(true);
        g_wl_ver.store(1);
        g_wl_clip_ver.store(1);
        g_wl_clip_started_us.store(now_us());
    }
    long long rtt_us = 0;
    std::string result;
    const bool ordered = gateway.execute_order(symbol, "Buy", 10.25, 1, "SIM BUY", result, rtt_us);
    const std::string request = gateway.last_request_id();
    std::printf("ORDER accepted=%d request_id=%s result=%s reply_read_us=%lld send_us=%lld\n",
                ordered, request.c_str(), result.c_str(), rtt_us, gateway.last_send_us());
    const std::string number = gateway.query_order_number(request);
    const std::string before = gateway.query_order_state(number);
    if (!ordered || number != "MOCK_ORDER_1" || before != "Accepted") return false;
    std::printf("TRACK order_number=%s state_before=%s\n", number.c_str(), before.c_str());

    const bool blocked = !gateway.cancel_order(number, symbol, result, rtt_us) &&
                         result.find("cancel blocked before dispatch:") == 0;
    std::printf("CANCEL while_included blocked=%d result=%s\n", blocked, result.c_str());
    {
        std::lock_guard<std::mutex> lock(g_wl_mtx);
        g_whitelist.erase(symbol);
        g_wl_ver.store(2);
        g_wl_clip_ver.store(2);
        g_wl_clip_started_us.store(now_us());
    }
    const bool canceled = gateway.cancel_order(number, symbol, result, rtt_us);
    const std::string after = gateway.query_order_state(number);
    std::printf("CANCEL after_exclusion accepted=%d order_number=%s state_after=%s result=%s reply_read_us=%lld\n",
                canceled, number.c_str(), after.c_str(), result.c_str(), rtt_us);
    return blocked && canceled && after == "Canceled";
}

static bool verify_gateway_trace() {
    const std::string path = log_path("gateway_trace_");
    FILE* file = _fsopen(path.c_str(), "rb", _SH_DENYNO);
    if (!file) return false;
    char buffer[8192];
    const size_t size = std::fread(buffer, 1, sizeof(buffer), file);
    std::fclose(file);
    const std::string trace(buffer, size);
    const size_t records = std::count(trace.begin(), trace.end(), '\n');
    const bool valid = records == 6 &&
        trace.find("transport=framed") != std::string::npos &&
        trace.find("http=200") != std::string::npos &&
        trace.find("path=\"/ExecuteOrder?symbol=SOCKET.NQ") != std::string::npos &&
        trace.find("path=\"/GetOrderNumber?requestid=MOCK_REQUEST_1\"") != std::string::npos &&
        trace.find("path=\"/CancelOrder?type=ordernumber&ordernumber=MOCK_ORDER_1\"") != std::string::npos &&
        trace.find("\\x22Canceled\\x22") != std::string::npos &&
        trace.find("omitted_bytes=0") != std::string::npos;
    std::printf("%s: gateway trace records=%zu file=%s\n",
                valid ? "PASS" : "FAIL", records, path.c_str());
    return valid;
}

int main(int argc, char** argv) {
    const bool actions = argc == 2 && std::strcmp(argv[1], "--order-actions") == 0;
    if (!actions && argc != 1) {
        std::fputs("Usage: test_flatten_socket.exe [--order-actions]\n", stderr);
        return 2;
    }
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 2;
    TestGateway mock;
    mock.order_actions = actions;
    unsigned short port = 0;
    if (!mock.start(port)) {
        mock.finish();
        WSACleanup();
        std::fprintf(stderr, "FAIL: cannot start isolated loopback mock\n");
        return 2;
    }
    if (actions) {
        std::printf("LOCAL MOCK ONLY 127.0.0.1:%u; settings and live gateway are not used.\n",
                    static_cast<unsigned>(port));
        const bool exercised = exercise_order_actions(port);
        mock.finish();
        WSACleanup();
        const bool trace_valid = verify_gateway_trace();
        const bool ok = exercised && !mock.failed.load() &&
                        mock.order_count == 1 && mock.cancel_count == 1 && trace_valid;
        std::printf("%s: mock orders=%d mock cancellations=%d\n",
                    ok ? "PASS" : "FAIL", mock.order_count, mock.cancel_count);
        return ok ? 0 : 1;
    }
    g_cfg = Config{};
    g_cfg.headless = false;
    g_cfg.flatten = true;
    g_cfg.gateway_host = "127.0.0.1";
    g_cfg.gateway_port = port;
    g_cfg.engine_id = "sim_socket_" + std::to_string(GetCurrentProcessId()) +
                      "_" + std::to_string(GetTickCount64());
    std::string path;
    fired_file_paths(path);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        mock.finish();
        WSACleanup();
        return 2;
    }
    std::unordered_set<std::string> fired;
    const bool loaded = fired_load(fired);
    g_app.running.store(true);
    OrderRequest order;
    order.symbol = "SOCKET.NQ";
    order.side = "Buy";
    order.price = 10.0;
    order.size = 100;
    const bool queued = g_app.queue.push_persisted(order) == QueuePushResult::queued;
    std::thread worker(order_worker_main, 0);
    bool sent;
    {
        std::unique_lock<std::mutex> lock(mock.mtx);
        sent = mock.cv.wait_for(lock, std::chrono::seconds(3),
                                [&] { return mock.order_seen; });
    }
    std::atomic<bool> finished{false};
    FlattenResult result = FlattenResult::retry;
    std::thread flatten([&] {
        result = run_flatten_session("09:30:00");
        finished.store(true);
    });
    bool active = false;
    for (int i = 0; i < 300 && !active; ++i) {
        {
            std::lock_guard<std::mutex> lock(g_flatten_lifecycle.mtx);
            active = g_flatten_lifecycle.active;
        }
        if (!active) Sleep(10);
    }
    OrderRequest late = order;
    late.symbol = "LATE.NQ";
    const bool blocked = g_app.queue.push_persisted(late) == QueuePushResult::flatten_blocked;
    Sleep(1300);
    const bool waited = !finished.load();
    {
        std::lock_guard<std::mutex> lock(mock.mtx);
        mock.release_order = true;
    }
    mock.cv.notify_all();
    flatten.join();
    g_app.running.store(false);
    worker.join();
    mock.finish();
    bool counts;
    {
        std::lock_guard<std::mutex> lock(mock.mtx);
        counts = mock.order_count == 1 && mock.flatten_count == 1;
    }
    bool ok = loaded && queued && sent && active && blocked && waited && counts &&
              !mock.failed.load() && result == FlattenResult::complete;
    if (g_fired_f) {
        if (std::fclose(g_fired_f) != 0) ok = false;
        g_fired_f = nullptr;
    }
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(path.c_str())) ok = false;
    const std::string marker = path + ".review";
    if (GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(marker.c_str())) ok = false;

    TestGateway stalled;
    unsigned short stalledPort = 0;
    stalled.hold_flatten = true;
    bool started = stalled.start(stalledPort);
    bool valid = true;
    std::string response;
    ULONGLONG elapsed = 0;
    if (started) {
        g_cfg.gateway_port = stalledPort;
        const ULONGLONG start = GetTickCount64();
        response = plain_get_t("/Flatten?symbol=SOCKET.NQ", 200, &valid);
        elapsed = GetTickCount64() - start;
    }
    stalled.finish();
    const bool deadline_ok = started && !valid && response.empty() &&
                             stalled.flatten_count == 1 && !stalled.failed.load() &&
                             elapsed >= 150 && elapsed < 1500;
    ok = ok && deadline_ok;
    WSACleanup();
    std::printf("%s: real TCP mock on isolated port %u, delayed response and flatten cutoff\n",
                ok ? "PASS" : "FAIL", (unsigned)port);
    std::printf("%s: stalled loopback Flatten reply is bounded (%llu ms)\n",
                deadline_ok ? "PASS" : "FAIL", elapsed);
    return ok ? 0 : 1;
}
