// micpick.exe — MicPick desktop receiver with a native Win32 + Direct2D UI and tray icon.
#include <winsock2.h>
#include <windows.h>
#include <objbase.h>

#include <cwchar>

#include "main_window.h"
#include "user_setup.h"


int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int) {
    if (int rc = micpick::gui::RunSetupCommand(cmdLine); rc >= 0) return rc;  // installer commands

    // One receiver per PC: a second launch just brings the existing window forward.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\MicPick.Receiver.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(micpick::gui::MainWindow::kClassName, nullptr))
            PostMessageW(existing, micpick::gui::MainWindow::kMsgShow, 0, 0);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    const bool startHidden = cmdLine && std::wcsstr(cmdLine, L"--minimized") != nullptr;
    int rc = 1;
    {
        micpick::gui::MainWindow win;
        const bool demo = cmdLine && std::wcsstr(cmdLine, L"--demo") != nullptr;
        if (win.Create(inst, startHidden, demo)) rc = win.Run();
    }
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return rc;
}
