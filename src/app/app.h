#pragma once
// Application layer: the composition root. App owns every system service and every surface, wires them
// together and is the only place that knows about more than one feature. Features reach shared state and
// other features exclusively through this class (see docs/architecture.md).
#include "stores/timer.h"
#include "lib/windows/apps.h"
#include "lib/windows/audio.h"
#include "lib/windows/bluetooth.h"
#include "lib/windows/brightness.h"
#include "features/launcher/api/catalog.h"
#include "features/island/api/lyrics.h"
#include "lib/windows/media.h"
#include "lib/windows/network.h"
#include "features/panels/api/notes.h"
#include "lib/windows/power.h"
#include "features/island/api/shelf.h"
#include "features/focus-timer/api/alarm-sounds.h"

namespace ada {

namespace ui {
class MenuBar;
class Island;
class ControlCenter;
class Popover;
class SettingsWindow;
class Dock;
class Launcher;
class FocusPanel;
} // namespace ui

enum class Panel { None, ControlCenter, Sound, Bluetooth, Wifi, Battery, Power, Menu, Calendar };

class App {
public:
    static App& get();
    int run(const std::wstring& cmdline);
    void quit(int code = 0);
    void restart();

    // --- services ---
    sys::Audio audio;
    sys::Media media;
    sys::Power power;
    sys::Wifi wifi;
    sys::Radios radios;
    sys::Bluetooth bluetooth;
    sys::Brightness brightness;
    sys::Notes notes;
    sys::Shelf shelf;
    sys::Apps apps;
    sys::Catalog catalog;
    sys::Sounds sounds;

    // --- lyrics (UI thread) ---
    std::shared_ptr<const sys::Lyrics> lyrics;
    bool lyricsLoading = false;
    bool lyricsMode = false; // island shows lyrics instead of controls

    // --- timer ---
    TimerState timer;
    void timer_start(int seconds);
    void timer_toggle_pause();
    void timer_cancel();
    int timer_remaining_ms() const;

    // --- focus (pomodoro) ---
    FocusState focus;
    int focus_total_ms() const;          // length of the current mode (settings minutes)
    bool focus_running() const;          // owned, active and not paused
    void focus_toggle();                 // start / pause / resume
    void focus_reset();                  // stop, back to the full length of the current mode
    void focus_skip();                   // finish the current mode now and switch to the other one
    void focus_set_mode(bool breakMode); // stops a running session of the other mode
    void focus_adjust(int deltaMinutes); // only while not running
    void toggle_focus_panel(int anchorXpx);
    ui::FocusPanel* focus_panel() const { return focusPanel_.get(); }

    // --- panels ---
    void toggle_panel(Panel p, int anchorXpx);
    void close_panels(Panel except = Panel::None);
    Panel open_panel() const { return openPanel_; }
    void open_settings();

    // --- geometry ---
    RECT monitor() const { return monitor_; }
    float scale() const { return scale_; }
    int bar_height_px() const;
    bool fullscreen() const { return fullscreen_; }
    void set_fullscreen(bool fs);

    ui::MenuBar* bar() const { return bar_.get(); }
    ui::Island* island() const { return island_.get(); }
    ui::Dock* dock() const { return dock_.get(); }
    ui::Launcher* launcher() const { return launcher_.get(); }
    void toggle_launcher();

    // --- cross-feature actions (features call these instead of including each other) ---
    void refresh_bar();                 // menu bar repaint (status icons changed)
    void sync_bar_active_panel();       // menu bar highlights the item of the open panel
    void show_shelf();                  // island opens the file shelf

    void wake(); // wake the frame loop (after state changes from callbacks)
    void on_display_change();
    void on_lyrics_requested();

    // Developer tooling (driven by the registered "Ada.Debug" window message).
    void debug_command(int cmd, int arg);
    void snapshot(const std::wstring& path);
    bool snapshotWallpaper_ = false;
    bool debugFocusPin_ = false; // focus widget ignores focus loss (snapshot tooling)
    void set_demo(bool on);      // README screenshot mode with sample data (config/demo.h)

private:
    App() = default;
    bool init();
    void shutdown();
    int loop();
    void on_media_changed();
    struct { unsigned loops = 0, frames = 0, commits = 0; } perf_; // counters for the developer command 80
    void fetch_lyrics_if_needed();
    void apply_settings();
    void update_monitor();

    std::unique_ptr<ui::MenuBar> bar_;
    std::unique_ptr<ui::Island> island_;
    std::unique_ptr<ui::ControlCenter> cc_;
    std::unique_ptr<ui::Dock> dock_;
    std::unique_ptr<ui::Popover> popover_;
    std::unique_ptr<ui::Launcher> launcher_;
    std::unique_ptr<ui::FocusPanel> focusPanel_;
    std::unique_ptr<ui::SettingsWindow> settingsWnd_;
    Panel openPanel_ = Panel::None;
    RECT monitor_{};
    float scale_ = 1.f;
    bool fullscreen_ = false;
    bool running_ = true;
    int exitCode_ = 0;
    std::wstring lyricsKey_;
    ULONGLONG lastPanelClose_ = 0;
    Panel lastClosedPanel_ = Panel::None;
};

} // namespace ada
