#include "pch.h"
#include "features/menu-bar/components/menu-bar.h"
#include "lib/runtime/dispatch.h"
#include "config/settings.h"
#include "lib/windows/shell.h"

namespace ada::ui {

bool MenuBar::init() {
    SurfaceOptions o;
    o.title = L"Ada Menu Bar";
    o.layer = 0;
    o.noActivate = true;
    if (!create(o)) return false;
    appbarMsg_ = RegisterWindowMessageW(L"Ada.AppBar");
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    appbar_ = sys::shell::appbar_register(hwnd_, appbarMsg_);
    reserved_ = settings().menuBar == MenuBarMode::Always;
    layout();
    return true;
}

void MenuBar::layout() {
    RECT m = App::get().monitor();
    int h = App::get().bar_height_px();
    RECT r{m.left, m.top, m.right, m.top + h};
    set_rect(r);
    if (appbar_) sys::shell::appbar_set_top(hwnd_, m, reserved_ ? h : 0);
    invalidate();
}

void MenuBar::set_reserved(bool on) {
    if (reserved_ == on) return;
    reserved_ = on;
    // Maximised windows follow the work area: they grow to the top edge / shrink back below the bar.
    if (appbar_) sys::shell::appbar_set_top(hwnd_, App::get().monitor(), on ? App::get().bar_height_px() : 0);
}

void MenuBar::set_suppressed(bool s) {
    suppressed_ = s;
    nextScan_ = nextPoll_ = nextClockCheck_ = 0;
    if (s) hide();
    else if (!autoHidden_ || revealed_) show(false);
}

namespace {
bool app_window_on_top_strip(HWND h, const RECT& strip) {
    if (!IsWindowVisible(h) || IsIconic(h)) return false;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    if (ex & WS_EX_TRANSPARENT) return false; // click-through overlays (game bars, OSDs)
    DWORD cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return false;
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd") ||
        !wcscmp(cls, L"Shell_SecondaryTrayWnd"))
        return false;
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
    RECT x{};
    return IntersectRect(&x, &r, &strip) && (x.right - x.left) > 8 && (x.bottom - x.top) > 2;
}
} // namespace

void MenuBar::scan_windows(bool& fgCovers, bool& anyCovers) const {
    fgCovers = anyCovers = false;
    RECT m = App::get().monitor();
    RECT strip{m.left, m.top, m.right, m.top + App::get().bar_height_px()};
    DWORD self = GetCurrentProcessId();
    HWND fg = GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg) GetWindowThreadProcessId(fg, &fgPid);
    if (fg && fgPid == self) fgCovers = autoHidden_; // our own panels keep the current state
    else if (fg) fgCovers = app_window_on_top_strip(fg, strip);
    // Topmost-to-bottom walk over a few dozen windows, see kScanMs.
    for (HWND h = GetTopWindow(nullptr); h && !anyCovers; h = GetWindow(h, GW_HWNDNEXT)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == self) continue;
        if (app_window_on_top_strip(h, strip)) anyCovers = true;
    }
}

void MenuBar::apply_region() {
    if (!hwnd_) return;
    int H = height_px();
    int vis = (int)std::lround((1.f - slide_.value()) * H);
    bool pills = autoHidden_ || solid_.value() > 0.5f;
    // Key describing the wanted region: visible height + pill mode + item layout.
    uint64_t key = (uint64_t)(vis + 1) * 1315423911ull + (pills ? 7 : 0);
    if (pills)
        for (int id = kWifi; id <= kClock; ++id) {
            D2D1_RECT_F r = hits_.rect(id);
            key = key * 31 + (uint64_t)(int)(r.left * 4) * 17 + (uint64_t)(int)(r.right * 4);
        }
    if (key == regionKey_) return;
    regionKey_ = key;
    if (!pills && vis >= H - 1) {
        SetWindowRgn(hwnd_, nullptr, FALSE);
        return;
    }
    HRGN rgn = CreateRectRgn(0, 0, 0, 0);
    if (pills) {
        // Only the pills take clicks: the app under the bar stays usable between them.
        float s = scale_;
        for (int id = kWifi; id <= kClock; ++id) {
            D2D1_RECT_F r = hits_.rect(id);
            if (rw(r) <= 0) continue;
            HRGN p = CreateRectRgn((int)std::floor((r.left - 2) * s), 0, (int)std::ceil((r.right + 2) * s), vis);
            CombineRgn(rgn, rgn, p, RGN_OR);
            DeleteObject(p);
        }
    } else {
        // While sliding away only the part still on screen takes clicks; the rest goes to the app below.
        HRGN p = CreateRectRgn(0, 0, width_px(), std::max(0, vis));
        CombineRgn(rgn, rgn, p, RGN_OR);
        DeleteObject(p);
    }
    SetWindowRgn(hwnd_, rgn, FALSE);
}

