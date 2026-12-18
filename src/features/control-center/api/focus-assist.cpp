#include "pch.h"
#include "features/control-center/api/focus-assist.h"
#include "lib/runtime/log.h"
#include "lib/windows/os-version.h"

namespace ada::sys {
namespace {

using WNF_STATE_NAME   = ULONG64;
using WNF_CHANGE_STAMP = ULONG;

constexpr WNF_STATE_NAME kWnfQuietHoursActiveProfileChanged = 0x0D83063EA3BF1C75ULL;

using PFN_NtQueryWnfStateData = LONG(NTAPI*)(
    const WNF_STATE_NAME* StateName,
    const void* TypeId,
    const void* ExplicitScope,
    WNF_CHANGE_STAMP* ChangeStamp,
    void* Buffer,
    ULONG* BufferSize);

using PFN_NtUpdateWnfStateData = LONG(NTAPI*)(
    const WNF_STATE_NAME* StateName,
    const void* Buffer,
    ULONG Length,
    const void* TypeId,
    const void* ExplicitScope,
    WNF_CHANGE_STAMP MatchingChangeStamp,
    ULONG CheckStamp);

struct WnfApi {
    PFN_NtQueryWnfStateData  query  = nullptr;
    PFN_NtUpdateWnfStateData update = nullptr;
};

const WnfApi& wnf_api() {
    static const WnfApi api = [] {
        WnfApi a{};
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) {
            a.query = reinterpret_cast<PFN_NtQueryWnfStateData>(
                GetProcAddress(ntdll, "NtQueryWnfStateData"));
            a.update = reinterpret_cast<PFN_NtUpdateWnfStateData>(
                GetProcAddress(ntdll, "NtUpdateWnfStateData"));
        }
        return a;
    }();
    return api;
}

} // namespace

bool focus_assist_supported() {
    if (os::new_shell_flyouts()) return false; // Windows 11 22H2+ "Do not disturb" uses a different store
    const auto& api = wnf_api();
    if (!api.query || !api.update) return false;

    WNF_STATE_NAME state = kWnfQuietHoursActiveProfileChanged;
    WNF_CHANGE_STAMP stamp = 0;
    DWORD value = 0;
    ULONG size = sizeof(value);
    LONG status = api.query(&state, nullptr, nullptr, &stamp, &value, &size);
    return status >= 0;
}

int focus_assist_mode() {
    if (os::new_shell_flyouts()) return -1;
    const auto& api = wnf_api();
    if (!api.query) return -1;

    WNF_STATE_NAME state = kWnfQuietHoursActiveProfileChanged;
    WNF_CHANGE_STAMP stamp = 0;
    DWORD value = 0;
    ULONG size = sizeof(value);
    LONG status = api.query(&state, nullptr, nullptr, &stamp, &value, &size);
    if (status < 0) {
        ADA_LOG(L"focus: NtQueryWnfStateData failed (0x%08X)", static_cast<unsigned>(status));
        return -1;
    }
    if (size == 0) return 0; // Unset WNF state defaults to Focus Assist Off.
    if (size < sizeof(DWORD)) {
        ADA_LOG(L"focus: unexpected WNF payload size %lu", size);
        return -1;
    }
    return static_cast<int>(value);
}

bool set_focus_assist_mode(int mode) {
    if (mode < 0 || mode > 2) {
        ADA_LOG(L"focus: invalid mode %d", mode);
        return false;
    }
    if (os::new_shell_flyouts()) return false;
    const auto& api = wnf_api();
    if (!api.update) return false;

    WNF_STATE_NAME state = kWnfQuietHoursActiveProfileChanged;
    DWORD value = static_cast<DWORD>(mode);
    LONG status = api.update(&state, &value, static_cast<ULONG>(sizeof(value)), nullptr, nullptr, 0, 0);
    if (status < 0) {
        ADA_LOG(L"focus: NtUpdateWnfStateData(%d) failed (0x%08X)", mode, static_cast<unsigned>(status));
        return false;
    }
    return true;
}

} // namespace ada::sys
