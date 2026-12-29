// Adapted from Claude's 16 Dec 2026 Axiom mock. No live credentials or orders.
// Fresh single-use HTTP sockets, 400 until a number exists, CRLF on every body.
#include "day_guard.h"
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <thread>

namespace {
using trading_desk::Result;
const std::string day = "2026-12-16", symbol = "UNIT.NQ";
const std::string number = "TRADER__00000027M17E4C0100000", request_id = "7000001";
const std::string entry = "/ExecuteOrder?symbol=UNIT.NQ&ordername=TEST%20Buy%20MOCK%20Limit%20DAY&shares=10&limitprice=20.00";

std::string http(const std::string& status, const std::string& body) {
    return "HTTP/1.1 " + status + "\r\nCache-Control: no-cache, must-revalidate\r\nConnection: Keep-Alive\r\n"
        "Content-Type: text/xml\r\nContent-length: " + std::to_string(body.size()) +
        "\r\nExpires: -1\r\n\r\n" + body + "\r\n";
}
std::string ok(const std::string& c) {
    return http("200 OK","<Response><Success>true</Success><Content>" + c + "</Content><Errors></Errors></Response>");
}
std::string bad(const std::string& e) {
    return http("400 Bad Request","<Response><Success>false</Success><Content></Content><Errors><Error>" +
        e + "</Error></Errors></Response>");
}
std::string state(int n, const char* name, int fills) {
    return ok("<OrderState state=\"" + std::to_string(n) + "\" description=\"" + name +
        "\" fillCount=\"" + std::to_string(fills) + "\" />");
}
struct Setup {
    unsigned number_ms = 0, accepted_ms = 0;
    int final_state = 3;
    const char* final_name = "Accepted";
    int fills = 0;
    std::string other_error{};
    bool stall_state = false;
};
struct Server {
    const Setup setup;
    SOCKET listener = INVALID_SOCKET;
    unsigned short port = 0;
    std::atomic_bool stop{false};
    std::thread worker;
    ULONGLONG sent = 0;
    std::atomic<int> sends{0}, numbers{0}, states{0}, unexpected{0};

    explicit Server(const Setup& s) : setup(s) {}
    std::string answer(const std::string& path) {
        const auto age = GetTickCount64() - sent;
        if (path == entry) {
            ++sends;
            sent = GetTickCount64();
            return ok(request_id);
        }
        if (path == trading_desk::order_number_path(request_id)) {
            ++numbers;
            if (!setup.other_error.empty()) return bad(setup.other_error);
            return age < setup.number_ms
                ? bad("Invalid value for parameter requestid: " + request_id + ", order number was not found")
                : ok(number);
        }
        if (path == trading_desk::state_path(number)) {
            ++states;
            // Stalled read must not get a fresh 5 s budget after polling for the number.
            if (setup.stall_state) while (!stop && GetTickCount64() - sent < 4500) Sleep(10);
            return age < setup.accepted_ms ? state(2,"Pending",0) :
                state(setup.final_state,setup.final_name,setup.fills);
        }
        if (path == "/GetOpenPositions?user=TRADER")
            return ok("<Trader id=\"TRADER\"><Region id=\"1\"></Region><Region id=\"2\"></Region></Trader>");
        ++unexpected;
        return bad("Unexpected request");
    }
    void serve(SOCKET client) {
        const DWORD timeout = 1500;
        if (setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout),sizeof(timeout))) return;
        std::string in;
        char b[2048];
        while (in.find("\r\n\r\n") == std::string::npos && in.size() < 8192) {
            const int n = recv(client,b,sizeof(b),0);
            if (n <= 0) return;
            in.append(b,n);
        }
        const auto end = in.find(' ',4);
        if (in.compare(0,4,"GET ") || end == in.npos) { ++unexpected; return; }
        const auto reply = answer(in.substr(4,end-4));
        for (size_t at=0; !stop && at < reply.size();) {
            const int n = send(client,reply.data()+at,static_cast<int>(reply.size()-at),0);
            if (n <= 0) return;
            at += n;
        }
    }
    bool start() {
        listener = socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof(a);
        const BOOL exclusive = TRUE;
        if (listener == INVALID_SOCKET ||
            setsockopt(listener,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)) ||
            bind(listener,reinterpret_cast<sockaddr*>(&a),n) || getsockname(listener,reinterpret_cast<sockaddr*>(&a),&n))
            return false;
        port = ntohs(a.sin_port);
        if (!port || port == 8080 || listen(listener,16)) return false;
        worker = std::thread([this] {
            while (!stop) {
                fd_set f;
                FD_ZERO(&f);
                FD_SET(listener,&f);
                timeval w{0,50000};
                if (select(0,&f,nullptr,nullptr,&w) <= 0) continue;
                SOCKET c = accept(listener,nullptr,nullptr);
                if (c == INVALID_SOCKET) continue;
                serve(c);
                shutdown(c,SD_SEND);
                closesocket(c);
            }
        });
        return true;
    }
    ~Server() {
        stop = true;
        if (worker.joinable()) worker.join();
        if (listener != INVALID_SOCKET) closesocket(listener);
    }
};
const char* name(Result r) {
    switch (r) {
    case Result::accepted: return "accepted";
    case Result::rejected: return "rejected";
    case Result::unknown: return "unknown";
    default: return "unexpected";
    }
}

