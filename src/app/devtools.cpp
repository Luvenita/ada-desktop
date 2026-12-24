// Developer tooling: remote-triggered UI states and full-frame snapshots.
// Ada's windows are excluded from screen capture (so the glass never samples itself);
// snapshot() re-renders every visible surface over a desktop capture into a PNG instead.
#include "pch.h"
#include "app/app.h"
#include "lib/graphics/gfx.h"
#include "lib/graphics/glass.h"
#include "lib/runtime/log.h"
#include "config/demo.h"
#include "config/settings.h"
#include "lib/graphics/surface.h"
#include "features/control-center/components/control-center.h"
#include "features/dock/components/dock.h"
#include "features/launcher/components/launcher.h"
#include "features/island/components/island.h"
#include "features/menu-bar/components/menu-bar.h"
#include "features/panels/components/popover.h"
#include "features/settings/components/settings-window.h"

namespace ada {

void App::debug_command(int cmd, int arg) {
    int anchor = monitor_.right - (int)(200 * scale_);
    switch (cmd) {
    case 1: toggle_panel(Panel::ControlCenter, anchor); break;
    case 2: toggle_panel(Panel::Sound, anchor - (int)(arg * scale_)); break;
    case 3: toggle_panel(Panel::Bluetooth, anchor - (int)(arg * scale_)); break;
    case 4: toggle_panel(Panel::Wifi, anchor - (int)(arg * scale_)); break;
    case 5: toggle_panel(Panel::Battery, anchor); break;
    case 6: toggle_panel(Panel::Calendar, monitor_.right - (int)(80 * scale_)); break;
    case 7: toggle_panel(Panel::Power, anchor); break;
    case 8: toggle_panel(Panel::Menu, anchor); break;
    case 10: island_->debug_expand(arg != 0); break;
    case 11: island_->show_volume(audio.volume(), audio.muted()); break;
    case 12: island_->show_shelf(); break;
    case 13: island_->show_battery_activity(arg != 0, power.state().percent, arg == 0); break;
    case 14: timer_start(arg > 0 ? arg : 65); break;
    case 15:
        lyricsMode = arg != 0;
        if (lyricsMode) on_lyrics_requested();
        island_->lyrics_changed();
        break;
    case 20: open_settings(); break;
    case 30:
        snapshotWallpaper_ = arg != 0;
        snapshot(local_data_dir() + L"\\snap.png");
        break;
    case 32: // glass samples the wallpaper (1) or the live desktop (0)
        gfx::Backdrop::get().set_force_wallpaper(arg != 0);
        for (Surface* s : all_surfaces()) s->invalidate();
        break;
    case 31: if (cc_->is_open()) cc_->debug_edit(); break;
    case 40: close_panels(); break;
    case 41: {
        auto mi = media.info();
        ADA_LOG(L"state: playing=%d title=%s peak=%.3f vol=%.2f out=%s", mi.playing, mi.title.c_str(), audio.peak(),
                audio.volume(), audio.default_output_name().c_str());
        break;
    }
    case 50: quit(0); break;
    case 78: island_->set_capture_excluded(arg == 0); break; // island visible to screen grabs (1) or not (0)
    case 80: { // log frame loop activity since the previous call
        static ULONGLONG since = 0;
        const ULONGLONG now = GetTickCount64();
        const double s = since ? (now - since) / 1000.0 : 0;
        if (s > 0) ADA_LOG(L"perf: %.1fs loops/s=%.1f frames/s=%.1f commits/s=%.1f", s, perf_.loops / s, perf_.frames / s, perf_.commits / s);
        since = now;
        perf_ = {};
        break;
    }
    case 60: { // log tracked apps
        for (auto& e : apps.apps()) {
            ADA_LOG(L"app id=%s name=%s pinned=%d windows=%zu badge=%d attention=%d", e.id.c_str(), e.name.c_str(), e.pinned,
                    e.windows.size(), e.badge, e.attention);
            for (auto& w : e.windows) ADA_LOG(L"    hwnd=%p min=%d title=%s", (void*)w.hwnd, w.minimized, w.title.c_str());
        }
        break;
    }
    case 61: dock_->debug_preview(arg, false); break;
    case 62: dock_->debug_preview(arg, true); break;
    case 63: dock_->debug_hover(arg); break;
    case 65: dock_->debug_pin(arg != 0); break;
    case 66: toggle_launcher(); break;
    case 70: toggle_focus_panel(monitor_.right - (int)(190 * scale_)); break;
    case 71: focus_toggle(); break;
    case 72: debugFocusPin_ = arg != 0; break;
    case 73: focus_skip(); break;
    case 74: focus_adjust(arg - 100); break;
    case 77: set_demo(arg != 0); break;
    case 76:
        open_settings();
        if (settingsWnd_) settingsWnd_->debug_view(arg, true);
        break;
    case 75: {
        auto ch = sounds.choices();
        if (arg >= 0 && arg < (int)ch.size()) sounds.play(ch[arg], true);
        break;
    }
    case 67:
        if (launcher_) {
            static const wchar_t* q[] = {L"", L"hesap", L"ayar", L"chrome", L"notepad", L"bluetooth"};
            launcher_->debug_query(q[std::clamp(arg, 0, 5)]);
        }
        break;
    case 69:
        if (launcher_) launcher_->debugPin_ = arg != 0;
        break;
    case 68:
        if (launcher_) launcher_->debug_all_apps(arg != 0);
        break;
    case 64: // capture include toggle for dock + preview (to verify DWM thumbnails with a screen grab)
        dock_->set_capture_excluded(arg == 0);
        dock_->preview()->set_capture_excluded(arg == 0);
        break;
    default: break;
    }
    wake();
}

void App::set_demo(bool on) {
    auto& dm = demo();
    if (dm.on == on) return;
    if (on) {
        dm.dir = local_data_dir() + L"\\demo";
        dm.startTick = GetTickCount64();
        dm.savedLanguage = settings().language;
        dm.on = true;
        settings().language = L"en"; // the README is in English (never saved, see config/settings.cpp)
    } else {
        dm.on = false;
        settings().language = dm.savedLanguage;
    }
    // Glass samples the (sample) wallpaper instead of the live desktop while the demo runs.
    gfx::Backdrop::get().set_force_wallpaper(on);
    gfx::Backdrop::get().wallpaper_changed();
    lyricsKey_.clear();
    lyrics.reset();
    fetch_lyrics_if_needed();
    if (launcher_) launcher_->reload_user();
    if (island_) {
        island_->media_changed();
        island_->artwork_changed();
    }
    if (on) apply_settings();
    else settings_changed();
    for (Surface* s : all_surfaces()) s->invalidate();
}

void App::snapshot(const std::wstring& path) {
    auto& G = gfx::G();
    RECT m = monitor_;
    int W = m.right - m.left, H = m.bottom - m.top;

    // Desktop beneath us (our windows are excluded from capture).
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP hb = CreateCompatibleBitmap(screen, W, H);
    HGDIOBJ old = SelectObject(mem, hb);
    BitBlt(mem, 0, 0, W, H, screen, m.left, m.top, SRCCOPY | CAPTUREBLT);
    SelectObject(mem, old);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);

