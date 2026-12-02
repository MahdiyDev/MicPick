#include "main_window.h"

#include <dwmapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <format>

#include "app_icon.h"
#include "i18n.h"

using Microsoft::WRL::ComPtr;

namespace micpick::gui {
namespace {

// ---- palette ----------------------------------------------------------------------------
D2D1_COLOR_F Rgb(uint32_t rgb, float a = 1.0f) { return D2D1::ColorF(rgb, a); }
const D2D1_COLOR_F kBg = Rgb(0x0F1115);
const D2D1_COLOR_F kCard = Rgb(0x181B21);
const D2D1_COLOR_F kCardBorder = Rgb(0x262A33);
const D2D1_COLOR_F kSurface = Rgb(0x21252D);
const D2D1_COLOR_F kSurfaceHover = Rgb(0x2A2F38);
const D2D1_COLOR_F kText = Rgb(0xECEEF1);
const D2D1_COLOR_F kSub = Rgb(0x9097A3);
const D2D1_COLOR_F kFaint = Rgb(0x5C6370);
const D2D1_COLOR_F kAccent = Rgb(0x4F8CFF);
const D2D1_COLOR_F kGreen = Rgb(0x34C77B);
const D2D1_COLOR_F kAmber = Rgb(0xF5B23D);
const D2D1_COLOR_F kRed = Rgb(0xFF5A5F);
const D2D1_COLOR_F kGray = Rgb(0x7A818C);

D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) { return {c.r, c.g, c.b, a}; }
D2D1_COLOR_F Lighten(D2D1_COLOR_F c, float k) {
    return {c.r + (1 - c.r) * k, c.g + (1 - c.g) * k, c.b + (1 - c.b) * k, c.a};
}

constexpr float kPad = 18.0f;
constexpr float kGap = 12.0f;
constexpr float kRadius = 14.0f;

std::wstring W(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

const wchar_t* ProfileName(int p) {
    switch (p) {
        case 0: return Tr(Str::ProfileLow);
        case 1: return Tr(Str::ProfileBalanced);
        case 2: return Tr(Str::ProfileHigh);
    }
    return L"";
}

// Menu command ids
enum : UINT {
    kCmdRecord = 1,
    kCmdOpenFolder,
    kCmdCloseToTray,
    kCmdBtSettings,
    kCmdAbout,
    kCmdExit,
    kCmdShow,
    kCmdToggleMic,
    kCmdVoiceFilter,
    kCmdTutorial,
    kCmdLangBase = 400,  // + language pref 0..3
    kCmdBoostBase = 300,  // + dB value
    kCmdAnyDevice = 100,
    kCmdPairNew = 101,
    kCmdDeviceBase = 200,
};

// First-run tutorial. Target = control left uncovered and outlined; action = "Open Bluetooth settings".
enum TutTarget { kTNone, kTHero, kTMic, kTVmic };
struct TutStep {
    Str title, text;
    TutTarget target;
    bool action;
};
constexpr TutStep kTut[] = {
    {Str::TutWelcomeT, Str::TutWelcomeX, kTNone, false},
    {Str::TutBtT, Str::TutBtX, kTHero, true},
    {Str::TutPairT, Str::TutPairX, kTNone, true},
    {Str::TutPhoneT, Str::TutPhoneX, kTHero, false},
    {Str::TutMicT, Str::TutMicX, kTMic, false},
    {Str::TutVmicT, Str::TutVmicX, kTVmic, false},
};
constexpr int kTutCount = int(std::size(kTut));

// Why the virtual-mic driver is not available: the test-signed driver cannot load under Secure Boot
// or without test mode; otherwise it is simply not installed.
// shortcut: assumes the test-signed driver, switch to "not installed" only once a Microsoft-signed driver ships.
Str DriverBlockedReason() {
    static const Str reason = [] {
        DWORD sb = 0, sz = sizeof sb;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",
                         L"UEFISecureBootEnabled", RRF_RT_REG_DWORD, nullptr, &sb, &sz) == ERROR_SUCCESS && sb)
            return Str::VmSecureBoot;
        wchar_t opts[1024] = {};
        DWORD osz = sizeof opts;
        RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", L"SystemStartOptions", RRF_RT_REG_SZ,
                     nullptr, opts, &osz);
        _wcsupr_s(opts);
        return wcsstr(opts, L"TESTSIGNING") ? Str::VmNotInstalled : Str::VmTestMode;
    }();
    return reason;
}

const wchar_t* kRegKey = L"Software\\MicPick";

DWORD RegGetDword(const wchar_t* name, DWORD def) {
    DWORD v = 0, sz = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, kRegKey, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : def;
}
uint64_t RegGetQword(const wchar_t* name, uint64_t def) {
    uint64_t v = 0;
    DWORD sz = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, kRegKey, name, RRF_RT_REG_QWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : def;
}
void RegSetDword(const wchar_t* name, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, name, REG_DWORD, &v, sizeof v);
}
void RegSetQword(const wchar_t* name, uint64_t v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, name, REG_QWORD, &v, sizeof v);
}

}  // namespace

// ---- settings ------------------------------------------------------------------------------

void AppSettings::Load() {
    allowed_device = RegGetQword(L"AllowedDevice", 0);
    record = RegGetDword(L"Record", 0) != 0;
    close_to_tray = RegGetDword(L"CloseToTray", 1) != 0;
    tray_hint_shown = RegGetDword(L"TrayHintShown", 0) != 0;
    voice_filter = RegGetDword(L"VoiceFilter", 1) != 0;
    mic_boost_db = int(std::min<DWORD>(RegGetDword(L"MicBoostDb", 12), 24));
    tutorial_done = RegGetDword(L"TutorialDone", 0) != 0;
    language = int(std::min<DWORD>(RegGetDword(L"Language", 0), 3));
    monitor = int(std::min<DWORD>(RegGetDword(L"Monitor", 0), 3));
}

void AppSettings::Save() const {
    RegSetQword(L"AllowedDevice", allowed_device);
    RegSetDword(L"Record", record);
    RegSetDword(L"CloseToTray", close_to_tray);
    RegSetDword(L"TrayHintShown", tray_hint_shown);
    RegSetDword(L"VoiceFilter", voice_filter);
    RegSetDword(L"MicBoostDb", DWORD(mic_boost_db));
    RegSetDword(L"TutorialDone", tutorial_done);
    RegSetDword(L"Language", DWORD(language));
    RegSetDword(L"Monitor", DWORD(monitor));
}

// ---- window setup ----------------------------------------------------------------------------

