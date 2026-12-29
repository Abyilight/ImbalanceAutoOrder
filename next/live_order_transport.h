#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <cstring>
#include <cwchar>
#include <functional>
#include <string_view>
#include "execution_timing.h"
#include "order_acceptance.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")

namespace live_order {

#ifdef IMBALANCE_LEDGER_REVIEW_ONLY
bool review_query_allowed(const std::string& target);
#endif

inline std::string ascii_lower(std::string text) {
    for (char& ch : text) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
    return text;
}

inline bool read_ipv4_tcp_rows(TCP_TABLE_CLASS type, std::vector<MIB_TCPROW_OWNER_PID>& rows) {
    execution_timing::Meter table_timer(&execution_timing::Sample::table_us);
    if (execution_timing::active) ++execution_timing::active->table_count;
    rows.clear();
    constexpr size_t offset = offsetof(MIB_TCPTABLE_OWNER_PID, table);
    // Reuse capacity only. Every lookup still takes a fresh OS snapshot.
    static thread_local std::vector<unsigned char> bytes(64*1024);
    DWORD size=static_cast<DWORD>(bytes.size());
    for (int attempt = 0; attempt < 4; ++attempt) {
        const DWORD rc = GetExtendedTcpTable(bytes.empty() ? nullptr : bytes.data(), &size, FALSE,
                                              AF_INET, type, 0);
        if (rc == ERROR_INSUFFICIENT_BUFFER && size >= offset && size <= 16 * 1024 * 1024) {
            const DWORD extra=(std::min)(DWORD(16384),DWORD(16*1024*1024)-size);
            bytes.resize(size+extra);
            size=static_cast<DWORD>(bytes.size());
            continue;
        }
        if (rc != NO_ERROR || size < offset || size > bytes.size()) return false;
        DWORD count = 0;
        std::memcpy(&count, bytes.data(), sizeof(count));
        if (count > (size - offset) / sizeof(MIB_TCPROW_OWNER_PID)) return false;
        rows.resize(count);
        if (count) std::memcpy(rows.data(), bytes.data() + offset, count * sizeof(MIB_TCPROW_OWNER_PID));
        return true;
    }
    return false;
}

inline bool is_ppro_api_process(DWORD owner) {
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, owner);
    if (!process) return false;
    wchar_t path[32768];
    DWORD length = static_cast<DWORD>(std::size(path));
    const bool valid = QueryFullProcessImageNameW(process, 0, path, &length) != 0;
    CloseHandle(process);
    const auto* name = valid ? std::wcsrchr(path, L'\\') : nullptr;
    return name && _wcsicmp(name + 1, L"PProApi.exe") == 0;
}

// Only bounded, read-only account reports get the larger allowance.
constexpr size_t kReceiptBytes = 64 * 1024;
constexpr size_t kReportBytes = 4 * 1024 * 1024;
inline size_t response_limit(std::string_view target) {
    const auto path = target.substr(0, target.find('?'));
    return path == "/GetTransactions" || path == "/GetBlotter" || path == "/GetOpenOrders" || path == "/GetOpenPositions"
        ? kReportBytes : kReceiptBytes;
}

struct WireTrace {
    unsigned short port = 0;
    size_t request_bytes = 0;
    size_t sent_bytes = 0;
    size_t received_bytes = 0;
    unsigned status = 0;
    long long content_length = -1;
    size_t body_limit = kReceiptBytes;
    int socket_error = 0;
    const char* result = "";
    ULONGLONG send_ms = 0;
    ULONGLONG elapsed_ms = 0;
    bool framed = false;
    long long start_us=0, first_send_us=0, first_read_us=0, end_us=0;
};

// The byte view is valid only during the callback. It never participates in
// parsing or authorizing the reply.
using WireObserver = std::function<void(const std::string&, const WireTrace&, std::string_view)>;

