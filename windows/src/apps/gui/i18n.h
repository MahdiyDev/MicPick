// UI strings in English, Russian and Uzbek (Latin). The language follows the Windows display
// language; anything else falls back to English.
#pragma once
#include <format>
#include <string>

namespace micpick::gui {

enum class Str : int {
    ProfileLow, ProfileBalanced, ProfileHigh,
    TrayOpen, StartMic, StopMic, Exit,
    AboutTitle, AboutText,
    BalloonConnected, BalloonDisconnectedTitle, BalloonDisconnected, StillRunningTitle, StillRunningText,
    MenuRecord, MenuOpenFolder, MenuRumble, MenuBoost, BoostOff, BoostDb, BoostDefault,
    MenuTray, MenuBtSettings, MenuAbout, MenuTutorial, MenuLanguage, LangSystem,
    AnyPhone, PairNew, OnlyThisPhone,
    TipStarting, TipBtOff, TipWaiting, TipConnected, TipLive,
    VmNotInstalled, VmSecureBoot, VmTestMode, VmError, VmReady, VmInUse,
    VmCable, HintSecureBoot, HintTestMode, HintInstallCable, GetCable,
    HeroStarting, HeroStartingSub, HeroBtOff, HeroBtOffSub, HeroWaiting, HeroWaitingSub, RfcommChannel,
    HeroConnectedSub, HeroLiveSub, InMemoryLink, AppVersion,
    QualityGood, QualityFair, QualityPoor,
    InputLevel, NoAudio, LevelReadout, Recording,
    TileSampleRate, Tile16Mono, Tile16Stereo, TileBitrate, TileNominal, TileLatency, TileLatencySub, TileSyncing,
    TileLoss, TileLostTotal, TileRtt, TileRttSub, TilePackets, TileFrames,
    UnitKhz, UnitKbps, UnitMs, UnitPerSec,
    Quality, Listen, ListenOff, ListenMic, ListenPhone, ListenBoth, Phone, WaitingForPhone, Activity, NothingYet,
    TutStepOf, TutNext, TutSkip, TutFinish, TutOpenBt,
    TutWelcomeT, TutWelcomeX, TutBtT, TutBtX, TutPairT, TutPairX, TutPhoneT, TutPhoneX,
    TutMicT, TutMicX, TutVmicT, TutVmicX,
    Count
};

const wchar_t* Tr(Str s);

// 0 = follow the Windows display language, 1 = English, 2 = Russian, 3 = Uzbek.
void SetLanguagePref(int pref);
constexpr const wchar_t* kLanguageNames[] = {nullptr, L"English", L"Русский", L"Oʻzbekcha"};

template <class... A>
std::wstring TrF(Str s, A&&... a) {
    return std::vformat(Tr(s), std::make_wformat_args(a...));
}

}  // namespace micpick::gui
