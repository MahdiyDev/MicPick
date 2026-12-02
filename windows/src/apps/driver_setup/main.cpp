// micpick-driver-setup.exe — installs/removes the MicPick virtual microphone driver using the
// documented SetupAPI calls (what devcon does), so the installer does not ship WDK tools.
//
//   micpick-driver-setup install <path\micpickvad.inf>   create ROOT\MicPickVAD (if missing) + install driver
//   micpick-driver-setup uninstall                        remove the device and the driver package
//   micpick-driver-setup status                           print whether the driver can load on this PC
//
// Exit codes: 0 ok (a needed restart is printed, not returned: MSI treats non-zero as failure),
// 1 error, 2 driver cannot load here (Secure Boot / test signing).
#include <windows.h>
#include <cfgmgr32.h>
#include <newdev.h>
#include <setupapi.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kHwId[] = L"ROOT\\MicPickVAD";

int Fail(const char* what) {
    std::fprintf(stderr, "error: %s failed (0x%08lX)\n", what, GetLastError());
    return 1;
}

bool HasHwId(HDEVINFO set, SP_DEVINFO_DATA& dev) {
    wchar_t buf[512] = {};
    if (!SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_HARDWAREID, nullptr, reinterpret_cast<BYTE*>(buf),
                                           sizeof buf - sizeof(wchar_t) * 2, nullptr))
        return false;
    for (const wchar_t* p = buf; *p; p += wcslen(p) + 1)
        if (_wcsicmp(p, kHwId) == 0) return true;
    return false;
}

// Calls fn(set, dev) for every existing MicPick device node; returns how many were found.
template <class F>
int ForEachDevice(F fn) {
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    SP_DEVINFO_DATA dev{sizeof dev};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); ++i)
        if (HasHwId(set, dev)) {
            ++n;
            fn(set, dev);
        }
    SetupDiDestroyDeviceInfoList(set);
    return n;
}

bool SecureBootOn() {
    DWORD v = 0, sz = sizeof v;
    return RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",
                        L"UEFISecureBootEnabled", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS && v != 0;
}

bool TestSigningOn() {
    wchar_t opts[1024] = {};
    DWORD sz = sizeof opts;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", L"SystemStartOptions", RRF_RT_REG_SZ,
                     nullptr, opts, &sz) != ERROR_SUCCESS)
        return false;
    _wcsupr_s(opts);
    return wcsstr(opts, L"TESTSIGNING") != nullptr;
}

int Install(const wchar_t* infArg) {
    wchar_t inf[MAX_PATH];
    if (!GetFullPathNameW(infArg, MAX_PATH, inf, nullptr) || GetFileAttributesW(inf) == INVALID_FILE_ATTRIBUTES) {
        std::fprintf(stderr, "error: INF not found\n");
        return 1;
    }
    if (ForEachDevice([](HDEVINFO, SP_DEVINFO_DATA&) {}) == 0) {
        GUID cls;
        wchar_t clsName[MAX_CLASS_NAME_LEN];
        if (!SetupDiGetINFClassW(inf, &cls, clsName, MAX_CLASS_NAME_LEN, nullptr)) return Fail("SetupDiGetINFClass");
        HDEVINFO set = SetupDiCreateDeviceInfoList(&cls, nullptr);
        if (set == INVALID_HANDLE_VALUE) return Fail("SetupDiCreateDeviceInfoList");
        SP_DEVINFO_DATA dev{sizeof dev};
        const wchar_t hwids[] = L"ROOT\\MicPickVAD\0";  // REG_MULTI_SZ
        bool ok = SetupDiCreateDeviceInfoW(set, clsName, &cls, nullptr, nullptr, DICD_GENERATE_ID, &dev) &&
                  SetupDiSetDeviceRegistryPropertyW(set, &dev, SPDRP_HARDWAREID, reinterpret_cast<const BYTE*>(hwids),
                                                    sizeof hwids) &&
                  SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, &dev);
        DWORD err = GetLastError();
        SetupDiDestroyDeviceInfoList(set);
        if (!ok) {
            SetLastError(err);
            return Fail("creating the device node");
        }
    }
    BOOL reboot = FALSE;
    if (!UpdateDriverForPlugAndPlayDevicesW(nullptr, kHwId, inf, INSTALLFLAG_FORCE, &reboot))
        return Fail("UpdateDriverForPlugAndPlayDevices");
    std::printf("driver installed%s\n", reboot ? " (restart required)" : "");
    return 0;
}

int Uninstall() {
    BOOL reboot = FALSE;
    int n = ForEachDevice([&](HDEVINFO set, SP_DEVINFO_DATA& dev) {
        BOOL r = FALSE;
        DiUninstallDevice(nullptr, set, &dev, 0, &r);
        reboot |= r;
    });
    // Remove our package(s) from the driver store: oem*.inf whose catalog is micpickvad.cat.
    wchar_t winInf[MAX_PATH];
    GetWindowsDirectoryW(winInf, MAX_PATH);
    std::wstring dir = std::wstring(winInf) + L"\\INF\\";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"oem*.inf").c_str(), &fd);
    int removed = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            wchar_t cat[MAX_PATH] = {};
            GetPrivateProfileStringW(L"Version", L"CatalogFile", L"", cat, MAX_PATH, (dir + fd.cFileName).c_str());
            if (_wcsicmp(cat, L"micpickvad.cat") == 0 && SetupUninstallOEMInfW(fd.cFileName, SUOI_FORCEDELETE, nullptr))
                ++removed;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::printf("removed %d device(s), %d driver package(s)%s\n", n, removed, reboot ? " (restart required)" : "");
    return 0;
}

int Status() {
    const bool sb = SecureBootOn(), ts = TestSigningOn();
    int devices = 0;
    ULONG status = 0, problem = 0;
    ForEachDevice([&](HDEVINFO, SP_DEVINFO_DATA& dev) {
        ++devices;
        CM_Get_DevNode_Status(&status, &problem, dev.DevInst, 0);
    });
    std::printf("secure_boot=%d test_signing=%d devices=%d problem=%lu\n", sb, ts, devices, problem);
    // This build's driver is test-signed: it loads only with test signing on (which needs Secure Boot off).
    return ts ? 0 : 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc >= 3 && _wcsicmp(argv[1], L"install") == 0) return Install(argv[2]);
    if (argc >= 2 && _wcsicmp(argv[1], L"uninstall") == 0) return Uninstall();
    if (argc >= 2 && _wcsicmp(argv[1], L"status") == 0) return Status();
    std::fprintf(stderr, "usage: micpick-driver-setup install <inf> | uninstall | status\n");
    return 1;
}