    ComPtr<IWICBitmap> wb;
    G.wic->CreateBitmapFromHBITMAP(hb, nullptr, WICBitmapIgnoreAlpha, &wb);
    DeleteObject(hb);
    ComPtr<IWICFormatConverter> conv;
    G.wic->CreateFormatConverter(&conv);
    conv->Initialize(wb.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = W;
    td.Height = H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(G.d3d->CreateTexture2D(&td, nullptr, &tex))) return;
    ComPtr<IDXGISurface> surf;
    tex.As(&surf);
    ComPtr<ID2D1DeviceContext> dc;
    G.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc);
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1Bitmap1> target;
    if (FAILED(dc->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &target))) return;
    dc->SetTarget(target.Get());
    dc->SetDpi(96, 96);
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0, 0, 0, 1));
    ComPtr<ID2D1Bitmap1> bg;
    if (snapshotWallpaper_) {
        if (auto wp = gfx::decode_image_file(gfx::Backdrop::wallpaper_path(), (UINT)std::max(W, H))) {
            ComPtr<IWICFormatConverter> wc;
            G.wic->CreateFormatConverter(&wc);
            wc->Initialize(wp.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
            dc->CreateBitmapFromWicBitmap(wc.Get(), nullptr, &bg);
            if (bg) {
                auto sz = bg->GetSize();
                float s = std::max(W / sz.width, H / sz.height);
                float dw = sz.width * s, dh = sz.height * s;
                dc->DrawBitmap(bg.Get(), D2D1::RectF((W - dw) / 2, (H - dh) / 2, (W + dw) / 2, (H + dh) / 2), 1.f,
                               D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            }
        }
    } else {
        dc->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &bg);
        if (bg) dc->DrawBitmap(bg.Get());
    }
    // Normal windows first, topmost overlays above them (matches the real z-order).
    auto surfaces = all_surfaces();
    std::stable_partition(surfaces.begin(), surfaces.end(), [](Surface* s) {
        return !(GetWindowLongW(s->hwnd(), GWL_EXSTYLE) & WS_EX_TOPMOST);
    });
    for (Surface* s : surfaces) {
        if (!s->shown()) continue;
        RECT r = s->rect();
        s->paint_into(dc.Get(), D2D1::Point2F((float)(r.left - m.left), (float)(r.top - m.top)), D2D1::SizeU(W, H));
    }
    HRESULT hr = dc->EndDraw();
    if (FAILED(hr)) ADA_LOG(L"snapshot EndDraw 0x%08X", (unsigned)hr);

    // Read back and encode.
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(G.d3d->CreateTexture2D(&td, nullptr, &staging))) return;
    G.ctx->CopyResource(staging.Get(), tex.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(G.ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return;
    ComPtr<IWICStream> stream;
    G.wic->CreateStream(&stream);
    stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    ComPtr<IWICBitmapEncoder> enc;
    G.wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    ComPtr<IWICBitmapFrameEncode> frame;
    enc->CreateNewFrame(&frame, nullptr);
    frame->Initialize(nullptr);
    frame->SetSize(W, H);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&fmt);
    if (fmt != GUID_WICPixelFormat32bppBGRA) ADA_LOG(L"snapshot: encoder changed pixel format");
    for (int y = 0; y < H; ++y) { // force opaque alpha
        auto* row = static_cast<BYTE*>(map.pData) + (size_t)y * map.RowPitch;
        for (int x = 0; x < W; ++x) row[x * 4 + 3] = 255;
    }
    frame->WritePixels(H, map.RowPitch, map.RowPitch * H, static_cast<BYTE*>(map.pData));
    frame->Commit();
    enc->Commit();
    G.ctx->Unmap(staging.Get(), 0);
    ADA_LOG(L"snapshot written: %s", path.c_str());
}

} // namespace ada
