#pragma once
// Wi-Fi (Native WLAN API) and radio switches (Windows.Devices.Radios).
#include <functional>
#include <string>
#include <vector>
#include <memory>

namespace ada::sys {

struct WifiNetwork {
    std::wstring ssid;
    int signal = 0;          // 0..100
    bool secured = false;
    bool connected = false;
    bool hasProfile = false; // a saved profile exists -> can connect without password
};

class Wifi {
public:
    Wifi();
    ~Wifi();
    bool init();                       // UI thread. Opens WLAN handle, registers notifications.
    void shutdown();

    bool available() const;            // a WLAN interface exists
    bool connected() const;
    std::wstring current_ssid() const;
    int signal_quality() const;        // 0..100 of the connected network, 0 if none

    void scan_async();                 // triggers WlanScan; results arrive via on_changed
    std::vector<WifiNetwork> networks() const; // deduplicated by SSID, strongest first, connected first
    bool connect(const std::wstring& ssid);    // uses the saved profile; false if none
    void disconnect();

    // Called on the UI thread (via ada::ui_post) whenever connection state, signal
    // or scan results change. Must never be invoked re-entrantly from inside a WLAN callback.
    std::function<void()> on_changed;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

enum class RadioKind { WiFi, Bluetooth };

class Radios {
public:
    Radios();
    ~Radios();
    bool init();                       // requests access + enumerates radios (async, non-blocking)
    void shutdown();
    bool available(RadioKind k) const;
    bool is_on(RadioKind k) const;
    void set_on(RadioKind k, bool on); // async; state change reported through on_changed
    // "Airplane mode": turns every radio off (remembering previous states) / restores them.
    bool airplane() const;
    void set_airplane(bool on);
    std::function<void()> on_changed; // UI thread

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace ada::sys
