#include "pch.h"
#include "features/island/components/island.h"
#include "config/i18n.h"
#include "lib/runtime/log.h"
#include "config/settings.h"

#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

namespace ada::ui {
namespace {

float top_offset() { return settings().islandStyle == IslandStyle::Island ? 6.f : 0.f; }

D2D1_COLOR_F lerp_color(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) { return mix(a, b, clamp01(t)); }

bool is_compact(Island::View v) {
    using V = Island::View;
    return v == V::Idle || v == V::Music || v == V::Lyrics || v == V::Volume || v == V::Battery || v == V::Timer;
}

} // namespace

bool Island::init() {
    SurfaceOptions o;
    o.title = L"Ada Island";
    o.layer = 1;
    o.noActivate = true;
    if (!create(o)) return false;
    drop_ = new sys::DropTarget();
    drop_->on_enter = [this](POINT) {
        dragOver_ = true;
        shelfOpen_ = true;
        set_view(View::Shelf);
        App::get().wake();
    };
    drop_->on_leave = [this] {
        dragOver_ = false;
        leaveSince_ = GetTickCount64();
        hovering_ = false;
        invalidate();
    };
    drop_->on_drop = [this](const std::vector<std::wstring>& files) {
        dragOver_ = false;
        App::get().shelf.add(files);
        shelfOpen_ = true;
        hovering_ = true;
        leaveSince_ = GetTickCount64();
        set_view(View::Shelf);
    };
    if (FAILED(RegisterDragDrop(hwnd_, drop_))) ADA_LOG(L"RegisterDragDrop failed");
    App::get().shelf.on_changed = [this] {
        if (view_ == View::Shelf) set_view(View::Shelf);
        invalidate();
    };
    View v = resolve_view();
    view_ = v;
    D2D1_SIZE_F s = view_size(v, nullptr);
    W_.snap(s.width);
    H_.snap(s.height);
    R_.snap(s.height / 2);
    for (Spring* sp : {&W_, &H_, &R_}) sp->set_epsilon(0.05f);
    reposition();
    show(false);
    return true;
}

void Island::destroy_island() {
    if (hwnd_) RevokeDragDrop(hwnd_);
    if (drop_) drop_->Release();
    drop_ = nullptr;
    if (glassHeld_) {
        gfx::Backdrop::get().release();
        glassHeld_ = false;
    }
}

float Island::scale_factor() const {
    switch (settings().islandSize) {
    case 0: return 0.88f;
    case 2: return 1.14f;
    default: return 1.f;
    }
}

D2D1_COLOR_F Island::accent() const {
    if (!settings().colorMatch) return white();
    return lerp_color(accentFrom_, accentTo_, accentT_.value());
}

std::wstring Island::current_lyric(int* index) const {
    auto& app = App::get();
    auto ly = app.lyrics;
    if (!ly || !ly->synced || ly->lines.empty()) {
        if (index) *index = -1;
        return L"";
    }
    int i = sys::lyric_index_at(*ly, app.media.live_position_ms() + 250);
    if (index) *index = i;
    if (i < 0) return L"♪";
    std::wstring t = ly->lines[(size_t)i].text;
    return t.empty() ? L"♪" : t;
}

Island::View Island::resolve_view() const {
    auto& app = App::get();
    ULONGLONG now = GetTickCount64();
    if (shelfOpen_ || dragOver_) return View::Shelf;
    if (now < doneUntil_) return View::TimerDone;
    if (expanded_) {
        if (app.lyricsMode && app.lyrics) return View::LyricsFull;
        return View::Player;
    }
    if (now < volumeUntil_) return View::Volume;
    if (now < batteryUntil_) return View::Battery;
    if (app.timer.active) return View::Timer;
    auto mi = app.media.flags();
    if (mi.hasSession && (mi.playing || mi.hasTitle)) {
        if (app.lyricsMode && mi.playing && app.lyrics && app.lyrics->synced) return View::Lyrics;
        return View::Music;
    }
    return View::Idle;
}

D2D1_SIZE_F Island::view_size(View v, Canvas* c) const {
    float sf = scale_factor();
    float w = 126, h = 32;
    switch (v) {
    case View::Idle: w = 126; h = 32; break;
    case View::Music: w = 200; h = 34; break;
    case View::Timer: w = 200; h = 34; break;
    case View::Volume: w = 262; h = 34; break;
    case View::Battery: w = 272; h = 34; break;
    case View::Lyrics: {
        std::wstring line = current_lyric();
        float tw = 160;
        if (c) tw = c->measure(line, ts(12.5f, gfx::Weight::Medium)).width;
        else {
            // rough estimate when no canvas is available
            tw = (float)line.size() * 6.6f;
        }
        w = std::clamp(14 + 22 + 10 + tw + 12 + 22 + 14, 200.f, 520.f);
        h = 34;
        break;
    }
    case View::Player:
    case View::LyricsFull: w = 344; h = 172; break;
    case View::TimerDone: w = 300; h = 96; break;
    case View::Shelf: {
        size_t n = App::get().shelf.items().size();
        int rows = n == 0 ? 1 : (int)std::min<size_t>(3, (n + 4) / 5);
        w = 424;
        h = 58 + rows * 86.f + 6;
        break;
    }
    }
    return {w * sf, h * sf};
}

void Island::set_view(View v) {
    bool changed = v != view_;
    bool wasCompact = is_compact(view_);
    view_ = v;
    D2D1_SIZE_F s = view_size(v, nullptr);
    if (v == View::Lyrics) s.width = W_.target(); // refined in paint with exact text metrics
    SpringParams p = is_compact(v) && wasCompact ? springs::snappy : springs::bouncy;
    W_.set(s.width, p);
    H_.set(s.height, p);
    float sf = scale_factor();
    R_.set(is_compact(v) ? s.height / 2 : (v == View::TimerDone ? 30.f * sf : 34.f * sf), p);
    if (changed && !(is_compact(v) && wasCompact)) {
        content_.snap(0.f);
        content_.set(1.f, springs::smooth);
    }
    if (settings().islandTheme == IslandTheme::Frosted && !is_compact(v)) {
        if (!glassHeld_) {
            gfx::Backdrop::get().acquire();
            glassHeld_ = true;
        }
    }
    update_window();
    invalidate();
    App::get().wake();
}

void Island::reposition() {
    update_window();
    invalidate();
}

void Island::update_window() {
    if (!hwnd_) return;
    auto& app = App::get();
    float s = app.scale();
    RECT m = app.monitor();
    float needW = std::max(W_.value(), W_.target()) + 2 * margin_ + 24.f;
    float needH = top_offset() + std::max(H_.value(), H_.target()) + margin_;
    // Grow in coarse steps to avoid re-creating the surface on every lyric width change.
    auto quant = [](float v) { return std::ceil(v / 48.f) * 48.f; };
    float curW = width(), curH = height();
    bool settled = !W_.moving() && !H_.moving();
    float wantW = quant(needW), wantH = quant(needH);
    bool grow = wantW > curW + 0.5f || wantH > curH + 0.5f;
    bool shrink = settled && (curW - wantW > 47.f || curH - wantH > 47.f);
    if (!grow && !shrink && curW > 1) return;
    if (!grow && !shrink) {
        wantW = std::max(wantW, curW);
        wantH = std::max(wantH, curH);
    }
    int wpx = (int)std::ceil(wantW * s), hpx = (int)std::ceil(wantH * s);
    int left = m.left + ((m.right - m.left) - wpx) / 2;
    RECT r{left, m.top, left + wpx, m.top + hpx};
    set_rect(r);
    regionRc_ = RECT{-1, -1, -1, -1};
    apply_hit_region();
}

void Island::apply_hit_region() {
    if (!hwnd_) return;
    D2D1_RECT_F r = shape_rect();
    // Compact: hug the pill. Expanded: keep room for the soft shadow (the user is interacting anyway).
    float grow = is_compact(view_) && !W_.moving() && !H_.moving() ? 2.f : 16.f;
    float s = scale_;
    RECT rc{(LONG)std::floor((r.left - grow) * s), (LONG)std::floor(std::max(0.f, r.top - grow) * s),
            (LONG)std::ceil((r.right + grow) * s), (LONG)std::ceil((r.bottom + grow) * s)};
    if (EqualRect(&rc, &regionRc_)) return;
    regionRc_ = rc;
    int rad = (int)std::lround((std::min(R_.value(), std::min(rw(r), rh(r)) / 2) + grow) * 2 * s);
    // Notch / tab styles hang from the screen edge with square top corners.
    int extraTop = settings().islandStyle != IslandStyle::Island ? rad : 0;
    SetWindowRgn(hwnd_, CreateRoundRectRgn(rc.left, rc.top - extraTop, rc.right + 1, rc.bottom + 1, rad, rad), FALSE);
}

D2D1_RECT_F Island::shape_rect() const {
    float w = W_.value(), h = H_.value();
    float x = (width() - w) / 2;
    return D2D1::RectF(x, top_offset(), x + w, top_offset() + h);
}

// ---------------------------------------------------------------------------------- events
void Island::show_volume(float vol, bool muted) {
    osdVolume_ = vol;
    osdMuted_ = muted;
    volumeUntil_ = GetTickCount64() + 1600;
    if (!expanded_ && !shelfOpen_) set_view(View::Volume);
    invalidate();
}

void Island::show_battery_activity(bool charging, int percent, bool low) {
    if (!settings().batteryActivity) return;
    batCharging_ = charging;
    batPercent_ = percent;
    batLow_ = low;
    batteryUntil_ = GetTickCount64() + 2800;
    set_view(resolve_view());
}

void Island::show_shelf() {
    shelfOpen_ = true;
    // Give the user time to move there; closes by itself if the pointer never arrives.
    leaveSince_ = GetTickCount64() + 2500;
    App::get().shelf.prune_missing();
    set_view(View::Shelf);
}

void Island::timer_finished() {
    doneUntil_ = GetTickCount64() + 10000; // the alarm sound is chosen and started by App
    set_view(View::TimerDone);
}

void Island::media_changed() {
    auto& app = App::get();
    auto mi = app.media.info();
    if (mi.artVersion != artVersion_) ensure_art();
    View v = resolve_view();
    if (v != view_) set_view(v);
    else if (!is_compact(v)) invalidate(); // title, position, play state
}

void Island::artwork_changed() {
    ensure_art();
    invalidate();
}

void Island::lyrics_changed() { set_view(resolve_view()); }

void Island::settings_changed() {
    regionRc_ = RECT{-1, -1, -1, -1};
    if (glassHeld_ && settings().islandTheme != IslandTheme::Frosted) {
        gfx::Backdrop::get().release();
        glassHeld_ = false;
    }
    D2D1_SIZE_F s = view_size(view_, nullptr);
    W_.snap(s.width);
    H_.snap(s.height);
    R_.snap(is_compact(view_) ? s.height / 2 : 34.f * scale_factor());
    set_rect(RECT{0, 0, 0, 0});
    update_window();
    invalidate();
}

void Island::ensure_art() {
    auto& app = App::get();
    auto mi = app.media.info();
    auto src = app.media.artwork();
    art_ = src ? gfx::make_bitmap(src.Get()) : nullptr;
    artVersion_ = src ? mi.artVersion : ~0u;
    uint32_t a = app.media.accent();
    accentFrom_ = accent();
    accentTo_ = a ? rgba(a) : white();
    accentT_.snap(0.f);
    accentT_.set(1.f);
    invalidate();
}

void Island::expand(bool on) {
    if (expanded_ == on) return;
    expanded_ = on;
    set_view(resolve_view());
}

// ---------------------------------------------------------------------------------- frame
constexpr float kEqStep = 0.033f; // equalizer at 30 fps

int Island::ambient_interval_ms() const {
    return view_ == View::TimerDone ? 50 : -1; // pulsing icon; everything else redraws when it changes
}

int Island::poll_interval_ms() const {
    auto& app = App::get();
    const ULONGLONG now = GetTickCount64();
    int wait = INT_MAX;
    auto at = [&](ULONGLONG t) { wait = std::min(wait, t > now ? (int)std::min<ULONGLONG>(t - now, 60000) : 1); };
    // Activities that end by themselves.
    for (ULONGLONG until : {volumeUntil_, batteryUntil_, doneUntil_})
        if (until > now) at(until);
    // Hover open / leave close: the pointer may rest perfectly still and send no further messages.
    const auto mf = app.media.flags();
    if (hovering_ && !expanded_ && !shelfOpen_ && settings().islandHover && mf.hasSession &&
        (view_ == View::Music || view_ == View::Lyrics || view_ == View::Idle || view_ == View::Timer))
        at(hoverSince_ + 141);
    if (expanded_ && !hovering_ && !scrubbing_) at(leaveSince_ + 381);
    if (shelfOpen_ && !hovering_ && !dragOver_) at(leaveSince_ + 701);
    if (view_ == View::Timer && !app.timer.paused) at(now + app.timer_remaining_ms() % 1000 + 2);
    if (view_ == View::LyricsFull && mf.playing) at(now + 60);
    if (eq_visible() && (mf.playing || eqMoving_))
        wait = std::min(wait, std::max(1, (int)std::lround((kEqStep - eqAge_) * 1000.f)));
    return wait == INT_MAX ? -1 : wait;
}

void Island::step_equalizer(float dt, bool playing) {
    float p = playing ? App::get().audio.peak() : 0.f;
    peak_ += (p - peak_) * std::min(1.f, dt * (p > peak_ ? 30.f : 8.f));
    // Adaptive gain: quiet sources (low app volume) still drive the bars across their full range.
    peakMax_ = std::max({peak_, peakMax_ * std::exp(-dt * 0.35f), 0.02f});
    float level = std::clamp(peak_ / peakMax_, 0.f, 1.f);
    float amp = playing ? 0.35f + 0.65f * level : 0.f;
    eqPhase_ += dt;
    static const float freq[5] = {7.3f, 9.1f, 5.7f, 8.3f, 6.1f};
    eqMoving_ = false;
    for (int i = 0; i < 5; ++i) {
        float wave = 0.3f + 0.7f * std::fabs(std::sin(eqPhase_ * freq[i] + i * 1.3f));
        float target = playing ? std::clamp(0.15f + amp * 0.85f * wave, 0.15f, 1.f) : 0.15f;
        eq_[i] += (target - eq_[i]) * std::min(1.f, dt * 16.f);
        if (std::fabs(target - eq_[i]) > 0.004f) eqMoving_ = true;
    }
}

bool Island::tick(float dt) {
    auto& app = App::get();
    ULONGLONG now = GetTickCount64();

    // hover expand / collapse
    bool wantsHoverExpand = settings().islandHover && hovering_ && !expanded_ && !shelfOpen_ &&
                            (view_ == View::Music || view_ == View::Lyrics || view_ == View::Idle || view_ == View::Timer) &&
                            app.media.flags().hasSession;
    if (wantsHoverExpand && now - hoverSince_ > 140) expand(true);
    if (expanded_ && !hovering_ && !scrubbing_ && now > leaveSince_ + 380) expand(false);
    if (shelfOpen_ && !hovering_ && !dragOver_ && now > leaveSince_ + 700) {
        shelfOpen_ = false;
        set_view(resolve_view());
    }

    View want = resolve_view();
    if (want != view_) set_view(want);

    // lyrics
    int li = -1;
    if (view_ == View::Lyrics || view_ == View::LyricsFull) {
        current_lyric(&li);
        if (li != lastLyricIndex_) {
            lastLyricIndex_ = li;
            lyricShift_.snap(1.f);
            lyricShift_.set(0.f);
            invalidate();
        }
    }

    // countdown text
    if (view_ == View::Timer) {
        int key = (app.timer_remaining_ms() + 999) / 1000 * 2 + (app.timer.paused ? 1 : 0);
        if (key != timerKey_) {
            timerKey_ = key;
            invalidate();
        }
    }

    // equalizer: its own 30 fps rhythm, however often the loop runs for other reasons
    const bool playing = app.media.flags().playing;
    eqAge_ += dt;
    if (!eq_visible()) {
        eqAge_ = std::min(eqAge_, kEqStep);
    } else if ((playing || eqMoving_) && eqAge_ >= kEqStep - 0.002f) {
        step_equalizer(std::min(eqAge_, 0.1f), playing);
        eqAge_ = 0;
        if (!eqOverlay_) invalidate();
    }

    bool moving = W_.step(dt);
    moving |= H_.step(dt);
    moving |= R_.step(dt);
    moving |= content_.step(dt);
    const bool reshaping = moving;
    moving |= lyricShift_.step(dt);
    moving |= accentT_.step(dt);
    moving |= hover_.step(dt);
    if (!moving) {
        update_window(); // shrink when settled
        if (glassHeld_ && is_compact(view_)) {
            gfx::Backdrop::get().release();
            glassHeld_ = false;
        }
    }
    apply_hit_region();
    set_eq_overlay(!reshaping && (view_ == View::Music || view_ == View::Lyrics));
    if (eqOverlay_) update_eq_overlay();
    return moving;
}

void Island::draw_shape(Canvas& c, D2D1_RECT_F r, float radius) {
    auto theme = settings().islandTheme;
    auto style = settings().islandStyle;
    bool expandedish = !is_compact(view_);
    // soft shadow
    if (expandedish) {
        for (int i = 3; i >= 1; --i) {
            float g = i * 4.f;
            c.fill_rrect(D2D1::RectF(r.left - g * 0.5f, r.top + g * 0.6f, r.right + g * 0.5f, r.bottom + g), radius + g * 0.5f,
                         black(0.07f));
        }
    }
    if (style == IslandStyle::Island) {
        if (theme == IslandTheme::Frosted && expandedish && glassHeld_) {
            c.glass(r, radius, theme::frosted_island_glass());
        } else if (theme == IslandTheme::Gradient) {
            c.fill_rrect_gradient(r, radius, rgba(0x6A4CF0), rgba(0x2F7BEA), true);
            c.fill_rrect(r, radius, black(0.18f));
        } else if (theme == IslandTheme::Frosted) {
            c.fill_rrect(r, radius, rgba(0x2A2A30, 0.92f));
        } else {
            c.fill_rrect(r, radius, rgba(0x000000));
        }
        c.stroke_rrect(inset(r, 0.5f, 0.5f), radius, white(theme == IslandTheme::Black ? 0.09f : 0.16f), 1.f);
        return;
    }
    // Notch / Tab: flush with the top edge, concave shoulders.
    float f = style == IslandStyle::Notch ? std::min(12.f, radius) : 7.f;
    float br = style == IslandStyle::Notch ? radius : std::min(radius, 12.f);
    br = std::min(br, rh(r));
    ComPtr<ID2D1PathGeometry> geo;
    gfx::G().d2dFactory->CreatePathGeometry(&geo);
    ComPtr<ID2D1GeometrySink> s;
    geo->Open(&s);
    float x0 = r.left, x1 = r.right, y0 = r.top - 1, y1 = r.bottom;
    s->BeginFigure(D2D1::Point2F(x0 - f, y0), D2D1_FIGURE_BEGIN_FILLED);
    s->AddArc(D2D1::ArcSegment(D2D1::Point2F(x0, y0 + f), D2D1::SizeF(f, f), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->AddLine(D2D1::Point2F(x0, y1 - br));
    s->AddArc(D2D1::ArcSegment(D2D1::Point2F(x0 + br, y1), D2D1::SizeF(br, br), 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->AddLine(D2D1::Point2F(x1 - br, y1));
    s->AddArc(D2D1::ArcSegment(D2D1::Point2F(x1, y1 - br), D2D1::SizeF(br, br), 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->AddLine(D2D1::Point2F(x1, y0 + f));
    s->AddArc(D2D1::ArcSegment(D2D1::Point2F(x1 + f, y0), D2D1::SizeF(f, f), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->EndFigure(D2D1_FIGURE_END_CLOSED);
    s->Close();
    if (theme == IslandTheme::Gradient) {
        // gradient brush over the geometry
        D2D1_GRADIENT_STOP stops[2] = {{0.f, rgba(0x5A44D8, c.opacity())}, {1.f, rgba(0x2868D0, c.opacity())}};
        ComPtr<ID2D1GradientStopCollection> coll;
        c.dc()->CreateGradientStopCollection(stops, 2, &coll);
        ComPtr<ID2D1LinearGradientBrush> gb;
        c.dc()->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.left, 0), D2D1::Point2F(r.right, 0)),
                                          coll.Get(), &gb);
        c.glass_flush();
        c.dc()->FillGeometry(geo.Get(), gb.Get());
    } else {
        c.fill_geometry(geo.Get(), theme == IslandTheme::Frosted ? rgba(0x2A2A30, 0.95f) : rgba(0x000000));
    }
}

// Equalizer geometry (DIPs, unscaled island).
constexpr float kEqBar = 2.6f, kEqGap = 2.2f, kEqRight = 14.f, kEqHeight = 0.42f;

bool Island::create_eq_overlay() {
    if (eqBars_[0].visual) return true;
    auto& dev = gfx::G().dcomp;
    for (auto& b : eqBars_) {
        if (FAILED(dev->CreateVisual(&b.visual)) || FAILED(dev->CreateRectangleClip(&b.clip)) ||
            FAILED(visual_->AddVisual(b.visual.Get(), TRUE, nullptr))) {
            b.visual.Reset();
            return false;
        }
        b.visual->SetBorderMode(DCOMPOSITION_BORDER_MODE_SOFT); // smooth round ends
        b.visual->SetClip(b.clip.Get());
    }
    return true;
}

void Island::set_eq_overlay(bool on) {
    if (on == eqOverlay_ || (on && !create_eq_overlay())) return;
    eqOverlay_ = on;
    eqLook_ = {};
    if (!on) {
        eqFill_.Reset();
        for (auto& b : eqBars_) b.visual->SetContent(nullptr);
    }
    invalidate(); // paint_eq() stops / takes over in the same commit
}

void Island::update_eq_overlay() {
    D2D1_RECT_F r = shape_rect();
    EqLook n;
    n.unit = scale_factor() * scale_;
    n.right = r.right * scale_ - kEqRight * n.unit;
    n.mid = (r.top + r.bottom) / 2 * scale_;
    n.height = rh(r) * kEqHeight * scale_;
    n.color = accent();
    for (int i = 0; i < 5; ++i) n.bars[i] = std::max(kEqBar * n.unit, n.height * eq_[i]);
    if (n == eqLook_) return;

    // One pixel of slack around the bar keeps the clip, not the bitmap edge, in charge of the outline.
    const float bw = kEqBar * n.unit, half = std::ceil(n.height / 2) + 1.f;
    if (!eqFill_ || n.height != eqLook_.height || n.unit != eqLook_.unit || memcmp(&n.color, &eqLook_.color, sizeof(n.color))) {
        eqFill_.Reset();
        POINT off{};
        ComPtr<ID2D1DeviceContext> dc;
        if (FAILED(gfx::G().dcomp->CreateSurface((UINT)std::ceil(bw) + 2, (UINT)(2 * half), DXGI_FORMAT_B8G8R8A8_UNORM,
                                                 DXGI_ALPHA_MODE_PREMULTIPLIED, &eqFill_)) ||
            FAILED(eqFill_->BeginDraw(nullptr, IID_PPV_ARGS(&dc), &off))) {
            eqFill_.Reset();
            return;
        }
        D2D1_RECT_F all = D2D1::RectF((float)off.x, (float)off.y, off.x + std::ceil(bw) + 2, off.y + 2 * half);
        dc->SetDpi(96.f, 96.f);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->PushAxisAlignedClip(all, D2D1_ANTIALIAS_MODE_ALIASED);
        dc->Clear(n.color);
        dc->PopAxisAlignedClip();
        if (FAILED(eqFill_->EndDraw())) return;
        for (auto& b : eqBars_) b.visual->SetContent(eqFill_.Get());
    }
    eqLook_ = n;
    float x = n.right - (5 * kEqBar + 4 * kEqGap) * n.unit;
    for (int i = 0; i < 5; ++i) {
        auto& b = eqBars_[i];
        b.visual->SetOffsetX(x - 1.f);
        b.visual->SetOffsetY(n.mid - half);
        b.clip->SetLeft(1.f);
        b.clip->SetRight(1.f + bw);
        b.clip->SetTop(half - n.bars[i] / 2);
        b.clip->SetBottom(half + n.bars[i] / 2);
        const float rad = bw / 2;
        b.clip->SetTopLeftRadiusX(rad);
        b.clip->SetTopLeftRadiusY(rad);
        b.clip->SetTopRightRadiusX(rad);
        b.clip->SetTopRightRadiusY(rad);
        b.clip->SetBottomLeftRadiusX(rad);
        b.clip->SetBottomLeftRadiusY(rad);
        b.clip->SetBottomRightRadiusX(rad);
        b.clip->SetBottomRightRadiusY(rad);
        x += (kEqBar + kEqGap) * n.unit;
    }
    request_commit();
}

void Island::paint_eq(Canvas& c, D2D1_POINT_2F rc, float height, float a) {
    if (eqOverlay_ && !snapshot_) return;
    D2D1_COLOR_F col = with_alpha(accent(), a);
    float bw = kEqBar, gap = kEqGap;
    float total = 5 * bw + 4 * gap;
    float x = rc.x - total;
    for (int i = 0; i < 5; ++i) {
        float h = std::max(bw, height * eq_[i]);
        c.fill_rrect(D2D1::RectF(x, rc.y - h / 2, x + bw, rc.y + h / 2), bw / 2, col);
        x += bw + gap;
    }
}

void Island::paint_compact(Canvas& c, D2D1_RECT_F r, View v, float a) {
    auto& app = App::get();
    float h = rh(r);
    float cy = r.top + h / 2;
    float artS = h - 12;
    auto art = [&](float x) {
        D2D1_RECT_F ar = D2D1::RectF(x, cy - artS / 2, x + artS, cy + artS / 2);
        if (art_) c.bitmap(art_.Get(), ar, 6.f, a);
        else {
            c.fill_rrect(ar, 6.f, white(0.15f * a));
            c.icon(icon::music_note_2, D2D1::Point2F(x + artS / 2, cy), artS * 0.55f, white(0.8f * a), true);
        }
    };
    switch (v) {
    case View::Idle: break;
    case View::Music:
        art(r.left + 8);
        paint_eq(c, D2D1::Point2F(r.right - kEqRight, cy), h * kEqHeight, a);
        break;
    case View::Lyrics: {
        art(r.left + 8);
        paint_eq(c, D2D1::Point2F(r.right - kEqRight, cy), h * kEqHeight, a);
        float shift = lyricShift_.value();
        c.push_clip(D2D1::RectF(r.left + 14 + artS, r.top, r.right - 36, r.bottom));
        c.text(current_lyric(), D2D1::RectF(r.left + 14 + artS, r.top + shift * 10, r.right - 36, r.bottom + shift * 10),
               ts(12.5f, gfx::Weight::Medium, white((1.f - shift) * a), HAlign::Center));
        c.pop_clip();
        break;
    }
    case View::Volume: {
        float vol = osdMuted_ ? 0.f : osdVolume_;
        const icon::Glyph& g = vol <= 0.001f ? icon::speaker_mute : vol < 0.34f ? icon::speaker_0 : vol < 0.67f ? icon::speaker_1 : icon::speaker_2;
        c.icon(g, D2D1::Point2F(r.left + 22, cy), 15, white(a), true);
        float x0 = r.left + 42, x1 = r.right - 18;
        float segGap = 3.f;
        float segW = (x1 - x0 - 15 * segGap) / 16.f;
        int lit = (int)std::lround(vol * 16);
        hits_.add(kIVolume, D2D1::RectF(x0, r.top, x1, r.bottom));
        for (int i = 0; i < 16; ++i) {
            float x = x0 + i * (segW + segGap);
            c.fill_rrect(D2D1::RectF(x, cy - 4, x + segW, cy + 4), 2.2f, i < lit ? white(a) : rgba(0x3A3A3C, a));
        }
        break;
    }
    case View::Battery: {
        D2D1_COLOR_F col = batLow_ ? theme::red() : theme::green();
        std::wstring label = batLow_ ? T(S::LowBattery) : (batCharging_ ? T(S::Charging) : T(S::OnBattery));
        c.text(label, D2D1::RectF(r.left + 16, r.top, r.right - 90, r.bottom), ts(12.5f, gfx::Weight::SemiBold, with_alpha(col, a)));
        TextStyle pt = ts(12.5f, gfx::Weight::SemiBold, with_alpha(col, a), HAlign::Trailing);
        pt.tabular = true;
        c.text(std::to_wstring(batPercent_) + L"%", D2D1::RectF(r.left, r.top, r.right - 50, r.bottom), pt);
        D2D1_RECT_F body = D2D1::RectF(r.right - 44, cy - 6.5f, r.right - 18, cy + 6.5f);
        c.stroke_rrect(body, 3.5f, with_alpha(col, 0.6f * a), 1.3f);
        c.fill_rrect(D2D1::RectF(body.right + 1.5f, cy - 2.5f, body.right + 3, cy + 2.5f), 1, with_alpha(col, 0.6f * a));
        c.fill_rrect(D2D1::RectF(body.left + 2, body.top + 2, body.left + 2 + 22 * clamp01(batPercent_ / 100.f), body.bottom - 2), 2, with_alpha(col, a));
        if (batCharging_) c.icon(icon::battery_charge, D2D1::Point2F((body.left + body.right) / 2, cy), 11, black(0.8f * a), true);
        break;
    }
    case View::Timer: {
        D2D1_COLOR_F col = app.timer.paused ? theme::text2() : theme::orange();
        c.icon(icon::timer, D2D1::Point2F(r.left + 20, cy), 15, with_alpha(col, a), true);
        TextStyle tt = ts(14, gfx::Weight::SemiBold, with_alpha(col, a), HAlign::Trailing);
        tt.tabular = true;
        c.text(format_duration(app.timer_remaining_ms() + 999), D2D1::RectF(r.left, r.top, r.right - 16, r.bottom), tt);
        break;
    }
    default: break;
    }
}

void Island::paint_player(Canvas& c, D2D1_RECT_F r, float a) {
    auto& app = App::get();
    auto mi = app.media.info();
    float L = r.left, T0 = r.top;
    D2D1_RECT_F ar = D2D1::RectF(L + 18, T0 + 18, L + 70, T0 + 70);
    if (art_) c.bitmap(art_.Get(), ar, 12.f, a);
    else {
        c.fill_rrect(ar, 12.f, white(0.12f * a));
        c.icon(icon::music_note_2, D2D1::Point2F((ar.left + ar.right) / 2, (ar.top + ar.bottom) / 2), 24, white(0.7f * a), true);
    }
    std::wstring title = mi.hasSession && !mi.title.empty() ? mi.title : T(S::NotPlaying);
    c.text(title, D2D1::RectF(ar.right + 12, T0 + 22, r.right - 54, T0 + 42), ts(15, gfx::Weight::SemiBold, white(a)));
    c.text(mi.artist, D2D1::RectF(ar.right + 12, T0 + 42, r.right - 54, T0 + 60), ts(12.5f, gfx::Weight::Regular, white(0.6f * a)));
    paint_eq(c, D2D1::Point2F(r.right - 20, T0 + 36), 18, a);

    // progress
    int pos = app.media.live_position_ms();
    int dur = mi.durationMs;
    float py = T0 + 96;
    TextStyle tl = ts(11, gfx::Weight::Medium, white(0.55f * a));
    tl.tabular = true;
    c.text(format_duration(pos), D2D1::RectF(L + 18, py - 8, L + 60, py + 8), tl);
    TextStyle tr = tl;
    tr.h = HAlign::Trailing;
    c.text(format_duration(-(std::max(0, dur - pos))), D2D1::RectF(r.right - 64, py - 8, r.right - 18, py + 8), tr);
    progressRect_ = D2D1::RectF(L + 62, py - 3, r.right - 66, py + 3);
    hits_.add(kIProgress, inset(progressRect_, 0, -8));
    float frac = dur > 0 ? clamp01((float)pos / dur) : 0.f;
    bool hotP = hot_ == kIProgress || scrubbing_;
    D2D1_RECT_F pr = hotP ? inset(progressRect_, 0, -1.5f) : progressRect_;
    c.fill_rrect(pr, rh(pr) / 2, rgba(0x3A3A3C, a));
    c.fill_rrect(D2D1::RectF(pr.left, pr.top, pr.left + std::max(rh(pr), rw(pr) * frac), pr.bottom), rh(pr) / 2, white(a));

    // controls
    float cy = T0 + 140;
    float mid = (r.left + r.right) / 2;
    struct B { int id; const icon::Glyph* g; float x; float s; bool filled; float alpha; };
    B bs[] = {{kIShelfBtn, &icon::tray_item_add, L + 32, 18, false, 0.6f},
              {kIPrev, &icon::previous, mid - 62, 22, true, 1.f},
              {kIPlay, mi.playing ? &icon::pause : &icon::play, mid, 28, true, 1.f},
              {kINext, &icon::next, mid + 62, 22, true, 1.f},
              {kILyrics, &icon::text_quote, r.right - 32, 18, app.lyricsMode, app.lyricsMode ? 1.f : 0.6f}};
    for (auto& b : bs) {
        D2D1_POINT_2F p = D2D1::Point2F(b.x, cy);
        hits_.add(b.id, D2D1::RectF(p.x - 20, p.y - 18, p.x + 20, p.y + 18));
        float hv = hover_.get(b.id).value();
        hover_.get(b.id).set(hot_ == b.id ? 1.f : 0.f);
        if (hv > 0.01f) c.fill_circle(p, 19, white(0.12f * hv * a));
        c.icon(*b.g, p, b.s, white(b.alpha * a), b.filled);
    }
}

void Island::paint_lyrics_full(Canvas& c, D2D1_RECT_F r, float a) {
    auto& app = App::get();
    auto mi = app.media.info();
    D2D1_RECT_F ar = D2D1::RectF(r.left + 18, r.top + 16, r.left + 50, r.top + 48);
    if (art_) c.bitmap(art_.Get(), ar, 8.f, a);
    else c.fill_rrect(ar, 8.f, white(0.12f * a));
    c.text(mi.title, D2D1::RectF(ar.right + 10, r.top + 16, r.right - 90, r.top + 32), ts(13, gfx::Weight::SemiBold, white(a)));
    c.text(mi.artist, D2D1::RectF(ar.right + 10, r.top + 32, r.right - 90, r.top + 48), ts(11.5f, gfx::Weight::Regular, white(0.55f * a)));
    struct B { int id; const icon::Glyph* g; float x; };
    B bs[] = {{kIPlay, mi.playing ? &icon::pause : &icon::play, r.right - 64}, {kIBackToPlayer, &icon::music_note_2, r.right - 30}};
    for (auto& b : bs) {
        D2D1_POINT_2F p = D2D1::Point2F(b.x, r.top + 32);
        hits_.add(b.id, D2D1::RectF(p.x - 15, p.y - 15, p.x + 15, p.y + 15));
        float hv = hover_.get(b.id).value();
        hover_.get(b.id).set(hot_ == b.id ? 1.f : 0.f);
        c.fill_circle(p, 14, white((0.10f + 0.10f * hv) * a));
        c.icon(*b.g, p, 14, white(a), true);
    }
    auto ly = app.lyrics;
    D2D1_RECT_F body = D2D1::RectF(r.left + 20, r.top + 60, r.right - 20, r.bottom - 12);
    c.push_clip(body);
    if (!ly || ly->lines.empty()) {
        c.text(app.lyricsLoading ? T(S::LoadingLyrics) : T(S::NoLyrics), body, ts(14, gfx::Weight::SemiBold, white(0.5f * a)));
    } else if (!ly->synced) {
        std::wstring all;
        for (size_t i = 0; i < ly->lines.size() && i < 4; ++i) all += ly->lines[i].text + L"\n";
        TextStyle st = ts(14, gfx::Weight::SemiBold, white(0.8f * a), HAlign::Leading, VAlign::Top);
        st.wrap = true;
        c.text(all, body, st);
    } else {
        int idx = -1;
        current_lyric(&idx);
        float shift = lyricShift_.value() * 34.f;
        auto line = [&](int i) -> std::wstring {
            if (i < 0 || i >= (int)ly->lines.size()) return L"";
            return ly->lines[(size_t)i].text.empty() ? L"♪" : ly->lines[(size_t)i].text;
        };
        TextStyle prev = ts(14, gfx::Weight::SemiBold, white(0.30f * a), HAlign::Leading, VAlign::Top);
        prev.wrap = true;
        TextStyle cur = ts(18, gfx::Weight::Bold, white(a), HAlign::Leading, VAlign::Top);
        cur.wrap = true;
        TextStyle next = ts(14, gfx::Weight::SemiBold, white(0.42f * a), HAlign::Leading, VAlign::Top);
        next.wrap = true;
        float y = body.top + shift;
        if (shift > 1.f) c.text(line(idx - 1), D2D1::RectF(body.left, y - 30, body.right, y), prev);
        std::wstring cl = line(idx < 0 ? 0 : idx);
        D2D1_SIZE_F cs = c.measure(cl, cur, rw(body));
        c.text(cl, D2D1::RectF(body.left, y, body.right, y + cs.height + 2), cur);
        c.text(line((idx < 0 ? 0 : idx) + 1), D2D1::RectF(body.left, y + cs.height + 6, body.right, y + cs.height + 50), next);
    }
    c.pop_clip();
}

void Island::paint_shelf(Canvas& c, D2D1_RECT_F r, float a) {
    auto& items = App::get().shelf.items();
    c.icon(icon::folder, D2D1::Point2F(r.left + 26, r.top + 26), 16, white(a), true);
    std::wstring title = T(S::FileShelf);
    if (!items.empty()) title += L"  ·  " + std::to_wstring(items.size());
    c.text(title, D2D1::RectF(r.left + 42, r.top + 14, r.right - 100, r.top + 38), ts(13.5f, gfx::Weight::SemiBold, white(a)));
    if (!items.empty()) {
        D2D1_RECT_F cb = D2D1::RectF(r.right - 92, r.top + 13, r.right - 16, r.top + 39);
        hits_.add(kIClearShelf, cb);
        float hv = hover_.get(kIClearShelf).value();
        hover_.get(kIClearShelf).set(hot_ == kIClearShelf ? 1.f : 0.f);
        c.fill_rrect(cb, 13, white((0.12f + 0.10f * hv) * a));
        c.text(T(S::ClearShelf), cb, ts(12, gfx::Weight::SemiBold, white(a), HAlign::Center));
    }
    D2D1_RECT_F area = D2D1::RectF(r.left + 14, r.top + 50, r.right - 14, r.bottom - 12);
    if (items.empty() || dragOver_) {
        D2D1_COLOR_F col = dragOver_ ? with_alpha(theme::blue(), a) : white(0.25f * a);
        static ComPtr<ID2D1StrokeStyle> dash;
        if (!dash) {
            float d[] = {4.f, 3.f};
            gfx::G().d2dFactory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                               D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_CUSTOM),
                                                   d, 2, &dash);
        }
        if (dragOver_) c.fill_rrect(area, 16, with_alpha(theme::blue(), 0.12f * a));
        c.glass_flush();
        c.dc()->DrawRoundedRectangle(D2D1::RoundedRect(area, 16, 16), c.brush(col), 1.6f, dash.Get());
        if (items.empty() || dragOver_)
            c.text(T(S::DropFilesHere), area, ts(13, gfx::Weight::Medium, white(0.7f * a), HAlign::Center));
        if (!dragOver_) return;
        if (items.empty()) return;
    }
    if (dragOver_) return;
    float cellW = rw(area) / 5.f;
    for (size_t i = 0; i < items.size() && i < 15; ++i) {
        auto& it = items[i];
        if (it.pendingThumb) {
            it.thumb = gfx::make_bitmap(it.pendingThumb.Get());
            it.pendingThumb.Reset();
        }
        int col = (int)(i % 5), row = (int)(i / 5);
        D2D1_RECT_F cell = D2D1::RectF(area.left + col * cellW, area.top + row * 86.f, area.left + (col + 1) * cellW, area.top + row * 86.f + 82);
        int id = kIShelfItemBase + (int)i;
        hits_.add(id, cell);
        float hv = hover_.get(id).value();
        hover_.get(id).set(hot_ == id ? 1.f : 0.f);
        if (hv > 0.01f) c.fill_rrect(inset(cell, 3, 0), 12, white(0.10f * hv * a));
        D2D1_RECT_F th = D2D1::RectF((cell.left + cell.right) / 2 - 22, cell.top + 8, (cell.left + cell.right) / 2 + 22, cell.top + 52);
        if (it.thumb) c.bitmap(it.thumb.Get(), th, 6.f, a);
        else c.icon(icon::document, D2D1::Point2F((th.left + th.right) / 2, (th.top + th.bottom) / 2), 30, white(0.8f * a));
        c.text(it.name, D2D1::RectF(cell.left + 4, cell.top + 56, cell.right - 4, cell.top + 74), ts(10.5f, gfx::Weight::Medium, white(0.85f * a), HAlign::Center));
    }
}

void Island::paint_timer_done(Canvas& c, D2D1_RECT_F r, float a) {
    float pulse = 0.5f + 0.5f * std::sin(GetTickCount64() / 180.f);
    D2D1_POINT_2F ic = D2D1::Point2F(r.left + 46, r.top + rh(r) / 2);
    c.fill_circle(ic, 26, with_alpha(theme::orange(), (0.25f + 0.2f * pulse) * a));
    c.icon(icon::timer, ic, 24, with_alpha(theme::orange(), a), true);
    c.text(T(S::Timer), D2D1::RectF(r.left + 84, r.top + 22, r.right - 100, r.top + 42), ts(12, gfx::Weight::Medium, white(0.6f * a)));
    c.text(T(S::TimerDone), D2D1::RectF(r.left + 84, r.top + 40, r.right - 100, r.top + 66), ts(17, gfx::Weight::Bold, white(a)));
    D2D1_RECT_F ok = D2D1::RectF(r.right - 90, r.top + rh(r) / 2 - 17, r.right - 20, r.top + rh(r) / 2 + 17);
    hits_.add(kITimerOk, ok);
    c.fill_rrect(ok, 17, with_alpha(theme::orange(), a));
    c.text(T(S::Done), ok, ts(13, gfx::Weight::SemiBold, black(0.85f * a), HAlign::Center));
}

void Island::paint(Canvas& c) {
    hits_.clear();

    // exact lyric width
    if (view_ == View::Lyrics) {
        D2D1_SIZE_F s = view_size(View::Lyrics, &c);
        if (std::fabs(s.width - W_.target()) > 1.f) W_.set(s.width, springs::snappy);
    }
    D2D1_RECT_F r = shape_rect();
    float radius = std::min(R_.value(), std::min(rw(r), rh(r)) / 2);
    draw_shape(c, r, radius);

    // content in base (unscaled) units
    float sf = scale_factor();
    D2D1_SIZE_F target = view_size(view_, &c);
    float progress = 1.f;
    if (!is_compact(view_)) {
        float pw = clamp01(W_.value() / std::max(1.f, target.width));
        float ph = clamp01(H_.value() / std::max(1.f, target.height));
        progress = smoothstep(0.75f, 1.0f, std::min(pw, ph));
    }
    float a = clamp01(content_.value()) * progress;
    c.push_clip(r);
    c.push_translate(r.left, r.top);
    c.push_scale(sf, 0, 0);
    D2D1_RECT_F local = D2D1::RectF(0, 0, rw(r) / sf, rh(r) / sf);
    if (is_compact(view_)) {
        paint_compact(c, local, view_, a);
    } else {
        // Lay out against the target size so content doesn't reflow while the shape springs.
        D2D1_RECT_F full = D2D1::RectF((rw(r) / sf - target.width / sf) / 2, 0, (rw(r) / sf + target.width / sf) / 2, target.height / sf);
        switch (view_) {
        case View::Player: paint_player(c, full, a); break;
        case View::LyricsFull: paint_lyrics_full(c, full, a); break;
        case View::Shelf: paint_shelf(c, full, a); break;
        case View::TimerDone: paint_timer_done(c, full, a); break;
        default: break;
        }
    }
    c.pop_transform();
    c.pop_transform();
    c.pop_clip();
}

// ---------------------------------------------------------------------------------- input
static D2D1_POINT_2F to_local(const D2D1_RECT_F& r, float sf, float x, float y) {
    return D2D1::Point2F((x - r.left) / sf, (y - r.top) / sf);
}

void Island::on_mouse_move(float x, float y) {
    D2D1_RECT_F r = shape_rect();
    bool inside = contains(inset(r, -6, -6), x, y);
    if (inside && !hovering_) hoverSince_ = GetTickCount64();
    if (!inside && hovering_) leaveSince_ = GetTickCount64();
    hovering_ = inside;
    float sf = scale_factor();
    D2D1_POINT_2F p = to_local(r, sf, x, y);
    if (scrubbing_) {
        invalidate();
        return;
    }
    if (pressedShelf_ >= 0 && (GetKeyState(VK_LBUTTON) & 0x8000)) {
        if (std::fabs(p.x - pressPos_.x) + std::fabs(p.y - pressPos_.y) > 5) {
            auto& items = App::get().shelf.items();
            if ((size_t)pressedShelf_ < items.size()) {
                std::vector<std::wstring> paths{items[(size_t)pressedShelf_].path};
                pressedShelf_ = -1;
                ReleaseCapture();
                DWORD eff = sys::drag_files_out(hwnd_, paths);
                if (eff == DROPEFFECT_MOVE) App::get().shelf.prune_missing();
            }
            return;
        }
    }
    int h = hits_.at(p.x, p.y);
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
    App::get().wake();
}

void Island::on_mouse_leave() {
    if (hovering_) leaveSince_ = GetTickCount64();
    hovering_ = false;
    hot_ = -1;
    invalidate();
    App::get().wake();
}

void Island::on_mouse_down(float x, float y, int button) {
    auto& app = App::get();
    D2D1_RECT_F r = shape_rect();
    float sf = scale_factor();
    D2D1_POINT_2F p = to_local(r, sf, x, y);
    int id = hits_.at(p.x, p.y);
    if (button == 1) {
        if (id >= kIShelfItemBase && id < kIShelfItemBase + 50) app.shelf.remove((size_t)(id - kIShelfItemBase));
        return;
    }
    switch (id) {
    case kIPrev: app.media.previous(); return;
    case kIPlay: app.media.play_pause(); invalidate(); return;
    case kINext: app.media.next(); return;
    case kILyrics:
    case kIBackToPlayer:
        app.lyricsMode = !app.lyricsMode;
        if (app.lyricsMode) app.on_lyrics_requested();
        settings().lyricsShown = app.lyricsMode; // remembered across restarts
        settings_changed();
        set_view(resolve_view());
        return;
    case kIShelfBtn: show_shelf(); return;
    case kIClearShelf: app.shelf.clear(); return;
    case kITimerOk:
        app.sounds.stop();
        doneUntil_ = 0;
        set_view(resolve_view());
        return;
    case kIProgress: scrubbing_ = true; return;
    case kIVolume: {
        float v = clamp01((p.x - 42) / std::max(1.f, rw(r) / sf - 60));
        app.audio.set_volume(v);
        show_volume(v, false);
        return;
    }
    default: break;
    }
    if (id >= kIShelfItemBase && id < kIShelfItemBase + 50) {
        pressedShelf_ = id - kIShelfItemBase;
        pressPos_ = p;
        return;
    }
    // click on compact island toggles expansion
    if (is_compact(view_) && view_ != View::Volume) {
        if (app.media.info().hasSession) expand(true);
        else show_shelf();
    }
}

void Island::on_mouse_up(float x, float y, int) {
    auto& app = App::get();
    if (scrubbing_) {
        scrubbing_ = false;
        D2D1_RECT_F r = shape_rect();
        float sf = scale_factor();
        D2D1_POINT_2F p = to_local(r, sf, x, y);
        float frac = clamp01((p.x - progressRect_.left) / std::max(1.f, rw(progressRect_)));
        auto mi = app.media.info();
        if (mi.durationMs > 0) app.media.seek((int)(frac * mi.durationMs));
        invalidate();
    }
    if (pressedShelf_ >= 0) {
        // simple click on an item: open it
        auto& items = app.shelf.items();
        if ((size_t)pressedShelf_ < items.size()) sys::open_file(items[(size_t)pressedShelf_].path);
        pressedShelf_ = -1;
    }
}

void Island::on_wheel(float, float, float delta) {
    auto& a = App::get().audio;
    float v = std::clamp(a.volume() + delta * 0.04f, 0.f, 1.f);
    a.set_volume(v);
    show_volume(v, false);
}

HCURSOR Island::cursor_at(float x, float y) {
    D2D1_RECT_F r = shape_rect();
    if (!contains(r, x, y)) return LoadCursorW(nullptr, IDC_ARROW);
    return LoadCursorW(nullptr, IDC_HAND);
}

LRESULT Island::on_message(UINT, WPARAM, LPARAM, bool& handled) {
    handled = false;
    return 0;
}

} // namespace ada::ui
