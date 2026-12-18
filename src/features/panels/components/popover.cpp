#include "pch.h"
#include "features/panels/components/popover.h"
#include "config/i18n.h"
#include "config/settings.h"
#include "lib/windows/power.h"
#include "lib/windows/shell.h"

namespace ada::ui {
namespace {

constexpr float kPadTop = 12.f;
constexpr float kInner = 14.f;

int weekday(int y, int m, int d) { // 0 = Sunday
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}
int days_in_month(int y, int m) {
    static const int dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dm[m - 1];
}
std::wstring month_title(int y, int m) {
    SYSTEMTIME st{};
    st.wYear = (WORD)y;
    st.wMonth = (WORD)m;
    st.wDay = 1;
    wchar_t buf[64]{};
    GetDateFormatEx(lang_tr() ? L"tr-TR" : L"en-US", 0, &st, L"MMMM yyyy", buf, 64, nullptr);
    return buf;
}
std::wstring day_title(int y, int m, int d) {
    SYSTEMTIME st{};
    st.wYear = (WORD)y;
    st.wMonth = (WORD)m;
    st.wDay = (WORD)d;
    st.wDayOfWeek = (WORD)weekday(y, m, d);
    wchar_t buf[64]{};
    GetDateFormatEx(lang_tr() ? L"tr-TR" : L"en-US", 0, &st, lang_tr() ? L"d MMMM dddd" : L"dddd, MMMM d", buf, 64, nullptr);
    return buf;
}
std::wstring weekday_short(int dow) { // 0 = Sunday
    static const LCTYPE types[] = {LOCALE_SSHORTESTDAYNAME7, LOCALE_SSHORTESTDAYNAME1, LOCALE_SSHORTESTDAYNAME2,
                                   LOCALE_SSHORTESTDAYNAME3, LOCALE_SSHORTESTDAYNAME4, LOCALE_SSHORTESTDAYNAME5,
                                   LOCALE_SSHORTESTDAYNAME6};
    wchar_t buf[16]{};
    GetLocaleInfoEx(lang_tr() ? L"tr-TR" : L"en-US", types[dow], buf, 16);
    return buf;
}

const icon::Glyph& bt_icon(sys::BtKind k) {
    switch (k) {
    case sys::BtKind::Audio: return icon::headphones;
    case sys::BtKind::Phone: return icon::phone;
    case sys::BtKind::Input: return icon::keyboard;
    case sys::BtKind::Computer: return icon::laptop;
    default: return icon::bluetooth;
    }
}

} // namespace

// ------------------------------------------------------------------------- Popover
bool Popover::init() {
    SurfaceOptions o;
    o.title = L"Ada Popover";
    o.noActivate = false;
    o.usesGlass = true;
    return create(o);
}

float Popover::content_width() const {
    switch (kind_) {
    case Panel::Power: return 230.f;
    case Panel::Menu: return 300.f;
    case Panel::Calendar: return 300.f;
    default: return theme::kPopoverWidth;
    }
}

float Popover::content_height() {
    auto& app = App::get();
    switch (kind_) {
    case Panel::Sound: {
        size_t n = std::min<size_t>(app.audio.outputs().size(), 6);
        return kInner + 22 + 12 + 26 + 12 + 9 + 34 + 9 + 22 + n * 32.f + 10;
    }
    case Panel::Bluetooth: {
        auto devs = app.bluetooth.devices();
        float list = app.bluetooth.loading() && devs.empty() ? 48.f : std::max<size_t>(1, std::min<size_t>(devs.size(), 7)) * 40.f;
        return kInner + 26 + 9 + list + 9 + 32 + 8;
    }
    case Panel::Wifi: {
        auto nets = app.wifi.networks();
        float list = std::max<size_t>(1, std::min<size_t>(nets.size(), 7)) * 36.f;
        return kInner + 26 + 9 + list + 9 + 32 + 8;
    }
    case Panel::Battery: return kInner + 26 + 24 + 9 + 32 + 8;
    case Panel::Power: return 8 + 3 * 34.f + 9 + 2 * 34.f + 8;
    case Panel::Menu: {
        size_t n = 0;
        for (auto& e : app.apps.apps()) n += e.windows.size();
        float list = 26.f + std::max<size_t>(1, std::min<size_t>(n, 10)) * 32.f + 9;
        return 8 + list + 2 * 34.f + 9 + 34.f + 8;
    }
    case Panel::Calendar: {
        size_t n = std::min<size_t>(app.notes.get(selY_, selM_, selD_).size(), 5);
        return kInner + 30 + 22 + 6 * 36.f + 9 + 26 + n * 32.f + 38 + kInner;
    }
    default: return 100.f;
    }
}

void Popover::place() {
    auto& app = App::get();
    float s = app.scale();
    RECT m = app.monitor();
    float cw = content_width(), ch = content_height();
    int wpx = (int)std::ceil((cw + 2 * pad_) * s);
    int hpx = (int)std::ceil((ch + kPadTop + pad_) * s);
    int cardLeft = anchorX_ - (int)(cw * s / 2);
    int minLeft = m.left + (int)(8 * s), maxLeft = m.right - (int)((cw + 8) * s);
    cardLeft = std::clamp(cardLeft, minLeft, std::max(minLeft, maxLeft));
    int top = m.top + app.bar_height_px() + (int)(6 * s) - (int)(kPadTop * s);
    RECT r{cardLeft - (int)(pad_ * s), top, cardLeft - (int)(pad_ * s) + wpx, top + hpx};
    set_rect(r);
}

void Popover::open(Panel kind, int anchorXpx) {
    kind_ = kind;
    anchorX_ = anchorXpx;
    open_ = true;
    hot_ = -1;
    dragging_ = -1;
    auto& app = App::get();
    if (kind == Panel::Wifi) app.wifi.scan_async();
    if (kind == Panel::Calendar) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        calY_ = selY_ = st.wYear;
        calM_ = selM_ = st.wMonth;
        selD_ = st.wDay;
        note_.set(L"");
        note_.focused = true;
        editingIndex_ = -1;
    }
    place();
    if (!shown()) appear_.snap(0.f);
    appear_.set(1.f, springs::snappy);
    show(true);
    sys::shell::force_foreground(hwnd_);
    invalidate();
}

