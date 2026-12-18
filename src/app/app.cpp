#include "pch.h"
#include "app/app.h"
#include "lib/runtime/dispatch.h"
#include "lib/graphics/glass.h"
#include "lib/graphics/gfx.h"
#include "lib/runtime/log.h"
#include "config/settings.h"
#include "lib/graphics/surface.h"
#include "lib/windows/shell.h"
#include "features/control-center/components/control-center.h"
#include "features/dock/components/dock.h"
#include "features/focus-timer/components/focus-panel.h"
#include "lib/windows/os-version.h"
#include "config/demo.h"
#include "features/island/components/island.h"
#include "features/launcher/components/launcher.h"
#include "features/menu-bar/components/menu-bar.h"
#include "features/panels/components/popover.h"
#include "features/settings/components/settings-window.h"

#include <shellscalingapi.h>
#include <thread>

namespace ada {

App& App::get() {
    static App app;
    return app;
}

int App::bar_height_px() const { return (int)std::lround(ui::theme::kBarHeight * scale_); }

void App::update_monitor() {
    HMONITOR hm = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(hm, &mi);
    monitor_ = mi.rcMonitor;
    UINT dx = 96, dy = 96;
    GetDpiForMonitor(hm, MDT_EFFECTIVE_DPI, &dx, &dy);
    scale_ = dx / 96.f;
}

void App::wake() { PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0); }

bool App::init() {
    settings_load();
    notes.load();
    if (!gfx::init()) {
        MessageBoxW(nullptr, L"Ada could not initialise Direct3D / DirectComposition.", L"Ada", MB_ICONERROR);
        return false;
    }
    update_monitor();

    // --- services ---
    auto timed = [](const wchar_t* name, auto&& fn) {
        ULONGLONG t0 = GetTickCount64();
        fn();
        ULONGLONG ms = GetTickCount64() - t0;
        if (ms > 15) ADA_LOG(L"init %s took %llu ms", name, ms);
    };
    timed(L"audio", [&] { audio.init(); });
    timed(L"power", [&] { power.init(); });
    timed(L"media", [&] { media.init(); });
    timed(L"wifi", [&] { wifi.init(); });
    timed(L"radios", [&] { radios.init(); });
    timed(L"bluetooth", [&] { bluetooth.init(); });
    timed(L"brightness", [&] { brightness.init(); });
    timed(L"shelf", [&] { shelf.load(); });
    timed(L"sounds", [&] { sounds.init(); });

    // --- surfaces (creation order = z-order among topmost windows) ---
    bar_ = std::make_unique<ui::MenuBar>();
    if (!bar_->init()) return false;
    bar_->show(false);
    dock_ = std::make_unique<ui::Dock>();
    if (dock_->init()) {
        apps.on_changed = [this] {
            dock_->apps_changed();
            if (popover_ && popover_->is_open() && popover_->kind() == Panel::Menu) popover_->content_changed();
        };
        timed(L"apps", [&] { apps.init(dock_->hwnd()); });
        dock_->apps_changed();
    }
    cc_ = std::make_unique<ui::ControlCenter>();
    cc_->init();
    popover_ = std::make_unique<ui::Popover>();
    popover_->init();
    focusPanel_ = std::make_unique<ui::FocusPanel>();
    if (!focusPanel_->init()) focusPanel_.reset();
    launcher_ = std::make_unique<ui::Launcher>();
    if (!launcher_->init()) launcher_.reset();
    catalog.on_changed = [this] {
        if (launcher_) launcher_->catalog_changed();
    };
    timed(L"catalog", [&] { catalog.init(); });
    island_ = std::make_unique<ui::Island>();
    island_->init();
    ADA_LOG(L"surfaces ready (Windows build %lu%s)", os::build(), os::new_shell_flyouts() ? L", Windows 11 22H2+ mode" : L"");

    // --- wiring ---
    audio.on_volume = [this](float v, bool m, bool fromUs) {
        bar_->refresh();
        if (settings().replaceOsd) sys::shell::set_volume_osd_hidden(true);
        if (!fromUs) island_->show_volume(v, m);
        if (popover_->is_open() && popover_->kind() == Panel::Sound) popover_->invalidate();
        if (cc_->is_open()) cc_->refresh();
    };
    audio.on_devices_changed = [this] {
        bar_->refresh();
        popover_->content_changed();
    };
    media.on_changed = [this] { on_media_changed(); };
    media.on_artwork = [this] {
        island_->artwork_changed();
        island_->media_changed();
        if (cc_->is_open()) cc_->refresh();
    };
    power.on_changed = [this](const sys::BatteryState& before, const sys::BatteryState& now) {
        bar_->refresh();
        if (!now.hasBattery) return;
        if (before.hasBattery && before.acOnline != now.acOnline)
            island_->show_battery_activity(now.acOnline, now.percent, false);
        else if (!now.acOnline && before.percent > 20 && now.percent <= 20)
            island_->show_battery_activity(false, now.percent, true);
        else if (!now.acOnline && before.percent > 10 && now.percent <= 10)
            island_->show_battery_activity(false, now.percent, true);
        if (popover_->is_open() && popover_->kind() == Panel::Battery) popover_->invalidate();
    };
    auto netChanged = [this] {
        bar_->refresh();
        popover_->content_changed();
        if (cc_->is_open()) cc_->refresh();
    };
    wifi.on_changed = netChanged;
    radios.on_changed = netChanged;
    bluetooth.on_changed = netChanged;

    sys::shell::start_taskbar_guard();
    // Shutdown / log-off ends the process without a normal exit: leave the Windows taskbar and flyout
    // as they were, so a session without Ada (autostart off) is never stuck with a hidden taskbar.
    set_session_end_handler([] {
        sys::shell::stop_taskbar_guard();
        sys::shell::emergency_restore();
        settings_save_now();
    });
    lyricsMode = settings().lyrics && settings().lyricsShown; // remembered island lyrics toggle (on by default)
    settings_subscribe([this] { apply_settings(); });
    timed(L"apply_settings", [&] { apply_settings(); });
    return true;
}

