#pragma once
// (Volume flyout hiding is a no-op on Windows 11 22H2+, see os::new_shell_flyouts.)
// Integration with (and replacement of) built-in Windows shell components.
#include <functional>

#include "config/settings.h"

namespace ada::sys::shell {

// Taskbar: remembers the original state on first change so it can always be restored
// (also by the watchdog after a crash).
void apply_taskbar_mode(TaskbarMode mode);
void restore_taskbar();
void start_taskbar_guard(); // UI thread: re-hides the taskbar when Explorer shows it again
void stop_taskbar_guard();

// Windows 10 volume / media flyout ("NativeHWNDHost"). Safe to call repeatedly.
void set_volume_osd_hidden(bool hidden);
void restore_volume_osd();

// Top-edge AppBar so maximised windows don't go under the menu bar.
bool appbar_register(HWND hwnd, UINT callbackMsg);
void appbar_set_top(HWND hwnd, const RECT& monitor, int heightPx);
void appbar_set_bottom(HWND hwnd, const RECT& monitor, int heightPx); // Dock "always" mode
void appbar_unregister(HWND hwnd);

// Global Win+A (Action Center) replacement. Callback runs on the UI thread.
void start_key_hook(std::function<void()> onWinA);
void stop_key_hook();
void set_key_hook_enabled(bool enabled);
// Lone Win key: open Ada's launcher instead of the Windows Start menu (callback on the UI thread).
void set_start_hook(std::function<void()> onWin);
void set_start_hook_enabled(bool enabled);

void set_autostart(bool on);

// Undo every change we made to the shell (normal exit, crash handler, watchdog).
void emergency_restore();

// Crash safety: a second Ada.exe instance (--watchdog <pid>) restores the shell if we die,
// and relaunches Ada when it exits with kRestartExitCode.
constexpr int kRestartExitCode = 75;
void spawn_watchdog();
int watchdog_main(unsigned long parentPid);

// Brings `hwnd` to the foreground even when our process is in the background.
void force_foreground(HWND hwnd);

} // namespace ada::sys::shell