void Popover::close() {
    if (!open_) return;
    open_ = false;
    note_.focused = false;
    appear_.set(0.f, springs::quick);
    invalidate();
}

void Popover::content_changed() {
    if (!open_) return;
    place();
    invalidate();
}

int Popover::ambient_interval_ms() const {
    if (!shown()) return -1;
    if (kind_ == Panel::Calendar && note_.focused) return 530;
    return -1;
}

bool Popover::tick(float dt) {
    if (!shown()) return false;
    bool a = appear_.step(dt);
    bool b = anim_.step(dt);
    bool spin = false;
    if (kind_ == Panel::Bluetooth && App::get().bluetooth.loading()) {
        spinAngle_ += dt * 6.f;
        spin = true;
    }
    if (kind_ == Panel::Calendar && note_.focused) invalidate();
    if (!open_ && appear_.value() < 0.02f && !appear_.moving()) {
        hide();
        App::get().sync_bar_active_panel();
        return false;
    }
    return a || b || spin;
}

float Popover::row(Canvas& c, D2D1_RECT_F& r, int id, float h) {
    D2D1_RECT_F rr = D2D1::RectF(r.left, r.top, r.right, r.top + h);
    hits_.add(id, rr);
    float hv = anim_.get(id).value();
    anim_.get(id).set(hot_ == id ? 1.f : 0.f);
    if (hv > 0.01f) c.fill_rrect(inset(rr, -6, 1), 8.f, white(0.12f * hv));
    r.top += h;
    return rr.top;
}

void Popover::paint(Canvas& c) {
    hits_.clear();
    float a = appear_.value();
    float cw = content_width();
    float ch = content_height();
    D2D1_RECT_F card = D2D1::RectF(pad_, kPadTop, pad_ + cw, kPadTop + ch);
    c.push_opacity(clamp01(a));
    c.push_translate(0, -8.f * (1.f - a));
    c.push_scale(0.94f + 0.06f * a, (card.left + card.right) / 2, card.top);
    c.glass(card, theme::kPopoverRadius, theme::panel_glass());
    D2D1_RECT_F inner = inset(card, kInner, 0);
    inner.top = card.top + kInner;
    switch (kind_) {
    case Panel::Sound: paint_sound(c, inner); break;
    case Panel::Bluetooth: paint_bluetooth(c, inner); break;
    case Panel::Wifi: paint_wifi(c, inner); break;
    case Panel::Battery: paint_battery(c, inner); break;
    case Panel::Power: paint_menu(c, D2D1::RectF(card.left + 8, card.top + 8, card.right - 8, card.bottom), true); break;
    case Panel::Menu: paint_menu(c, D2D1::RectF(card.left + 8, card.top + 8, card.right - 8, card.bottom), false); break;
    case Panel::Calendar: paint_calendar(c, inner); break;
    default: break;
    }
    c.pop_transform();
    c.pop_transform();
    c.pop_opacity();
}