// Post-receipt lookups run synchronously. Share one deadline across both
// the operation and the fresh identity probe sockets on this thread only.
class LookupBudget {
    inline static thread_local ULONGLONG deadline_ = 0;
    const ULONGLONG prior_ = deadline_;
    mutable HANDLE timer_ = nullptr;
    mutable bool timer_checked_ = false;
public:
    static ULONGLONG cap(ULONGLONG end) {
        return deadline_ ? (std::min)(deadline_, end) : end;
    }
    explicit LookupBudget(ULONGLONG ms) { deadline_ = cap(GetTickCount64() + ms); }
    LookupBudget(const LookupBudget&) = delete;
    LookupBudget& operator=(const LookupBudget&) = delete;
    ~LookupBudget() {
        if (timer_) CloseHandle(timer_);
        deadline_ = prior_;
    }
    static bool expired() { return deadline_ && GetTickCount64() >= deadline_; }
    bool pause(DWORD ms, bool entry=false) const {
        if (GetTickCount64() + ms >= deadline_) return false;
        if (!entry) { Sleep(ms); return !expired(); }
        execution_timing::Meter elapsed(&execution_timing::Sample::lookup_pause_us);
        if (execution_timing::active) ++execution_timing::active->lookup_pauses;
        // Lazily allocate one private timer for a pending entry. No global
        // clock-resolution change, polling spin or reduction of the 20 ms gap.
        if (!timer_checked_) {
            timer_checked_=true;
            timer_=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE);
        }
        const auto until=execution_timing::now()+1000LL*ms;
        LARGE_INTEGER due{};
        due.QuadPart=-10000LL*ms;
        if (timer_ && SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE))
            WaitForSingleObject(timer_,ms+1);
        // Unsupported OS, timer failure or early wake: wait out the remainder.
        const auto left=until-execution_timing::now();
        if (left>0 && !expired()) Sleep(static_cast<DWORD>((left+999)/1000));
        return !expired();
    }
};

// Ports are in network byte order. A fresh OS snapshot may prove both
// just-opened sockets together, but never carries over to another checkpoint.
// Scan to the end: an ambiguous match (including an ownerless row) fails closed.
inline DWORD unique_loopback_owner(const std::vector<MIB_TCPROW_OWNER_PID>& rows,
                                   unsigned short server, unsigned short client,
                                   unsigned short probe = 0) {
    if (!server || !client || client == probe || client == server || server == probe) return 0;
    DWORD owner = 0;
    unsigned seen = 0;
    for (const auto& row : rows) {
        if (row.dwState != MIB_TCP_STATE_ESTAB || row.dwLocalAddr != htonl(INADDR_LOOPBACK) ||
            row.dwRemoteAddr != htonl(INADDR_LOOPBACK) ||
            static_cast<unsigned short>(row.dwLocalPort) != server) continue;
        const auto port = static_cast<unsigned short>(row.dwRemotePort);
        const unsigned bit = port == client ? 1u : (probe && port == probe ? 2u : 0u);
        if (!bit) continue;
        if ((seen & bit) || !row.dwOwningPid || (owner && row.dwOwningPid != owner)) return 0;
        owner = row.dwOwningPid;
        seen |= bit;
    }
    return seen == (probe ? 3u : 1u) ? owner : 0;
}

// No proxies, redirects, reconnects, or HTTP-level retries. Partial sends only
// finish the current request on the same socket within its original deadline.
class Connection {
public:
    explicit Connection(WireObserver observer = {}) : observer_(std::move(observer)) {}
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection() { close(); }