bool MainWindow::Create(HINSTANCE inst, bool start_hidden, bool demo) {
    inst_ = inst;
    start_tick_ = GetTickCount64();
    settings_.Load();
    SetLanguagePref(settings_.language);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dw_.GetAddressOf()))))
        return false;
    auto fmt = [&](ComPtr<IDWriteTextFormat>& f, const wchar_t* family, float size, DWRITE_FONT_WEIGHT w) {
        dw_->CreateTextFormat(family, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us",
                              f.GetAddressOf());
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        ComPtr<IDWriteInlineObject> ellipsis;
        dw_->CreateEllipsisTrimmingSign(f.Get(), ellipsis.GetAddressOf());
        f->SetTrimming(&trim, ellipsis.Get());
    };
    fmt(f_title_, L"Segoe UI", 19.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    fmt(f_h1_, L"Segoe UI", 21.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    fmt(f_body_, L"Segoe UI", 13.5f, DWRITE_FONT_WEIGHT_NORMAL);
    fmt(f_small_, L"Segoe UI", 11.5f, DWRITE_FONT_WEIGHT_NORMAL);
    fmt(f_label_, L"Segoe UI", 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    fmt(f_value_, L"Segoe UI", 20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    fmt(f_button_, L"Segoe UI", 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    fmt(f_icon_, L"Segoe MDL2 Assets", 16.0f, DWRITE_FONT_WEIGHT_NORMAL);
    dw_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                          DWRITE_FONT_STRETCH_NORMAL, 13.5f, L"en-us", f_wrap_.GetAddressOf());
    if (!settings_.tutorial_done) tut_ = 0;

    app_icon_big_ = CreateMicIcon(GetSystemMetrics(SM_CXICON), RGB(0x4F, 0x8C, 0xFF));
    app_icon_small_ = CreateMicIcon(GetSystemMetrics(SM_CXSMICON), RGB(0x4F, 0x8C, 0xFF));
    const int traySize = GetSystemMetrics(SM_CXSMICON);
    tray_icons_[0] = CreateMicIcon(traySize, RGB(0x6B, 0x72, 0x7D));  // waiting
    tray_icons_[1] = CreateMicIcon(traySize, RGB(0x2E, 0xB8, 0x6E));  // connected
    tray_icons_[2] = CreateMicIcon(traySize, RGB(0xF0, 0x47, 0x4D));  // live
    tray_icons_[3] = CreateMicIcon(traySize, RGB(0x45, 0x49, 0x50));  // bluetooth off

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = app_icon_big_;
    wc.hIconSm = app_icon_small_;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(0x0F, 0x11, 0x15));
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) return false;

    // Initial size: 480 x 780 DIPs, clamped to the work area.
    const UINT sysDpi = GetDpiForSystem();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = MulDiv(480, sysDpi, 96), h = MulDiv(836, sysDpi, 96);
    h = std::min<int>(h, (work.bottom - work.top) - MulDiv(24, sysDpi, 96));
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    hwnd_ = CreateWindowExW(0, kClassName, L"MicPick", WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr, inst, this);
    if (!hwnd_) return false;

    // Dark, seamless title bar on Windows 11 (ignored where unsupported).
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
    COLORREF caption = RGB(0x0F, 0x11, 0x15);
    DwmSetWindowAttribute(hwnd_, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof caption);
    DWORD corner = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof corner);

    taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
    UpdateTray(true);

    ctl_.SetAllowedDevice(settings_.allowed_device);
    ctl_.SetMonitor(Monitor(settings_.monitor));
    ctl_.SetRecording(settings_.record, RecordingFolder());
    ctl_.SetVoiceFilter(settings_.voice_filter);
    ctl_.SetMicBoostDb(settings_.mic_boost_db);
    ctl_.Start();
    if (demo) ctl_.StartDemo();

    if (!start_hidden) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }
    SetTimer(hwnd_, 1, 33, nullptr);
    return true;
}

int MainWindow::Run() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}

LRESULT CALLBACK MainWindow::WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    MainWindow* self = nullptr;
    if (m == WM_NCCREATE) {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = h;
        self->dpi_ = float(GetDpiForWindow(h));
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    return self ? self->Handle(m, w, l) : DefWindowProcW(h, m, w, l);
}

