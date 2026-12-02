#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <string>
#include <vector>

#include "receiver_controller.h"

namespace micpick::gui {

struct AppSettings {
    uint64_t allowed_device = 0;  // 0 = any paired phone
    bool record = false;
    bool close_to_tray = true;
    bool tray_hint_shown = false;
    bool voice_filter = true;
    int mic_boost_db = 12;
    bool tutorial_done = false;
    int language = 0;  // 0 = system, 1 en, 2 ru, 3 uz
    int monitor = 0;   // Monitor: 0 off, 1 mic, 2 phone audio, 3 both
    void Load();
    void Save() const;
};

class MainWindow {
public:
    static constexpr const wchar_t* kClassName = L"MicPickMainWindow";
    static constexpr UINT kMsgTray = WM_APP + 1;
    static constexpr UINT kMsgShow = WM_APP + 2;

    bool Create(HINSTANCE inst, bool start_hidden, bool demo);
    int Run();

private:
    enum HitId { kNone, kGear, kHero, kRec, kProfile0, kProfile1, kProfile2, kDevice, kMic, kHelp, kTutNext, kTutSkip, kTutAction, kCableLink, kListen0, kListen1, kListen2, kListen3 };
    struct Hit {
        D2D1_RECT_F r;
        int id;
        bool enabled;
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);

    // rendering
    HRESULT CreateDeviceResources();
    void DiscardDeviceResources();
    void Paint();
    void DrawHeader(float w);
    float DrawHero(float y, float w);
    float DrawLevel(float y, float w);
    float DrawMetrics(float y, float w);
    float DrawControls(float y, float w);
    void DrawLog(float y, float w, float bottom);
    void DrawTutorial(float w, float h);

    void Card(const D2D1_RECT_F& r);
    void Fill(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c);
    void Text(const std::wstring& s, const D2D1_RECT_F& r, IDWriteTextFormat* f, D2D1_COLOR_F c,
              DWRITE_TEXT_ALIGNMENT a = DWRITE_TEXT_ALIGNMENT_LEADING,
              DWRITE_PARAGRAPH_ALIGNMENT p = DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    void AddHit(const D2D1_RECT_F& r, int id, bool enabled) { hits_.push_back({r, id, enabled}); }
    int HitTest(float x, float y) const;
    bool HitEnabled(int id) const;
    bool ClickAllowed(int id) const;  // while the tutorial runs, only its buttons and the highlighted control work
    void EndTutorial();

    // behaviour
    void Tick();
    void OnClick(int id);
    void ShowGearMenu();
    void ShowDeviceMenu();
    D2D1_RECT_F HitRect(int id) const;
    POINT DipToScreen(float x, float y) const;
    void ShowFromTray();
    void HideToTray();
    void UpdateTray(bool force);
    void Balloon(const std::wstring& title, const std::wstring& text);
    std::wstring RecordingFolder() const;
    float Dip(int px) const { return px * 96.0f / dpi_; }

    HINSTANCE inst_ = nullptr;
    HWND hwnd_ = nullptr;
    float dpi_ = 96.0f;
    UINT taskbar_created_ = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dw_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> f_title_, f_h1_, f_body_, f_small_, f_value_, f_label_, f_icon_, f_button_, f_wrap_;

    ReceiverController ctl_;
    AppSettings settings_;
    UiSnapshot snap_;
    std::vector<Hit> hits_;
    int tut_ = -1;  // tutorial step, -1 = hidden
    D2D1_RECT_F hero_rect_{}, mic_rect_{}, vmic_rect_{};
    int hover_ = kNone;
    int pressed_ = kNone;
    bool tracking_mouse_ = false;

    float peak_db_ = -90, rms_db_ = -90, hold_db_ = -90;
    ULONGLONG hold_until_ = 0;
    ULONGLONG start_tick_ = 0;

    NOTIFYICONDATAW nid_{};
    bool tray_added_ = false;
    HICON app_icon_big_ = nullptr, app_icon_small_ = nullptr;
    HICON tray_icons_[4] = {};
    int tray_icon_index_ = -1;
    std::wstring tray_tip_;
    RxState prev_state_ = RxState::Starting;
    std::string prev_phone_;
};

}  // namespace micpick::gui
