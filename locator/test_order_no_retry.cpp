#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <io.h>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

namespace simulated {
constexpr SOCKET kStream = 101;
constexpr SOCKET kDatagram = 102;
std::mutex mutex;
std::condition_variable cv;
std::queue<std::string> packets;
std::string response;
size_t responseOffset = 0;
std::string orderResponse;
std::string orderStatus = "HTTP/1.1 404 Not Found\r\n";
int orderSends = 0;
bool stopping = false;
bool dropOrderResponse = false;
bool responseIsOrder = false;
bool failCommit = false;
bool commitCalled = false;

int commit(int fd) {
    commitCalled = true;
    if (failCommit) {
        errno = EIO;
        return -1;
    }
    return ::_commit(fd);
}

SOCKET WSAAPI socket(int, int type, int) {
    return type == SOCK_DGRAM ? kDatagram : kStream;
}
int WSAAPI connect(SOCKET, const sockaddr*, int) { return 0; }
int WSAAPI ioctlsocket(SOCKET, long, u_long*) { return 0; }
int WSAAPI bind(SOCKET, const sockaddr*, int) { return 0; }
int WSAAPI closesocket(SOCKET) { return 0; }
int WSAAPI setsockopt(SOCKET, int, int, const char*, int) { return 0; }
int WSAAPI WSAIoctl(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD,
                     LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE) {
    return 0;
}

int WSAAPI send(SOCKET socketValue, const char* data, int length, int) {
    if (socketValue != kStream) return SOCKET_ERROR;
    std::lock_guard<std::mutex> lock(mutex);
    const std::string request(data, length);
    const bool order = request.find("GET /ExecuteOrder?") == 0;
    if (order) ++orderSends;
    responseIsOrder = order;
    const std::string body = order ? orderResponse
        : "{\"Responce\":{\"Success\":\"true\",\"Content\":\"\",\"Errors\":\"\"}}";
    response = std::string(order ? orderStatus : "HTTP/1.1 200 OK\r\n") +
               "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    responseOffset = 0;
    cv.notify_all();
    return length;
}

int WSAAPI recv(SOCKET socketValue, char* data, int length, int) {
    std::unique_lock<std::mutex> lock(mutex);
    if (socketValue == kDatagram) {
        cv.wait(lock, [] { return stopping || !packets.empty(); });
        if (stopping) return 0;
        const std::string packet = packets.front();
        packets.pop();
        const size_t count = (std::min)(static_cast<size_t>(length), packet.size());
        std::memcpy(data, packet.data(), count);
        return static_cast<int>(count);
    }
    if (socketValue != kStream || (responseIsOrder && dropOrderResponse) ||
        responseOffset >= response.size()) return 0;
    const size_t count = (std::min)(static_cast<size_t>(length),
                                    response.size() - responseOffset);
    std::memcpy(data, response.data() + responseOffset, count);
    responseOffset += count;
    return static_cast<int>(count);
}
}

#define socket simulated::socket
#define connect simulated::connect
#define ioctlsocket simulated::ioctlsocket
#define bind simulated::bind
#define closesocket simulated::closesocket
#define setsockopt simulated::setsockopt
#define WSAIoctl simulated::WSAIoctl
#define send simulated::send
#define recv simulated::recv
#define _commit simulated::commit
#include "imbalance_order.cpp"
#undef _commit
#undef recv
#undef send
#undef WSAIoctl
#undef setsockopt
#undef closesocket
#undef bind
#undef ioctlsocket
#undef connect
#undef socket

