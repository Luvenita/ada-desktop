#include "pch.h"
#include "features/dock/components/dock.h"
#include <shldisp.h>
#include "app/app.h"
#include "config/i18n.h"
#include "lib/runtime/log.h"
#include "config/settings.h"
#include "lib/windows/shell.h"

#pragma comment(lib, "dwmapi.lib")

namespace ada::ui {
namespace {

constexpr float kIcon = 50.f;        // resting icon size
constexpr float kGap = 7.f;          // space between icons
constexpr float kPadX = 9.f;         // bar inner padding
constexpr float kBarH = 66.f;        // bar height
constexpr float kBottom = 6.f;       // gap to the screen edge
constexpr float kShadowPad = 16.f;   // room above the bar for its shadow
constexpr float kHeadroom = 78.f;    // magnified icons + name label
constexpr float kMag = 1.55f;        // max magnification
constexpr float kRange = 2.7f;       // magnification falloff (in slots)
constexpr float kSepW = 1.f;
constexpr float kPitch = kIcon + kGap;
constexpr float kDragStart = 6.f;    // pointer travel that turns a press into a drag
constexpr float kCarryScale = 0.16f; // a carried icon grows by this much ...
constexpr float kCarryRise = 8.f;    // ... and floats this far above its slot
constexpr int kEscHotkey = 1;

float slot_w(const Dock::Item& it) {
    if (it.kind == Dock::Item::Separator) return kSepW + 6.f;
    if (it.kind == Dock::Item::Desktop) return 12.f;
    return kIcon;
}
bool magnifies(const Dock::Item& it) { return it.kind != Dock::Item::Separator && it.kind != Dock::Item::Desktop; }

gfx::GlassShape dock_glass() {
    gfx::GlassShape g;
    g.tint = D2D1::ColorF(0.10f, 0.11f, 0.15f, 0.22f);
    g.refraction = 12.f;
    g.rim = 0.75f;
    g.shadow = 0.5f;
    g.saturation = 1.55f;
    g.brightness = 1.0f;
    // The dock lives over the desktop (Smart hides it over windows, Always reserves its strip), so a
    // pre-blurred wallpaper is what is behind it anyway: no screen capture, visible in screenshots.
    g.wallpaperOnly = true;
    return g;
}

RECT frame_bounds(HWND h) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
    return r;
}

std::wstring badge_text(int n) { return n > 99 ? L"99+" : std::to_wstring(n); }

} // namespace

// ============================================================================================ Dock
Dock::Dock() = default;
Dock::~Dock() {
    if (appbar_) sys::shell::appbar_unregister(hwnd_);
}

bool Dock::init() {
    SurfaceOptions o;
    o.title = L"Ada Dock";
    o.layer = 0;
    o.usesGlass = false;          // static wallpaper glass, see dock_glass()
    o.excludeFromCapture = false; // shows up in screenshots like the taskbar did
    if (!create(o)) return false;
    appbarMsg_ = RegisterWindowMessageW(L"Ada.DockAppBar");
    preview_ = std::make_unique<DockPreview>(this);
    preview_->init();
    rebuild_items();
    layout();
    return true;
}

void Dock::settings_changed() {
    layout();
    nextPoll_ = nextScan_ = 0;
    invalidate();
}

void Dock::set_suppressed(bool s) {
    suppressed_ = s;
    if (s) {
        end_drag(false);
        preview_->close();
        hide();
    }
    nextPoll_ = nextScan_ = 0;
}

void Dock::apps_changed() {
    // Windows opened, closed or moved to the front: re-check the overlap soon (some apps animate their title).
    nextScan_ = nextPoll_ = std::min(nextPoll_, lastScan_ + 60);
    if (preview_->is_open()) preview_->refresh();
    // Most changes are window titles (a browser tab, a player): the dock does not show those.
    std::wstring key = T(S::StartMenu);
    for (auto& e : App::get().apps.apps()) {
        key += L"\x1e" + e.id + L"\x1f" + e.name + L"\x1f" + std::to_wstring(e.badge) + L"\x1f" + std::to_wstring(e.iconVersion);
        key += e.windows.empty() ? L'0' : L'1';
        key += e.pinned ? L'p' : L'-';
        key += e.attention ? L'!' : L'-';
    }
    if (key == itemsKey_) return;
    itemsKey_ = std::move(key);
    rebuild_items();
    invalidate();
}

void Dock::preview_closed() { invalidate(); }