static void divider(Canvas& c, D2D1_RECT_F& r) {
    r.top += 4;
    c.fill_rect(D2D1::RectF(r.left, r.top, r.right, r.top + 1), theme::divider());
    r.top += 5;
}

void Popover::paint_sound(Canvas& c, D2D1_RECT_F r) {
    auto& app = App::get();
    c.text(T(S::Sound), D2D1::RectF(r.left, r.top, r.right, r.top + 22), ts(14, gfx::Weight::Bold));
    r.top += 22 + 12;
    sliderRect_ = D2D1::RectF(r.left, r.top, r.right, r.top + 26);
    hits_.add(kSoundSlider, inset(sliderRect_, 0, -6));
    float vol = app.audio.muted() ? 0.f : app.audio.volume();
    draw_big_slider(c, sliderRect_, vol, &icon::speaker_2, nullptr);
    r.top += 26 + 12;
    divider(c, r);
    float y = row(c, r, kMute, 34);
    c.text(T(S::Mute), D2D1::RectF(r.left, y, r.right, y + 34), ts(13, gfx::Weight::Medium));
    auto& mt = anim_.get(kMute + 5000, app.audio.muted() ? 1.f : 0.f, springs::snappy);
    mt.set(app.audio.muted() ? 1.f : 0.f);
    draw_switch(c, D2D1::RectF(r.right - 38, y + 6, r.right, y + 28), mt.value());
    divider(c, r);
    c.text(T(S::Output), D2D1::RectF(r.left, r.top, r.right, r.top + 22), ts(12, gfx::Weight::SemiBold, theme::text2()));
    r.top += 22;
    auto outs = app.audio.outputs();
    for (size_t i = 0; i < outs.size() && i < 6; ++i) {
        float yy = row(c, r, kDeviceBase + (int)i, 32);
        D2D1_POINT_2F ic = D2D1::Point2F(r.left + 13, yy + 16);
        c.fill_circle(ic, 13, outs[i].isDefault ? theme::blue() : white(0.16f));
        c.icon(icon::speaker_2, ic, 14, white(), true);
        c.text(outs[i].name, D2D1::RectF(r.left + 34, yy, r.right - 24, yy + 32), ts(13));
        if (outs[i].isDefault) c.icon(icon::checkmark, D2D1::Point2F(r.right - 8, yy + 16), 14, white());
    }
}

