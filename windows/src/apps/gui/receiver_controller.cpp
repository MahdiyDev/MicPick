#include "receiver_controller.h"

#include <winsock2.h>
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>

#include "demo_phone.h"

namespace micpick::gui {
namespace {

// shortcut: in "mic + phone audio" the phone audio sits 6 dB under full scale while the mic gets the
// boost (default +12 dB), so speech stays on top; revisit if a per-part volume control is added.
constexpr float kDeviceMixGain = 0.5f;

bool DriverUsable(const VirtualMicStatus& s) {
    return s.state == VirtualMicState::Ready || s.state == VirtualMicState::InUse;
}

std::string Clock() {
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

std::wstring FileStamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    wchar_t b[32];
    std::wcsftime(b, 32, L"%Y%m%d-%H%M%S", &tm);
    return b;
}

}  // namespace

ReceiverController::ReceiverController() = default;
ReceiverController::~ReceiverController() { Stop(); }

void ReceiverController::Log(const std::string& s) {
    std::lock_guard lk(mu_);
    log_.push_back(Clock() + "  " + s);
    while (log_.size() > 100) log_.pop_front();
}

void ReceiverController::Start() {
    wsa_ = std::make_unique<WinsockInit>();
    ReceiverConfig cfg;
    cfg.server_name = ComputerName();
    ReceiverEvents ev;
    ev.on_log = [this](const std::string& s) { Log(s); };
    ev.on_stream_start = [this](ReceiverSession&, const proto::StreamStart& s) { OnStreamStart(s); };
    ev.on_audio = [this](ReceiverSession&, const proto::Audio& a, uint32_t lost, std::optional<int64_t>) {
        OnAudio(a, lost);
    };
    ev.on_stream_stop = [this](ReceiverSession&, const proto::StreamStop&) { OnStreamStop(); };
    ev.on_window = [this](ReceiverSession&, const WindowReport& w, const SessionInfo& i) { OnWindow(w, i); };
    mgr_ = std::make_unique<SessionManager>(cfg, ev);
    accept_thread_ = std::thread([this] { AcceptLoop(); });
}

void ReceiverController::Stop() {
    if (quit_.exchange(true)) return;
    if (accept_thread_.joinable()) accept_thread_.join();
    if (demo_thread_.joinable()) demo_thread_.join();
    mgr_.reset();  // BYE to the phone, joins session threads
    std::lock_guard lk(mu_);
    wav_.Close();
    rec_file_.clear();
}

void ReceiverController::StartDemo() {
    auto [pcEnd, phoneEnd] = CreateMemoryPipe();
    Log("Demo mode: connecting a simulated phone (no Bluetooth involved)");
    mgr_->Adopt(std::move(pcEnd));
    demo_thread_ = std::thread([this, link = std::move(phoneEnd)]() mutable { RunDemoPhone(std::move(link), quit_); });
}

void ReceiverController::AcceptLoop() {
    BtRfcommServer server;
    auto lastRadioCheck = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    auto lastVmicPoll = lastRadioCheck;
    bool radioOk = false;
    std::string lastErr;
    while (!quit_) {
        auto now = std::chrono::steady_clock::now();
        if (now - lastVmicPoll >= std::chrono::milliseconds(500)) {
            lastVmicPoll = now;
            vmic_.Poll();
            if (DriverUsable(vmic_.Status())) cable_.Close();
            else cable_.Poll();
        }
        if (now - lastRadioCheck >= std::chrono::seconds(2)) {
            lastRadioCheck = now;
            std::string radio;
            bool ok = IsBluetoothRadioAvailable(&radio);
            if (!ok && radioOk) {
                Log("Bluetooth turned off");
                if (mgr_) mgr_->StopAll();
                server.Stop();
            }
            radioOk = ok;
            if (!ok) {
                std::lock_guard lk(mu_);
                server_state_ = RxState::BluetoothOff;
                server_detail_ = "Turn on Bluetooth in Windows settings";
            } else if (!server.running()) {
                std::string err;
                if (server.Start(&err)) {
                    Log("Listening on RFCOMM channel " + std::to_string(server.channel()) + " (" + radio + ")");
                    lastErr.clear();
                    std::lock_guard lk(mu_);
                    server_state_ = RxState::Listening;
                    server_detail_ = radio;
                    channel_ = server.channel();
                } else {
                    if (err != lastErr) Log("Cannot start Bluetooth server: " + err);
                    lastErr = err;
                    std::lock_guard lk(mu_);
                    server_state_ = RxState::BluetoothOff;
                    server_detail_ = err;
                }
            }
        }
        if (!server.running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        if (auto c = server.Accept(250)) {
            const uint64_t allowed = allowed_.load();
            if (allowed != 0 && c->PeerAddress() != allowed) {
                Log("Ignored connection from " + c->PeerName() + " (not the selected phone)");
                c->Shutdown();
                continue;
            }
            mgr_->Adopt(std::move(c));
        }
    }
    server.Stop();
}

void ReceiverController::OnStreamStart(const proto::StreamStart& s) {
    static const char* kProfiles[] = {"low latency", "balanced", "high quality"};
    Log("Microphone on: " + std::to_string(s.sample_rate) + " Hz, " +
        (s.profile < 3 ? kProfiles[s.profile] : "custom") +
        (s.source == 1 ? ", test signal" : s.source == 2 ? ", phone audio" : s.source == 3 ? ", mic + phone audio" : ""));
    static const double kTargetMs[] = {50, 80, 120};  // virtual-mic buffer target per profile
    vmic_.StartStream(s.sample_rate, s.profile < 3 ? kTargetMs[s.profile] : 80);
    cable_.StartStream(s.sample_rate, s.profile < 3 ? kTargetMs[s.profile] : 80);
    monitor_.StartStream(s.sample_rate, s.profile < 3 ? kTargetMs[s.profile] : 80);
    std::lock_guard lk(mu_);
    filter_.Reset(s.sample_rate);
    filter_.SetGainDb(s.source == 1 ? 0.0 : boost_db_);  // no boost: the test tone must not hit the limiter
    cur_stream_ = s;
    last_profile_ = s.profile;
    requested_profile_ = -1;  // the phone's stream is now the truth
    win_packets_ = win_lost_ = 0;
    kbps_ = 0;
    latency_.reset();
    wav_.Close();
    rec_file_.clear();
    streaming_ = true;
    if (rec_enabled_) OpenRecordingLocked();
}

void ReceiverController::OpenRecordingLocked() {
    if (rec_folder_.empty() || wav_.is_open()) return;
    CreateDirectoryW(rec_folder_.c_str(), nullptr);
    std::wstring path =
        rec_folder_ + L"\\micpick-" + FileStamp() + L"-s" + std::to_wstring(cur_stream_.stream_id) + L".wav";
    if (wav_.Open(path, cur_stream_.sample_rate, 1)) rec_file_ = path;  // records the mono mix apps receive
}

void ReceiverController::OnAudio(const proto::Audio& a, uint32_t lost) {
    std::lock_guard lk(mu_);
    if (cur_stream_.codec != static_cast<uint8_t>(proto::Codec::Pcm16)) return;
    std::vector<int16_t> raw(a.data.size() / 2);
    std::memcpy(raw.data(), a.data.data(), raw.size() * 2);
    // Voice processing (rumble filter + boost) is for the microphone only; phone audio passes untouched.
    SplitPhoneAudio(raw.data(), raw.size(), cur_stream_.channels, cur_stream_.source, mic_, dev_);
    filter_.Process(mic_.data(), mic_.size());
    MixParts(mic_, dev_, mic_.empty() ? 1.0f : kDeviceMixGain, out_);
    const std::vector<int16_t>& pcm = out_;

    // Lock order is always mu_ -> sink lock (the sink never takes mu_).
    if (DriverUsable(vmic_.Status())) vmic_.Push(pcm.data(), pcm.size(), size_t(lost) * a.sample_count);
    else cable_.Push(pcm.data(), pcm.size(), size_t(lost) * a.sample_count);
    if (monitor_mode_ != Monitor::Off) {
        // A part the stream does not carry (e.g. "phone" while only the mic is sent) is heard as silence.
        static const std::vector<int16_t> kNone;
        if (monitor_mode_ == Monitor::Both) mon_ = pcm;
        else MixParts(monitor_mode_ == Monitor::Mic ? mic_ : kNone, monitor_mode_ == Monitor::Phone ? dev_ : kNone, 1.0f, mon_);
        mon_.resize(pcm.size(), 0);
        monitor_.Push(mon_.data(), mon_.size(), size_t(lost) * a.sample_count);
    }
    if (wav_.is_open()) {
        // Cap: seq comes from the phone; a bogus jump must not write gigabytes of silence.
        if (lost) wav_.WriteSilence(std::min<uint64_t>(uint64_t(lost) * cur_stream_.frame_samples, cur_stream_.sample_rate));
        wav_.WritePcm16({reinterpret_cast<const uint8_t*>(pcm.data()), pcm.size() * 2});
    }
    for (int16_t s : pcm) {
        int v = s;
        sum_sq_ += double(v) * v;
        v = v < 0 ? -v : v;
        if (v > peak_) peak_ = v;
    }
    level_samples_ += pcm.size();
}
void ReceiverController::OnStreamStop() {
    Log("Microphone off");
    std::lock_guard lk(mu_);
    streaming_ = false;
    wav_.Close();
    rec_file_.clear();
    kbps_ = 0;
    latency_.reset();
}

void ReceiverController::OnWindow(const WindowReport& w, const SessionInfo& info) {
    std::lock_guard lk(mu_);
    if (!info.streaming) return;
    kbps_ = w.seconds > 0 ? w.wire_bytes * 8.0 / w.seconds / 1000.0 : 0;
    win_packets_ = w.packets;
    win_lost_ = w.lost;
    if (w.latency) latency_ = w.latency;
}

std::optional<std::pair<float, float>> ReceiverController::TakeLevel() {
    std::lock_guard lk(mu_);
    if (level_samples_ == 0) return std::nullopt;
    auto db = [](double v) { return v <= 0 ? -90.f : std::max(-90.f, float(20.0 * std::log10(v / 32768.0))); };
    std::pair<float, float> r{db(peak_), db(std::sqrt(sum_sq_ / double(level_samples_)))};
    peak_ = 0;
    sum_sq_ = 0;
    level_samples_ = 0;
    return r;
}

UiSnapshot ReceiverController::Snapshot() const {
    UiSnapshot s;
    std::shared_ptr<ReceiverSession> active = mgr_ ? mgr_->Active() : nullptr;
    std::optional<SessionInfo> info;
    if (active) info = active->Info();

    std::lock_guard lk(mu_);
    s.state = server_state_;
    s.status_detail = server_detail_;
    s.channel = channel_;
    s.selected_profile = requested_profile_ >= 0 ? requested_profile_ : last_profile_;
    s.log = log_;
    s.recording_enabled = rec_enabled_;
    s.recording_file = rec_file_;
    s.vmic = vmic_.Status();
    s.cable = cable_.Status();
    if (info) {
        s.state = info->streaming ? RxState::Streaming : RxState::Connected;
        s.phone_name = info->hello.device_name;
        s.phone_app_version = info->hello.app_version;
        s.phone_address = active->peer_address();
        s.stream = info->stream;
        s.total_packets = info->total_packets;
        s.total_lost = info->total_lost;
        if (info->clock) s.rtt_ms = info->clock->rtt_ns / 1e6;
        if (info->streaming) {
            s.kbps = kbps_;
            s.window_packets = win_packets_;
            s.window_lost = win_lost_;
            s.latency = latency_;
        }
    }
    return s;
}

bool ReceiverController::SendControl(proto::ControlCommand cmd, uint8_t arg) {
    auto s = mgr_ ? mgr_->Active() : nullptr;
    const bool sent = s && s->SendControl(proto::Control{static_cast<uint8_t>(cmd), arg});
    // With the mic off the phone only stores the profile (no stream to confirm it), so remember it here.
    if (sent && cmd == proto::ControlCommand::SetProfile) {
        std::lock_guard lk(mu_);
        requested_profile_ = arg;
    }
    return sent;
}

void ReceiverController::SetAllowedDevice(uint64_t address) {
    allowed_ = address;
    auto s = mgr_ ? mgr_->Active() : nullptr;
    if (s && address != 0 && s->peer_address() != address) s->RequestStop(0);
}

void ReceiverController::SetMicBoostDb(double db) {
    std::lock_guard lk(mu_);
    boost_db_ = db;
    if (!(streaming_ && cur_stream_.source == 1)) filter_.SetGainDb(db);
}

void ReceiverController::SetMonitor(Monitor m) {
    {
        std::lock_guard lk(mu_);
        if (m == monitor_mode_) return;
        monitor_mode_ = m;
    }
    static const char* kNames[] = {"off", "microphone", "phone audio", "microphone + phone audio"};
    Log(std::string("Listen on this PC: ") + kNames[int(m)] + (m == Monitor::Off ? "" : " (use headphones to avoid echo)"));
    if (m == Monitor::Off) monitor_.Close();
}

void ReceiverController::SetVoiceFilter(bool on) {
    std::lock_guard lk(mu_);
    filter_.SetEnabled(on);
}

void ReceiverController::SetRecording(bool on, const std::wstring& folder) {
    std::lock_guard lk(mu_);
    rec_enabled_ = on;
    rec_folder_ = folder;
    if (on && streaming_) OpenRecordingLocked();  // start mid-stream
    if (!on) {
        wav_.Close();
        rec_file_.clear();
    }
}

}  // namespace micpick::gui