void Dock::rebuild_items() {
    auto& apps = App::get().apps;
    if (dragging_ && !apps.find(dragId_)) end_drag(false); // the app was closed while it was carried
    const size_t before = items_.size();
    const float oldMid = winW_ / 2;
    std::wstring hotId = hot_ >= 0 && hot_ < (int)items_.size() ? items_[hot_].id : L"";
    std::wstring pressedId = pressed_ >= 0 && pressed_ < (int)items_.size() ? items_[pressed_].id : L"";
    std::vector<const sys::AppEntry*> order;
    for (auto& e : apps.apps()) order.push_back(&e);
    if (dragging_) {
        auto at = std::find_if(order.begin(), order.end(), [&](const sys::AppEntry* e) { return e->id == dragId_; });
        if (at != order.end()) {
            const sys::AppEntry* carried = *at;
            order.erase(at);
            dragSlot_ = std::clamp(dragSlot_, 0, (int)order.size());
            order.insert(order.begin() + dragSlot_, carried);
        }
    }
    std::vector<Item> next;
    auto take = [&](Item::Kind k, const std::wstring& id) -> Item& {
        for (auto& old : items_)
            if (old.kind == k && old.id == id) {
                next.push_back(std::move(old));
                old.id = L"\x1\x1moved";
                return next.back();
            }
        Item it;
        it.kind = k;
        it.id = id;
        it.appear.snap(items_.empty() ? 1.f : 0.f);
        it.appear.set(1.f);
        next.push_back(std::move(it));
        return next.back();
    };
    take(Item::Start, L"#start").name = T(S::StartMenu);
    for (auto* entry : order) {
        auto& e = *entry;
        Item& it = take(Item::App, e.id);
        bool wasAttention = it.attention;
        it.name = e.name;
        it.running = !e.windows.empty();
        it.pinned = e.pinned;
        it.badge = e.badge;
        it.attention = e.attention;
        if (e.attention && !wasAttention) it.bounce.kick(9.f); // asks for attention: hop once
        if (e.iconVersion != it.iconVersion || !it.icon) {
            if (auto src = apps.icon(e.id)) {
                it.icon = gfx::make_bitmap(src.Get());
                it.iconVersion = e.iconVersion;
            }
        }
    }
    take(Item::Separator, L"#sep");
    take(Item::Trash, L"#trash").name = T(S::RecycleBin);
    take(Item::Desktop, L"#desktop").name = T(S::ShowDesktop);
    items_ = std::move(next);
    hot_ = hotId.empty() ? -1 : index_of(hotId);
    pressed_ = pressedId.empty() ? -1 : index_of(pressedId);
    std::vector<float> was;
    for (auto& it : items_) was.push_back(it.centre() - oldMid);
    // Window width depends on the item count.
    layout();
    if (items_.size() != before) return;
    // Same icons in another order: let them slide from where they were.
    compute_layout(mouseX_, mouseX_ >= 0);
    for (size_t i = 0; i < items_.size(); ++i) {
        auto& it = items_[i];
        if (!it.placed || (dragging_ && it.id == dragId_)) continue;
        float v = it.shift.velocity();
        it.shift.snap(it.shift.value() + was[i] - (it.centre() - winW_ / 2));
        it.shift.set(0.f);
        it.shift.kick(v);
    }
}

int Dock::index_of(const std::wstring& id) const {
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].id == id) return (int)i;
    return -1;
}

D2D1_RECT_F Dock::base_rect_px() const {
    RECT m = App::get().monitor();
    float s = scale_;
    float w = 0;
    for (auto& it : items_) w += slot_w(it) + kGap;
    w += 2 * kPadX - kGap;
    float cx = (m.left + m.right) / 2.f;
    float bottom = m.bottom - kBottom * s;
    return D2D1::RectF(cx - w * s / 2, bottom - kBarH * s, cx + w * s / 2, bottom);
}

void Dock::layout() {
    auto& app = App::get();
    RECT m = app.monitor();
    float s = app.scale();
    float base = 0;
    for (auto& it : items_) base += slot_w(it) + kGap;
    base += 2 * kPadX - kGap;
    float extra = settings().dockMagnify ? kIcon * (kMag - 1.f) * 2.4f : 0.f;
    winW_ = std::min((m.right - m.left) / s, base + extra + 40.f);
    float h = kBarH + kBottom + kShadowPad + (expanded_ ? kHeadroom : 0.f);
    int wpx = (int)std::ceil(winW_ * s), hpx = (int)std::ceil(h * s);
    int x = (m.left + m.right) / 2 - wpx / 2;
    set_rect(RECT{x, m.bottom - hpx, x + wpx, m.bottom});

    // "Always" reserves the space like the taskbar did; other modes float over windows.
    bool wantReserve = settings().dock == DockMode::Always && !suppressed_;
    if (wantReserve && !appbar_) appbar_ = sys::shell::appbar_register(hwnd_, appbarMsg_);
    if (appbar_) {
        int px = (int)((kBarH + kBottom) * s);
        if (wantReserve) {
            // Only touch the work area when it really changes: every ABM_SETPOS makes Windows re-lay
            // out all maximised windows (visible stutter).
            if (px != reservedPx_ || !EqualRect(&m, &reservedMon_)) {
                sys::shell::appbar_set_bottom(hwnd_, m, px);
                reservedPx_ = px;
                reservedMon_ = m;
            }
        } else {
            sys::shell::appbar_unregister(hwnd_);
            appbar_ = false;
            reservedPx_ = 0;
        }
    }
    reserved_ = wantReserve;
    invalidate();
}

void Dock::resize_window(bool expanded) {
    if (expanded == expanded_) return;
    expanded_ = expanded;
    layout();
}

void Dock::compute_layout(float mouseX, bool hovering) {
    float H = height();
    (void)H;
    float mag = settings().dockMagnify ? hover_.value() : 0.f;
    float total = 0;
    // First pass: widths with magnification relative to the resting slot centres.
    float restX = 0;
    float restTotal = 0;
    for (auto& it : items_) restTotal += slot_w(it) + kGap;
    restTotal -= kGap;
    float restLeft = winW_ / 2 - restTotal / 2;
    restX = restLeft;
    for (auto& it : items_) {
        float w = slot_w(it);
        float centre = restX + w / 2;
        float sc = 1.f;
        if (magnifies(it) && hovering && mouseX >= 0 && mag > 0.001f) {
            float d = std::fabs(mouseX - centre) / (kIcon + kGap);
            float f = d < kRange ? std::cos(d / kRange * 1.5707963f) : 0.f;
            sc = 1.f + (kMag - 1.f) * f * f * mag;
        }
        float a = it.appear.value();
        it.scale = sc;
        it.w = (magnifies(it) ? w * sc : w) * a;
        total += it.w + kGap * a;
        restX += w + kGap;
    }
    total -= kGap;
    float x = winW_ / 2 - total / 2;
    for (auto& it : items_) {
        it.x = x;
        x += it.w + kGap * it.appear.value();
    }
    barW_ = total + 2 * kPadX;
    for (auto& it : items_) {
        it.placed = true;
        if (dragging_ && it.id == dragId_) it.shift.snap(carried_centre(it) - (it.x + it.w / 2));
    }
}