bool flow(const std::filesystem::path& path, const char* label, const Setup& cfg, Result expected) {
    Server server(cfg);
    trading_ledger::Ledger ledger;
    std::string error, wire;
    if (!server.start() || ledger.open(path.wstring(),day,error) != trading_ledger::OpenResult::ready) return false;
    const auto exchange = [&](const std::string& target) {
        live_order::Connection c([&](const std::string& requested, const auto& trace, std::string_view) {
            if (requested.find("/GetOrderNumber?") == 0 && wire.empty())
                wire = std::to_string(trace.status) + " " + trace.result;
        });
        if (!c.open(server.port)) return order_acceptance::Reply{};
        return c.get_ppro_single(target);
    };
    int seen = 0;
    std::string order,req;
    const auto begin = GetTickCount64();
    const auto r = trading_desk::dispatch_path(ledger,trading_ledger::Session::opening,symbol,entry,
        day,exchange,[]{return true;},error,&order,&seen,&req);
    const auto took = GetTickCount64()-begin;
    const auto snap = ledger.snapshot();
    const bool locked = expected == Result::unknown;
    bool good = r == expected && server.sends == 1 && !server.unexpected && snap.available &&
        snap.unresolved == locked && snap.records.size() == 1 && snap.records[0].request_id == request_id;
    if (!cfg.other_error.empty()) good = good && server.numbers == 1 && !server.states;
    if (cfg.number_ms > trading_desk::kLookupMs) good = good && server.numbers > 1 && !server.states;
    if (cfg.stall_state || cfg.number_ms > trading_desk::kLookupMs || cfg.accepted_ms > trading_desk::kLookupMs)
        good = good && took >= 2900 && took < 3800;
    if (cfg.stall_state) good = good && server.states == 1 && server.numbers > 1;
    if (cfg.accepted_ms > trading_desk::kLookupMs) good = good && server.states > 1;
    if (!locked) good = good && seen == cfg.final_state && snap.records[0].order_number == number;
    if (expected == Result::accepted) good = good && order == number && req == request_id;
    if (cfg.final_state == 10) good = good && server.states == 1 && snap.records[0].conflict_state;
    std::printf("%s %-34s -> %s state=%d locked=%s sends=%d queries=%d+%d elapsed=%llu ms first=%s\n",
        good?"OK":"BAD",label,name(r),seen,snap.unresolved?"yes":"no",server.sends.load(),
        server.numbers.load(),server.states.load(),took,wire.c_str());
    return good;
}
} // namespace

int main() {
    WSADATA w;
    if (WSAStartup(MAKEWORD(2,2),&w)) return 1;
    const auto dir = std::filesystem::temp_directory_path() /
        ("reply_wire_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount64()));
    if (!std::filesystem::create_directory(dir)) return 1;
    int count = 0, failures = 0;
    const auto test = [&](const char* label,const Setup& s,Result r) {
        if (!flow(dir/std::to_string(++count),label,s,r)) ++failures;
    };
    test("number 80 ms, accepted 200 ms",{80,200},Result::accepted);
    test("filled",{80,200,7,"Filled",1},Result::accepted);
    test("immediate",{},Result::accepted);
    test("rejected",{80,200,9,"Rejected"},Result::rejected);
    test("number never known",{999999},Result::unknown);
    test("other error",{0,0,3,"Accepted",0,"Missing parameter requestid"},Result::unknown);
    test("wrong request id",{0,0,3,"Accepted",0,
        "Invalid value for parameter requestid: 7000002, order number was not found"},Result::unknown);
    test("junked",{0,0,10,"Junked"},Result::unknown);
    test("pending forever",{0,999999},Result::unknown);
    test("combined timeout: stalled state",{1200,0,3,"Accepted",0,"",true},Result::unknown);
    {
        Server server({});
        live_order::Connection c;
        if (!server.start() || !c.open(server.port)) return 1;
        const auto report = c.get_ppro_single("/GetOpenPositions?user=TRADER");
        const auto position = auction_exit::position(report,"TRADER","");
        const bool flat = position && !position->shares && !server.unexpected;
        std::printf("Flat account over the wire: %s\n",flat ? "OK" : "REFUSED");
        if (!flat) ++failures;
    }
    WSACleanup();
    std::printf("REPLY WIRE %s (%d flows + flat account)\n",failures ? "FAILED" : "PASSED", count);
    return failures ? 1 : 0;
}
