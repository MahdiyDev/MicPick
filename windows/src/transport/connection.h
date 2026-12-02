// Byte-stream connection abstraction (RFCOMM socket in production, in-memory pipe in tests).
#pragma once
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>

namespace micpick {

class Connection {
public:
    virtual ~Connection() = default;
    // > 0: bytes read; 0: timeout; < 0: closed or failed.
    virtual int Read(std::span<uint8_t> buf, int timeout_ms) = 0;
    // Writes everything or returns false. Must be safe to call from multiple threads.
    virtual bool WriteAll(std::span<const uint8_t> data) = 0;
    // Unblocks pending reads/writes; further I/O fails. Thread-safe, idempotent.
    virtual void Shutdown() = 0;
    // Human-readable peer description (e.g. Bluetooth name and address).
    virtual std::string PeerName() const = 0;
    // 48-bit Bluetooth address of the peer, or 0 if not applicable.
    virtual uint64_t PeerAddress() const { return 0; }
};

// Pair of connected in-memory endpoints, for tests and simulations.
std::pair<std::unique_ptr<Connection>, std::unique_ptr<Connection>> CreateMemoryPipe();

}  // namespace micpick