float Dock::rest_centre(int appIndex) const {
    float total = -kGap, before = 0;
    bool counting = true;
    for (auto& it : items_) {
        if (it.kind == Item::App) counting = false;
        total += slot_w(it) + kGap;
        if (counting) before += slot_w(it) + kGap;
    }
    return winW_ / 2 - total / 2 + before + appIndex * kPitch + kIcon / 2;
}

float Dock::carried_centre(const Item& it) const {
    int apps = (int)std::count_if(items_.begin(), items_.end(), [](const Item& i) { return i.kind == Item::App; });
    float size = kIcon * it.scale * (1.f + kCarryScale * it.lift.value());
    // Stays among the apps: Start, the bin and the desktop button have fixed places.
    return std::clamp(dragX_ - grab_ * size, rest_centre(0) - kPitch * 0.4f, rest_centre(apps - 1) + kPitch * 0.4f);
}

void Dock::begin_drag(float x, float y) {
    if (pressed_ < 0 || pressed_ >= (int)items_.size() || items_[pressed_].kind != Item::App) return;
    preview_->close();
    auto& it = items_[pressed_];
    int slot = 0;
    for (int i = 0; i < pressed_; ++i) slot += items_[i].kind == Item::App;
    dragId_ = it.id;
    dragSlot_ = slot;
    dragX_ = x;
    grab_ = std::clamp((pressX_ - it.centre()) / std::max(1.f, it.w), -0.5f, 0.5f);
    grabSkew_ = std::clamp(rest_centre(slot) - it.centre(), -kPitch * 0.9f, kPitch * 0.9f);
    dragging_ = true;
    pressed_ = -1;
    hot_ = -1;
    hover_.set(0.f); // the row calms down: slots stay where they are while aiming
    it.lift.set(1.f);
    gapX_.snap(it.x + it.w / 2 - winW_ / 2);
    // The dock never has the keyboard focus. A hotkey also keeps Esc away from the app that has it.
    RegisterHotKey(hwnd_, kEscHotkey, MOD_NOREPEAT, VK_ESCAPE);
    drag_to(x, y);
}

void Dock::drag_to(float x, float y) {
    int i = index_of(dragId_);
    if (i < 0) return;
    dragX_ = x;
    auto& it = items_[i];
    float up = std::max(0.f, height() - y - pressUp_);
    it.rise.snap(24.f * up / (up + 40.f)); // follows less and less: it belongs to the dock

    int apps = (int)std::count_if(items_.begin(), items_.end(), [](const Item& a) { return a.kind == Item::App; });
    float skew = grabSkew_ * std::max(0.f, 1.f - std::fabs(x - pressX_) / kPitch);
    float place = (carried_centre(it) + skew - rest_centre(0)) / kPitch;
    // Changes places a little past the middle, so that a resting hand does not make icons flicker.
    if (std::fabs(place - dragSlot_) > 0.56f) {
        int slot = std::clamp((int)std::lround(place), 0, apps - 1);
        if (slot != dragSlot_) {
            dragSlot_ = slot;
            rebuild_items();
        }
    }
    invalidate();
}

void Dock::end_drag(bool commit) {
    if (!dragging_) return;
    dragging_ = false;
    UnregisterHotKey(hwnd_, kEscHotkey);
    if (GetCapture() == hwnd_) ReleaseCapture();
    if (int i = index_of(dragId_); i >= 0) {
        items_[i].lift.set(0.f);
        items_[i].rise.set(0.f);
    }
    if (!mouse_inside()) mouseX_ = -1;
    if (commit) App::get().apps.move(dragId_, dragSlot_);
    else rebuild_items(); // back to the order the apps service still has
    nextPoll_ = 0;
    invalidate();
}

int Dock::item_at(float x, float y) const {
    float barTop = height() - kBottom - kBarH;
    if (y < barTop - kHeadroom * 0.6f || y > height()) return -1;
    for (size_t i = 0; i < items_.size(); ++i) {
        auto& it = items_[i];
        if (it.kind == Item::Separator) continue;
        if (x >= it.x - kGap / 2 && x < it.x + it.w + kGap / 2) {
            float iconTop = height() - kBottom - 8.f - kIcon * it.scale;
            if (y >= iconTop - 4.f) return (int)i;
        }
    }
    return -1;
}

ComPtr<ID2D1Bitmap1> Dock::trash_icon() {
    if (!trashTried_) {
        trashTried_ = true;
        if (auto src = gfx::file_thumbnail(L"shell:RecycleBinFolder", 128)) trash_ = gfx::make_bitmap(src.Get());
    }
    return trash_;
}

