#define WIN32_LEAN_AND_MEAN
#include "live_order_protocol.h"
#include <iostream>
#include "live_session.h"
#include "trading_desk.h"
#include <thread>
#include <utility>

namespace {
using namespace live_order;

constexpr DWORD mock_pid = 777;
const Ticket ticket{"MOCKUSER", "BRK/A.NY", "buy", "1", "25.1250", "Mock Buy & Limit DAY"};
const char* exact_order = "/ExecuteOrder?symbol=BRK%2FA.NY&limitprice=25.1250&ordername=Mock%20Buy%20%26%20Limit%20DAY&shares=1";
int failures = 0;

void check(bool pass, const char* name) {
    if (!pass) { std::printf("FAIL: %s\n", name); ++failures; }
}

struct Socket {
    SOCKET handle;
    explicit Socket(SOCKET socket) : handle(socket) {}
    ~Socket() { if (handle != INVALID_SOCKET) closesocket(handle); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

std::string envelope(const std::string& value) {
    return "{\"Responce\":{\"Success\":true,\"Content\":" + value + ",\"Errors\":\"\"}}";
}

std::string response(const std::string& body, bool persist = true) {
    return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\nConnection: " + (persist ? "keep-alive" : "close") + "\r\n\r\n" + body;
}

std::string env(const char* mode = "Live", const char* user = "MOCKUSER", bool persist = true) {
    return response(envelope("{\"Environment\":\"" + std::string(mode) + "\",\"User\":\"" + user + "\"}"), persist);
}

const std::string axiom_identity = "<Response><Success>true</Success><Content>"
    " Environment=\"Live\" User=\"MOCKUSER\" DataDir=\"C:\\Example/\"\n</Content><Errors></Errors></Response>";

std::string xml_response(const std::string& body, const std::string& status = "200 OK") {
    return "HTTP/1.1 " + status + "\r\nContent-Type: text/xml\r\nContent-length: " + std::to_string(body.size()) +
        "\r\nConnection: Keep-Alive\r\n\r\n" + body;
}

struct Exchange {
    std::string target;
    std::string reply;
    std::string delayed_suffix{};
};

bool send_all(SOCKET socket, const std::string& bytes) {
    for (size_t offset = 0; offset < bytes.size();) {
        const int n = send(socket, bytes.data() + offset, static_cast<int>(bytes.size() - offset), 0);
        if (n <= 0) return false;
        offset += static_cast<size_t>(n);
    }
    return true;
}

SOCKET accept_bounded(SOCKET listener) {
    fd_set fd;
    FD_ZERO(&fd);
    FD_SET(listener, &fd);
    timeval timeout{4, 0};
    return select(0, &fd, nullptr, nullptr, &timeout) == 1 ? accept(listener, nullptr, nullptr) : INVALID_SOCKET;
}

bool serve(SOCKET listener, const std::vector<std::vector<Exchange>>& script, const std::wstring& receipt,
           std::vector<std::string>& received, bool preopen_operation) {
    Socket operation(INVALID_SOCKET);
    for (size_t i = 0; i < script.size(); ++i) {
        const bool identity = preopen_operation && i % 2 == 0;
        if (identity) {
            operation.handle = accept_bounded(listener);
            if (operation.handle == INVALID_SOCKET) return false;
        }
        const Socket peer(!preopen_operation || identity ? accept_bounded(listener) :
                          std::exchange(operation.handle, INVALID_SOCKET));
        if (peer.handle == INVALID_SOCKET) return false;
        const DWORD socket_timeout = 2500;
        if (setsockopt(peer.handle, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&socket_timeout), sizeof(socket_timeout)) != 0 ||
            setsockopt(peer.handle, SOL_SOCKET, SO_SNDTIMEO,
                       reinterpret_cast<const char*>(&socket_timeout), sizeof(socket_timeout)) != 0) return false;
        bool dropped = false;
        for (const auto& exchange : script[i]) {
            std::string request;
            while (request.find("\r\n\r\n") == std::string::npos) {
                char bytes[256];
                const int n = recv(peer.handle, bytes, sizeof(bytes), 0);
                if (n <= 0 || request.size() + static_cast<size_t>(n) > 4096) return false;
                request.append(bytes, static_cast<size_t>(n));
            }
            const auto first = request.substr(0, request.find("\r\n"));
            received.push_back(first);
            if (first != "GET " + exchange.target + " HTTP/1.1") return false;
            if (exchange.target == exact_order && GetFileAttributesW(receipt.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
            if (exchange.reply.empty()) { dropped = true; break; }
            if (!send_all(peer.handle, exchange.reply)) return false;
            if (!exchange.delayed_suffix.empty()) {
                Sleep(30); // Make the remainder available to a later recv.
                if (!send_all(peer.handle, exchange.delayed_suffix)) return false;
            }
        }
        // Detect any additional HTTP requests on the same socket after the script.
        char unexpected[32];
        if (!dropped && recv(peer.handle, unexpected, sizeof(unexpected), 0) != 0) return false;
    }
    return true;
}

DWORD mock_peer(Connection&) { return mock_pid; }

template<class Run>
bool run_fixture(const std::vector<std::vector<Exchange>>& script, const std::wstring& receipt,
                 int expected, size_t desired_orders, Run run, bool preopen_operation = false) {
    const Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.handle == INVALID_SOCKET) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const BOOL exclusive = TRUE;
    int length = sizeof(address);
    if (setsockopt(listener.handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
        bind(listener.handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        listen(listener.handle, 1) != 0 ||
        getsockname(listener.handle, reinterpret_cast<sockaddr*>(&address), &length) != 0) return false;
    const auto port = ntohs(address.sin_port);
    if (!port || port == 8080) return false;
    bool served = false;
    std::vector<std::string> observed;
    std::thread mock([&] { served = serve(listener.handle, script, receipt, observed, preopen_operation); });
    std::ostringstream log;
    const int result = run(port, log);
    mock.join();
    fd_set fd;
    FD_ZERO(&fd);
    FD_SET(listener.handle, &fd);
    timeval immediate{};
    if (select(0, &fd, nullptr, nullptr, &immediate) != 0) return false;
    const auto orders = std::count(observed.begin(), observed.end(), "GET " + std::string(exact_order) + " HTTP/1.1");
    if (!served || result != expected || static_cast<size_t>(orders) != desired_orders) {
        std::printf("Expected code=%d orders=%zu; got code=%d orders=%zu; %s", expected, desired_orders,
                    result, static_cast<size_t>(orders), log.str().c_str());
        return false;
    }
    return true;
}

unsigned short gateway_port = 0;
ULONGLONG gateway_start = 100;

local_ppro::Discovery mock_discover() { return {local_ppro::Status::found, {gateway_port, mock_pid}}; }
ULONGLONG mock_start(DWORD) { return gateway_start; }

void test_single_request_gateway(const std::wstring& folder) {
    using trading_desk::Result;
    const auto xml = xml_response(axiom_identity);
    const std::string trailer = "\r\nHTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n"
        "Content-Length: 35\r\nConnection: close\r\n\r\nError 404: Not Found\nFile not found";
    const std::vector<Exchange> identity{{kGetEnvironment, xml + trailer}};
    const auto configured = [](unsigned short port) {
        gateway_port = port;
        gateway_start = 100;
        return live_session::SessionBinding{{port, mock_pid}, ticket.user, gateway_start};
    };
    const live_session::VerifiedGateway::Checks checks{mock_discover, mock_peer, mock_start};
    const auto ledger_path = folder + L"\\desk_fixture.txt";
    const std::string day = "2026-12-08";
    // Deliberately keep a legacy literal-tag + 404 trailer compatibility case.
    const auto order_reply = xml_response("<RequestID>REQ17</RequestID>");
    const auto number_reply = xml_response("<OrderNumber>MOCK17</OrderNumber>");
    const auto state_reply = xml_response("<OrderState>3</OrderState>");
    check(run_fixture({identity, {{exact_order, order_reply + trailer.substr(0, 12), trailer.substr(12)}},
                       identity, {{trading_desk::order_number_path("REQ17"), number_reply + trailer}},
                       identity, {{trading_desk::state_path("MOCK17"), state_reply + trailer}}}, ledger_path, 0, 1,
          [&](unsigned short port, std::ostream&) {
              const auto binding = configured(port);
              live_session::VerifiedGateway gateway({}, checks);
              trading_desk::Ledger ledger;
              std::string error;
              if (ledger.open(ledger_path, day, error) != trading_desk::OpenResult::ready ||
                  !gateway.open(binding, error)) return 1;
              const auto verify = [&] { return gateway.prepare(); };
              const auto first = trading_desk::dispatch(ledger, ticket, day, gateway, verify, error);
              const auto second = trading_desk::dispatch(ledger, ticket, day, gateway, verify, error);
              return first == Result::accepted && second == Result::duplicate ? 0 : 1;
          }, true), "verified fresh sockets accept the fixed trailer, preserve the ledger and send once");
    check(DeleteFileW(ledger_path.c_str()) != 0, "clean the isolated desk fixture");

    const auto success = [](const std::string& value) {
        return xml_response("<Response><Success>true</Success><Content>" + value +
                            "</Content><Errors></Errors></Response>") + "\r\n";
    };
    const std::vector<Exchange> padded_identity{{kGetEnvironment, xml + "\r\n"}};
    const std::string request_id = "1234567";
    const std::string number = "MOCKUSER00000002M17E4C0100000";
    const auto number_path = trading_desk::order_number_path(request_id);
    const auto state_path = trading_desk::state_path(number);
    const auto not_ready = xml_response("<Response><Success>false</Success><Content></Content><Errors>"
        "<Error>Invalid value for parameter requestid: " + request_id +
        ", order number was not found</Error></Errors></Response>", "400 Bad Request");
    check(run_fixture({padded_identity, {{exact_order, success(request_id)}},
                       padded_identity, {{number_path, not_ready + "\r", "\n"}},
                       padded_identity, {{number_path, success(number)}},
                       padded_identity, {{state_path, success(R"(<OrderState state="1" description="Holding" fillCount="0" />)")}},
                       padded_identity, {{state_path, success(R"(<OrderState state="2" description="Pending" fillCount="0" />)")}},
                       padded_identity, {{state_path, success(R"(<OrderState state="3" description="Accepted" fillCount="0" />)")}}},
                      ledger_path, 0, 1,
          [&](unsigned short port, std::ostream&) {
              const auto binding = configured(port);
              live_session::VerifiedGateway gateway({}, checks);
              trading_desk::Ledger ledger;
              std::string error, order, request;
              int state = 0;
              if (ledger.open(ledger_path, day, error) != trading_desk::OpenResult::ready ||
                  !gateway.open(binding, error)) return 1;
              const auto verify = [&] { return gateway.prepare(); };
              const auto first = trading_desk::dispatch(ledger, ticket, day, gateway, verify, error, &order, &state, &request);
              const auto second = trading_desk::dispatch(ledger, ticket, day, gateway, verify, error);
              return first == Result::accepted && second == Result::duplicate && state == 3 &&
                     request == request_id && order == number ? 0 : 1;
          }, true), "Axiom XML and split HTTP 400 padding: repeat only verified read-only lookups, never the order");
    check(DeleteFileW(ledger_path.c_str()) != 0, "clean the isolated XML envelope fixture");

    const auto ownership = [&](const std::string& id, bool owned) {
        for (const auto& wire : {success(id), xml_response("<OrderNumber>"+id+"</OrderNumber>"),
                response(envelope("{\"RequestID\":\""+request_id+"\",\"OrderNumber\":\""+id+"\"}")),
                response(envelope("\""+id+"\""))}) {
            std::vector<std::vector<Exchange>> script{padded_identity, {{exact_order,success(request_id)}},
                                                      padded_identity, {{number_path,wire}}};
            if (owned) {
                script.push_back(padded_identity);
                script.push_back({{trading_desk::state_path(id),state_reply}});
            }
            check(run_fixture(script,ledger_path,0,1,[&](unsigned short port, std::ostream&) {
                live_session::VerifiedGateway gateway({},checks);
                trading_desk::Ledger ledger;
                std::string error, order;
                if (ledger.open(ledger_path,day,error)!=trading_desk::OpenResult::ready ||
                    !gateway.open(configured(port),error)) return 1;
                const auto result=trading_desk::dispatch(ledger,ticket,day,gateway,
                    [&] { return gateway.prepare(); },error,&order);
                const auto snap=ledger.snapshot();
                if (snap.records.size()!=1) return 2;
                const auto& row=snap.records.front();
                if (owned) return result==Result::accepted && !snap.unresolved && row.accepted_this_run &&
                    row.order_number==id && order==id ? 0 : 3;
                return result==Result::unknown && snap.unresolved && !row.accepted_this_run &&
                    row.order_number.empty() && order.empty() && row.conflict_state &&
                    !ledger.begin_limit_cancel(ticket.symbol,id,day,error) ? 0 : 4;
            },true),"same ownership check before tracking or cancellation in all four reply formats");
            {
                trading_desk::Ledger reopened;
                std::string error;
                check(reopened.open(ledger_path,day,error)==trading_desk::OpenResult::reconciliation_required &&
                      reopened.begin_live_day(day,error) &&
                      reopened.reserve(trading_ledger::Session::opening,ticket.symbol,10,day,error)==
                          trading_ledger::ReserveResult::duplicate,"same-day claim retained on restart");
            }
            check(DeleteFileW(ledger_path.c_str())!=0,"clean isolated ownership fixture");
        }
    };
    ownership(number,true);
    ownership("OTHER___00000002M17E4C0100000",false);
    ownership("MOCKUSER00000002M17E_C0100000",false);
    ownership("00123456",true);
    ownership("00000000000000000000000000001",true);

    for (const auto& wrong_identity : {env("Live", "OTHERUSER", false), env("TMS", "MOCKUSER", false)}) {
        check(run_fixture({{{kGetEnvironment, wrong_identity}}, {}}, ledger_path, 0, 0,
          [&](unsigned short port, std::ostream&) {
              const auto binding = configured(port);
              live_session::VerifiedGateway gateway({}, checks);
              std::string error;
              return !gateway.open(binding, error) ? 0 : 1;
          }, true), "TMS or a different user cannot use the already-open operation socket");
    }
    check(run_fixture({identity, {}}, ledger_path, 0, 0, [&](unsigned short port, std::ostream&) {
              const auto binding = configured(port);
              live_session::VerifiedGateway gateway({}, checks);
              std::string error;
              if (!gateway.open(binding, error)) return 1;
              ++gateway_start;
              return !gateway(exact_order).framed ? 0 : 2;
          }, true), "a changed process start time blocks send even with the same PID");
    check(run_fixture({identity, {{exact_order, order_reply + trailer + "unexpected"}}}, ledger_path, 0, 1,
          [&](unsigned short port, std::ostream&) {
              const auto binding = configured(port);
              live_session::VerifiedGateway gateway({}, checks);
              trading_desk::Ledger ledger;
              std::string error;
              if (ledger.open(ledger_path, day, error) != trading_desk::OpenResult::ready ||
                  !gateway.open(binding, error)) return 1;
              const auto verify = [&] { return gateway.prepare(); };
              const auto result = trading_desk::dispatch(ledger, ticket, day, gateway, verify, error);
              return result == Result::unknown && ledger.snapshot().unresolved ? 0 : 2;
          }, true), "unrecognized surplus is uncertain and never triggers a lookup or resend");
    check(DeleteFileW(ledger_path.c_str()) != 0, "clean the isolated uncertain desk fixture");
}

void check_pair_and_forms() {
    const auto server = htons(18080), a = htons(51001), b = htons(51002);
    MIB_TCPROW_OWNER_PID one{};
    one.dwState = MIB_TCP_STATE_ESTAB;
    one.dwLocalAddr = one.dwRemoteAddr = htonl(INADDR_LOOPBACK);
    one.dwLocalPort = server;
    one.dwRemotePort = a;
    one.dwOwningPid = mock_pid;
    auto two = one;
    two.dwRemotePort = b;
    check(unique_loopback_owner({two,one},server,a,b)==mock_pid &&
          unique_loopback_owner({one},server,a)==mock_pid, "reverse pairs, any order and single recheck");
    check(!unique_loopback_owner({one},server,a,b) && !unique_loopback_owner({one,one,two},server,a,b) &&
          !unique_loopback_owner({one,two},server,a,a) && !unique_loopback_owner({one,two},server,a,server),
          "both distinct clients and unique established rows required");
    auto wrong = two;
    wrong.dwOwningPid++;
    check(!unique_loopback_owner({one,wrong},server,a,b), "probe PID mismatch");
    wrong.dwOwningPid = 0;
    check(!unique_loopback_owner({wrong,one},server,a,b), "unknown owner");
    wrong = two;
    wrong.dwRemoteAddr = htonl(INADDR_ANY);
    check(!unique_loopback_owner({one,wrong},server,a,b), "non-loopback probe");
    wrong = two;
    wrong.dwState = MIB_TCP_STATE_CLOSE_WAIT;
    check(!unique_loopback_owner({one,wrong},server,a,b), "probe already closed");

    EntryForms forms;
    forms.add(ticket.order_name,1);
    check(forms.path(ticket)==exact_order, "pre-encoded form: exact wire bytes");
    auto changed = ticket;
    changed.shares = "12";
    check(forms.path(changed)==execute_path(changed) && forms.path(changed)!=exact_order,
          "different shares never reuse the old quantity");
    changed = ticket;
    changed.order_name = "Mock Sell->Short & Limit IOC";
    changed.price = "26.2500";
    changed.symbol = "OTHER.NQ";
    check(forms.path(changed)==execute_path(changed) && forms.path(changed)!=exact_order,
          "unmatched route and new quote use current ticket");
}

void check_discovery() {
    using local_ppro::Status;
    auto row = [](DWORD address, unsigned short port, DWORD owner, DWORD state = MIB_TCP_STATE_LISTEN) {
        MIB_TCPROW_OWNER_PID value{};
        value.dwState = state;
        value.dwLocalAddr = address;
        value.dwLocalPort = htons(port);
        value.dwOwningPid = owner;
        return value;
    };
    const auto select = [](const std::vector<MIB_TCPROW_OWNER_PID>& rows) {
        return local_ppro::select_listener(rows, [](DWORD pid) { return pid == mock_pid || pid == mock_pid + 1; });
    };
    const auto loopback = htonl(INADDR_LOOPBACK);
    const auto unrelated = row(loopback, 8080, 19);
    const auto verified = row(INADDR_ANY, 18117, mock_pid);
    auto result = select({unrelated, verified, row(loopback, 18117, mock_pid)});
    check(result.status == Status::found && result.endpoint == local_ppro::Endpoint{18117, mock_pid},
          "discover vendor loopback on a custom port; deduplicate identical endpoint and ignore other 8080 owner");
    check(select({unrelated, row(loopback, 18500, mock_pid, MIB_TCP_STATE_ESTAB),
                  row(htonl(0xC0A80102), 18117, mock_pid)}).status == Status::unavailable,
          "ignore established connections, unrelated and LAN-only listeners");
    check(select({verified, row(loopback, 18118, mock_pid)}).status == Status::ambiguous &&
          select({verified, row(loopback, 18117, mock_pid + 1)}).status == Status::ambiguous,
          "do not guess among different ports or processes");
}
} // namespace

int main() {
    std::string error;
    check(valid_ticket(ticket, error) && execute_path(ticket) == exact_order, "exact price, shares and URL-encoded template");
    Ticket wrong = ticket;
    wrong.side = "sell";
    check(!valid_ticket(wrong, error), "route side required to match ticket");
    wrong = ticket;
    wrong.price = "0";
    check(!valid_ticket(wrong, error), "zero limit refused");
    wrong = ticket;
    wrong.order_name = "Mock Buy Market DAY";
    check(!valid_ticket(wrong, error), "market template refused");
    Identity id;
    check(environment({200, true, "<Environment=\"Live\" User=\"MOCKUSER\" DataDir=\"C:\\Example\"/>"}, id) &&
          id.environment == "Live" && id.user == "MOCKUSER", "documented XML-like environment reply");
    check(!environment({200, true, "<Environment=\"Live\" User=\"FIRST\" User=\"MOCKUSER\"/>"}, id),
          "duplicate environment fields refused");
    check(environment({200, true, axiom_identity}, id) && id.environment == "Live" && id.user == "MOCKUSER",
          "Axiom XML success envelope with quoted identity fields");
    auto failed_identity = axiom_identity;
    failed_identity.replace(failed_identity.find("true"), 4, "false");
    check(!environment({200, true, failed_identity}, id) &&
          !environment({200, true, axiom_identity.substr(0, axiom_identity.size() - 1)}, id) &&
          !environment({200, true, axiom_identity + axiom_identity}, id),
          "negative, incomplete, and repeated XML environments refused");
    check(identifier({200, true, "<RequestId>17</RequestId>"}, "RequestID") == "17" &&
          identifier({200, true, "<Unrelated><RequestId>17</RequestId></Unrelated>"}, "RequestID").empty(),
          "only complete known identifier response accepted");

    WSADATA sockets{};
    if (WSAStartup(MAKEWORD(2, 2), &sockets) != 0) return 1;
    check_discovery();
    check_pair_and_forms();
    wchar_t temp[MAX_PATH] = {};
    const auto len = GetTempPathW(MAX_PATH, temp);
    if (len == 0 || len >= MAX_PATH) { WSACleanup(); return 1; }
    const auto folder = std::wstring(temp) + L"imbalance_real_order_test_" + std::to_wstring(GetCurrentProcessId()) +
                        L"_" + std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(folder.c_str(), nullptr)) { WSACleanup(); return 1; }
    const auto receipt = folder + L"\\mock_receipt.txt";
    test_single_request_gateway(folder);
    for (const auto* mode : {"TMS", "Live"}) {
        check(run_fixture({{{kGetEnvironment, env(mode, "AUTOUSER", false)}}}, receipt, 0, 0,
              [mode](unsigned short port, std::ostream& log) {
                  Connection connection;
                  Identity found;
                  std::string error;
                  if (!local_ppro::identify(connection, {port, mock_pid}, found, false, error, mock_peer)) {
                      log << error;
                      return 1;
                  }
                  return found.environment == mode && found.user == "AUTOUSER" ? 0 : 2;
              }), "read active environment and user automatically without sending an order");
    }
    const std::string probe = "/MockReadOnly";
    const auto xml = xml_response(axiom_identity);
    const auto next = response(envelope("\"OK\""), false);
    for (const std::vector<Exchange>& conversation : std::vector<std::vector<Exchange>>{
            {{kGetEnvironment, xml}, {probe, next}},
            {{kGetEnvironment, xml + "\r\n"}, {probe, next}},
            {{kGetEnvironment, xml + "\r", "\n"}, {probe, next}},
            {{kGetEnvironment, xml}, {probe, "\r\n" + next}},
            {{kGetEnvironment, xml}, {probe, "\r", "\n" + next}}}) {
        check(run_fixture({conversation}, receipt, 0, 0, [&](unsigned short port, std::ostream& log) {
                  Connection connection;
                  Identity found;
                  std::string error;
                  if (!local_ppro::identify(connection, {port, mock_pid}, found, true, error, mock_peer)) {
                      log << error;
                      return 1;
                  }
                  const auto reply = connection.get(probe);
                  return found.environment == "Live" && found.user == "MOCKUSER" && reply.framed ? 0 : 2;
              }), "Axiom identity keeps the verified socket aligned with an optional or split CRLF");
    }
    for (const std::string extra : {"\rX", "\r\n\r\n"}) {
        check(run_fixture({{{kGetEnvironment, xml_response(axiom_identity)}, {probe, extra + response(envelope("\"OK\""))}}},
              receipt, 0, 0, [&](unsigned short port, std::ostream&) {
                  Connection connection;
                  Identity found;
                  std::string error;
                  if (!local_ppro::identify(connection, {port, mock_pid}, found, true, error, mock_peer)) return 1;
                  return !connection.get(probe).framed ? 0 : 2;
              }), "late malformed or repeated padding cannot frame the next response");
    }
    check(run_fixture({{{kGetEnvironment, xml_response(axiom_identity)}, {probe, xml_response(axiom_identity) + "\r\n"}}},
          receipt, 0, 0, [&](unsigned short port, std::ostream&) {
              Connection connection;
              Identity found;
              std::string error;
              if (!local_ppro::identify(connection, {port, mock_pid}, found, true, error, mock_peer)) return 1;
              return !connection.get(probe).framed ? 0 : 2;
          }), "other endpoints do not get the GetEnvironment-specific padding exception");
    check(run_fixture({{}}, receipt, 0, 0, [](unsigned short port, std::ostream&) {
              Connection connection;
              Identity found;
              std::string error;
              return !local_ppro::identify(connection, {port, mock_pid + 1}, found, false, error, mock_peer) &&
                  error == "Local PProAPI process changed before identification" ? 0 : 1;
          }), "replacement listener receives no GetEnvironment request");
    check(run_fixture({{}}, receipt, 0, 0, [](unsigned short port, std::ostream&) {
              Connection connection;
              Identity found;
              std::string error;
              return !local_ppro::identify(connection, {port, mock_pid}, found, false, error, production_peer) ? 0 : 1;
          }), "production process check refuses the test executable before sending any HTTP data");
    check(RemoveDirectoryW(folder.c_str()) != 0, "clean isolated test state");
    WSACleanup();
    std::printf("%s\n", failures ? "LIVE ORDER FIXTURE TESTS FAILED" : "LIVE ORDER FIXTURE TESTS PASSED (NO REAL GATEWAY)");
    return failures ? 1 : 0;
}
