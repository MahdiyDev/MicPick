// Protocol tests: CRC, shared test vectors (byte-exact), stream framing and resync.
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "../src/protocol/micpick_protocol.h"
#include "test_framework.h"

using namespace micpick::proto;
namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> ReadFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

struct Vector {
    std::string name;
    uint8_t type;
    std::map<std::string, std::string> fields;
};

std::vector<Vector> LoadVectors() {
    std::vector<Vector> out;
    std::ifstream f(fs::path(MICPICK_VECTORS_DIR) / "vectors.txt", std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string c;
        while (std::getline(ss, c, '\t')) cols.push_back(c);
        // A trailing empty field (e.g. "app_version=") is still produced by getline.
        Vector v;
        v.name = cols.at(0);
        v.type = static_cast<uint8_t>(std::stoul(cols.at(1), nullptr, 16));
        for (size_t i = 2; i < cols.size(); ++i) {
            auto eq = cols[i].find('=');
            v.fields[cols[i].substr(0, eq)] = cols[i].substr(eq + 1);
        }
        out.push_back(std::move(v));
    }
    return out;
}

uint64_t U(const Vector& v, const char* k) { return std::stoull(v.fields.at(k)); }
std::string S(const Vector& v, const char* k) { return v.fields.at(k); }
std::vector<uint8_t> H(const Vector& v, const char* k) {
    std::string s = v.fields.at(k).substr(4);  // strip "hex:"
    std::vector<uint8_t> b;
    for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back(static_cast<uint8_t>(std::stoul(s.substr(i, 2), nullptr, 16)));
    return b;
}

Message FromVector(const Vector& v) {
    switch (static_cast<MsgType>(v.type)) {
        case MsgType::Hello:
            return Hello{U(v, "session_id"), uint32_t(U(v, "codec_mask")), uint32_t(U(v, "rate_mask")),
                         S(v, "device_name"), S(v, "app_version")};
        case MsgType::HelloAck:
            return HelloAck{uint8_t(U(v, "status")), uint32_t(U(v, "codec_mask")), uint32_t(U(v, "rate_mask")),
                            S(v, "server_name"), S(v, "app_version")};
        case MsgType::StreamStart:
            return StreamStart{uint16_t(U(v, "stream_id")), uint8_t(U(v, "codec")),         uint8_t(U(v, "channels")),
                               uint32_t(U(v, "sample_rate")), uint16_t(U(v, "frame_samples")), uint32_t(U(v, "bitrate")),
                               uint8_t(U(v, "profile")),     uint8_t(U(v, "source"))};
        case MsgType::StreamStartAck: return StreamStartAck{uint16_t(U(v, "stream_id")), uint8_t(U(v, "status"))};
        case MsgType::StreamStop: return StreamStop{uint16_t(U(v, "stream_id")), uint8_t(U(v, "reason"))};
        case MsgType::Control: return Control{uint8_t(U(v, "command")), uint8_t(U(v, "arg"))};
        case MsgType::Audio:
            return Audio{uint16_t(U(v, "stream_id")), uint32_t(U(v, "seq")), U(v, "capture_time_ns"),
                         uint16_t(U(v, "sample_count")), H(v, "data")};
        case MsgType::Ping: return Ping{uint32_t(U(v, "ping_id")), U(v, "t1")};
        case MsgType::Pong: return Pong{uint32_t(U(v, "ping_id")), U(v, "t1"), U(v, "t2"), U(v, "t3")};
        case MsgType::Stats:
            return Stats{uint16_t(U(v, "stream_id")),     uint32_t(U(v, "packets_received")),
                         uint32_t(U(v, "packets_lost")),  uint32_t(U(v, "bytes_per_sec")),
                         int32_t(std::stol(S(v, "latency_us"))), uint32_t(U(v, "rtt_us")),
                         uint16_t(U(v, "buffer_ms"))};
        case MsgType::Bye: return Bye{uint8_t(U(v, "reason"))};
        case MsgType::Error: return Error{uint16_t(U(v, "code")), S(v, "message")};
    }
    throw std::runtime_error("unknown vector type");
}

std::vector<uint8_t> Frame(const Message& m) { return Encode(m); }

}  // namespace

TEST(crc32_check_value) {
    const char* s = "123456789";
    CHECK(Crc32({reinterpret_cast<const uint8_t*>(s), 9}) == 0xCBF43926u);
}

