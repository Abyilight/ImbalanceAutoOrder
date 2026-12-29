#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace simulated {
std::string sent;
std::vector<std::string> requests;
std::string response;
size_t responseOffset = 0;
int sends = 0;
bool failSend = false;
bool failResponse = false;
int recvDelayMs = 0;
size_t recvLimit = 8192;

int WSAAPI setsockopt(SOCKET, int, int, const char*, int) { return 0; }

int WSAAPI send(SOCKET, const char* data, int length, int) {
    ++sends;
    sent.assign(data, length);
    requests.push_back(sent);
    return failSend ? SOCKET_ERROR : length;
}

int WSAAPI recv(SOCKET, char* data, int length, int) {
    if (failResponse || responseOffset >= response.size()) return 0;
    if (recvDelayMs) Sleep(recvDelayMs);
    const size_t count = (std::min)(recvLimit, (std::min)(static_cast<size_t>(length),
                                    response.size() - responseOffset));
    std::memcpy(data, response.data() + responseOffset, count);
    responseOffset += count;
    return static_cast<int>(count);
}

void reset() {
    sent.clear();
    requests.clear();
    sends = 0;
    responseOffset = 0;
    failSend = false;
    failResponse = false;
    recvDelayMs = 0;
    recvLimit = 8192;
    const std::string body =
        "{\"Responce\":{\"Success\":\"true\",\"Content\":\"SIM_1\",\"Errors\":\"\"}}";
    response = "HTTP/1.1 200 OK\r\nContent-Length: " +
               std::to_string(body.size()) + "\r\n\r\n" + body;
}
}

#define send simulated::send
#define recv simulated::recv
#define setsockopt simulated::setsockopt
#include "imbalance_order.cpp"
#undef setsockopt
#undef send
#undef recv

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
    if (simulated::sends != 0) {
        std::printf("  Mock sends=%d send_failure=%d response_failure=%d recv_delay_ms=%d bytes_per_read=%zu\n",
                    simulated::sends, simulated::failSend, simulated::failResponse,
                    simulated::recvDelayMs, simulated::recvLimit);
        for (const auto& request : simulated::requests)
            std::printf("  HTTP request (%zu bytes):\n%s", request.size(), request.c_str());
        std::printf("  HTTP response fixture (%zu bytes; %zu delivered):\n%s\n",
                    simulated::response.size(), simulated::responseOffset,
                    simulated::response.c_str());
    } else {
        std::puts("  Mock sends=0");
    }
}

void whitelist(bool ready, bool contains, unsigned version, unsigned copiedVersion,
               bool expired = false) {
    std::lock_guard<std::mutex> lock(g_wl_mtx);
    g_whitelist.clear();
    if (contains) g_whitelist.insert("ABC.NQ");
    g_whitelist_ready.store(ready);
    g_wl_ver.store(version);
    g_wl_clip_ver.store(copiedVersion);
    g_wl_clip_started_us.store(now_us() - (expired ? kClipboardCopyMaxAgeUs : 0));
}

void test_dispatch_and_cancel() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    std::string result;
    long long rtt = 0;

    simulated::reset();
    whitelist(false, true, 1, 1);
    bool ok = gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY",
                                    result, rtt);
    check(!ok && simulated::sends == 0 &&
          result.find("blocked before dispatch:") == 0,
          "unready whitelist blocks order before send");

    simulated::reset();
    whitelist(true, false, 2, 2);
    ok = gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY", result, rtt);
    check(!ok && simulated::sends == 0,
          "removed symbol blocks order at dispatch");

    simulated::reset();
    whitelist(true, true, 3, 3);
    ok = gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY", result, rtt);
    check(ok && simulated::sends == 1 &&
          simulated::sent.find("GET /ExecuteOrder?symbol=ABC.NQ") == 0 &&
          gateway.last_request_id() == "SIM_1",
          "confirmed included symbol is sent once");

    simulated::reset();
    whitelist(true, true, 3, 3, true);
    ok = gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY", result, rtt);
    check(!ok && simulated::sends == 0,
          "expired inclusion blocks order at dispatch even if ready");

    simulated::reset();
    whitelist(true, false, 4, 4, true);
    ok = gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt);
    check(!ok && simulated::sends == 0,
          "expired exclusion blocks cancellation at dispatch even if ready");

    simulated::reset();
    whitelist(false, false, 4, 3);
    ok = gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt);
    check(!ok && simulated::sends == 0,
          "unready whitelist cannot authorize cancellation");

    simulated::reset();
    whitelist(true, false, 4, 3);
    ok = gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt);
    check(!ok && simulated::sends == 0,
          "unconfirmed exclusion cannot authorize cancellation");

    simulated::reset();
    whitelist(true, true, 5, 5);
    ok = gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt);
    check(!ok && simulated::sends == 0,
          "symbol restored before dispatch blocks cancellation");

    simulated::reset();
    whitelist(true, false, 6, 6);
    ok = gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt);
    check(ok && simulated::sends == 1 &&
          simulated::sent.find("GET /CancelOrder?type=ordernumber&ordernumber=SIM_1") == 0,
          "confirmed exclusion sends one exact-order cancellation");
}

