#include "pch.h"
#include "lib/graphics/gfx.h"
#include "lib/runtime/log.h"
#include "lib/runtime/dispatch.h"

namespace ada::gfx {
namespace {
Context g;

struct FmtKey {
    int size4;
    int weight;
    int kind; // 0 text, 1 icon regular, 2 icon filled
    bool operator==(const FmtKey& o) const { return size4 == o.size4 && weight == o.weight && kind == o.kind; }
};
struct FmtKeyHash {
    size_t operator()(const FmtKey& k) const { return (size_t)k.size4 * 131 + k.weight * 7 + k.kind; }
};
std::unordered_map<FmtKey, ComPtr<IDWriteTextFormat>, FmtKeyHash> g_formats;

ComPtr<IDXGIAdapter1> adapter_for_primary_monitor() {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return nullptr;
    HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        ComPtr<IDXGIOutput> out;
        for (UINT j = 0; adapter->EnumOutputs(j, &out) != DXGI_ERROR_NOT_FOUND; ++j) {
            DXGI_OUTPUT_DESC od{};
            out->GetDesc(&od);
            if (od.Monitor == primary) {
                DXGI_ADAPTER_DESC1 ad{};
                adapter->GetDesc1(&ad);
                ADA_LOG(L"GPU for primary monitor: %s", ad.Description);
                return adapter;
            }
            out.Reset();
        }
        adapter.Reset();
    }
    return nullptr;
}

bool create_d3d() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    g.adapter = adapter_for_primary_monitor();
    HRESULT hr = E_FAIL;
    auto attempt = [&](IDXGIAdapter* a, D3D_DRIVER_TYPE type, UINT f) {
        return D3D11CreateDevice(a, type, nullptr, f, levels, (UINT)std::size(levels), D3D11_SDK_VERSION,
                                 g.d3d.ReleaseAndGetAddressOf(), nullptr, g.ctx.ReleaseAndGetAddressOf());
    };
    if (g.adapter) hr = attempt(g.adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, flags);
#ifdef _DEBUG
    if (FAILED(hr) && g.adapter) hr = attempt(g.adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, flags & ~D3D11_CREATE_DEVICE_DEBUG);
#endif
    if (FAILED(hr)) hr = attempt(nullptr, D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT);
    if (FAILED(hr)) hr = attempt(nullptr, D3D_DRIVER_TYPE_WARP, D3D11_CREATE_DEVICE_BGRA_SUPPORT);
    if (FAILED(hr)) {
        ADA_LOG(L"D3D11CreateDevice failed 0x%08X", (unsigned)hr);
        return false;
    }
    g.d3d.As(&g.dxgi);
    if (!g.adapter) {
        ComPtr<IDXGIAdapter> a;
        g.dxgi->GetAdapter(&a);
        a.As(&g.adapter);
    }
    // Keep latency minimal, we present on demand only.
    g.dxgi->SetMaximumFrameLatency(1);
    return true;
}