// Window opening, closing and activation call windows_changed(), so the walk itself only has to notice
// windows being dragged or resized.
constexpr int kScanMs = 180;
constexpr int kEdgePollMs = 50; // hidden bar: watch for the pointer at the top edge

void MenuBar::update_smart(ULONGLONG now) {
    if (now < nextPoll_) return;
    auto& app = App::get();
    bool smart = settings().menuBar == MenuBarMode::Smart;
    set_reserved(!smart);

    // 1) Debounced: does the foreground window reach under the bar?
    if (now >= nextScan_ || !smart) {
        scan_windows(fgCovers_, anyCovers_);
        nextScan_ = now + kScanMs;
        lastScan_ = now;
    }
    const bool fgCovers = fgCovers_, anyCovers = anyCovers_;
    if (anyCovers != overWindow_) {
        overWindow_ = anyCovers;
        solid_.set(anyCovers ? 1.f : 0.f);
        invalidate();
    }
    bool want = smart && fgCovers;
    if (want != wantHidden_) {
        wantHidden_ = want;
        wantSince_ = now;
    }
    const bool settling = want != autoHidden_;
    nextPoll_ = now + (autoHidden_ || settling ? kEdgePollMs : kScanMs);
    if (settling && now - wantSince_ >= (want ? 60u : 140u)) {
        autoHidden_ = want;
        revealed_ = false;
        if (want) {
            slide_.set(1.f);
        } else {
            if (!suppressed_) show(false);
            slide_.set(0.f);
        }
        invalidate();
    }
    if (!autoHidden_) return;

    // 2) Reveal by resting the pointer on the top edge (not in the caption-button corner).
    POINT p;
    GetCursorPos(&p);
    RECT m = app.monitor();
    int barH = app.bar_height_px();
    int cornerW = (int)(150 * scale_);
    bool atEdge = p.y <= m.top + 1 && p.x >= m.left && p.x < m.right - cornerW;
    if (!revealed_) {
        if (atEdge) {
            if (!edgeSince_) edgeSince_ = now;
            if (now - edgeSince_ >= 280 && !suppressed_) {
                revealed_ = true;
                leaveSince_ = 0;
                show(false);
                slide_.set(0.f);
                invalidate();
            }
        } else {
            edgeSince_ = 0;
        }
    } else {
        bool keep = p.y < m.top + barH + (int)(10 * scale_) || app.open_panel() != Panel::None;
        if (keep) {
            leaveSince_ = 0;
        } else {
            if (!leaveSince_) leaveSince_ = now;
            if (now - leaveSince_ >= 350) {
                revealed_ = false;
                edgeSince_ = 0;
                slide_.set(1.f);
                invalidate();
            }
        }
    }
}

Panel MenuBar::panel_for(int item) const {
    switch (item) {
    case kWifi: return Panel::Wifi;
    case kBluetooth: return Panel::Bluetooth;
    case kVolume: return Panel::Sound;
    case kBattery: return Panel::Battery;
    case kControl: return Panel::ControlCenter;
    case kMenu: return Panel::Menu;
    case kPower: return Panel::Power;
    case kClock: return Panel::Calendar;
    default: return Panel::None;
    }
}

int MenuBar::poll_interval_ms() const {
    if (suppressed_) return -1; // a fullscreen app is in front: nothing to watch until it leaves
    ULONGLONG now = GetTickCount64();
    ULONGLONG due = nextClockCheck_;
    // "Always" keeps checking too: windows under the bar change its background.
    due = std::min(due, nextPoll_);
    return due > now ? (int)(due - now) : 1;
}

bool MenuBar::tick(float dt) {
    if (suppressed_) return false;
    ULONGLONG now = GetTickCount64();
    if (now >= nextClockCheck_) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        std::wstring c = format_clock(st, settings().clock24h, true);
        if (c != lastClock_) invalidate();
        nextClockCheck_ = now + std::max(200, (60 - st.wSecond) * 1000 - st.wMilliseconds + 20);
    }
    update_smart(now);
    bool moving = slide_.step(dt);
    moving |= solid_.step(dt);
    if (moving) invalidate();
    apply_region();
    // Fully slid away: take the window down so it never intercepts clicks on the app below.
    if (!moving && autoHidden_ && !revealed_ && shown()) hide();
    return hover_.step(dt) || moving;
}