    bool open(unsigned short port) {
        if (socket_ != INVALID_SOCKET) return false;
        const auto started = GetTickCount64();
        WireTrace trace;
        trace.port = port;
        const auto finish = [&](const char* result, int error, bool ok) {
            trace.result = result;
            trace.socket_error = error;
            trace.elapsed_ms = GetTickCount64() - started;
            if (observer_) observer_("connect", trace, {});
            return ok;
        };
        if (LookupBudget::expired()) return finish("lookup_timeout", WSAETIMEDOUT, false);
        socket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (socket_ == INVALID_SOCKET) return finish("socket_failed", WSAGetLastError(), false);
        u_long nonblocking = 1;
        if (ioctlsocket(socket_, FIONBIO, &nonblocking) != 0)
            return finish("nonblocking_failed", WSAGetLastError(), false);
        sockaddr_in target{};
        target.sin_family = AF_INET;
        target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        target.sin_port = htons(port);
        if (connect(socket_, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) != 0) {
            const int error = WSAGetLastError();
            if (error != WSAEWOULDBLOCK) return finish("connect_failed", error, false);
            if (!wait(true, LookupBudget::cap(GetTickCount64() + 1500), trace.socket_error))
                return finish("connect_wait_failed", trace.socket_error, false);
            int socket_error = 0, size = sizeof(socket_error);
            if (getsockopt(socket_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socket_error), &size) != 0)
                return finish("connect_status_failed", WSAGetLastError(), false);
            if (socket_error != 0) return finish("connect_failed", socket_error, false);
        }
        port_ = port;
        return finish("connected", 0, true);
    }

    DWORD ppro_owner(const Connection* probe = nullptr) const {
        execution_timing::Meter peer_timer(&execution_timing::Sample::peer);
        if (execution_timing::active) execution_timing::active->peer_count += probe ? 2 : 1;
        const auto client = local_port();
        const auto other = probe ? probe->local_port() : 0;
        if (!client || (probe && (!other || probe->port_ != port_))) return 0;
        static thread_local std::vector<MIB_TCPROW_OWNER_PID> rows;
        if (!read_ipv4_tcp_rows(TCP_TABLE_OWNER_PID_CONNECTIONS, rows)) return 0;
        const auto owner = unique_loopback_owner(rows, htons(port_), client, static_cast<unsigned short>(other));
        return owner && is_ppro_api_process(owner) ? owner : 0;
    }

    bool can_request() const { return socket_ != INVALID_SOCKET && port_ != 0; }

    void report_not_sent(const std::string& target, const char* reason) const {
        if (!observer_) return;
        WireTrace trace;
        trace.port = port_;
        trace.result = reason;
        observer_(target, trace, {});
    }

    using XmlPaddingCheck = bool (*)(std::string_view);

    // This socket is never reused, even if PProAPI advertises keep-alive.
    using FirstByteGuard = std::function<bool()>;
    order_acceptance::Reply get_ppro_single(const std::string& target, XmlPaddingCheck xml_padding = nullptr,
                                             const FirstByteGuard& guard = {}) {
        return get(target, false, xml_padding, true, guard);
    }

    order_acceptance::Reply get(const std::string& target, bool keep_open = false,
                                XmlPaddingCheck allow_xml_padding = nullptr, bool ppro_single = false,
                                const FirstByteGuard& guard = {}) {
#ifdef IMBALANCE_LEDGER_REVIEW_ONLY
        // Fail closed even if a future caller bypasses the review command filter.
        if (!review_query_allowed(target)) {
            report_not_sent(target, "review_query_blocked");
            return {0, false, {}, true};
        }
#endif
        if (!can_request() || target.empty() || target.front() != '/' || target.size() > 2048 ||
            target.find_first_of(" \t\r\n") != std::string::npos) {
            report_not_sent(target, "invalid_request_or_socket_closed");
            return {0, false, {}, true};
        }
        WireTrace trace;
        trace.port = port_;
        trace.body_limit = response_limit(target);
        const std::string request = "GET " + target + " HTTP/1.1\r\nHost: 127.0.0.1:" +
            std::to_string(port_) + "\r\nConnection: " + (keep_open ? "keep-alive" : "close") + "\r\n\r\n";
        trace.start_us=execution_timing::now();
        const auto started = GetTickCount64();
        const auto until = LookupBudget::cap(started + 5000);
        trace.request_bytes = request.size();
        const auto send_failed = [&](const char* reason) -> order_acceptance::Reply {
            close();
            trace.result = reason;
            trace.end_us=execution_timing::now();
            trace.send_ms = trace.elapsed_ms = GetTickCount64() - started;
            if (observer_) observer_(target, trace, {});
            return {0, false, {}, trace.sent_bytes == 0};
        };
        while (trace.sent_bytes < request.size()) {
            if (!wait(true, until, trace.socket_error)) return send_failed("send_wait_failed");
            // Recheck after every writable wait until the first byte leaves the process.
            // Once any byte is sent, delivery is uncertain. Never restart this request.
            if (!trace.sent_bytes && guard && !guard()) return send_failed("first_byte_blocked");
            if (LookupBudget::expired()) return send_failed("lookup_timeout");
            const auto sending=execution_timing::now();
            const int n = send(socket_, request.data() + trace.sent_bytes,
                               static_cast<int>(request.size() - trace.sent_bytes), 0);
            if (n == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK) continue;
                trace.socket_error = error;
            }
            if (n <= 0) return send_failed("send_failed");
            if (!trace.sent_bytes) {
                trace.first_send_us=sending;
#ifndef IMBALANCE_LEDGER_REVIEW_ONLY
                if (execution_timing::active && target.compare(0,14,"/ExecuteOrder?")==0)
                    execution_timing::active->submitted(sending);
#endif
            }
            trace.sent_bytes += static_cast<size_t>(n);
        }
        trace.send_ms = GetTickCount64() - started;
        bool reusable = keep_open;
        std::string received;
        auto reply = read_reply(until, reusable, received, trace, allow_xml_padding, ppro_single && !keep_open);
        trace.end_us=execution_timing::now();
        if (execution_timing::active && trace.first_send_us &&
            trace.first_send_us==execution_timing::active->entry_sent && reply.framed)
            execution_timing::active->reply=trace.end_us-trace.first_send_us;
        if (!reply.framed || !reusable) close();
        trace.framed = reply.framed;
        if (!reply.framed && std::string_view(trace.result) == "response_size_limit")
            reply.size_limit = true;
        trace.elapsed_ms = GetTickCount64() - started;
        if (observer_) observer_(target, trace, received);
        return reply;
    }

