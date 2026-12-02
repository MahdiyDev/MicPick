// Background receiver used by the GUI: keeps the RFCOMM server alive (restarting it when the
// Bluetooth radio comes back), runs sessions, records WAV and exposes a thread-safe snapshot.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "../../audio/channel_mix.h"
#include "../../audio/wasapi_sink.h"
#include "../../audio/virtual_mic_sink.h"
#include "../../audio/voice_filter.h"
#include "../../audio/wav_writer.h"
#include "../../protocol/micpick_protocol.h"
#include "../../session/receiver_session.h"
#include "../../transport/bt_rfcomm_server.h"

namespace micpick::gui {

enum class RxState { Starting, BluetoothOff, Listening, Connected, Streaming };

struct UiSnapshot {
    RxState state = RxState::Starting;
    std::string status_detail;  // e.g. radio name / error text
    unsigned long channel = 0;

    std::string phone_name;
    uint64_t phone_address = 0;
    std::string phone_app_version;

    proto::StreamStart stream;     // valid when state == Streaming
    int selected_profile = -1;     // profile to highlight: requested by the PC, else the stream's

    double kbps = 0;
    uint64_t window_packets = 0, window_lost = 0;
    uint64_t total_packets = 0, total_lost = 0;
    std::optional<LatencySummary> latency;
    std::optional<double> rtt_ms;

    bool recording_enabled = false;
    std::wstring recording_file;  // non-empty while a file is open

    VirtualMicStatus vmic;   // MicPick driver
    VirtualMicStatus cable;  // VB-CABLE fallback (used while the driver cannot be opened)

    std::deque<std::string> log;  // newest last
};

class ReceiverController {
public:
    ReceiverController();
    ~ReceiverController();

    void Start();
    void Stop();
    // Test mode: connects a simulated phone over an in-memory link (no Bluetooth needed).
    void StartDemo();

    UiSnapshot Snapshot() const;
    // Peak/RMS (dBFS) of audio received since the previous call; nullopt if none arrived.
    std::optional<std::pair<float, float>> TakeLevel();

    bool SendControl(proto::ControlCommand cmd, uint8_t arg = 0);
    void SetAllowedDevice(uint64_t address);  // 0 = any paired phone
    void SetRecording(bool on, const std::wstring& folder);
    void SetVoiceFilter(bool on);  // 80 Hz high-pass on received audio
    void SetMicBoostDb(double db); // make-up gain with soft limiter
    void SetMonitor(Monitor m);    // play the phone to this PC's default speakers/headphones

private:
    void AcceptLoop();
    void Log(const std::string& s);
    void OnStreamStart(const proto::StreamStart& s);
    void OnAudio(const proto::Audio& a, uint32_t lost);
    void OnStreamStop();
    void OnWindow(const WindowReport& w, const SessionInfo& info);
    void OpenRecordingLocked();

    std::atomic<bool> quit_{false};
    std::thread accept_thread_;
    std::thread demo_thread_;
    std::unique_ptr<WinsockInit> wsa_;
    std::unique_ptr<SessionManager> mgr_;
    std::atomic<uint64_t> allowed_{0};
    VirtualMicSink vmic_;  // internally synchronised
    WasapiSink cable_{L"CABLE Input"};  // fallback when the MicPick driver is unavailable (e.g. Secure Boot)
    WasapiSink monitor_{nullptr};       // default output device

    mutable std::mutex mu_;  // guards everything below
    RxState server_state_ = RxState::Starting;
    std::string server_detail_;
    unsigned long channel_ = 0;
    int last_profile_ = -1;
    int requested_profile_ = -1;  // set by the PC UI until the phone starts a stream with it
    double kbps_ = 0;
    uint64_t win_packets_ = 0, win_lost_ = 0;
    std::optional<LatencySummary> latency_;
    std::deque<std::string> log_;

    // audio level accumulation
    int peak_ = 0;
    double sum_sq_ = 0;
    uint64_t level_samples_ = 0;

    // recording
    bool rec_enabled_ = false;
    std::wstring rec_folder_;
    std::wstring rec_file_;
    WavWriter wav_;
    proto::StreamStart cur_stream_;
    VoiceFilter filter_;
    double boost_db_ = 0;
    Monitor monitor_mode_ = Monitor::Off;
    std::vector<int16_t> mic_, dev_, out_, mon_;  // per-packet scratch
    bool streaming_ = false;
};

}  // namespace micpick::gui
