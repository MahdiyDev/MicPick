// uninstall.exe — starts the standard Windows Installer removal of MicPick (msiexec /x).
// msiexec shows the uninstall progress and asks for elevation itself.
#include <windows.h>
#include <msi.h>
#include <shellapi.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // Must match UpgradeCode in windows/installer/MicPick.wxs.
    constexpr wchar_t kUpgradeCode[] = L"{8F3C2B1A-6D4E-4C7B-9A2F-1E5D7C3B9A40}";
    wchar_t product[39] = {};
    if (MsiEnumRelatedProductsW(kUpgradeCode, 0, 0, product) != ERROR_SUCCESS) {
        MessageBoxW(nullptr, L"MicPick is not installed.", L"Uninstall MicPick", MB_OK | MB_ICONINFORMATION);
        return 1;
    }
    const std::wstring args = std::wstring(L"/x ") + product;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"msiexec.exe", args.c_str(), nullptr, SW_SHOWNORMAL)) > 32 ? 0 : 1;
}
