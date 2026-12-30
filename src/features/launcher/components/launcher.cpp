#include "pch.h"
#include "features/launcher/components/launcher.h"
#include "app/app.h"
#include "lib/runtime/dispatch.h"
#include "config/i18n.h"
#include "config/settings.h"
#include "config/demo.h"
#include "lib/windows/power.h"
#include "lib/windows/shell.h"

#define SECURITY_WIN32
#include <security.h>
#include <secext.h>
#include <sddl.h>
#include <ctime>
#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "advapi32.lib")

namespace ada::ui {
namespace {

enum Id {
    kSearch = 1, kAllAppsBtn, kBackBtn, kUser, kSettingsBtn, kExplorerBtn, kPowerBtn,
    kPinBase = 100, kRecBase = 200, kResultBase = 300, kDetailBase = 400, kMenuBase = 500,
    kRowBase = 10000
};

constexpr float kRadius = 26.f;
constexpr int kCols = 6;
constexpr int kPinRows = 3;
constexpr float kCellH = 84.f;
constexpr float kRecH = 54.f;
constexpr float kRowH = 44.f, kLetterH = 30.f;
constexpr float kResH = 50.f;
constexpr float kFooterH = 64.f;
constexpr float kMenuW = 236.f, kMenuRow = 34.f;

gfx::GlassShape launcher_glass() {
    gfx::GlassShape g;
    g.tint = D2D1::ColorF(0.05f, 0.06f, 0.10f, 0.44f);
    g.refraction = 12.f;
    g.rim = 0.70f;
    g.shadow = 0.65f;
    g.saturation = 1.5f;
    g.brightness = 0.92f;
    return g;
}

void shell_open(const wchar_t* what, const wchar_t* params = nullptr) {
    std::wstring w = what, p = params ? params : L"";
    bg_run([w, p] {
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        sei.lpVerb = L"open";
        sei.lpFile = w.c_str();
        sei.lpParameters = p.empty() ? nullptr : p.c_str();
        sei.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&sei);
    });
}

std::wstring first_letter(const std::wstring& name) {
    if (name.empty()) return L"#";
    wchar_t ch[2] = {name[0], 0};
    if (!IsCharAlphaW(ch[0])) return L"#";
    LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_UPPERCASE, ch, 1, ch, 1, nullptr, nullptr, 0);
    return std::wstring(1, ch[0]);
}

} // namespace

// ================================================================================== lifecycle
bool Launcher::init() {
    SurfaceOptions o;
    o.title = L"Ada Start";
    o.noActivate = false;
    o.usesGlass = true;
    o.layer = 2;
    if (!create(o)) return false;
    search_.chrome = false;
    search_.fontSize = 15.f;
    return true;
}

void Launcher::load_user() {
    if (userLoaded_) return;
    userLoaded_ = true;
    bool demoMode = demo_on();
    bg_run([demoMode] {
        if (demoMode) { // sample identity for screenshots (config/demo.h)
            ComPtr<IWICBitmapSource> pic = gfx::decode_image_file(demo_file(L"avatar.png"), 96);
            ui_post([pic] {
                auto* l = App::get().launcher();
                if (!l) return;
                l->userName_ = L"Ada User";
                l->avatarSrc_ = pic;
                l->avatar_.Reset();
                l->invalidate();
            });
            return;
        }
        std::wstring name;
        wchar_t buf[256];
        ULONG n = (ULONG)std::size(buf);
        if (GetUserNameExW(NameDisplay, buf, &n) && n > 1) name.assign(buf, n);
        if (name.empty()) {
            DWORD m = (DWORD)std::size(buf);
            if (GetUserNameW(buf, &m)) name = buf;
        }
        // Account picture: HKLM\...\AccountPicture\Users\<SID>\Image96 -> file path.
        ComPtr<IWICBitmapSource> pic;
        HANDLE tok = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            BYTE tb[256];
            DWORD len = 0;
            if (GetTokenInformation(tok, TokenUser, tb, sizeof(tb), &len)) {
                LPWSTR sid = nullptr;
                if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(tb)->User.Sid, &sid)) {
                    std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\";
                    key += sid;
                    LocalFree(sid);
                    wchar_t path[MAX_PATH * 2] = {};
                    DWORD cb = sizeof(path);
                    for (const wchar_t* v : {L"Image96", L"Image192", L"Image64", L"Image48"}) {
                        cb = sizeof(path);
                        if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), v, RRF_RT_REG_SZ, nullptr, path, &cb) == ERROR_SUCCESS) {
                            pic = gfx::decode_image_file(path, 96);
                            if (pic) break;
                        }
                    }
                }
            }
            CloseHandle(tok);
        }
        ui_post([name, pic] {
            auto* l = App::get().launcher();
            if (!l) return;
            l->userName_ = name;
            l->avatarSrc_ = pic;
            l->avatar_.Reset();
            l->invalidate();
        });
    });
}

D2D1_RECT_F Launcher::card() const { return rect_xywh(pad_, pad_, W_, H_); }

void Launcher::place() {
    auto& app = App::get();
    RECT m = app.monitor();
    float s = app.scale();
    int wpx = (int)std::ceil((W_ + 2 * pad_) * s), hpx = (int)std::ceil((H_ + 2 * pad_) * s);
    // Sit just above the Dock (or the bottom edge when the Dock is off).
    float clearance = settings().dock == DockMode::Off ? 14.f : 66.f + 6.f + 12.f;
    int bottom = m.bottom - (int)((clearance - pad_) * s);
    int top = std::max<int>(m.top + app.bar_height_px() + 6, bottom - hpx);
    int x = (m.left + m.right) / 2 - wpx / 2;
    set_rect(RECT{x, top, x + wpx, top + hpx});
}

