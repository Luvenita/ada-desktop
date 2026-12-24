#pragma once
// Battery state (event-driven, no polling) and session power actions.
#include <functional>
#include "config/demo.h"

namespace ada::sys {

struct BatteryState {
    bool hasBattery = false;
    int percent = 100;
    bool charging = false;
    bool acOnline = true;
    int secondsLeft = -1;   // -1 unknown
    bool saver = false;
    bool operator==(const BatteryState&) const = default;
};

class Power {
public:
    bool init();
    void shutdown();
    BatteryState state() const {
        if (demo_on()) return BatteryState{true, 82, false, false, 4 * 3600 + 25 * 60, false}; // sample (config/demo.h)
        return state_;
    }
    // False while the screen is switched off (idle, lid closed): nothing needs to be drawn then.
    bool display_on() const { return displayOn_; }
    std::function<void(const BatteryState& before, const BatteryState& now)> on_changed; // UI thread

    static void sleep();
    static void restart();
    static void power_off();
    static void sign_out();
    static void lock();

private:
    void refresh();
    static ULONG CALLBACK callback(PVOID ctx, ULONG type, PVOID setting);
    BatteryState state_;
    HPOWERNOTIFY h_[4]{};
    std::atomic<bool> displayOn_{true};
    std::atomic<bool> pending_{false};
};

} // namespace ada::sys
