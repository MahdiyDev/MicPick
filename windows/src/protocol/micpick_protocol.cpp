#include "micpick_protocol.h"

#include <cstring>
#include <type_traits>

namespace micpick::proto {
namespace {

constexpr std::array<uint32_t, 256> MakeCrcTable() {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        t[i] = c;
    }
    return t;
}
constexpr auto kCrcTable = MakeCrcTable();

class Writer {
public:
    explicit Writer(std::vector<uint8_t>& out) : out_(out) {}
    void U8(uint8_t v) { out_.push_back(v); }
    void U16(uint16_t v) { Le(v); }
    void U32(uint32_t v) { Le(v); }
    void I32(int32_t v) { Le(static_cast<uint32_t>(v)); }
    void U64(uint64_t v) { Le(v); }
    void Str(const std::string& s) {
        // Strings longer than 255 bytes are truncated at a UTF-8 boundary.
        size_t n = s.size() > 255 ? 255 : s.size();
        while (n > 0 && n < s.size() && (static_cast<uint8_t>(s[n]) & 0xC0) == 0x80) --n;
        U8(static_cast<uint8_t>(n));
        out_.insert(out_.end(), s.begin(), s.begin() + static_cast<ptrdiff_t>(n));
    }
    void Bytes(std::span<const uint8_t> b) { out_.insert(out_.end(), b.begin(), b.end()); }

private:
    template <typename T>
    void Le(T v) {
        for (size_t i = 0; i < sizeof(T); ++i) out_.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    std::vector<uint8_t>& out_;
};

class Reader {
public:
    explicit Reader(std::span<const uint8_t> in) : in_(in) {}
    bool ok() const { return ok_; }
    uint8_t U8() { return static_cast<uint8_t>(Le<uint8_t>()); }
    uint16_t U16() { return Le<uint16_t>(); }
    uint32_t U32() { return Le<uint32_t>(); }
    int32_t I32() { return static_cast<int32_t>(Le<uint32_t>()); }
    uint64_t U64() { return Le<uint64_t>(); }
    std::string Str() {
        uint8_t n = U8();
        if (!Need(n)) return {};
        std::string s(reinterpret_cast<const char*>(in_.data() + pos_), n);
        pos_ += n;
        return s;
    }
    std::vector<uint8_t> Rest() {
        std::vector<uint8_t> v(in_.begin() + static_cast<ptrdiff_t>(pos_), in_.end());
        pos_ = in_.size();
        return v;
    }

private:
    bool Need(size_t n) {
        if (!ok_ || in_.size() - pos_ < n) {
            ok_ = false;
            return false;
        }
        return true;
    }
    template <typename T>
    T Le() {
        if (!Need(sizeof(T))) return 0;
        T v = 0;
        for (size_t i = 0; i < sizeof(T); ++i) v |= static_cast<T>(static_cast<T>(in_[pos_ + i]) << (8 * i));
        pos_ += sizeof(T);
        return v;
    }
    std::span<const uint8_t> in_;
    size_t pos_ = 0;
    bool ok_ = true;
};

void WritePayload(Writer& w, const Message& m) {
    std::visit(
        [&](const auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, Hello>) {
                w.U64(v.session_id); w.U32(v.codec_mask); w.U32(v.rate_mask);
                w.Str(v.device_name); w.Str(v.app_version);
            } else if constexpr (std::is_same_v<T, HelloAck>) {
                w.U8(v.status); w.U32(v.codec_mask); w.U32(v.rate_mask);
                w.Str(v.server_name); w.Str(v.app_version);
            } else if constexpr (std::is_same_v<T, StreamStart>) {
                w.U16(v.stream_id); w.U8(v.codec); w.U8(v.channels); w.U32(v.sample_rate);
                w.U16(v.frame_samples); w.U32(v.bitrate); w.U8(v.profile); w.U8(v.source);
            } else if constexpr (std::is_same_v<T, StreamStartAck>) {
                w.U16(v.stream_id); w.U8(v.status);
            } else if constexpr (std::is_same_v<T, StreamStop>) {
                w.U16(v.stream_id); w.U8(v.reason);
            } else if constexpr (std::is_same_v<T, Control>) {
                w.U8(v.command); w.U8(v.arg);
            } else if constexpr (std::is_same_v<T, Audio>) {
                w.U16(v.stream_id); w.U32(v.seq); w.U64(v.capture_time_ns); w.U16(v.sample_count);
                w.Bytes(v.data);
            } else if constexpr (std::is_same_v<T, Ping>) {
                w.U32(v.ping_id); w.U64(v.t1);
            } else if constexpr (std::is_same_v<T, Pong>) {
                w.U32(v.ping_id); w.U64(v.t1); w.U64(v.t2); w.U64(v.t3);
            } else if constexpr (std::is_same_v<T, Stats>) {
                w.U16(v.stream_id); w.U32(v.packets_received); w.U32(v.packets_lost);
                w.U32(v.bytes_per_sec); w.I32(v.latency_us); w.U32(v.rtt_us); w.U16(v.buffer_ms);
            } else if constexpr (std::is_same_v<T, Bye>) {
                w.U8(v.reason);
            } else if constexpr (std::is_same_v<T, Error>) {
                w.U16(v.code); w.Str(v.message);
            }
        },
        m);
}

}  // namespace

