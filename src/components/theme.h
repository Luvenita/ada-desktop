#pragma once
// Visual constants (DIPs) and material presets matching the reference design.
#include "lib/graphics/canvas.h"

namespace ada::ui::theme {

// Menu bar
inline constexpr float kBarHeight = 30.f;
inline constexpr float kBarIcon = 16.f;
inline constexpr float kBarFont = 13.f;
inline constexpr float kBarPad = 12.f;

// Control center grid
inline constexpr float kCell = 64.f;
inline constexpr float kGap = 13.f;
inline constexpr int kCols = 4;
inline constexpr float kSliderRow = 54.f;
inline constexpr float kCCMarginTop = 6.f;
inline constexpr float kCCMarginRight = 10.f;

// Popovers
inline constexpr float kPopoverWidth = 320.f;
inline constexpr float kPopoverRadius = 22.f;
inline constexpr float kRow = 38.f;

// Colours
inline D2D1_COLOR_F blue() { return rgba(0x0A84FF); }
inline D2D1_COLOR_F green() { return rgba(0x30D158); }
inline D2D1_COLOR_F red() { return rgba(0xFF453A); }
inline D2D1_COLOR_F orange() { return rgba(0xFF9F0A); }
inline D2D1_COLOR_F purple() { return rgba(0x5E5CE6); }
inline D2D1_COLOR_F text() { return white(1.f); }
inline D2D1_COLOR_F text2() { return white(0.62f); }
inline D2D1_COLOR_F text3() { return white(0.40f); }
inline D2D1_COLOR_F divider() { return white(0.14f); }

// Liquid glass presets
inline gfx::GlassShape tile_glass() {
    gfx::GlassShape g;
    g.tint = D2D1::ColorF(0.06f, 0.08f, 0.13f, 0.16f);
    g.refraction = 11.f;
    g.rim = 0.80f;
    g.shadow = 0.30f;
    g.saturation = 1.45f;
    g.brightness = 1.02f;
    return g;
}
inline gfx::GlassShape panel_glass() {
    gfx::GlassShape g;
    g.tint = D2D1::ColorF(0.05f, 0.07f, 0.12f, 0.30f);
    g.refraction = 12.f;
    g.rim = 0.70f;
    g.shadow = 0.55f;
    g.saturation = 1.5f;
    g.brightness = 0.96f;
    return g;
}
inline gfx::GlassShape frosted_island_glass() {
    gfx::GlassShape g;
    g.tint = D2D1::ColorF(0.10f, 0.10f, 0.12f, 0.55f);
    g.refraction = 8.f;
    g.rim = 0.55f;
    g.shadow = 0.6f;
    g.saturation = 1.3f;
    g.brightness = 0.9f;
    return g;
}

} // namespace ada::ui::theme
