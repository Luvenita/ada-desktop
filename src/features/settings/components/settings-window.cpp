#include "pch.h"
#include "features/settings/components/settings-window.h"
#include "app/app.h"
#include "config/i18n.h"
#include "lib/runtime/log.h"
#include "lib/windows/os-version.h"
#include "config/settings.h"

namespace ada::ui {
namespace {

enum Id {
    kNavBase = 10,
    kDark = 100, kLangTr, kLangEn, kThemeBase = 110, kStyleBase = 120, kSizeBase = 130,
    kColorMatch = 200, kLyrics, kHover, kBatteryAct, kBatteryPct, kClock24,
    kTaskbarBase = 210, kReplaceOsd = 220, kWinA, kAutostart, kFocusMinus, kFocusPlus, kBreakMinus, kBreakPlus, kFocusSound = 260, kBreakSound = 270,
    kOpenData = 300,
    kMenuBarBase = 310, kInShots = 320, kDockBase = 330, kDockMag = 340, kDockPrev, kReplaceStart,
};

constexpr float kSidebarW = 210.f;
constexpr float kRowH = 60.f;

} // namespace

bool SettingsWindow::init() {
    SurfaceOptions o;
    o.title = L"Ada";
    o.normalWindow = true;
    o.topmost = false;
    o.toolWindow = false;
    o.noActivate = false;
    o.excludeFromCapture = false;
    if (!create(o)) return false;
    HICON ico = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    if (ico) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, (LPARAM)ico);
    return true;
}

void SettingsWindow::open() {
    SetWindowTextW(hwnd_, lang_tr() ? L"Ada Ayarları" : L"Ada Settings");
    if (!shown()) {
        auto& app = App::get();
        RECT m = app.monitor();
        UINT dpi = GetDpiForWindow(hwnd_);
        float s = dpi / 96.f;
        int w = (int)(780 * s), h = (int)(600 * s);
        RECT r{0, 0, w, h};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW, dpi);
        int ww = r.right - r.left, wh = r.bottom - r.top;
        int x = m.left + ((m.right - m.left) - ww) / 2, y = m.top + ((m.bottom - m.top) - wh) / 2;
        SetWindowPos(hwnd_, nullptr, x, y, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
        sync_client_rect();
    }
    BOOL dark = settings().settingsDark;
    DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
    show(true);
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    invalidate();
}

void SettingsWindow::sync_client_rect() {
    RECT cr;
    GetClientRect(hwnd_, &cr);
    POINT tl{0, 0};
    ClientToScreen(hwnd_, &tl);
    RECT nr{tl.x, tl.y, tl.x + cr.right, tl.y + cr.bottom};
    bool sizeChanged = (nr.right - nr.left) != width_px() || (nr.bottom - nr.top) != height_px();
    rect_ = nr;
    if (sizeChanged) {
        surface_.Reset();
        surfW_ = surfH_ = 0;
    }
    update_scale();
    dirty_ = true;
}

LRESULT SettingsWindow::on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    switch (msg) {
    case WM_SIZE:
    case WM_MOVE:
        sync_client_rect();
        App::get().wake();
        break;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
        mm->ptMinTrackSize = POINT{(LONG)(640 * scale_), (LONG)(460 * scale_)};
        handled = true;
        return 0;
    }
    case WM_CLOSE:
        hide();
        handled = true;
        return 0;
    case WM_DPICHANGED: {
        auto* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        sync_client_rect();
        handled = true;
        return 0;
    }
    }
    (void)wp;
    return 0;
}

SettingsWindow::Pal SettingsWindow::pal() const {
    if (settings().settingsDark)
        return {rgba(0x1C1C20), rgba(0x151518), rgba(0x26262B), rgba(0x34343C), white(), white(0.58f), white(0.07f),
                white(0.11f), rgba(0x7C7CFF)};
    return {rgba(0xFFFFFF), rgba(0xF2F2F6), rgba(0xF7F7FA), rgba(0xE2E2E8), rgba(0x1C1C1E), rgba(0x1C1C1E, 0.55f),
            rgba(0x000000, 0.05f), rgba(0x000000, 0.08f), rgba(0x5856D6)};
}

void SettingsWindow::card(Canvas& c, D2D1_RECT_F r) {
    Pal p = pal();
    c.fill_rrect(r, 12, p.card);
    c.stroke_rrect(inset(r, 0.5f, 0.5f), 12, p.border, 1.f);
}