void Launcher::open() {
    if (open_) return;
    auto& app = App::get();
    app.close_panels();
    app.catalog.refresh();
    load_user();
    open_ = true;
    allApps_ = false;
    menuOpen_ = false;
    menuT_.snap(0.f);
    search_.set(L"");
    search_.focused = true;
    search_.blinkStart = GetTickCount64();
    lastQuery_.clear();
    results_.clear();
    sel_ = 0;
    scroll_.snap(0.f);
    scrollTarget_ = 0;
    lastMode_ = Mode::Home;
    viewT_.snap(1.f);
    build_recs();
    place();
    if (!shown()) appear_.snap(0.f);
    appear_.set(1.f, springs::snappy);
    show(true);
    sys::shell::force_foreground(hwnd_);
    invalidate();
}

void Launcher::close() {
    if (!open_) return;
    open_ = false;
    closedAt_ = GetTickCount64();
    menuOpen_ = false;
    search_.focused = false;
    appear_.set(0.f, springs::quick);
    invalidate();
}

void Launcher::toggle() {
    if (open_) close();
    else if (GetTickCount64() - closedAt_ > 250) open(); // the click that just closed us (focus loss)
}

void Launcher::catalog_changed() {
    if (!open_) return;
    if (allApps_) build_rows();
    if (!search_.text.empty()) {
        // Icons and file names arrive while the list is in use: stay on the item chosen with the arrow keys.
        const int before = sel_;
        const sys::SearchResult chosen = before > 0 && before < (int)results_.size() ? results_[before] : sys::SearchResult{};
        lastQuery_.clear();
        update_search();
        if (before > 0) {
            auto it = std::find_if(results_.begin(), results_.end(), [&](const sys::SearchResult& r) {
                return r.kind == chosen.kind && r.app == chosen.app && r.title == chosen.title && r.target == chosen.target;
            });
            if (it != results_.end()) sel_ = (int)(it - results_.begin());
        }
    }
    build_recs();
    invalidate();
}

void Launcher::debug_query(const std::wstring& q) {
    search_.set(q);
    update_search();
    invalidate();
}

void Launcher::debug_all_apps(bool on) {
    allApps_ = on;
    if (on) build_rows();
    invalidate();
}

// ================================================================================== data
Launcher::Mode Launcher::mode() const {
    if (!search_.text.empty()) return Mode::Search;
    return allApps_ ? Mode::AllApps : Mode::Home;
}

void Launcher::update_search() {
    if (search_.text == lastQuery_) return;
    lastQuery_ = search_.text;
    results_ = search_.text.empty() ? std::vector<sys::SearchResult>{} : App::get().catalog.search(search_.text, 8);
    sel_ = 0;
    invalidate();
}

void Launcher::build_rows() {
    rows_.clear();
    auto& apps = App::get().catalog.apps();
    float y = 0;
    std::wstring cur;
    for (int i = 0; i < (int)apps.size(); ++i) {
        std::wstring l = first_letter(apps[i].name);
        if (l != cur) {
            cur = l;
            rows_.push_back(Row{true, l, -1, y, kLetterH});
            y += kLetterH;
        }
        rows_.push_back(Row{false, L"", i, y, kRowH});
        y += kRowH;
    }
    listH_ = y;
    clamp_scroll();
}

void Launcher::build_recs() {
    recs_.clear();
    auto& cat = App::get().catalog;
    auto& apps = cat.apps();
    for (int i : cat.recently_installed(2)) {
        if (i < 0 || i >= (int)apps.size()) continue;
        Rec r;
        r.isApp = true;
        r.app = i;
        r.title = apps[i].name;
        r.subtitle = T(S::NewlyInstalled);
        recs_.push_back(std::move(r));
    }
    for (auto& f : cat.recent_files()) {
        if (recs_.size() >= 6) break;
        Rec r;
        r.path = f.path;
        r.title = f.name;
        r.subtitle = relative_time(f.modified);
        recs_.push_back(std::move(r));
    }
    // Not enough history yet: fill with frequently used apps.
    for (int i : cat.frequent(6)) {
        if (recs_.size() >= 6) break;
        if (i < 0 || i >= (int)apps.size()) continue;
        bool dup = std::any_of(recs_.begin(), recs_.end(), [&](const Rec& r) { return r.isApp && r.app == i; });
        if (dup) continue;
        Rec r;
        r.isApp = true;
        r.app = i;
        r.title = apps[i].name;
        r.subtitle = relative_time(apps[i].lastLaunch);
        recs_.push_back(std::move(r));
    }
}

std::wstring Launcher::relative_time(long long t) const {
    if (t <= 0) return T(S::App);
    long long now = (long long)std::time(nullptr);
    long long d = std::max<long long>(0, now - t);
    bool tr = lang_tr();
    wchar_t b[64];
    if (d < 60) return T(S::JustNow);
    if (d < 3600) swprintf_s(b, tr ? L"%lld dk önce" : L"%lld min ago", d / 60);
    else if (d < 86400) swprintf_s(b, tr ? L"%lld sa önce" : L"%lld h ago", d / 3600);
    else if (d < 2 * 86400) return T(S::Yesterday);
    else if (d < 30 * 86400) swprintf_s(b, tr ? L"%lld gün önce" : L"%lld days ago", d / 86400);
    else {
        time_t tt = (time_t)t;
        tm lt{};
        localtime_s(&lt, &tt);
        swprintf_s(b, L"%02d.%02d.%04d", lt.tm_mday, lt.tm_mon + 1, lt.tm_year + 1900);
    }
    return b;
}