void Dock::paint(Canvas& c) {
    bool hovering = mouseX_ >= 0;
    compute_layout(mouseX_, hovering);
    float W = width(), H = height();
    float slide = 1.f - show_.value();
    c.push_translate(0, slide * (kBarH + kBottom + 14.f));

    float barBottom = H - kBottom;
    D2D1_RECT_F bar = D2D1::RectF(W / 2 - barW_ / 2, barBottom - kBarH, W / 2 + barW_ / 2, barBottom);
    c.glass(bar, 20.f, dock_glass());
    c.stroke_rrect(inset(bar, 0.5f, 0.5f), 19.5f, white(0.10f), 1.f);

    auto draw_item = [&](size_t i) {
        auto& it = items_[i];
        float a = it.appear.value();
        if (a < 0.02f) return;
        if (it.kind == Item::Separator) {
            float sx = it.centre();
            c.line(D2D1::Point2F(sx, bar.top + 12), D2D1::Point2F(sx, bar.bottom - 12), white(0.28f), 1.f);
            return;
        }
        if (it.kind == Item::Desktop) {
            // Windows-style "show desktop" sliver at the far end of the dock.
            float sx = it.centre();
            bool hot = hot_ == (int)i;
            D2D1_RECT_F pill = D2D1::RectF(sx - 1.6f, bar.top + 16, sx + 1.6f, bar.bottom - 16);
            if (hot) c.fill_rrect(D2D1::RectF(sx - 6.f, bar.top + 9, sx + 6.f, bar.bottom - 9), 6.f, white(0.14f));
            c.fill_rrect(pill, 1.6f, white(hot ? 0.85f : 0.38f));
            return;
        }
        float cx = it.centre();
        float lift = std::max(0.f, it.lift.value());
        float size = kIcon * it.scale * a * (1.f + kCarryScale * lift);
        float hop = std::max(0.f, it.bounce.value()) * 22.f;
        float bottom = barBottom - 8.f - hop - kCarryRise * lift - it.rise.value();
        D2D1_RECT_F r = D2D1::RectF(cx - size / 2, bottom - size, cx + size / 2, bottom);
        if (lift > 0.01f) {
            // Soft shadow on the bar below a floating icon (icons have all kinds of outlines).
            for (int k = 0; k < 6; ++k) {
                float hw = size * (0.24f + 0.045f * k), hh = 1.5f + 1.1f * k;
                float sy = barBottom - 8.f;
                c.fill_rrect(D2D1::RectF(cx - hw, sy - hh, cx + hw, sy + hh), hh, black(0.085f * std::min(1.f, lift)));
            }
        }
        bool pressed = pressed_ == (int)i;
        if (pressed) r = inset(r, size * 0.04f, size * 0.04f);

        if (it.kind == Item::Start) {
            c.fill_rrect_gradient(r, size * 0.24f, rgba(0x5E5CE6), rgba(0x0A84FF));
            c.icon(icon::apps, D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2), size * 0.48f, white(), true);
        } else if (it.kind == Item::Trash) {
            if (auto t = trash_icon()) c.bitmap(t.Get(), r);
            else {
                c.fill_rrect(r, size * 0.24f, white(0.18f));
                c.icon(icon::dismiss, D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2), size * 0.5f, white());
            }
        } else if (it.icon) {
            c.bitmap(it.icon.Get(), r);
        } else {
            c.fill_rrect(r, size * 0.24f, white(0.16f));
            std::wstring letter = it.name.empty() ? L"?" : it.name.substr(0, 1);
            c.text(letter, r, ts(size * 0.42f, gfx::Weight::SemiBold, white(), HAlign::Center));
        }
        if (pressed) c.fill_rrect(r, size * 0.24f, black(0.25f));

        // running indicator
        if (it.running) c.fill_circle(D2D1::Point2F(cx, barBottom - 3.5f), 2.1f, white(0.85f * (1.f - std::min(1.f, lift))));

        // notification badge (macOS red bubble)
        if (it.badge > 0) {
            std::wstring t = badge_text(it.badge);
            TextStyle bs = ts(std::max(10.f, 11.f * std::min(it.scale, 1.25f)), gfx::Weight::Bold, white(), HAlign::Center);
            bs.tabular = true;
            float bh = 19.f * std::min(it.scale, 1.25f);
            float bw = std::max(bh, c.measure(t, bs).width + 10.f);
            D2D1_RECT_F b = D2D1::RectF(r.right - bw * 0.72f, r.top - bh * 0.28f, r.right - bw * 0.72f + bw, r.top - bh * 0.28f + bh);
            c.fill_rrect(inset(b, -1.2f, -1.2f), bh / 2 + 1.2f, black(0.25f));
            c.fill_rrect(b, bh / 2, rgba(0xFF3B30));
            c.text(t, b, bs);
        } else if (it.attention) {
            D2D1_POINT_2F p = D2D1::Point2F(r.right - 5.f, r.top + 5.f);
            c.fill_circle(p, 7.f, black(0.2f));
            c.fill_circle(p, 6.f, rgba(0xFF3B30));
        }
    };
    // Carried (or just dropped) icon: its free slot below everything, the icon itself above the others.
    int front = -1;
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].lift.value() > 0.01f && (front < 0 || items_[i].id == dragId_)) front = (int)i;
    if (front >= 0) {
        auto& it = items_[front];
        float lift = std::min(1.f, it.lift.value());
        float gx = W / 2 + gapX_.value(), half = kIcon / 2 - 1.f, gb = barBottom - 9.f;
        D2D1_RECT_F gap = D2D1::RectF(gx - half, gb - 2 * half, gx + half, gb);
        c.fill_rrect(gap, 13.f, white(0.08f * lift));
        c.stroke_rrect(inset(gap, 0.5f, 0.5f), 12.5f, white(0.24f * lift), 1.f);
    }
    for (size_t i = 0; i < items_.size(); ++i)
        if ((int)i != front) draw_item(i);
    if (front >= 0) draw_item((size_t)front);

    // Name label above the hovered icon (hidden while a preview panel is showing).
    if (hot_ >= 0 && hot_ < (int)items_.size() && !preview_->is_open() && hover_.value() > 0.5f) {
        auto& it = items_[hot_];
        if (!it.name.empty()) {
            TextStyle ls = ts(13.f, gfx::Weight::Medium, white(), HAlign::Center);
            float lw = c.measure(it.name, ls).width + 22.f;
            float top = barBottom - 8.f - kIcon * it.scale - 38.f;
            float cx = std::clamp(it.centre(), lw / 2 + 2, W - lw / 2 - 2);
            D2D1_RECT_F lr = D2D1::RectF(cx - lw / 2, top, cx + lw / 2, top + 26.f);
            c.fill_rrect(lr, 8.f, rgba(0x1E1E22, 0.92f));
            c.stroke_rrect(inset(lr, 0.5f, 0.5f), 7.5f, white(0.12f), 1.f);
            c.text(it.name, lr, ls);
        }
    }
    c.pop_transform();
}