static int test_pending_commit_failure() {
    g_cfg.engine_id = "sim_pending_commit_" + std::to_string(GetCurrentProcessId()) +
                      "_" + std::to_string(GetTickCount64());
    g_cfg.headless = false;
    std::string path;
    fired_file_paths(path);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) return 2;
    MpQueue queue;
    OrderRequest first;
    first.symbol = "FIRST.NQ";
    const bool queued = queue.push_persisted(first) == QueuePushResult::queued;
    simulated::failCommit = true;
    OrderRequest second;
    second.symbol = "SECOND.NQ";
    const bool failed = queue.push_persisted(second) == QueuePushResult::persistence_error;
    OrderRequest pending;
    const bool popped = queue.pop(pending);
    Gateway gateway(g_cfg);
    std::string result;
    long long rtt = 0;
    const bool sent = gateway.execute_order(pending.symbol, "B", 10.0, 100,
                                            "SIM BUY", result, rtt);
    const bool ok = queued && failed && popped && !sent &&
                    simulated::orderSends == 0 &&
                    result.find("blocked before dispatch: fired-state") == 0;
    if (g_fired_f) {
        std::fclose(g_fired_f);
        g_fired_f = nullptr;
    }
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(path.c_str())) return 2;
    std::printf("%s: commit failure blocks previously queued order\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: test_order_no_retry rejected|server-error|negative|lost|success|storage-error|commit-error|pending-commit-error\n");
        return 2;
    }
    const std::string mode = argv[1];
    if (mode == "pending-commit-error") return test_pending_commit_failure();
    if (mode == "rejected") {
        simulated::orderResponse = "Error 404: simulated rejection";
    } else if (mode == "server-error") {
        simulated::orderStatus = "HTTP/1.1 500 Server Error\r\n";
        simulated::orderResponse = "simulated server error";
    } else if (mode == "negative") {
        simulated::orderStatus = "HTTP/1.1 200 OK\r\n";
        simulated::orderResponse = "{\"Responce\":{\"Success\":\"false\",\"Errors\":\"rejected\"}}";
    } else if (mode == "lost") {
        simulated::dropOrderResponse = true;
    } else if (mode == "success") {
        simulated::orderStatus = "HTTP/1.1 200 OK\r\n";
        simulated::orderResponse = "{\"Responce\":{\"Success\":\"true\",\"Content\":\"SIM_1\"}}";
    } else if (mode == "storage-error") {
        simulated::orderResponse = "Error 404: simulated rejection";
    } else if (mode == "commit-error") {
        simulated::orderResponse = "Error 404: simulated rejection";
        simulated::failCommit = true;
    } else {
        std::fprintf(stderr, "Unknown test case\n");
        return 2;
    }
    g_cfg.engine_id = "sim_no_retry_" + std::to_string(GetCurrentProcessId()) +
                      "_" + std::to_string(GetTickCount64());
    if (mode == "storage-error") g_cfg.engine_id += "\\missing\\state";
    g_cfg.headless = false;
    g_cfg.submit_threads = 1;
    std::string firedPath;
    fired_file_paths(firedPath);
    if (GetFileAttributesA(firedPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::fprintf(stderr, "FAIL: unique test state file already exists\n");
        return 1;
    }
    g_app.running.store(true);
    std::thread receiver(recv_thread_main);
    std::thread worker(order_worker_main, 0);

    const std::string packet =
        "Symbol=REJ_SIM.NQ,Side=B,Volume=1000,AucPx=10.00";
    for (int i = 0; i < 20; ++i) {
        {
            std::lock_guard<std::mutex> lock(simulated::mutex);
            simulated::packets.push(packet);
        }
        simulated::cv.notify_all();
        Sleep(50);
    }
    Sleep(200);
    g_app.running.store(false);
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::stopping = true;
    }
    simulated::cv.notify_all();
    receiver.join();
    worker.join();

    if (g_fired_f) {
        std::fclose(g_fired_f);
        g_fired_f = nullptr;
    }
    std::unordered_set<std::string> persisted;
    fired_load(persisted);
    const bool persistedAfterFirstRun = persisted.count("REJ_SIM.NQ") == 1;
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        std::queue<std::string>().swap(simulated::packets);
        simulated::stopping = false;
    }
    g_app.running.store(true);
    std::thread restartedReceiver(recv_thread_main);
    std::thread restartedWorker(order_worker_main, 0);
    for (int i = 0; i < 10; ++i) {
        {
            std::lock_guard<std::mutex> lock(simulated::mutex);
            simulated::packets.push(packet);
        }
        simulated::cv.notify_all();
        Sleep(50);
    }
    Sleep(200);
    g_app.running.store(false);
    {
        std::lock_guard<std::mutex> lock(simulated::mutex);
        simulated::stopping = true;
    }
    simulated::cv.notify_all();
    restartedReceiver.join();
    restartedWorker.join();
    if (g_fired_f) {
        std::fclose(g_fired_f);
        g_fired_f = nullptr;
    }
    const bool storageFailure = mode == "storage-error" || mode == "commit-error";
    const bool ok = storageFailure
        ? simulated::orderSends == 0 &&
          (mode != "commit-error" || simulated::commitCalled)
        : simulated::orderSends == 1 && persistedAfterFirstRun;
    std::printf("%s: repeated updates and receiver restart after %s: %d sends, persisted=%d\n",
                ok ? "PASS" : "FAIL", mode.c_str(), simulated::orderSends,
                persistedAfterFirstRun ? 1 : 0);
    if (GetFileAttributesA(firedPath.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !DeleteFileA(firedPath.c_str())) {
        std::fprintf(stderr, "FAIL: could not delete test state (%lu)\n", GetLastError());
        return 1;
    }
    return ok ? 0 : 1;
}
