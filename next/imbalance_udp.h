#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#pragma comment(lib, "ws2_32.lib")

namespace imbalance_udp {

constexpr int kReceiveBuffer = 16 * 1024 * 1024;
inline bool configure_buffer(SOCKET handle, int& actual) {
    int size = sizeof(actual);
    return setsockopt(handle, SOL_SOCKET, SO_RCVBUF,
                      reinterpret_cast<const char*>(&kReceiveBuffer), sizeof(kReceiveBuffer)) == 0 &&
           getsockopt(handle, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&actual), &size) == 0 &&
           actual >= kReceiveBuffer;
}

class UdpInput {
public:
    ~UdpInput() {
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        if (started_) WSACleanup();
    }

    bool open(unsigned short port) {
        WSADATA version{};
        if (WSAStartup(MAKEWORD(2, 2), &version) != 0) return false;
        started_ = true;
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socket_ == INVALID_SOCKET) return false;
        const BOOL exclusive = TRUE;
        const DWORD timeout = 100;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        int address_size = sizeof(addr);
        if (setsockopt(socket_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
            setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&timeout), sizeof(timeout)) != 0 ||
            !configure_buffer(socket_, buffer_bytes_) ||
            bind(socket_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 ||
            getsockname(socket_, reinterpret_cast<sockaddr*>(&addr), &address_size) != 0) return false;
        port_ = ntohs(addr.sin_port);
        return port_ != 8080;
    }

    int receive(char (&buffer)[65536]) const {
        const int count = recv(socket_, buffer, sizeof(buffer), 0);
        if (count == SOCKET_ERROR && WSAGetLastError() == WSAETIMEDOUT) return 0;
        return count;
    }

    int buffer_bytes() const { return buffer_bytes_; }
    // Readability includes empty datagrams. FIONREAD can report zero in
    // front of a queued correction. This is not a loss or depth counter.
    int queued(long wait_ms = 0) const {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(socket_, &readable);
        timeval timeout{wait_ms / 1000, (wait_ms % 1000) * 1000};
        return select(0, &readable, nullptr, nullptr, &timeout);
    }
    unsigned short port() const { return port_; }

private:
    bool started_ = false;
    SOCKET socket_ = INVALID_SOCKET;
    int buffer_bytes_ = 0;
    unsigned short port_ = 0;
};

} // namespace imbalance_udp