bool load_fonts() {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                   reinterpret_cast<IUnknown**>(g.dw.GetAddressOf()))))
        return false;
    ComPtr<IDWriteFontSetBuilder1> builder;
    if (FAILED(g.dw->CreateFontSetBuilder(&builder))) return false;
    const wchar_t* files[] = {L"Inter-Regular.ttf", L"Inter-Medium.ttf", L"Inter-SemiBold.ttf", L"Inter-Bold.ttf",
                              L"FluentSystemIcons-Regular.ttf", L"FluentSystemIcons-Filled.ttf"};
    std::wstring dir = exe_dir() + L"\\assets\\";
    for (auto f : files) {
        ComPtr<IDWriteFontFile> file;
        std::wstring path = dir + f;
        if (SUCCEEDED(g.dw->CreateFontFileReference(path.c_str(), nullptr, &file))) {
            if (FAILED(builder->AddFontFile(file.Get()))) ADA_LOG(L"font add failed: %s", path.c_str());
        } else {
            ADA_LOG(L"font missing: %s", path.c_str());
        }
    }
    ComPtr<IDWriteFontSet> set;
    if (FAILED(builder->CreateFontSet(&set))) return false;
    if (FAILED(g.dw->CreateFontCollectionFromFontSet(set.Get(), &g.fonts))) return false;

    UINT32 n = g.fonts->GetFontFamilyCount();
    for (UINT32 i = 0; i < n; ++i) {
        ComPtr<IDWriteFontFamily> fam;
        g.fonts->GetFontFamily(i, &fam);
        ComPtr<IDWriteLocalizedStrings> names;
        fam->GetFamilyNames(&names);
        wchar_t name[128]{};
        names->GetString(0, name, 128);
        ADA_LOG(L"font family: %s", name);
        std::wstring s = name;
        if (s.find(L"Fluent") != std::wstring::npos) {
            if (s.find(L"Filled") != std::wstring::npos)
                g.iconFilledFamily = s;
            else
                g.iconRegularFamily = s;
        } else if (s.find(L"Inter") != std::wstring::npos) {
            g.textFamily = s;
        }
    }
    if (g.textFamily.empty()) g.textFamily = L"Segoe UI";
    return true;
}

} // namespace

Context& G() { return g; }

bool init() {
    if (!create_d3d()) return false;
    D2D1_FACTORY_OPTIONS opts{};
#ifdef _DEBUG
    opts.debugLevel = D2D1_DEBUG_LEVEL_WARNING;
#endif
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory3), &opts,
                                 reinterpret_cast<void**>(g.d2dFactory.GetAddressOf()))))
        return false;
    if (FAILED(g.d2dFactory->CreateDevice(g.dxgi.Get(), &g.d2dDevice))) return false;
    if (FAILED(DCompositionCreateDevice2(g.d2dDevice.Get(), IID_PPV_ARGS(&g.dcomp)))) {
        ADA_LOG(L"DCompositionCreateDevice2 failed");
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g.wic))))
        return false;
    if (!load_fonts()) ADA_LOG(L"font loading failed, falling back to system fonts");
    return true;
}

void shutdown() {
    g_formats.clear();
    g.fonts.Reset();
    g.dw.Reset();
    g.wic.Reset();
    g.dcomp.Reset();
    g.d2dDevice.Reset();
    g.d2dFactory.Reset();
    if (g.ctx) g.ctx->ClearState();
    g.ctx.Reset();
    g.dxgi.Reset();
    g.d3d.Reset();
    g.adapter.Reset();
}

bool check_device(HRESULT hr) {
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == D2DERR_RECREATE_TARGET) {
        if (!g.deviceLost) ADA_LOG(L"GPU device lost (0x%08X)", (unsigned)hr);
        g.deviceLost = true;
        return true;
    }
    return false;
}

static IDWriteTextFormat* make_format(float sizePx, int weight, int kind) {
    FmtKey key{(int)std::lround(sizePx * 4), weight, kind};
    auto it = g_formats.find(key);
    if (it != g_formats.end()) return it->second.Get();
    ComPtr<IDWriteTextFormat> fmt;
    const std::wstring& fam = kind == 0 ? g.textFamily : (kind == 1 ? g.iconRegularFamily : g.iconFilledFamily);
    HRESULT hr = g.dw->CreateTextFormat(fam.c_str(), g.fonts.Get(), (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL,
                                        DWRITE_FONT_STRETCH_NORMAL, sizePx, L"", &fmt);
    if (FAILED(hr)) {
        g.dw->CreateTextFormat(L"Segoe UI", nullptr, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, sizePx, L"", &fmt);
    }
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (kind != 0) {
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    auto* raw = fmt.Get();
    g_formats.emplace(key, std::move(fmt));
    return raw;
}

IDWriteTextFormat* text_format(float sizePx, Weight w) { return make_format(sizePx, (int)w, 0); }
IDWriteTextFormat* icon_format(float sizePx, bool filled) { return make_format(sizePx, 400, filled ? 2 : 1); }

// WIC objects must not cross apartments: background threads use their own factory.
static IWICImagingFactory* wic_for_thread() {
    if (on_ui_thread()) return g.wic.Get();
    thread_local ComPtr<IWICImagingFactory> local;
    if (!local) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&local));
    return local.Get();
}