void test_uncertain_sends() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    std::string result;
    long long rtt = 0;
    whitelist(true, true, 1, 1);

    simulated::reset();
    simulated::failSend = true;
    bool ok = gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY",
                                    result, rtt);
    check(!ok && simulated::sends == 1 &&
          result.find("UNKNOWN, not retried") != std::string::npos,
          "uncertain order send is not retried");

    simulated::reset();
    simulated::failResponse = true;
    ok = gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY", result, rtt);
    check(!ok && simulated::sends == 1 &&
          result.find("UNKNOWN, not retried") != std::string::npos,
          "lost order response is not retried");

    whitelist(true, false, 2, 2);
    simulated::reset();
    simulated::failResponse = true;
    ok = gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt);
    check(!ok && simulated::sends == 1 &&
          result.find("UNKNOWN, not retried") != std::string::npos,
          "lost cancellation response is not retried");
}

void test_cancel_response_envelope() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    whitelist(true, false, 1, 1);
    std::string result;
    long long rtt = 0;

    simulated::reset();
    const std::string body =
        "{\"Other\":{\"Success\":\"true\"},\"Responce\":{\"Success\":\"false\",\"Errors\":\"denied\"}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    check(!gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt) &&
          simulated::sends == 1 && result.find("not confirmed") != std::string::npos,
          "unrelated success field cannot confirm cancellation or trigger a retry");
}

void test_persistence_failure_blocks_queued_order() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    MpQueue queue;
    OrderRequest order;
    order.symbol = "ABC.NQ";
    const bool queued = queue.push(order);
    {
        std::lock_guard<std::mutex> lock(g_fired_file_mtx);
        g_persistence_failed.store(true, std::memory_order_release);
    }
    OrderRequest popped;
    const bool popped_ok = queue.pop(popped);
    simulated::reset();
    whitelist(true, true, 1, 1);
    std::string result;
    long long rtt = 0;
    const bool ok = gateway.execute_order(popped.symbol, "B", 10.0, 100,
                                          "SIM BUY", result, rtt);
    check(queued && popped_ok && !ok && simulated::sends == 0 &&
          result.find("blocked before dispatch: fired-state") == 0,
          "persistence failure blocks an already queued order");
    g_persistence_failed.store(false);
}

void test_queued_trading_date() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    whitelist(true, true, 1, 1);
    std::string result;
    long long rtt = 0;
    simulated::reset();
    const bool blocked = !gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                                 "SIM BUY", result, rtt, "2000-01-01");
    check(blocked && simulated::sends == 0 &&
          result.find("blocked before dispatch: fired-state trading date changed") == 0,
          "previous-day queued order is blocked before dispatch");
    simulated::reset();
    const bool sent = gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                             "SIM BUY", result, rtt, today_str());
    check(sent && simulated::sends == 1,
          "current-day queued order is allowed to dispatch");
}

