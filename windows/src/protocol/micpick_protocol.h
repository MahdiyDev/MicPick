// MicPick wire protocol v1 — C++ implementation.
// Normative spec: protocol/PROTOCOL.md. Must stay byte-compatible with the Kotlin
// implementation (android/.../protocol) and the vectors in protocol/test-vectors.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace micpick::proto {

inline constexpr uint8_t kMagic0 = 0x4D;  // 'M'
inline constexpr uint8_t kMagic1 = 0x50;  // 'P'
inline constexpr uint8_t kVersion = 1;
inline constexpr size_t kHeaderSize = 6;
inline constexpr size_t kCrcSize = 4;
inline constexpr size_t kFrameOverhead = kHeaderSize + kCrcSize;
inline constexpr size_t kMaxPayload = 4096;
inline constexpr size_t kMaxFrame = kMaxPayload + kFrameOverhead;
inline constexpr size_t kAudioHeaderSize = 16;

// {6d696370-6963-4b70-9c6b-1e2f7a4d8b53}
inline constexpr std::array<uint8_t, 16> kServiceUuidBytes = {
    0x6d, 0x69, 0x63, 0x70, 0x69, 0x63, 0x4b, 0x70, 0x9c, 0x6b, 0x1e, 0x2f, 0x7a, 0x4d, 0x8b, 0x53};

enum class MsgType : uint8_t {
    Hello = 0x01,
    HelloAck = 0x02,
    StreamStart = 0x03,
    StreamStartAck = 0x04,
    StreamStop = 0x05,
    Control = 0x06,
    Audio = 0x10,
    Ping = 0x20,
    Pong = 0x21,
    Stats = 0x30,
    Bye = 0x7E,
    Error = 0x7F,
};

enum class Status : uint8_t {
    Ok = 0,
    VersionUnsupported = 1,
    Busy = 2,
    FormatUnsupported = 3,
    BadState = 4,
    Malformed = 5,
};

enum class Codec : uint8_t { Pcm16 = 0, Opus = 1 };

inline constexpr uint32_t kCodecMaskPcm16 = 1u << 0;
inline constexpr uint32_t kCodecMaskOpus = 1u << 1;

// rate_mask bit index <-> sample rate
inline constexpr std::array<uint32_t, 4> kRateTable = {16000, 24000, 44100, 48000};
uint32_t RateToMaskBit(uint32_t sampleRate);  // 0 if unsupported rate
std::vector<uint32_t> RatesFromMask(uint32_t mask);

enum class ControlCommand : uint8_t { StartMic = 1, StopMic = 2, SetProfile = 3 };

struct Hello {
    uint64_t session_id = 0;
    uint32_t codec_mask = 0;
    uint32_t rate_mask = 0;
    std::string device_name;
    std::string app_version;
    bool operator==(const Hello&) const = default;
};
struct HelloAck {
    uint8_t status = 0;
    uint32_t codec_mask = 0;
    uint32_t rate_mask = 0;
    std::string server_name;
    std::string app_version;
    bool operator==(const HelloAck&) const = default;
};
struct StreamStart {
    uint16_t stream_id = 0;
    uint8_t codec = 0;
    uint8_t channels = 1;
    uint32_t sample_rate = 0;
    uint16_t frame_samples = 0;
    uint32_t bitrate = 0;
    uint8_t profile = 0;
    uint8_t source = 0;
    bool operator==(const StreamStart&) const = default;
};
struct StreamStartAck {
    uint16_t stream_id = 0;
    uint8_t status = 0;
    bool operator==(const StreamStartAck&) const = default;
};
struct StreamStop {
    uint16_t stream_id = 0;
    uint8_t reason = 0;
    bool operator==(const StreamStop&) const = default;
};
struct Control {
    uint8_t command = 0;
    uint8_t arg = 0;
    bool operator==(const Control&) const = default;
};
struct Audio {
    uint16_t stream_id = 0;
    uint32_t seq = 0;
    uint64_t capture_time_ns = 0;
    uint16_t sample_count = 0;
    std::vector<uint8_t> data;
    bool operator==(const Audio&) const = default;
};
struct Ping {
    uint32_t ping_id = 0;
    uint64_t t1 = 0;
    bool operator==(const Ping&) const = default;
};
struct Pong {
    uint32_t ping_id = 0;
    uint64_t t1 = 0;
    uint64_t t2 = 0;
    uint64_t t3 = 0;
    bool operator==(const Pong&) const = default;
};
struct Stats {
    uint16_t stream_id = 0;
    uint32_t packets_received = 0;
    uint32_t packets_lost = 0;
    uint32_t bytes_per_sec = 0;
    int32_t latency_us = -1;
    uint32_t rtt_us = 0;
    uint16_t buffer_ms = 0;
    bool operator==(const Stats&) const = default;
};
struct Bye {
    uint8_t reason = 0;
    bool operator==(const Bye&) const = default;
};
struct Error {
    uint16_t code = 0;
    std::string message;
    bool operator==(const Error&) const = default;
};

using Message = std::variant<Hello, HelloAck, StreamStart, StreamStartAck, StreamStop, Control, Audio,
                             Ping, Pong, Stats, Bye, Error>;

MsgType TypeOf(const Message& m);
const char* TypeName(MsgType t);

// CRC-32/ISO-HDLC
uint32_t Crc32(std::span<const uint8_t> data, uint32_t crc = 0);

// Serialises a message into a complete frame (header + payload + CRC).
std::vector<uint8_t> Encode(const Message& m);

// Raw frame as extracted from the stream (CRC already verified).
struct RawFrame {
    uint8_t version = 0;
    uint8_t type = 0;
    std::vector<uint8_t> payload;
};

enum class DecodeError { None, UnknownType, Malformed };

// Decodes a payload of the given type. Unknown type -> UnknownType; short payload -> Malformed.
std::variant<Message, DecodeError> DecodePayload(uint8_t type, std::span<const uint8_t> payload);

// Incremental stream parser implementing the receiver rules of PROTOCOL.md §2.
class FrameReader {
public:
    void Feed(std::span<const uint8_t> bytes);
    // Returns the next complete, CRC-valid frame, or nullopt if more data is needed.
    std::optional<RawFrame> Next();

    uint64_t skipped_bytes() const { return skipped_bytes_; }
    uint64_t crc_errors() const { return crc_errors_; }
    size_t buffered() const { return buf_.size() - pos_; }

private:
    void Compact();
    std::vector<uint8_t> buf_;
    size_t pos_ = 0;
    uint64_t skipped_bytes_ = 0;
    uint64_t crc_errors_ = 0;
};

}  // namespace micpick::proto
