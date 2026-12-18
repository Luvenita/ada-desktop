#include "pch.h"
#include "lib/graphics/canvas.h"

namespace ada {
namespace {

struct LayoutKey {
    std::wstring text;
    int size4, weight, w, h, flags;
    bool operator==(const LayoutKey& o) const {
        return size4 == o.size4 && weight == o.weight && w == o.w && h == o.h && flags == o.flags && text == o.text;
    }
};
struct LayoutKeyHash {
    size_t operator()(const LayoutKey& k) const {
        size_t h = std::hash<std::wstring>{}(k.text);
        h ^= (size_t)k.size4 * 0x9E3779B97F4A7C15ull + (size_t)k.weight * 31 + (size_t)k.w * 131 + (size_t)k.h * 7 +
             (size_t)k.flags;
        return h;
    }
};
std::unordered_map<LayoutKey, ComPtr<IDWriteTextLayout>, LayoutKeyHash> g_layouts;
ComPtr<ID2D1SolidColorBrush> g_brush;
ID2D1DeviceContext* g_brushOwner = nullptr;
ComPtr<IDWriteTypography> g_tabular;

std::wstring glyph_string(uint32_t cp) {
    std::wstring s;
    if (cp >= 0x10000) {
        cp -= 0x10000;
        s.push_back((wchar_t)(0xD800 + (cp >> 10)));
        s.push_back((wchar_t)(0xDC00 + (cp & 0x3FF)));
    } else {
        s.push_back((wchar_t)cp);
    }
    return s;
}

} // namespace

void canvas_reset_caches() {
    g_layouts.clear();
    g_brush.Reset();
    g_brushOwner = nullptr;
    g_tabular.Reset();
}

Canvas::Canvas(ID2D1DeviceContext* dc, float scale, D2D1_POINT_2F targetOffset, D2D1_SIZE_U sizePx, POINT screenOrigin)
    : dc_(dc), scale_(scale), offset_(targetOffset), sizePx_(sizePx), screenOrigin_(screenOrigin) {
    xf_.push_back(D2D1::Matrix3x2F::Identity());
    update_transform();
    dc_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    dc_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}

void Canvas::update_transform() {
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::ReinterpretBaseType(&xf_.back())[0] * D2D1::Matrix3x2F::Scale(scale_, scale_) *
                         D2D1::Matrix3x2F::Translation(offset_.x, offset_.y);
    dc_->SetTransform(m);
}

void Canvas::push_translate(float dx, float dy) {
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::Translation(dx, dy) * D2D1::Matrix3x2F::ReinterpretBaseType(&xf_.back())[0];
    xf_.push_back(m);
    update_transform();
}
void Canvas::push_scale(float s, float cx, float cy) {
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F(cx, cy)) *
                         D2D1::Matrix3x2F::ReinterpretBaseType(&xf_.back())[0];
    xf_.push_back(m);
    update_transform();
}
void Canvas::pop_transform() {
    if (xf_.size() > 1) xf_.pop_back();
    update_transform();
}
void Canvas::push_opacity(float a) {
    opac_.push_back(opacity_);
    opacity_ *= a;
}
void Canvas::pop_opacity() {
    if (!opac_.empty()) {
        opacity_ = opac_.back();
        opac_.pop_back();
    }
}

void Canvas::push_clip(D2D1_RECT_F r) {
    glass_flush();
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    clipIsLayer_.push_back(false);
}
void Canvas::push_clip_round(D2D1_RECT_F r, float radius) {
    glass_flush();
    ComPtr<ID2D1RoundedRectangleGeometry> geo;
    gfx::G().d2dFactory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(r, radius, radius), &geo);
    dc_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), geo.Get()), nullptr);
    clipIsLayer_.push_back(true);
}
void Canvas::pop_clip() {
    if (clipIsLayer_.empty()) return;
    glass_flush();
    if (clipIsLayer_.back())
        dc_->PopLayer();
    else
        dc_->PopAxisAlignedClip();
    clipIsLayer_.pop_back();
}

ID2D1SolidColorBrush* Canvas::brush(D2D1_COLOR_F c) {
    if (!g_brush || g_brushOwner != dc_) {
        g_brush.Reset();
        dc_->CreateSolidColorBrush(c, &g_brush);
        g_brushOwner = dc_;
    } else {
        g_brush->SetColor(c);
    }
    return g_brush.Get();
}

