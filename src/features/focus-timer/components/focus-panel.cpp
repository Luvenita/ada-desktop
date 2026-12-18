#include "pch.h"
#include "features/focus-timer/components/focus-panel.h"
#include "app/app.h"
#include "config/settings.h"
#include "lib/windows/shell.h"

namespace ada::ui {
namespace {

enum HitId {
    kFocusPill = 1,
    kBreakPill,
    kReset,
    kPlayPause,
    kSkip,
    kMinus,
    kPlus,
};

constexpr float kCardRadius = 24.f;
constexpr float kRingStroke = 9.f;
constexpr float kRingRadius = (156.f - kRingStroke) * 0.5f;
constexpr float kPi = 3.14159265358979323846f;

struct FocusSnapshot {
    bool owned = false;
    bool running = false;
    bool pausedPartway = false;
    bool breakMode = false;
    int sessions = 0;
    int totalMs = 0;
    int remainingMs = 0;
    float progress = 0.f;
};

FocusSnapshot read_state() {
    const auto& app = App::get();
    FocusSnapshot st;
    st.owned = app.focus.owned && app.timer.active;
    st.running = app.focus_running();
    st.pausedPartway = st.owned && app.timer.paused;
    st.breakMode = app.focus.breakMode;
    st.sessions = app.focus.sessions;
    st.totalMs = app.focus_total_ms();
    st.remainingMs = st.owned ? app.timer_remaining_ms() : st.totalMs;
    st.progress = (st.owned && st.totalMs > 0)
                      ? clamp01(1.f - static_cast<float>(st.remainingMs) / static_cast<float>(st.totalMs))
                      : 0.f;
    return st;
}

std::wstring format_mmss(int ms) {
    int64_t clamped = std::max<int64_t>(0, ms);
    int totalSec = static_cast<int>((clamped + 999) / 1000);
    int mins = totalSec / 60;
    int secs = totalSec % 60;
    wchar_t buf[32]{};
    swprintf_s(buf, L"%02d:%02d", mins, secs);
    return buf;
}

void draw_arc(Canvas& c, D2D1_POINT_2F center, float radius, float progress, float strokeWidth, D2D1_COLOR_F color) {
    float p = clamp01(progress);
    if (p < 0.002f) return;
    if (p >= 0.999f) {
        c.stroke_circle(center, radius, color, strokeWidth);
        return;
    }
    auto* factory = gfx::G().d2dFactory.Get();
    if (!factory) return;

    static ComPtr<ID2D1StrokeStyle> roundCapStyle;
    if (!roundCapStyle) {
        factory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
            nullptr, 0, &roundCapStyle);
    }

    ComPtr<ID2D1PathGeometry> geo;
    if (FAILED(factory->CreatePathGeometry(&geo))) return;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink))) return;

    float sweep = p * 2.f * kPi;
    D2D1_POINT_2F start = D2D1::Point2F(center.x, center.y - radius);
    D2D1_POINT_2F end = D2D1::Point2F(center.x + radius * std::sin(sweep), center.y - radius * std::cos(sweep));

    sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT arc{};
    arc.point = end;
    arc.size = D2D1::SizeF(radius, radius);
    arc.rotationAngle = 0.f;
    arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arc.arcSize = sweep > kPi ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
    sink->AddArc(&arc);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink->Close())) return;

    c.glass_flush();
    D2D1_COLOR_F col = with_alpha(color, color.a * c.opacity());
    c.dc()->DrawGeometry(geo.Get(), c.brush(col), strokeWidth, roundCapStyle.Get());
}

void draw_circle_button(Canvas& c, HitList& hits, AnimMap& hl, int hot, int pressed, int id,
                        D2D1_POINT_2F center, float radius, D2D1_COLOR_F fill, float hoverAlpha,
                        const icon::Glyph& glyph, float iconSize, bool iconFilled,
                        float iconDx = 0.f, bool interactive = true) {
    if (interactive) {
        hits.add(id, rect_xywh(center.x - radius, center.y - radius, radius * 2.f, radius * 2.f));
    }
    auto& hs = hl.get(id);
    hs.set(interactive && hot == id ? 1.f : 0.f);
    float hv = hs.value();

    bool isPressed = interactive && pressed == id;
    if (isPressed) c.push_scale(0.94f, center.x, center.y);
    c.fill_circle(center, radius, fill);
    if (hv > 0.01f) c.fill_circle(center, radius, white(hoverAlpha * hv));
    c.icon(glyph, D2D1::Point2F(center.x + iconDx, center.y), iconSize, white(), iconFilled);
    if (isPressed) c.pop_transform();
}

} // namespace

