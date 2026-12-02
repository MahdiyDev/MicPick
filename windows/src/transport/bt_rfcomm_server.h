// Bluetooth Classic RFCOMM server: listens on a dynamic channel and publishes an SDP record
// with the MicPick service UUID, so paired phones can connect by UUID.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "connection.h"

namespace micpick {

struct WinsockInit {
    WinsockInit();
    ~WinsockInit();
    WinsockInit(const WinsockInit&) = delete;
    WinsockInit& operator=(const WinsockInit&) = delete;
    bool ok = false;
};

class BtRfcommServer {
public:
    BtRfcommServer();
    ~BtRfcommServer();
    BtRfcommServer(const BtRfcommServer&) = delete;
    BtRfcommServer& operator=(const BtRfcommServer&) = delete;

    // Opens the listening socket and registers the SDP service record.
    bool Start(std::string* error);
    // Unregisters SDP and closes the listener (unblocks Accept). Thread-safe.
    void Stop();

    // Waits for a client. Returns nullptr on timeout or when stopped.
    std::unique_ptr<Connection> Accept(int timeout_ms);

    unsigned long channel() const { return channel_; }
    bool running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    unsigned long channel_ = 0;
};

struct PairedDeviceInfo {
    std::string name;
    uint64_t address = 0;
    bool connected = false;
};
// Devices paired (authenticated) with this PC.
std::vector<PairedDeviceInfo> ListPairedDevices();
std::string FormatBtAddress(uint64_t addr);

// True if at least one local Bluetooth radio is present and enabled.
bool IsBluetoothRadioAvailable(std::string* radio_name);

std::string WideToUtf8(const std::wstring& w);
std::string LastErrorText(int code);

}  // namespace micpick