void MenuBar::paint(Canvas& c) {
    auto& app = App::get();
    hits_.clear();
    float W = width(), H = height();

    float slide = slide_.value();
    c.push_translate(0, -slide * H);
    // Over the wallpaper a very soft scrim is enough. Over an app window every item sits on its own
    // dark pill (the app stays visible and clickable between them).
    float solid = autoHidden_ ? 1.f : solid_.value();
    if (solid < 0.999f) c.fill_rrect_gradient(D2D1::RectF(0, 0, W, H), 0, black(0.16f * (1.f - solid)), black(0.0f));

    float x = W - theme::kBarPad;
    float cy = H / 2;
    auto item = [&](int id, float w, auto&& draw) {
        D2D1_RECT_F r = D2D1::RectF(x - w, 3, x, H - 3);
        hits_.add(id, r);
        bool active = active_ != Panel::None && panel_for(id) == active_;
        float hv = hover_.get(id).value();
        hover_.get(id).set(hot_ == id || active ? 1.f : 0.f);
        float pr = std::min(rh(r) / 2, 7.f + 5.f * solid);
        if (solid > 0.001f) {
            c.fill_rrect(inset(r, -1.5f, -1.5f), pr + 1.5f, black(0.18f * solid));
            c.fill_rrect(r, pr, rgba(0x1C1C1E, 0.90f * solid));
            c.stroke_rrect(inset(r, 0.5f, 0.5f), pr - 0.5f, white(0.10f * solid), 1.f);
        }
        if (hv > 0.01f) c.fill_rrect(r, pr, white(0.20f * hv));
        draw(r);
        x -= w + 4.f;
    };

    // Clock
    SYSTEMTIME st;
    GetLocalTime(&st);
    lastClock_ = format_clock(st, settings().clock24h, true);
    TextStyle clockSt = ts(theme::kBarFont, gfx::Weight::Medium);
    clockSt.tabular = true;
    float cw = c.measure(lastClock_, clockSt).width + 14.f;
    item(kClock, cw, [&](D2D1_RECT_F r) {
        clockSt.h = HAlign::Center;
        c.text_shadowed(lastClock_, r, clockSt, 0.3f);
    });

    // Power
    item(kPower, 28.f, [&](D2D1_RECT_F r) {
        c.icon_shadowed(icon::power, D2D1::Point2F((r.left + r.right) / 2, cy), theme::kBarIcon, white());
    });

    // "=" Ada menu
    item(kMenu, 28.f, [&](D2D1_RECT_F r) {
        float mx = (r.left + r.right) / 2;
        for (float dy : {-3.f, 3.f}) {
            c.line(D2D1::Point2F(mx - 6.5f, cy + dy + 0.7f), D2D1::Point2F(mx + 6.5f, cy + dy + 0.7f), black(0.25f), 1.8f);
            c.line(D2D1::Point2F(mx - 6.5f, cy + dy), D2D1::Point2F(mx + 6.5f, cy + dy), white(), 1.8f);
        }
    });

    // Control center glyph: two stacked switches.
    item(kControl, 30.f, [&](D2D1_RECT_F r) {
        float mx = (r.left + r.right) / 2;
        D2D1_RECT_F a = D2D1::RectF(mx - 8, cy - 7, mx + 8, cy - 1);
        D2D1_RECT_F b = D2D1::RectF(mx - 8, cy + 1, mx + 8, cy + 7);
        c.stroke_rrect(a, 3, white(), 1.4f);
        c.stroke_rrect(b, 3, white(), 1.4f);
        c.fill_circle(D2D1::Point2F(a.right - 3, (a.top + a.bottom) / 2), 2.0f, white());
        c.fill_circle(D2D1::Point2F(b.left + 3, (b.top + b.bottom) / 2), 2.0f, white());
    });

    // Battery
    auto bs = app.power.state();
    if (bs.hasBattery) {
        std::wstring pct = std::to_wstring(bs.percent) + L"%";
        TextStyle pst = ts(12.f, gfx::Weight::Medium);
        pst.tabular = true;
        float pw = settings().batteryPercent ? c.measure(pct, pst).width + 6.f : 0.f;
        item(kBattery, pw + 34.f, [&](D2D1_RECT_F r) {
            if (pw > 0) c.text_shadowed(pct, D2D1::RectF(r.left + 6, r.top, r.left + 6 + pw, r.bottom), pst, 0.3f);
            // battery body
            float bx = r.right - 30, by = cy - 6;
            D2D1_RECT_F body = D2D1::RectF(bx, by, bx + 23, by + 12);
            c.stroke_rrect(body, 3.5f, white(0.9f), 1.2f);
            c.fill_rrect(D2D1::RectF(body.right + 1.2f, cy - 2.5f, body.right + 2.8f, cy + 2.5f), 1, white(0.9f));
            float fillW = 19.f * std::clamp(bs.percent / 100.f, 0.06f, 1.f);
            D2D1_COLOR_F fc = bs.percent <= 20 && !bs.acOnline ? theme::red() : (bs.charging ? theme::green() : white());
            c.fill_rrect(D2D1::RectF(bx + 2, by + 2, bx + 2 + fillW, by + 10), 2, fc);
            if (bs.charging || bs.acOnline)
                c.icon(icon::battery_charge, D2D1::Point2F(bx + 11.5f, cy), 11.f, black(0.75f), true);
        });
    }

    // Volume
    float vol = app.audio.volume();
    bool muted = app.audio.muted();
    const icon::Glyph& vg = muted || vol <= 0.001f ? icon::speaker_mute
                            : vol < 0.34f          ? icon::speaker_0
                            : vol < 0.67f          ? icon::speaker_1
                                                   : icon::speaker_2;
    item(kVolume, 28.f, [&](D2D1_RECT_F r) {
        c.icon_shadowed(vg, D2D1::Point2F((r.left + r.right) / 2, cy), theme::kBarIcon, white(), true);
    });

    // Bluetooth
    bool btOn = app.radios.available(sys::RadioKind::Bluetooth) && app.radios.is_on(sys::RadioKind::Bluetooth);
    item(kBluetooth, 26.f, [&](D2D1_RECT_F r) {
        c.icon_shadowed(icon::bluetooth, D2D1::Point2F((r.left + r.right) / 2, cy), theme::kBarIcon,
                        white(btOn ? 1.f : 0.45f));
    });

    // Wi-Fi
    bool wifiConn = app.wifi.connected();
    int q = app.wifi.signal_quality();
    const icon::Glyph& wg = !wifiConn ? icon::wifi_off : q > 75 ? icon::wifi_1 : q > 50 ? icon::wifi_2 : q > 25 ? icon::wifi_3 : icon::wifi_4;
    item(kWifi, 28.f, [&](D2D1_RECT_F r) {
        c.icon_shadowed(wg, D2D1::Point2F((r.left + r.right) / 2, cy), theme::kBarIcon, white(wifiConn ? 1.f : 0.6f), true);
    });
    c.pop_transform();
}