static ComPtr<IWICBitmapSource> finish_decode(IWICBitmapDecoder* decoder, UINT maxEdge) {
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return nullptr;
    ComPtr<IWICBitmapSource> src = frame;
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (maxEdge && (w > maxEdge || h > maxEdge)) {
        float s = (float)maxEdge / (float)std::max(w, h);
        ComPtr<IWICBitmapScaler> scaler;
        wic_for_thread()->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(scaler->Initialize(src.Get(), std::max(1u, (UINT)(w * s)), std::max(1u, (UINT)(h * s)),
                                         WICBitmapInterpolationModeHighQualityCubic)))
            src = scaler;
    }
    ComPtr<IWICFormatConverter> conv;
    wic_for_thread()->CreateFormatConverter(&conv);
    if (FAILED(conv->Initialize(src.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)))
        return nullptr;
    ComPtr<IWICBitmap> bmp;
    if (FAILED(wic_for_thread()->CreateBitmapFromSource(conv.Get(), WICBitmapCacheOnLoad, &bmp))) return nullptr;
    return bmp;
}

ComPtr<IWICBitmapSource> decode_image(const uint8_t* data, size_t size, UINT maxEdge) {
    auto* wic = wic_for_thread();
    if (!wic || !data || !size) return nullptr;
    ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(&stream))) return nullptr;
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), (DWORD)size))) return nullptr;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
        return nullptr;
    return finish_decode(decoder.Get(), maxEdge);
}

ComPtr<IWICBitmapSource> decode_image_file(const std::wstring& path, UINT maxEdge) {
    auto* wic = wic_for_thread();
    if (!wic) return nullptr;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                &decoder)))
        return nullptr;
    return finish_decode(decoder.Get(), maxEdge);
}

ComPtr<ID2D1Bitmap1> make_bitmap(IWICBitmapSource* src) {
    if (!src || !g.d2dDevice) return nullptr;
    static ComPtr<ID2D1DeviceContext> resDc;
    if (!resDc) g.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &resDc);
    if (!resDc) return nullptr;
    ComPtr<ID2D1Bitmap1> bmp;
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(resDc->CreateBitmapFromWicBitmap(src, &props, &bmp))) return nullptr;
    return bmp;
}

ComPtr<IWICBitmapSource> file_thumbnail(const std::wstring& path, int sizePx) {
    ComPtr<IShellItemImageFactory> fac;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&fac)))) return nullptr;
    HBITMAP hbm = nullptr;
    if (FAILED(fac->GetImage(SIZE{sizePx, sizePx}, SIIGBF_BIGGERSIZEOK, &hbm)) || !hbm) return nullptr;
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        DeleteObject(hbm);
        return nullptr;
    }
    ComPtr<IWICBitmap> wb;
    HRESULT hr = wic->CreateBitmapFromHBITMAP(hbm, nullptr, WICBitmapUsePremultipliedAlpha, &wb);
    DeleteObject(hbm);
    if (FAILED(hr)) return nullptr;
    ComPtr<IWICFormatConverter> conv;
    wic->CreateFormatConverter(&conv);
    if (FAILED(conv->Initialize(wb.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)))
        return nullptr;
    ComPtr<IWICBitmap> out;
    if (FAILED(wic->CreateBitmapFromSource(conv.Get(), WICBitmapCacheOnLoad, &out))) return nullptr;
    return out;
}

} // namespace ada::gfx