ID2D1Bitmap1* Launcher::app_bitmap(int app) {
    auto& cat = App::get().catalog;
    auto& apps = cat.apps();
    if (app < 0 || app >= (int)apps.size()) return nullptr;
    const auto& a = apps[app];
    auto& ic = appIcons_[a.id];
    if (ic.bmp && ic.ver == a.iconVersion) return ic.bmp.Get();
    if (auto src = cat.app_icon(app)) {
        ic.bmp = gfx::make_bitmap(src.Get());
        ic.ver = a.iconVersion;
    }
    return ic.bmp.Get();
}

ID2D1Bitmap1* Launcher::file_bitmap(const std::wstring& path) {
    auto it = fileIcons_.find(path);
    if (it != fileIcons_.end()) return it->second.Get();
    if (auto src = App::get().catalog.file_icon(path)) {
        auto bmp = gfx::make_bitmap(src.Get());
        if (fileIcons_.size() > 96) fileIcons_.clear();
        fileIcons_[path] = bmp;
        return bmp.Get();
    }
    return nullptr;
}

void Launcher::draw_app_icon(Canvas& c, int app, D2D1_RECT_F r) {
    if (auto* b = app_bitmap(app)) {
        c.bitmap(b, r);
        return;
    }
    auto& apps = App::get().catalog.apps();
    c.fill_rrect(r, rw(r) * 0.24f, white(0.14f));
    std::wstring l = app >= 0 && app < (int)apps.size() ? first_letter(apps[app].name) : L"?";
    c.text(l, r, ts(rw(r) * 0.42f, gfx::Weight::SemiBold, white(0.85f), HAlign::Center));
}

void Launcher::draw_result_icon(Canvas& c, const sys::SearchResult& res, D2D1_RECT_F r) {
    using K = sys::ResultKind;
    float s = rw(r);
    D2D1_POINT_2F mid = D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    switch (res.kind) {
    case K::App: draw_app_icon(c, res.app, r); return;
    case K::File:
        if (auto* b = file_bitmap(res.target)) c.bitmap(b, r);
        else c.icon(icon::document, mid, s * 0.8f, white(0.85f));
        return;
    case K::Setting:
        c.fill_rrect(r, s * 0.24f, rgba(0x636366));
        c.icon(icon::settings, mid, s * 0.6f, white(), true);
        return;
    case K::Command:
        c.fill_rrect(r, s * 0.24f, rgba(0x1C1C1E));
        c.stroke_rrect(inset(r, 0.5f, 0.5f), s * 0.24f, white(0.18f), 1.f);
        c.icon(icon::code, mid, s * 0.58f, white(0.9f));
        return;
    case K::Web:
        c.fill_rrect_gradient(r, s * 0.24f, rgba(0x32ADE6), rgba(0x0A84FF));
        c.icon(icon::globe, mid, s * 0.6f, white(), true);
        return;
    }
}

std::vector<Launcher::MenuItem> Launcher::actions_for(const Target& t) const {
    using K = sys::ResultKind;
    std::vector<MenuItem> v;
    auto& cat = App::get().catalog;
    if (t.kind == K::App) {
        auto& apps = cat.apps();
        if (t.app < 0 || t.app >= (int)apps.size()) return v;
        const auto& a = apps[t.app];
        v.push_back({aOpen, T(S::Open), &icon::open});
        if (!a.packaged) v.push_back({aAdmin, T(S::RunAsAdmin), &icon::lock_closed});
        if (!a.target.empty()) v.push_back({aLocation, T(S::OpenFileLocation), &icon::folder});
        if (cat.is_pinned(a.id)) v.push_back({aUnpin, T(S::UnpinFromStart), &icon::pin});
        else v.push_back({aPin, T(S::PinToStart), &icon::pin});
        v.push_back({aUninstall, T(S::Uninstall), &icon::dismiss});
    } else if (t.kind == K::File) {
        v.push_back({aOpen, T(S::Open), &icon::open});
        v.push_back({aLocation, T(S::OpenFileLocation), &icon::folder});
    } else {
        v.push_back({aOpen, T(S::Open), &icon::open});
    }
    return v;
}

// ================================================================================== paint
bool Launcher::hover_row(Canvas& c, int id, D2D1_RECT_F r, float radius, float strength) {
    hits_.add(id, r);
    auto& s = hl_.get(id);
    s.set(hot_ == id && !menuOpen_ ? 1.f : 0.f);
    float v = s.value();
    if (pressed_ == id) v = 1.4f;
    if (v > 0.01f) c.fill_rrect(r, radius, white(strength * v));
    return hot_ == id;
}