bool FocusPanel::init() {
    SurfaceOptions o;
    o.title = L"Ada Focus";
    o.noActivate = false;
    o.usesGlass = true;
    o.layer = 2;
    return create(o);
}

void FocusPanel::place() {
    const auto& app = App::get();
    float s = app.scale();
    RECT m = app.monitor();
    int wpx = static_cast<int>(std::ceil((W_ + 2.f * pad_) * s));
    int hpx = static_cast<int>(std::ceil((H_ + 2.f * pad_) * s));
    int cardLeft = anchorX_ - static_cast<int>(W_ * s * 0.5f);
    int minLeft = m.left + static_cast<int>(8.f * s);
    int maxLeft = m.right - static_cast<int>((W_ + 8.f) * s);
    cardLeft = std::clamp(cardLeft, minLeft, std::max(minLeft, maxLeft));
    int cardTop = m.top + app.bar_height_px() + static_cast<int>(6.f * s);
    int winLeft = cardLeft - static_cast<int>(pad_ * s);
    int winTop = cardTop - static_cast<int>(pad_ * s);
    RECT r{winLeft, winTop, winLeft + wpx, winTop + hpx};
    set_rect(r);
}

void FocusPanel::open(int anchorXpx) {
    anchorX_ = anchorXpx;
    open_ = true;
    hot_ = -1;
    pressed_ = -1;
    const FocusSnapshot st = read_state();
    ring_.snap(st.progress);
    modeT_.snap(st.breakMode ? 1.f : 0.f);
    place();
    if (!shown()) appear_.snap(0.f);
    appear_.set(1.f, springs::snappy);
    show(true);
    sys::shell::force_foreground(hwnd_);
    invalidate();
}

void FocusPanel::close() {
    if (!open_) return;
    open_ = false;
    hot_ = -1;
    pressed_ = -1;
    closedAt_ = GetTickCount64();
    appear_.set(0.f, springs::quick);
    invalidate();
}

void FocusPanel::toggle(int anchorXpx) {
    if (open_) {
        close();
    } else if (closedAt_ == 0 || GetTickCount64() - closedAt_ > 250ull) {
        open(anchorXpx);
    }
}

int FocusPanel::ambient_interval_ms() const {
    return (shown() && App::get().focus_running()) ? 250 : -1;
}

bool FocusPanel::tick(float dt) {
    if (!shown()) return false;
    bool a = appear_.step(dt);
    bool r = ring_.step(dt);
    bool m = modeT_.step(dt);
    bool h = hl_.step(dt);
    if (!open_ && appear_.value() < 0.02f && !appear_.moving()) {
        hide();
        return false;
    }
    return a || r || m || h;
}

