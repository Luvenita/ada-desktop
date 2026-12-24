#include "pch.h"
#include "lib/graphics/surface.h"
#include "lib/windows/os-version.h"
#include "lib/runtime/log.h"

namespace ada {
namespace {
bool g_commit = false;
const wchar_t* kClass = L"Ada.Surface";

void register_class() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = &Surface::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);
    done = true;
}
} // namespace

std::vector<Surface*>& all_surfaces() {
    static std::vector<Surface*> v;
    return v;
}
void request_commit() { g_commit = true; }
bool take_commit_request() {
    bool c = g_commit;
    g_commit = false;
    return c;
}

Surface::Surface() { all_surfaces().push_back(this); }

Surface::~Surface() {
    destroy();
    auto& v = all_surfaces();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
}

LRESULT CALLBACK Surface::WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Surface* self = reinterpret_cast<Surface*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        self = static_cast<Surface*>(cs->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = h;
    }
    if (self) return self->handle(m, w, l);
    return DefWindowProcW(h, m, w, l);
}

bool Surface::create(const SurfaceOptions& opt) {
    opt_ = opt;
    register_class();
    DWORD ex = WS_EX_NOREDIRECTIONBITMAP;
    DWORD style = WS_POPUP;
    if (opt.normalWindow) {
        style = WS_OVERLAPPEDWINDOW;
        ex |= WS_EX_APPWINDOW;
    } else {
        if (opt.toolWindow) ex |= WS_EX_TOOLWINDOW;
        if (opt.topmost) ex |= WS_EX_TOPMOST;
        if (opt.noActivate) ex |= WS_EX_NOACTIVATE;
    }
    CreateWindowExW(ex, kClass, opt.title, style, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) {
        ADA_LOG(L"CreateWindowEx failed %lu", GetLastError());
        return false;
    }
    if (opt.excludeFromCapture) {
        // WDA_EXCLUDEFROMCAPTURE (0x11) requires Windows 10 2004+.
        if (!SetWindowDisplayAffinity(hwnd_, 0x00000011)) ADA_LOG(L"SetWindowDisplayAffinity failed %lu", GetLastError());
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    if (!opt.normalWindow) {
        // Never let DWM draw a frame shadow or transition for our overlays.
        BOOL disable = TRUE;
        DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
        DWMNCRENDERINGPOLICY pol = DWMNCRP_DISABLED;
        DwmSetWindowAttribute(hwnd_, DWMWA_NCRENDERING_POLICY, &pol, sizeof(pol));
        if (os::is_win11()) {
            // Windows 11 rounds and outlines top-level windows: our overlays draw their own shape.
            DWORD corner = 1 /*DWMWCP_DONOTROUND*/;
            DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));
            COLORREF none = 0xFFFFFFFE /*DWMWA_COLOR_NONE*/;
            DwmSetWindowAttribute(hwnd_, 34 /*DWMWA_BORDER_COLOR*/, &none, sizeof(none));
        }
    }
    update_scale();

    auto& G = gfx::G();
    if (FAILED(G.dcomp->CreateTargetForHwnd(hwnd_, TRUE, &target_))) return false;
    if (FAILED(G.dcomp->CreateVisual(&visual_))) return false;
    target_->SetRoot(visual_.Get());
    request_commit();
    return true;
}