void Launcher::paint(Canvas& c) {
    hits_.clear();
    float a = clamp01(appear_.value());
    if (a < 0.005f) return;
    D2D1_RECT_F cr = card();
    c.push_opacity(a);
    c.push_translate(0, (1.f - a) * 22.f);
    c.push_scale(0.965f + 0.035f * a, (cr.left + cr.right) / 2, cr.bottom);

    c.glass(cr, kRadius, launcher_glass());
    c.stroke_rrect(inset(cr, 0.5f, 0.5f), kRadius - 0.5f, white(0.13f), 1.f);

    paint_search_box(c, cr);
    D2D1_RECT_F body = D2D1::RectF(cr.left, cr.top + 84.f, cr.right, cr.bottom - kFooterH);
    Mode m = mode();
    if (m != lastMode_) {
        lastMode_ = m;
        viewT_.snap(0.f);
        viewT_.set(1.f);
    }
    float vt = clamp01(viewT_.value());
    c.push_opacity(vt);
    c.push_translate(0, (1.f - vt) * 10.f);
    if (m == Mode::Home) paint_home(c, body);
    else if (m == Mode::AllApps) paint_all(c, body);
    else paint_search(c, body);
    c.pop_transform();
    c.pop_opacity();
    paint_footer(c, cr);
    if (menuOpen_ || menuT_.value() > 0.01f) paint_menu(c);

    c.pop_transform();
    c.pop_transform();
    c.pop_opacity();
}

void Launcher::paint_search_box(Canvas& c, D2D1_RECT_F cr) {
    D2D1_RECT_F sb = D2D1::RectF(cr.left + 20, cr.top + 20, cr.right - 20, cr.top + 66);
    searchRect_ = sb;
    hits_.add(kSearch, sb);
    c.fill_rrect(sb, rh(sb) / 2, white(0.10f));
    c.stroke_rrect(inset(sb, 0.5f, 0.5f), rh(sb) / 2 - 0.5f, white(search_.focused ? 0.20f : 0.10f), 1.f);
    c.icon(icon::search, D2D1::Point2F(sb.left + 24, (sb.top + sb.bottom) / 2), 19.f, white(0.75f));
    search_.paint(c, D2D1::RectF(sb.left + 38, sb.top, sb.right - 18, sb.bottom), T(S::SearchPlaceholder));
}

void Launcher::paint_home(Canvas& c, D2D1_RECT_F body) {
    auto& cat = App::get().catalog;
    auto& apps = cat.apps();
    float L = body.left + 28, R = body.right - 28;
    float y = body.top;

    c.text(T(S::Pinned), D2D1::RectF(L, y, L + 260, y + 26), ts(14.f, gfx::Weight::SemiBold));
    {
        std::wstring t = T(S::AllApps);
        TextStyle st = ts(12.5f, gfx::Weight::Medium, white(0.92f), HAlign::Center);
        float bw = c.measure(t, st).width + 40.f;
        D2D1_RECT_F b = D2D1::RectF(R - bw, y, R, y + 26);
        c.fill_rrect(b, 13.f, white(0.09f));
        hover_row(c, kAllAppsBtn, b, 13.f, 0.10f);
        c.text(t, D2D1::RectF(b.left, b.top, b.right - 14, b.bottom), st);
        c.icon(icon::chevron_right, D2D1::Point2F(b.right - 15, (b.top + b.bottom) / 2), 12.f, white(0.8f));
    }
    y += 36;

    auto pins = cat.pinned();
    float gl = body.left + 18, gw = (rw(body) - 36) / kCols;
    int n = std::min<int>((int)pins.size(), kCols * kPinRows);
    for (int i = 0; i < n; ++i) {
        int app = pins[i];
        if (app < 0 || app >= (int)apps.size()) continue;
        int col = i % kCols, row = i / kCols;
        D2D1_RECT_F cell = D2D1::RectF(gl + col * gw + 3, y + row * kCellH, gl + (col + 1) * gw - 3, y + (row + 1) * kCellH - 4);
        hover_row(c, kPinBase + i, cell, 12.f);
        float is = 42.f;
        float cx = (cell.left + cell.right) / 2;
        draw_app_icon(c, app, D2D1::RectF(cx - is / 2, cell.top + 9, cx + is / 2, cell.top + 9 + is));
        TextStyle st = ts(11.5f, gfx::Weight::Regular, white(0.92f), HAlign::Center, VAlign::Top);
        st.wrap = true;
        c.text(apps[app].name, D2D1::RectF(cell.left + 4, cell.top + 56, cell.right - 4, cell.bottom - 1), st);
    }
    if (n == 0 && cat.ready())
        c.text(L"—", D2D1::RectF(L, y, R, y + kCellH), ts(13.f, gfx::Weight::Regular, theme::text3(), HAlign::Center));
    y += kPinRows * kCellH + 6;

    c.text(T(S::Recommended), D2D1::RectF(L, y, R, y + 26), ts(14.f, gfx::Weight::SemiBold));
    y += 32;
    float cw = (rw(body) - 36) / 2;
    for (size_t i = 0; i < recs_.size() && i < 6; ++i) {
        int col = (int)i % 2, row = (int)i / 2;
        D2D1_RECT_F r = D2D1::RectF(gl + col * cw + 3, y + row * kRecH, gl + (col + 1) * cw - 3, y + (row + 1) * kRecH - 4);
        if (r.bottom > body.bottom - 2) break;
        hover_row(c, kRecBase + (int)i, r, 10.f);
        D2D1_RECT_F ir = rect_xywh(r.left + 10, (r.top + r.bottom) / 2 - 16, 32, 32);
        auto& rc = recs_[i];
        if (rc.isApp) draw_app_icon(c, rc.app, ir);
        else if (auto* b = file_bitmap(rc.path)) c.bitmap(b, ir);
        else c.icon(icon::document, D2D1::Point2F(ir.left + 16, ir.top + 16), 26.f, white(0.8f));
        c.text(rc.title, D2D1::RectF(ir.right + 12, r.top + 7, r.right - 8, r.top + 27), ts(13.f, gfx::Weight::Medium));
        c.text(rc.subtitle, D2D1::RectF(ir.right + 12, r.top + 26, r.right - 8, r.bottom - 6), ts(11.5f, gfx::Weight::Regular, theme::text2()));
    }
}

