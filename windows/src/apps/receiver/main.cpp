// micpick-receiver — Phase 2 console receiver.
// Listens for the MicPick Android app over Bluetooth RFCOMM, performs the handshake, measures
// throughput / loss / capture->arrival latency and optionally records each stream to WAV.

#include <winsock2.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

#include "../../audio/wav_writer.h"
#include "../../protocol/micpick_protocol.h"
#include "../../session/clock.h"
#include "../../session/receiver_session.h"
#include "../../transport/bt_rfcomm_server.h"

using namespace micpick;

namespace {

std::atomic<bool> g_quit{false};

BOOL WINAPI CtrlHandler(DWORD) {
    g_quit = true;
    return TRUE;
}

struct Options {
    std::wstring wav_prefix;
    std::wstring csv_path;
    int seconds = 0;
};

void PrintUsage() {
    std::printf(
        "Usage: micpick-receiver [--wav <prefix>] [--csv <file>] [--seconds <n>]\n"
        "  --wav <prefix>   record each received stream to <prefix>_s<streamId>.wav\n"
        "  --csv <file>     append one line of statistics per second\n"
        "  --seconds <n>    exit after n seconds\n"
        "Interactive commands (type + Enter): start | stop | p0 | p1 | p2 | quit\n");
}

bool ParseArgs(int argc, wchar_t** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        auto next = [&]() -> const wchar_t* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (a == L"--wav") {
            auto v = next(); if (!v) return false; o.wav_prefix = v;
        } else if (a == L"--csv") {
            auto v = next(); if (!v) return false; o.csv_path = v;
        } else if (a == L"--seconds") {
            auto v = next(); if (!v) return false; o.seconds = _wtoi(v);
        } else {
            return false;
        }
    }
    return true;
}

std::string Timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[16];
    std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

std::string ComputerName() {
    wchar_t buf[256];
    DWORD n = 256;
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, buf, &n)) return WideToUtf8(buf);
    return "Windows PC";
}

class Recorder {
public:
    explicit Recorder(std::wstring prefix) : prefix_(std::move(prefix)) {}