void Canvas::fill_rect(D2D1_RECT_F r, D2D1_COLOR_F c) {
    glass_flush();
    dc_->FillRectangle(r, brush(apply_opacity(c)));
}
void Canvas::fill_rrect(D2D1_RECT_F r, float radius, D2D1_COLOR_F c) {
    glass_flush();
    radius = std::min(radius, std::min(rw(r), rh(r)) * 0.5f);
    dc_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush(apply_opacity(c)));
}
void Canvas::fill_rrect_gradient(D2D1_RECT_F r, float radius, D2D1_COLOR_F a, D2D1_COLOR_F b, bool horizontal) {
    glass_flush();
    D2D1_GRADIENT_STOP stops[2] = {{0.f, apply_opacity(a)}, {1.f, apply_opacity(b)}};
    ComPtr<ID2D1GradientStopCollection> coll;
    dc_->CreateGradientStopCollection(stops, 2, &coll);
    ComPtr<ID2D1LinearGradientBrush> gb;
    D2D1_POINT_2F p0 = D2D1::Point2F(r.left, r.top);
    D2D1_POINT_2F p1 = horizontal ? D2D1::Point2F(r.right, r.top) : D2D1::Point2F(r.left, r.bottom);
    dc_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), coll.Get(), &gb);
    radius = std::min(radius, std::min(rw(r), rh(r)) * 0.5f);
    dc_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), gb.Get());
}
void Canvas::stroke_rrect(D2D1_RECT_F r, float radius, D2D1_COLOR_F c, float width) {
    glass_flush();
    radius = std::min(radius, std::min(rw(r), rh(r)) * 0.5f);
    dc_->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush(apply_opacity(c)), width);
}
void Canvas::fill_circle(D2D1_POINT_2F c, float radius, D2D1_COLOR_F col) {
    glass_flush();
    dc_->FillEllipse(D2D1::Ellipse(c, radius, radius), brush(apply_opacity(col)));
}
void Canvas::stroke_circle(D2D1_POINT_2F c, float radius, D2D1_COLOR_F col, float width) {
    glass_flush();
    dc_->DrawEllipse(D2D1::Ellipse(c, radius, radius), brush(apply_opacity(col)), width);
}
void Canvas::line(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_COLOR_F c, float width, bool round) {
    glass_flush();
    static ComPtr<ID2D1StrokeStyle> roundCap;
    if (!roundCap) {
        gfx::G().d2dFactory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0,
            &roundCap);
    }
    dc_->DrawLine(a, b, brush(apply_opacity(c)), width, round ? roundCap.Get() : nullptr);
}
void Canvas::fill_geometry(ID2D1Geometry* g, D2D1_COLOR_F c) {
    glass_flush();
    dc_->FillGeometry(g, brush(apply_opacity(c)));
}