void MenuBar::on_mouse_move(float x, float y) {
    int h = hits_.at(x, y);
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void MenuBar::on_mouse_leave() {
    hot_ = -1;
    invalidate();
}

void MenuBar::on_mouse_down(float x, float y, int button) {
    if (autoHidden_ && !revealed_) return; // sliding away: not a target any more
    int id = hits_.at(x, y);
    if (id < 0) {
        App::get().close_panels();
        return;
    }
    if (button == 1 && id == kVolume) {
        App::get().audio.set_muted(!App::get().audio.muted());
        return;
    }
    D2D1_RECT_F r = hits_.rect(id);
    int anchor = rect_.left + (int)(((r.left + r.right) / 2) * scale_);
    App::get().toggle_panel(panel_for(id), anchor);
}

void MenuBar::on_wheel(float x, float y, float delta) {
    if (hits_.at(x, y) == kVolume) {
        auto& a = App::get().audio;
        a.set_volume(a.volume() + delta * 0.04f);
        invalidate();
    }
}

LRESULT MenuBar::on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    if (msg == appbarMsg_ && appbarMsg_) {
        handled = true;
        switch (wp) {
        case ABN_FULLSCREENAPP:
            App::get().set_fullscreen(lp != 0);
            break;
        case ABN_POSCHANGED:
            if (appbar_) sys::shell::appbar_set_top(hwnd_, App::get().monitor(), reserved_ ? App::get().bar_height_px() : 0);
            break;
        }
        return 0;
    }
    if (msg == taskbarCreatedMsg_ && taskbarCreatedMsg_) {
        // Explorer restarted: re-register and re-apply the taskbar mode.
        handled = true;
        appbar_ = sys::shell::appbar_register(hwnd_, appbarMsg_);
        layout();
        sys::shell::apply_taskbar_mode(settings().taskbar);
        return 0;
    }
    static UINT debugMsg = RegisterWindowMessageW(L"Ada.Debug");
    if (msg == debugMsg) {
        handled = true;
        App::get().debug_command((int)wp, (int)lp);
        return 0;
    }
    static UINT showSettingsMsg = RegisterWindowMessageW(L"Ada.ShowSettings");
    if (msg == showSettingsMsg) {
        handled = true;
        App::get().open_settings();
        return 0;
    }
    if (msg == WM_DISPLAYCHANGE || msg == WM_DPICHANGED) {
        ui_post([] { App::get().on_display_change(); });
    }
    if (msg == WM_SETTINGCHANGE && wp == SPI_SETDESKWALLPAPER) {
        gfx::Backdrop::get().wallpaper_changed();
        for (Surface* s : all_surfaces()) s->invalidate(); // the dock's glass shows it
    }
    if (msg == WM_TIMECHANGE) nextClockCheck_ = 0;
    return 0;
}

} // namespace ada::ui
