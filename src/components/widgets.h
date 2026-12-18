#pragma once
// Small immediate-mode widget helpers shared by every surface.
#include "lib/graphics/anim.h"
#include "lib/graphics/canvas.h"
#include "components/theme.h"

namespace ada::ui {

// Interactive regions recorded while painting; queried by mouse handlers.
class HitList {
public:
    void clear() { v_.clear(); }
    void add(int id, D2D1_RECT_F r) { v_.push_back({id, r}); }
    int at(float x, float y) const {
        for (auto it = v_.rbegin(); it != v_.rend(); ++it)
            if (contains(it->r, x, y)) return it->id;
        return -1;
    }
    D2D1_RECT_F rect(int id) const {
        for (auto& h : v_)
            if (h.id == id) return h.r;
        return {};
    }
    bool empty() const { return v_.empty(); }

private:
    struct H { int id; D2D1_RECT_F r; };
    std::vector<H> v_;
};

// Per-id animated values (hover / press highlight, toggle knobs...).
class AnimMap {
public:
    Spring& get(int id, float initial = 0.f, SpringParams p = springs::quick) {
        auto it = m_.find(id);
        if (it == m_.end()) it = m_.emplace(id, Spring(initial, p)).first;
        return it->second;
    }
    bool step(float dt) {
        bool any = false;
        for (auto& [k, s] : m_) any |= s.step(dt);
        return any;
    }

private:
    std::map<int, Spring> m_;
};

// iOS style switch. `t` is the animated on-ness 0..1.
inline void draw_switch(Canvas& c, D2D1_RECT_F r, float t, D2D1_COLOR_F onColor = theme::green()) {
    float h = rh(r);
    c.fill_rrect(r, h / 2, mix(white(0.20f), onColor, t));
    float knob = h - 4.f;
    float x = lerp(r.left + 2.f, r.right - 2.f - knob, t);
    c.fill_circle(D2D1::Point2F(x + knob / 2, r.top + h / 2 + 0.5f), knob / 2 + 0.4f, black(0.18f));
    c.fill_circle(D2D1::Point2F(x + knob / 2, r.top + h / 2), knob / 2, white());
}

// Thick rounded slider (control center style): filled part white, icon at the left inside.
inline void draw_big_slider(Canvas& c, D2D1_RECT_F r, float value, const icon::Glyph* leftIcon,
                            const icon::Glyph* rightIcon) {
    float h = rh(r);
    c.fill_rrect(r, h / 2, white(0.22f));
    float w = std::max(h, rw(r) * clamp01(value));
    D2D1_RECT_F f = D2D1::RectF(r.left, r.top, r.left + w, r.bottom);
    c.fill_rrect(f, h / 2, white(0.96f));
    // glossy thumb hint at the end of the fill
    c.fill_circle(D2D1::Point2F(f.right - h / 2, r.top + h / 2), h / 2 - 2.f, white(1.f));
    if (leftIcon) c.icon(*leftIcon, D2D1::Point2F(r.left + h / 2 + 2, r.top + h / 2), h * 0.55f, rgba(0x1C1C1E, 0.85f), true);
    if (rightIcon) c.icon(*rightIcon, D2D1::Point2F(r.right + 16.f, r.top + h / 2), 16.f, white(0.9f));
}

// Thin macOS popover slider.
inline void draw_thin_slider(Canvas& c, D2D1_RECT_F r, float value) {
    float h = rh(r);
    c.fill_rrect(r, h / 2, white(0.22f));
    float w = std::max(h, rw(r) * clamp01(value));
    c.fill_rrect(D2D1::RectF(r.left, r.top, r.left + w, r.bottom), h / 2, white(0.95f));
    float kx = r.left + w - h / 2;
    float kr = h * 0.95f;
    c.fill_circle(D2D1::Point2F(kx, r.top + h / 2 + 0.8f), kr, black(0.22f));
    c.fill_circle(D2D1::Point2F(kx, r.top + h / 2), kr, white());
}

inline TextStyle ts(float size, gfx::Weight w = gfx::Weight::Regular, D2D1_COLOR_F col = white(),
                    HAlign h = HAlign::Leading, VAlign v = VAlign::Center) {
    TextStyle s;
    s.size = size;
    s.weight = w;
    s.color = col;
    s.h = h;
    s.v = v;
    return s;
}

std::wstring format_clock(const SYSTEMTIME& st, bool h24, bool withDate);
std::wstring format_duration(int ms); // m:ss

} // namespace ada::ui