    void Start(const proto::StreamStart& s) {
        std::lock_guard lk(mu_);
        stream_ = s;
        peak_ = 0;
        if (prefix_.empty()) return;
        std::wstring path = prefix_ + L"_s" + std::to_wstring(s.stream_id) + L".wav";
        if (wav_.Open(path, s.sample_rate, s.channels))
            std::wprintf(L"  recording to %ls\n", path.c_str());
        else
            std::wprintf(L"  cannot open %ls\n", path.c_str());
    }
    void Audio(const proto::Audio& a, uint32_t lost) {
        std::lock_guard lk(mu_);
        if (stream_.codec != static_cast<uint8_t>(proto::Codec::Pcm16)) return;
        // Lost packets are replaced with silence so the recording keeps real-time alignment.
        // Cap: seq comes from the phone; a bogus jump must not write gigabytes of silence.
        if (lost) wav_.WriteSilence(std::min<uint64_t>(uint64_t(lost) * stream_.frame_samples, stream_.sample_rate));
        wav_.WritePcm16(a.data);
        for (size_t i = 0; i + 1 < a.data.size(); i += 2) {
            int v = static_cast<int16_t>(a.data[i] | (a.data[i + 1] << 8));
            v = v < 0 ? -v : v;
            if (v > peak_) peak_ = v;
        }
    }
    void Stop() {
        std::lock_guard lk(mu_);
        wav_.Close();
    }
    double TakePeakDbfs() {
        std::lock_guard lk(mu_);
        int p = peak_;
        peak_ = 0;
        return p > 0 ? 20.0 * std::log10(p / 32768.0) : -120.0;
    }

private:
    std::mutex mu_;
    std::wstring prefix_;
    WavWriter wav_;
    proto::StreamStart stream_;
    int peak_ = 0;
};

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    Options opt;
    if (!ParseArgs(argc, argv, opt)) {
        PrintUsage();
        return 2;
    }
    SetConsoleCtrlHandler(CtrlHandler, TRUE);

    WinsockInit ws;
    if (!ws.ok) {
        std::printf("WSAStartup failed\n");
        return 1;
    }
    std::string radio;
    if (!IsBluetoothRadioAvailable(&radio)) {
        std::printf("No Bluetooth radio found or Bluetooth is turned off.\n");
        return 1;
    }

    BtRfcommServer server;
    std::string err;
    if (!server.Start(&err)) {
        std::printf("Failed to start RFCOMM server: %s\n", err.c_str());
        return 1;
    }
    std::printf("MicPick receiver %s  (protocol v%d)\n", "0.3.0", proto::kVersion);
    std::printf("Bluetooth radio: %s, RFCOMM channel %lu, SDP service registered.\n", radio.c_str(), server.channel());
    std::printf("Waiting for the phone... (pair it in Windows Settings first)\n");
    PrintUsage();

    std::FILE* csv = nullptr;
    if (!opt.csv_path.empty()) {
        bool fresh = GetFileAttributesW(opt.csv_path.c_str()) == INVALID_FILE_ATTRIBUTES;
        _wfopen_s(&csv, opt.csv_path.c_str(), L"a");
        if (csv && fresh)
            std::fprintf(csv,
                         "time,device,sample_rate,frame_samples,window_s,packets,lost,wire_bytes_per_s,"
                         "lat_min_ms,lat_avg_ms,lat_p95_ms,lat_max_ms,rtt_ms,peak_dbfs\n");
    }

    Recorder rec(opt.wav_prefix);
    std::mutex out_mu;

    ReceiverConfig cfg;
    cfg.server_name = ComputerName();
    ReceiverEvents ev;
    ev.on_log = [&](const std::string& s) {
        std::lock_guard lk(out_mu);
        std::printf("[%s] %s\n", Timestamp().c_str(), s.c_str());
    };
    ev.on_stream_start = [&](ReceiverSession&, const proto::StreamStart& s) {
        {
            std::lock_guard lk(out_mu);
            std::printf("[%s] stream %u started: %s %u Hz, %u ch, %u samples/packet (%.1f ms), profile %u, source %s\n",
                        Timestamp().c_str(), s.stream_id, s.codec == 0 ? "PCM16" : "OPUS", s.sample_rate, s.channels,
                        s.frame_samples, 1000.0 * s.frame_samples / s.sample_rate, s.profile,
                        s.source ? "synthetic" : "microphone");
        }
        rec.Start(s);
    };
    ev.on_audio = [&](ReceiverSession&, const proto::Audio& a, uint32_t lost, std::optional<int64_t>) {
        rec.Audio(a, lost);
    };
    ev.on_stream_stop = [&](ReceiverSession&, const proto::StreamStop& s) {
        rec.Stop();
        std::lock_guard lk(out_mu);
        std::printf("[%s] stream %u stopped (reason %u)\n", Timestamp().c_str(), s.stream_id, s.reason);
    };
    ev.on_window = [&](ReceiverSession&, const WindowReport& w, const SessionInfo& info) {
        const double peak = rec.TakePeakDbfs();
        const double rtt = info.clock ? info.clock->rtt_ns / 1e6 : -1;
        std::lock_guard lk(out_mu);
        if (!info.streaming) {
            std::printf("[%s] %s | connected, mic off | rtt %.1f ms\n", Timestamp().c_str(),
                        info.hello.device_name.c_str(), rtt);
            return;
        }
        const double bps = w.seconds > 0 ? w.wire_bytes / w.seconds : 0;
        std::printf("[%s] %s | %u Hz | %6.1f kbit/s | pkts %4llu lost %llu (total %llu/%llu) | peak %6.1f dBFS",
                    Timestamp().c_str(), info.hello.device_name.c_str(), info.stream.sample_rate, bps * 8 / 1000,
                    (unsigned long long)w.packets, (unsigned long long)w.lost, (unsigned long long)info.total_lost,
                    (unsigned long long)info.total_packets, peak);
        if (w.latency)
            std::printf(" | latency min/avg/p95/max %.1f/%.1f/%.1f/%.1f ms", w.latency->min_ns / 1e6,
                        w.latency->avg_ns / 1e6, w.latency->p95_ns / 1e6, w.latency->max_ns / 1e6);
        else
            std::printf(" | latency n/a");
        std::printf(" | rtt %.1f ms\n", rtt);
        if (csv) {
            auto l = w.latency.value_or(LatencySummary{});
            std::fprintf(csv, "%s,\"%s\",%u,%u,%.3f,%llu,%llu,%.0f,%.2f,%.2f,%.2f,%.2f,%.2f,%.1f\n", Timestamp().c_str(),
                         info.hello.device_name.c_str(), info.stream.sample_rate, info.stream.frame_samples, w.seconds,
                         (unsigned long long)w.packets, (unsigned long long)w.lost, bps, l.min_ns / 1e6, l.avg_ns / 1e6,
                         l.p95_ns / 1e6, l.max_ns / 1e6, rtt, peak);
            std::fflush(csv);
        }
    };

    auto mgr = std::make_unique<SessionManager>(cfg, ev);

    std::thread input([&] {
        std::string line;
        while (!g_quit && std::getline(std::cin, line)) {
            if (g_quit) break;
            auto s = mgr->Active();
            proto::Control c;
            if (line == "quit" || line == "q") {
                g_quit = true;
                break;
            } else if (line == "start") {
                c.command = static_cast<uint8_t>(proto::ControlCommand::StartMic);
            } else if (line == "stop") {
                c.command = static_cast<uint8_t>(proto::ControlCommand::StopMic);
            } else if (line.size() == 2 && line[0] == 'p' && line[1] >= '0' && line[1] <= '2') {
                c.command = static_cast<uint8_t>(proto::ControlCommand::SetProfile);
                c.arg = static_cast<uint8_t>(line[1] - '0');
            } else {
                std::lock_guard lk(out_mu);
                std::printf("unknown command: %s\n", line.c_str());
                continue;
            }
            std::lock_guard lk(out_mu);
            if (!s) std::printf("no phone connected\n");
            else if (!s->SendControl(c)) std::printf("send failed\n");
        }
    });
    input.detach();  // std::getline cannot be interrupted portably; the process exits anyway.

    const auto t0 = std::chrono::steady_clock::now();
    while (!g_quit) {
        if (opt.seconds > 0 && std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(opt.seconds)) break;
        if (auto c = server.Accept(250)) mgr->Adopt(std::move(c));
    }
    std::printf("Shutting down...\n");
    g_quit = true;  // input thread stops touching mgr
    mgr.reset();  // sends BYE, joins session threads
    rec.Stop();
    server.Stop();
    if (csv) std::fclose(csv);
    return 0;
}