void Launcher::paint_all(Canvas& c, D2D1_RECT_F body) {
    float L = body.left + 28, R = body.right - 28;
    float y = body.top;
    c.text(T(S::AllApps), D2D1::RectF(L, y, L + 300, y + 26), ts(14.f, gfx::Weight::SemiBold));
    {
        std::wstring t = T(S::Back);
        TextStyle st = ts(12.5f, gfx::Weight::Medium, white(0.92f), HAlign::Center);
        float bw = c.measure(t, st).width + 40.f;
        D2D1_RECT_F b = D2D1::RectF(R - bw, y, R, y + 26);
        c.fill_rrect(b, 13.f, white(0.09f));
        hover_row(c, kBackBtn, b, 13.f, 0.10f);
        c.icon(icon::chevron_left, D2D1::Point2F(b.left + 15, (b.top + b.bottom) / 2), 12.f, white(0.8f));
        c.text(t, D2D1::RectF(b.left + 14, b.top, b.right, b.bottom), st);
    }
    D2D1_RECT_F area = D2D1::RectF(body.left + 12, y + 36, body.right - 12, body.bottom - 6);
    listViewH_ = rh(area);
    if (rows_.empty()) build_rows();
    auto& apps = App::get().catalog.apps();
    float sc = scroll_.value();
    c.push_clip(area);
    for (auto& row : rows_) {
        float top = area.top + row.y - sc;
        if (top + row.h < area.top) continue;
        if (top > area.bottom) break;
        if (row.header) {
            c.text(row.letter, D2D1::RectF(area.left + 16, top + 6, area.right, top + row.h), ts(13.f, gfx::Weight::SemiBold, theme::text2()));
            continue;
        }
        if (row.app < 0 || row.app >= (int)apps.size()) continue;
        D2D1_RECT_F r = D2D1::RectF(area.left + 4, top + 2, area.right - 4, top + row.h - 2);
        D2D1_RECT_F visible = r;
        visible.top = std::max(visible.top, area.top);
        visible.bottom = std::min(visible.bottom, area.bottom);
        hits_.add(kRowBase + row.app, visible);
        auto& s = hl_.get(kRowBase + row.app);
        s.set(hot_ == kRowBase + row.app && !menuOpen_ ? 1.f : 0.f);
        if (s.value() > 0.01f) c.fill_rrect(r, 10.f, white(0.10f * s.value()));
        draw_app_icon(c, row.app, rect_xywh(r.left + 12, (r.top + r.bottom) / 2 - 15, 30, 30));
        c.text(apps[row.app].name, D2D1::RectF(r.left + 56, r.top, r.right - 10, r.bottom), ts(13.5f, gfx::Weight::Regular));
    }
    c.pop_clip();
    // Scroll indicator.
    if (listH_ > listViewH_ + 1) {
        float frac = listViewH_ / listH_;
        float th = std::max(30.f, rh(area) * frac);
        float ty = area.top + (rh(area) - th) * (sc / std::max(1.f, listH_ - listViewH_));
        c.fill_rrect(D2D1::RectF(area.right - 3, ty, area.right + 1, ty + th), 2.f, white(0.22f));
    }
}