bool Dock::any_window_overlaps(const RECT& r) const {
    for (auto& e : App::get().apps.apps())
        for (auto& w : e.windows) {
            if (w.minimized || !IsWindowVisible(w.hwnd)) continue;
            RECT fr = frame_bounds(w.hwnd), out;
            if (IntersectRect(&out, &fr, &r)) return true;
        }
    return false;
}

bool Dock::pointer_over_dock() const {
    if (!shown()) return false;
    POINT p;
    GetCursorPos(&p);
    D2D1_RECT_F b = base_rect_px();
    float s = scale_;
    return p.x >= b.left - 20 * s && p.x < b.right + 20 * s && p.y >= b.top - (expanded_ ? kHeadroom * 0.5f : 0.f) * s &&
           p.y <= App::get().monitor().bottom;
}

void Dock::update_visibility(ULONGLONG now) {
    if (now < nextPoll_) return;
    auto mode = settings().dock;
    bool hiddenNow = show_.target() < 0.5f;
    nextPoll_ = now + (hiddenNow ? 60 : 160);
    if (mode == DockMode::Off || suppressed_ || items_.empty()) {
        if (shown()) {
            preview_->close();
            hide();
        }
        show_.snap(0.f);
        return;
    }
    RECT m = App::get().monitor();
    D2D1_RECT_F b = base_rect_px();
    RECT br{(LONG)b.left, (LONG)b.top - 4, (LONG)b.right, (LONG)m.bottom};

    bool want = true;
    if (mode == DockMode::Smart) {
        // Asking DWM for every window's bounds is the costly part: the pointer check below runs more often.
        if (now >= nextScan_) {
            covered_ = any_window_overlaps(br);
            nextScan_ = now + 180;
            lastScan_ = now;
        }
        want = !covered_;
    } else if (mode == DockMode::AutoHide) want = false;

    // Reveal: pointer resting on the bottom edge under the dock.
    POINT p;
    GetCursorPos(&p);
    bool atEdge = p.y >= m.bottom - 2 && p.x >= b.left - 40 && p.x <= b.right + 40;
    bool over = pointer_over_dock() || (preview_->is_open() && preview_->mouse_inside());
    if (!want) {
        if (!revealed_) {
            if (atEdge) {
                if (!edgeSince_) edgeSince_ = now;
                if (now - edgeSince_ >= 110) revealed_ = true;
            } else {
                edgeSince_ = 0;
            }
        } else if (over || pressed_ >= 0 || dragging_) {
            leaveSince_ = 0;
        } else {
            if (!leaveSince_) leaveSince_ = now;
            if (now - leaveSince_ >= 450) {
                revealed_ = false;
                edgeSince_ = 0;
                leaveSince_ = 0;
            }
        }
    } else {
        revealed_ = false;
        edgeSince_ = leaveSince_ = 0;
    }
    bool visible = want || revealed_ || debugPin_ || dragging_;
    if (visible && !shown()) show(false);
    if (show_.target() != (visible ? 1.f : 0.f)) {
        show_.set(visible ? 1.f : 0.f);
        if (!visible) preview_->close();
        invalidate();
    }
}

int Dock::poll_interval_ms() const {
    if (settings().dock == DockMode::Off || suppressed_ || items_.empty()) return -1; // events wake us
    ULONGLONG now = GetTickCount64();
    ULONGLONG due = nextPoll_;
    if (hot_ >= 0 && hotSince_ + 421 > now) due = std::min(due, hotSince_ + 421); // hover preview
    return due > now ? (int)(due - now) : 1;
}

bool Dock::tick(float dt) {
    ULONGLONG now = GetTickCount64();
    update_visibility(now);
    bool moving = hover_.step(dt);
    moving |= show_.step(dt);
    for (auto& it : items_) {
        moving |= it.appear.step(dt);
        moving |= it.bounce.step(dt);
        moving |= it.shift.step(dt);
        moving |= it.lift.step(dt);
        moving |= it.rise.step(dt);
    }
    if (dragging_) gapX_.set(rest_centre(dragSlot_) - winW_ / 2);
    moving |= gapX_.step(dt);
    // Hover preview: rest on a running app.
    if (settings().dockPreviews && hot_ >= 0 && hot_ < (int)items_.size() && pressed_ < 0) {
        auto& it = items_[hot_];
        bool isApp = it.kind == Item::App && it.running;
        if (isApp) {
            bool already = preview_->is_open() && preview_->app_id() == it.id;
            bool switching = preview_->is_open() && !preview_->menu_mode() && !already;
            if (!already && (switching || now - hotSince_ >= 420)) open_preview(hot_, false);
        } else if (preview_->is_open() && !preview_->menu_mode()) {
            preview_->close();
        }
    }
    // Shrink the window once the pointer has left and magnification settled.
    if (expanded_ && !mouse_inside() && !dragging_ && !moving && hover_.value() < 0.01f && !preview_->is_open()) resize_window(false);
    if (!moving && show_.value() < 0.01f && shown() && show_.target() < 0.5f) hide();
    if (moving) invalidate();
    return moving;
}

void Dock::on_mouse_move(float x, float y) {
    if (!expanded_) resize_window(true);
    // Window grew upwards: y is relative to the new top, the next move event will be exact.
    mouseX_ = x;
    if (!dragging_ && pressed_ >= 0 && GetCapture() == hwnd_ &&
        std::hypot(x - pressX_, height() - y - pressUp_) >= kDragStart)
        begin_drag(x, y);
    if (dragging_) {
        drag_to(x, y);
        return;
    }
    // Magnify only while the pointer is near the bar, not in the empty headroom above it.
    float barTop = height() - kBottom - kBarH;
    bool nearBar = y >= barTop - kIcon * (kMag - 1.f) - 8.f;
    hover_.set(nearBar ? 1.f : 0.f);
    int h = nearBar ? item_at(x, y) : -1;
    if (h != hot_) {
        hot_ = h;
        hotSince_ = GetTickCount64();
    }
    invalidate();
}