void App::apply_settings() {
    auto& s = settings();
    // Explorer handles appbar state changes synchronously and slowly: do it off the UI thread.
    TaskbarMode tm = s.taskbar;
    bg_run([tm] { sys::shell::apply_taskbar_mode(tm); });
    if (s.replaceOsd) sys::shell::set_volume_osd_hidden(true);
    else sys::shell::restore_volume_osd();
    sys::shell::set_key_hook_enabled(s.hookWinA);
    sys::shell::set_start_hook_enabled(s.replaceStart && launcher_ != nullptr);
    sys::shell::set_autostart(s.autostart);
    if (!s.lyrics) {
        lyrics.reset();
        lyricsKey_.clear();
    } else if (lyricsMode) {
        fetch_lyrics_if_needed();
    }
    if (bar_) {
        bar_->set_capture_excluded(!s.barInScreenshots);
        bar_->layout();
    }
    if (island_) {
        // The frosted theme samples the screen: it must stay out of captures (else it sees itself).
        island_->set_capture_excluded(!s.barInScreenshots || s.islandTheme == IslandTheme::Frosted);
        island_->settings_changed();
    }
    if (cc_ && cc_->is_open()) cc_->refresh();
    if (dock_) dock_->settings_changed();
    if (settingsWnd_) settingsWnd_->invalidate();
}

void App::on_display_change() {
    update_monitor();
    if (bar_) bar_->layout();
    if (island_) island_->reposition();
    if (dock_) dock_->layout();
    close_panels();
}

void App::on_media_changed() {
    island_->media_changed();
    if (cc_->is_open()) cc_->refresh();
    if (lyricsMode) fetch_lyrics_if_needed();
}

