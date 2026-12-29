#pragma once

#include "live_order_protocol.h"

namespace local_ppro {

struct Endpoint {
    unsigned short port = 0;
    DWORD pid = 0;

    bool operator==(const Endpoint& other) const { return port == other.port && pid == other.pid; }
};

enum class Status { found, unavailable, ambiguous, inspection_failed };

struct Discovery {
    Status status = Status::unavailable;
    Endpoint endpoint;
};

template<class CheckOwner>
Discovery select_listener(const std::vector<MIB_TCPROW_OWNER_PID>& rows, CheckOwner check_owner) {
    std::map<DWORD, bool> owners;
    Discovery result;
    for (const auto& row : rows) {
        if (row.dwState != MIB_TCP_STATE_LISTEN || !row.dwOwningPid ||
            (row.dwLocalAddr != INADDR_ANY && row.dwLocalAddr != htonl(INADDR_LOOPBACK))) continue;
        const Endpoint match{ntohs(static_cast<unsigned short>(row.dwLocalPort)), row.dwOwningPid};
        if (!match.port) continue;
        auto [owner, first_visit] = owners.try_emplace(match.pid, false);
        if (first_visit) owner->second = check_owner(match.pid);
        if (!owner->second) continue;
        if (result.status == Status::found && !(match == result.endpoint)) return {Status::ambiguous, {}};
        result = {Status::found, match};
    }
    return result;
}

// Inspect Windows only; no socket is opened during listener discovery.
inline Discovery discover() {
    DWORD session = 0;
    static thread_local std::vector<MIB_TCPROW_OWNER_PID> rows; // Capacity only, never authorization.
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
        !live_order::read_ipv4_tcp_rows(TCP_TABLE_OWNER_PID_LISTENER, rows))
        return {Status::inspection_failed, {}};
    return select_listener(rows, [session](DWORD pid) {
        DWORD candidate_session = 0;
        return ProcessIdToSessionId(pid, &candidate_session) && candidate_session == session &&
            live_order::is_ppro_api_process(pid);
    });
}

inline std::string describe(const Discovery& result) {
    switch (result.status) {
    case Status::found: return "Local PProAPI detected on port " + std::to_string(result.endpoint.port);
    case Status::unavailable: return "No local PProAPI listener found";
    case Status::ambiguous: return "Multiple local PProAPI listeners; none selected";
    case Status::inspection_failed: return "Cannot inspect local PProAPI listeners";
    }
    return "Local PProAPI not verified";
}

inline bool identify(live_order::Connection& connection, const Endpoint& endpoint, live_order::Identity& identity,
                     bool keep_open, std::string& error,
                     DWORD (*peer)(live_order::Connection&) = live_order::production_peer) {
    if (!endpoint.port || !endpoint.pid) {
        error = "Local PProAPI endpoint not verified";
        return false;
    }
    DWORD pid = 0;
    return live_order::identify(connection, endpoint.port, pid, identity, keep_open, error, peer, endpoint.pid);
}

} // namespace local_ppro