float SettingsWindow::section(Canvas& c, float x, float y, float w, const wchar_t* title) {
    c.text(title, D2D1::RectF(x + 4, y, x + w, y + 26), ts(11.5f, gfx::Weight::Bold, pal().text2));
    return y + 28;
}

float SettingsWindow::switch_row(Canvas& c, float x, float y, float w, int id, const wchar_t* title, const wchar_t* desc,
                                 bool on, bool last) {
    Pal p = pal();
    D2D1_RECT_F row = D2D1::RectF(x, y, x + w, y + kRowH);
    hits_.add(id, row);
    c.text(title, D2D1::RectF(x + 16, y + 10, x + w - 80, y + 30), ts(13.5f, gfx::Weight::Medium, p.text));
    if (desc) c.text(desc, D2D1::RectF(x + 16, y + 30, x + w - 80, y + 50), ts(11.5f, gfx::Weight::Regular, p.text2));
    auto& s = anim_.get(id + 5000, on ? 1.f : 0.f, springs::snappy);
    s.set(on ? 1.f : 0.f);
    draw_switch(c, D2D1::RectF(x + w - 60, y + kRowH / 2 - 12, x + w - 16, y + kRowH / 2 + 12), s.value());
    if (!last) c.fill_rect(D2D1::RectF(x + 16, y + kRowH - 0.5f, x + w - 16, y + kRowH + 0.5f), p.border);
    return y + kRowH;
}

void SettingsWindow::island_preview(Canvas& c, D2D1_RECT_F r, int themeIdx, int style) {
    // backdrop
    c.fill_rrect_gradient(r, 10, rgba(0x8E6CF5), rgba(0xEC6FB3), true);
    float cx = (r.left + r.right) / 2;
    float w = rw(r) * 0.5f, h = 18.f;
    D2D1_RECT_F pill = style == 0 ? D2D1::RectF(cx - w / 2, r.top + 12, cx + w / 2, r.top + 12 + h)
                                  : D2D1::RectF(cx - w / 2, r.top, cx + w / 2, r.top + h + 6);
    D2D1_COLOR_F fill = themeIdx == 1 ? rgba(0x4B3FD6) : themeIdx == 2 ? white(0.45f) : black();
    if (style == 0) c.fill_rrect(pill, h / 2, fill);
    else {
        float br = style == 1 ? 10.f : 5.f;
        c.fill_rect(D2D1::RectF(pill.left, pill.top, pill.right, pill.bottom - br), fill);
        c.fill_rrect(D2D1::RectF(pill.left, pill.top, pill.right, pill.bottom), br, fill);
    }
    c.fill_circle(D2D1::Point2F(pill.left + 10, (pill.top + pill.bottom) / 2 + (style ? 2.f : 0.f)), 3, white(0.9f));
    c.fill_circle(D2D1::Point2F(pill.right - 10, (pill.top + pill.bottom) / 2 + (style ? 2.f : 0.f)), 3, theme::green());
}