void Launcher::paint_search(Canvas& c, D2D1_RECT_F body) {
    float L = body.left + 20;
    float listR = body.left + 352;
    float y = body.top;
    if (results_.empty()) {
        c.text(T(S::NoResults), D2D1::RectF(body.left, y + 40, body.right, y + 80), ts(14.f, gfx::Weight::Regular, theme::text2(), HAlign::Center));
        return;
    }
    c.text(T(S::BestMatch), D2D1::RectF(L + 8, y, listR, y + 22), ts(12.f, gfx::Weight::SemiBold, theme::text2()));
    y += 26;
    for (size_t i = 0; i < results_.size(); ++i) {
        auto& res = results_[i];
        if (i == 1) y += 8; // gap after the best match
        D2D1_RECT_F r = D2D1::RectF(L, y, listR, y + kResH - 4);
        if (r.bottom > body.bottom - 4) break;
        bool selected = (int)i == sel_;
        hits_.add(kResultBase + (int)i, r);
        auto& s = hl_.get(kResultBase + (int)i);
        s.set(selected ? 1.f : 0.f);
        if (s.value() > 0.01f) c.fill_rrect(r, 10.f, with_alpha(theme::blue(), 0.85f * s.value()));
        else if (hot_ == kResultBase + (int)i) c.fill_rrect(r, 10.f, white(0.08f));
        draw_result_icon(c, res, rect_xywh(r.left + 10, (r.top + r.bottom) / 2 - 15, 30, 30));
        c.text(res.title, D2D1::RectF(r.left + 52, r.top + 5, r.right - 10, r.top + 25), ts(13.5f, gfx::Weight::Medium));
        c.text(res.subtitle, D2D1::RectF(r.left + 52, r.top + 24, r.right - 10, r.bottom - 4),
               ts(11.5f, gfx::Weight::Regular, selected ? white(0.8f) : theme::text2()));
        y += kResH;
    }

    // Detail pane for the selected result.
    if (sel_ < 0 || sel_ >= (int)results_.size()) return;
    auto& res = results_[sel_];
    D2D1_RECT_F p = D2D1::RectF(listR + 12, body.top, body.right - 20, body.bottom - 10);
    c.fill_rrect(p, 16.f, white(0.06f));
    c.stroke_rrect(inset(p, 0.5f, 0.5f), 15.5f, white(0.07f), 1.f);
    float cx = (p.left + p.right) / 2;
    draw_result_icon(c, res, D2D1::RectF(cx - 32, p.top + 26, cx + 32, p.top + 90));
    TextStyle tt = ts(16.f, gfx::Weight::SemiBold, white(), HAlign::Center, VAlign::Top);
    tt.wrap = true;
    c.text(res.title, D2D1::RectF(p.left + 16, p.top + 102, p.right - 16, p.top + 146), tt);
    c.text(res.subtitle, D2D1::RectF(p.left + 16, p.top + 146, p.right - 16, p.top + 166),
           ts(12.f, gfx::Weight::Regular, theme::text2(), HAlign::Center));
    float ay = p.top + 182;
    c.fill_rect(D2D1::RectF(p.left + 16, ay, p.right - 16, ay + 1), white(0.10f));
    ay += 10;
    Target t;
    t.kind = res.kind;
    t.app = res.app;
    t.result = res;
    auto acts = actions_for(t);
    for (auto& act : acts) {
        D2D1_RECT_F r = D2D1::RectF(p.left + 10, ay, p.right - 10, ay + 36);
        if (r.bottom > p.bottom - 6) break;
        hover_row(c, kDetailBase + act.action, r, 9.f);
        c.icon(*act.glyph, D2D1::Point2F(r.left + 20, (r.top + r.bottom) / 2), 16.f,
               act.action == aUninstall ? theme::red() : white(0.9f));
        c.text(act.label, D2D1::RectF(r.left + 40, r.top, r.right - 8, r.bottom),
               ts(13.f, gfx::Weight::Regular, act.action == aUninstall ? theme::red() : white()));
        ay += 38;
    }
}

void Launcher::paint_footer(Canvas& c, D2D1_RECT_F cr) {
    D2D1_RECT_F f = D2D1::RectF(cr.left, cr.bottom - kFooterH, cr.right, cr.bottom);
    c.push_clip_round(cr, kRadius);
    c.fill_rect(f, black(0.22f));
    c.pop_clip();
    c.fill_rect(D2D1::RectF(f.left, f.top, f.right, f.top + 1), white(0.08f));
    float cy = (f.top + f.bottom) / 2;

    // User
    std::wstring name = userName_.empty() ? L" " : userName_;
    TextStyle ns = ts(13.5f, gfx::Weight::Medium);
    float nw = std::min(260.f, c.measure(name, ns).width);
    D2D1_RECT_F ur = D2D1::RectF(f.left + 18, cy - 21, f.left + 18 + 36 + 12 + nw + 16, cy + 21);
    hover_row(c, kUser, ur, 12.f);
    D2D1_RECT_F av = rect_xywh(ur.left + 8, cy - 17, 34, 34);
    if (avatarSrc_ && !avatar_) avatar_ = gfx::make_bitmap(avatarSrc_.Get());
    if (avatar_) c.bitmap(avatar_.Get(), av, 17.f);
    else {
        c.fill_circle(D2D1::Point2F(av.left + 17, cy), 17.f, white(0.16f));
        c.icon(icon::person, D2D1::Point2F(av.left + 17, cy), 18.f, white(0.9f), true);
    }
    c.text(name, D2D1::RectF(av.right + 12, f.top, av.right + 12 + nw, f.bottom), ns);

    // Buttons (right to left): power, explorer, settings.
    struct B { int id; const icon::Glyph* g; };
    B bs[] = {{kPowerBtn, &icon::power}, {kExplorerBtn, &icon::folder}, {kSettingsBtn, &icon::settings}};
    float x = f.right - 18;
    for (auto& b : bs) {
        D2D1_RECT_F r = D2D1::RectF(x - 40, cy - 20, x, cy + 20);
        hover_row(c, b.id, r, 12.f, 0.12f);
        c.icon(*b.g, D2D1::Point2F((r.left + r.right) / 2, cy), 19.f, white(0.92f));
        x -= 46;
    }
}

void Launcher::paint_menu(Canvas& c) {
    float t = clamp01(menuT_.value());
    if (t < 0.01f) return;
    float h = menuItems_.size() * kMenuRow + 12.f;
    D2D1_RECT_F cr = card();
    float x = std::clamp(menuAt_.x, cr.left + 8, cr.right - kMenuW - 8);
    float y = menuAbove_ ? menuAt_.y - h : menuAt_.y;
    y = std::clamp(y, cr.top + 8, cr.bottom - h - 8);
    D2D1_RECT_F m = rect_xywh(x, y, kMenuW, h);
    c.push_opacity(t);
    c.push_scale(0.94f + 0.06f * t, menuAbove_ ? (m.left + m.right) / 2 : m.left, menuAbove_ ? m.bottom : m.top);
    c.fill_rrect(inset(m, -1, -1), 13.f, black(0.25f));
    c.fill_rrect(m, 12.f, rgba(0x252528, 0.98f));
    c.stroke_rrect(inset(m, 0.5f, 0.5f), 11.5f, white(0.12f), 1.f);
    float ry = m.top + 6;
    for (size_t i = 0; i < menuItems_.size(); ++i) {
        auto& it = menuItems_[i];
        D2D1_RECT_F r = D2D1::RectF(m.left + 6, ry, m.right - 6, ry + kMenuRow);
        int id = kMenuBase + (int)i;
        hits_.add(id, r);
        if (hot_ == id) c.fill_rrect(r, 8.f, with_alpha(theme::blue(), 0.9f));
        bool danger = it.action == aUninstall || it.action == aShutdown;
        D2D1_COLOR_F col = hot_ == id ? white() : (danger ? theme::red() : white(0.95f));
        c.icon(*it.glyph, D2D1::Point2F(r.left + 18, (r.top + r.bottom) / 2), 15.f, col);
        c.text(it.label, D2D1::RectF(r.left + 36, r.top, r.right - 8, r.bottom), ts(13.f, gfx::Weight::Regular, col));
        ry += kMenuRow;
    }
    c.pop_transform();
    c.pop_opacity();
}