void App::on_lyrics_requested() { fetch_lyrics_if_needed(); }

void App::fetch_lyrics_if_needed() {
    if (!settings().lyrics) return;
    auto mi = media.info();
    if (!mi.hasSession || mi.title.empty()) return;
    std::wstring key = mi.artist + L"\x1f" + mi.title;
    if (key == lyricsKey_) return;
    lyricsKey_ = key;
    if (demo_on()) { // original sample lyrics, no network request
        auto l = std::make_shared<sys::Lyrics>();
        l->synced = true;
        const wchar_t* lines[] = {L"City lights are fading into blue", L"We keep driving till the night is new",
                                  L"Radio low, your hand out in the wind", L"Every mile feels like we begin",
                                  L"Golden hour, hold it in your eyes", L"Chasing echoes under open skies",
                                  L"Nothing here but you and the road", L"Golden hour, take the long way home"};
        int t = 40000;
        for (int round = 0; round < 4; ++round)
            for (auto* s : lines) {
                l->lines.push_back({t, s});
                t += 5200;
            }
        lyrics = l;
        lyricsLoading = false;
        if (island_) island_->lyrics_changed();
        return;
    }
    lyrics.reset();
    lyricsLoading = true;
    std::wstring cache = local_data_dir() + L"\\lyrics";
    CreateDirectoryW(cache.c_str(), nullptr);
    std::wstring artist = mi.artist, title = mi.title, album = mi.album;
    int dur = mi.durationMs / 1000;
    bg_run([this, key, artist, title, album, dur, cache] {
        auto res = sys::fetch_lyrics(artist, title, album, dur, cache);
        std::shared_ptr<const sys::Lyrics> ptr = res ? std::make_shared<const sys::Lyrics>(std::move(*res)) : nullptr;
        ui_post([this, key, ptr] {
            if (key != lyricsKey_) return;
            lyrics = ptr;
            lyricsLoading = false;
            if (island_) island_->lyrics_changed();
        });
    });
}

void App::timer_start(int seconds) {
    focus.owned = false; // a plain island timer replaces a running focus session
    timer = TimerState{};
    timer.active = true;
    timer.totalMs = seconds * 1000;
    timer.endTick = GetTickCount64() + (ULONGLONG)timer.totalMs;
    if (island_) island_->invalidate();
}

void App::timer_toggle_pause() {
    if (!timer.active) return;
    if (timer.paused) {
        timer.endTick = GetTickCount64() + (ULONGLONG)timer.remainingMs;
        timer.paused = false;
    } else {
        timer.remainingMs = timer_remaining_ms();
        timer.paused = true;
    }
}

void App::timer_cancel() {
    timer = TimerState{};
    focus.owned = false;
}

// ---- focus (pomodoro) ----
int App::focus_total_ms() const { return (focus.breakMode ? settings().breakMinutes : settings().focusMinutes) * 60 * 1000; }

bool App::focus_running() const { return focus.owned && timer.active && !timer.paused; }

static void refresh_focus_ui(App& app) {
    if (auto* p = app.focus_panel()) p->invalidate();
    if (auto* i = app.island()) i->invalidate();
    app.wake();
}

void App::focus_toggle() {
    sounds.stop();
    if (focus.owned && timer.active) {
        timer_toggle_pause();
    } else {
        if (!focus.breakMode && focus.sessions >= 4) focus.sessions = 0; // new cycle
        timer_start(focus_total_ms() / 1000);
        focus.owned = true;
    }
    refresh_focus_ui(*this);
}

void App::focus_reset() {
    sounds.stop();
    if (focus.owned) timer_cancel();
    refresh_focus_ui(*this);
}

void App::focus_skip() {
    sounds.stop();
    // Skipping is not finishing: only completed focus sessions fill a dot.
    if (focus.owned) timer_cancel();
    focus.breakMode = !focus.breakMode;
    refresh_focus_ui(*this);
}

