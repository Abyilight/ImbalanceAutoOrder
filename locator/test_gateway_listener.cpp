#include "gateway_listener.h"
#include <cstdio>

using gateway_listener::State;

static bool check(bool ok, const char* message) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", message);
    return ok;
}

int main() {
    constexpr unsigned short sample_port = 18080;
    MIB_TCPROW_OWNER_PID row{};
    row.dwLocalPort = htons(sample_port);
    row.dwState = MIB_TCP_STATE_LISTEN;
    row.dwLocalAddr = htonl(INADDR_LOOPBACK + 1);
    bool ok = check(!gateway_listener::matches_loopback(row, sample_port),
                    "binding to another address does not cover 127.0.0.1");
    row.dwLocalAddr = INADDR_ANY;
    ok &= check(gateway_listener::matches_loopback(row, sample_port),
                "wildcard binding covers 127.0.0.1");
    ok &= check(!gateway_listener::matches_loopback(row, sample_port + 1),
                "listener on a different port is ignored");
    row.dwState = MIB_TCP_STATE_ESTAB;
    ok &= check(!gateway_listener::matches_loopback(row, sample_port),
                "established socket is not a listener");

    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 1;
    const SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server == INVALID_SOCKET) {
        WSACleanup();
        return 1;
    }
    const BOOL exclusive = TRUE;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    const bool bound = setsockopt(server, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                         reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) == 0 &&
        bind(server, reinterpret_cast<sockaddr*>(&address), size) == 0 &&
        getsockname(server, reinterpret_cast<sockaddr*>(&address), &size) == 0;
    const auto port = ntohs(address.sin_port);
    if (bound && port != 0 && port != gateway_listener::ppro_port) {
        ok &= check(gateway_listener::check_loopback(port, false) == State::absent,
                    "bound but not yet listening");
        if (check(listen(server, 1) == 0, "start isolated loopback listener")) {
            ok &= check(gateway_listener::check_loopback(port, false) == State::listening,
                        "local listener detected on its assigned test port");
            ok &= check(gateway_listener::check_loopback(port, true) == State::other_owner,
                        "non-PProAPI listener cannot pass the PProAPI check");
        } else {
            ok = false;
        }
    } else {
        ok &= check(false, "use an isolated OS-assigned port other than 8080");
    }
    closesocket(server);
    WSACleanup();
    return ok ? 0 : 1;
}
