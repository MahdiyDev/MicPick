#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>

#include "connection.h"

namespace micpick {
namespace {

struct Channel {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<uint8_t> data;
    bool closed = false;
};

class MemoryEnd final : public Connection {
public:
    MemoryEnd(std::shared_ptr<Channel> rx, std::shared_ptr<Channel> tx, std::string name)
        : rx_(std::move(rx)), tx_(std::move(tx)), name_(std::move(name)) {}
    ~MemoryEnd() override { Shutdown(); }

    int Read(std::span<uint8_t> buf, int timeout_ms) override {
        std::unique_lock lk(rx_->mu);
        rx_->cv.wait_for(lk, std::chrono::milliseconds(timeout_ms),
                         [&] { return !rx_->data.empty() || rx_->closed; });
        if (rx_->data.empty()) return rx_->closed ? -1 : 0;
        size_t n = std::min(buf.size(), rx_->data.size());
        for (size_t i = 0; i < n; ++i) {
            buf[i] = rx_->data.front();
            rx_->data.pop_front();
        }
        return static_cast<int>(n);
    }
    bool WriteAll(std::span<const uint8_t> d) override {
        std::lock_guard lk(tx_->mu);
        if (tx_->closed) return false;
        tx_->data.insert(tx_->data.end(), d.begin(), d.end());
        tx_->cv.notify_all();
        return true;
    }
    void Shutdown() override {
        for (auto* c : {rx_.get(), tx_.get()}) {
            std::lock_guard lk(c->mu);
            c->closed = true;
            c->cv.notify_all();
        }
    }
    std::string PeerName() const override { return name_; }

private:
    std::shared_ptr<Channel> rx_, tx_;
    std::string name_;
};

}  // namespace

std::pair<std::unique_ptr<Connection>, std::unique_ptr<Connection>> CreateMemoryPipe() {
    auto a2b = std::make_shared<Channel>();
    auto b2a = std::make_shared<Channel>();
    return {std::make_unique<MemoryEnd>(b2a, a2b, "memory-peer-B"),
            std::make_unique<MemoryEnd>(a2b, b2a, "memory-peer-A")};
}

}  // namespace micpick
