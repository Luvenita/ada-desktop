#include "pch.h"
#include "lib/windows/shell.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"
#include "lib/windows/os-version.h"

#include <atomic>
#include <thread>

namespace ada::sys::shell {
namespace {

std::wstring state_file() { return local_data_dir() + L"\\taskbar_state.txt"; }

// Original taskbar auto-hide state, -1 = not saved yet.
int read_saved_state() {
    HANDLE h = CreateFileW(state_file().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return -1;
    char buf[16]{};
    DWORD rd = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &rd, nullptr);
    CloseHandle(h);
    return rd ? atoi(buf) : -1;
}
void write_saved_state(int v) {
    HANDLE h = CreateFileW(state_file().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    char buf[16];
    int n = sprintf_s(buf, "%d", v);
    DWORD w;
    WriteFile(h, buf, (DWORD)n, &w, nullptr);
    CloseHandle(h);
}

std::vector<HWND> taskbar_windows() {
    std::vector<HWND> v;
    if (HWND h = FindWindowW(L"Shell_TrayWnd", nullptr)) v.push_back(h);
    HWND s = nullptr;
    while ((s = FindWindowExW(nullptr, s, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) v.push_back(s);
    return v;
}

UINT get_autohide_state() {
    APPBARDATA abd{sizeof(abd)};
    return (UINT)SHAppBarMessage(ABM_GETSTATE, &abd);
}
void set_autohide_state(UINT st) {
    // Every ABM_SETSTATE makes Explorer re-lay out the taskbar and notify all app bars: only when needed.
    if (get_autohide_state() == st) return;
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    abd.lParam = st;
    SHAppBarMessage(ABM_SETSTATE, &abd);
}

HWND find_osd() {
    if (os::new_shell_flyouts()) return nullptr; // Windows 11 22H2+ flyout cannot be hidden by another app
    HWND host = nullptr;
    while ((host = FindWindowExW(nullptr, host, L"NativeHWNDHost", L"")) != nullptr) {
        if (FindWindowExW(host, nullptr, L"DirectUIHWND", L"")) return host;
    }
    return nullptr;
}

bool g_osdHidden = false;
std::atomic<int> g_taskbarMode{-1};
HWINEVENTHOOK g_tbHook = nullptr;

// ---- keyboard hook -------------------------------------------------------------------
std::thread g_hookThread;
DWORD g_hookThreadId = 0;
HHOOK g_hook = nullptr;
std::function<void()> g_onWinA;
std::atomic<bool> g_hookEnabled{true};
bool g_winDown = false;
bool g_comboUsed = false;
bool g_aSwallowed = false;
bool g_otherKey = false;              // another key went down while Win was held (Win+D, Win+E ...)
std::function<void()> g_onWin;        // lone Win press (Ada Start menu)
std::atomic<bool> g_startEnabled{false};

LRESULT CALLBACK ll_keyboard(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
        bool injected = (k->flags & LLKHF_INJECTED) != 0;
        bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
        bool up = wp == WM_KEYUP || wp == WM_SYSKEYUP;
        if (!injected) {
            if (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN) {
                if (down) {
                    if (!g_winDown) {
                        g_comboUsed = false;
                        g_otherKey = false;
                    }
                    g_winDown = true;
                } else if (up) {
                    g_winDown = false;
                    bool mouseHeld = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
                    if (!g_comboUsed && !g_otherKey && !mouseHeld && g_startEnabled && g_onWin) {
                        // A lone Win tap: open Ada's launcher instead of the Windows Start menu. Swallow
                        // this key-up and replay it after an unassigned "mask" key, so the shell sees a
                        // Win+<key> combination and keeps its own menu closed.
                        INPUT in[3]{};
                        for (auto& i : in) i.type = INPUT_KEYBOARD;
                        in[0].ki.wVk = in[1].ki.wVk = 0xE8;
                        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                        in[2].ki.wVk = (WORD)k->vkCode;
                        in[2].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
                        SendInput(3, in, sizeof(INPUT));
                        ui_post(g_onWin);
                        return 1;
                    }
                    if (g_comboUsed) {
                        // Prevent the Start menu from opening on the lone Win key-up.
                        INPUT in[2]{};
                        in[0].type = in[1].type = INPUT_KEYBOARD;
                        in[0].ki.wVk = in[1].ki.wVk = 0xE8; // unassigned VK
                        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                        SendInput(2, in, sizeof(INPUT));
                        g_comboUsed = false;
                    }
                }
            } else if (down && g_winDown && k->vkCode != 'A') {
                g_otherKey = true;
            }
            if (k->vkCode == 'A' && g_hookEnabled) {
                bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                if (down && g_winDown && !ctrl && !alt && !shift) {
                    g_comboUsed = true;
                    g_aSwallowed = true;
                    if (g_onWinA) ui_post(g_onWinA);
                    return 1;
                }
                if (up && g_aSwallowed) {
                    g_aSwallowed = false;
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(g_hook, code, wp, lp);
}

} // namespace

void apply_taskbar_mode(TaskbarMode mode) {
    g_taskbarMode = (int)mode;
    int saved = read_saved_state();
    if (mode != TaskbarMode::Visible && saved < 0) {
        saved = (int)get_autohide_state();
        write_saved_state(saved);
    }
    auto bars = taskbar_windows();
    switch (mode) {
    case TaskbarMode::Visible:
        restore_taskbar();
        break;
    case TaskbarMode::AutoHide:
        for (HWND h : bars) if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);
        set_autohide_state(ABS_AUTOHIDE | (saved >= 0 ? ((UINT)saved & ABS_ALWAYSONTOP) : 0));
        break;
    case TaskbarMode::Hidden:
        // Auto-hide frees the work area; hiding the window keeps it from ever sliding in.
        set_autohide_state(ABS_AUTOHIDE);
        // Explorer re-shows the bar asynchronously after an appbar state change: hide again.
        for (int delay : {0, 150, 400, 1000}) {
            if (delay) Sleep(delay);
            if (g_taskbarMode != (int)TaskbarMode::Hidden) break;
            for (HWND h : taskbar_windows()) if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE);
        }
        break;
    }
}

void start_taskbar_guard() {
    if (g_tbHook) return;
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD pid = 0;
    if (tray) GetWindowThreadProcessId(tray, &pid);
    // Explorer shows the bar again on some events (Start menu, resolution change): keep it hidden.
    g_tbHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr,
        [](HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG, DWORD, DWORD) {
            if (obj != OBJID_WINDOW || !h || g_taskbarMode != (int)TaskbarMode::Hidden) return;
            wchar_t cls[32];
            GetClassNameW(h, cls, 32);
            if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd")) ShowWindow(h, SW_HIDE);
        },
        pid, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void stop_taskbar_guard() {
    if (g_tbHook) UnhookWinEvent(g_tbHook);
    g_tbHook = nullptr;
}

void restore_taskbar() {
    g_taskbarMode = (int)TaskbarMode::Visible;
    int saved = read_saved_state();
    for (HWND h : taskbar_windows()) if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);
    if (saved >= 0) {
        set_autohide_state((UINT)saved);
        DeleteFileW(state_file().c_str());
    }
}

void set_volume_osd_hidden(bool hidden) {
    HWND osd = find_osd();
    if (!osd) return; // created lazily by Windows on the first volume change; we retry then.
    if (hidden) {
        ShowWindow(osd, SW_MINIMIZE);
        g_osdHidden = true;
    } else if (g_osdHidden) {
        ShowWindow(osd, SW_RESTORE);
        g_osdHidden = false;
    }
}

void restore_volume_osd() {
    if (HWND osd = find_osd()) ShowWindow(osd, SW_RESTORE);
    g_osdHidden = false;
}

bool appbar_register(HWND hwnd, UINT callbackMsg) {
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = hwnd;
    abd.uCallbackMessage = callbackMsg;
    return SHAppBarMessage(ABM_NEW, &abd) != FALSE;
}

void appbar_set_top(HWND hwnd, const RECT& monitor, int heightPx) {
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = hwnd;
    abd.uEdge = ABE_TOP;
    abd.rc = monitor;
    abd.rc.bottom = monitor.top + heightPx;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.bottom = abd.rc.top + heightPx;
    SHAppBarMessage(ABM_SETPOS, &abd);
}

void appbar_set_bottom(HWND hwnd, const RECT& monitor, int heightPx) {
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = hwnd;
    abd.uEdge = ABE_BOTTOM;
    abd.rc = monitor;
    abd.rc.top = monitor.bottom - heightPx;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.top = abd.rc.bottom - heightPx;
    SHAppBarMessage(ABM_SETPOS, &abd);
}

void appbar_unregister(HWND hwnd) {
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = hwnd;
    SHAppBarMessage(ABM_REMOVE, &abd);
}

void start_key_hook(std::function<void()> onWinA) {
    if (g_hookThread.joinable()) return;
    g_onWinA = std::move(onWinA);
    g_hookThread = std::thread([] {
        g_hookThreadId = GetCurrentThreadId();
        // Highest priority: a slow LL hook delays every key press system-wide.
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, ll_keyboard, GetModuleHandleW(nullptr), 0);
        if (!g_hook) ADA_LOG(L"keyboard hook failed %lu", GetLastError());
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        }
        if (g_hook) UnhookWindowsHookEx(g_hook);
        g_hook = nullptr;
    });
}

void stop_key_hook() {
    if (!g_hookThread.joinable()) return;
    PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
    g_hookThread.join();
}

void set_key_hook_enabled(bool enabled) { g_hookEnabled = enabled; }

void set_start_hook(std::function<void()> onWin) { g_onWin = std::move(onWin); }
void set_start_hook_enabled(bool enabled) { g_startEnabled = enabled; }

void set_autostart(bool on) {
    HKEY key;
    LSTATUS st = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                               KEY_SET_VALUE | KEY_QUERY_VALUE, &key);
    if (st != ERROR_SUCCESS) {
        ADA_LOG(L"autostart: cannot open the Run key (%ld)", (long)st);
        return;
    }
    if (on) {
        wchar_t exe[MAX_PATH * 2];
        GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
        std::wstring v = L"\"" + std::wstring(exe) + L"\"";
        st = RegSetValueExW(key, L"Ada", 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()),
                            (DWORD)((v.size() + 1) * sizeof(wchar_t)));
        ADA_LOG(L"autostart on: %s (%ld)", v.c_str(), (long)st);
    } else if (RegQueryValueExW(key, L"Ada", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        st = RegDeleteValueW(key, L"Ada");
        ADA_LOG(L"autostart off (%ld)", (long)st);
    }
    RegCloseKey(key);
}

void emergency_restore() {
    restore_taskbar();
    restore_volume_osd();
}

void spawn_watchdog() {
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --watchdog " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                       nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        ADA_LOG(L"watchdog spawn failed %lu", GetLastError());
    }
}

int watchdog_main(unsigned long parentPid) {
    HANDLE parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parentPid);
    if (!parent) return 0;
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); // trim: we only wait
    WaitForSingleObject(parent, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(parent, &code);
    FILETIME created{}, exited{}, kt{}, ut{};
    GetProcessTimes(parent, &created, &exited, &kt, &ut);
    CloseHandle(parent);
    ULONGLONG lifetimeMs = ((((ULONGLONG)exited.dwHighDateTime << 32) | exited.dwLowDateTime) -
                            (((ULONGLONG)created.dwHighDateTime << 32) | created.dwLowDateTime)) / 10000;
    if (code != 0) {
        // Crash or restart request: make sure the user is never left without a taskbar.
        emergency_restore();
    }
    // Relaunch after a requested restart, or after a crash of a session that ran for a while
    // (never loop on a crash at startup).
    if (code == (DWORD)kRestartExitCode || (code != 0 && code != 1 && lifetimeMs > 20000)) {
        // Relaunch Ada (after a GPU device loss restart or an unexpected crash).
        Sleep(800);
        wchar_t exe[MAX_PATH * 2];
        GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
        std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --relaunched";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}

void force_foreground(HWND hwnd) {
    if (GetForegroundWindow() == hwnd) return;
    // 1) Allowed directly when our process received the last input (menu bar click).
    if (SetForegroundWindow(hwnd) && GetForegroundWindow() == hwnd) {
        SetFocus(hwnd);
        return;
    }
    // 2) Share the input state with the current foreground thread.
    HWND fg = GetForegroundWindow();
    DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    DWORD me = GetCurrentThreadId();
    if (fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE)) {
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        AttachThreadInput(me, fgThread, FALSE);
        if (GetForegroundWindow() == hwnd) return;
    }
    // 3) Last resort: a synthetic Alt tap lifts the foreground lock.
    INPUT in[2]{};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
}

} // namespace ada::sys::shell
