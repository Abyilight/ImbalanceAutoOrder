// mock_gw.cpp - PProApi mock for latency & flatten tests
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <share.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#pragma comment(lib, "ws2_32.lib")

struct Ord {
    std::string rid, symbol, side, on;
    std::string state;
    long long shares;
    double px;
};
static std::vector<Ord> g_orders;
static std::mutex g_orders_mtx;

// 日志放在 exe 同目录的 logs 子文件夹(可移植; 不再硬编码开发机路径)
static std::string exe_dir() {
    char dir[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    char* slash = strrchr(dir, '\\');
    if (slash) *(slash + 1) = 0;
    return std::string(dir);
}

static bool file_exists(const std::string& p) {
    return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static void logline(const char* fmt, ...) {
    // Stamp first, then open shared and retry: the test script reads this log while it is
    // written, and an exclusive open that fails would silently drop the line.
    SYSTEMTIME st;
    GetLocalTime(&st);
    FILETIME precise;
    GetSystemTimePreciseAsFileTime(&precise);
    const unsigned long long us =
        ((static_cast<unsigned long long>(precise.dwHighDateTime) << 32) | precise.dwLowDateTime) / 10;
    FILE* f = nullptr;
    std::string logs = exe_dir() + "logs";
    CreateDirectoryA(logs.c_str(), nullptr);   // 不存在则创建; 已存在则静默忽略
    for (int attempt = 0; attempt < 200 && !f; ++attempt) {
        f = _fsopen((logs + "\\mock_gw.log").c_str(), "a", _SH_DENYNO);
        if (!f) Sleep(1);
    }
    if (f) {
        fprintf(f, "%02d:%02d:%02d.%03d us=%llu ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, us);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fprintf(f, "\n");
        fclose(f);
    }
}

static std::string qparam(const std::string& q, const char* key) {
    std::string pat = std::string(key) + "=";
    size_t p = q.find(pat);
    if (p == std::string::npos) return "";
    p += pat.size();
    size_t e = q.find('&', p);
    return q.substr(p, e == std::string::npos ? std::string::npos : e - p);
}

static std::string urldecode(std::string s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int v = 0;
            sscanf_s(s.c_str() + i + 1, "%2x", &v);
            o += (char)v;
            i += 2;
        } else if (s[i] == '+')
            o += ' ';
        else
            o += s[i];
    }
    return o;
}

int main() {
    WSADATA ws;
    WSAStartup(MAKEWORD(2, 2), &ws);
    SOCKET ls = socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = 0;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(ls, (sockaddr*)&addr, sizeof(addr)) != 0) {
        logline("bind failed %d", WSAGetLastError());
        return 1;
    }
    listen(ls, 16);
    int addressSize = sizeof(addr);
    if (getsockname(ls, (sockaddr*)&addr, &addressSize) != 0 || listen(ls, 16) != 0) return 2;
    const unsigned port = ntohs(addr.sin_port);
    if (port == 8080 || port == 0) return 3;
    FILE* portFile = nullptr;
    if (fopen_s(&portFile, "mock.port", "w") != 0) return 4;
    std::fprintf(portFile, "%u\n", port);
    std::fclose(portFile);
    logline("isolated mock listening on %u", port);
    for (;;) {
        SOCKET c = accept(ls, nullptr, nullptr);
        if (c == INVALID_SOCKET) continue;
        std::thread([c]() {
            for (;;) {
            std::string buf;
            char tmp[4096];
            size_t hdr_end = std::string::npos;
            int clen = 0;
            bool got = false;
            while (true) {
                int n = recv(c, tmp, sizeof(tmp), 0);
                if (n <= 0) break;
                buf.append(tmp, n);
                if (hdr_end == std::string::npos) {
                    hdr_end = buf.find("\r\n\r\n");
                    if (hdr_end != std::string::npos) {
                        std::string head = buf.substr(0, hdr_end);
                        size_t p = head.find("Content-Length:");
                        if (p == std::string::npos) p = head.find("content-length:");
                        if (p != std::string::npos) clen = atoi(head.c_str() + p + 15);
                    }
                }
                if (hdr_end != std::string::npos && buf.size() >= hdr_end + 4 + (size_t)clen) {
                    got = true;
                    break;
                }
            }
            if (!got) break;
            size_t e = buf.find("\r\n");
            std::string line = e == std::string::npos ? buf : buf.substr(0, e);
            std::string path = line, query;
            size_t sp1 = line.find(' ');
            size_t sp2 = line.find(' ', sp1 + 1);
            if (sp2 != std::string::npos) path = line.substr(sp1 + 1, sp2 - sp1 - 1);
            size_t qm = path.find('?');
            if (qm != std::string::npos) {
                query = path.substr(qm + 1);
                path = path.substr(0, qm);
            }
            std::string body;
            if (path == "/SetJSonOn") {
                const char* captured = "HTTP/1.1 200 OK\r\nCache-Control: no-cache, must-revalidate\r\n"
                    "Connection: Keep-Alive\r\nContent-Type: text/json\r\nContent-length: 126\r\n"
                    "Expires: -1\r\n\r\n{\n    \"Responce\": {\n        \"Success\": \"true\",\n"
                    "        \"Content\": \"Responce format set to JSon\",\n        \"Errors\": \"\"\n    }\n}\n\r\n";
                if (send(c, captured, static_cast<int>(strlen(captured)), 0) != strlen(captured)) break;
                logline("SETUP padded 272-byte tester response");
                continue;
            } else if (path == "/Flatten") {
                logline("FLATTEN %s", qparam(query, "symbol").c_str());
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":\"mock only\",\"Errors\":\"\"}}";
            } else if (path == "/ExecuteOrder") {
                Ord o;
                o.symbol = qparam(query, "symbol");
                o.side = qparam(query, "Side");
                o.px = atof(qparam(query, "limitprice").c_str());
                o.shares = atoll(qparam(query, "shares").c_str());
                o.rid = qparam(query, "requestid");
                o.on = urldecode(qparam(query, "ordername"));
                o.state = file_exists(exe_dir() + "mock_open_orders.flag") ? "Accepted" : "Filled";
                if (o.side.empty())
                    o.side = (o.on.find("Sell") != std::string::npos) ? "Sell" : "Buy";
                if (o.rid.empty()) {
                    // 同毫秒多单: GetTickCount64 会撞号, 追加原子序号
                    static volatile LONG64 rid_seq = 0;
                    o.rid = "QR" + std::to_string(GetTickCount64()) + "_" +
                            std::to_string(InterlockedIncrement64(&rid_seq));
                }
                // REJ-prefixed symbols simulate a gateway-side definite rejection (404)
                bool reject_all = file_exists(exe_dir() + "mock_reject.flag");
                if (o.symbol.rfind("REJ", 0) == 0 || reject_all) {
                    logline("REJECT %s %s %lld @%.2f [%s] rid=%s (%s)",
                            o.symbol.c_str(), o.side.c_str(), o.shares, o.px,
                            o.on.c_str(), o.rid.c_str(),
                            reject_all ? "reject-all flag" : "simulated 404");
                    body = "Error 404: Not Found File not found url=/ExecuteOrder";
                    std::string resp = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n"
                                       "Content-Length: " +
                                       std::to_string(body.size()) +
                                       "\r\nConnection: keep-alive\r\n\r\n" + body;
                    send(c, resp.c_str(), (int)resp.size(), 0);
                    continue;
                }
                {
                    std::lock_guard<std::mutex> lk(g_orders_mtx);
                    g_orders.push_back(o);
                }
                logline("EXEC %s %s %lld @%.2f [%s] rid=%s", o.symbol.c_str(), o.side.c_str(),
                        o.shares, o.px, o.on.c_str(), o.rid.c_str());
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":\"" + o.rid +
                       "\",\"Errors\":\"\"}}";
            } else if (path == "/GetOrderNumber") {
                std::string rid = qparam(query, "requestid");
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":{\"OrderNumber\":\"MOCK_" +
                       rid + "\"},\"Errors\":\"\"}}";
            } else if (path == "/GetOrderState") {
                std::string number = qparam(query, "ordernumber");
                std::string state = "Unknown";
                {
                    std::lock_guard<std::mutex> lk(g_orders_mtx);
                    for (const Ord& o : g_orders) {
                        if ("MOCK_" + o.rid == number) {
                            state = o.state;
                            break;
                        }
                    }
                }
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":{\"OrderState\":\"" +
                       state + "\"},\"Errors\":\"\"}}";
            } else if (path == "/GetEnvironment") {
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":{\"Environment\":\"Live\","
                       "\"User\":\"MOCKUSER\"},\"Errors\":\"\"}}";
            } else if (path == "/GetTransactions") {
                time_t t = time(nullptr);
                struct tm lt;
                localtime_s(&lt, &t);
                char day[16];
                sprintf_s(day, "%04d%02d%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
                std::string arr;
                std::vector<Ord> snap;
                {
                    std::lock_guard<std::mutex> lk(g_orders_mtx);
                    snap = g_orders;
                }
                for (size_t i = 0; i < snap.size(); i++) {
                    char item[512];
                    sprintf_s(item,
                              "%s{\"Symbol\":\"%s\",\"Side\":\"%c\",\"Shares\":\"%lld\","
                              "\"OrderState\":\"%s\",\"MarketDateTime\":\"%s-09:30:01.000\","
                              "\"OrderNumber\":\"MOCK_%s\"}",
                              i ? "," : "", snap[i].symbol.c_str(),
                              snap[i].side.empty() ? 'B' : snap[i].side[0],
                              snap[i].shares, snap[i].state.c_str(), day, snap[i].rid.c_str());
                    arr += item;
                }
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":{\"Trader id\":\"MOCKUSER\","
                       "\"Regions\":[{\"Region id\":\"1\",\"Transactions\":[" + arr +
                       "]}]},\"Errors\":\"\"}}";
            } else if (path == "/CancelOrder") {
                std::string number = qparam(query, "ordernumber");
                bool ok = qparam(query, "type") == "ordernumber" && !number.empty();
                std::string error = "Order not found or not open";
                if (ok) {
                    ok = false;
                    std::lock_guard<std::mutex> lk(g_orders_mtx);
                    for (Ord& o : g_orders) {
                        if ("MOCK_" + o.rid != number) continue;
                        if (o.state == "Accepted" || o.state == "Partially Filled") {
                            o.state = "Cancelled";
                            ok = true;
                            error.clear();
                        } else {
                            error = "Order is not open";
                        }
                        break;
                    }
                }
                logline("CANCEL order=%s result=%s", number.c_str(), ok ? "accepted" : "rejected");
                body = "{\"Responce\":{\"Success\":\"" + std::string(ok ? "true" : "false") +
                       "\",\"Content\":\"\",\"Errors\":\"" + error + "\"}}";
            } else {
                body = "{\"Responce\":{\"Success\":\"true\",\"Content\":\"\",\"Errors\":\"\"}}";
            }
            char resp[1024];
            int rlen = sprintf_s(resp, sizeof(resp),
                                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                 "Content-Length: %d\r\nConnection: keep-alive\r\n\r\n%s",
                                 (int)body.size(), body.c_str());
            if (send(c, resp, rlen, 0) <= 0) break;
            logline("GET %s%s", path.c_str(), query.empty() ? "" : "?...");
            }
            closesocket(c);
        }).detach();
    }
}