TEST(vectors_encode_byte_exact_and_decode) {
    auto vectors = LoadVectors();
    REQUIRE(vectors.size() >= 13);
    for (auto& v : vectors) {
        auto expected = ReadFile(fs::path(MICPICK_VECTORS_DIR) / (v.name + ".bin"));
        REQUIRE(!expected.empty());
        Message m = FromVector(v);
        auto encoded = Encode(m);
        if (encoded != expected) std::printf("  vector %s: encode mismatch\n", v.name.c_str());
        CHECK(encoded == expected);

        FrameReader r;
        r.Feed(expected);
        auto f = r.Next();
        REQUIRE(f.has_value());
        CHECK(f->version == 1);
        CHECK(f->type == v.type);
        auto d = DecodePayload(f->type, f->payload);
        REQUIRE(std::holds_alternative<Message>(d));
        if (!(std::get<Message>(d) == m)) std::printf("  vector %s: decode mismatch\n", v.name.c_str());
        CHECK(std::get<Message>(d) == m);
        CHECK(!r.Next().has_value());
    }
}

TEST(reader_handles_byte_by_byte_feed) {
    auto a = Frame(Ping{1, 2});
    auto b = Frame(Audio{3, 4, 5, 2, {1, 2, 3, 4}});
    std::vector<uint8_t> all = a;
    all.insert(all.end(), b.begin(), b.end());
    FrameReader r;
    int got = 0;
    for (uint8_t byte : all) {
        r.Feed({&byte, 1});
        while (r.Next()) ++got;
    }
    CHECK(got == 2);
    CHECK(r.skipped_bytes() == 0);
}

TEST(reader_resyncs_after_garbage_and_bad_crc) {
    std::vector<uint8_t> s = {0x00, 0x4D, 0x13, 0x50, 0x4D};  // junk incl. partial magic
    auto bad = Frame(Ping{9, 9});
    bad[8] ^= 0xFF;  // corrupt payload -> CRC mismatch
    auto good = Frame(Bye{1});
    s.insert(s.end(), bad.begin(), bad.end());
    s.insert(s.end(), good.begin(), good.end());
    FrameReader r;
    r.Feed(s);
    auto f = r.Next();
    REQUIRE(f.has_value());
    CHECK(f->type == static_cast<uint8_t>(MsgType::Bye));
    CHECK(r.crc_errors() >= 1);
    CHECK(!r.Next().has_value());
}

TEST(reader_rejects_oversized_length) {
    std::vector<uint8_t> s = {0x4D, 0x50, 0x01, 0x10, 0xFF, 0xFF};  // len 65535 > 4096
    auto good = Frame(Control{1, 0});
    s.insert(s.end(), good.begin(), good.end());
    FrameReader r;
    r.Feed(s);
    auto f = r.Next();
    REQUIRE(f.has_value());
    CHECK(f->type == static_cast<uint8_t>(MsgType::Control));
}

TEST(decode_short_payload_is_malformed_and_extra_bytes_ignored) {
    std::vector<uint8_t> shortPing = {1, 0, 0, 0, 5};  // needs 12 bytes
    auto d = DecodePayload(0x20, shortPing);
    CHECK(std::holds_alternative<DecodeError>(d) && std::get<DecodeError>(d) == DecodeError::Malformed);

    std::vector<uint8_t> longBye = {2, 0xAA, 0xBB};  // reason + future fields
    auto d2 = DecodePayload(0x7E, longBye);
    REQUIRE(std::holds_alternative<Message>(d2));
    CHECK(std::get<Bye>(std::get<Message>(d2)).reason == 2);

    auto d3 = DecodePayload(0x55, {});
    CHECK(std::holds_alternative<DecodeError>(d3) && std::get<DecodeError>(d3) == DecodeError::UnknownType);
}

TEST(max_payload_audio_roundtrip) {
    Audio a{1, 2, 3, 2040, std::vector<uint8_t>(kMaxPayload - kAudioHeaderSize, 0x5A)};
    auto f = Encode(a);
    CHECK(f.size() == kMaxFrame);
    Audio tooBig = a;
    tooBig.data.push_back(0);
    CHECK(Encode(tooBig).empty());
}

TEST(rate_mask_helpers) {
    CHECK(RateToMaskBit(48000) == 8);
    CHECK(RateToMaskBit(22050) == 0);
    auto r = RatesFromMask(0b1010);
    CHECK(r.size() == 2 && r[0] == 24000 && r[1] == 48000);
}

TEST(long_strings_truncated_on_utf8_boundary) {
    std::string name;
    for (int i = 0; i < 200; ++i) name += "\xC3\x9C";  // 400 bytes of 'Ü'
    auto f = Encode(Hello{1, 1, 1, name, ""});
    FrameReader r;
    r.Feed(f);
    auto raw = r.Next();
    REQUIRE(raw.has_value());
    auto d = DecodePayload(raw->type, raw->payload);
    REQUIRE(std::holds_alternative<Message>(d));
    auto& h = std::get<Hello>(std::get<Message>(d));
    CHECK(h.device_name.size() == 254);  // 127 complete 2-byte chars
}
