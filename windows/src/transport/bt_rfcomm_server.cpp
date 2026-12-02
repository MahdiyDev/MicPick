#include "bt_rfcomm_server.h"

// Winsock must come before windows.h.
#include <winsock2.h>
#include <ws2bth.h>
#include <windows.h>
#include <bluetoothapis.h>

#include <atomic>
#include <cstdio>
#include <mutex>

#include "../protocol/micpick_protocol.h"

namespace micpick {
namespace {

GUID ServiceGuid() {
    const auto& b = proto::kServiceUuidBytes;
    GUID g{};
    g.Data1 = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
    g.Data2 = static_cast<unsigned short>((b[4] << 8) | b[5]);
    g.Data3 = static_cast<unsigned short>((b[6] << 8) | b[7]);
    for (int i = 0; i < 8; ++i) g.Data4[i] = b[8 + i];
    return g;
}

std::string FormatBtAddr(BTH_ADDR a) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02X:%02X:%02X:%02X:%02X:%02X", unsigned((a >> 40) & 0xFF),
                  unsigned((a >> 32) & 0xFF), unsigned((a >> 24) & 0xFF), unsigned((a >> 16) & 0xFF),
                  unsigned((a >> 8) & 0xFF), unsigned(a & 0xFF));
    return buf;
}

std::string LookupDeviceName(BTH_ADDR addr) {
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    info.Address.ullLong = addr;
    if (BluetoothGetDeviceInfo(nullptr, &info) == ERROR_SUCCESS && info.szName[0] != 0)
        return WideToUtf8(info.szName);
    return {};
}

class BtConnection final : public Connection {
public:
    BtConnection(SOCKET s, std::string peer, BTH_ADDR addr) : s_(s), peer_(std::move(peer)), addr_(addr) {}
    uint64_t PeerAddress() const override { return addr_; }
    ~BtConnection() override {
        Shutdown();
        closesocket(s_);
    }

    int Read(std::span<uint8_t> buf, int timeout_ms) override {
        if (shut_.load()) return -1;
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(s_, &rs);
        timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
        int r = select(0, &rs, nullptr, nullptr, &tv);
        if (r == 0) return 0;
        if (r == SOCKET_ERROR) return -1;
        int n = recv(s_, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0);
        return n > 0 ? n : -1;  // 0 = orderly close
    }

    bool WriteAll(std::span<const uint8_t> d) override {
        std::lock_guard lk(write_mu_);
        size_t off = 0;
        while (off < d.size()) {
            if (shut_.load()) return false;
            int n = send(s_, reinterpret_cast<const char*>(d.data() + off), static_cast<int>(d.size() - off), 0);
            if (n == SOCKET_ERROR) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }

    void Shutdown() override {
        if (!shut_.exchange(true)) shutdown(s_, SD_BOTH);
    }

    std::string PeerName() const override { return peer_; }

private:
    SOCKET s_;
    std::string peer_;
    BTH_ADDR addr_;
    std::mutex write_mu_;
    std::atomic<bool> shut_{false};
};

}  // namespace

WinsockInit::WinsockInit() {
    WSADATA d;
    ok = WSAStartup(MAKEWORD(2, 2), &d) == 0;
}
WinsockInit::~WinsockInit() {
    if (ok) WSACleanup();
}

struct BtRfcommServer::Impl {
    std::mutex mu;
    SOCKET listener = INVALID_SOCKET;
    SOCKADDR_BTH local{};
    GUID guid{};
    bool registered = false;
};

BtRfcommServer::BtRfcommServer() : impl_(std::make_unique<Impl>()) {}
BtRfcommServer::~BtRfcommServer() { Stop(); }

bool BtRfcommServer::running() const {
    std::lock_guard lk(impl_->mu);
    return impl_->listener != INVALID_SOCKET;
}

