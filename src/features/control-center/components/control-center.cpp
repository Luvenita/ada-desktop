#include "pch.h"
#include "features/control-center/components/control-center.h"
#include "config/i18n.h"
#include "features/control-center/api/focus-assist.h"
#include "lib/windows/shell.h"

namespace ada::ui {
namespace {

constexpr float kPadTop = 12.f;
constexpr float kButtonsH = 30.f;

float grid_width() { return theme::kCols * theme::kCell + (theme::kCols - 1) * theme::kGap; }

bool is_slider(const std::wstring& id) { return id == L"display" || id == L"sound"; }

} // namespace

bool ControlCenter::init() {
    SurfaceOptions o;
    o.title = L"Ada Control Center";
    o.noActivate = false;
    o.usesGlass = true;
    note_.multiline = true;
    note_.chrome = false;
    note_.maxLength = 4000;
    return create(o);
}

std::vector<std::pair<int, int>> ControlCenter::allowed_sizes(const std::wstring& id) const {
    if (id == L"wifi" || id == L"bluetooth" || id == L"airplane") return {{2, 1}, {1, 2}, {1, 1}};
    if (id == L"focus") return {{2, 1}, {1, 1}};
    if (id == L"media") return {{2, 2}, {4, 2}, {2, 1}};
    if (id == L"note") return {{4, 1}, {4, 2}, {2, 1}, {2, 2}};
    if (is_slider(id)) return {{4, 1}, {2, 1}};
    return {{1, 1}, {2, 1}};
}

std::vector<std::wstring> ControlCenter::hidden_tiles() const {
    std::vector<std::wstring> out;
    for (auto& d : default_cc_layout()) {
        bool present = std::any_of(settings().ccLayout.begin(), settings().ccLayout.end(),
                                   [&](const TileSlot& t) { return t.id == d.id; });
        if (!present) out.push_back(d.id);
    }
    return out;
}

void ControlCenter::relayout() {
    auto& L = settings().ccLayout;
    std::vector<std::array<int, 4>> occ; // slot index + 1, 0 = free
    placed_.clear();
    for (size_t i = 0; i < L.size(); ++i) {
        int w = std::clamp(L[i].w, 1, 4), h = std::clamp(L[i].h, 1, 2);
        for (int row = 0;; ++row) {
            while ((int)occ.size() < row + h) occ.push_back({0, 0, 0, 0});
            bool placedHere = false;
            for (int col = 0; col + w <= 4; ++col) {
                bool free = true;
                for (int dy = 0; dy < h && free; ++dy)
                    for (int dx = 0; dx < w && free; ++dx)
                        if (occ[row + dy][col + dx]) free = false;
                if (!free) continue;
                for (int dy = 0; dy < h; ++dy)
                    for (int dx = 0; dx < w; ++dx) occ[row + dy][col + dx] = (int)i + 1;
                placed_.push_back({i, col, row, w, h, {}});
                placedHere = true;
                break;
            }
            if (placedHere) break;
        }
    }
    while (!occ.empty() && occ.back() == std::array<int, 4>{0, 0, 0, 0}) occ.pop_back();
    size_t rows = occ.size();
    rowH_.assign(rows, theme::kCell);
    rowY_.assign(rows, 0.f);
    for (size_t r = 0; r < rows; ++r) {
        bool any = false, allSlider = true;
        for (auto& p : placed_) {
            if ((size_t)p.row <= r && r < (size_t)(p.row + p.h)) {
                any = true;
                if (!(p.h == 1 && is_slider(L[p.slot].id))) allSlider = false;
            }
        }
        rowH_[r] = any && allSlider ? theme::kSliderRow : theme::kCell;
        rowY_[r] = r == 0 ? 0.f : rowY_[r - 1] + rowH_[r - 1] + theme::kGap;
    }
    gridH_ = rows ? rowY_.back() + rowH_.back() : 0.f;
    for (auto& p : placed_) {
        float x = p.col * (theme::kCell + theme::kGap);
        float y = rowY_[p.row];
        float w = p.w * theme::kCell + (p.w - 1) * theme::kGap;
        float h = 0;
        for (int k = 0; k < p.h; ++k) h += rowH_[p.row + k] + (k ? theme::kGap : 0.f);
        p.rect = D2D1::RectF(x, y, x + w, y + h);
        auto& a = anims_[L[p.slot].id];
        if (!a.init) {
            a.x.snap(x);
            a.y.snap(y);
            a.w.snap(w);
            a.h.snap(h);
            a.alpha.snap(1.f);
            for (Spring* s : {&a.x, &a.y, &a.w, &a.h}) s->set_params(springs::bouncy), s->set_epsilon(0.05f);
            a.init = true;
        }
        a.x.set(x);
        a.y.set(y);
        a.w.set(w);
        a.h.set(h);
    }

    // window geometry
    auto& app = App::get();
    float s = app.scale();
    float extra = 14.f + kButtonsH;
    if (edit_ && !hidden_tiles().empty()) extra += 58.f;
    if (timerPicker_) extra += 44.f;
    float cw = grid_width(), ch = gridH_ + extra;
    RECT m = app.monitor();
    int right = m.right - (int)(theme::kCCMarginRight * s);
    int left = right - (int)(cw * s) - (int)(pad_ * s);
    int top = m.top + app.bar_height_px() + (int)(theme::kCCMarginTop * s) - (int)(kPadTop * s);
    RECT r{left, top, right + (int)(pad_ * s), top + (int)((kPadTop + ch + pad_) * s)};
    set_rect(r);
    invalidate();
}

D2D1_RECT_F ControlCenter::grid_origin() const {
    return D2D1::RectF(pad_, kPadTop, pad_ + grid_width(), kPadTop + gridH_);
}

void ControlCenter::open() {
    open_ = true;
    edit_ = false;
    timerPicker_ = false;
    editT_.snap(0.f);
    note_.set(App::get().notes.quick());
    note_.caret = note_.anchor = 0; // a long note shows its beginning
    note_.focused = false;
    relayout();
    if (!shown()) appear_.snap(0.f);
    appear_.set(1.f, springs::snappy);
    show(true);
    sys::shell::force_foreground(hwnd_);
}

void ControlCenter::close() {
    if (!open_) return;
    open_ = false;
    drag_ = Drag::None;
    note_.focused = false;
    if (edit_) {
        edit_ = false;
        settings_changed();
    }
    appear_.set(0.f, springs::quick);
    invalidate();
}

bool ControlCenter::tick(float dt) {
    if (!shown()) return false;
    bool any = appear_.step(dt);
    any |= editT_.step(dt);
    any |= hover_.step(dt);
    for (auto& [k, a] : anims_) {
        any |= a.x.step(dt);
        any |= a.y.step(dt);
        any |= a.w.step(dt);
        any |= a.h.step(dt);
        any |= a.alpha.step(dt);
    }
    if (App::get().timer.active && !App::get().timer.paused) invalidate();
    if (!open_ && appear_.value() < 0.02f && !appear_.moving()) {
        hide();
        App::get().sync_bar_active_panel();
        return false;
    }
    return any;
}

void ControlCenter::paint_toggle(Canvas& c, D2D1_RECT_F r, const icon::Glyph& g, const std::wstring& title,
                                 const std::wstring& sub, bool on, D2D1_COLOR_F onColor, int index) {
    float w = rw(r), h = rh(r);
    auto& ht = hover_.get(kTileBase + index);
    (void)ht;
    if (w > h * 1.4f) { // horizontal pill
        float d = h - 18.f;
        D2D1_POINT_2F ic = D2D1::Point2F(r.left + 9 + d / 2, r.top + h / 2);
        c.fill_circle(ic, d / 2, on ? onColor : white(0.16f));
        c.icon(g, ic, d * 0.48f, white(), true);
        float tx = r.left + 9 + d + 8;
        float avail = r.right - 10 - tx;
        TextStyle t1 = ts(13, gfx::Weight::SemiBold, white(), HAlign::Leading, VAlign::Bottom);
        // Like the reference: a long title wraps onto a second line instead of being cut.
        bool twoLines = c.measure(title, t1).width > avail;
        float subH = sub.empty() ? 0.f : 16.f;
        float titleH = twoLines ? 32.f : 17.f;
        float top = r.top + (h - titleH - subH) / 2;
        if (twoLines) {
            t1.wrap = true;
            t1.v = VAlign::Top;
            t1.size = 12.5f;
        }
        c.text(title, D2D1::RectF(tx, top, r.right - 10, top + titleH), t1);
        if (!sub.empty())
            c.text(sub, D2D1::RectF(tx, top + titleH, r.right - 10, top + titleH + subH),
                   ts(11.5f, gfx::Weight::Regular, theme::text2(), HAlign::Leading, VAlign::Top));
    } else if (h > w * 1.4f) { // vertical pill
        float d = w - 18.f;
        D2D1_POINT_2F ic = D2D1::Point2F(r.left + w / 2, r.top + 9 + d / 2);
        c.fill_circle(ic, d / 2, on ? onColor : white(0.16f));
        c.icon(g, ic, d * 0.48f, white(), true);
        TextStyle t1 = ts(12, gfx::Weight::SemiBold, white(), HAlign::Center, VAlign::Top);
        t1.wrap = true;
        c.text(title, D2D1::RectF(r.left + 4, r.top + d + 18, r.right - 4, r.bottom - 22), t1);
        c.text(sub, D2D1::RectF(r.left + 4, r.bottom - 26, r.right - 4, r.bottom - 10), ts(11, gfx::Weight::Regular, theme::text2(), HAlign::Center));
    } else { // circle
        D2D1_POINT_2F ic = D2D1::Point2F(r.left + w / 2, r.top + h / 2);
        if (on) c.fill_circle(ic, w / 2 - 1, onColor);
        c.icon(g, ic, w * 0.36f, white(), true);
    }
}

void ControlCenter::paint_media(Canvas& c, D2D1_RECT_F r, int index) {
    (void)index;
    auto& app = App::get();
    auto mi = app.media.info();
    float w = rw(r), h = rh(r);
    static ComPtr<ID2D1Bitmap1> art;
    static unsigned artVer = ~0u;
    if (mi.artVersion != artVer) {
        auto src = app.media.artwork();
        art = src ? gfx::make_bitmap(src.Get()) : nullptr;
        if (src) artVer = mi.artVersion;
    }
    bool tall = h > theme::kCell * 1.5f;
    float artSize = tall ? 42.f : h - 24.f;
    D2D1_RECT_F ar = D2D1::RectF(r.left + 14, r.top + 13, r.left + 14 + artSize, r.top + 13 + artSize);
    if (art) c.bitmap(art.Get(), ar, 9.f);
    else {
        c.fill_rrect(ar, 9.f, white(0.14f));
        c.icon(icon::music_note_2, D2D1::Point2F((ar.left + ar.right) / 2, (ar.top + ar.bottom) / 2), artSize * 0.45f, white(0.7f), true);
    }
    std::wstring title = mi.hasSession && !mi.title.empty() ? mi.title : T(S::NotPlaying);
    float by = tall ? r.bottom - 34 : r.top + h / 2;
    if (tall) {
        c.text(title, D2D1::RectF(r.left + 14, ar.bottom + 8, r.right - 12, ar.bottom + 26), ts(13, gfx::Weight::SemiBold));
        c.text(mi.artist, D2D1::RectF(r.left + 14, ar.bottom + 25, r.right - 12, ar.bottom + 41), ts(11.5f, gfx::Weight::Regular, theme::text2()));
    } else {
        float tx = ar.right + 10;
        c.text(title, D2D1::RectF(tx, r.top + 10, r.right - 12, r.top + 28), ts(12.5f, gfx::Weight::SemiBold));
        c.text(mi.artist, D2D1::RectF(tx, r.top + 27, r.right - 12, r.top + 43), ts(11, gfx::Weight::Regular, theme::text2()));
        by = r.bottom - 22;
    }
    float cx = tall ? (r.left + r.right) / 2 : r.right - 60;
    float spacing = tall ? std::min(34.f, w / 4) : 22.f;
    struct B { int id; const icon::Glyph* g; float dx; float size; };
    B bs[] = {{kMediaPrev, &icon::previous, -spacing, 16}, {kMediaPlay, mi.playing ? &icon::pause : &icon::play, 0, 20},
              {kMediaNext, &icon::next, spacing, 16}};
    if (tall)
        for (auto& b : bs) {
            D2D1_POINT_2F p = D2D1::Point2F(cx + b.dx, by + 12);
            D2D1_RECT_F hr = D2D1::RectF(p.x - 15, p.y - 15, p.x + 15, p.y + 15);
            if (!edit_) hits_.add(b.id, hr);
            float hv = hover_.get(b.id).value();
            hover_.get(b.id).set(hot_ == b.id ? 1.f : 0.f);
            if (hv > 0.01f) c.fill_circle(p, 15, white(0.14f * hv));
            c.icon(*b.g, p, b.size, white(mi.hasSession ? 1.f : 0.4f), true);
        }
}

void ControlCenter::paint_slider(Canvas& c, D2D1_RECT_F r, bool display, int index) {
    (void)index;
    auto& app = App::get();
    c.text(display ? T(S::Display) : T(S::Sound), D2D1::RectF(r.left + 14, r.top + 7, r.right - 14, r.top + 23),
           ts(12, gfx::Weight::SemiBold));
    D2D1_RECT_F track = D2D1::RectF(r.left + 14, r.bottom - 30, r.right - 40, r.bottom - 10);
    float v;
    bool avail = true;
    if (display) {
        avail = app.brightness.available();
        v = avail ? app.brightness.get() / 100.f : 1.f;
    } else {
        v = app.audio.muted() ? 0.f : app.audio.volume();
    }
    c.push_opacity(avail ? 1.f : 0.4f);
    draw_big_slider(c, track, v, display ? &icon::brightness_low : &icon::speaker_0, nullptr);
    c.icon(display ? icon::brightness_high : icon::speaker_2, D2D1::Point2F(r.right - 22, (track.top + track.bottom) / 2), 16,
           white(0.95f), true);
    c.pop_opacity();
}

void ControlCenter::paint_focus(Canvas& c, D2D1_RECT_F r, int index) {
    auto& app = App::get();
    bool owned = app.focus.owned && app.timer.active;
    int ms = owned ? app.timer_remaining_ms() : app.focus_total_ms();
    int sec = (ms + 999) / 1000;
    wchar_t b[32];
    swprintf_s(b, L"%d:%02d", sec / 60, sec % 60);
    std::wstring mode = app.focus.breakMode ? T(S::BreakMode) : T(S::Focus);
    std::wstring sub = std::wstring(b);
    if (owned && app.timer.paused) sub += lang_tr() ? L" \u00B7 duraklatıldı" : L" \u00B7 paused";
    D2D1_COLOR_F col = app.focus.breakMode ? theme::green() : theme::blue();
    paint_toggle(c, r, icon::timer, mode, sub, owned, col, index);
}

void ControlCenter::paint_note(Canvas& c, D2D1_RECT_F r) {
    if (note_.focused) c.stroke_rrect(inset(r, 1, 1), 21.f, with_alpha(theme::blue(), 0.85f), 2.f);
    bool wide = rw(r) > 200.f;
    if (wide) c.icon(icon::note, D2D1::Point2F(r.left + 23, r.top + 32), 17, white(0.75f));
    note_.paint(c, D2D1::RectF(r.left + (wide ? 42.f : 14.f), r.top + 8, r.right - 38, r.bottom - 8), T(S::QuickNote));
    if (note_.text.empty() || edit_) return;
    D2D1_POINT_2F p = D2D1::Point2F(r.right - 21, r.top + 21);
    hits_.add(kNoteClear, D2D1::RectF(p.x - 13, p.y - 13, p.x + 13, p.y + 13));
    c.fill_circle(p, 10, hot_ == kNoteClear ? with_alpha(theme::red(), 0.9f) : white(0.14f));
    c.icon(icon::dismiss, p, 11, white());
}

void ControlCenter::note_changed() {
    App::get().notes.set_quick(note_.text);
    invalidate();
}

int ControlCenter::ambient_interval_ms() const { return open_ && note_.focused ? 265 : -1; }

void ControlCenter::paint_tile(Canvas& c, const TileSlot& t, D2D1_RECT_F r, int index, float alpha) {
    auto& app = App::get();
    float w = rw(r), h = rh(r);
    bool circle = std::fabs(w - h) < 2.f && w <= theme::kCell + 1;
    float radius = circle ? w / 2 : (t.id == L"media" ? 24.f
                                     : is_slider(t.id) || t.id == L"note" ? 22.f
                                                       : std::min(w, h) / 2);
    float hv = hover_.get(kTileBase + index).value();
    hover_.get(kTileBase + index).set(hot_ == kTileBase + index && !edit_ ? 1.f : 0.f);
    gfx::GlassShape g = theme::tile_glass();
    g.tint.a += 0.08f * hv;
    g.brightness += 0.06f * hv;
    g.opacity = alpha;

    // Toggle "on" for circular action tiles turns the whole tile white (like the bell in the reference).
    bool dndOn = t.id == L"dnd" && sys::focus_assist_mode() > 0;
    bool timerOn = t.id == L"timer" && app.timer.active;
    c.push_opacity(alpha);
    c.glass(r, radius, g);
    if (circle && (dndOn)) c.fill_rrect(inset(r, 1, 1), radius, white(0.96f));

    D2D1_POINT_2F center = D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    if (t.id == L"wifi") {
        bool on = app.radios.is_on(sys::RadioKind::WiFi) || app.wifi.connected();
        std::wstring sub = app.wifi.connected() ? app.wifi.current_ssid() : (on ? T(S::On) : T(S::Off));
        paint_toggle(c, r, app.wifi.connected() ? icon::wifi_1 : icon::wifi_off, T(S::WiFi), sub, on, theme::blue(), index);
    } else if (t.id == L"bluetooth") {
        bool on = app.radios.is_on(sys::RadioKind::Bluetooth);
        paint_toggle(c, r, icon::bluetooth, T(S::Bluetooth), on ? T(S::On) : T(S::Off), on, theme::blue(), index);
    } else if (t.id == L"airplane") {
        bool on = app.radios.airplane();
        paint_toggle(c, r, icon::airplane, T(S::AirplaneMode), on ? T(S::On) : T(S::Off), on, theme::orange(), index);
    } else if (t.id == L"media") {
        paint_media(c, r, index);
    } else if (t.id == L"display" || t.id == L"sound") {
        paint_slider(c, r, t.id == L"display", index);
    } else if (t.id == L"note") {
        paint_note(c, r);
    } else if (t.id == L"focus") {
        paint_focus(c, r, index);
    } else if (t.id == L"calendar") {
        SYSTEMTIME st;
        GetLocalTime(&st);
        D2D1_RECT_F box = D2D1::RectF(center.x - 11, center.y - 10, center.x + 11, center.y + 11);
        c.stroke_rrect(box, 4, white(), 1.6f);
        c.line(D2D1::Point2F(box.left + 5, box.top - 2.5f), D2D1::Point2F(box.left + 5, box.top + 1.5f), white(), 1.6f);
        c.line(D2D1::Point2F(box.right - 5, box.top - 2.5f), D2D1::Point2F(box.right - 5, box.top + 1.5f), white(), 1.6f);
        c.text(std::to_wstring(st.wDay), inset(box, 0, 1), ts(10.5f, gfx::Weight::Bold, white(), HAlign::Center));
    } else if (t.id == L"snip") {
        c.icon(icon::screenshot, center, w * 0.34f, white(), false);
    } else if (t.id == L"dnd") {
        c.icon(dndOn ? icon::alert_off : icon::alert, center, std::min(w, h) * 0.34f, dndOn ? theme::red() : white(), true);
    } else if (t.id == L"timer") {
        if (timerOn) {
            int ms = app.timer_remaining_ms();
            float frac = app.timer.totalMs > 0 ? (float)ms / app.timer.totalMs : 0.f;
            float rad = std::min(w, h) / 2 - 7;
            c.stroke_circle(center, rad, white(0.18f), 3.f);
            // progress arc
            ComPtr<ID2D1PathGeometry> geo;
            gfx::G().d2dFactory->CreatePathGeometry(&geo);
            ComPtr<ID2D1GeometrySink> sink;
            geo->Open(&sink);
            float a0 = -1.5708f, a1 = a0 + 6.28318f * clamp01(frac);
            sink->BeginFigure(D2D1::Point2F(center.x + rad * std::cos(a0), center.y + rad * std::sin(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(center.x + rad * std::cos(a1), center.y + rad * std::sin(a1)),
                                          D2D1::SizeF(rad, rad), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                          frac > 0.5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            c.glass_flush();
            c.dc()->DrawGeometry(geo.Get(), c.brush(with_alpha(theme::orange(), c.opacity())), 3.f);
            TextStyle tt = ts(11, gfx::Weight::SemiBold, app.timer.paused ? theme::text2() : white(), HAlign::Center);
            tt.tabular = true;
            c.text(format_duration(ms + 999), D2D1::RectF(center.x - 30, center.y - 10, center.x + 30, center.y + 10), tt);
        } else {
            c.icon(icon::timer, center, std::min(w, h) * 0.36f, white(), false);
        }
    }
    c.pop_opacity();
}

void ControlCenter::paint(Canvas& c) {
    auto& L = settings().ccLayout;
    hits_.clear();
    float a = appear_.value();
    D2D1_RECT_F go = grid_origin();
    float cw = grid_width();
    c.push_opacity(clamp01(a));
    c.push_translate(0, -8.f * (1.f - a));
    c.push_scale(0.95f + 0.05f * a, go.right, go.top);

    int dragSlot = drag_ == Drag::Move ? dragIndex_ : -1;
    auto rect_of = [&](size_t pi) {
        auto& p = placed_[pi];
        auto& an = anims_[L[p.slot].id];
        return D2D1::RectF(go.left + an.x.value(), go.top + an.y.value(), go.left + an.x.value() + an.w.value(),
                           go.top + an.y.value() + an.h.value());
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t pi = 0; pi < placed_.size(); ++pi) {
            auto& p = placed_[pi];
            bool isDrag = (int)p.slot == dragSlot;
            if ((pass == 0) == isDrag) continue;
            D2D1_RECT_F r = rect_of(pi);
            if (isDrag) {
                float dx = dragPos_.x - dragStart_.x, dy = dragPos_.y - dragStart_.y;
                r = D2D1::RectF(dragRect0_.left + dx, dragRect0_.top + dy, dragRect0_.right + dx, dragRect0_.bottom + dy);
            }
            int index = (int)p.slot;
            hits_.add(kTileBase + index, r);
            paint_tile(c, L[p.slot], r, index, 1.f);
        }
    }
    // Edit-mode decorations.
    float et = editT_.value();
    if (et > 0.01f) {
        for (size_t pi = 0; pi < placed_.size(); ++pi) {
            auto& p = placed_[pi];
            D2D1_RECT_F r = (int)p.slot == dragSlot ? D2D1::RectF(0, 0, 0, 0) : rect_of(pi);
            if (rw(r) <= 0) continue;
            int index = (int)p.slot;
            float bs = 10.f * et;
            D2D1_POINT_2F bc = D2D1::Point2F(r.left + 6, r.top + 6);
            if (std::fabs(rw(r) - rh(r)) < 2 && rw(r) <= theme::kCell + 1) bc = D2D1::Point2F(r.left + rw(r) * 0.15f, r.top + rh(r) * 0.15f);
            c.fill_circle(bc, bs + 0.8f, black(0.25f));
            c.fill_circle(bc, bs, rgba(0xE5E5EA, 0.95f));
            c.line(D2D1::Point2F(bc.x - 4.5f * et, bc.y), D2D1::Point2F(bc.x + 4.5f * et, bc.y), rgba(0x1C1C1E), 2.f);
            if (edit_) hits_.add(kRemoveBase + index, D2D1::RectF(bc.x - 12, bc.y - 12, bc.x + 12, bc.y + 12));
            if (allowed_sizes(L[p.slot].id).size() > 1) {
                // curved resize handle at the bottom-right corner
                float rad = std::min(18.f, std::min(rw(r), rh(r)) / 2);
                D2D1_POINT_2F cc = D2D1::Point2F(r.right - rad, r.bottom - rad);
                ComPtr<ID2D1PathGeometry> geo;
                gfx::G().d2dFactory->CreatePathGeometry(&geo);
                ComPtr<ID2D1GeometrySink> sink;
                geo->Open(&sink);
                float rr = rad + 1.5f;
                sink->BeginFigure(D2D1::Point2F(cc.x + rr, cc.y - 2), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cc.x - 2, cc.y + rr), D2D1::SizeF(rr, rr), 0,
                                              D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                static ComPtr<ID2D1StrokeStyle> round;
                if (!round)
                    gfx::G().d2dFactory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
                                                           nullptr, 0, &round);
                c.glass_flush();
                c.dc()->DrawGeometry(geo.Get(), c.brush(white(0.85f * et * c.opacity())), 3.2f, round.Get());
                if (edit_) hits_.add(kResizeBase + index, D2D1::RectF(r.right - 26, r.bottom - 26, r.right + 4, r.bottom + 4));
            }
        }
    }

    // Bottom area
    float y = go.bottom + 14.f;
    if (edit_) {
        auto hidden = hidden_tiles();
        if (!hidden.empty()) {
            float x = go.left;
            for (size_t i = 0; i < hidden.size() && i < 6; ++i) {
                D2D1_RECT_F r = D2D1::RectF(x, y, x + 44, y + 44);
                hits_.add(kAddBase + (int)i, r);
                gfx::GlassShape g = theme::tile_glass();
                c.glass(r, 22, g);
                c.icon(icon::add, D2D1::Point2F(x + 22, y + 22), 16, white());
                c.text(hidden[i], D2D1::RectF(x - 6, y + 44, x + 50, y + 58), ts(9, gfx::Weight::Regular, theme::text2(), HAlign::Center));
                x += 52;
            }
            y += 58.f;
        }
    }
    if (timerPicker_) {
        const int presets[] = {1, 3, 5, 10, 15, 30};
        float bw = (cw - 5 * 6) / 6;
        for (int i = 0; i < 6; ++i) {
            D2D1_RECT_F r = D2D1::RectF(go.left + i * (bw + 6), y, go.left + i * (bw + 6) + bw, y + 32);
            hits_.add(kTimerPresetBase + i, r);
            float hv = hover_.get(kTimerPresetBase + i).value();
            hover_.get(kTimerPresetBase + i).set(hot_ == kTimerPresetBase + i ? 1.f : 0.f);
            gfx::GlassShape g = theme::tile_glass();
            g.tint.a += 0.1f * hv;
            c.glass(r, 16, g);
            c.text(std::to_wstring(presets[i]) + L" " + T(S::Minutes), r, ts(12, gfx::Weight::SemiBold, white(), HAlign::Center));
        }
        y += 44.f;
    }
    auto button = [&](int id, D2D1_RECT_F r, const wchar_t* label) {
        hits_.add(id, r);
        float hv = hover_.get(id).value();
        hover_.get(id).set(hot_ == id ? 1.f : 0.f);
        gfx::GlassShape g = theme::tile_glass();
        g.tint.a += 0.10f * hv;
        g.shadow = 0.15f;
        c.glass(r, rh(r) / 2, g);
        c.text(label, r, ts(12, gfx::Weight::SemiBold, white(), HAlign::Center));
    };
    float mid = (go.left + go.right) / 2;
    if (!edit_) {
        float bw = c.measure(T(S::EditControls), ts(12, gfx::Weight::SemiBold)).width + 28;
        button(kEditBtn, D2D1::RectF(mid - bw / 2, y, mid + bw / 2, y + kButtonsH), T(S::EditControls));
    } else {
        float bw1 = c.measure(T(S::Reset), ts(12, gfx::Weight::SemiBold)).width + 28;
        float bw2 = c.measure(T(S::Done), ts(12, gfx::Weight::SemiBold)).width + 28;
        button(kResetBtn, D2D1::RectF(mid - 4 - bw1, y, mid - 4, y + kButtonsH), T(S::Reset));
        button(kDoneBtn, D2D1::RectF(mid + 4, y, mid + 4 + bw2, y + kButtonsH), T(S::Done));
    }
    c.pop_transform();
    c.pop_transform();
    c.pop_opacity();
}

int ControlCenter::tile_at(float x, float y) const {
    int id = hits_.at(x, y);
    return id >= kTileBase && id < kTileBase + 100 ? id - kTileBase : -1;
}

void ControlCenter::set_slider(int index, float x) {
    auto& L = settings().ccLayout;
    if (index < 0 || index >= (int)L.size()) return;
    D2D1_RECT_F r = hits_.rect(kTileBase + index);
    D2D1_RECT_F track = D2D1::RectF(r.left + 14, r.bottom - 30, r.right - 40, r.bottom - 10);
    float v = clamp01((x - track.left) / std::max(1.f, rw(track)));
    auto& app = App::get();
    if (L[index].id == L"display") app.brightness.set((int)std::lround(v * 100));
    else {
        app.audio.set_volume(v);
        app.refresh_bar();
    }
    invalidate();
}

void ControlCenter::activate_tile(int index, float x, float y) {
    (void)y;
    auto& L = settings().ccLayout;
    if (index < 0 || index >= (int)L.size()) return;
    auto& app = App::get();
    const auto& id = L[index].id;
    if (id == L"wifi") app.radios.set_on(sys::RadioKind::WiFi, !app.radios.is_on(sys::RadioKind::WiFi));
    else if (id == L"bluetooth") app.radios.set_on(sys::RadioKind::Bluetooth, !app.radios.is_on(sys::RadioKind::Bluetooth));
    else if (id == L"airplane") app.radios.set_airplane(!app.radios.airplane());
    else if (id == L"dnd") {
        if (sys::focus_assist_supported()) sys::set_focus_assist_mode(sys::focus_assist_mode() > 0 ? 0 : 1);
        else { // Windows 11 22H2+: "Do not disturb" can only be switched by the user, in Settings
            app.close_panels();
            ShellExecuteW(nullptr, L"open", L"ms-settings:notifications", nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
    }
    else if (id == L"snip") {
        app.close_panels();
        ShellExecuteW(nullptr, L"open", L"ms-screenclip:", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (id == L"calendar") {
        D2D1_RECT_F r = hits_.rect(kTileBase + index);
        app.toggle_panel(Panel::Calendar, rect_.left + (int)(((r.left + r.right) / 2) * scale_));
    } else if (id == L"focus") {
        D2D1_RECT_F r = hits_.rect(kTileBase + index);
        app.toggle_focus_panel(rect_.left + (int)(((r.left + r.right) / 2) * scale_));
        return;
    } else if (id == L"timer") {
        if (app.timer.active) app.timer_toggle_pause();
        else {
            timerPicker_ = !timerPicker_;
            relayout();
        }
    } else if (id == L"display" || id == L"sound") {
        drag_ = Drag::Slider;
        dragIndex_ = index;
        set_slider(index, x);
    }
    invalidate();
    app.refresh_bar();
}

void ControlCenter::on_mouse_down(float x, float y, int button) {
    auto& app = App::get();
    auto& L = settings().ccLayout;
    int id = hits_.at(x, y);
    if (button == 1) {
        int t = tile_at(x, y);
        if (t >= 0 && L[t].id == L"timer" && app.timer.active) app.timer_cancel();
        invalidate();
        return;
    }
    bool overNote = !edit_ && tile_at(x, y) >= 0 && L[tile_at(x, y)].id == L"note";
    if (note_.focused != overNote) {
        note_.focused = overNote;
        invalidate();
    }
    if (id < 0) return;
    if (id == kNoteClear) {
        note_.set(L"");
        note_.focused = true; // ready for the next one
        note_changed();
        return;
    }
    if (overNote) {
        note_.click_point(x, y, GetKeyState(VK_SHIFT) < 0);
        drag_ = Drag::NoteSelect;
        invalidate();
        return;
    }
    if (id == kEditBtn) {
        edit_ = true;
        timerPicker_ = false;
        editT_.set(1.f);
        relayout();
        return;
    }
    if (id == kDoneBtn) {
        edit_ = false;
        editT_.set(0.f);
        settings_changed();
        relayout();
        return;
    }
    if (id == kResetBtn) {
        settings().ccLayout = default_cc_layout();
        settings_changed();
        relayout();
        return;
    }
    if (id >= kAddBase && id < kAddBase + 50) {
        auto hidden = hidden_tiles();
        size_t i = (size_t)(id - kAddBase);
        if (i < hidden.size()) {
            for (auto& d : default_cc_layout())
                if (d.id == hidden[i]) L.push_back(d);
            anims_.erase(hidden[i]);
            relayout();
        }
        return;
    }
    if (id >= kTimerPresetBase && id < kTimerPresetBase + 10) {
        const int presets[] = {1, 3, 5, 10, 15, 30};
        app.timer_start(presets[id - kTimerPresetBase] * 60);
        timerPicker_ = false;
        relayout();
        return;
    }
    if (id == kMediaPrev) { app.media.previous(); return; }
    if (id == kMediaPlay) { app.media.play_pause(); invalidate(); return; }
    if (id == kMediaNext) { app.media.next(); return; }
    if (edit_) {
        if (id >= kRemoveBase && id < kRemoveBase + 100) {
            int idx = id - kRemoveBase;
            if (idx < (int)L.size()) {
                anims_.erase(L[idx].id);
                L.erase(L.begin() + idx);
                relayout();
            }
            return;
        }
        if (id >= kResizeBase && id < kResizeBase + 100) {
            drag_ = Drag::Resize;
            dragIndex_ = id - kResizeBase;
            dragStart_ = D2D1::Point2F(x, y);
            dragRect0_ = hits_.rect(kTileBase + dragIndex_);
            return;
        }
        int t = tile_at(x, y);
        if (t >= 0) {
            drag_ = Drag::Move;
            dragIndex_ = t;
            dragStart_ = dragPos_ = D2D1::Point2F(x, y);
            dragRect0_ = hits_.rect(kTileBase + t);
        }
        return;
    }
    int t = tile_at(x, y);
    if (t >= 0) activate_tile(t, x, y);
}

void ControlCenter::on_mouse_move(float x, float y) {
    auto& L = settings().ccLayout;
    if (drag_ == Drag::Slider) {
        set_slider(dragIndex_, x);
        return;
    }
    if (drag_ == Drag::NoteSelect) {
        note_.click_point(x, y, true);
        invalidate();
        return;
    }
    if (drag_ == Drag::Resize && dragIndex_ >= 0 && dragIndex_ < (int)L.size()) {
        float pitch = theme::kCell + theme::kGap;
        float wantW = (x - dragRect0_.left + theme::kGap) / pitch;
        float wantH = (y - dragRect0_.top + theme::kGap) / pitch;
        auto sizes = allowed_sizes(L[dragIndex_].id);
        float best = 1e9f;
        std::pair<int, int> pick{L[dragIndex_].w, L[dragIndex_].h};
        for (auto& sz : sizes) {
            float d = (sz.first - wantW) * (sz.first - wantW) + (sz.second - wantH) * (sz.second - wantH);
            if (d < best) {
                best = d;
                pick = sz;
            }
        }
        if (pick.first != L[dragIndex_].w || pick.second != L[dragIndex_].h) {
            L[dragIndex_].w = pick.first;
            L[dragIndex_].h = pick.second;
            relayout();
        }
        return;
    }
    if (drag_ == Drag::Move && dragIndex_ >= 0) {
        dragPos_ = D2D1::Point2F(x, y);
        // Reorder: move the dragged slot before the tile under the pointer.
        D2D1_RECT_F go = grid_origin();
        for (auto& p : placed_) {
            if ((int)p.slot == dragIndex_) continue;
            D2D1_RECT_F r = D2D1::RectF(go.left + p.rect.left, go.top + p.rect.top, go.left + p.rect.right, go.top + p.rect.bottom);
            if (contains(r, x, y)) {
                TileSlot moving = L[dragIndex_];
                int target = (int)p.slot;
                L.erase(L.begin() + dragIndex_);
                if (target > dragIndex_) target -= 0;
                L.insert(L.begin() + std::min<int>(target, (int)L.size()), moving);
                dragIndex_ = std::min<int>(target, (int)L.size() - 1);
                relayout();
                break;
            }
        }
        invalidate();
        return;
    }
    int h = hits_.at(x, y);
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void ControlCenter::on_mouse_up(float, float, int) {
    if (drag_ == Drag::Move || drag_ == Drag::Resize) relayout();
    drag_ = Drag::None;
    dragIndex_ = -1;
    invalidate();
}

void ControlCenter::on_mouse_leave() {
    if (drag_ == Drag::None && hot_ != -1) {
        hot_ = -1;
        invalidate();
    }
}

void ControlCenter::on_wheel(float x, float y, float delta) {
    auto& L = settings().ccLayout;
    int t = tile_at(x, y);
    if (t < 0) return;
    auto& app = App::get();
    if (L[t].id == L"sound") {
        app.audio.set_volume(app.audio.volume() + delta * 0.04f);
        app.refresh_bar();
    } else if (L[t].id == L"note") {
        note_.scroll_by(-delta * 32.f);
    } else if (L[t].id == L"display") {
        app.brightness.set(std::clamp(app.brightness.get() + (int)(delta * 5), 0, 100));
    }
    invalidate();
}

void ControlCenter::on_key(UINT vk, bool down) {
    if (down && note_.focused && vk != VK_ESCAPE) {
        if (note_.on_key(vk)) note_changed();
        return;
    }
    if (down && vk == VK_ESCAPE) {
        if (note_.focused) {
            note_.focused = false;
            invalidate();
        } else if (edit_) {
            edit_ = false;
            editT_.set(0.f);
            settings_changed();
            relayout();
        } else {
            App::get().close_panels();
        }
    }
}

void ControlCenter::on_char(wchar_t ch) {
    if (note_.focused && note_.on_char(ch)) note_changed();
}

void ControlCenter::on_activate(bool active) {
    if (!active && open_ && drag_ == Drag::None) App::get().close_panels();
}

HCURSOR ControlCenter::cursor_at(float x, float y) {
    int id = hits_.at(x, y);
    if (id >= kResizeBase && id < kResizeBase + 100) return LoadCursorW(nullptr, IDC_SIZENWSE);
    if (edit_ && id >= kTileBase && id < kTileBase + 100) return LoadCursorW(nullptr, IDC_SIZEALL);
    int t = tile_at(x, y);
    if (t >= 0 && t < (int)settings().ccLayout.size() && settings().ccLayout[t].id == L"note") return LoadCursorW(nullptr, IDC_IBEAM);
    if (id >= 0) return LoadCursorW(nullptr, IDC_HAND);
    return LoadCursorW(nullptr, IDC_ARROW);
}

} // namespace ada::ui