void FocusPanel::paint(Canvas& c) {
    hits_.clear();

    const FocusSnapshot st = read_state();
    ring_.set(st.progress);
    modeT_.set(st.breakMode ? 1.f : 0.f);

    const bool tr = lang_tr();
    const float a = appear_.value();
    const float mt = clamp01(modeT_.value());
    const D2D1_RECT_F card = rect_xywh(pad_, pad_, W_, H_);
    const float cx = card.left + W_ * 0.5f;
    const D2D1_COLOR_F accent = mix(theme::blue(), theme::green(), mt);

    c.push_opacity(clamp01(a));
    c.push_translate(0.f, (1.f - a) * -10.f);
    c.push_scale(0.96f + 0.04f * a, cx, card.top);

    // Card surface
    c.glass(card, kCardRadius, theme::panel_glass());
    c.stroke_rrect(card, kCardRadius, white(0.12f), 1.f);

    // Top segmented mode pills
    const float segW = 180.f;
    const float segH = 30.f;
    const float pillW = segW * 0.5f;
    const D2D1_RECT_F seg = rect_xywh(cx - segW * 0.5f, card.top + 14.f, segW, segH);
    const D2D1_RECT_F focusRect = rect_xywh(seg.left, seg.top, pillW, segH);
    const D2D1_RECT_F breakRect = rect_xywh(seg.left + pillW, seg.top, pillW, segH);
    hits_.add(kFocusPill, focusRect);
    hits_.add(kBreakPill, breakRect);

    auto& focusHl = hl_.get(kFocusPill);
    focusHl.set(hot_ == kFocusPill ? 1.f : 0.f);
    auto& breakHl = hl_.get(kBreakPill);
    breakHl.set(hot_ == kBreakPill ? 1.f : 0.f);

    c.fill_rrect(seg, segH * 0.5f, white(0.10f));
    if (focusHl.value() > 0.01f) {
        c.fill_rrect(inset(focusRect, 2.f, 2.f), (segH - 4.f) * 0.5f, white(0.10f * focusHl.value()));
    }
    if (breakHl.value() > 0.01f) {
        c.fill_rrect(inset(breakRect, 2.f, 2.f), (segH - 4.f) * 0.5f, white(0.10f * breakHl.value()));
    }

    const float thumbW = pillW - 4.f;
    const float thumbH = segH - 4.f;
    const float thumbX = lerp(seg.left + 2.f, seg.left + pillW + 2.f, mt);
    const D2D1_RECT_F thumb = rect_xywh(thumbX, seg.top + 2.f, thumbW, thumbH);
    const bool thumbPressed = (!st.breakMode && pressed_ == kFocusPill) || (st.breakMode && pressed_ == kBreakPill);
    if (thumbPressed) c.push_scale(0.94f, thumb.left + thumbW * 0.5f, thumb.top + thumbH * 0.5f);
    c.fill_rrect(thumb, thumbH * 0.5f, theme::blue());
    const float selHover = st.breakMode ? breakHl.value() : focusHl.value();
    if (selHover > 0.01f) c.fill_rrect(thumb, thumbH * 0.5f, white(0.12f * selHover));
    if (thumbPressed) c.pop_transform();

    if (pressed_ == kFocusPill) c.push_scale(0.94f, focusRect.left + pillW * 0.5f, focusRect.top + segH * 0.5f);
    c.text(tr ? L"Odak" : L"Focus", focusRect,
           ts(13.f, gfx::Weight::SemiBold, mix(theme::text(), theme::text2(), mt), HAlign::Center));
    if (pressed_ == kFocusPill) c.pop_transform();

    if (pressed_ == kBreakPill) c.push_scale(0.94f, breakRect.left + pillW * 0.5f, breakRect.top + segH * 0.5f);
    c.text(tr ? L"Mola" : L"Break", breakRect,
           ts(13.f, gfx::Weight::SemiBold, mix(theme::text2(), theme::text(), mt), HAlign::Center));
    if (pressed_ == kBreakPill) c.pop_transform();

    // Progress ring + time + caption
    const D2D1_POINT_2F ringCenter = D2D1::Point2F(cx, card.top + 136.f);
    c.stroke_circle(ringCenter, kRingRadius, white(0.12f), kRingStroke);
    draw_arc(c, ringCenter, kRingRadius, ring_.value(), kRingStroke, accent);

    TextStyle timeStyle = ts(34.f, gfx::Weight::SemiBold, theme::text(), HAlign::Center, VAlign::Center);
    timeStyle.tabular = true;
    const D2D1_RECT_F timeRect = D2D1::RectF(cx - 66.f, ringCenter.y - 29.f, cx + 66.f, ringCenter.y + 13.f);
    c.text(format_mmss(st.remainingMs), timeRect, timeStyle);

    const wchar_t* caption = nullptr;
    if (st.pausedPartway) {
        caption = tr ? L"duraklatıldı" : L"paused";
    } else if (st.breakMode) {
        caption = tr ? L"mola" : L"take a break";
    } else {
        caption = tr ? L"odaklan" : L"stay with it";
    }
    const D2D1_RECT_F capRect = D2D1::RectF(cx - 62.f, ringCenter.y + 13.f, cx + 62.f, ringCenter.y + 31.f);
    c.text(caption, capRect, ts(12.f, gfx::Weight::Regular, theme::text2(), HAlign::Center, VAlign::Center));

    // Control buttons row: reset (40) - play/pause (56) - skip (40)
    const float btnY = card.top + 256.f;
    draw_circle_button(c, hits_, hl_, hot_, pressed_, kReset, D2D1::Point2F(cx - 68.f, btnY), 20.f,
                       white(0.10f), 0.12f, icon::arrow_reset, 17.f, false);
    draw_circle_button(c, hits_, hl_, hot_, pressed_, kPlayPause, D2D1::Point2F(cx, btnY), 28.f,
                       accent, 0.15f, st.running ? icon::pause : icon::play, 22.f, true, st.running ? 0.f : 1.5f);
    draw_circle_button(c, hits_, hl_, hot_, pressed_, kSkip, D2D1::Point2F(cx + 68.f, btnY), 20.f,
                       white(0.10f), 0.12f, icon::next, 17.f, false);

    // Bottom row: 4 session dots (left) + duration stepper (right)
    const float botY = card.top + 311.f;
    const float leftX = card.left + 22.f;
    for (int i = 0; i < 4; ++i) {
        D2D1_POINT_2F dc = D2D1::Point2F(leftX + 4.f + static_cast<float>(i) * 14.f, botY);
        c.fill_circle(dc, 4.f, i < st.sessions ? white() : white(0.25f));
    }

    const bool stepperDisabled = st.running || st.pausedPartway;
    const float rightX = card.right - 22.f;
    const float plusCx = rightX - 13.f;
    const float labelW = 62.f;
    const float minusCx = plusCx - 26.f - labelW;

    if (stepperDisabled) c.push_opacity(0.4f);

    draw_circle_button(c, hits_, hl_, hot_, pressed_, kMinus, D2D1::Point2F(minusCx, botY), 13.f,
                       white(0.10f), 0.14f, icon::subtract, 13.f, false, 0.f, !stepperDisabled);

    const int mins = st.breakMode ? settings().breakMinutes : settings().focusMinutes;
    const std::wstring minsLabel = std::to_wstring(mins) + (tr ? L" dk" : L" min");
    TextStyle stepStyle = ts(12.5f, gfx::Weight::Medium, white(0.90f), HAlign::Center, VAlign::Center);
    stepStyle.tabular = true;
    c.text(minsLabel, D2D1::RectF(minusCx + 13.f, botY - 13.f, plusCx - 13.f, botY + 13.f), stepStyle);

    draw_circle_button(c, hits_, hl_, hot_, pressed_, kPlus, D2D1::Point2F(plusCx, botY), 13.f,
                       white(0.10f), 0.14f, icon::add, 13.f, false, 0.f, !stepperDisabled);

    if (stepperDisabled) c.pop_opacity();

    c.pop_transform();
    c.pop_transform();
    c.pop_opacity();
}