uint32_t RateToMaskBit(uint32_t sampleRate) {
    for (size_t i = 0; i < kRateTable.size(); ++i)
        if (kRateTable[i] == sampleRate) return 1u << i;
    return 0;
}

std::vector<uint32_t> RatesFromMask(uint32_t mask) {
    std::vector<uint32_t> r;
    for (size_t i = 0; i < kRateTable.size(); ++i)
        if (mask & (1u << i)) r.push_back(kRateTable[i]);
    return r;
}

MsgType TypeOf(const Message& m) {
    static constexpr MsgType kTypes[] = {MsgType::Hello,      MsgType::HelloAck,       MsgType::StreamStart,
                                         MsgType::StreamStartAck, MsgType::StreamStop, MsgType::Control,
                                         MsgType::Audio,      MsgType::Ping,           MsgType::Pong,
                                         MsgType::Stats,      MsgType::Bye,            MsgType::Error};
    static_assert(std::size(kTypes) == std::variant_size_v<Message>);
    return kTypes[m.index()];
}

const char* TypeName(MsgType t) {
    switch (t) {
        case MsgType::Hello: return "HELLO";
        case MsgType::HelloAck: return "HELLO_ACK";
        case MsgType::StreamStart: return "STREAM_START";
        case MsgType::StreamStartAck: return "STREAM_START_ACK";
        case MsgType::StreamStop: return "STREAM_STOP";
        case MsgType::Control: return "CONTROL";
        case MsgType::Audio: return "AUDIO";
        case MsgType::Ping: return "PING";
        case MsgType::Pong: return "PONG";
        case MsgType::Stats: return "STATS";
        case MsgType::Bye: return "BYE";
        case MsgType::Error: return "ERROR";
    }
    return "UNKNOWN";
}

