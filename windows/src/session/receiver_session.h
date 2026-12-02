// Receiver (PC) side of one MicPick connection: handshake, heartbeat, clock sync, stream
// validation and statistics. Transport-agnostic (works on any Connection).
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>

#include "../protocol/micpick_protocol.h"
#include "../transport/connection.h"
#include "clock_sync.h"
#include "stream_stats.h"

namespace micpick {

struct ReceiverConfig {
    std::string server_name = "PC";
    std::string app_version = "0.3.0";
    uint32_t codec_mask = proto::kCodecMaskPcm16;
    uint32_t rate_mask = 0xF;  // 16k, 24k, 44.1k, 48k
    int hello_timeout_ms = 3000;
    int peer_timeout_ms = 4000;
    int ping_interval_ms = 500;
    int stats_interval_ms = 1000;
};

enum class EndReason { PeerClosed, Timeout, PeerBye, LocalStop, ProtocolError };
const char* EndReasonName(EndReason r);

struct SessionInfo {
    std::string peer_name;
    proto::Hello hello;
    bool streaming = false;
    proto::StreamStart stream;
    std::optional<ClockSync::Sample> clock;
    uint64_t total_packets = 0;
    uint64_t total_lost = 0;
    uint64_t malformed = 0;
    uint64_t crc_errors = 0;
};

class ReceiverSession;

// Callbacks are invoked on the session's thread. Several sessions may exist briefly at the
// same time (replacement), so implementations must be thread-safe.
struct ReceiverEvents {
    std::function<void(ReceiverSession&, const proto::StreamStart&)> on_stream_start;
    std::function<void(ReceiverSession&, const proto::Audio&, uint32_t lost_before,
                       std::optional<int64_t> latency_ns)> on_audio;
    std::function<void(ReceiverSession&, const proto::StreamStop&)> on_stream_stop;
    std::function<void(ReceiverSession&, const WindowReport&, const SessionInfo&)> on_window;
    std::function<void(const std::string&)> on_log;
};

class ReceiverSession {
public:
    ReceiverSession(std::unique_ptr<Connection> conn, ReceiverConfig cfg, ReceiverEvents ev);
    ~ReceiverSession();

    // Waits for HELLO (cfg.hello_timeout_ms). nullopt on timeout/close/bad version.
    std::optional<proto::Hello> AwaitHello();
    bool SendHelloAck(proto::Status status);
    // Main loop; returns when the connection ends.
    EndReason Run();

    // Thread-safe.
    void RequestStop(uint8_t bye_reason);
    bool SendControl(const proto::Control& c);
    bool Send(const proto::Message& m);

    const proto::Hello& hello() const { return hello_; }
    std::string peer_name() const { return conn_->PeerName(); }
    uint64_t peer_address() const { return conn_->PeerAddress(); }
    SessionInfo Info() const;

private:
    void HandleFrame(const proto::RawFrame& f, uint64_t arrival_ns);
    void Log(const std::string& s) const;

    std::unique_ptr<Connection> conn_;
    ReceiverConfig cfg_;
    ReceiverEvents ev_;
    proto::FrameReader reader_;
    proto::Hello hello_;

    mutable std::mutex state_mu_;  // guards fields read by Info()
    bool streaming_ = false;
    proto::StreamStart stream_;
    ClockSync clock_;
    StreamStats stats_;
    uint64_t malformed_ = 0;
    uint64_t crc_errors_ = 0;

    std::unordered_map<uint32_t, uint64_t> pending_pings_;
    uint32_t next_ping_id_ = 1;
    std::atomic<bool> stop_{false};
    std::optional<EndReason> end_;
};

// Accepts connections, enforces the one-phone policy (PROTOCOL.md §6.2) and runs each session
// on its own thread.
class SessionManager {
public:
    SessionManager(ReceiverConfig cfg, ReceiverEvents ev);
    ~SessionManager();  // stops all sessions and joins threads

    void Adopt(std::unique_ptr<Connection> conn);
    std::shared_ptr<ReceiverSession> Active() const;
    void StopAll();

private:
    void Serve(std::shared_ptr<ReceiverSession> s);
    void Reap();

    ReceiverConfig cfg_;
    ReceiverEvents ev_;
    mutable std::mutex mu_;
    std::shared_ptr<ReceiverSession> active_;
    std::list<std::shared_ptr<ReceiverSession>> all_;
    std::list<std::thread> threads_;
    std::list<std::thread::id> finished_;
};

}  // namespace micpick