bool BtRfcommServer::Start(std::string* error) {
    std::lock_guard lk(impl_->mu);
    auto fail = [&](const char* what) {
        int code = WSAGetLastError();
        if (error) *error = std::string(what) + ": " + LastErrorText(code);
        if (impl_->listener != INVALID_SOCKET) {
            closesocket(impl_->listener);
            impl_->listener = INVALID_SOCKET;
        }
        return false;
    };

    impl_->listener = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
    if (impl_->listener == INVALID_SOCKET) return fail("socket(AF_BTH)");

    // Require an authenticated + encrypted link (the phone must be paired).
    ULONG on = TRUE;
    setsockopt(impl_->listener, SOL_RFCOMM, SO_BTH_AUTHENTICATE, reinterpret_cast<const char*>(&on), sizeof on);
    setsockopt(impl_->listener, SOL_RFCOMM, SO_BTH_ENCRYPT, reinterpret_cast<const char*>(&on), sizeof on);

    SOCKADDR_BTH sa{};
    sa.addressFamily = AF_BTH;
    sa.port = BT_PORT_ANY;
    if (bind(impl_->listener, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == SOCKET_ERROR) return fail("bind");
    int len = sizeof sa;
    if (getsockname(impl_->listener, reinterpret_cast<sockaddr*>(&sa), &len) == SOCKET_ERROR)
        return fail("getsockname");
    if (listen(impl_->listener, 4) == SOCKET_ERROR) return fail("listen");
    impl_->local = sa;
    channel_ = sa.port;

    impl_->guid = ServiceGuid();
    CSADDR_INFO csa{};
    csa.LocalAddr.lpSockaddr = reinterpret_cast<LPSOCKADDR>(&impl_->local);
    csa.LocalAddr.iSockaddrLength = sizeof(SOCKADDR_BTH);
    csa.iSocketType = SOCK_STREAM;
    csa.iProtocol = BTHPROTO_RFCOMM;

    WSAQUERYSETW qs{};
    qs.dwSize = sizeof qs;
    qs.lpszServiceInstanceName = const_cast<LPWSTR>(L"MicPick Microphone");
    qs.lpszComment = const_cast<LPWSTR>(L"MicPick Android microphone receiver");
    qs.lpServiceClassId = &impl_->guid;
    qs.dwNameSpace = NS_BTH;
    qs.dwNumberOfCsAddrs = 1;
    qs.lpcsaBuffer = &csa;
    if (WSASetServiceW(&qs, RNRSERVICE_REGISTER, 0) == SOCKET_ERROR) return fail("WSASetService(register SDP)");
    impl_->registered = true;
    return true;
}

void BtRfcommServer::Stop() {
    std::lock_guard lk(impl_->mu);
    if (impl_->registered) {
        CSADDR_INFO csa{};
        csa.LocalAddr.lpSockaddr = reinterpret_cast<LPSOCKADDR>(&impl_->local);
        csa.LocalAddr.iSockaddrLength = sizeof(SOCKADDR_BTH);
        csa.iSocketType = SOCK_STREAM;
        csa.iProtocol = BTHPROTO_RFCOMM;
        WSAQUERYSETW qs{};
        qs.dwSize = sizeof qs;
        qs.lpszServiceInstanceName = const_cast<LPWSTR>(L"MicPick Microphone");
        qs.lpServiceClassId = &impl_->guid;
        qs.dwNameSpace = NS_BTH;
        qs.dwNumberOfCsAddrs = 1;
        qs.lpcsaBuffer = &csa;
        WSASetServiceW(&qs, RNRSERVICE_DELETE, 0);
        impl_->registered = false;
    }
    if (impl_->listener != INVALID_SOCKET) {
        closesocket(impl_->listener);
        impl_->listener = INVALID_SOCKET;
    }
}

std::unique_ptr<Connection> BtRfcommServer::Accept(int timeout_ms) {
    SOCKET l;
    {
        std::lock_guard lk(impl_->mu);
        l = impl_->listener;
    }
    if (l == INVALID_SOCKET) return nullptr;
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(l, &rs);
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    if (select(0, &rs, nullptr, nullptr, &tv) <= 0) return nullptr;

    SOCKADDR_BTH remote{};
    int len = sizeof remote;
    SOCKET c = accept(l, reinterpret_cast<sockaddr*>(&remote), &len);
    if (c == INVALID_SOCKET) return nullptr;
    std::string name = LookupDeviceName(remote.btAddr);
    std::string peer = (name.empty() ? std::string("Unknown device") : name) + " [" + FormatBtAddr(remote.btAddr) + "]";
    return std::make_unique<BtConnection>(c, std::move(peer), remote.btAddr);
}

std::string FormatBtAddress(uint64_t addr) { return FormatBtAddr(static_cast<BTH_ADDR>(addr)); }

std::vector<PairedDeviceInfo> ListPairedDevices() {
    std::vector<PairedDeviceInfo> out;
    BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
    sp.dwSize = sizeof(sp);
    sp.fReturnAuthenticated = TRUE;
    sp.fReturnRemembered = TRUE;
    sp.fReturnConnected = TRUE;
    sp.fIssueInquiry = FALSE;  // cached only: no radio scan
    BLUETOOTH_DEVICE_INFO di{};
    di.dwSize = sizeof(di);
    HBLUETOOTH_DEVICE_FIND f = BluetoothFindFirstDevice(&sp, &di);
    if (!f) return out;
    do {
        if (di.fAuthenticated) {
            out.push_back({di.szName[0] ? WideToUtf8(di.szName) : FormatBtAddr(di.Address.ullLong),
                           di.Address.ullLong, di.fConnected != FALSE});
        }
        di.dwSize = sizeof(di);
    } while (BluetoothFindNextDevice(f, &di));
    BluetoothFindDeviceClose(f);
    return out;
}

bool IsBluetoothRadioAvailable(std::string* radio_name) {
    BLUETOOTH_FIND_RADIO_PARAMS p{sizeof(p)};
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND f = BluetoothFindFirstRadio(&p, &radio);
    if (!f) return false;
    BLUETOOTH_RADIO_INFO info{sizeof(info)};
    if (radio_name && BluetoothGetRadioInfo(radio, &info) == ERROR_SUCCESS) *radio_name = WideToUtf8(info.szName);
    CloseHandle(radio);
    BluetoothFindRadioClose(f);
    return true;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string LastErrorText(int code) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, static_cast<DWORD>(code), 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::string s = msg ? WideToUtf8(msg) : std::string();
    if (msg) LocalFree(msg);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s + " (" + std::to_string(code) + ")";
}

}  // namespace micpick
