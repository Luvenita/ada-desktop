#pragma once
// A borderless, DirectComposition-backed top-level window. All Ada UI (menu bar, island,
// control center, popovers, settings) derives from Surface.
#include "lib/graphics/canvas.h"

namespace ada {

struct SurfaceOptions {
    bool topmost = true;
    bool toolWindow = true;        // no taskbar button / alt-tab entry
    bool noActivate = true;        // clicking does not steal focus
    bool excludeFromCapture = true;// hide from screen capture (also from our own backdrop capture)
    bool usesGlass = false;        // acquire the backdrop while visible
    bool normalWindow = false;     // regular framed window (settings)
    const wchar_t* title = L"Ada";
    int layer = 2;                 // topmost stacking: 0 bars (menu bar, dock), 1 island, 2 panels/popovers
};

class Surface {
public:
    Surface();
    virtual ~Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    bool create(const SurfaceOptions& opt);
    void destroy();
    HWND hwnd() const { return hwnd_; }

    // Screen-pixel geometry.
    void set_rect(const RECT& r);
    RECT rect() const { return rect_; }
    int width_px() const { return rect_.right - rect_.left; }
    int height_px() const { return rect_.bottom - rect_.top; }
    float scale() const { return scale_; }
    float width() const { return width_px() / scale_; }   // DIPs
    float height() const { return height_px() / scale_; }

    void show(bool activate = false);
    // WDA_EXCLUDEFROMCAPTURE on/off (glass surfaces must stay excluded: they sample the screen).
    void set_capture_excluded(bool on);
    void hide();
    bool shown() const { return shown_; }

    void invalidate();
    bool dirty() const { return dirty_; }

    // Frame hooks driven by the App loop.
    virtual bool tick(float dt) { (void)dt; return false; } // return true while animating
    virtual int ambient_interval_ms() const { return -1; }  // >0: wants periodic *redraw* (e.g. countdown)
    // >0: wants tick() again within that many ms, without a redraw. Surfaces that only watch something
    // (pointer at the screen edge, window positions, a deadline) use this and invalidate() on a change.
    virtual int poll_interval_ms() const { return -1; }
    virtual bool tick_when_hidden() const { return false; } // auto-hiding surfaces decide when to come back
    virtual bool uses_backdrop() const { return glassHeld_; } // redraw when the live backdrop changes
    bool render();                                          // draws if dirty; true when it did
    // Developer snapshot: paints into an arbitrary target (offset = position inside it, px).
    void paint_into(ID2D1DeviceContext* dc, D2D1_POINT_2F offsetPx, D2D1_SIZE_U targetSize);

    // Coordinates in DIPs relative to the surface.
    virtual void paint(Canvas& c) = 0;
    virtual void on_mouse_move(float x, float y) { (void)x; (void)y; }
    virtual void on_mouse_down(float x, float y, int button) { (void)x; (void)y; (void)button; }
    virtual void on_mouse_up(float x, float y, int button) { (void)x; (void)y; (void)button; }
    virtual void on_mouse_leave() {}
    virtual void on_wheel(float x, float y, float delta) { (void)x; (void)y; (void)delta; }
    virtual void on_key(UINT vk, bool down) { (void)vk; (void)down; }
    virtual void on_char(wchar_t ch) { (void)ch; }
    virtual void on_activate(bool active) { (void)active; }
    virtual void on_dpi_changed() {}
    virtual int hit_test(float x, float y) { (void)x; (void)y; return HTCLIENT; }
    virtual HCURSOR cursor_at(float x, float y) { (void)x; (void)y; return LoadCursorW(nullptr, IDC_ARROW); }
    virtual LRESULT on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
        (void)msg; (void)wp; (void)lp; handled = false; return 0;
    }

    bool mouse_inside() const { return mouseInside_; }
    D2D1_POINT_2F mouse_pos() const { return mouse_; }

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

protected:
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void ensure_surface();
    void update_scale();

    HWND hwnd_ = nullptr;
    SurfaceOptions opt_;
    RECT rect_{};
    float scale_ = 1.f;
    bool shown_ = false;
    bool dirty_ = true;
    bool snapshot_ = false;    // paint() runs for a developer snapshot: everything has to be painted
    bool mouseInside_ = false;
    bool tracking_ = false;
    D2D1_POINT_2F mouse_{-1, -1};
    bool glassHeld_ = false;

    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual2> visual_;
    ComPtr<IDCompositionSurface> surface_;
    UINT surfW_ = 0, surfH_ = 0;
};

// Registry of live surfaces (used by the App frame loop).
std::vector<Surface*>& all_surfaces();
void request_commit();
bool take_commit_request();

} // namespace ada