void Dock::on_mouse_leave() {
    if (dragging_) return; // the pointer may wander off, the icon stays in hand
    mouseX_ = -1;
    hot_ = -1;
    if (GetCapture() != hwnd_) pressed_ = -1;
    hover_.set(0.f);
    invalidate();
}

void Dock::on_mouse_down(float x, float y, int button) {
    if (dragging_) { // a right click calls the move off
        end_drag(false);
        return;
    }
    pressed_ = item_at(x, y);
    pressX_ = x;
    pressUp_ = height() - y;
    if (pressed_ >= 0 && button == 1) {
        auto& it = items_[pressed_];
        if (it.kind == Item::App) open_preview(pressed_, true);
        pressed_ = -1;
    }
    invalidate();
}

void Dock::on_mouse_up(float x, float y, int button) {
    releasing_ = false;
    if (dragging_) {
        if (button == 0) end_drag(true);
        return;
    }
    int id = item_at(x, y);
    int p = pressed_;
    pressed_ = -1;
    if (p >= 0 && p == id && button != 1) click_item(items_[p], button);
    invalidate();
}

HCURSOR Dock::cursor_at(float, float) { return LoadCursorW(nullptr, IDC_ARROW); }

LRESULT Dock::on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    if (App::get().apps.handle_message(msg, wp, lp)) {
        handled = true;
        return 0;
    }
    if (msg == WM_LBUTTONUP) releasing_ = true; // Surface gives the capture back, then calls on_mouse_up()
    if (msg == WM_CAPTURECHANGED && !releasing_) {
        end_drag(false);
        pressed_ = -1;
        invalidate();
    }
    if (msg == WM_HOTKEY && wp == kEscHotkey) {
        handled = true;
        end_drag(false);
        return 0;
    }
    if (msg == appbarMsg_ && appbarMsg_) {
        handled = true;
        if (wp == ABN_POSCHANGED && reserved_)
            sys::shell::appbar_set_bottom(hwnd_, App::get().monitor(), (int)((kBarH + kBottom) * scale_));
        return 0;
    }
    return 0;
}

void Dock::launch_start_menu() {
    // Ctrl+Esc opens Start even while the taskbar is hidden.
    INPUT in[4]{};
    for (auto& i : in) i.type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_CONTROL;
    in[1].ki.wVk = VK_ESCAPE;
    in[2].ki.wVk = VK_ESCAPE;
    in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].ki.wVk = VK_CONTROL;
    in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, in, sizeof(INPUT));
}

void Dock::toggle_desktop() {
    // Same as the taskbar corner button / Win+D: minimises everything, a second click restores.
    ComPtr<IShellDispatch4> sh;
    if (SUCCEEDED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&sh))) && sh) {
        sh->ToggleDesktop();
        return;
    }
    INPUT in[4]{};
    for (auto& i : in) i.type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_LWIN;
    in[1].ki.wVk = 'D';
    in[2].ki.wVk = 'D';
    in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].ki.wVk = VK_LWIN;
    in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, in, sizeof(INPUT));
}

void Dock::open_trash() { ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL); }

void Dock::click_item(Item& it, int button) {
    auto& apps = App::get().apps;
    preview_->close();
    if (it.kind == Item::Start) {
        if (settings().replaceStart && App::get().launcher()) App::get().toggle_launcher();
        else launch_start_menu();
        return;
    }
    if (it.kind == Item::Trash) {
        open_trash();
        return;
    }
    if (it.kind == Item::Desktop) {
        toggle_desktop();
        return;
    }
    const sys::AppEntry* e = apps.find(it.id);
    if (!e) return;
    if (button == 2 || e->windows.empty()) { // middle click / not running: start it
        apps.launch(*e);
        it.bounce.kick(11.f);
        return;
    }
    HWND fg = apps.foreground_app_window();
    bool appInFront = false;
    for (auto& w : e->windows)
        if (w.hwnd == fg && !w.minimized) appInFront = true;
    if (e->windows.size() == 1) {
        if (appInFront) apps.minimize(e->windows[0].hwnd);
        else apps.activate(e->windows[0].hwnd);
        return;
    }
    if (appInFront) {
        // Several windows and the app is already in front: let the user pick one.
        for (size_t i = 0; i < items_.size(); ++i)
            if (&items_[i] == &it) open_preview((int)i, false);
        return;
    }
    apps.activate(e->windows[0].hwnd);
}

D2D1_RECT_F Dock::item_screen_rect_px(const std::wstring& id) const {
    for (auto& it : items_)
        if (it.id == id) {
            float s = scale_;
            float bottom = height() - kBottom - 8.f;
            float top = bottom - kIcon * it.scale;
            return D2D1::RectF(rect_.left + it.x * s, rect_.top + top * s, rect_.left + (it.x + it.w) * s, rect_.top + bottom * s);
        }
    return {};
}

void Dock::open_preview(int index, bool menu) {
    if (index < 0 || index >= (int)items_.size()) return;
    auto& it = items_[index];
    D2D1_RECT_F r = item_screen_rect_px(it.id);
    float anchor = (r.left + r.right) / 2;
    float bottom = r.top - 12.f * scale_;
    preview_->open(it.id, anchor, bottom, menu);
    invalidate();
}