float SettingsWindow::paint_appearance(Canvas& c, float x, float y, float w) {
    Pal p = pal();
    auto& s = settings();
    y = section(c, x, y, w, T(S::Theme));
    D2D1_RECT_F cr = D2D1::RectF(x, y, x + w, y + kRowH);
    card(c, cr);
    c.icon(icon::dark_theme, D2D1::Point2F(x + 26, y + kRowH / 2), 16, p.text);
    y = switch_row(c, x + 22, y, w - 22, kDark, T(S::DarkMode), T(S::DarkModeDesc), s.settingsDark, true) + 22;

    y = section(c, x, y, w, T(S::Language));
    D2D1_RECT_F lc = D2D1::RectF(x, y, x + w, y + 96);
    card(c, lc);
    c.text(T(S::LanguageDesc), D2D1::RectF(x + 16, y + 10, x + w - 16, y + 28), ts(11.5f, gfx::Weight::Regular, p.text2));
    struct L { int id; const wchar_t* name; const wchar_t* sub; bool sel; };
    L langs[] = {{kLangTr, L"Türkçe", L"Turkish", lang_tr()}, {kLangEn, L"English", L"İngilizce", !lang_tr()}};
    float tw = (w - 16 * 3) / 2;
    for (int i = 0; i < 2; ++i) {
        D2D1_RECT_F t = D2D1::RectF(x + 16 + i * (tw + 16), y + 36, x + 16 + i * (tw + 16) + tw, y + 84);
        hits_.add(langs[i].id, t);
        float hv = anim_.get(langs[i].id).value();
        anim_.get(langs[i].id).set(hot_ == langs[i].id ? 1.f : 0.f);
        c.fill_rrect(t, 10, mix(p.select, p.hover, 1.f - hv));
        if (langs[i].sel) c.stroke_rrect(inset(t, 1, 1), 9, p.accent, 2.f);
        c.text(langs[i].name, D2D1::RectF(t.left + 14, t.top + 6, t.right - 30, t.top + 26), ts(13, gfx::Weight::SemiBold, p.text));
        c.text(langs[i].sub, D2D1::RectF(t.left + 14, t.top + 25, t.right - 30, t.top + 42), ts(11, gfx::Weight::Regular, p.text2));
        if (langs[i].sel) c.icon(icon::checkmark, D2D1::Point2F(t.right - 18, (t.top + t.bottom) / 2), 14, p.accent);
    }
    y += 96 + 22;

    // Island theme
    D2D1_RECT_F tc = D2D1::RectF(x, y, x + w, y + 168);
    card(c, tc);
    c.icon(icon::apps, D2D1::Point2F(x + 26, y + 24), 16, p.text);
    c.text(T(S::IslandThemeTitle), D2D1::RectF(x + 44, y + 12, x + w, y + 32), ts(13.5f, gfx::Weight::SemiBold, p.text));
    c.text(T(S::IslandThemeDesc), D2D1::RectF(x + 44, y + 30, x + w - 16, y + 48), ts(11.5f, gfx::Weight::Regular, p.text2));
    const wchar_t* themes[] = {T(S::Gradient), T(S::FrostedGlass), T(S::FullBlack)};
    int themeMap[] = {1, 2, 0};
    float cw = (w - 16 * 4) / 3;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F t = D2D1::RectF(x + 16 + i * (cw + 16), y + 58, x + 16 + i * (cw + 16) + cw, y + 154);
        int id = kThemeBase + themeMap[i];
        hits_.add(id, t);
        bool sel = (int)s.islandTheme == themeMap[i];
        float hv = anim_.get(id).value();
        anim_.get(id).set(hot_ == id ? 1.f : 0.f);
        c.fill_rrect(t, 12, mix(p.hover, p.select, hv));
        island_preview(c, D2D1::RectF(t.left + 8, t.top + 8, t.right - 8, t.top + 66), themeMap[i], 0);
        c.text(themes[i], D2D1::RectF(t.left, t.top + 68, t.right, t.bottom - 4), ts(12, gfx::Weight::Medium, p.text, HAlign::Center));
        if (sel) c.stroke_rrect(inset(t, 1, 1), 11, p.accent, 2.f);
    }
    y += 168 + 22;

    // Island style
    y = section(c, x, y, w, T(S::IslandStyleTitle));
    D2D1_RECT_F sc = D2D1::RectF(x, y, x + w, y + 196);
    card(c, sc);
    struct St { S name, desc; };
    St styles[] = {{S::DynamicIsland, S::DynamicIslandDesc}, {S::Notch, S::NotchDesc}, {S::Tab, S::TabDesc}};
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F t = D2D1::RectF(x + 16 + i * (cw + 16), y + 14, x + 16 + i * (cw + 16) + cw, y + 182);
        int id = kStyleBase + i;
        hits_.add(id, t);
        bool sel = (int)s.islandStyle == i;
        float hv = anim_.get(id).value();
        anim_.get(id).set(hot_ == id ? 1.f : 0.f);
        c.fill_rrect(t, 12, mix(p.hover, p.select, hv));
        island_preview(c, D2D1::RectF(t.left + 8, t.top + 8, t.right - 8, t.top + 66), (int)s.islandTheme, i);
        c.text(T(styles[i].name), D2D1::RectF(t.left + 10, t.top + 72, t.right - 10, t.top + 92), ts(12.5f, gfx::Weight::SemiBold, p.text));
        TextStyle ds = ts(11, gfx::Weight::Regular, p.text2, HAlign::Leading, VAlign::Top);
        ds.wrap = true;
        c.text(T(styles[i].desc), D2D1::RectF(t.left + 10, t.top + 94, t.right - 10, t.bottom - 6), ds);
        if (sel) c.stroke_rrect(inset(t, 1, 1), 11, p.accent, 2.f);
    }
    y += 196 + 22;

    // Island size
    y = section(c, x, y, w, T(S::IslandSizeTitle));
    D2D1_RECT_F zc = D2D1::RectF(x, y, x + w, y + 64);
    card(c, zc);
    const wchar_t* sizes[] = {T(S::Small), T(S::Medium), T(S::Large)};
    float sw = (w - 32) / 3;
    D2D1_RECT_F seg = D2D1::RectF(x + 16, y + 14, x + w - 16, y + 50);
    c.fill_rrect(seg, 10, p.hover);
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F t = D2D1::RectF(seg.left + i * sw, seg.top, seg.left + (i + 1) * sw, seg.bottom);
        int id = kSizeBase + i;
        hits_.add(id, t);
        if (s.islandSize == i) c.fill_rrect(inset(t, 3, 3), 8, settings().settingsDark ? white(0.16f) : white());
        c.text(sizes[i], t, ts(12.5f, gfx::Weight::Medium, p.text, HAlign::Center));
    }
    y += 64 + 22;
    return y;
}

