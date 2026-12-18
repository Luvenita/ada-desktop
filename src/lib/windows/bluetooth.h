#pragma once
// Paired Bluetooth devices (Windows.Devices.Enumeration).
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ada::sys {

enum class BtKind { Other, Audio, Phone, Input, Computer, Wearable };

struct BtDevice {
    std::wstring id;
    std::wstring name;
    bool connected = false;
    BtKind kind = BtKind::Other;
    int battery = -1; // 0..100 if known, else -1
};

class Bluetooth {
public:
    Bluetooth();
    ~Bluetooth();
    bool init();          // starts a DeviceWatcher for paired classic + BLE devices
    void shutdown();
    bool loading() const; // true until the initial enumeration completed
    std::vector<BtDevice> devices() const; // connected first, then by name
    void open_settings(); // ms-settings:bluetooth
    std::function<void()> on_changed; // UI thread (via ada::ui_post)

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace ada::sys
