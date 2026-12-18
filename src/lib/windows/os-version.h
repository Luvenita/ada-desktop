#pragma once
// Windows version checks. Ada is developed on Windows 10; Windows 11 differences are gated on these so the
// Windows 10 code paths stay exactly as they were.
#include <windows.h>

namespace ada::os {

// Real build number (RtlGetVersion is not affected by manifest-based version lying).
inline DWORD build() {
    static const DWORD b = [] {
        using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
        OSVERSIONINFOW vi{sizeof(vi)};
        if (auto fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))
            if (fn(&vi) == 0) return vi.dwBuildNumber;
        return DWORD(0);
    }();
    return b;
}

inline bool is_win11() { return build() >= 22000; }

// Windows 11 22H2+: the volume/brightness flyout and "Focus assist" (now "Do not disturb") were rebuilt.
// The new flyout cannot be hidden by another app, and the old quiet-hours state no longer drives DND.
inline bool new_shell_flyouts() { return build() >= 22500; }

} // namespace ada::os