void Popover::paint_bluetooth(Canvas& c, D2D1_RECT_F r) {
    auto& app = App::get();
    bool on = app.radios.is_on(sys::RadioKind::Bluetooth);
    c.icon(icon::bluetooth, D2D1::Point2F(r.left + 8, r.top + 13), 16, white(), true);
    c.text(T(S::Bluetooth), D2D1::RectF(r.left + 24, r.top, r.right, r.top + 26), ts(14, gfx::Weight::Bold));
    auto& sw = anim_.get(kBtToggle + 5000, on ? 1.f : 0.f, springs::snappy);
    sw.set(on ? 1.f : 0.f);
    D2D1_RECT_F swr = D2D1::RectF(r.right - 38, r.top + 2, r.right, r.top + 24);
    hits_.add(kBtToggle, inset(swr, -6, -4));
    draw_switch(c, swr, sw.value());
    r.top += 26;
    divider(c, r);
    auto devs = app.bluetooth.devices();
    if (app.bluetooth.loading() && devs.empty()) {
        D2D1_POINT_2F sc = D2D1::Point2F((r.left + r.right) / 2 - 70, r.top + 24);
        for (int i = 0; i < 8; ++i) {
            float ang = spinAngle_ + i * 0.785f;
            float alpha = 0.15f + 0.85f * (float)i / 8.f;
            c.line(D2D1::Point2F(sc.x + std::cos(ang) * 4, sc.y + std::sin(ang) * 4),
                   D2D1::Point2F(sc.x + std::cos(ang) * 8, sc.y + std::sin(ang) * 8), white(alpha), 1.8f);
        }
        c.text(T(S::LoadingDevices), D2D1::RectF(sc.x + 16, r.top, r.right, r.top + 48), ts(13, gfx::Weight::Regular, theme::text2()));
        r.top += 48;
    } else if (devs.empty()) {
        c.text(T(S::NoDevices), D2D1::RectF(r.left, r.top, r.right, r.top + 40), ts(13, gfx::Weight::Regular, theme::text2()));
        r.top += 40;
    } else {
        for (size_t i = 0; i < devs.size() && i < 7; ++i) {
            float y = row(c, r, kBtDeviceBase + (int)i, 40);
            D2D1_POINT_2F ic = D2D1::Point2F(r.left + 14, y + 20);
            c.fill_circle(ic, 14, devs[i].connected ? theme::blue() : white(0.16f));
            c.icon(bt_icon(devs[i].kind), ic, 15, white(), true);
            c.text(devs[i].name, D2D1::RectF(r.left + 36, y, r.right - 90, y + 40), ts(13, gfx::Weight::Medium));
            std::wstring status = devs[i].connected ? T(S::Connected) : T(S::Paired);
            if (devs[i].battery >= 0) status = std::to_wstring(devs[i].battery) + L"%  " + status;
            c.text(status, D2D1::RectF(r.right - 110, y, r.right, y + 40), ts(12, gfx::Weight::Regular, theme::text2(), HAlign::Trailing));
        }
    }
    divider(c, r);
    float y = row(c, r, kBtAdd, 32);
    c.text(T(S::AddConnectDevice), D2D1::RectF(r.left, y, r.right, y + 32), ts(13, gfx::Weight::Medium));
}

void Popover::paint_wifi(Canvas& c, D2D1_RECT_F r) {
    auto& app = App::get();
    bool on = app.radios.is_on(sys::RadioKind::WiFi) || app.wifi.connected();
    c.text(T(S::WiFi), D2D1::RectF(r.left, r.top, r.right, r.top + 26), ts(14, gfx::Weight::Bold));
    auto& sw = anim_.get(kWifiToggle + 5000, on ? 1.f : 0.f, springs::snappy);
    sw.set(on ? 1.f : 0.f);
    D2D1_RECT_F swr = D2D1::RectF(r.right - 38, r.top + 2, r.right, r.top + 24);
    hits_.add(kWifiToggle, inset(swr, -6, -4));
    draw_switch(c, swr, sw.value(), theme::blue());
    r.top += 26;
    divider(c, r);
    auto nets = app.wifi.networks();
    if (nets.empty()) {
        c.text(on ? T(S::Scanning) : T(S::Off), D2D1::RectF(r.left, r.top, r.right, r.top + 36),
               ts(13, gfx::Weight::Regular, theme::text2()));
        r.top += 36;
    }
    for (size_t i = 0; i < nets.size() && i < 7; ++i) {
        float y = row(c, r, kWifiNetBase + (int)i, 36);
        const auto& n = nets[i];
        D2D1_POINT_2F ic = D2D1::Point2F(r.left + 14, y + 18);
        c.fill_circle(ic, 14, n.connected ? theme::blue() : white(0.16f));
        const icon::Glyph& g = n.signal > 75 ? icon::wifi_1 : n.signal > 50 ? icon::wifi_2 : n.signal > 25 ? icon::wifi_3 : icon::wifi_4;
        c.icon(g, ic, 15, white(), true);
        c.text(n.ssid, D2D1::RectF(r.left + 36, y, r.right - 40, y + 36), ts(13, n.connected ? gfx::Weight::SemiBold : gfx::Weight::Regular));
        if (n.secured) c.icon(icon::lock_closed, D2D1::Point2F(r.right - 8, y + 18), 13, theme::text2());
    }
    divider(c, r);
    float y = row(c, r, kWifiSettings, 32);
    c.text(T(S::NetworkSettings), D2D1::RectF(r.left, y, r.right, y + 32), ts(13, gfx::Weight::Medium));
}