private:
    unsigned short local_port() const {
        sockaddr_in client{};
        int length = sizeof(client);
        if (!can_request() || getsockname(socket_, reinterpret_cast<sockaddr*>(&client), &length) != 0 ||
            length != sizeof(client) || client.sin_family != AF_INET ||
            client.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) return 0;
        return client.sin_port;
    }

    static constexpr size_t kMaxHeader = 16384;
    SOCKET socket_ = INVALID_SOCKET;
    unsigned short port_ = 0;
    bool optional_xml_padding_ = false;
    WireObserver observer_;

    void close() {
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        socket_ = INVALID_SOCKET;
        port_ = 0;
        optional_xml_padding_ = false;
    }

    bool wait(bool sending, ULONGLONG end, int& error) const {
        const auto now = GetTickCount64();
        if (now >= end) { error = WSAETIMEDOUT; return false; }
        const auto left = end - now;
        timeval timeout{static_cast<long>(left / 1000), static_cast<long>((left % 1000) * 1000)};
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(socket_, &ready);
        const int ready_count = select(0, sending ? nullptr : &ready, sending ? &ready : nullptr, nullptr, &timeout);
        if (ready_count == 1) return true;
        error = ready_count == SOCKET_ERROR ? WSAGetLastError() : WSAETIMEDOUT;
        return false;
    }

    bool receive(std::string& bytes, ULONGLONG end, WireTrace& trace) const {
        char buffer[4096];
        while (wait(false, end, trace.socket_error)) {
            const int n = recv(socket_, buffer, sizeof(buffer), 0);
            if (n == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK) continue;
                trace.socket_error = error;
                trace.result = "receive_failed";
                return false;
            }
            if (!n) { trace.result = "peer_closed"; return false; }
            if (!trace.first_read_us) trace.first_read_us=execution_timing::now();
            trace.received_bytes += static_cast<size_t>(n);
            if (bytes.size() + static_cast<size_t>(n) > kMaxHeader + 2 * trace.body_limit) {
                trace.result = "response_size_limit";
                return false;
            }
            bytes.append(buffer, static_cast<size_t>(n));
            return true;
        }
        trace.result = "receive_wait_failed";
        return false;
    }

    static bool chunk_size(const std::string& token, size_t& value) {
        if (token.empty() || token.size() > 8) return false;
        value = 0;
        for (const char ch : ascii_lower(token)) {
            if (ch >= '0' && ch <= '9') value = value * 16 + static_cast<size_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') value = value * 16 + static_cast<size_t>(ch - 'a' + 10);
            else return false;
        }
        return true;
    }

    bool read_chunks(std::string& bytes, size_t at, ULONGLONG end, std::string& decoded, WireTrace& trace) const {
        for (;;) {
            size_t line_end = bytes.find("\r\n", at);
            while (line_end == std::string::npos) {
                if (bytes.size() - at > 9 || !receive(bytes, end, trace)) return false;
                line_end = bytes.find("\r\n", at);
            }
            size_t length = 0;
            if (!chunk_size(bytes.substr(at, line_end - at), length)) return false;
            if (length > trace.body_limit - decoded.size()) {
                trace.result = "response_size_limit";
                return false;
            }
            at = line_end + 2;
            const size_t next = at + length + 2;
            while (bytes.size() < next) if (!receive(bytes, end, trace)) return false;
            if (bytes.compare(at + length, 2, "\r\n") != 0) return false;
            if (length == 0) return bytes.size() == next;
            decoded.append(bytes, at, length);
            at = next;
        }
    }

    order_acceptance::Reply read_reply(ULONGLONG end, bool& reusable, std::string& bytes, WireTrace& trace,
                                       XmlPaddingCheck allow_xml_padding, bool ppro_single) {
        // A trailer that arrived after the preceding read is not part of this response.
        if (optional_xml_padding_) {
            optional_xml_padding_ = false;
            if (!receive(bytes, end, trace)) return {};
            if (bytes.front() == '\r') {
                while (bytes.size() < 2) if (!receive(bytes, end, trace)) return {};
                if (bytes[1] != '\n') { trace.result = "invalid_xml_padding"; return {}; }
                bytes.erase(0, 2);
            }
        }
        trace.result = "invalid_header";
        size_t header_end = bytes.find("\r\n\r\n");
        while (header_end == std::string::npos) {
            if (bytes.size() > kMaxHeader || !receive(bytes, end, trace)) return {};
            header_end = bytes.find("\r\n\r\n");
        }
        const size_t first_end = bytes.find("\r\n");
        const bool http11 = bytes.compare(0, 9, "HTTP/1.1 ") == 0;
        if (header_end > kMaxHeader || first_end < 13 || (!http11 && bytes.compare(0, 9, "HTTP/1.0 ") != 0) ||
            bytes[12] != ' ') return {};
        long long status = 0;
        if (!market::integer(bytes.substr(9, 3), status) || status < 200 || status > 599) return {};
        trace.status = static_cast<unsigned>(status);
        long long length = -1;
        bool chunked = false, connection_seen = false, connection_keep_alive = http11;
        bool content_type_seen = false, text_xml = false, ppro_content_type = false;
        for (size_t pos = first_end + 2; pos < header_end;) {
            const size_t line_end = bytes.find("\r\n", pos);
            const size_t colon = bytes.find(':', pos);
            if (line_end == std::string::npos || colon >= line_end || colon == pos) return {};
            const auto key = ascii_lower(bytes.substr(pos, colon - pos));
            if (key.find_first_of(" \t\r\n") != std::string::npos) return {};
            const auto val = ascii_lower(market::trim(bytes.substr(colon + 1, line_end - colon - 1)));
            if (key == "content-length") {
                if (length >= 0 || !market::integer(val, length)) return {};
                trace.content_length = length;
                if (length > static_cast<long long>(trace.body_limit)) {
                    trace.result = "response_size_limit";
                    return {};
                }
            } else if (key == "transfer-encoding") {
                if (chunked || val != "chunked") return {};
                chunked = true;
            } else if (key == "connection") {
                if (connection_seen) return {};
                connection_seen = true;
                connection_keep_alive = val == "keep-alive";
            } else if (key == "content-type") {
                text_xml = !content_type_seen && val == "text/xml";
                ppro_content_type = !content_type_seen && (text_xml || val == "text/json" ||
                    val == "application/json" || val == "text/plain");
                content_type_seen = true;
            } else if (key == "content-encoding" && val != "identity") return {};
            pos = line_end + 2;
        }
        reusable = reusable && connection_keep_alive;
        const size_t body_start = header_end + 4;
        if (chunked) {
            trace.result = "invalid_chunk_framing";
            std::string decoded;
            if (length >= 0 || !read_chunks(bytes, body_start, end, decoded, trace)) return {};
            trace.result = "framed";
            return {static_cast<unsigned>(status), true, std::move(decoded)};
        }
        if (length < 0) { trace.result = "missing_body_framing"; return {}; }
        const size_t full = body_start + static_cast<size_t>(length);
        while (bytes.size() < full) if (!receive(bytes, end, trace)) return {};
        std::string body = bytes.substr(body_start, static_cast<size_t>(length));
        // The calling protocol must recognize the complete, declared XML body
        // before accepting this vendor's one out-of-frame CRLF.
        const bool padding_allowed = status == 200 && text_xml && allow_xml_padding && allow_xml_padding(body);
        if (bytes.size() == full) {
            optional_xml_padding_ = reusable && padding_allowed;
            trace.result = "framed";
        } else if (ppro_single && http11 && status == 400 && text_xml) {
            // Single-use Axiom error replies can have exactly one extra CRLF.
            // This never turns a 400 into success. The caller checks the full
            // body and the outstanding request ID before polling again.
            trace.result = "unexpected_ppro_trailer";
            if (bytes[full] != '\r') return {};
            if (bytes.size() == full + 1 && !receive(bytes, end, trace)) return {};
            if (bytes.size() != full + 2 || bytes[full + 1] != '\n') return {};
            trace.result = "framed_with_ppro_padding";
        } else if (ppro_single && http11 && status == 200 && ppro_content_type) {
            // This PProAPI build appends one fixed file-server response after
            // the real API response. It cannot be associated with a second request.
            constexpr std::string_view trailer = "\r\nHTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n"
                "Content-Length: 35\r\nConnection: close\r\n\r\nError 404: Not Found\nFile not found";
            auto tail = std::string_view(bytes).substr(full);
            while (tail != "\r\n" && tail.size() < trailer.size() && trailer.substr(0, tail.size()) == tail) {
                if (!receive(bytes, end, trace)) return {};
                tail = std::string_view(bytes).substr(full);
            }
            if (tail != "\r\n" && tail != trailer) { trace.result = "unexpected_ppro_trailer"; return {}; }
            trace.result = tail == trailer ? "framed_with_ppro_trailer" : "framed_with_ppro_padding";
        } else {
            trace.result = "bytes_after_content_length";
            if (!padding_allowed || bytes[full] != '\r') return {};
            if (bytes.size() == full + 1 && !receive(bytes, end, trace)) return {};
            if (bytes.size() != full + 2 || bytes[full + 1] != '\n') return {};
            trace.result = "framed_with_xml_padding";
        }
        return {static_cast<unsigned>(status), true, std::move(body)};
    }
};

} // namespace live_order