// ===================================================================================== DockPreview
namespace {
enum PId { kCardBase = 100, kCloseBase = 200, kMenuNew = 300, kMenuPin, kMenuCloseAll, kMenuWinBase = 400 };
constexpr float kPad = 12.f;
constexpr float kThumbMaxW = 230.f, kThumbMaxH = 140.f;
constexpr float kTitleH = 28.f;
constexpr float kMenuW = 250.f, kMenuRow = 32.f;
} // namespace

DockPreview::~DockPreview() { clear_thumbs(); }

bool DockPreview::init() {
    SurfaceOptions o;
    o.title = L"Ada Dock Preview";
    o.usesGlass = true;
    return create(o);
}

void DockPreview::clear_thumbs() {
    for (auto& t : thumbs_)
        if (t.thumb) DwmUnregisterThumbnail(t.thumb);
    thumbs_.clear();
}

void DockPreview::open(const std::wstring& appId, float anchorXpx, float bottomPx, bool menu) {
    appId_ = appId;
    anchorX_ = anchorXpx;
    bottom_ = bottomPx;
    menu_ = menu;
    closeAt_ = 0;
    hot_ = -1;
    bool wasOpen = open_;
    open_ = true;
    build();
    if (!open_) return;
    if (!wasOpen) {
        appear_.snap(0.f);
        appear_.set(1.f);
    }
    show(false);
    place_thumbs();
    invalidate();
}

void DockPreview::refresh() {
    if (!open_) return;
    build();
    if (open_) place_thumbs();
    invalidate();
}

void DockPreview::close() {
    if (!open_) return;
    open_ = false;
    clear_thumbs();
    hide();
    dock_->preview_closed();
}

void DockPreview::build() {
    auto& apps = App::get().apps;
    const sys::AppEntry* e = apps.find(appId_);
    clear_thumbs();
    float s = App::get().scale();
    if (menu_) {
        int rows = 2 + (e && !e->windows.empty() ? 1 + (int)std::min<size_t>(e->windows.size(), 6) : 0);
        panelW_ = kMenuW;
        panelH_ = kPad + rows * kMenuRow + kPad + (e && !e->windows.empty() ? 9.f : 0.f);
    } else {
        if (!e || e->windows.empty()) {
            close();
            return;
        }
        float x = kPad;
        float maxH = 0;
        size_t n = std::min<size_t>(e->windows.size(), 6);
        for (size_t i = 0; i < n; ++i) {
            Thumb t;
            t.src = e->windows[i].hwnd;
            t.title = e->windows[i].title;
            float tw = kThumbMaxW, th = kThumbMaxH * 0.75f;
            if (SUCCEEDED(DwmRegisterThumbnail(hwnd_, t.src, &t.thumb))) {
                SIZE src{};
                if (SUCCEEDED(DwmQueryThumbnailSourceSize(t.thumb, &src)) && src.cx > 0 && src.cy > 0) {
                    float k = std::min(kThumbMaxW / (src.cx / s), kThumbMaxH / (src.cy / s));
                    k = std::min(k, 1.f);
                    tw = std::max(90.f, src.cx / s * k);
                    th = std::max(56.f, src.cy / s * k);
                }
            }
            float cardW = std::max(tw, 120.f) + 16.f;
            t.card = D2D1::RectF(x, kPad, x + cardW, kPad + 8.f + th + kTitleH);
            t.image = D2D1::RectF(x + (cardW - tw) / 2, kPad + kTitleH, x + (cardW + tw) / 2, kPad + kTitleH + th);
            maxH = std::max(maxH, rh(t.card));
            x += cardW + 8.f;
            thumbs_.push_back(std::move(t));
        }
        panelW_ = x - 8.f + kPad;
        panelH_ = maxH + 2 * kPad;
    }
    RECT m = App::get().monitor();
    int wpx = (int)std::ceil((panelW_ + 24.f) * s), hpx = (int)std::ceil((panelH_ + 24.f) * s);
    int x = (int)(anchorX_ - wpx / 2.f);
    x = std::clamp(x, (int)m.left + 4, (int)m.right - wpx - 4);
    int y = (int)bottom_ - hpx;
    set_rect(RECT{x, y, x + wpx, y + hpx});
}

void DockPreview::place_thumbs() {
    float s = scale_;
    float a = appear_.value();
    float ox = 12.f, oy = 12.f + (1.f - a) * 10.f;
    for (auto& t : thumbs_) {
        if (!t.thumb) continue;
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        p.rcDestination = RECT{(LONG)((t.image.left + ox) * s), (LONG)((t.image.top + oy) * s), (LONG)((t.image.right + ox) * s),
                               (LONG)((t.image.bottom + oy) * s)};
        p.fVisible = TRUE;
        p.opacity = (BYTE)std::clamp(a * 255.f, 0.f, 255.f);
        p.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(t.thumb, &p);
    }
}