void Popover::paint_battery(Canvas& c, D2D1_RECT_F r) {
    auto bs = App::get().power.state();
    c.text(T(S::Battery), D2D1::RectF(r.left, r.top, r.right, r.top + 26), ts(14, gfx::Weight::Bold));
    c.text(std::to_wstring(bs.percent) + L"%", D2D1::RectF(r.left, r.top, r.right, r.top + 26),
           ts(14, gfx::Weight::SemiBold, bs.charging ? theme::green() : white(), HAlign::Trailing));
    r.top += 26;
    std::wstring status;
    if (bs.charging) status = T(S::Charging);
    else if (bs.acOnline) status = bs.percent >= 99 ? T(S::FullyCharged) : T(S::PluggedIn);
    else {
        status = T(S::OnBattery);
        if (bs.secondsLeft > 0) {
            int h = bs.secondsLeft / 3600, m = (bs.secondsLeft / 60) % 60;
            status += L" · " + std::to_wstring(h) + L" " + T(S::Hours) + L" " + std::to_wstring(m) + L" " + T(S::Minutes) +
                      L" " + T(S::Remaining);
        }
    }
    c.text(status, D2D1::RectF(r.left, r.top, r.right, r.top + 24), ts(12.5f, gfx::Weight::Regular, theme::text2()));
    r.top += 24;
    divider(c, r);
    float y = row(c, r, kBatterySettings, 32);
    c.text(T(S::PowerSettings), D2D1::RectF(r.left, y, r.right, y + 32), ts(13, gfx::Weight::Medium));
}

void Popover::paint_menu(Canvas& c, D2D1_RECT_F r, bool power) {
    struct It { int id; S label; const icon::Glyph* g; };
    std::vector<It> top, bottom;
    if (power) {
        top = {{kSleep, S::Sleep, &icon::weather_moon}, {kRestart, S::Restart, &icon::arrow_clockwise},
               {kShutdown, S::ShutDown, &icon::power}};
        bottom = {{kLock, S::Lock, &icon::lock_closed}, {kSignOut, S::SignOut, &icon::sign_out}};
    } else {
        top = {{kOpenShelf, S::FileShelf, &icon::folder}, {kOpenSettings, S::AdaSettings, &icon::settings}};
        bottom = {{kQuit, S::Quit, &icon::dismiss}};
    }
    r = inset(r, 6, 0);
    if (!power) {
        // Open windows (the taskbar is hidden: this is the quick way to any window).
        auto& apps = App::get().apps;
        c.text(T(S::OpenWindows), D2D1::RectF(r.left + 4, r.top, r.right, r.top + 26), ts(12, gfx::Weight::SemiBold, white(0.55f)));
        r.top += 26;
        int idx = 0;
        static std::map<std::wstring, std::pair<unsigned, ComPtr<ID2D1Bitmap1>>> icons;
        for (auto& e : apps.apps()) {
            for (auto& w : e.windows) {
                if (idx >= 10) break;
                float y = row(c, r, kWinListBase + idx, 32);
                auto& ic = icons[e.id];
                if (!ic.second || ic.first != e.iconVersion)
                    if (auto src = apps.icon(e.id)) ic = {e.iconVersion, gfx::make_bitmap(src.Get())};
                if (ic.second) c.bitmap(ic.second.Get(), D2D1::RectF(r.left + 1, y + 7, r.left + 19, y + 25));
                std::wstring label = w.title.empty() ? e.name : w.title;
                c.text(label, D2D1::RectF(r.left + 28, y, r.right - (w.minimized ? 22 : 4), y + 32),
                       ts(13, gfx::Weight::Medium, white(w.minimized ? 0.6f : 1.f)));
                if (w.minimized) c.icon(icon::subtract, D2D1::Point2F(r.right - 10, y + 16), 12, white(0.5f));
                ++idx;
            }
        }
        if (idx == 0) {
            c.text(T(S::NoOpenWindows), D2D1::RectF(r.left + 4, r.top, r.right, r.top + 32), ts(13, gfx::Weight::Regular, white(0.5f)));
            r.top += 32;
        }
        divider(c, r);
    }
    auto draw = [&](const It& it) {
        float y = row(c, r, it.id, 34);
        c.icon(*it.g, D2D1::Point2F(r.left + 10, y + 17), 16, white(0.9f));
        c.text(T(it.label), D2D1::RectF(r.left + 28, y, r.right, y + 34), ts(13, gfx::Weight::Medium));
    };
    for (auto& it : top) draw(it);
    divider(c, r);
    for (auto& it : bottom) draw(it);
}