float SettingsWindow::paint_general(Canvas& c, float x, float y, float w) {
    auto& s = settings();
    Pal p = pal();
    y = section(c, x, y, w, T(S::Behavior));
    struct R { int id; S t; S d; bool on; bool hasDesc; };
    R rows[] = {{kColorMatch, S::ColorMatch, S::ColorMatchDesc, s.colorMatch, true},
                {kLyrics, S::LyricsSetting, S::LyricsDesc, s.lyrics, true},
                {kHover, S::HoverExpand, S::HoverExpandDesc, s.islandHover, true},
                {kBatteryAct, S::BatteryActivity, S::BatteryActivityDesc, s.batteryActivity, true},
                {kBatteryPct, S::BatteryPercent, S::BatteryPercent, s.batteryPercent, false},
                {kClock24, S::Clock24, S::Clock24, s.clock24h, false}};
    card(c, D2D1::RectF(x, y, x + w, y + kRowH * (float)std::size(rows)));
    for (size_t i = 0; i < std::size(rows); ++i)
        y = switch_row(c, x, y, w, rows[i].id, T(rows[i].t), rows[i].hasDesc ? T(rows[i].d) : nullptr, rows[i].on,
                       i + 1 == std::size(rows));
    y += 22;

    y = section(c, x, y, w, T(S::System));
    float sysH = kRowH + 8 + kRowH * 3;
    card(c, D2D1::RectF(x, y, x + w, y + sysH));
    // taskbar segmented
    c.text(T(S::Taskbar), D2D1::RectF(x + 16, y + 10, x + w * 0.5f, y + 30), ts(13.5f, gfx::Weight::Medium, p.text));
    c.text(T(S::TaskbarDesc), D2D1::RectF(x + 16, y + 30, x + w * 0.5f, y + 50), ts(11.5f, gfx::Weight::Regular, p.text2));
    const wchar_t* tb[] = {T(S::TaskbarShow), T(S::TaskbarAutoHide), T(S::TaskbarHide)};
    D2D1_RECT_F seg = D2D1::RectF(x + w * 0.5f, y + 14, x + w - 16, y + 48);
    c.fill_rrect(seg, 9, p.hover);
    float sw = rw(seg) / 3;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F t = D2D1::RectF(seg.left + i * sw, seg.top, seg.left + (i + 1) * sw, seg.bottom);
        hits_.add(kTaskbarBase + i, t);
        if ((int)s.taskbar == i) c.fill_rrect(inset(t, 3, 3), 7, settings().settingsDark ? white(0.16f) : white());
        c.text(tb[i], t, ts(12, gfx::Weight::Medium, p.text, HAlign::Center));
    }
    c.fill_rect(D2D1::RectF(x + 16, y + kRowH + 3.5f, x + w - 16, y + kRowH + 4.5f), p.border);
    y += kRowH + 8;
    if (os::new_shell_flyouts()) // the Windows 11 22H2+ flyout cannot be hidden: show why instead of a dead switch
        y = switch_row(c, x, y, w, kReplaceOsd, T(S::ReplaceOsd), T(S::ReplaceOsdWin11), false, false);
    else
        y = switch_row(c, x, y, w, kReplaceOsd, T(S::ReplaceOsd), T(S::ReplaceOsdDesc), s.replaceOsd, false);
    y = switch_row(c, x, y, w, kWinA, T(S::WinAHook), T(S::WinAHookDesc), s.hookWinA, false);
    y = switch_row(c, x, y, w, kAutostart, T(S::Autostart), T(S::AutostartDesc), s.autostart, true);
    y += 22;

    // --- Menu bar & Dock ---
    auto segmented = [&](float yy, float leftFrac, int base, std::initializer_list<const wchar_t*> labels, int sel) {
        D2D1_RECT_F sg = D2D1::RectF(x + w * leftFrac, yy + 14, x + w - 16, yy + 48);
        c.fill_rrect(sg, 9, p.hover);
        float segW = rw(sg) / (float)labels.size();
        int i = 0;
        for (auto* l : labels) {
            D2D1_RECT_F t = D2D1::RectF(sg.left + i * segW, sg.top, sg.left + (i + 1) * segW, sg.bottom);
            hits_.add(base + i, t);
            if (sel == i) c.fill_rrect(inset(t, 3, 3), 7, settings().settingsDark ? white(0.16f) : white());
            c.text(l, t, ts(12, gfx::Weight::Medium, p.text, HAlign::Center));
            ++i;
        }
    };
    auto label2 = [&](float yy, float frac, const wchar_t* t1, const wchar_t* t2) {
        c.text(t1, D2D1::RectF(x + 16, yy + 10, x + w * frac - 8, yy + 30), ts(13.5f, gfx::Weight::Medium, p.text));
        TextStyle d = ts(11.5f, gfx::Weight::Regular, p.text2, HAlign::Leading, VAlign::Top);
        d.wrap = true;
        c.text(t2, D2D1::RectF(x + 16, yy + 30, x + w * frac - 8, yy + kRowH + 14), d);
    };
    y = section(c, x, y, w, T(S::Dock));
    float dockH = (kRowH + 16) * 2 + kRowH * 3;
    card(c, D2D1::RectF(x, y, x + w, y + dockH));
    label2(y, 0.42f, T(S::Dock), T(S::DockDesc));
    segmented(y, 0.42f, kDockBase, {T(S::Off), T(S::Always), T(S::Smart), T(S::TaskbarAutoHide)}, (int)s.dock);
    c.fill_rect(D2D1::RectF(x + 16, y + kRowH + 15.5f, x + w - 16, y + kRowH + 16.5f), p.border);
    y += kRowH + 16;
    y = switch_row(c, x, y, w, kDockMag, T(S::DockMagnify), T(S::DockMagnifyDesc), s.dockMagnify, false);
    y = switch_row(c, x, y, w, kDockPrev, T(S::DockPreviews), T(S::DockPreviewsDesc), s.dockPreviews, false);
    y = switch_row(c, x, y, w, kReplaceStart, T(S::ReplaceStart), T(S::ReplaceStartDesc), s.replaceStart, false);
    label2(y, 0.5f, T(S::MenuBarSetting), T(S::MenuBarDesc));
    segmented(y, 0.5f, kMenuBarBase, {T(S::Always), T(S::Smart)}, (int)s.menuBar);
    c.fill_rect(D2D1::RectF(x + 16, y + kRowH + 15.5f, x + w - 16, y + kRowH + 16.5f), p.border);
    y += kRowH + 16;
    y = switch_row(c, x, y, w, kInShots, T(S::InScreenshots), T(S::InScreenshotsDesc), s.barInScreenshots, true);
    y += 22;

    // Focus (pomodoro) lengths.
    y = section(c, x, y, w, T(S::FocusTimer));
    auto stepper = [&](float ry, int minusId, int plusId, const wchar_t* title, int minutes, bool divider) {
        c.text(title, D2D1::RectF(x + 16, ry, x + w * 0.6f, ry + kRowH), ts(13.5f, gfx::Weight::Medium, p.text));
        D2D1_RECT_F minus = D2D1::RectF(x + w - 180, ry + 14, x + w - 148, ry + 46);
        D2D1_RECT_F plus = D2D1::RectF(x + w - 48, ry + 14, x + w - 16, ry + 46);
        for (auto [id, rr] : {std::pair{minusId, minus}, std::pair{plusId, plus}}) {
            hits_.add(id, rr);
            float hv = anim_.get(id).value();
            anim_.get(id).set(hot_ == id ? 1.f : 0.f);
            c.fill_rrect(rr, 8, mix(p.hover, p.select, hv));
        }
        c.icon(icon::subtract, D2D1::Point2F((minus.left + minus.right) / 2, (minus.top + minus.bottom) / 2), 13, p.text);
        c.icon(icon::add, D2D1::Point2F((plus.left + plus.right) / 2, (plus.top + plus.bottom) / 2), 13, p.text);
        c.text(std::to_wstring(minutes) + L" " + T(S::Minutes), D2D1::RectF(minus.right, minus.top, plus.left, minus.bottom),
               ts(13, gfx::Weight::SemiBold, p.text, HAlign::Center));
        if (divider) c.fill_rect(D2D1::RectF(x + 16, ry + kRowH, x + w - 16, ry + kRowH + 1), p.border);
    };
    // Alarm sound pickers: "‹ name ›" plus a preview button.
    auto chooser = [&](float ry, int baseId, const wchar_t* title, const std::wstring& value, bool divider) {
        c.text(title, D2D1::RectF(x + 16, ry, x + w * 0.45f, ry + kRowH), ts(13.5f, gfx::Weight::Medium, p.text));
        D2D1_RECT_F prev = D2D1::RectF(x + w - 260, ry + 14, x + w - 228, ry + 46);
        D2D1_RECT_F next = D2D1::RectF(x + w - 92, ry + 14, x + w - 60, ry + 46);
        D2D1_RECT_F play = D2D1::RectF(x + w - 48, ry + 14, x + w - 16, ry + 46);
        for (auto [id, rr] : {std::pair{baseId, prev}, std::pair{baseId + 1, next}, std::pair{baseId + 2, play}}) {
            hits_.add(id, rr);
            float hv = anim_.get(id).value();
            anim_.get(id).set(hot_ == id ? 1.f : 0.f);
            c.fill_rrect(rr, 8, mix(p.hover, p.select, hv));
        }
        c.icon(icon::chevron_left, D2D1::Point2F((prev.left + prev.right) / 2, (prev.top + prev.bottom) / 2), 13, p.text);
        c.icon(icon::chevron_right, D2D1::Point2F((next.left + next.right) / 2, (next.top + next.bottom) / 2), 13, p.text);
        c.icon(icon::play, D2D1::Point2F((play.left + play.right) / 2, (play.top + play.bottom) / 2), 13, p.text, true);
        c.text(App::get().sounds.display_name(value), D2D1::RectF(prev.right + 4, prev.top, next.left - 4, prev.bottom),
               ts(13, gfx::Weight::SemiBold, p.text, HAlign::Center));
        if (divider) c.fill_rect(D2D1::RectF(x + 16, ry + kRowH, x + w - 16, ry + kRowH + 1), p.border);
    };
    card(c, D2D1::RectF(x, y, x + w, y + kRowH * 4 + 3));
    stepper(y, kFocusMinus, kFocusPlus, T(S::FocusLength), s.focusMinutes, true);
    stepper(y + kRowH + 1, kBreakMinus, kBreakPlus, T(S::BreakLength), s.breakMinutes, true);
    chooser(y + 2 * (kRowH + 1), kFocusSound, T(S::FocusSound), s.focusSound, true);
    chooser(y + 3 * (kRowH + 1), kBreakSound, T(S::BreakSound), s.breakSound, false);
    y += kRowH * 4 + 3 + 22;
    return y;
}