LRESULT MainWindow::Handle(UINT m, WPARAM w, LPARAM l) {
    if (m == taskbar_created_ && taskbar_created_ != 0) {  // Explorer restarted
        tray_added_ = false;
        UpdateTray(true);
        return 0;
    }
    switch (m) {
        case WM_TIMER:
            Tick();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            Paint();
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (rt_) rt_->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l)));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED: {
            dpi_ = float(HIWORD(w));
            if (rt_) rt_->SetDpi(dpi_, dpi_);
            auto* r = reinterpret_cast<RECT*>(l);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mm = reinterpret_cast<MINMAXINFO*>(l);
            const UINT d = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
            mm->ptMinTrackSize = {MulDiv(420, d, 96), MulDiv(686, d, 96)};
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&t);
                tracking_mouse_ = true;
            }
            int h = HitTest(Dip(GET_X_LPARAM(l)), Dip(GET_Y_LPARAM(l)));
            if (h != hover_) {
                hover_ = h;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            hover_ = kNone;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT && hover_ != kNone && HitEnabled(hover_)) {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
            pressed_ = HitTest(Dip(GET_X_LPARAM(l)), Dip(GET_Y_LPARAM(l)));
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP: {
            ReleaseCapture();
            int h = HitTest(Dip(GET_X_LPARAM(l)), Dip(GET_Y_LPARAM(l)));
            int p = pressed_;
            pressed_ = kNone;
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (h == p && h != kNone && HitEnabled(h)) OnClick(h);
            return 0;
        }
        case WM_CLOSE:
            if (settings_.close_to_tray) {
                HideToTray();
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;
        case kMsgShow:
            ShowFromTray();
            return 0;
        case kMsgTray:
            switch (LOWORD(l)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                case WM_LBUTTONDBLCLK:
                    ShowFromTray();
                    break;
                case WM_CONTEXTMENU: {
                    HMENU menu = CreatePopupMenu();
                    AppendMenuW(menu, MF_STRING, kCmdShow, Tr(Str::TrayOpen));
                    const bool live = snap_.state == RxState::Streaming;
                    const bool conn = live || snap_.state == RxState::Connected;
                    AppendMenuW(menu, MF_STRING | (conn ? 0 : MF_GRAYED), kCmdToggleMic,
                                live ? Tr(Str::StopMic) : Tr(Str::StartMic));
                    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(menu, MF_STRING, kCmdExit, Tr(Str::Exit));
                    SetMenuDefaultItem(menu, kCmdShow, FALSE);
                    SetForegroundWindow(hwnd_);
                    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, GET_X_LPARAM(w), GET_Y_LPARAM(w), 0,
                                   hwnd_, nullptr);
                    DestroyMenu(menu);
                    break;
                }
            }
            return 0;
        case WM_COMMAND: {
            const UINT id = LOWORD(w);
            if (id == kCmdRecord) {
                settings_.record = !settings_.record;
                settings_.Save();
                ctl_.SetRecording(settings_.record, RecordingFolder());
            } else if (id >= kCmdBoostBase && id <= kCmdBoostBase + 30) {
                settings_.mic_boost_db = int(id - kCmdBoostBase);
                settings_.Save();
                ctl_.SetMicBoostDb(settings_.mic_boost_db);
            } else if (id >= kCmdLangBase && id <= kCmdLangBase + 3) {
                settings_.language = int(id - kCmdLangBase);
                settings_.Save();
                SetLanguagePref(settings_.language);
                UpdateTray(true);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (id == kCmdTutorial) {
                tut_ = 0;
                ShowFromTray();
            } else if (id == kCmdVoiceFilter) {
                settings_.voice_filter = !settings_.voice_filter;
                settings_.Save();
                ctl_.SetVoiceFilter(settings_.voice_filter);
            } else if (id == kCmdOpenFolder) {
                CreateDirectoryW(RecordingFolder().c_str(), nullptr);
                ShellExecuteW(hwnd_, L"open", RecordingFolder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == kCmdCloseToTray) {
                settings_.close_to_tray = !settings_.close_to_tray;
                settings_.Save();
            } else if (id == kCmdBtSettings || id == kCmdPairNew) {
                ShellExecuteW(hwnd_, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == kCmdAbout) {
                MessageBoxW(hwnd_, TrF(Str::AboutText, L"0.3.0").c_str(), Tr(Str::AboutTitle), MB_OK | MB_ICONINFORMATION);
            } else if (id == kCmdExit) {
                DestroyWindow(hwnd_);
            } else if (id == kCmdShow) {
                ShowFromTray();
            } else if (id == kCmdToggleMic) {
                OnClick(kMic);
            } else if (id == kCmdAnyDevice) {
                settings_.allowed_device = 0;
                settings_.Save();
                ctl_.SetAllowedDevice(0);
            } else if (id >= kCmdDeviceBase) {
                auto devs = ListPairedDevices();
                size_t i = id - kCmdDeviceBase;
                if (i < devs.size()) {
                    settings_.allowed_device = devs[i].address;
                    settings_.Save();
                    ctl_.SetAllowedDevice(devs[i].address);
                }
            }
            return 0;
        }
        case WM_POWERBROADCAST:
            // The receiver re-checks the radio every 2 s and restarts the server after resume.
            return TRUE;
        case WM_ENDSESSION:
            // Shutdown/sign-out ends the process without WM_DESTROY: finish the WAV and say BYE now.
            if (w) ctl_.Stop();
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, 1);
            ctl_.Stop();
            if (tray_added_) Shell_NotifyIconW(NIM_DELETE, &nid_);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, m, w, l);
}

// ---- behaviour -------------------------------------------------------------------------------

void MainWindow::Tick() {
    snap_ = ctl_.Snapshot();

    // Level meter: instant attack, ~24 dB/s release, 1.2 s peak hold.
    const float release = 24.0f * 0.033f;
    if (auto lv = ctl_.TakeLevel()) {
        peak_db_ = std::max(lv->first, peak_db_ - release);
        rms_db_ = std::max(lv->second, rms_db_ - release);
    } else {
        peak_db_ = std::max(-90.0f, peak_db_ - release);
        rms_db_ = std::max(-90.0f, rms_db_ - release);
    }
    const ULONGLONG now = GetTickCount64();
    if (peak_db_ >= hold_db_ || now > hold_until_) {
        hold_db_ = peak_db_;
        hold_until_ = now + 1200;
    }

    // Notify on connect / disconnect while the window is hidden.
    const bool wasConn = prev_state_ == RxState::Connected || prev_state_ == RxState::Streaming;
    const bool isConn = snap_.state == RxState::Connected || snap_.state == RxState::Streaming;
    if (!IsWindowVisible(hwnd_)) {
        if (isConn && !wasConn) Balloon(Tr(Str::BalloonConnected), W(snap_.phone_name));
        if (!isConn && wasConn) Balloon(Tr(Str::BalloonDisconnectedTitle), TrF(Str::BalloonDisconnected, W(prev_phone_)));
    }
    prev_state_ = snap_.state;
    if (isConn) prev_phone_ = snap_.phone_name;

    // Tutorial steps that complete by themselves once the condition is met.
    if (tut_ >= 0) {
        const bool btOn = snap_.state != RxState::BluetoothOff && snap_.state != RxState::Starting;
        const bool live = snap_.state == RxState::Streaming;
        const bool done = (tut_ == 1 && btOn) || (tut_ == 2 && isConn) || (tut_ == 3 && isConn) || (tut_ == 4 && live);
        if (done) ++tut_;
    }

    UpdateTray(false);
    if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::EndTutorial() {
    tut_ = -1;
    settings_.tutorial_done = true;
    settings_.Save();
}

bool MainWindow::ClickAllowed(int id) const {
    if (tut_ < 0 || id == kHelp || id == kTutNext || id == kTutSkip || id == kTutAction) return true;
    const TutTarget t = kTut[tut_].target;
    return (t == kTHero && id == kHero) || (t == kTMic && id == kMic);
}

void MainWindow::OnClick(int id) {
    if (!ClickAllowed(id)) return;
    switch (id) {
        case kHelp: tut_ = 0; break;
        case kTutNext:
            if (++tut_ >= kTutCount) EndTutorial();
            break;
        case kTutSkip: EndTutorial(); break;
        case kTutAction: ShellExecuteW(hwnd_, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL); break;
        case kCableLink: ShellExecuteW(hwnd_, L"open", L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL); break;
        case kGear: ShowGearMenu(); break;
        case kDevice: ShowDeviceMenu(); break;
        case kHero:
            if (snap_.state == RxState::BluetoothOff)
                ShellExecuteW(hwnd_, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case kRec:
            SendMessageW(hwnd_, WM_COMMAND, kCmdRecord, 0);
            break;
        case kProfile0:
        case kProfile1:
        case kProfile2:
            ctl_.SendControl(proto::ControlCommand::SetProfile, uint8_t(id - kProfile0));
            break;
        case kListen0:
        case kListen1:
        case kListen2:
        case kListen3:
            settings_.monitor = id - kListen0;
            settings_.Save();
            ctl_.SetMonitor(Monitor(settings_.monitor));
            break;
        case kMic:
            if (snap_.state == RxState::Streaming) ctl_.SendControl(proto::ControlCommand::StopMic);
            else if (snap_.state == RxState::Connected) ctl_.SendControl(proto::ControlCommand::StartMic);
            break;
    }
}

POINT MainWindow::DipToScreen(float x, float y) const {
    POINT p{LONG(std::lround(x * dpi_ / 96.0f)), LONG(std::lround(y * dpi_ / 96.0f))};
    ClientToScreen(hwnd_, &p);
    return p;
}

D2D1_RECT_F MainWindow::HitRect(int id) const {
    for (auto& h : hits_)
        if (h.id == id) return h.r;
    return {};
}

void MainWindow::ShowGearMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (settings_.record ? MF_CHECKED : 0), kCmdRecord, Tr(Str::MenuRecord));
    AppendMenuW(m, MF_STRING, kCmdOpenFolder, Tr(Str::MenuOpenFolder));
    AppendMenuW(m, MF_STRING | (settings_.voice_filter ? MF_CHECKED : 0), kCmdVoiceFilter,
                Tr(Str::MenuRumble));
    HMENU boost = CreatePopupMenu();
    for (int db : {0, 6, 12, 18, 24}) {
        std::wstring label = db == 0 ? std::wstring(Tr(Str::BoostOff)) : TrF(Str::BoostDb, db) + (db == 12 ? Tr(Str::BoostDefault) : L"");
        AppendMenuW(boost, MF_STRING | (settings_.mic_boost_db == db ? MF_CHECKED : 0), kCmdBoostBase + UINT(db), label.c_str());
    }
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(boost), Tr(Str::MenuBoost));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (settings_.close_to_tray ? MF_CHECKED : 0), kCmdCloseToTray,
                Tr(Str::MenuTray));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdBtSettings, Tr(Str::MenuBtSettings));
    AppendMenuW(m, MF_STRING, kCmdTutorial, Tr(Str::MenuTutorial));
    HMENU lang = CreatePopupMenu();
    for (int i = 0; i <= 3; ++i)
        AppendMenuW(lang, MF_STRING | (settings_.language == i ? MF_CHECKED : 0), kCmdLangBase + UINT(i),
                    i == 0 ? Tr(Str::LangSystem) : kLanguageNames[i]);
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(lang), Tr(Str::MenuLanguage));
    AppendMenuW(m, MF_STRING, kCmdAbout, Tr(Str::MenuAbout));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdExit, Tr(Str::Exit));
    auto r = HitRect(kGear);
    POINT p = DipToScreen(r.right, r.bottom + 4);
    TrackPopupMenu(m, TPM_RIGHTALIGN | TPM_TOPALIGN, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
}

