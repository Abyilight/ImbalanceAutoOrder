#include "preview.cpp"
#include <cstdio>

namespace {
std::string realtime_prefix() {
    SYSTEMTIME utc{},et{};
    std::string day,error;
    GetSystemTime(&utc);
    if (!trading_ledger::eastern_time(utc,et,day,error)) return {};
    char prefix[72]{};
    sprintf_s(prefix,"Message=IMBALANCE,MarketTime=%02u:%02u:%02u.%03u,",et.wHour,et.wMinute,et.wSecond,et.wMilliseconds);
    return prefix;
}
bool wait_readable(SOCKET socket_handle, long seconds) {
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(socket_handle, &read_set);
    timeval timeout{seconds, 0};
    return select(0, &read_set, nullptr, nullptr, &timeout) == 1;
}

bool create_loopback_socket(SOCKET& result, int type, unsigned short& port) {
    result = socket(AF_INET, type, type == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP);
    if (result == INVALID_SOCKET) return false;
    BOOL exclusive = TRUE;
    if (setsockopt(result, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(result, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) return false;
    int length = sizeof(address);
    if (getsockname(result, reinterpret_cast<sockaddr*>(&address), &length) != 0) return false;
    port = ntohs(address.sin_port);
    return port != 8080 && port != 0;
}

bool write_all(SOCKET socket_handle, const std::string& value) {
    size_t written = 0;
    while (written < value.size()) {
        const int n = send(socket_handle, value.data() + written,
                           static_cast<int>(value.size() - written), 0);
        if (n <= 0) return false;
        written += static_cast<size_t>(n);
    }
    return true;
}

enum class FeedCase { success, register_http_400, register_failure_envelope, output_http_400 };

bool serve(FeedCase scenario, SOCKET server, unsigned short udp_port, std::string& error) {
    const bool reject_register = scenario == FeedCase::register_http_400 ||
        scenario == FeedCase::register_failure_envelope;
    const int count = reject_register ? 1 : 2;
    for (int i = 0; i < count; ++i) {
        if (!wait_readable(server, 5)) { error = "mock accept timed out"; return false; }
        SOCKET client = accept(server, nullptr, nullptr);
        if (client == INVALID_SOCKET) { error = "mock accept failed"; return false; }
        char buffer[4096] = {};
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos && request.size() < 4096) {
            if (!wait_readable(client, 5)) {
                closesocket(client);
                error = "mock receive timed out";
                return false;
            }
            const int n = recv(client, buffer, sizeof(buffer), 0);
            if (n <= 0) { closesocket(client); error = "mock request read failed"; return false; }
            request.append(buffer, n);
        }
        const std::string expected = i == 0 ? "GET /Register?symbol=*.NQ,*.NY&feedtype=IMBALANCE "
                                           : "GET /SetOutput?symbol=*.NQ,*.NY&feedtype=IMBALANCE&output=" +
                                                 std::to_string(udp_port) + "&status=on ";
        if (request.find(expected) != 0) {
            closesocket(client);
            error = "unexpected request: " + request.substr(0, request.find("\r\n"));
            return false;
        }
        const bool bad_request = (i == 0 && scenario == FeedCase::register_http_400) ||
            (i == 1 && scenario == FeedCase::output_http_400);
        const std::string body = scenario == FeedCase::register_failure_envelope
            ? "{\"Responce\":{\"Success\":\"false\"}}" : "";
        const std::string response = (bad_request ? "HTTP/1.1 400 Bad Request\r\n" : "HTTP/1.1 200 OK\r\n") +
            std::string("Content-Length: ") + std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n" + body;
        const bool sent = write_all(client, response);
        closesocket(client);
        if (!sent) { error = "mock response failed"; return false; }
    }
    if (scenario == FeedCase::success) {
        SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (udp == INVALID_SOCKET) { error = "mock UDP socket failed"; return false; }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(udp_port);
        const auto prefix=realtime_prefix();
        const std::string record = prefix +
            "Symbol=MOCK.NQ,Side=B,Volume=123,Mmid=Q,AuctionPrice=10.5,"
            "ContinuousPrice=10.4,PairedVolume=456\n" + prefix +
            "Symbol=MOCK.NY,Side=S,Volume=321,Mmid=N,AuctionPrice=21.5";
        const int sent = sendto(udp, record.c_str(), static_cast<int>(record.size()), 0,
                                reinterpret_cast<sockaddr*>(&address), sizeof(address));
        closesocket(udp);
        if (sent != static_cast<int>(record.size())) { error = "mock UDP send failed"; return false; }
    }
    return true;
}

bool run_case(FeedCase scenario) {
    SOCKET server = INVALID_SOCKET, reserved = INVALID_SOCKET;
    unsigned short api_port = 0, udp_port = 0;
    if (!create_loopback_socket(server, SOCK_STREAM, api_port) ||
        listen(server, 4) != 0 || !create_loopback_socket(reserved, SOCK_DGRAM, udp_port)) {
        if (server != INVALID_SOCKET) closesocket(server);
        if (reserved != INVALID_SOCKET) closesocket(reserved);
        std::printf("FAIL: unable to allocate isolated mock ports\n");
        return false;
    }
    closesocket(reserved);
    const HWND status_window = CreateWindowExA(0, "STATIC", "", 0, 0, 0, 0, 0,
                                               HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!status_window) { closesocket(server); return false; }
    clear_rows();
    g_running.store(true);
    std::string error;
    bool served = false;
    std::thread mock([&] { served = serve(scenario, server, udp_port, error); });
    std::thread receiver(feed_worker, status_window, 1, api_port, udp_port, BoardMode::standard);
    bool observed = false;
    for (int i = 0; i < 100; ++i) {
        {
            std::lock_guard<std::mutex> lock(g_rows_mutex);
            auto it = g_rows.find("MOCK.NQ");
            if (it != g_rows.end()) {
                const auto ny = g_rows.find("MOCK.NY");
                observed = it->second.size == 123 && it->second.paired && *it->second.paired == 456 &&
                    ny != g_rows.end() && ny->second.size == 321;
            }
        }
        if (observed || !g_running.load()) break;
        Sleep(50);
    }
    const bool stopped_on_error = !g_running.load();
    g_running.store(false);
    receiver.join();
    mock.join();
    const bool extra_request = wait_readable(server, 0);
    closesocket(server);
    std::string reported;
    bool subscribed=false;
    MSG message{};
    while (PeekMessageA(&message, status_window, kStatusMessage, kStatusMessage, PM_REMOVE)) {
        auto* status = reinterpret_cast<std::string*>(message.lParam);
        if (*status=="API setup returned HTTP 2xx. Waiting for UDP quotes.") subscribed=true;
        reported = *status;
        delete status;
    }
    DestroyWindow(status_window);
    const bool success = scenario == FeedCase::success;
    const char* expected_status = "IMBALANCE received. Check the latest quote age for each market.";
    if (scenario == FeedCase::register_http_400) expected_status = "ERROR: Register: API returned HTTP 400";
    if (scenario == FeedCase::register_failure_envelope) expected_status = "ERROR: Register: API response reported Success=false";
    if (scenario == FeedCase::output_http_400) expected_status = "ERROR: SetOutput: API returned HTTP 400";
    if (!served || extra_request || observed != success || (!success && !stopped_on_error) ||
        subscribed != success || reported.find(expected_status) != 0) {
        std::printf("FAIL: mock case %d observed=%d setup=%d status=%s: %s\n",
                    static_cast<int>(scenario), observed ? 1 : 0, subscribed ? 1 : 0, reported.c_str(), error.c_str());
        return false;
    }
    return true;
}

bool passive_udp_case() {
    SOCKET reserved = INVALID_SOCKET;
    unsigned short udp_port = 0;
    if (!create_loopback_socket(reserved, SOCK_DGRAM, udp_port)) {
        if (reserved != INVALID_SOCKET) closesocket(reserved);
        std::printf("FAIL: allocate passive UDP port\n");
        return false;
    }
    closesocket(reserved);
    clear_rows();
    g_running.store(true);
    std::thread receiver(feed_worker, nullptr, 1,
                         static_cast<unsigned short>(0), udp_port, BoardMode::listen);
    SOCKET sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sender == INVALID_SOCKET) {
        g_running.store(false);
        receiver.join();
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(udp_port);
    const std::string record = realtime_prefix() +
        "Symbol=PASSIVE.NQ,Side=S,Volume=777,Mmid=Q,AuctionPrice=12.34";
    const std::string invalid = "Symbol=BROKEN.NQ,Side=X,Volume=1";
    bool observed = false;
    for (int i = 0; i < 30 && g_running.load(); ++i) {
        sendto(sender, invalid.c_str(), static_cast<int>(invalid.size()), 0,
               reinterpret_cast<sockaddr*>(&address), sizeof(address));
        sendto(sender, record.c_str(), static_cast<int>(record.size()), 0,
               reinterpret_cast<sockaddr*>(&address), sizeof(address));
        {
            std::lock_guard<std::mutex> lock(g_rows_mutex);
            const auto it = g_rows.find("PASSIVE.NQ");
            observed = it != g_rows.end() && it->second.size == 777 && g_health.rejected() > 0 &&
                g_health.observe(feed_health::Source::udp, "PASSIVE.NQ", GetTickCount64(), true).state ==
                    feed_health::State::recent;
        }
        if (observed) break;
        Sleep(50);
    }
    closesocket(sender);
    g_running.store(false);
    receiver.join();
    {
        std::lock_guard<std::mutex> lock(g_rows_mutex);
        observed = observed && g_health.observe(feed_health::Source::udp, "PASSIVE.NQ",
            GetTickCount64(), false).state == feed_health::State::stopped;
    }
    if (!observed) std::printf("FAIL: passive UDP record was not received\n");
    return observed;
}

} // namespace

int main() {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        std::printf("FAIL: WSAStartup\n");
        return 1;
    }
    bool success = run_case(FeedCase::success) && run_case(FeedCase::register_http_400) &&
        run_case(FeedCase::register_failure_envelope) && run_case(FeedCase::output_http_400) &&
        passive_udp_case();
    market::Row first, second;
    std::string error;
    clear_rows();
    if (!market::parse("Symbol=MOCK.NQ,Side=B,Volume=100,Mmid=Q", first, error) ||
        !market::parse("Symbol=MOCK.NQ,Side=S,Volume=200,Mmid=N", second, error) ||
        !put_row(first) || !put_row(second) || g_rows.size() != 1 ||
        g_rows.at("MOCK.NQ").size != 200) {
        std::printf("FAIL: latest update replaces prior symbol state\n");
        success = false;
    }
    WSACleanup();
    std::printf("%s\n", success ? "MOCK FEED TESTS PASSED" : "MOCK FEED TESTS FAILED");
    return success ? 0 : 1;
}
