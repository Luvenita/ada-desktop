#pragma once
// "Liquid glass" material: a blurred copy of what is behind our windows (Desktop Duplication,
// our own windows excluded via WDA_EXCLUDEFROMCAPTURE, wallpaper as fallback) rendered through a
// signed-distance-field shader that adds edge refraction, chromatic split, rim light and shadow.

namespace ada::gfx {

struct GlassShape {
    D2D1_RECT_F rect{};           // surface-local pixels
    float radius = 20.f;          // corner radius (px), clamped to half size
    D2D1_COLOR_F tint{0, 0, 0, 0};// straight-alpha tint mixed over the backdrop
    float opacity = 1.f;          // overall opacity (for fades)
    float refraction = 10.f;      // edge displacement in px
    float rim = 0.7f;             // rim highlight strength 0..1
    float shadow = 0.6f;          // drop shadow strength 0..1
    float saturation = 1.5f;      // backdrop saturation multiplier
    float brightness = 1.0f;      // backdrop brightness multiplier
    bool wallpaperOnly = false;   // sample a pre-blurred wallpaper instead of the live desktop: no
                                  // screen capture needed (cheap, and the window can stay visible in
                                  // screenshots). For surfaces that mostly sit over the desktop.
};

class Backdrop {
public:
    static Backdrop& get();
    // Reference counted: glass surfaces call acquire() when they become visible, release() when hidden.
    void acquire();
    void release();
    // Non-blocking: grabs a new desktop frame if one is available and re-blurs it.
    // Returns true if the blurred image changed. Cheap when nothing changed.
    bool poll();
    bool active() const;
    void reset(); // drop all GPU resources (device lost / shutdown)
    void wallpaper_changed();
    // Developer snapshots: sample the wallpaper instead of the live desktop.
    void set_force_wallpaper(bool on);
    static std::wstring wallpaper_path();

private:
    Backdrop() = default;
    friend void draw_glass(ID2D1DeviceContext*, POINT, const GlassShape*, int, D2D1_POINT_2F, D2D1_SIZE_U);
    struct Impl;
    Impl* d = nullptr;
    Impl& impl();
};

// Draws glass shapes into the target of `dc` (which must be between BeginDraw/EndDraw of a
// DirectComposition surface). `screenOrigin` is the screen position (px) of surface-local (0,0);
// `targetOffset` is the BeginDraw offset inside the (possibly atlased) target texture.
void draw_glass(ID2D1DeviceContext* dc, POINT screenOrigin, const GlassShape* shapes, int count,
                D2D1_POINT_2F targetOffset, D2D1_SIZE_U surfaceSize);

} // namespace ada::gfx
