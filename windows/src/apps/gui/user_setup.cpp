// Per-user setup commands run by the MSI as the signed-in user (not elevated):
//   micpick.exe --setup desktop=1 startmenu=1 autostart=0   apply the Finish-page choices
//   micpick.exe --cleanup                                    remove them (uninstall)
// "1" creates the item, anything else removes it, so re-running (update) matches the checkboxes.
#include "user_setup.h"

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <cwchar>
#include <filesystem>
#include <string>

namespace micpick::gui {
namespace {

namespace fs = std::filesystem;
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

fs::path KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    fs::path r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}

fs::path ExeDir() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return fs::path(exe).parent_path();
}

bool MakeShortcut(const fs::path& lnk, const fs::path& target, const wchar_t* args = L"") {
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return false;
    link->SetPath(target.c_str());
    link->SetArguments(args);
    link->SetWorkingDirectory(target.parent_path().c_str());
    link->SetIconLocation(target.c_str(), 0);
    std::error_code ec;
    fs::create_directories(lnk.parent_path(), ec);
    return SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(lnk.c_str(), TRUE));
}

void Apply(bool desktop, bool startMenu, bool autostart) {
    const fs::path exe = ExeDir() / L"micpick.exe";
    const fs::path desk = KnownFolder(FOLDERID_Desktop) / L"MicPick.lnk";
    const fs::path menu = KnownFolder(FOLDERID_Programs) / L"MicPick";
    std::error_code ec;

    if (desktop) MakeShortcut(desk, exe);
    else fs::remove(desk, ec);

    if (startMenu) {
        MakeShortcut(menu / L"MicPick.lnk", exe);
        MakeShortcut(menu / L"Uninstall MicPick.lnk", ExeDir() / L"uninstall.exe");
    } else {
        fs::remove_all(menu, ec);
    }

    if (autostart) {
        const std::wstring cmd = L"\"" + exe.wstring() + L"\" --minimized";
        RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, L"MicPick", REG_SZ, cmd.c_str(), DWORD((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"MicPick");
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

bool Flag(const wchar_t* cmd, const wchar_t* name) {
    const wchar_t* p = std::wcsstr(cmd, name);
    return p && p[wcslen(name)] == L'1';
}

}  // namespace

int RunSetupCommand(const wchar_t* cmd) {
    if (!cmd) return -1;
    const bool setup = std::wcsstr(cmd, L"--setup") != nullptr;
    const bool cleanup = std::wcsstr(cmd, L"--cleanup") != nullptr;
    if (!setup && !cleanup) return -1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (cleanup) Apply(false, false, false);
    else Apply(Flag(cmd, L"desktop="), Flag(cmd, L"startmenu="), Flag(cmd, L"autostart="));
    CoUninitialize();
    return 0;
}

}  // namespace micpick::gui