void test_order_response_envelope() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    whitelist(true, true, 1, 1);
    std::string result;
    long long rtt = 0;
    simulated::reset();
    std::string body =
        "{\"Other\":{\"Success\":\"true\"},\"Responce\":{\"Success\":\"false\"}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    const bool rejected = !gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                                  "SIM BUY", result, rtt);
    check(rejected && simulated::sends == 1 && gateway.last_request_id().empty(),
          "unrelated success field cannot make a rejected order successful");

    simulated::reset();
    body = "{\"Other\":{\"Content\":\"WRONG\"},"
           "\"Responce\":{\"Success\":\"true\",\"Content\":\"RIGHT\"}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    const bool accepted = gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                                 "SIM BUY", result, rtt);
    check(accepted && simulated::sends == 1 && gateway.last_request_id() == "RIGHT",
          "request id is taken only from the successful response envelope");

    simulated::reset();
    body = "{\"Responce\":{\"Success\":true,\"Content\":3}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    check(gateway.execute_order("ABC.NQ", "B", 10.0, 100, "SIM BUY", result, rtt) &&
          simulated::sends == 1 && gateway.last_request_id() == "3",
          "a successful envelope can carry an integral request id");

    simulated::reset();
    body = "{\"Responce\":{\"Success\":\"true\",\"Content\":\"SIM_1\"}}";
    simulated::response = "HTTP/1.1 200 OK\r\n\r\n" + body;
    const bool unframed = !gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                                  "SIM BUY", result, rtt);
    check(unframed && simulated::sends == 1 &&
          result.find("UNKNOWN, not retried") != std::string::npos,
          "unframed order response remains unknown and is not retried");

    simulated::reset();
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n" + body;
    const bool invalidLength = !gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                                       "SIM BUY", result, rtt);
    check(invalidLength && simulated::sends == 1 &&
          result.find("UNKNOWN, not retried") != std::string::npos,
          "invalid order response length remains unknown and is not retried");

    simulated::reset();
    simulated::recvLimit = 1;
    simulated::recvDelayMs = 125;
    simulated::response.insert(simulated::response.find("Content-Length:"),
                               "X-Test-Padding: 12345678901234567890\r\n");
    const ULONGLONG start = GetTickCount64();
    const bool slowHeader = !gateway.execute_order("ABC.NQ", "B", 10.0, 100,
                                                    "SIM BUY", result, rtt);
    const ULONGLONG elapsed = GetTickCount64() - start;
    check(slowHeader && simulated::sends == 1 &&
          result.find("UNKNOWN, not retried") != std::string::npos &&
          elapsed >= 5000 && elapsed < 7000,
          "slow-drip header is bounded and the order is not retried");
}

void test_tracking_response_envelope() {
    Config cfg;
    cfg.gateway_port = 18080;
    Gateway gateway(cfg);
    simulated::reset();
    std::string body =
        "{\"Other\":{\"OrderNumber\":\"WRONG\"},\"Responce\":{\"Success\":\"true\","
        "\"Content\":{\"OrderNumber\":\"RIGHT\"}}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    check(gateway.query_order_number("SIM_1") == "RIGHT",
          "tracked order number comes from the successful response content");

    simulated::reset();
    body = "{\"Other\":{\"OrderNumber\":\"WRONG\"},"
           "\"Responce\":{\"Success\":\"false\",\"Errors\":\"denied\"}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    check(gateway.query_order_number("SIM_1").empty(),
          "failed lookup cannot provide an unrelated order number");

    simulated::reset();
    body = "{\"Other\":{\"OrderState\":\"7\"},\"Responce\":{\"Success\":\"true\","
           "\"Content\":{\"OrderState\":3}}}";
    simulated::response = "HTTP/1.1 200 OK\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    check(gateway.query_order_state("SIM_1") == "3",
          "tracked order state comes from the successful response content");
}

void test_axiom_response_padding() {
    Config cfg;
    cfg.gateway_port = 18080;
    const std::string setup =
        "HTTP/1.1 200 OK\r\nCache-Control: no-cache, must-revalidate\r\n"
        "Connection: Keep-Alive\r\nContent-Type: text/json\r\nContent-length: 126\r\n"
        "Expires: -1\r\n\r\n{\n    \"Responce\": {\n        \"Success\": \"true\",\n"
        "        \"Content\": \"Responce format set to JSon\",\n        \"Errors\": \"\"\n    }\n}\n";
    const std::string orderNumber =
        "{\"Responce\":{\"Success\":true,\"Content\":{\"OrderNumber\":\"SIM_1\"}}}";
    const std::string next = "HTTP/1.1 200 OK\r\nContent-Length: " +
                             std::to_string(orderNumber.size()) + "\r\n\r\n" + orderNumber;
    const char* names[] = {"late CRLF does not corrupt the next HTTP reply",
                           "split CR and LF do not corrupt the next HTTP reply",
                           "coalesced CRLF in the captured Axiom reply is accepted"};
    for (size_t coalesced = 0; coalesced <= 2; ++coalesced) {
        simulated::reset();
        Gateway gateway(cfg);
        std::string response;
        long long rtt = 0;
        simulated::response = setup + "\r\n";
        simulated::recvLimit = setup.size() + coalesced;
        const bool ready = gateway.read_response(response, rtt) && ppro_json_success(response, nullptr);
        simulated::response += next;
        simulated::recvLimit = 1;
        check(ready && gateway.query_order_number("MOCK") == "SIM_1", names[coalesced]);
    }

    for (const std::string& suffix : {std::string(), std::string("\rX"), std::string("\r\n\r\n")}) {
        simulated::reset();
        Gateway gateway(cfg);
        std::string response;
        long long rtt = 0;
        simulated::response = setup + suffix;
        const bool ready = gateway.read_response(response, rtt);
        simulated::response += next;
        check(suffix.empty() ? ready && gateway.query_order_number("MOCK") == "SIM_1" : !ready,
              suffix.empty() ? "unpadded Axiom reply accepts the next response as-is"
                             : "unexpected excess bytes are not accepted as padding");
    }

    simulated::reset();
    Gateway gateway(cfg);
    std::string response;
    long long rtt = 0;
    simulated::response = setup + "\r\n";
    simulated::response[setup.rfind('}')] = ' ';
    check(!gateway.read_response(response, rtt), "incomplete JSON cannot qualify for Axiom padding");

    simulated::reset();
    simulated::response = next + "\r\n";
    check(!gateway.read_response(response, rtt), "unrelated content type cannot use Axiom padding");
}
}