void Popover::paint_calendar(Canvas& c, D2D1_RECT_F r) {
    auto& app = App::get();
    SYSTEMTIME now;
    GetLocalTime(&now);
    // header
    c.text(month_title(calY_, calM_), D2D1::RectF(r.left + 4, r.top, r.right, r.top + 30), ts(15, gfx::Weight::Bold));
    D2D1_RECT_F prev = D2D1::RectF(r.right - 92, r.top + 3, r.right - 66, r.top + 27);
    D2D1_RECT_F today = D2D1::RectF(r.right - 64, r.top + 3, r.right - 28, r.top + 27);
    D2D1_RECT_F next = D2D1::RectF(r.right - 26, r.top + 3, r.right, r.top + 27);
    for (auto [id, rr] : {std::pair{kCalPrev, prev}, std::pair{kCalToday, today}, std::pair{kCalNext, next}}) {
        hits_.add(id, rr);
        float hv = anim_.get(id).value();
        anim_.get(id).set(hot_ == id ? 1.f : 0.f);
        c.fill_rrect(rr, 7, white(0.08f + 0.10f * hv));
    }
    c.icon(icon::chevron_left, D2D1::Point2F((prev.left + prev.right) / 2, (prev.top + prev.bottom) / 2), 13, white());
    c.icon(icon::chevron_right, D2D1::Point2F((next.left + next.right) / 2, (next.top + next.bottom) / 2), 13, white());
    c.fill_circle(D2D1::Point2F((today.left + today.right) / 2, (today.top + today.bottom) / 2), 3.5f, white());
    r.top += 30;

    bool mondayFirst = lang_tr();
    float cellW = rw(r) / 7.f;
    for (int i = 0; i < 7; ++i) {
        int dow = mondayFirst ? (i + 1) % 7 : i;
        c.text(weekday_short(dow), D2D1::RectF(r.left + i * cellW, r.top, r.left + (i + 1) * cellW, r.top + 22),
               ts(11.5f, gfx::Weight::SemiBold, theme::text2(), HAlign::Center));
    }
    r.top += 22;
    int first = weekday(calY_, calM_, 1);
    int offset = mondayFirst ? (first + 6) % 7 : first;
    int dim = days_in_month(calY_, calM_);
    for (int d = 1; d <= dim; ++d) {
        int idx = offset + d - 1;
        int row = idx / 7, col = idx % 7;
        D2D1_RECT_F cell = D2D1::RectF(r.left + col * cellW, r.top + row * 36.f, r.left + (col + 1) * cellW, r.top + row * 36.f + 36);
        int id = kCalDayBase + d;
        hits_.add(id, cell);
        D2D1_POINT_2F cc = D2D1::Point2F((cell.left + cell.right) / 2, cell.top + 16);
        bool isToday = calY_ == now.wYear && calM_ == now.wMonth && d == now.wDay;
        bool isSel = calY_ == selY_ && calM_ == selM_ && d == selD_;
        float hv = anim_.get(id).value();
        anim_.get(id).set(hot_ == id ? 1.f : 0.f);
        if (isToday) c.fill_circle(cc, 14, theme::red());
        else if (isSel) c.fill_circle(cc, 14, white(0.22f));
        else if (hv > 0.01f) c.fill_circle(cc, 14, white(0.10f * hv));
        if (isSel && isToday) c.stroke_circle(cc, 16, white(0.9f), 1.5f);
        bool weekend = col == (mondayFirst ? 5 : 0) || col == (mondayFirst ? 6 : 6);
        c.text(std::to_wstring(d), D2D1::RectF(cc.x - 16, cc.y - 12, cc.x + 16, cc.y + 12),
               ts(13, isToday ? gfx::Weight::Bold : gfx::Weight::Medium, weekend && !isToday ? theme::text2() : white(),
                  HAlign::Center));
        if (app.notes.has(calY_, calM_, d))
            c.fill_circle(D2D1::Point2F(cc.x, cell.top + 32), 2.2f, isToday ? white() : theme::orange());
    }
    r.top += 6 * 36.f;
    divider(c, r);
    c.text(day_title(selY_, selM_, selD_), D2D1::RectF(r.left + 2, r.top, r.right, r.top + 26), ts(13, gfx::Weight::SemiBold));
    r.top += 26;
    const auto& list = app.notes.get(selY_, selM_, selD_);
    for (size_t i = 0; i < list.size() && i < 5; ++i) {
        float y = row(c, r, kNoteItemBase + (int)i, 32);
        c.fill_circle(D2D1::Point2F(r.left + 6, y + 16), 3, theme::orange());
        bool editing = editingIndex_ == (int)i;
        c.text(list[i], D2D1::RectF(r.left + 16, y, r.right - 28, y + 32),
               ts(13, gfx::Weight::Regular, editing ? theme::text3() : white()));
        if (hot_ == kNoteItemBase + (int)i || hot_ == kNoteDeleteBase + (int)i) {
            D2D1_RECT_F del = D2D1::RectF(r.right - 24, y + 6, r.right - 4, y + 26);
            hits_.add(kNoteDeleteBase + (int)i, del);
            c.fill_circle(D2D1::Point2F((del.left + del.right) / 2, (del.top + del.bottom) / 2), 10,
                          hot_ == kNoteDeleteBase + (int)i ? with_alpha(theme::red(), 0.9f) : white(0.14f));
            c.icon(icon::dismiss, D2D1::Point2F((del.left + del.right) / 2, (del.top + del.bottom) / 2), 11, white());
        }
    }
    r.top += 4;
    noteRect_ = D2D1::RectF(r.left, r.top, r.right, r.top + 32);
    hits_.add(kNoteBox, noteRect_);
    note_.paint(c, noteRect_, T(S::AddNote));
}