void MainWindow::ShowDeviceMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (settings_.allowed_device == 0 ? MF_CHECKED : 0), kCmdAnyDevice, Tr(Str::AnyPhone));
    auto devs = ListPairedDevices();
    if (!devs.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < devs.size() && i < 50; ++i) {
        std::wstring label = W(devs[i].name) + L"   (" + W(FormatBtAddress(devs[i].address)) + L")";
        AppendMenuW(m, MF_STRING | (settings_.allowed_device == devs[i].address ? MF_CHECKED : 0),
                    kCmdDeviceBase + UINT(i), label.c_str());
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdPairNew, Tr(Str::PairNew));
    auto r = HitRect(kDevice);
    POINT p = DipToScreen(r.left, r.bottom + 4);
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
}

void MainWindow::ShowFromTray() {
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void MainWindow::HideToTray() {
    ShowWindow(hwnd_, SW_HIDE);
    if (!settings_.tray_hint_shown) {
        Balloon(Tr(Str::StillRunningTitle), Tr(Str::StillRunningText));
        settings_.tray_hint_shown = true;
        settings_.Save();
    }
}

void MainWindow::Balloon(const std::wstring& title, const std::wstring& text) {
    if (!tray_added_) return;
    NOTIFYICONDATAW n = nid_;
    n.uFlags = NIF_INFO;
    wcsncpy_s(n.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, text.c_str(), _TRUNCATE);
    n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
    n.hBalloonIcon = app_icon_big_;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

void MainWindow::UpdateTray(bool force) {
    int idx = 0;
    std::wstring tip;
    switch (snap_.state) {
        case RxState::Starting: tip = Tr(Str::TipStarting); break;
        case RxState::BluetoothOff: idx = 3; tip = Tr(Str::TipBtOff); break;
        case RxState::Listening: tip = Tr(Str::TipWaiting); break;
        case RxState::Connected: idx = 1; tip = TrF(Str::TipConnected, W(snap_.phone_name)); break;
        case RxState::Streaming: idx = 2; tip = TrF(Str::TipLive, W(snap_.phone_name)); break;
    }
    if (!force && tray_added_ && idx == tray_icon_index_ && tip == tray_tip_) return;
    tray_icon_index_ = idx;
    tray_tip_ = tip;
    nid_.cbSize = sizeof nid_;
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
    nid_.uCallbackMessage = kMsgTray;
    nid_.hIcon = tray_icons_[idx];
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    if (!tray_added_) {
        tray_added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
        nid_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid_);
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
}

std::wstring MainWindow::RecordingFolder() const {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Music, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    if (r.empty()) r = L".";
    return r + L"\\MicPick";
}

// ---- rendering primitives ------------------------------------------------------------------

HRESULT MainWindow::CreateDeviceResources() {
    if (rt_) return S_OK;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                                              dpi_, dpi_);
    HRESULT hr = d2d_->CreateHwndRenderTarget(
        props, D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top)),
        rt_.GetAddressOf());
    if (SUCCEEDED(hr)) hr = rt_->CreateSolidColorBrush(kText, brush_.GetAddressOf());
    if (SUCCEEDED(hr)) rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return hr;
}

void MainWindow::DiscardDeviceResources() {
    brush_.Reset();
    rt_.Reset();
}

void MainWindow::Fill(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c) {
    brush_->SetColor(c);
    if (radius <= 0) rt_->FillRectangle(r, brush_.Get());
    else rt_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush_.Get());
}

void MainWindow::Card(const D2D1_RECT_F& r) {
    Fill(r, kRadius, kCard);
    brush_->SetColor(kCardBorder);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f),
                                                kRadius, kRadius),
                              brush_.Get(), 1.0f);
}

