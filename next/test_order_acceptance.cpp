#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include "order_acceptance.h"
#include <cstdio>

#pragma comment(lib, "ws2_32.lib")

namespace {
using namespace order_acceptance;
using namespace trading_ledger;

int failures = 0;
void check(bool ok, const char* name) {
    if (!ok) { std::printf("FAIL: %s\n", name); ++failures; }
}

struct Socket {
    SOCKET handle;
    explicit Socket(SOCKET socket) : handle(socket) {}
    ~Socket() { if (handle != INVALID_SOCKET) closesocket(handle); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

bool send_all(SOCKET socket, const std::string& value) {
    size_t at = 0;
    while (at < value.size()) {
        const int n = send(socket, value.data() + at, static_cast<int>(value.size() - at), 0);
        if (n <= 0) return false;
        at += static_cast<size_t>(n);
    }
    return true;
}

bool read_to_close(SOCKET socket, std::string& bytes) {
    char chunk[512];
    for (;;) {
        const int n = recv(socket, chunk, sizeof(chunk), 0);
        if (n == 0) return true;
        if (n < 0 || bytes.size() + static_cast<size_t>(n) > 8192) return false;
        bytes.append(chunk, static_cast<size_t>(n));
    }
}

struct Step {
    std::string path;
    std::string body;
    unsigned status = 200;
    size_t missing_bytes = 0;
    bool lose_reply = false;
};

// Owns an exclusive OS-selected listener before connecting. Cannot be pointed at
// another process, and rejects 8080 even if Windows would allocate that port.
class LoopbackExchange {
public:
    std::vector<Step> script;
    size_t requests = 0;

    Reply operator()(const std::string& path) {
        const size_t index = requests++;
        if (index >= script.size()) { check(false, "unexpected request or retry"); return {}; }
        const auto& step = script[index];
        const Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        const Socket client(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        if (listener.handle == INVALID_SOCKET || client.handle == INVALID_SOCKET) return fail("create sockets");
        const BOOL exclusive = TRUE;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(address);
        if (setsockopt(listener.handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
            bind(listener.handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
            getsockname(listener.handle, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
            ntohs(address.sin_port) == 8080 || address.sin_port == 0 || listen(listener.handle, 1) != 0 ||
            connect(client.handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
            return fail("establish isolated loopback");

        const Socket server(accept(listener.handle, nullptr, nullptr));
        if (server.handle == INVALID_SOCKET) return fail("accept isolated client");
        const DWORD timeout = 1500;
        for (SOCKET handle : {client.handle, server.handle}) {
            const char* option = reinterpret_cast<const char*>(&timeout);
            if (setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO, option, sizeof(timeout)) != 0 ||
                setsockopt(handle, SOL_SOCKET, SO_SNDTIMEO, option, sizeof(timeout)) != 0)
                return fail("set socket timeout");
        }
        const std::string suffix = " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
        std::string request;
        if (!send_all(client.handle, "GET " + path + suffix) || shutdown(client.handle, SD_SEND) != 0 ||
            !read_to_close(server.handle, request) || request != "GET " + step.path + suffix)
            return fail("unexpected wire request");

        std::string bytes;
        if (!step.lose_reply) {
            const std::string response = "HTTP/1.1 " + std::to_string(step.status) +
                " Mock\r\nContent-Length: " + std::to_string(step.body.size()) +
                "\r\nConnection: close\r\n\r\n" + step.body.substr(0, step.body.size() - step.missing_bytes);
            if (!send_all(server.handle, response)) return fail("send mock response");
        }
        if (shutdown(server.handle, SD_SEND) != 0 || !read_to_close(client.handle, bytes)) return {};
        const size_t end = bytes.find("\r\n\r\n");
        const std::string length_header = "\r\nContent-Length: ";
        const size_t marker = bytes.find(length_header);
        if (end == std::string::npos || marker == std::string::npos || marker >= end ||
            bytes.compare(0, 9, "HTTP/1.1 ") != 0 || bytes.size() < 13 || bytes[12] != ' ') return {};
        const size_t start = marker + length_header.size();
        const size_t length_end = bytes.find("\r\n", start);
        long long length = 0, status = 0;
        if (length_end == std::string::npos || length_end > end ||
            !market::integer(bytes.substr(start, length_end - start), length) ||
            !market::integer(bytes.substr(9, 3), status)) return {};
        return {static_cast<unsigned>(status), static_cast<size_t>(length) == bytes.size() - end - 4,
                bytes.substr(end + 4)};
    }

private:
    static Reply fail(const char* name) { check(false, name); return {}; }
};

constexpr const char* kDay = "2026-11-25";
const std::string submit_path = "/ExecuteOrder?symbol=BRK%2FA.NY&limitprice=9.75000000&ordername=Mock%20Sell%20%26%20Limit&shares=100";
const Routes routes{"Mock Buy Limit", "Mock Sell & Limit"};

std::string ok(const std::string& content) {
    return "{\"Responce\":{\"Success\":true,\"Content\":" + content + ",\"Errors\":\"\"}}";
}

std::vector<Step> tracked_steps(int state) {
    return {{submit_path, ok("\"17\"")},
            {"/GetOrderNumber?requestid=17", ok("{\"OrderNumber\":\"MOCK_17\"}")},
            {"/GetOrderState?ordernumber=MOCK_17", ok("{\"OrderState\":" + std::to_string(state) + "}")}};
}

void run_case(const std::wstring& path, std::vector<Step> script, Result expected,
              State saved_state, OrderState expected_order_state, bool allow_dispatch = true) {
    std::string error;
    market::Row row;
    if (!market::parse("Symbol=BRK/A.NY,Side=S,Volume=25,Mmid=N,AuctionPrice=10", row, error)) {
        check(false, "parse fixture");
        return;
    }
    simulation::Settings settings;
    settings.cushion_abs = 0.25;
    LoopbackExchange exchange;
    exchange.script = std::move(script);
    Report report;
    bool durable_at_dispatch = false;
    {
        Ledger ledger;
        check(ledger.open(path, kDay, error) == OpenResult::ready, "open isolated ledger");
        auto authorize = [&] {
            const auto state = ledger.snapshot();
            durable_at_dispatch = state.records.size() == 1 && state.records[0].state == State::reserved;
            return allow_dispatch;
        };
        check(submit_for_acceptance(row, Session::opening, settings, routes, kDay, ledger,
              exchange, authorize, report, error) == expected, "expected dispatch outcome");
        check(durable_at_dispatch && exchange.requests == exchange.script.size() &&
              report.state == expected_order_state, "persist before send and classify tracked outcome");
        check(submit_for_acceptance(row, Session::opening, settings, routes, kDay, ledger,
              exchange, authorize, report, error) == (saved_state == State::unknown ? Result::blocked : Result::duplicate) &&
              exchange.requests == exchange.script.size(), "no repeat submission after any outcome");
    }
    {
        Ledger ledger;
        check(ledger.open(path, kDay, error) == OpenResult::reconciliation_required, "restart requires review");
        const auto state = ledger.snapshot();
        check(state.records.size() == 1 && state.records[0].state == saved_state &&
              state.review_required, "durably restored outcome");
        if (state.records.size() == 1 && exchange.script.size() == 3)
            check(state.records[0].request_id == "17" && state.records[0].order_number == "MOCK_17",
                  "restore confirmed references even when query is inconclusive");
    }
    check(DeleteFileW(path.c_str()) != 0, "clean isolated ledger");
}

void cancel_case(const std::wstring& path) {
    const std::string state_path = "/GetOrderState?ordernumber=MOCK_17";
    const std::string cancel_path = "/CancelOrder?type=ordernumber&ordernumber=MOCK_17";
    std::string error;
    for (bool terminal : {true, false}) {
        Ledger ledger;
        check(ledger.open(terminal ? path + L".terminal" : path, kDay, error) == OpenResult::ready &&
              ledger.reserve(Session::opening, "BRK/A.NY", 2, kDay, error) == ReserveResult::reserved &&
              ledger.remember_reference(Session::opening, "BRK/A.NY", false, "17", kDay, error) &&
              ledger.remember_reference(Session::opening, "BRK/A.NY", true, "MOCK_17", kDay, error) &&
              ledger.finish(Session::opening, "BRK/A.NY", State::accepted, kDay, error), "seed owned accepted order");
        const Record owned{Session::opening, "BRK/A.NY", State::accepted, "17", "MOCK_17"};
        auto foreign = owned;
        foreign.order_number = "FOREIGN";
        LoopbackExchange exchange;
        CancelReport report;
        check(cancel_for_acceptance(foreign, kDay, ledger, exchange, report, error) == CancelResult::blocked &&
              exchange.requests == 0, "foreign order number cannot be queried or cancelled");
        if (terminal) {
            exchange.script = {{state_path, ok("{\"OrderState\":7}")}};
            check(cancel_for_acceptance(owned, kDay, ledger, exchange, report, error) == CancelResult::already_terminal &&
                  report.state == OrderState::filled && exchange.requests == 1, "terminal status skips cancel mutation");
            check(cancel_for_acceptance(owned, kDay, ledger, exchange, report, error) == CancelResult::blocked &&
                  exchange.requests == 1, "terminal evidence prevents a second attempt");
            continue;
        }
        LoopbackExchange pending;
        pending.script = {{state_path, ok("{\"OrderState\":4}")}, {cancel_path, ok("null")},
                          {state_path, ok("{\"OrderState\":4}")}};
        check(cancel_for_acceptance(owned, kDay, ledger, pending, report, error) == CancelResult::pending &&
              report.acknowledged && report.state == OrderState::partial && ledger.snapshot().unresolved,
              "acknowledged cancel and partial fill remain unresolved");
        check(cancel_for_acceptance(owned, kDay, ledger, pending, report, error) == CancelResult::blocked &&
              pending.requests == 3 && ledger.reserve(Session::closing, "NEXT.NY", 2, kDay, error) ==
              ReserveResult::unresolved, "pending cancel blocks new dispatch and is never resent");
    }
    {
        check(DeleteFileW((path + L".terminal").c_str()) != 0, "clean isolated terminal fixture");
        Ledger ledger;
        check(ledger.open(path, kDay, error) == OpenResult::reconciliation_required, "reopen pending cancel ledger");
        const auto snapshot = ledger.snapshot();
        if (snapshot.records.size() != 1) { check(false, "restore owned order"); return; }
        check(snapshot.records[0].cancel_pending && !ledger.confirm_review(snapshot.revision, error),
              "review cannot discard pending cancel");
        LoopbackExchange exchange;
        exchange.script = {{state_path, ok("{\"OrderState\":7}")}};
        CancelReport report;
        check(reconcile_cancel(snapshot.records[0], kDay, ledger, exchange, report, error) ==
              CancelResult::terminal_observed && report.state == OrderState::filled && exchange.requests == 1,
              "restart performs status lookup only and preserves fill instead of claiming cancellation");
        const auto after = ledger.snapshot();
        check(!after.unresolved && after.records[0].cancel_final_state == 7 &&
              ledger.confirm_review(after.revision, error), "explicit recovery records terminal result");
        check(cancel_for_acceptance(after.records[0], kDay, ledger, exchange, report, error) ==
              CancelResult::blocked && exchange.requests == 1, "completed cancel stays deduplicated");
    }
    {
        Ledger ledger;
        check(ledger.open(path, kDay, error) == OpenResult::reconciliation_required &&
              !ledger.snapshot().unresolved && ledger.snapshot().records.size() == 1 &&
              ledger.snapshot().records[0].cancel_final_state == 7,
              "terminal cancel observation survives another restart");
    }
    check(DeleteFileW(path.c_str()) != 0, "clean isolated cancel ledger");
}
} // namespace

int main() {
    WSADATA winsock{};
    if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0) return 1;
    wchar_t temp[MAX_PATH] = {};
    const DWORD size = GetTempPathW(MAX_PATH, temp);
    if (size == 0 || size >= MAX_PATH) { WSACleanup(); return 1; }
    const std::wstring root = std::wstring(temp) + L"imbalance_order_acceptance_" +
        std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(root.c_str(), nullptr)) { WSACleanup(); return 1; }
    const auto file = root + L"\\mock_ledger.txt";
    run_case(file, tracked_steps(3), Result::accepted, State::accepted, OrderState::accepted);
    run_case(file, tracked_steps(4), Result::accepted, State::accepted, OrderState::partial);
    run_case(file, tracked_steps(5), Result::accepted, State::accepted, OrderState::part_cancelled);
    run_case(file, tracked_steps(7), Result::accepted, State::accepted, OrderState::filled);
    run_case(file, tracked_steps(9), Result::rejected, State::rejected, OrderState::rejected);
    run_case(file, tracked_steps(2), Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {{submit_path, "", 200, 0, true}}, Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {{submit_path, ok("17"), 200, 1}}, Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {{submit_path, ok("17"), 500}}, Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {{submit_path, "{\"Success\":true,\"RequestID\":17}"}}, Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {{submit_path, ok("{\"RequestID\":17,\"RequestID\":18}")}}, Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {{submit_path, "{\"Responce\":{\"Success\":false,\"Content\":17}}"}}, Result::unknown, State::unknown, OrderState::unresolved);
    run_case(file, {}, Result::blocked, State::blocked, OrderState::unresolved, false);
    cancel_case(file);
    check(RemoveDirectoryW(root.c_str()) != 0, "clean isolated fixture directory");
    WSACleanup();
    std::printf("%s\n", failures ? "ORDER ACCEPTANCE TESTS FAILED" : "ORDER ACCEPTANCE TESTS PASSED");
    return failures ? 1 : 0;
}