void App::focus_set_mode(bool breakMode) {
    if (focus.breakMode == breakMode) return;
    if (focus.owned) timer_cancel();
    focus.breakMode = breakMode;
    refresh_focus_ui(*this);
}

void App::focus_adjust(int delta) {
    if (focus.owned) return;
    auto& s = settings();
    if (focus.breakMode) s.breakMinutes = std::clamp(s.breakMinutes + delta, 1, 60);
    else s.focusMinutes = std::clamp(s.focusMinutes + delta, 5, 120);
    settings_changed();
    refresh_focus_ui(*this);
}

void App::refresh_bar() {
    if (bar_) bar_->refresh();
}

void App::sync_bar_active_panel() {
    if (bar_) bar_->set_active_panel(openPanel_);
}

void App::show_shelf() {
    if (island_) island_->show_shelf();
}

void App::toggle_focus_panel(int anchorXpx) {
    if (!focusPanel_) return;
    if (!focusPanel_->is_open()) {
        close_panels();
        if (launcher_) launcher_->close();
    }
    focusPanel_->toggle(anchorXpx);
}

int App::timer_remaining_ms() const {
    if (!timer.active) return 0;
    if (timer.paused) return timer.remainingMs;
    ULONGLONG now = GetTickCount64();
    return now >= timer.endTick ? 0 : (int)(timer.endTick - now);
}

void App::toggle_panel(Panel p, int anchorXpx) {
    if (p == Panel::None) return;
    if (openPanel_ == p) {
        close_panels();
        return;
    }
    close_panels(p);
    if (launcher_) launcher_->close();
    if (focusPanel_) focusPanel_->close();
    openPanel_ = p;
    if (p == Panel::ControlCenter) cc_->open();
    else popover_->open(p, anchorXpx);
    bar_->set_active_panel(p);
}

void App::close_panels(Panel except) {
    if (except != Panel::ControlCenter && cc_ && cc_->is_open()) cc_->close();
    if (popover_ && popover_->is_open() && (except == Panel::None || except == Panel::ControlCenter || popover_->kind() != except))
        popover_->close();
    if (except == Panel::None) {
        openPanel_ = Panel::None;
        if (bar_) bar_->set_active_panel(Panel::None);
    }
}

void App::toggle_launcher() {
    if (launcher_) launcher_->toggle();
}

void App::open_settings() {
    if (!settingsWnd_) {
        settingsWnd_ = std::make_unique<ui::SettingsWindow>();
        if (!settingsWnd_->init()) {
            settingsWnd_.reset();
            return;
        }
    }
    settingsWnd_->open();
}

void App::set_fullscreen(bool fs) {
    if (fs == fullscreen_) return;
    fullscreen_ = fs;
    if (fs) {
        close_panels();
        if (launcher_) launcher_->close();
    }
    bar_->set_suppressed(fs);
    if (dock_) dock_->set_suppressed(fs);
    if (fs) island_->hide();
    else island_->show(false);
}

void App::quit(int code) {
    exitCode_ = code;
    running_ = false;
    PostQuitMessage(code);
}

void App::restart() { quit(sys::shell::kRestartExitCode); }