uint32_t Crc32(std::span<const uint8_t> data, uint32_t crc) {
    crc = ~crc;
    for (uint8_t b : data) crc = kCrcTable[(crc ^ b) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

std::vector<uint8_t> Encode(const Message& m) {
    std::vector<uint8_t> out;
    out.reserve(64);
    out.insert(out.end(), {kMagic0, kMagic1, kVersion, static_cast<uint8_t>(TypeOf(m)), 0, 0});
    Writer w(out);
    WritePayload(w, m);
    size_t payloadLen = out.size() - kHeaderSize;
    if (payloadLen > kMaxPayload) return {};  // caller error; never put on the wire
    out[4] = static_cast<uint8_t>(payloadLen);
    out[5] = static_cast<uint8_t>(payloadLen >> 8);
    w.U32(Crc32(out));
    return out;
}

std::variant<Message, DecodeError> DecodePayload(uint8_t type, std::span<const uint8_t> p) {
    Reader r(p);
    Message m;
    switch (static_cast<MsgType>(type)) {
        case MsgType::Hello: {
            Hello v; v.session_id = r.U64(); v.codec_mask = r.U32(); v.rate_mask = r.U32();
            v.device_name = r.Str(); v.app_version = r.Str(); m = std::move(v); break;
        }
        case MsgType::HelloAck: {
            HelloAck v; v.status = r.U8(); v.codec_mask = r.U32(); v.rate_mask = r.U32();
            v.server_name = r.Str(); v.app_version = r.Str(); m = std::move(v); break;
        }
        case MsgType::StreamStart: {
            StreamStart v; v.stream_id = r.U16(); v.codec = r.U8(); v.channels = r.U8();
            v.sample_rate = r.U32(); v.frame_samples = r.U16(); v.bitrate = r.U32();
            v.profile = r.U8(); v.source = r.U8(); m = v; break;
        }
        case MsgType::StreamStartAck: { StreamStartAck v; v.stream_id = r.U16(); v.status = r.U8(); m = v; break; }
        case MsgType::StreamStop: { StreamStop v; v.stream_id = r.U16(); v.reason = r.U8(); m = v; break; }
        case MsgType::Control: { Control v; v.command = r.U8(); v.arg = r.U8(); m = v; break; }
        case MsgType::Audio: {
            Audio v; v.stream_id = r.U16(); v.seq = r.U32(); v.capture_time_ns = r.U64();
            v.sample_count = r.U16();
            if (r.ok()) v.data = r.Rest();
            m = std::move(v); break;
        }
        case MsgType::Ping: { Ping v; v.ping_id = r.U32(); v.t1 = r.U64(); m = v; break; }
        case MsgType::Pong: {
            Pong v; v.ping_id = r.U32(); v.t1 = r.U64(); v.t2 = r.U64(); v.t3 = r.U64(); m = v; break;
        }
        case MsgType::Stats: {
            Stats v; v.stream_id = r.U16(); v.packets_received = r.U32(); v.packets_lost = r.U32();
            v.bytes_per_sec = r.U32(); v.latency_us = r.I32(); v.rtt_us = r.U32(); v.buffer_ms = r.U16();
            m = v; break;
        }
        case MsgType::Bye: { Bye v; v.reason = r.U8(); m = v; break; }
        case MsgType::Error: { Error v; v.code = r.U16(); v.message = r.Str(); m = std::move(v); break; }
        default: return DecodeError::UnknownType;
    }
    if (!r.ok()) return DecodeError::Malformed;
    return m;
}

void FrameReader::Feed(std::span<const uint8_t> bytes) {
    Compact();
    buf_.insert(buf_.end(), bytes.begin(), bytes.end());
}

void FrameReader::Compact() {
    if (pos_ > 0 && (pos_ >= 8192 || pos_ * 2 >= buf_.size())) {
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<ptrdiff_t>(pos_));
        pos_ = 0;
    }
}

std::optional<RawFrame> FrameReader::Next() {
    for (;;) {
        // 1. Find magic.
        while (buffered() >= 2 && !(buf_[pos_] == kMagic0 && buf_[pos_ + 1] == kMagic1)) {
            ++pos_;
            ++skipped_bytes_;
        }
        if (buffered() < kHeaderSize) return std::nullopt;
        const uint8_t* h = buf_.data() + pos_;
        size_t len = static_cast<size_t>(h[4]) | (static_cast<size_t>(h[5]) << 8);
        // 2. Bogus length -> resync.
        if (len > kMaxPayload) {
            ++pos_;
            ++skipped_bytes_;
            continue;
        }
        // 3. Wait for the full frame, then check the CRC.
        size_t total = kHeaderSize + len + kCrcSize;
        if (buffered() < total) return std::nullopt;
        uint32_t want = static_cast<uint32_t>(h[kHeaderSize + len]) |
                        (static_cast<uint32_t>(h[kHeaderSize + len + 1]) << 8) |
                        (static_cast<uint32_t>(h[kHeaderSize + len + 2]) << 16) |
                        (static_cast<uint32_t>(h[kHeaderSize + len + 3]) << 24);
        if (Crc32({h, kHeaderSize + len}) != want) {
            ++crc_errors_;
            ++pos_;
            ++skipped_bytes_;
            continue;
        }
        RawFrame f;
        f.version = h[2];
        f.type = h[3];
        f.payload.assign(h + kHeaderSize, h + kHeaderSize + len);
        pos_ += total;
        return f;
    }
}

}  // namespace micpick::proto
