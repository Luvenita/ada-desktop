#pragma once
// Immediate-mode drawing helpers on top of a Direct2D device context.
// All coordinates are DIPs; the canvas applies the monitor scale and the DComp surface offset.
#include "lib/graphics/gfx.h"
#include "lib/graphics/glass.h"
#include "lib/graphics/icons-gen.h"

namespace ada {

inline D2D1_COLOR_F rgba(uint32_t rgb, float a = 1.f) {
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
}
inline D2D1_COLOR_F white(float a = 1.f) { return D2D1::ColorF(1, 1, 1, a); }
inline D2D1_COLOR_F black(float a = 1.f) { return D2D1::ColorF(0, 0, 0, a); }
inline D2D1_COLOR_F with_alpha(D2D1_COLOR_F c, float a) { c.a = a; return c; }
inline D2D1_COLOR_F mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}
inline D2D1_RECT_F rect_xywh(float x, float y, float w, float h) { return D2D1::RectF(x, y, x + w, y + h); }
inline D2D1_RECT_F inset(D2D1_RECT_F r, float dx, float dy) { return D2D1::RectF(r.left + dx, r.top + dy, r.right - dx, r.bottom - dy); }
inline float rw(const D2D1_RECT_F& r) { return r.right - r.left; }
inline float rh(const D2D1_RECT_F& r) { return r.bottom - r.top; }
inline bool contains(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

enum class HAlign { Leading, Center, Trailing };
enum class VAlign { Top, Center, Bottom };

struct TextStyle {
    float size = 13.f;
    gfx::Weight weight = gfx::Weight::Regular;
    D2D1_COLOR_F color = white();
    HAlign h = HAlign::Leading;
    VAlign v = VAlign::Center;
    bool wrap = false;
    bool tabular = false; // tabular figures (clock, percentages)
};

class Canvas {
public:
    Canvas(ID2D1DeviceContext* dc, float scale, D2D1_POINT_2F targetOffset, D2D1_SIZE_U sizePx, POINT screenOrigin);

    ID2D1DeviceContext* dc() const { return dc_; }
    float scale() const { return scale_; }
    float width() const { return sizePx_.width / scale_; }
    float height() const { return sizePx_.height / scale_; }

    // Local transforms (stacked). Opacity multiplies every subsequent color.
    void push_translate(float dx, float dy);
    void push_scale(float s, float cx, float cy);
    void pop_transform();
    void push_opacity(float a);
    void pop_opacity();
    float opacity() const { return opacity_; }
    void push_clip(D2D1_RECT_F r);
    void push_clip_round(D2D1_RECT_F r, float radius); // layer-based, use sparingly
    void pop_clip();

    void fill_rect(D2D1_RECT_F r, D2D1_COLOR_F c);
    void fill_rrect(D2D1_RECT_F r, float radius, D2D1_COLOR_F c);
    void fill_rrect_gradient(D2D1_RECT_F r, float radius, D2D1_COLOR_F top, D2D1_COLOR_F bottom, bool horizontal = false);
    void stroke_rrect(D2D1_RECT_F r, float radius, D2D1_COLOR_F c, float width = 1.f);
    void fill_circle(D2D1_POINT_2F c, float radius, D2D1_COLOR_F col);
    void stroke_circle(D2D1_POINT_2F c, float radius, D2D1_COLOR_F col, float width = 1.f);
    void line(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_COLOR_F c, float width = 1.f, bool round = true);
    void fill_geometry(ID2D1Geometry* g, D2D1_COLOR_F c);

    void text(std::wstring_view s, D2D1_RECT_F r, const TextStyle& st);
    // Text with soft dark outline for legibility over arbitrary wallpapers.
    void text_shadowed(std::wstring_view s, D2D1_RECT_F r, const TextStyle& st, float shadowAlpha = 0.35f);
    D2D1_SIZE_F measure(std::wstring_view s, const TextStyle& st, float maxWidth = 10000.f);
    void icon(const icon::Glyph& g, D2D1_POINT_2F center, float size, D2D1_COLOR_F c, bool filled = false);
    void icon_shadowed(const icon::Glyph& g, D2D1_POINT_2F center, float size, D2D1_COLOR_F c, bool filled = false);
    void bitmap(ID2D1Bitmap* b, D2D1_RECT_F dst, float radius = 0.f, float opacity = 1.f);

    // Liquid glass at the given DIP rect (current transform/opacity applied).
    void glass(D2D1_RECT_F r, float radius, const gfx::GlassShape& style);
    void glass_flush(); // draws queued glass shapes now (called automatically before other drawing)

    ID2D1SolidColorBrush* brush(D2D1_COLOR_F c);

private:
    D2D1_COLOR_F apply_opacity(D2D1_COLOR_F c) const { c.a *= opacity_; return c; }
    void update_transform();
    D2D1_RECT_F to_local_px(D2D1_RECT_F r) const;
    IDWriteTextLayout* layout(std::wstring_view s, const TextStyle& st, float w, float h);

    ID2D1DeviceContext* dc_;
    float scale_;
    D2D1_POINT_2F offset_;
    D2D1_SIZE_U sizePx_;
    POINT screenOrigin_;
    std::vector<D2D1_MATRIX_3X2_F> xf_;
    std::vector<float> opac_;
    float opacity_ = 1.f;
    int clipDepth_ = 0;
    std::vector<bool> clipIsLayer_;
    std::vector<gfx::GlassShape> pendingGlass_;
};

// Releases cached text layouts / brushes (call on device loss or memory pressure).
void canvas_reset_caches();

} // namespace ada