void Popover::on_mouse_move(float x, float y) {
    if (dragging_ == kSoundSlider) {
        drag_to(x);
        return;
    }
    int h = hits_.at(x, y);
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void Popover::on_mouse_leave() {
    if (hot_ != -1) {
        hot_ = -1;
        invalidate();
    }
}

void Popover::drag_to(float x) {
    float v = clamp01((x - sliderRect_.left) / std::max(1.f, rw(sliderRect_)));
    App::get().audio.set_volume(v);
    invalidate();
    App::get().refresh_bar();
}

void Popover::on_mouse_down(float x, float y, int button) {
    if (button != 0) return;
    int id = hits_.at(x, y);
    if (id == kSoundSlider) {
        dragging_ = id;
        drag_to(x);
        return;
    }
    if (id == kNoteBox) {
        note_.focused = true;
        note_.click_at(x - noteRect_.left);
        invalidate();
        return;
    }
    if (id >= 0) click(id);
}

void Popover::on_mouse_up(float, float, int) { dragging_ = -1; }

void Popover::on_wheel(float, float, float delta) {
    if (kind_ == Panel::Sound) {
        auto& a = App::get().audio;
        a.set_volume(a.volume() + delta * 0.04f);
        invalidate();
    } else if (kind_ == Panel::Calendar) {
        click(delta > 0 ? kCalPrev : kCalNext);
    }
}

void Popover::click(int id) {
    auto& app = App::get();
    if (id == kMute) app.audio.set_muted(!app.audio.muted());
    else if (id >= kDeviceBase && id < kDeviceBase + 50) {
        auto outs = app.audio.outputs();
        size_t i = (size_t)(id - kDeviceBase);
        if (i < outs.size()) app.audio.set_default_output(outs[i].id);
    } else if (id == kBtToggle) app.radios.set_on(sys::RadioKind::Bluetooth, !app.radios.is_on(sys::RadioKind::Bluetooth));
    else if (id == kBtAdd || (id >= kBtDeviceBase && id < kBtDeviceBase + 50)) {
        app.bluetooth.open_settings();
        app.close_panels();
    } else if (id == kWifiToggle) app.radios.set_on(sys::RadioKind::WiFi, !app.radios.is_on(sys::RadioKind::WiFi));
    else if (id >= kWifiNetBase && id < kWifiNetBase + 50) {
        auto nets = app.wifi.networks();
        size_t i = (size_t)(id - kWifiNetBase);
        if (i < nets.size()) {
            if (nets[i].connected) app.wifi.disconnect();
            else if (!app.wifi.connect(nets[i].ssid)) {
                ShellExecuteW(nullptr, L"open", L"ms-availablenetworks:", nullptr, nullptr, SW_SHOWNORMAL);
                app.close_panels();
            }
        }
    } else if (id == kWifiSettings) {
        ShellExecuteW(nullptr, L"open", L"ms-settings:network-wifi", nullptr, nullptr, SW_SHOWNORMAL);
        app.close_panels();
    } else if (id == kBatterySettings) {
        ShellExecuteW(nullptr, L"open", L"ms-settings:batterysaver", nullptr, nullptr, SW_SHOWNORMAL);
        app.close_panels();
    } else if (id >= kSleep && id <= kSignOut) {
        app.close_panels();
        switch (id) {
        case kSleep: sys::Power::sleep(); break;
        case kRestart: sys::Power::restart(); break;
        case kShutdown: sys::Power::power_off(); break;
        case kLock: sys::Power::lock(); break;
        case kSignOut: sys::Power::sign_out(); break;
        }
    } else if (id == kOpenShelf) {
        app.close_panels();
        app.show_shelf();
    } else if (id == kOpenSettings) {
        app.close_panels();
        app.open_settings();
    } else if (id >= kWinListBase && id < kWinListBase + 10) {
        int idx = 0;
        HWND target = nullptr;
        for (auto& e : app.apps.apps())
            for (auto& w : e.windows)
                if (idx++ == id - kWinListBase) target = w.hwnd;
        app.close_panels();
        if (target) app.apps.activate(target);
    } else if (id == kQuit) {
        app.quit(0);
    } else if (id == kCalPrev || id == kCalNext) {
        calM_ += id == kCalPrev ? -1 : 1;
        if (calM_ < 1) { calM_ = 12; --calY_; }
        if (calM_ > 12) { calM_ = 1; ++calY_; }
    } else if (id == kCalToday) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        calY_ = selY_ = st.wYear;
        calM_ = selM_ = st.wMonth;
        selD_ = st.wDay;
        editingIndex_ = -1;
        note_.set(L"");
        content_changed();
    } else if (id > kCalDayBase && id <= kCalDayBase + 31) {
        selY_ = calY_;
        selM_ = calM_;
        selD_ = id - kCalDayBase;
        editingIndex_ = -1;
        note_.set(L"");
        note_.focused = true;
        content_changed();
    } else if (id >= kNoteDeleteBase && id < kNoteDeleteBase + 50) {
        app.notes.remove(selY_, selM_, selD_, (size_t)(id - kNoteDeleteBase));
        editingIndex_ = -1;
        content_changed();
    } else if (id >= kNoteItemBase && id < kNoteItemBase + 50) {
        const auto& list = app.notes.get(selY_, selM_, selD_);
        size_t i = (size_t)(id - kNoteItemBase);
        if (i < list.size()) {
            editingIndex_ = (int)i;
            note_.set(list[i]);
            note_.focused = true;
        }
    }
    invalidate();
    app.refresh_bar();
}