void Surface::destroy() {
    if (glassHeld_) {
        gfx::Backdrop::get().release();
        glassHeld_ = false;
    }
    surface_.Reset();
    visual_.Reset();
    target_.Reset();
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void Surface::update_scale() {
    UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    if (!dpi) dpi = 96;
    scale_ = dpi / 96.f;
}

void Surface::set_rect(const RECT& r) {
    if (EqualRect(&r, &rect_)) return;
    bool sizeChanged = (r.right - r.left) != width_px() || (r.bottom - r.top) != height_px();
    rect_ = r;
    SetWindowPos(hwnd_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
    if (sizeChanged) {
        surface_.Reset();
        dirty_ = true;
    }
}

void Surface::ensure_surface() {
    UINT w = (UINT)std::max(1, width_px()), h = (UINT)std::max(1, height_px());
    if (surface_ && surfW_ == w && surfH_ == h) return;
    surface_.Reset();
    if (FAILED(gfx::G().dcomp->CreateSurface(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED,
                                             &surface_))) {
        ADA_LOG(L"CreateSurface %ux%u failed", w, h);
        return;
    }
    surfW_ = w;
    surfH_ = h;
    visual_->SetContent(surface_.Get());
    request_commit();
}

void Surface::show(bool activate) {
    if (!hwnd_) return;
    if (opt_.usesGlass && !glassHeld_) {
        gfx::Backdrop::get().acquire();
        glassHeld_ = true;
    }
    if (!shown_) {
        shown_ = true;
        dirty_ = true;
        render(); // first frame ready before the window appears
        gfx::G().dcomp->Commit();
        ShowWindow(hwnd_, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
        if (opt_.topmost) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            // Keep the stacking order: a bar that re-appears must not cover the island or an open panel
            // (it would swallow their mouse input).
            for (int layer = opt_.layer + 1; layer <= 2; ++layer)
                for (Surface* s : all_surfaces())
                    if (s != this && s->shown_ && s->opt_.topmost && s->opt_.layer == layer)
                        SetWindowPos(s->hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }
    if (activate) {
        SetForegroundWindow(hwnd_);
        SetFocus(hwnd_);
    }
}

void Surface::hide() {
    if (!hwnd_ || !shown_) return;
    shown_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    if (glassHeld_) {
        gfx::Backdrop::get().release();
        glassHeld_ = false;
    }
    // Free the GPU surface while hidden: keeps idle memory low.
    surface_.Reset();
    surfW_ = surfH_ = 0;
    mouseInside_ = false;
}

void Surface::invalidate() { dirty_ = true; }

void Surface::set_capture_excluded(bool on) {
    if (!hwnd_ || opt_.excludeFromCapture == on) return;
    opt_.excludeFromCapture = on;
    SetWindowDisplayAffinity(hwnd_, on ? 0x00000011 : WDA_NONE);
}

bool Surface::render() {
    if (!dirty_ || !shown_ || !hwnd_) return false;
    ensure_surface();
    if (!surface_) return false;
    POINT off{};
    ComPtr<ID2D1DeviceContext> dc;
    HRESULT hr = surface_->BeginDraw(nullptr, IID_PPV_ARGS(&dc), &off);
    if (FAILED(hr)) {
        gfx::check_device(hr);
        return false;
    }
    dc->SetDpi(96.f, 96.f);
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    D2D1_RECT_F full = D2D1::RectF((float)off.x, (float)off.y, (float)(off.x + surfW_), (float)(off.y + surfH_));
    dc->PushAxisAlignedClip(full, D2D1_ANTIALIAS_MODE_ALIASED);
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    {
        Canvas c(dc.Get(), scale_, D2D1::Point2F((float)off.x, (float)off.y), D2D1::SizeU(surfW_, surfH_),
                 POINT{rect_.left, rect_.top});
        paint(c);
        c.glass_flush();
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    dc->PopAxisAlignedClip();
    hr = surface_->EndDraw();
    if (FAILED(hr)) gfx::check_device(hr);
    dirty_ = false;
    request_commit();
    return true;
}

void Surface::paint_into(ID2D1DeviceContext* dc, D2D1_POINT_2F off, D2D1_SIZE_U) {
    D2D1_RECT_F clip = D2D1::RectF(off.x, off.y, off.x + width_px(), off.y + height_px());
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    dc->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        Canvas c(dc, scale_, off, D2D1::SizeU((UINT)width_px(), (UINT)height_px()), POINT{rect_.left, rect_.top});
        snapshot_ = true;
        paint(c);
        snapshot_ = false;
        c.glass_flush();
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    dc->PopAxisAlignedClip();
}

LRESULT Surface::handle(UINT msg, WPARAM wp, LPARAM lp) {
    bool handled = false;
    LRESULT r = on_message(msg, wp, lp, handled);
    if (handled) return r;

    auto dip = [&](LPARAM l) { return D2D1::Point2F(GET_X_LPARAM(l) / scale_, GET_Y_LPARAM(l) / scale_); };
    switch (msg) {
    case WM_MOUSEACTIVATE:
        if (opt_.noActivate) return MA_NOACTIVATE;
        break;
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd_, &p);
        if (opt_.normalWindow) {
            LRESULT def = DefWindowProcW(hwnd_, msg, wp, lp);
            if (def != HTCLIENT) return def;
        }
        return hit_test(p.x / scale_, p.y / scale_);
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd_, &p);
            SetCursor(cursor_at(p.x / scale_, p.y / scale_));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            tracking_ = true;
        }
        mouseInside_ = true;
        mouse_ = dip(lp);
        on_mouse_move(mouse_.x, mouse_.y);
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        mouseInside_ = false;
        mouse_ = D2D1::Point2F(-1, -1);
        on_mouse_leave();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetCapture(hwnd_);
        on_mouse_down(dip(lp).x, dip(lp).y, 0);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd_) ReleaseCapture();
        on_mouse_up(dip(lp).x, dip(lp).y, 0);
        return 0;
    case WM_RBUTTONDOWN:
        on_mouse_down(dip(lp).x, dip(lp).y, 1);
        return 0;
    case WM_RBUTTONUP:
        on_mouse_up(dip(lp).x, dip(lp).y, 1);
        return 0;
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd_, &p);
        on_wheel(p.x / scale_, p.y / scale_, GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA);
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        on_key((UINT)wp, true);
        if (msg == WM_KEYDOWN) return 0;
        break;
    case WM_KEYUP:
        on_key((UINT)wp, false);
        return 0;
    case WM_CHAR:
        on_char((wchar_t)wp);
        return 0;
    case WM_ACTIVATE:
        on_activate(LOWORD(wp) != WA_INACTIVE);
        break;
    case WM_DPICHANGED:
        update_scale();
        on_dpi_changed();
        dirty_ = true;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        EndPaint(hwnd_, &ps);
        dirty_ = true;
        return 0;
    }
    case WM_CLOSE:
        if (!opt_.normalWindow) return 0;
        hide();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace ada