static void test_auction_window_at_send() {
    Config cfg;
    cfg.gateway_port = 18080;
    const time_t now = time(nullptr);
    cfg.window = now_hms(now) < "12:00:00" ? "23:00:00-23:01:00" : "00:00:00-00:01:00";
    Gateway gateway(cfg);
    std::string result;
    long long rtt = 0;
    const std::string day = today_str();

    simulated::reset();
    check(!gateway.execute_order("ABC.NQ", "B", 10.0, 1, "SIM BUY", result, rtt, day, now + 60) &&
          simulated::sends == 0 && result.find("blocked before dispatch: original order window") == 0,
          "final dispatch refuses a queued order outside the configured window");

    cfg.window = "00:00:00-23:59:59";
    simulated::reset();
    check(!gateway.execute_order("ABC.NQ", "B", 10.0, 1, "SIM BUY", result, rtt, day, now - 1) &&
          simulated::sends == 0,
          "another open window cannot revive an expired queued order");

    simulated::reset();
    const time_t deadline = order_window_deadline(now, cfg.window);
    check(deadline >= now && gateway.execute_order("ABC.NQ", "B", 10.0, 1, "SIM BUY",
                                                    result, rtt, day, deadline) &&
          simulated::sends == 1, "a valid queued order still dispatches once");

    bool next_day = false;
    check(active_window_end("23:55:00", "23:50:00-00:10:00;23:00:00-23:59:00", next_day) ==
              "00:10:00" && next_day &&
          active_window_end("09:24:00", "09:15:00-09:30:00;09:23:00-09:36:00;15:55:00-16:00:00",
                            next_day) == "09:36:00" && !next_day,
          "window deadline handles midnight, overlap and non-active later windows");
}

static void test_memory_removal_at_send() {
    Config cfg;
    cfg.gateway_port = 18080;
    cfg.wl_clipboard = true;
    Gateway gateway(cfg);
    whitelist(true, true, 10, 10);
    std::string result;
    long long rtt = 0;
    unsigned version = 0;
    std::vector<std::string> added, removed;
    std::unordered_set<std::string> current;
    const long long started = now_us() - kRemovalConfirmUs;
    publish_memory_whitelist(current, started, version, added, removed);

    simulated::reset();
    check(!gateway.execute_order("ABC.NQ", "B", 10.0, 1, "SIM BUY", result, rtt, today_str()) &&
          simulated::sends == 0, "new order is blocked on the first verified memory removal");
    check(!gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt) && simulated::sends == 0,
          "cancellation waits after the first verified memory removal");

    current.clear();
    publish_memory_whitelist(current, now_us(), version, added, removed);
    check(gateway.cancel_order("SIM_1", "ABC.NQ", result, rtt) && simulated::sends == 1 &&
          simulated::sent.find("GET /CancelOrder?type=ordernumber") == 0,
          "confirmed memory removal allows one exact cancellation");
}

int main() {
    check(qpc_ticks_to_us(9223372036855LL, 10000000LL) == 922337203685LL &&
          qpc_ticks_to_us(123456789LL, 3000000LL) == 41152263LL,
          "performance-counter conversion avoids intermediate overflow");
    test_dispatch_and_cancel();
    test_uncertain_sends();
    test_cancel_response_envelope();
    test_persistence_failure_blocks_queued_order();
    test_queued_trading_date();
    test_order_response_envelope();
    test_tracking_response_envelope();
    test_axiom_response_padding();
    test_auction_window_at_send();
    test_memory_removal_at_send();
    std::printf("%d cases, %d failures\n", cases, failures);
    return failures == 0 ? 0 : 1;
}