// ================================================================================== frame
bool Launcher::tick(float dt) {
    if (!shown()) return false;
    bool any = appear_.step(dt);
    any |= hl_.step(dt);
    any |= viewT_.step(dt);
    any |= menuT_.step(dt);
    if (std::fabs(scroll_.target() - scrollTarget_) > 0.01f) scroll_.set(scrollTarget_);
    any |= scroll_.step(dt);
    if (!open_ && appear_.value() < 0.02f && !appear_.moving()) {
        hide();
        return false;
    }
    return any;
}

int Launcher::ambient_interval_ms() const { return open_ && search_.focused ? 265 : -1; }

void Launcher::clamp_scroll() {
    float maxS = std::max(0.f, listH_ - listViewH_);
    scrollTarget_ = std::clamp(scrollTarget_, 0.f, maxS);
}

// ================================================================================== input
void Launcher::on_mouse_move(float x, float y) {
    int h = hits_.at(x, y);
    if (menuOpen_ && (h < kMenuBase || h >= kMenuBase + 50)) h = -1;
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void Launcher::on_mouse_leave() {
    hot_ = -1;
    pressed_ = -1;
    invalidate();
}

void Launcher::open_menu(const Target& t, std::vector<MenuItem> items, D2D1_POINT_2F at, bool above) {
    if (items.empty()) return;
    menuTarget_ = t;
    menuItems_ = std::move(items);
    menuAt_ = at;
    menuAbove_ = above;
    menuOpen_ = true;
    menuT_.snap(0.f);
    menuT_.set(1.f);
    hot_ = -1;
    invalidate();
}

void Launcher::on_mouse_down(float x, float y, int button) {
    int id = hits_.at(x, y);
    if (menuOpen_) {
        if (id >= kMenuBase && id < kMenuBase + (int)menuItems_.size()) {
            int act = menuItems_[id - kMenuBase].action;
            Target t = menuTarget_;
            menuOpen_ = false;
            menuT_.set(0.f);
            run_action(act, t);
        } else {
            menuOpen_ = false;
            menuT_.set(0.f);
        }
        invalidate();
        return;
    }
    if (!contains(card(), x, y)) { // the transparent shadow margin
        close();
        return;
    }
    if (button == 1) {
        // Context menu on any app tile / row / result.
        Target t;
        auto& cat = App::get().catalog;
        if (id >= kPinBase && id < kRecBase) {
            auto pins = cat.pinned();
            if (id - kPinBase < (int)pins.size()) t.app = pins[id - kPinBase];
        } else if (id >= kRecBase && id < kRecBase + (int)recs_.size()) {
            auto& r = recs_[id - kRecBase];
            if (r.isApp) t.app = r.app;
            else {
                t.kind = sys::ResultKind::File;
                t.result.kind = sys::ResultKind::File;
                t.result.target = r.path;
                t.result.title = r.title;
            }
        } else if (id >= kRowBase) {
            t.app = id - kRowBase;
        } else if (id >= kResultBase && id < kResultBase + (int)results_.size()) {
            auto& r = results_[id - kResultBase];
            t.kind = r.kind;
            t.app = r.app;
            t.result = r;
        } else {
            return;
        }
        if (t.kind == sys::ResultKind::App && t.app < 0) return;
        open_menu(t, actions_for(t), D2D1::Point2F(x, y), false);
        return;
    }
    if (id == kSearch) {
        search_.focused = true;
        search_.click_at(x - (searchRect_.left + 38));
        invalidate();
        return;
    }
    pressed_ = id;
    invalidate();
}

void Launcher::on_mouse_up(float x, float y, int button) {
    if (button != 0) return;
    int id = hits_.at(x, y);
    int p = pressed_;
    pressed_ = -1;
    if (p >= 0 && p == id) click(id, x, y);
    invalidate();
}

void Launcher::click(int id, float x, float y) {
    (void)x;
    (void)y;
    auto& cat = App::get().catalog;
    if (id == kAllAppsBtn) {
        allApps_ = true;
        scrollTarget_ = 0;
        scroll_.snap(0.f);
        build_rows();
    } else if (id == kBackBtn) {
        allApps_ = false;
    } else if (id == kUser) {
        shell_open(L"ms-settings:yourinfo");
        close();
    } else if (id == kSettingsBtn) {
        shell_open(L"ms-settings:");
        close();
    } else if (id == kExplorerBtn) {
        shell_open(L"explorer.exe");
        close();
    } else if (id == kPowerBtn) {
        D2D1_RECT_F r = hits_.rect(kPowerBtn);
        std::vector<MenuItem> items = {{aLock, T(S::LockPc), &icon::lock_closed},
                                       {aSignOut, T(S::SignOutPc), &icon::sign_out},
                                       {aSleep, T(S::Sleep), &icon::weather_moon},
                                       {aRestart, T(S::RestartPc), &icon::arrow_clockwise},
                                       {aShutdown, T(S::ShutDownPc), &icon::power}};
        open_menu(Target{}, std::move(items), D2D1::Point2F(r.right - kMenuW + 4, r.top - 6), true);
    } else if (id >= kPinBase && id < kRecBase) {
        auto pins = cat.pinned();
        int i = id - kPinBase;
        if (i < (int)pins.size()) {
            cat.launch(pins[i]);
            close();
        }
    } else if (id >= kRecBase && id < kResultBase) {
        int i = id - kRecBase;
        if (i < (int)recs_.size()) {
            if (recs_[i].isApp) cat.launch(recs_[i].app);
            else cat.open_file(recs_[i].path);
            close();
        }
    } else if (id >= kResultBase && id < kDetailBase) {
        int i = id - kResultBase;
        if (i == sel_) open_result(i, false);
        else {
            sel_ = i; // first click selects (shows details), second opens
            invalidate();
        }
    } else if (id >= kDetailBase && id < kMenuBase) {
        if (sel_ >= 0 && sel_ < (int)results_.size()) {
            Target t;
            t.kind = results_[sel_].kind;
            t.app = results_[sel_].app;
            t.result = results_[sel_];
            run_action(id - kDetailBase, t);
        }
    } else if (id >= kRowBase) {
        cat.launch(id - kRowBase);
        close();
    }
}

void Launcher::open_result(int index, bool admin) {
    if (index < 0 || index >= (int)results_.size()) return;
    auto& r = results_[index];
    auto& cat = App::get().catalog;
    if (r.kind == sys::ResultKind::App) cat.launch(r.app, admin);
    else cat.open(r);
    close();
}

void Launcher::run_action(int action, const Target& t) {
    auto& cat = App::get().catalog;
    using K = sys::ResultKind;
    switch (action) {
    case aOpen:
        if (t.kind == K::App) cat.launch(t.app);
        else cat.open(t.result);
        close();
        break;
    case aAdmin:
        if (t.kind == K::App) cat.launch(t.app, true);
        close();
        break;
    case aLocation:
        if (t.kind == K::App) cat.open_app_location(t.app);
        else cat.reveal_file(t.result.target);
        close();
        break;
    case aPin:
    case aUnpin:
        if (t.app >= 0 && t.app < (int)cat.apps().size()) cat.set_pinned(cat.apps()[t.app].id, action == aPin);
        invalidate();
        break;
    case aUninstall:
        cat.uninstall(t.app);
        close();
        break;
    case aLock: close(); sys::Power::lock(); break;
    case aSignOut: close(); sys::Power::sign_out(); break;
    case aSleep: close(); sys::Power::sleep(); break;
    case aRestart: close(); sys::Power::restart(); break;
    case aShutdown: close(); sys::Power::power_off(); break;
    default: break;
    }
}

void Launcher::on_wheel(float, float, float delta) {
    if (mode() != Mode::AllApps || menuOpen_) return;
    scrollTarget_ -= delta * kRowH * 3.f;
    clamp_scroll();
    scroll_.set(scrollTarget_);
    invalidate();
}

void Launcher::on_key(UINT vk, bool down) {
    if (!down || !open_) return;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (vk == VK_ESCAPE) {
        if (menuOpen_) {
            menuOpen_ = false;
            menuT_.set(0.f);
        } else if (!search_.text.empty()) {
            search_.set(L"");
            update_search();
        } else if (allApps_) {
            allApps_ = false;
        } else {
            close();
        }
        invalidate();
        return;
    }
    if (vk == VK_RETURN) {
        if (mode() == Mode::Search) open_result(sel_, ctrl && shift);
        return;
    }
    if (mode() == Mode::Search && (vk == VK_DOWN || vk == VK_UP)) {
        int n = (int)results_.size();
        if (n) sel_ = (sel_ + (vk == VK_DOWN ? 1 : n - 1)) % n;
        invalidate();
        return;
    }
    if (mode() == Mode::AllApps && (vk == VK_DOWN || vk == VK_UP || vk == VK_NEXT || vk == VK_PRIOR)) {
        float step = (vk == VK_NEXT || vk == VK_PRIOR) ? listViewH_ * 0.9f : kRowH;
        scrollTarget_ += (vk == VK_DOWN || vk == VK_NEXT) ? step : -step;
        clamp_scroll();
        invalidate();
        return;
    }
    if (search_.on_key(vk)) {
        update_search();
        invalidate();
    }
}

void Launcher::on_char(wchar_t ch) {
    if (!open_ || ch < 32 || ch == 127) return;
    search_.focused = true;
    if (search_.on_char(ch)) {
        update_search();
        invalidate();
    }
}

void Launcher::on_activate(bool active) {
    if (debugPin_) return;
    if (!active && open_ && !menuOpen_) close();
    else if (!active && open_) {
        menuOpen_ = false;
        close();
    }
}

HCURSOR Launcher::cursor_at(float x, float y) {
    int id = hits_.at(x, y);
    if (id == kSearch) return LoadCursorW(nullptr, IDC_IBEAM);
    return LoadCursorW(nullptr, IDC_ARROW);
}

} // namespace ada::ui