void FocusPanel::on_mouse_move(float x, float y) {
    int h = hits_.at(x, y);
    if (h != hot_) {
        hot_ = h;
        invalidate();
    }
}

void FocusPanel::on_mouse_leave() {
    if (hot_ != -1) {
        hot_ = -1;
        invalidate();
    }
}

void FocusPanel::on_mouse_down(float x, float y, int button) {
    if (button != 0) return;
    if (!contains(rect_xywh(pad_, pad_, W_, H_), x, y)) {
        close();
        return;
    }
    int id = hits_.at(x, y);
    if (id != pressed_) {
        pressed_ = id;
        invalidate();
    }
}

void FocusPanel::on_mouse_up(float x, float y, int button) {
    if (button != 0) return;
    int down = pressed_;
    pressed_ = -1;
    if (down < 0) return;

    int up = hits_.at(x, y);
    if (up == down) {
        auto& app = App::get();
        const FocusSnapshot st = read_state();
        const bool stepperDisabled = st.running || st.pausedPartway;
        switch (down) {
        case kFocusPill: app.focus_set_mode(false); break;
        case kBreakPill: app.focus_set_mode(true); break;
        case kReset: app.focus_reset(); break;
        case kPlayPause: app.focus_toggle(); break;
        case kSkip: app.focus_skip(); break;
        case kMinus:
            if (!stepperDisabled) app.focus_adjust(st.breakMode ? -1 : -5);
            break;
        case kPlus:
            if (!stepperDisabled) app.focus_adjust(st.breakMode ? +1 : +5);
            break;
        default: break;
        }
    }
    invalidate();
}

void FocusPanel::on_key(UINT vk, bool down) {
    if (!down) return;
    auto& app = App::get();
    if (vk == VK_SPACE) {
        app.focus_toggle();
        invalidate();
    } else if (vk == VK_ESCAPE) {
        close();
    } else if (vk == 'R') {
        app.focus_reset();
        invalidate();
    }
}

void FocusPanel::on_activate(bool active) {
    if (!active && open_ && !App::get().debugFocusPin_) close();
}

HCURSOR FocusPanel::cursor_at(float x, float y) {
    return LoadCursorW(nullptr, hits_.at(x, y) >= 0 ? IDC_HAND : IDC_ARROW);
}

} // namespace ada::ui