void DockPreview::paint(Canvas& c) {
    hits_.clear();
    float a = appear_.value();
    c.push_opacity(std::clamp(a * 1.4f, 0.f, 1.f));
    c.push_translate(12.f, 12.f + (1.f - a) * 10.f);
    D2D1_RECT_F panel = D2D1::RectF(0, 0, panelW_, panelH_);
    c.glass(panel, 16.f, theme::panel_glass());
    c.stroke_rrect(inset(panel, 0.5f, 0.5f), 15.5f, white(0.12f), 1.f);
    auto& apps = App::get().apps;
    const sys::AppEntry* e = apps.find(appId_);

    if (menu_) {
        float y = kPad;
        auto row = [&](int id, const std::wstring& label, bool bold = false) {
            D2D1_RECT_F r = D2D1::RectF(6, y, panelW_ - 6, y + kMenuRow);
            hits_.add(id, r);
            float hv = hl_.get(id).value();
            hl_.get(id).set(hot_ == id ? 1.f : 0.f);
            if (hv > 0.01f) c.fill_rrect(r, 7.f, mix(white(0.0f), theme::blue(), hv));
            c.text(label, D2D1::RectF(r.left + 12, r.top, r.right - 10, r.bottom),
                   ts(13.f, bold ? gfx::Weight::SemiBold : gfx::Weight::Regular, white()));
            y += kMenuRow;
        };
        if (e && !e->windows.empty()) {
            for (size_t i = 0; i < std::min<size_t>(e->windows.size(), 6); ++i)
                row(kMenuWinBase + (int)i, e->windows[i].title, i == 0);
            c.fill_rect(D2D1::RectF(14, y + 4, panelW_ - 14, y + 5), white(0.14f));
            y += 9.f;
        }
        row(kMenuNew, T(S::NewWindow));
        row(kMenuPin, e && e->pinned ? T(S::RemoveFromDock) : T(S::KeepInDock));
        if (e && !e->windows.empty()) row(kMenuCloseAll, T(S::CloseAllWindows));
    } else {
        HWND fg = apps.foreground_app_window();
        for (size_t i = 0; i < thumbs_.size(); ++i) {
            auto& t = thumbs_[i];
            int id = kCardBase + (int)i;
            hits_.add(id, t.card);
            float hv = hl_.get(id).value();
            hl_.get(id).set(hot_ == id || hot_ == kCloseBase + (int)i ? 1.f : 0.f);
            c.fill_rrect(t.card, 10.f, white(0.06f + 0.10f * hv));
            if (t.src == fg) c.stroke_rrect(inset(t.card, 0.75f, 0.75f), 9.25f, white(0.35f), 1.5f);
            // title row
            D2D1_RECT_F tr = D2D1::RectF(t.card.left + 10, t.card.top + 2, t.card.right - 30, t.card.top + kTitleH - 2);
            c.text(t.title, tr, ts(12.f, gfx::Weight::Medium, white(0.92f)));
            // Minimised windows have no live content: show the icon instead.
            bool minimized = IsIconic(t.src) != FALSE;
            if (minimized || !t.thumb) {
                c.fill_rrect(t.image, 8.f, black(0.25f));
                if (auto src = apps.icon(appId_)) {
                    static std::map<std::wstring, ComPtr<ID2D1Bitmap1>> cache;
                    auto& bmp = cache[appId_];
                    if (!bmp) bmp = gfx::make_bitmap(src.Get());
                    float sz = std::min(rw(t.image), rh(t.image)) * 0.42f;
                    float cx = (t.image.left + t.image.right) / 2, cy = (t.image.top + t.image.bottom) / 2;
                    if (bmp) c.bitmap(bmp.Get(), D2D1::RectF(cx - sz / 2, cy - sz / 2, cx + sz / 2, cy + sz / 2));
                }
            }
            // close button
            if (hv > 0.02f) {
                D2D1_POINT_2F cp = D2D1::Point2F(t.card.right - 15, t.card.top + kTitleH / 2);
                D2D1_RECT_F cr = D2D1::RectF(cp.x - 10, cp.y - 10, cp.x + 10, cp.y + 10);
                hits_.add(kCloseBase + (int)i, cr);
                bool hc = hot_ == kCloseBase + (int)i;
                c.fill_circle(cp, 9.f, hc ? rgba(0xFF453A, hv) : white(0.18f * hv));
                c.icon(icon::dismiss, cp, 10.f, white(hv));
            }
        }
    }
    c.pop_transform();
    c.pop_opacity();
}

bool DockPreview::tick(float dt) {
    if (!open_) return false;
    bool moving = appear_.step(dt) | hl_.step(dt);
    if (moving) place_thumbs();
    ULONGLONG now = GetTickCount64();
    bool overDock = dock_->pointer_over_dock();
    if (menu_) {
        // Context menu: close on a click anywhere else or Escape.
        bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
        if ((down && !mouse_inside() && !overDock) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) close();
    } else if (!mouse_inside() && !overDock) {
        if (!closeAt_) closeAt_ = now + 280;
        else if (now >= closeAt_) close();
    } else {
        closeAt_ = 0;
    }
    return moving;
}

void DockPreview::on_mouse_move(float x, float y) {
    int h = hits_.at(x - 12.f, y - 12.f);
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void DockPreview::on_mouse_leave() {
    hot_ = -1;
    invalidate();
}

void DockPreview::menu_action(int id) {
    auto& apps = App::get().apps;
    const sys::AppEntry* e = apps.find(appId_);
    if (!e) {
        close();
        return;
    }
    sys::AppEntry copy = *e;
    close();
    if (id == kMenuNew) apps.launch(copy);
    else if (id == kMenuPin) apps.set_pinned(copy.id, !copy.pinned);
    else if (id == kMenuCloseAll)
        for (auto& w : copy.windows) apps.close(w.hwnd);
    else if (id >= kMenuWinBase && id < kMenuWinBase + 6 && (size_t)(id - kMenuWinBase) < copy.windows.size())
        apps.activate(copy.windows[id - kMenuWinBase].hwnd);
}

void DockPreview::on_mouse_down(float x, float y, int button) {
    if (button != 0) return;
    int id = hits_.at(x - 12.f, y - 12.f);
    if (id < 0) return;
    if (menu_) {
        menu_action(id);
        return;
    }
    auto& apps = App::get().apps;
    if (id >= kCloseBase && id < kCloseBase + 6) {
        HWND h = thumbs_[id - kCloseBase].src;
        // Get out of the way: the app may answer with a "save changes?" dialog.
        if (thumbs_.size() <= 1) close();
        apps.close(h);
        return;
    }
    if (id >= kCardBase && id < kCardBase + 6) {
        HWND h = thumbs_[id - kCardBase].src;
        close();
        apps.activate(h);
    }
}

HCURSOR DockPreview::cursor_at(float, float) { return LoadCursorW(nullptr, IDC_ARROW); }

} // namespace ada::ui