float SettingsWindow::paint_about(Canvas& c, float x, float y, float w) {
    Pal p = pal();
    D2D1_RECT_F logo = D2D1::RectF(x + w / 2 - 44, y + 10, x + w / 2 + 44, y + 98);
    c.fill_rrect_gradient(logo, 22, rgba(0x5E5CE6), rgba(0x0A84FF));
    c.fill_rrect(D2D1::RectF(logo.left + 18, logo.top + 34, logo.right - 18, logo.top + 54), 10, black());
    c.fill_circle(D2D1::Point2F(logo.right - 28, logo.top + 44), 3.5f, theme::green());
    y += 112;
    c.text(L"Ada", D2D1::RectF(x, y, x + w, y + 34), ts(24, gfx::Weight::Bold, p.text, HAlign::Center));
    c.text(T(S::AppDescription), D2D1::RectF(x, y + 34, x + w, y + 54), ts(13, gfx::Weight::Regular, p.text2, HAlign::Center));
    y += 74;
    card(c, D2D1::RectF(x, y, x + w, y + kRowH * 3));
    c.text(T(S::Version), D2D1::RectF(x + 16, y, x + w - 16, y + kRowH), ts(13.5f, gfx::Weight::Medium, p.text));
    c.text(L"1.0.0", D2D1::RectF(x + 16, y, x + w - 16, y + kRowH), ts(13, gfx::Weight::Regular, p.text2, HAlign::Trailing));
    c.fill_rect(D2D1::RectF(x + 16, y + kRowH - 0.5f, x + w - 16, y + kRowH + 0.5f), p.border);
    y += kRowH;
    c.text(T(S::Credits), D2D1::RectF(x + 16, y + 8, x + w - 16, y + 28), ts(13.5f, gfx::Weight::Medium, p.text));
    c.text(T(S::CreditsText), D2D1::RectF(x + 16, y + 28, x + w - 16, y + 50), ts(11.5f, gfx::Weight::Regular, p.text2));
    c.fill_rect(D2D1::RectF(x + 16, y + kRowH - 0.5f, x + w - 16, y + kRowH + 0.5f), p.border);
    y += kRowH;
    D2D1_RECT_F row = D2D1::RectF(x, y, x + w, y + kRowH);
    hits_.add(kOpenData, row);
    c.text(T(S::DataFolder), D2D1::RectF(x + 16, y, x + w - 16, y + kRowH), ts(13.5f, gfx::Weight::Medium, p.accent));
    c.icon(icon::open, D2D1::Point2F(x + w - 26, y + kRowH / 2), 15, p.accent);
    return y + kRowH + 22;
}

