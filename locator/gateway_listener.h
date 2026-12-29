#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <cstddef>
#include <cstring>
#include <cwchar>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

namespace gateway_listener {

constexpr unsigned short ppro_port = 8080;
enum class State { absent, listening, other_owner, unknown };

inline bool matches_loopback(const MIB_TCPROW_OWNER_PID& row, unsigned short port) {
    return row.dwState == MIB_TCP_STATE_LISTEN &&
           ntohs(static_cast<unsigned short>(row.dwLocalPort)) == port &&
           (row.dwLocalAddr == INADDR_ANY || row.dwLocalAddr == htonl(INADDR_LOOPBACK));
}

inline State ppro_listener_owner(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return State::unknown;
    wchar_t path[MAX_PATH];
    DWORD length = MAX_PATH;
    const BOOL valid = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    if (!valid) return State::unknown;
    const wchar_t* name = std::wcsrchr(path, L'\\');
    return name && _wcsicmp(name + 1, L"PProApi.exe") == 0
        ? State::listening : State::other_owner;
}

// Read kernel listener metadata only. This does not contact the gateway.
inline State check_loopback(unsigned short port, bool require_ppro_owner) {
    constexpr size_t rows_offset = offsetof(MIB_TCPTABLE_OWNER_PID, table);
    constexpr DWORD size_limit = 16 * 1024 * 1024;
    DWORD size = 0;
    std::vector<BYTE> bytes;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const DWORD code = GetExtendedTcpTable(bytes.empty() ? nullptr : bytes.data(),
            &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (code == ERROR_INSUFFICIENT_BUFFER && size >= rows_offset && size <= size_limit) {
            bytes.resize(size);
            continue;
        }
        if (code != NO_ERROR || size < rows_offset || size > bytes.size()) return State::unknown;
        DWORD count;
        std::memcpy(&count, bytes.data(), sizeof(count));
        if (count > (size - rows_offset) / sizeof(MIB_TCPROW_OWNER_PID)) return State::unknown;

        State state = State::absent;
        for (DWORD i = 0; i < count; ++i) {
            MIB_TCPROW_OWNER_PID row;
            std::memcpy(&row, bytes.data() + rows_offset + i * sizeof(row), sizeof(row));
            if (!matches_loopback(row, port)) continue;
            if (!require_ppro_owner) return State::listening;
            if (state != State::absent) return State::unknown;
            state = ppro_listener_owner(row.dwOwningPid);
        }
        return state;
    }
    return State::unknown;
}

}  // namespace gateway_listener
