#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS
#include "imbalance_order.cpp"

int main() {
    constexpr int kOrders = 20000;
    constexpr int kWorkers = 4;
    MpQueue queue;
    std::vector<int> seen(kOrders, 0);
    std::mutex seenMutex;
    std::atomic<bool> start{false};
    std::atomic<bool> producerDone{false};
    std::atomic<bool> failed{false};
    std::atomic<int> received{0};
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(15);
    std::vector<std::thread> consumers;
    for (int i = 0; i < kWorkers; ++i) {
        consumers.emplace_back([&] {
            while (!start.load()) std::this_thread::yield();
            for (;;) {
                if (failed.load() || std::chrono::steady_clock::now() >= deadline) {
                    failed.store(true);
                    return;
                }
                OrderRequest order;
                if (!queue.pop(order)) {
                    if (producerDone.load()) return;
                    std::this_thread::yield();
                    continue;
                }
                const int id = static_cast<int>(order.size);
                if (id < 0 || id >= kOrders) {
                    failed.store(true);
                    return;
                }
                {
                    std::lock_guard<std::mutex> lock(seenMutex);
                    if (++seen[id] != 1) failed.store(true);
                }
                ++received;
            }
        });
    }
    start.store(true);
    for (int id = 0; id < kOrders && !failed.load(); ++id) {
        OrderRequest order;
        order.size = id;
        while (!queue.push(order)) {
            if (failed.load() || std::chrono::steady_clock::now() >= deadline) {
                failed.store(true);
                break;
            }
            std::this_thread::yield();
        }
    }
    producerDone.store(true);
    for (auto& consumer : consumers) consumer.join();
    const bool ok = !failed.load() && received.load() == kOrders;
    std::printf("%s: %d orders with %d consumers, received=%d\n",
                ok ? "PASS" : "FAIL", kOrders, kWorkers, received.load());
    return ok ? 0 : 1;
}
