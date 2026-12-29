#define IMBALANCE_REPLAY_TEST_ENTRY
#include "strategy_replay.cpp"
#include <thread>

namespace {
struct Socket {
    explicit Socket(SOCKET value) : handle(value) {}
    ~Socket() { if (handle != INVALID_SOCKET) closesocket(handle); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    SOCKET handle;
};

class MockWire : public mock_rehearsal::Exchange {
public:
    MockWire(mock_rehearsal::Scenario scenario, const std::wstring& directory)
        : Exchange(scenario), listener_(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)),
          stop_file_(scenario == mock_rehearsal::Scenario::open
                       ? (std::filesystem::path(directory) / L"STOP").wstring() : L"") {
        if (listener_.handle == INVALID_SOCKET) return;
        sockaddr_in bind_to{};
        bind_to.sin_family = AF_INET;
        bind_to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const BOOL exclusive = TRUE;
        int length = sizeof(bind_to);
        if (setsockopt(listener_.handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
            bind(listener_.handle, reinterpret_cast<sockaddr*>(&bind_to), length) != 0 ||
            getsockname(listener_.handle, reinterpret_cast<sockaddr*>(&bind_to), &length) != 0 ||
            listen(listener_.handle, 1) != 0) return;
        const auto port = ntohs(bind_to.sin_port);
        if (port != 8080) port_ = port;
    }

    bool ready() const { return port_ != 0 && !failed_; }

    order_acceptance::Reply operator()(const std::string& target) {
        bool connected = false, traced = false;
        live_order::Connection client([&](const std::string& label, const live_order::WireTrace& trace,
                                          std::string_view bytes) {
            if (label == "connect") {
                connected = trace.port == port_ && std::strcmp(trace.result, "connected") == 0;
                return;
            }
            traced = connected && label == target && trace.port == port_ &&
                trace.sent_bytes == trace.request_bytes && trace.sent_bytes > target.size() &&
                trace.status == 200 && trace.socket_error == 0 && trace.content_length >= 0 &&
                trace.received_bytes == bytes.size() &&
                bytes.find("HTTP/1.1 200 OK\r\n") == 0;
            if (trace.framed) traced = traced && (std::strcmp(trace.result, "framed_with_ppro_padding") == 0 ||
                                                  std::strcmp(trace.result, "framed") == 0);
            else traced = traced && std::strcmp(trace.result, "peer_closed") == 0 &&
                bytes.substr(bytes.find("\r\n\r\n") + 4) == "<Response><Success>";
        });
        if (!ready() || !client.open(port_)) {
            failed_ = true;
            return {};
        }
        bool served = false;
        std::thread server([&] { served = respond(); });
        const auto result = client.get_ppro_single(target);
        server.join();
        if (!served || !traced) failed_ = true;
        return result;
    }

    std::vector<std::string> observed;

private:
    Socket listener_;
    std::wstring stop_file_;
    unsigned short port_ = 0;
    bool failed_ = false;

    bool respond() {
        const Socket peer(accept(listener_.handle, nullptr, nullptr));
        if (peer.handle == INVALID_SOCKET) return false;
        const DWORD timeout = 2000;
        if (setsockopt(peer.handle, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&timeout), sizeof(timeout)) != 0 ||
            setsockopt(peer.handle, SOL_SOCKET, SO_SNDTIMEO,
                       reinterpret_cast<const char*>(&timeout), sizeof(timeout)) != 0) return false;
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos) {
            char buffer[512];
            const int count = recv(peer.handle, buffer, sizeof(buffer), 0);
            if (count <= 0 || request.size() + static_cast<size_t>(count) > 4096) return false;
            request.append(buffer, static_cast<size_t>(count));
        }
        const auto first_line_end = request.find("\r\n");
        const auto first_line = request.substr(0, first_line_end);
        const auto target_end = first_line.find(" HTTP/1.1", 4);
        if (first_line.compare(0, 4, "GET ") != 0 || target_end == std::string::npos ||
            request.substr(first_line_end) != "\r\nHost: 127.0.0.1:" + std::to_string(port_) +
                "\r\nConnection: close\r\n\r\n") return false;
        const auto target = first_line.substr(4, target_end - 4);
        observed.push_back(target);
        const auto reply = Exchange::operator()(target);
        if (!stop_file_.empty() && target == "/GetOrderState?ordernumber=MOCK____00000000M17E4C7000001") {
            const HANDLE file = CreateFileW(stop_file_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) return false;
            CloseHandle(file);
        }
        // On the injected lookup loss, close mid-response rather than sending a complete error.
        const auto body = reply.framed ? reply.body : "<Response><Success>";
        const auto declared = body.size() + (reply.framed ? 0 : 32);
        const std::string http = "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nContent-length: " +
            std::to_string(declared) + "\r\nConnection: Keep-Alive\r\n\r\n" + body + (reply.framed ? "\r\n" : "");
        for (size_t offset = 0; offset < http.size();) {
            const int sent = send(peer.handle, http.data() + offset, static_cast<int>(http.size() - offset), 0);
            if (sent <= 0) return false;
            offset += static_cast<size_t>(sent);
        }
        return true;
    }
};

int run_wire_mock(const std::vector<market::Row>& ranked, const simulation::Settings& settings,
                  simulation::Session session, const std::string& cutoff, const mock_rehearsal::Limits& limits,
                  mock_rehearsal::Scenario scenario, const std::wstring& directory) {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 2;
    int result = 2;
    {
        MockWire wire(scenario, directory);
        if (wire.ready()) {
            result = mock_rehearsal::run_with_exchange(ranked, settings, session, cutoff, limits, scenario, directory, wire);
            for (const auto& target : wire.observed) std::cout << "Wire: " << target << '\n';
            if (!wire.ready()) result = 2;
        }
    }
    WSACleanup();
    return result;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    return replay_main(argc, argv, run_wire_mock);
}