IDWriteTextLayout* Canvas::layout(std::wstring_view s, const TextStyle& st, float w, float h) {
    LayoutKey key{std::wstring(s), (int)std::lround(st.size * 4), (int)st.weight, (int)std::lround(w),
                  (int)std::lround(h), (int)st.h | ((int)st.v << 2) | (st.wrap ? 16 : 0) | (st.tabular ? 32 : 0)};
    auto it = g_layouts.find(key);
    if (it != g_layouts.end()) return it->second.Get();
    if (g_layouts.size() > 600) g_layouts.clear();

    auto& G = gfx::G();
    ComPtr<IDWriteTextLayout> lay;
    if (FAILED(G.dw->CreateTextLayout(s.data(), (UINT32)s.size(), gfx::text_format(st.size, st.weight), w, h, &lay)))
        return nullptr;
    lay->SetTextAlignment(st.h == HAlign::Leading    ? DWRITE_TEXT_ALIGNMENT_LEADING
                          : st.h == HAlign::Center   ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                     : DWRITE_TEXT_ALIGNMENT_TRAILING);
    lay->SetParagraphAlignment(st.v == VAlign::Top      ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                               : st.v == VAlign::Center ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                                                        : DWRITE_PARAGRAPH_ALIGNMENT_FAR);
    lay->SetWordWrapping(st.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!st.wrap) {
        static ComPtr<IDWriteInlineObject> ellipsis;
        if (!ellipsis) G.dw->CreateEllipsisTrimmingSign(gfx::text_format(st.size, st.weight), &ellipsis);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        lay->SetTrimming(&trim, ellipsis.Get());
    }
    if (st.tabular) {
        if (!g_tabular) {
            G.dw->CreateTypography(&g_tabular);
            g_tabular->AddFontFeature(DWRITE_FONT_FEATURE{DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
        }
        lay->SetTypography(g_tabular.Get(), DWRITE_TEXT_RANGE{0, (UINT32)s.size()});
    }
    auto* raw = lay.Get();
    g_layouts.emplace(std::move(key), std::move(lay));
    return raw;
}

void Canvas::text(std::wstring_view s, D2D1_RECT_F r, const TextStyle& st) {
    if (s.empty()) return;
    glass_flush();
    auto* lay = layout(s, st, std::max(1.f, rw(r)), std::max(1.f, rh(r)));
    if (!lay) return;
    dc_->DrawTextLayout(D2D1::Point2F(r.left, r.top), lay, brush(apply_opacity(st.color)),
                        D2D1_DRAW_TEXT_OPTIONS_NONE);
}

void Canvas::text_shadowed(std::wstring_view s, D2D1_RECT_F r, const TextStyle& st, float shadowAlpha) {
    TextStyle sh = st;
    sh.color = black(shadowAlpha * st.color.a);
    text(s, D2D1::RectF(r.left, r.top + 0.75f, r.right, r.bottom + 0.75f), sh);
    text(s, r, st);
}

D2D1_SIZE_F Canvas::measure(std::wstring_view s, const TextStyle& st, float maxWidth) {
    if (s.empty()) return {0, 0};
    TextStyle m = st;
    m.h = HAlign::Leading;
    m.v = VAlign::Top;
    auto* lay = layout(s, m, maxWidth, 1000.f);
    if (!lay) return {0, 0};
    DWRITE_TEXT_METRICS tm{};
    lay->GetMetrics(&tm);
    return {tm.widthIncludingTrailingWhitespace, tm.height};
}

void Canvas::icon(const icon::Glyph& g, D2D1_POINT_2F c, float size, D2D1_COLOR_F col, bool filled) {
    glass_flush();
    auto& G = gfx::G();
    uint32_t cp = filled ? g.filled : g.regular;
    std::wstring str = glyph_string(cp);
    auto* fmt = gfx::icon_format(size, filled);
    float box = size * 1.5f;
    dc_->DrawTextW(str.c_str(), (UINT32)str.size(), fmt,
                   D2D1::RectF(c.x - box / 2, c.y - box / 2, c.x + box / 2, c.y + box / 2),
                   brush(apply_opacity(col)), D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
    (void)G;
}

void Canvas::icon_shadowed(const icon::Glyph& g, D2D1_POINT_2F c, float size, D2D1_COLOR_F col, bool filled) {
    icon(g, D2D1::Point2F(c.x, c.y + 0.75f), size, black(0.30f * col.a), filled);
    icon(g, c, size, col, filled);
}

void Canvas::bitmap(ID2D1Bitmap* b, D2D1_RECT_F dst, float radius, float opacity) {
    if (!b) return;
    glass_flush();
    if (radius <= 0.f) {
        dc_->DrawBitmap(b, dst, opacity * opacity_, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return;
    }
    // Rounded image without layers: fill a rounded rect with a bitmap brush.
    D2D1_SIZE_F bs = b->GetSize();
    ComPtr<ID2D1BitmapBrush> bb;
    D2D1_BITMAP_BRUSH_PROPERTIES bp = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                                                                  D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if (FAILED(dc_->CreateBitmapBrush(b, bp, D2D1::BrushProperties(opacity * opacity_), &bb))) return;
    // cover-fit
    float s = std::max(rw(dst) / bs.width, rh(dst) / bs.height);
    float ox = dst.left + (rw(dst) - bs.width * s) * 0.5f;
    float oy = dst.top + (rh(dst) - bs.height * s) * 0.5f;
    bb->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(ox, oy));
    radius = std::min(radius, std::min(rw(dst), rh(dst)) * 0.5f);
    dc_->FillRoundedRectangle(D2D1::RoundedRect(dst, radius, radius), bb.Get());
}

D2D1_RECT_F Canvas::to_local_px(D2D1_RECT_F r) const {
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::ReinterpretBaseType(&xf_.back())[0] * D2D1::Matrix3x2F::Scale(scale_, scale_);
    D2D1_POINT_2F a = m.TransformPoint(D2D1::Point2F(r.left, r.top));
    D2D1_POINT_2F b = m.TransformPoint(D2D1::Point2F(r.right, r.bottom));
    return D2D1::RectF(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
}

void Canvas::glass(D2D1_RECT_F r, float radius, const gfx::GlassShape& style) {
    gfx::GlassShape s = style;
    s.rect = to_local_px(r);
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::ReinterpretBaseType(&xf_.back())[0];
    float sx = std::sqrt(m._11 * m._11 + m._12 * m._12);
    s.radius = radius * sx * scale_;
    s.refraction *= scale_;
    s.opacity *= opacity_;
    pendingGlass_.push_back(s);
}

void Canvas::glass_flush() {
    if (pendingGlass_.empty()) return;
    gfx::draw_glass(dc_, screenOrigin_, pendingGlass_.data(), (int)pendingGlass_.size(), offset_, sizePx_);
    pendingGlass_.clear();
}

} // namespace ada