void Popover::on_key(UINT vk, bool down) {
    if (!down) return;
    if (vk == VK_ESCAPE) {
        if (kind_ == Panel::Calendar && editingIndex_ >= 0) {
            editingIndex_ = -1;
            note_.set(L"");
            invalidate();
            return;
        }
        App::get().close_panels();
        return;
    }
    if (kind_ == Panel::Calendar && note_.focused) {
        if (vk == VK_RETURN) {
            std::wstring t = note_.text;
            while (!t.empty() && t.back() == L' ') t.pop_back();
            auto& notes = App::get().notes;
            if (editingIndex_ >= 0) notes.update(selY_, selM_, selD_, (size_t)editingIndex_, t);
            else if (!t.empty()) notes.add(selY_, selM_, selD_, t);
            editingIndex_ = -1;
            note_.set(L"");
            content_changed();
            return;
        }
        if (note_.on_key(vk)) invalidate();
    }
}

void Popover::on_char(wchar_t ch) {
    if (kind_ == Panel::Calendar && note_.focused && note_.on_char(ch)) invalidate();
}

void Popover::on_activate(bool active) {
    if (!active && open_) App::get().close_panels();
}

HCURSOR Popover::cursor_at(float x, float y) {
    int id = hits_.at(x, y);
    if (id == kNoteBox) return LoadCursorW(nullptr, IDC_IBEAM);
    if (id >= 0) return LoadCursorW(nullptr, IDC_HAND);
    return LoadCursorW(nullptr, IDC_ARROW);
}

} // namespace ada::ui