void SettingsWindow::paint(Canvas& c) {
    hits_.clear();
    Pal p = pal();
    float W = width(), H = height();
    c.fill_rect(D2D1::RectF(0, 0, W, H), p.bg);
    c.fill_rect(D2D1::RectF(0, 0, kSidebarW, H), p.sidebar);
    c.fill_rect(D2D1::RectF(kSidebarW - 1, 0, kSidebarW, H), p.border);

    // sidebar
    struct N { S label; const icon::Glyph* g; };
    N nav[] = {{S::General, &icon::settings}, {S::Appearance, &icon::paint_brush}, {S::About, &icon::info}};
    float y = 18;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F r = D2D1::RectF(12, y, kSidebarW - 12, y + 36);
        int id = kNavBase + i;
        hits_.add(id, r);
        float hv = anim_.get(id).value();
        anim_.get(id).set(hot_ == id ? 1.f : 0.f);
        if (page_ == i) c.fill_rrect(r, 8, p.select);
        else if (hv > 0.01f) c.fill_rrect(r, 8, with_alpha(p.hover, p.hover.a * hv));
        c.icon(*nav[i].g, D2D1::Point2F(r.left + 20, (r.top + r.bottom) / 2), 16, p.text);
        c.text(T(nav[i].label), D2D1::RectF(r.left + 40, r.top, r.right, r.bottom), ts(13.5f, gfx::Weight::Medium, p.text));
        y += 40;
    }

    // content
    float cx = kSidebarW + 32, cw = std::min(W - kSidebarW - 64, 620.f);
    c.push_clip(D2D1::RectF(kSidebarW, 0, W, H));
    c.push_translate(0, -scroll_.value());
    const wchar_t* titles[] = {T(S::General), T(S::Appearance), T(S::About)};
    c.text(titles[page_], D2D1::RectF(cx, 26, cx + cw, 62), ts(24, gfx::Weight::Bold, p.text));
    float top = 82;
    float end = page_ == 0 ? paint_general(c, cx, top, cw) : page_ == 1 ? paint_appearance(c, cx, top, cw) : paint_about(c, cx, top, cw);
    contentH_ = end + 10;
    if (debugBottom_) { // snapshot tooling: jump to the end of the page once its height is known
        debugBottom_ = false;
        scroll_.snap(std::max(0.f, contentH_ - H));
        invalidate();
    }
    c.pop_transform();
    c.pop_clip();

    // scroll indicator
    if (contentH_ > H) {
        float frac = H / contentH_;
        float th = std::max(30.f, H * frac);
        float ty = (H - th) * (scroll_.value() / std::max(1.f, contentH_ - H));
        c.fill_rrect(D2D1::RectF(W - 7, ty + 2, W - 3, ty + th - 2), 2, p.text2);
    }
}