void MainWindow::Text(const std::wstring& s, const D2D1_RECT_F& r, IDWriteTextFormat* f, D2D1_COLOR_F c,
                      DWRITE_TEXT_ALIGNMENT a, DWRITE_PARAGRAPH_ALIGNMENT p) {
    f->SetTextAlignment(a);
    f->SetParagraphAlignment(p);
    brush_->SetColor(c);
    rt_->DrawTextW(s.c_str(), UINT32(s.size()), f, r, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

int MainWindow::HitTest(float x, float y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
        if (x >= it->r.left && x < it->r.right && y >= it->r.top && y < it->r.bottom) return it->id;
    return kNone;
}

bool MainWindow::HitEnabled(int id) const {
    if (!ClickAllowed(id)) return false;
    for (auto& h : hits_)
        if (h.id == id) return h.enabled;
    return false;
}

// ---- page ----------------------------------------------------------------------------------

void MainWindow::Paint() {
    if (FAILED(CreateDeviceResources())) return;
    hits_.clear();
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    rt_->Clear(kBg);
    const auto size = rt_->GetSize();
    const float w = size.width;

    DrawHeader(w);
    float y = 80.0f;  // below the header (title + two status lines)
    y = DrawHero(y, w) + kGap;
    y = DrawLevel(y, w) + kGap;
    y = DrawMetrics(y, w) + kGap;
    y = DrawControls(y, w) + kGap;
    DrawLog(y, w, size.height - kPad);
    if (tut_ >= 0 && tut_ < kTutCount) DrawTutorial(w, size.height);

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

void MainWindow::DrawHeader(float w) {
    // Logo disc with a stylised microphone
    const float cx = kPad + 18, cy = 36;
    brush_->SetColor(kAccent);
    rt_->FillEllipse(D2D1::Ellipse({cx, cy}, 18, 18), brush_.Get());
    brush_->SetColor(Rgb(0xFFFFFF));
    rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 4.5f, cy - 11, cx + 4.5f, cy + 3), 4.5f, 4.5f),
                              brush_.Get());
    ComPtr<ID2D1PathGeometry> arc;
    d2d_->CreatePathGeometry(arc.GetAddressOf());
    ComPtr<ID2D1GeometrySink> sink;
    arc->Open(sink.GetAddressOf());
    sink->BeginFigure({cx - 8, cy - 2}, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment({cx + 8, cy - 2}, {8, 8}, 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    rt_->DrawGeometry(arc.Get(), brush_.Get(), 2.0f);
    rt_->DrawLine({cx, cy + 6}, {cx, cy + 10}, brush_.Get(), 2.0f);
    rt_->DrawLine({cx - 5, cy + 10.5f}, {cx + 5, cy + 10.5f}, brush_.Get(), 2.0f);

    Text(L"MicPick", D2D1::RectF(cx + 28, 16, w - 80, 38), f_title_.Get(), kText);
    // Virtual microphone status: MicPick driver, else VB-CABLE fallback, plus a hint line.
    std::wstring vm, hint;
    D2D1_COLOR_F vc = kGray;
    switch (snap_.vmic.state) {
        case VirtualMicState::NotInstalled: vm = Tr(DriverBlockedReason()); vc = kAmber; break;
        case VirtualMicState::Error: vm = Tr(Str::VmError); vc = kRed; break;
        case VirtualMicState::Ready: vm = Tr(Str::VmReady); vc = kGreen; break;
        case VirtualMicState::InUse:
            vm = TrF(Str::VmInUse, snap_.vmic.fill_ms);
            vc = kGreen;
            break;
    }
    if (snap_.vmic.state == VirtualMicState::NotInstalled || snap_.vmic.state == VirtualMicState::Error) {
        const Str reason = DriverBlockedReason();
        if (snap_.cable.state == VirtualMicState::Ready) {
            vm = Tr(Str::VmCable);
            vc = kGreen;
            if (reason == Str::VmSecureBoot) hint = Tr(Str::HintSecureBoot);
            if (reason == Str::VmTestMode) hint = Tr(Str::HintTestMode);
        } else {
            hint = Tr(Str::HintInstallCable);
        }
    }
    brush_->SetColor(vc);
    rt_->FillEllipse(D2D1::Ellipse({cx + 32, 47.5f}, 3.5f, 3.5f), brush_.Get());
    const float helpLeft = w - kPad - 38 - 44;  // keep clear of the "?" button
    Text(vm, D2D1::RectF(cx + 40, 38, helpLeft - 8, 57), f_small_.Get(), kSub);
    // The hint sits below the header buttons, so it can use the full width.
    float hintRight = w - kPad;
    if (snap_.cable.state == VirtualMicState::NotInstalled && !hint.empty()) {
        // "Download" pill that opens the VB-CABLE page.
        D2D1_RECT_F b = D2D1::RectF(w - kPad - 96, 54, w - kPad, 73);
        Fill(b, 9.5f, hover_ == kCableLink ? Lighten(kAccent, 0.15f) : kAccent);
        Text(Tr(Str::GetCable), b, f_label_.Get(), Rgb(0xFFFFFF), DWRITE_TEXT_ALIGNMENT_CENTER);
        AddHit(b, kCableLink, true);
        hintRight = b.left - 6;
    }
    if (!hint.empty()) Text(hint, D2D1::RectF(cx + 40, 55, hintRight, 72), f_small_.Get(), kFaint);
    vmic_rect_ = D2D1::RectF(cx + 26, 38, helpLeft - 8, hint.empty() ? 57.0f : 72.0f);

    // Tutorial ("?") button
    D2D1_RECT_F hb = D2D1::RectF(helpLeft, 17, helpLeft + 38, 55);
    if (hover_ == kHelp) Fill(hb, 10, kSurfaceHover);
    Text(L"?", hb, f_title_.Get(), kText, DWRITE_TEXT_ALIGNMENT_CENTER);
    AddHit(hb, kHelp, true);

    // Settings button
    D2D1_RECT_F g = D2D1::RectF(w - kPad - 38, 17, w - kPad, 55);
    if (hover_ == kGear) Fill(g, 10, kSurfaceHover);
    Text(L"\xE713", g, f_icon_.Get(), kText, DWRITE_TEXT_ALIGNMENT_CENTER);
    AddHit(g, kGear, true);
}

float MainWindow::DrawHero(float y, float w) {
    const float h = 112;
    D2D1_RECT_F r = D2D1::RectF(kPad, y, w - kPad, y + h);
    Card(r);
    hero_rect_ = r;

    std::wstring title, sub, meta;
    D2D1_COLOR_F c = kGray;
    bool clickable = false;
    switch (snap_.state) {
        case RxState::Starting:
            title = Tr(Str::HeroStarting);
            sub = Tr(Str::HeroStartingSub);
            break;
        case RxState::BluetoothOff:
            title = Tr(Str::HeroBtOff);
            sub = Tr(Str::HeroBtOffSub);
            meta = W(snap_.status_detail);
            c = kRed;
            clickable = true;
            break;
        case RxState::Listening:
            title = Tr(Str::HeroWaiting);
            sub = Tr(Str::HeroWaitingSub);
            meta = W(snap_.status_detail) + L"  ·  " + TrF(Str::RfcommChannel, snap_.channel);
            c = kAmber;
            break;
        case RxState::Connected:
            title = W(snap_.phone_name);
            sub = Tr(Str::HeroConnectedSub);
            meta = (snap_.phone_address ? W(FormatBtAddress(snap_.phone_address)) : std::wstring(Tr(Str::InMemoryLink))) +
                   L"  ·  " + TrF(Str::AppVersion, W(snap_.phone_app_version));
            c = kGreen;
            break;
        case RxState::Streaming:
            title = W(snap_.phone_name);
            sub = Tr(Str::HeroLiveSub);
            meta = (snap_.phone_address ? W(FormatBtAddress(snap_.phone_address)) : std::wstring(Tr(Str::InMemoryLink))) +
                   L"  ·  " + TrF(Str::AppVersion, W(snap_.phone_app_version));
            c = kRed;
            break;
    }
    if (clickable) {
        if (hover_ == kHero) Fill(r, kRadius, kSurface);
        AddHit(r, kHero, true);
    }

    // Status orb with a breathing ring while live.
    const float ocx = r.left + 46, ocy = y + h / 2;
    const float t = float(GetTickCount64() - start_tick_) / 1000.0f;
    brush_->SetColor(WithAlpha(c, 0.14f));
    rt_->FillEllipse(D2D1::Ellipse({ocx, ocy}, 28, 28), brush_.Get());
    if (snap_.state == RxState::Streaming || snap_.state == RxState::Listening) {
        const float phase = std::fmod(t, 1.6f) / 1.6f;
        brush_->SetColor(WithAlpha(c, 0.55f * (1 - phase)));
        rt_->DrawEllipse(D2D1::Ellipse({ocx, ocy}, 12 + 18 * phase, 12 + 18 * phase), brush_.Get(), 2.0f);
    }
    brush_->SetColor(c);
    rt_->FillEllipse(D2D1::Ellipse({ocx, ocy}, 10, 10), brush_.Get());

    const float tx = r.left + 90;
    const bool connected = snap_.state == RxState::Connected || snap_.state == RxState::Streaming;
    const float qualityW = connected ? 86.0f : 0.0f;
    Text(title, D2D1::RectF(tx, y + 18, r.right - 16 - qualityW, y + 48), f_h1_.Get(), kText);
    Text(sub, D2D1::RectF(tx, y + 48, r.right - 16 - qualityW, y + 70), f_body_.Get(),
         snap_.state == RxState::Streaming ? kRed : kSub);
    Text(meta, D2D1::RectF(tx, y + 72, r.right - 16, y + 92), f_small_.Get(), kFaint);

    if (connected) {
        // Link quality from measured loss and RTT (Windows exposes no RSSI for connected Classic devices).
        int bars = 3;
        const wchar_t* label = Tr(Str::QualityGood);
        const double lossPct =
            snap_.window_packets + snap_.window_lost ? 100.0 * snap_.window_lost / double(snap_.window_packets + snap_.window_lost) : 0;
        const double rtt = snap_.rtt_ms.value_or(0);
        if (lossPct > 2 || rtt > 120) { bars = 1; label = Tr(Str::QualityPoor); }
        else if (lossPct > 0 || rtt > 50) { bars = 2; label = Tr(Str::QualityFair); }
        const D2D1_COLOR_F qc = bars == 3 ? kGreen : bars == 2 ? kAmber : kRed;
        const float bx = r.right - 16 - 40, by = y + 44;
        for (int i = 0; i < 4; ++i) {
            const float bh = 6.0f + i * 5.0f;
            Fill(D2D1::RectF(bx + i * 9, by - bh, bx + i * 9 + 6, by), 2, i < bars + 1 ? qc : kSurface);
        }
        Text(label, D2D1::RectF(r.right - 16 - 70, by + 4, r.right - 16, by + 22), f_small_.Get(), kSub,
             DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    return y + h;
}

float MainWindow::DrawLevel(float y, float w) {
    const float h = 104;
    D2D1_RECT_F r = D2D1::RectF(kPad, y, w - kPad, y + h);
    Card(r);
    Text(Tr(Str::InputLevel), D2D1::RectF(r.left + 16, y + 12, r.right - 120, y + 30), f_label_.Get(), kSub);

    // REC chip
    const bool rec = snap_.recording_enabled;
    D2D1_RECT_F chip = D2D1::RectF(r.right - 16 - 64, y + 10, r.right - 16, y + 32);
    Fill(chip, 11, rec ? WithAlpha(kRed, hover_ == kRec ? 0.32f : 0.22f) : (hover_ == kRec ? kSurfaceHover : kSurface));
    brush_->SetColor(rec ? kRed : kFaint);
    rt_->FillEllipse(D2D1::Ellipse({chip.left + 14, (chip.top + chip.bottom) / 2}, 4, 4), brush_.Get());
    Text(L"REC", D2D1::RectF(chip.left + 22, chip.top, chip.right - 6, chip.bottom), f_label_.Get(), rec ? kRed : kSub,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    AddHit(chip, kRec, true);

    // LED-style meter: -60 .. 0 dBFS
    const bool live = snap_.state == RxState::Streaming;
    const float mx0 = r.left + 16, mx1 = r.right - 16, my0 = y + 40, my1 = y + 58;
    const int segs = 48;
    const float segW = (mx1 - mx0) / segs;
    auto frac = [](float db) { return std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f); };
    const int lit = live ? int(std::lround(frac(peak_db_) * segs)) : 0;
    const int rmsLit = live ? int(std::lround(frac(rms_db_) * segs)) : 0;
    const int hold = live ? std::clamp(int(std::lround(frac(hold_db_) * segs)) - 1, -1, segs - 1) : -1;
    for (int i = 0; i < segs; ++i) {
        const float db = -60.0f + 60.0f * (i + 1) / segs;
        D2D1_COLOR_F on = db > -3 ? kRed : db > -12 ? kAmber : kGreen;
        D2D1_COLOR_F col = kSurface;
        if (i < rmsLit) col = on;
        else if (i < lit) col = WithAlpha(on, 0.55f);
        if (i == hold && hold >= lit) col = WithAlpha(on, 0.9f);
        Fill(D2D1::RectF(mx0 + i * segW + 1, my0, mx0 + (i + 1) * segW - 1, my1), 2, col);
    }
    // scale
    const int ticks[] = {-60, -40, -20, -12, -6, 0};
    for (int db : ticks) {
        const float x = mx0 + frac(float(db)) * (mx1 - mx0);
        D2D1_RECT_F tr = D2D1::RectF(x - 20, my1 + 3, x + 20, my1 + 17);
        auto align = db == -60 ? DWRITE_TEXT_ALIGNMENT_LEADING : db == 0 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_CENTER;
        if (db == -60) tr = D2D1::RectF(x, my1 + 3, x + 40, my1 + 17);
        if (db == 0) tr = D2D1::RectF(x - 40, my1 + 3, x, my1 + 17);
        Text(std::to_wstring(db), tr, f_small_.Get(), kFaint, align);
    }
    std::wstring readout = live ? TrF(Str::LevelReadout, peak_db_, rms_db_) : std::wstring(Tr(Str::NoAudio));
    if (!snap_.recording_file.empty()) {
        const size_t slash = snap_.recording_file.find_last_of(L'\\');
        readout += TrF(Str::Recording, snap_.recording_file.substr(slash + 1));
    }
    Text(readout, D2D1::RectF(r.left + 16, y + 80, r.right - 16, y + 96), f_small_.Get(), kSub);
    return y + h;
}

float MainWindow::DrawMetrics(float y, float w) {
    const float tileH = 72;
    const float cols = 3;
    const float tw = (w - 2 * kPad - (cols - 1) * 10) / cols;
    const bool live = snap_.state == RxState::Streaming;
    const auto& st = snap_.stream;

    struct Tile {
        std::wstring label, value, unit, sub;
    };
    Tile tiles[6];
    const std::wstring ms = Tr(Str::UnitMs);
    tiles[0] = {Tr(Str::TileSampleRate), live ? std::format(L"{:.1f}", st.sample_rate / 1000.0) : L"—",
                live ? Tr(Str::UnitKhz) : L"", live ? Tr(snap_.stream.channels == 2 ? Str::Tile16Stereo : Str::Tile16Mono) : L""};
    tiles[1] = {Tr(Str::TileBitrate), live ? std::format(L"{:.0f}", snap_.kbps) : L"—", live ? Tr(Str::UnitKbps) : L"",
                live ? TrF(Str::TileNominal, st.bitrate / 1000.0) : L""};
    if (live && snap_.latency) {
        tiles[2] = {Tr(Str::TileLatency), std::format(L"{:.0f}", snap_.latency->avg_ns / 1e6), ms,
                    TrF(Str::TileLatencySub, snap_.latency->p95_ns / 1e6)};
    } else {
        tiles[2] = {Tr(Str::TileLatency), L"—", L"", live ? Tr(Str::TileSyncing) : L""};
    }
    const uint64_t win = snap_.window_packets + snap_.window_lost;
    tiles[3] = {Tr(Str::TileLoss), live ? std::format(L"{:.1f}", win ? 100.0 * snap_.window_lost / double(win) : 0.0) : L"—",
                live ? L"%" : L"", live ? TrF(Str::TileLostTotal, snap_.total_lost) : L""};
    tiles[4] = {Tr(Str::TileRtt), snap_.rtt_ms ? std::format(L"{:.0f}", *snap_.rtt_ms) : L"—", snap_.rtt_ms ? ms : L"",
                snap_.rtt_ms ? Tr(Str::TileRttSub) : L""};
    tiles[5] = {Tr(Str::TilePackets), live ? std::to_wstring(snap_.window_packets) : L"—", live ? Tr(Str::UnitPerSec) : L"",
                live ? TrF(Str::TileFrames, 1000.0 * st.frame_samples / std::max<uint32_t>(1, st.sample_rate)) : L""};

    for (int i = 0; i < 6; ++i) {
        const int row = i / 3, col = i % 3;
        const float x = kPad + col * (tw + 10), ty = y + row * (tileH + 10);
        D2D1_RECT_F r = D2D1::RectF(x, ty, x + tw, ty + tileH);
        Card(r);
        Text(tiles[i].label, D2D1::RectF(x + 14, ty + 10, r.right - 8, ty + 26), f_label_.Get(), kSub);
        // value + unit on one baseline
        ComPtr<IDWriteTextLayout> lay;
        dw_->CreateTextLayout(tiles[i].value.c_str(), UINT32(tiles[i].value.size()), f_value_.Get(), tw, 40,
                              lay.GetAddressOf());
        DWRITE_TEXT_METRICS tm{};
        if (lay) lay->GetMetrics(&tm);
        Text(tiles[i].value, D2D1::RectF(x + 14, ty + 24, r.right - 8, ty + 50), f_value_.Get(), kText);
        if (!tiles[i].unit.empty())
            Text(tiles[i].unit, D2D1::RectF(x + 18 + tm.width, ty + 30, r.right - 8, ty + 50), f_small_.Get(), kSub);
        Text(tiles[i].sub, D2D1::RectF(x + 14, ty + 50, r.right - 8, ty + 66), f_small_.Get(), kFaint);
    }
    return y + 2 * tileH + 10;
}

float MainWindow::DrawControls(float y, float w) {
    const bool live = snap_.state == RxState::Streaming;
    const bool conn = live || snap_.state == RxState::Connected;

    // Quality segmented control
    Text(Tr(Str::Quality), D2D1::RectF(kPad, y, kPad + 80, y + 36), f_body_.Get(), kSub);
    const float sx0 = kPad + 84, sx1 = w - kPad;
    D2D1_RECT_F seg = D2D1::RectF(sx0, y, sx1, y + 36);
    Fill(seg, 10, kCard);
    const int active = snap_.selected_profile;
    const float sw = (sx1 - sx0 - 6) / 3;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F s = D2D1::RectF(sx0 + 3 + i * sw, y + 3, sx0 + 3 + (i + 1) * sw, y + 33);
        const int id = kProfile0 + i;
        if (i == active) Fill(s, 8, conn ? kAccent : kSurface);
        else if (hover_ == id && conn) Fill(s, 8, kSurfaceHover);
        Text(ProfileName(i), s, f_body_.Get(), i == active ? (conn ? Rgb(0xFFFFFF) : kSub) : (conn ? kText : kFaint),
             DWRITE_TEXT_ALIGNMENT_CENTER);
        AddHit(s, id, conn);
    }
    y += 36 + 10;

    // Listen (monitor) segmented control: what this PC plays to its speakers/headphones.
    Text(Tr(Str::Listen), D2D1::RectF(kPad, y, kPad + 80, y + 36), f_body_.Get(), kSub);
    Fill(D2D1::RectF(sx0, y, sx1, y + 36), 10, kCard);
    const float lw = (sx1 - sx0 - 6) / 4;
    for (int i = 0; i < 4; ++i) {
        D2D1_RECT_F s = D2D1::RectF(sx0 + 3 + i * lw, y + 3, sx0 + 3 + (i + 1) * lw, y + 33);
        const int id = kListen0 + i;
        const bool on = i == settings_.monitor;
        if (on) Fill(s, 8, i == 0 ? kSurface : kAccent);
        else if (hover_ == id) Fill(s, 8, kSurfaceHover);
        Text(Tr(Str(int(Str::ListenOff) + i)), s, f_body_.Get(), on ? (i == 0 ? kText : Rgb(0xFFFFFF)) : kText,
             DWRITE_TEXT_ALIGNMENT_CENTER);
        AddHit(s, id, !on);
    }
    y += 36 + 10;

    // Phone selector
    Text(Tr(Str::Phone), D2D1::RectF(kPad, y, kPad + 80, y + 36), f_body_.Get(), kSub);
    D2D1_RECT_F dev = D2D1::RectF(sx0, y, sx1, y + 36);
    Fill(dev, 10, hover_ == kDevice ? kSurfaceHover : kCard);
    std::wstring devLabel = Tr(Str::AnyPhone);
    if (settings_.allowed_device) {
        devLabel = W(FormatBtAddress(settings_.allowed_device));
        // Name lookup is cached: ListPairedDevices() is too slow to call every frame.
        static uint64_t cachedAddr = 0;
        static std::wstring cachedName;
        if (cachedAddr != settings_.allowed_device) {
            cachedAddr = settings_.allowed_device;
            cachedName.clear();
            for (auto& d : ListPairedDevices())
                if (d.address == cachedAddr) cachedName = W(d.name);
        }
        if (!cachedName.empty()) devLabel = cachedName + Tr(Str::OnlyThisPhone);
    }
    Text(devLabel, D2D1::RectF(dev.left + 14, dev.top, dev.right - 36, dev.bottom), f_body_.Get(), kText);
    Text(L"\xE70D", D2D1::RectF(dev.right - 34, dev.top, dev.right - 8, dev.bottom), f_icon_.Get(), kSub,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    AddHit(dev, kDevice, true);
    y += 36 + 14;

    // Main microphone button
    D2D1_RECT_F b = D2D1::RectF(kPad, y, w - kPad, y + 52);
    mic_rect_ = b;
    D2D1_COLOR_F bc = live ? kRed : conn ? kAccent : kSurface;
    if (conn && hover_ == kMic) bc = Lighten(bc, pressed_ == kMic ? 0.05f : 0.12f);
    Fill(b, 26, bc);
    const wchar_t* label = live ? Tr(Str::StopMic) : conn ? Tr(Str::StartMic) : Tr(Str::WaitingForPhone);
    D2D1_COLOR_F fg = conn ? Rgb(0xFFFFFF) : kFaint;
    // Centre "[mic glyph] label" as one group.
    ComPtr<IDWriteTextLayout> lay;
    dw_->CreateTextLayout(label, UINT32(wcslen(label)), f_button_.Get(), 1000, 52, lay.GetAddressOf());
    DWRITE_TEXT_METRICS tm{};
    if (lay) lay->GetMetrics(&tm);
    const float total = 16 + 10 + tm.width;
    const float lx = (b.left + b.right - total) / 2;
    Text(L"\xE720", D2D1::RectF(lx, b.top, lx + 16, b.bottom), f_icon_.Get(), fg, DWRITE_TEXT_ALIGNMENT_CENTER);
    Text(label, D2D1::RectF(lx + 26, b.top, lx + 26 + tm.width + 4, b.bottom), f_button_.Get(), fg);
    AddHit(b, kMic, conn);
    return y + 52;
}

void MainWindow::DrawTutorial(float w, float h) {
    const TutStep& st = kTut[tut_];
    const bool last = tut_ == kTutCount - 1;
    D2D1_RECT_F t{};
    switch (st.target) {
        case kTHero: t = hero_rect_; break;
        case kTMic: t = mic_rect_; break;
        case kTVmic: t = vmic_rect_; break;
        default: break;
    }
    const bool hasTarget = st.target != kTNone;

    // Dim everything except the target, then outline the target with a pulse.
    const D2D1_COLOR_F dim = WithAlpha(Rgb(0x000000), 0.62f);
    if (hasTarget) {
        t = D2D1::RectF(t.left - 6, t.top - 6, t.right + 6, t.bottom + 6);
        Fill(D2D1::RectF(0, 0, w, t.top), 0, dim);
        Fill(D2D1::RectF(0, t.bottom, w, h), 0, dim);
        Fill(D2D1::RectF(0, t.top, t.left, t.bottom), 0, dim);
        Fill(D2D1::RectF(t.right, t.top, w, t.bottom), 0, dim);
        const float pulse = 0.55f + 0.45f * std::sin(float(GetTickCount64() - start_tick_) / 1000.0f * 5.0f);
        brush_->SetColor(WithAlpha(kAccent, pulse));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(t, kRadius + 4, kRadius + 4), brush_.Get(), 3.0f);
    } else {
        Fill(D2D1::RectF(0, 0, w, h), 0, dim);
    }

    // Card: below the header when the target is in the lower half, otherwise at the bottom.
    const std::wstring body = Tr(st.text);
    const float cw = w - 2 * kPad;
    ComPtr<IDWriteTextLayout> lay;
    dw_->CreateTextLayout(body.c_str(), UINT32(body.size()), f_wrap_.Get(), cw - 32, 1000, lay.GetAddressOf());
    DWRITE_TEXT_METRICS tm{};
    if (lay) lay->GetMetrics(&tm);
    const float cardH = 16 + 18 + 32 + tm.height + 16 + (st.action ? 46 : 0) + 38 + 16;
    const bool targetLow = hasTarget && (t.top + t.bottom) / 2 > h / 2;
    const float y0 = targetLow ? 80.0f : h - kPad - cardH;
    D2D1_RECT_F card = D2D1::RectF(kPad, y0, w - kPad, y0 + cardH);
    Fill(card, kRadius, kCard);
    brush_->SetColor(kAccent);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(card, kRadius, kRadius), brush_.Get(), 1.5f);
    AddHit(card, kNone, false);  // swallow clicks on the card background

    float y = y0 + 16;
    Text(TrF(Str::TutStepOf, tut_ + 1, kTutCount), D2D1::RectF(card.left + 16, y, card.right - 16, y + 18), f_label_.Get(), kSub);
    y += 18;
    Text(Tr(st.title), D2D1::RectF(card.left + 16, y, card.right - 16, y + 32), f_h1_.Get(), kText);
    y += 32;
    if (lay) {
        brush_->SetColor(kText);
        rt_->DrawTextLayout({card.left + 16, y}, lay.Get(), brush_.Get());
    }
    y += tm.height + 16;

    if (st.action) {
        D2D1_RECT_F a = D2D1::RectF(card.left + 16, y, card.right - 16, y + 38);
        Fill(a, 19, hover_ == kTutAction ? kSurfaceHover : kSurface);
        Text(Tr(Str::TutOpenBt), a, f_body_.Get(), kText, DWRITE_TEXT_ALIGNMENT_CENTER);
        AddHit(a, kTutAction, true);
        y += 46;
    }

    D2D1_RECT_F next = D2D1::RectF(card.right - 16 - 130, y, card.right - 16, y + 38);
    Fill(next, 19, hover_ == kTutNext ? Lighten(kAccent, 0.12f) : kAccent);
    Text(Tr(last ? Str::TutFinish : Str::TutNext), next, f_button_.Get(), Rgb(0xFFFFFF), DWRITE_TEXT_ALIGNMENT_CENTER);
    AddHit(next, kTutNext, true);
    if (!last) {
        D2D1_RECT_F skip = D2D1::RectF(next.left - 12 - 170, y, next.left - 12, y + 38);
        if (hover_ == kTutSkip) Fill(skip, 19, kSurfaceHover);
        Text(Tr(Str::TutSkip), skip, f_body_.Get(), kSub, DWRITE_TEXT_ALIGNMENT_CENTER);
        AddHit(skip, kTutSkip, true);
    }
}

void MainWindow::DrawLog(float y, float w, float bottom) {
    if (bottom - y < 60) return;
    D2D1_RECT_F r = D2D1::RectF(kPad, y, w - kPad, bottom);
    Card(r);
    Text(Tr(Str::Activity), D2D1::RectF(r.left + 16, y + 10, r.right - 16, y + 28), f_label_.Get(), kSub);
    const float lineH = 18;
    const int maxLines = int((r.bottom - (y + 34) - 8) / lineH);
    if (maxLines <= 0) return;
    const auto& log = snap_.log;
    const int n = std::min<int>(maxLines, int(log.size()));
    if (n == 0) {
        Text(Tr(Str::NothingYet), D2D1::RectF(r.left + 16, y + 34, r.right - 16, y + 34 + lineH), f_small_.Get(), kFaint);
        return;
    }
    for (int i = 0; i < n; ++i) {
        const std::string& line = log[log.size() - n + i];
        Text(W(line), D2D1::RectF(r.left + 16, y + 34 + i * lineH, r.right - 16, y + 34 + (i + 1) * lineH),
             f_small_.Get(), i == n - 1 ? kText : kSub);
    }
}

}  // namespace micpick::gui