int App::loop() {
    LARGE_INTEGER freq, last, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    std::map<Surface*, ULONGLONG> lastAmbient;
    MSG msg;
    while (running_) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running_ = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running_) break;

        QueryPerformanceCounter(&now);
        float dt = (float)((now.QuadPart - last.QuadPart) / (double)freq.QuadPart);
        last = now;
        ULONGLONG tick = GetTickCount64();

        // timer completion
        if (timer.active && !timer.paused && tick >= timer.endTick) {
            timer = TimerState{};
            // Focus end (and plain timers) -> "take a break" sound; break end -> "back to work" sound.
            sounds.play(focus.owned && focus.breakMode ? settings().breakSound : settings().focusSound);
            if (focus.owned) {
                // Pomodoro: a finished focus counts as a session, then alternate focus <-> break.
                focus.owned = false;
                if (!focus.breakMode) focus.sessions = std::min(4, focus.sessions + 1);
                focus.breakMode = !focus.breakMode;
                if (focusPanel_) focusPanel_->invalidate();
            }
            island_->timer_finished();
            if (cc_->is_open()) cc_->refresh();
        }

        bool animating = false;
        int ambient = INT_MAX;
        auto surfaces = all_surfaces();
        for (Surface* s : surfaces) {
            if (!s->shown() && !s->tick_when_hidden()) continue;
            if (s->tick(dt)) {
                animating = true;
                s->invalidate();
            }
            int a = s->ambient_interval_ms();
            if (a > 0) {
                ULONGLONG& la = lastAmbient[s];
                if (tick - la >= (ULONGLONG)a) {
                    la = tick;
                    s->invalidate();
                }
                ambient = std::min<int>(ambient, (int)std::max<LONGLONG>(1, (LONGLONG)a - (LONGLONG)(tick - la)));
            }
        }
        auto& bd = gfx::Backdrop::get();
        if (bd.active()) {
            if (bd.poll())
                for (Surface* s : surfaces)
                    if (s->shown()) s->invalidate();
            ambient = std::min(ambient, 33);
        }
        if (timer.active && !timer.paused) ambient = std::min(ambient, 250);

        for (Surface* s : surfaces) s->render();
        if (take_commit_request()) gfx::G().dcomp->Commit();

        if (gfx::G().deviceLost) {
            ADA_LOG(L"restarting after device loss");
            restart();
            break;
        }

        if (animating) {
            // Pace to the compositor; this is what keeps motion perfectly smooth.
            DwmFlush();
            continue;
        }
        DWORD timeout = ambient == INT_MAX ? INFINITE : (DWORD)ambient;
        MsgWaitForMultipleObjectsEx(0, nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
    return exitCode_;
}

void App::shutdown() {
    sys::shell::stop_key_hook();
    sys::shell::stop_taskbar_guard();
    sys::shell::emergency_restore();
    settings_save_now();
    notes.save_now();
    if (island_) island_->destroy_island();
    if (bar_) sys::shell::appbar_unregister(bar_->hwnd());
    settingsWnd_.reset();
    island_.reset();
    launcher_.reset();
    focusPanel_.reset();
    catalog.shutdown();
    sounds.shutdown();
    popover_.reset();
    cc_.reset();
    apps.shutdown();
    dock_.reset();
    bar_.reset();
    media.shutdown();
    bluetooth.shutdown();
    radios.shutdown();
    wifi.shutdown();
    brightness.shutdown();
    power.shutdown();
    audio.shutdown();
    gfx::Backdrop::get().reset();
    canvas_reset_caches();
    gfx::shutdown();
}

static LONG WINAPI crash_handler(EXCEPTION_POINTERS*) {
    sys::shell::emergency_restore();
    return EXCEPTION_CONTINUE_SEARCH;
}

int App::run(const std::wstring& cmdline) {
    SetUnhandledExceptionFilter(crash_handler);
    if (!init()) {
        shutdown();
        return 1;
    }
    // Process creation can stall for seconds (antivirus scans): never on the UI thread.
    if (cmdline.find(L"--no-watchdog") == std::wstring::npos) std::thread([] { sys::shell::spawn_watchdog(); }).detach();
    sys::shell::set_start_hook([this] {
        if (settings().replaceStart) toggle_launcher();
    });
    sys::shell::start_key_hook([this] {
        if (!settings().hookWinA) return;
        int anchor = monitor_.right - (int)(60 * scale_);
        toggle_panel(Panel::ControlCenter, anchor);
    });
    if (cmdline.find(L"--settings") != std::wstring::npos) open_settings();
    ADA_LOG(L"Ada started (scale %.2f)", scale_);
    int code = loop();
    shutdown();
    return code;
}

} // namespace ada