bool SettingsWindow::tick(float dt) {
    bool a = anim_.step(dt);
    bool b = scroll_.step(dt);
    return a || b;
}

void SettingsWindow::on_mouse_move(float x, float y) {
    int h = x < kSidebarW ? hits_.at(x, y) : hits_.at(x, y + scroll_.value());
    if (x < kSidebarW) {
        int hs = hits_.at(x, y);
        h = hs >= kNavBase && hs < kNavBase + 3 ? hs : -1;
    }
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void SettingsWindow::on_mouse_leave() {
    hot_ = -1;
    invalidate();
}

void SettingsWindow::on_mouse_down(float x, float y, int button) {
    if (button != 0) return;
    int id;
    if (x < kSidebarW) {
        id = hits_.at(x, y);
        if (id < kNavBase || id >= kNavBase + 3) return;
    } else {
        id = hits_.at(x, y + scroll_.value());
        if (id >= kNavBase && id < kNavBase + 3) return;
    }
    if (id >= 0) click(id);
}

void SettingsWindow::click(int id) {
    auto& s = settings();
    bool changed = true;
    if (id >= kNavBase && id < kNavBase + 3) {
        page_ = id - kNavBase;
        scroll_.snap(0);
        changed = false;
    } else if (id == kDark) {
        s.settingsDark = !s.settingsDark;
        BOOL dark = s.settingsDark;
        DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
    } else if (id == kLangTr) s.language = L"tr";
    else if (id == kLangEn) s.language = L"en";
    else if (id >= kThemeBase && id < kThemeBase + 3) s.islandTheme = (IslandTheme)(id - kThemeBase);
    else if (id >= kStyleBase && id < kStyleBase + 3) s.islandStyle = (IslandStyle)(id - kStyleBase);
    else if (id >= kSizeBase && id < kSizeBase + 3) s.islandSize = id - kSizeBase;
    else if (id == kColorMatch) s.colorMatch = !s.colorMatch;
    else if (id == kLyrics) s.lyrics = !s.lyrics;
    else if (id == kHover) s.islandHover = !s.islandHover;
    else if (id == kBatteryAct) s.batteryActivity = !s.batteryActivity;
    else if (id == kBatteryPct) s.batteryPercent = !s.batteryPercent;
    else if (id == kClock24) s.clock24h = !s.clock24h;
    else if (id >= kTaskbarBase && id < kTaskbarBase + 3) s.taskbar = (TaskbarMode)(id - kTaskbarBase);
    else if (id == kReplaceOsd) {
        if (os::new_shell_flyouts()) changed = false;
        else s.replaceOsd = !s.replaceOsd;
    }
    else if (id == kWinA) s.hookWinA = !s.hookWinA;
    else if (id == kAutostart) s.autostart = !s.autostart;
    else if (id >= kDockBase && id < kDockBase + 4) s.dock = (DockMode)(id - kDockBase);
    else if (id == kDockMag) s.dockMagnify = !s.dockMagnify;
    else if (id == kDockPrev) s.dockPreviews = !s.dockPreviews;
    else if (id == kReplaceStart) s.replaceStart = !s.replaceStart;
    else if (id >= kMenuBarBase && id < kMenuBarBase + 2) s.menuBar = (MenuBarMode)(id - kMenuBarBase);
    else if (id == kInShots) s.barInScreenshots = !s.barInScreenshots;
    else if (id == kFocusMinus || id == kFocusPlus) {
        if (!App::get().focus.owned) s.focusMinutes = std::clamp(s.focusMinutes + (id == kFocusPlus ? 5 : -5), 5, 120);
    } else if ((id >= kFocusSound && id < kFocusSound + 3) || (id >= kBreakSound && id < kBreakSound + 3)) {
        bool isFocus = id < kBreakSound;
        std::wstring& v = isFocus ? s.focusSound : s.breakSound;
        int k = id - (isFocus ? kFocusSound : kBreakSound);
        auto& snd = App::get().sounds;
        if (k == 2) {
            snd.play(v, true); // preview
            changed = false;
        } else {
            auto ch = snd.choices();
            size_t idx = 0;
            for (size_t i = 0; i < ch.size(); ++i)
                if (ch[i] == v) idx = i;
            idx = k == 1 ? (idx + 1) % ch.size() : (idx + ch.size() - 1) % ch.size();
            v = ch[idx];
            snd.play(v, true); // hear the new choice right away
        }
    } else if (id == kBreakMinus || id == kBreakPlus) {
        if (!App::get().focus.owned) s.breakMinutes = std::clamp(s.breakMinutes + (id == kBreakPlus ? 1 : -1), 1, 60);
    } else if (id == kOpenData) {
        ShellExecuteW(nullptr, L"open", app_data_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        changed = false;
    } else {
        changed = false;
    }
    if (changed) {
        settings_changed();
        SetWindowTextW(hwnd_, lang_tr() ? L"Ada Ayarları" : L"Ada Settings");
    }
    invalidate();
}

void SettingsWindow::on_wheel(float x, float, float delta) {
    if (x < kSidebarW) return;
    float maxScroll = std::max(0.f, contentH_ - height());
    scroll_.set(std::clamp(scroll_.target() - delta * 80.f, 0.f, maxScroll));
    invalidate();
}

void SettingsWindow::on_key(UINT vk, bool down) {
    if (down && vk == VK_ESCAPE) hide();
}

HCURSOR SettingsWindow::cursor_at(float x, float y) {
    int id = x < kSidebarW ? hits_.at(x, y) : hits_.at(x, y + scroll_.value());
    return LoadCursorW(nullptr, id >= 0 ? IDC_HAND : IDC_ARROW);
}

} // namespace ada::ui
