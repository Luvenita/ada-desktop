#include "pch.h"
#include "lib/windows/power.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"

#include <powrprof.h>

namespace ada::sys {

ULONG CALLBACK Power::callback(PVOID ctx, ULONG type, PVOID setting) {
    auto* self = static_cast<Power*>(ctx);
    if (type == PBT_POWERSETTINGCHANGE && setting) {
        auto* p = static_cast<POWERBROADCAST_SETTING*>(setting);
        if (IsEqualGUID(p->PowerSetting, GUID_SESSION_DISPLAY_STATUS)) {
            if (p->DataLength >= sizeof(DWORD)) {
                self->displayOn_ = *reinterpret_cast<const DWORD*>(p->Data) != 0 /*PowerMonitorOff*/;
                ui_post([] {}); // wakes the frame loop
            }
            return 0;
        }
    }
    if (!self->pending_.exchange(true)) {
        ui_post([self] {
            self->pending_ = false;
            self->refresh();
        });
    }
    return 0;
}

bool Power::init() {
    SYSTEM_POWER_STATUS sps{};
    GetSystemPowerStatus(&sps);
    refresh();
    static DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS params;
    params.Callback = &Power::callback;
    params.Context = this;
    const GUID* guids[] = {&GUID_BATTERY_PERCENTAGE_REMAINING, &GUID_ACDC_POWER_SOURCE, &GUID_POWER_SAVING_STATUS,
                           &GUID_SESSION_DISPLAY_STATUS};
    for (int i = 0; i < (int)std::size(guids); ++i) {
        HPOWERNOTIFY h = nullptr;
        if (PowerSettingRegisterNotification(guids[i], DEVICE_NOTIFY_CALLBACK, (HANDLE)&params, (PHPOWERNOTIFY)&h) ==
            ERROR_SUCCESS)
            h_[i] = h;
    }
    return true;
}

void Power::shutdown() {
    for (auto& h : h_) {
        if (h) PowerSettingUnregisterNotification(h);
        h = nullptr;
    }
}

void Power::refresh() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return;
    BatteryState s;
    s.hasBattery = !(sps.BatteryFlag & 128) && sps.BatteryFlag != 255 && sps.BatteryLifePercent != 255;
    s.percent = sps.BatteryLifePercent == 255 ? 100 : sps.BatteryLifePercent;
    s.acOnline = sps.ACLineStatus == 1;
    s.charging = (sps.BatteryFlag & 8) != 0 || (s.acOnline && s.percent < 100);
    s.secondsLeft = sps.BatteryLifeTime == (DWORD)-1 ? -1 : (int)sps.BatteryLifeTime;
    s.saver = sps.SystemStatusFlag == 1;
    if (s == state_) return;
    BatteryState before = state_;
    state_ = s;
    if (on_changed) on_changed(before, s);
}

static void enable_shutdown_privilege() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return;
    TOKEN_PRIVILEGES tp{};
    LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
    CloseHandle(token);
}

void Power::sleep() {
    enable_shutdown_privilege();
    SetSuspendState(FALSE, FALSE, FALSE);
}
void Power::restart() {
    enable_shutdown_privilege();
    ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED);
}
void Power::power_off() {
    enable_shutdown_privilege();
    ExitWindowsEx(EWX_SHUTDOWN | EWX_POWEROFF | EWX_HYBRID_SHUTDOWN, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED);
}
void Power::sign_out() { ExitWindowsEx(EWX_LOGOFF, 0); }
void Power::lock() { LockWorkStation(); }

} // namespace ada::sys
