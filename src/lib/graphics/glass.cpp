#include "pch.h"
#include "lib/graphics/glass.h"
#include "lib/graphics/gfx.h"
#include "lib/runtime/log.h"
#include "config/demo.h"

#include <d3dcompiler.h>

namespace ada::gfx {
namespace {

const char* kShaderSrc = R"HLSL(
// ---------------------------------------------------------------- blur
Texture2D src : register(t0);
SamplerState samp : register(s0);
cbuffer BlurCB : register(b0) { float2 texel; float2 pad0; };

struct FsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FsOut VS_Full(uint vid : SV_VertexID) {
    FsOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
// Windows 10 renders the desktop (wallpaper) as black in captures wherever one of our
// capture-excluded windows covers it. Those "holes" (our windows minus every other window)
// are filled from the wallpaper instead.
Texture2D wall : register(t2);
cbuffer HoleCB : register(b3) { float4 holes[64]; float4 holeInfo; };
bool inHole(float2 uv) {
    int n = (int)holeInfo.x;
    [loop] for (int k = 0; k < n; ++k) {
        float4 h = holes[k];
        if (uv.x >= h.x && uv.y >= h.y && uv.x < h.z && uv.y < h.w) return true;
    }
    return false;
}
float4 PS_Copy(FsOut i) : SV_Target {
    // 4 bilinear taps = 16 texel box, good 2x downsample
    if (holeInfo.x > 0.0 && inHole(i.uv)) {
        float4 w = wall.SampleLevel(samp, i.uv + texel * float2(-0.5, -0.5), 0);
        w += wall.SampleLevel(samp, i.uv + texel * float2(0.5, -0.5), 0);
        w += wall.SampleLevel(samp, i.uv + texel * float2(-0.5, 0.5), 0);
        w += wall.SampleLevel(samp, i.uv + texel * float2(0.5, 0.5), 0);
        return float4(w.rgb * 0.25, 1);
    }
    float4 c = src.SampleLevel(samp, i.uv + texel * float2(-0.5, -0.5), 0);
    c += src.SampleLevel(samp, i.uv + texel * float2(0.5, -0.5), 0);
    c += src.SampleLevel(samp, i.uv + texel * float2(-0.5, 0.5), 0);
    c += src.SampleLevel(samp, i.uv + texel * float2(0.5, 0.5), 0);
    return float4(c.rgb * 0.25, 1);
}
float4 PS_Down(FsOut i) : SV_Target {   // dual-kawase downsample
    float2 h = texel * 0.5;
    float4 c = src.SampleLevel(samp, i.uv, 0) * 4.0;
    c += src.SampleLevel(samp, i.uv - h, 0);
    c += src.SampleLevel(samp, i.uv + h, 0);
    c += src.SampleLevel(samp, i.uv + float2(h.x, -h.y), 0);
    c += src.SampleLevel(samp, i.uv - float2(h.x, -h.y), 0);
    return float4(c.rgb / 8.0, 1);
}
float4 PS_Up(FsOut i) : SV_Target {     // dual-kawase upsample
    float2 h = texel * 0.5;
    float4 c = src.SampleLevel(samp, i.uv + float2(-h.x * 2.0, 0.0), 0);
    c += src.SampleLevel(samp, i.uv + float2(-h.x, h.y), 0) * 2.0;
    c += src.SampleLevel(samp, i.uv + float2(0.0, h.y * 2.0), 0);
    c += src.SampleLevel(samp, i.uv + float2(h.x, h.y), 0) * 2.0;
    c += src.SampleLevel(samp, i.uv + float2(h.x * 2.0, 0.0), 0);
    c += src.SampleLevel(samp, i.uv + float2(h.x, -h.y), 0) * 2.0;
    c += src.SampleLevel(samp, i.uv + float2(0.0, -h.y * 2.0), 0);
    c += src.SampleLevel(samp, i.uv + float2(-h.x, -h.y), 0) * 2.0;
    return float4(c.rgb / 12.0, 1);
}

// ---------------------------------------------------------------- glass
cbuffer GlassCB : register(b1) {
    float2 targetSize;
    float2 screenOrigin;   // screen px of local (0,0), relative to the monitor origin
    float2 monitorSize;
    float2 lightDir;
};
struct Shape {
    float4 rect;   // x0 y0 x1 y1
    float4 tint;   // straight alpha
    float4 p0;     // radius, opacity, refraction, rim
    float4 p1;     // shadow, saturation, brightness, unused
};
cbuffer ShapesCB : register(b2) { Shape shapes[32]; };
Texture2D backdrop : register(t1);

struct GOut { float4 pos : SV_Position; float2 local : TEXCOORD0; nointerpolation uint id : TEXCOORD1; };

GOut VS_Glass(uint vid : SV_VertexID) {
    GOut o;
    uint id = vid / 6;
    uint c = vid % 6;
    Shape s = shapes[id];
    float pad = 2.0 + 30.0 * saturate(s.p1.x);
    float4 r = s.rect + float4(-pad, -pad, pad, pad + 10.0 * saturate(s.p1.x));
    float2 corner = float2((c == 1 || c == 4 || c == 5) ? 1.0 : 0.0, (c == 2 || c == 3 || c == 5) ? 1.0 : 0.0);
    float2 p = lerp(r.xy, r.zw, corner);
    o.local = p;
    o.id = id;
    o.pos = float4(p / targetSize * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float sdRoundRect(float2 p, float2 b, float r) {
    float2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float3 sampleBackdrop(float2 screenPx) {
    return backdrop.SampleLevel(samp, saturate(screenPx / monitorSize), 0).rgb;
}

float4 PS_Glass(GOut i) : SV_Target {
    Shape s = shapes[i.id];
    float2 c = (s.rect.xy + s.rect.zw) * 0.5;
    float2 b = max((s.rect.zw - s.rect.xy) * 0.5, 0.5);
    float r = min(s.p0.x, min(b.x, b.y));
    float2 p = i.local - c;
    float d = sdRoundRect(p, b, r);
    float opacity = s.p0.y;

    float cover = saturate(0.5 - d);
    float shadowA = 0.0;
    if (s.p1.x > 0.0) {
        float ds = sdRoundRect(p - float2(0.0, 7.0), b, r);
        shadowA = s.p1.x * 0.32 * (1.0 - smoothstep(-6.0, 28.0, ds));
        shadowA *= (1.0 - cover);
    }
    if (cover <= 0.0) return float4(0, 0, 0, shadowA * opacity);

    float e = 0.75;
    float2 g = float2(sdRoundRect(p + float2(e, 0), b, r) - sdRoundRect(p - float2(e, 0), b, r),
                      sdRoundRect(p + float2(0, e), b, r) - sdRoundRect(p - float2(0, e), b, r));
    float2 n = g / max(length(g), 1e-4);

    float bevel = clamp(r * 0.9, 6.0, 24.0);
    float inside = saturate(-d / bevel);
    float edge = 1.0 - inside;
    float disp = s.p0.z * edge * edge * (3.0 - 2.0 * edge);

    float2 screen = screenOrigin + i.local;
    float2 sp = screen - n * disp;
    float ca = disp * 0.10;
    float3 col;
    col.r = sampleBackdrop(sp - n * ca).r;
    col.g = sampleBackdrop(sp).g;
    col.b = sampleBackdrop(sp + n * ca).b;

    float l = dot(col, float3(0.299, 0.587, 0.114));
    col = lerp(l.xxx, col, s.p1.y) * s.p1.z;
    col = lerp(col, s.tint.rgb, s.tint.a);

    // Rim light: a thin specular line along the edge, brightest where the edge faces the light.
    float rimStrength = s.p0.w;
    float rimLine = saturate(1.0 - abs(d + 0.85) / 1.1);
    float facing = abs(dot(n, normalize(lightDir)));
    float rimA = rimStrength * rimLine * (0.30 + 0.70 * pow(facing, 1.6));
    float innerGlow = rimStrength * 0.10 * pow(edge, 4.0);
    col += rimA * 0.85 + innerGlow;

    float a = cover * opacity;
    return float4(col * a, a + shadowA * opacity * (1.0 - a));
}
)HLSL";

struct GlassCB {
    float targetSize[2];
    float screenOrigin[2];
    float monitorSize[2];
    float lightDir[2];
};
struct ShapeGpu {
    float rect[4];
    float tint[4];
    float p0[4];
    float p1[4];
};
struct BlurCB {
    float texel[2];
    float pad[2];
};
constexpr int kMaxHoles = 64;
struct HoleCB {
    float holes[kMaxHoles][4];
    float info[4];
};

struct RT {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    UINT w = 0, h = 0;
};

bool make_rt(RT& rt, UINT w, UINT h) {
    auto* dev = G().d3d.Get();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = std::max(1u, w);
    td.Height = std::max(1u, h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &rt.tex))) return false;
    dev->CreateRenderTargetView(rt.tex.Get(), nullptr, &rt.rtv);
    dev->CreateShaderResourceView(rt.tex.Get(), nullptr, &rt.srv);
    rt.w = td.Width;
    rt.h = td.Height;
    return true;
}

ComPtr<ID3DBlob> compile(const char* entry, const char* target) {
    ComPtr<ID3DBlob> code, err;
    HRESULT hr = D3DCompile(kShaderSrc, strlen(kShaderSrc), "ada_glass", nullptr, nullptr, entry, target,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) {
        ADA_LOG(L"shader %S compile failed: %S", entry, err ? (const char*)err->GetBufferPointer() : "?");
        return nullptr;
    }
    return code;
}

// Region of the monitor where only the desktop is behind our capture-excluded windows.
// Returns the number of rects written (UV space of the monitor, x0 y0 x1 y1).
int compute_holes(float (*out)[4], int maxN, RECT mon) {
    struct Ctx {
        HRGN ours, others;
        DWORD pid;
    } ctx{CreateRectRgn(0, 0, 0, 0), CreateRectRgn(0, 0, 0, 0), GetCurrentProcessId()};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto& x = *reinterpret_cast<Ctx*>(lp);
            if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
            BOOL cloaked = FALSE;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked) return TRUE;
            wchar_t cls[32];
            GetClassNameW(h, cls, 32);
            if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return TRUE; // the desktop itself
            LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            DWORD aff = 0;
            bool ourExcluded = pid == x.pid && GetWindowDisplayAffinity(h, &aff) && aff != 0;
            if (!ourExcluded && (ex & WS_EX_TRANSPARENT)) return TRUE; // click-through overlays
            if (!ourExcluded && (ex & WS_EX_LAYERED)) {
                BYTE alpha = 255;
                DWORD flags = 0;
                if (GetLayeredWindowAttributes(h, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0) return TRUE;
            }
            RECT r{};
            if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
            if (r.right <= r.left || r.bottom <= r.top) return TRUE;
            HRGN rg = CreateRectRgnIndirect(&r);
            CombineRgn(ourExcluded ? x.ours : x.others, ourExcluded ? x.ours : x.others, rg, RGN_OR);
            DeleteObject(rg);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    CombineRgn(ctx.ours, ctx.ours, ctx.others, RGN_DIFF);
    int n = 0;
    DWORD bytes = GetRegionData(ctx.ours, 0, nullptr);
    if (bytes) {
        std::vector<BYTE> buf(bytes);
        auto* rd = reinterpret_cast<RGNDATA*>(buf.data());
        if (GetRegionData(ctx.ours, bytes, rd)) {
            auto* rs = reinterpret_cast<RECT*>(rd->Buffer);
            float mw = (float)(mon.right - mon.left), mh = (float)(mon.bottom - mon.top);
            DWORD count = rd->rdh.nCount;
            if ((int)count > maxN) { // too fragmented: fall back to the bounding box
                rs = &rd->rdh.rcBound;
                count = 1;
            }
            for (DWORD i = 0; i < count; ++i, ++n) {
                out[n][0] = (rs[i].left - mon.left) / mw;
                out[n][1] = (rs[i].top - mon.top) / mh;
                out[n][2] = (rs[i].right - mon.left) / mw;
                out[n][3] = (rs[i].bottom - mon.top) / mh;
            }
        }
    }
    DeleteObject(ctx.ours);
    DeleteObject(ctx.others);
    return n;
}

} // namespace

struct Backdrop::Impl {
    int users = 0;
    ULONGLONG lastRelease = 0;
    bool pipelineReady = false;
    bool pipelineFailed = false;

    // pipeline
    ComPtr<ID3D11VertexShader> vsFull, vsGlass;
    ComPtr<ID3D11PixelShader> psCopy, psDown, psUp, psGlass;
    ComPtr<ID3D11Buffer> cbBlur, cbGlass, cbShapes, cbHoles;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blendPremul;
    ComPtr<ID3D11RasterizerState> rasterScissor;

    // capture
    ComPtr<IDXGIOutputDuplication> dup;
    ULONGLONG dupRetryAt = 0;
    RECT monitor{};
    ComPtr<ID3D11Texture2D> full; // copy of the desktop
    ComPtr<ID3D11ShaderResourceView> fullSrv;
    ComPtr<ID3D11Texture2D> wall; // wallpaper, cover-fit to the monitor
    ComPtr<ID3D11ShaderResourceView> wallSrv;
    bool wallTried = false;
    RT half, quarter, eighth, result;
    RT wallResult;            // blurred wallpaper for GlassShape::wallpaperOnly
    bool wallBlurred = false;
    bool haveImage = false;
    bool wallpaperLoaded = false;
    bool forceWallpaper = false;
    ULONGLONG lastBlur = 0;
    bool pendingBlur = false;

    // render-target view cache for DComp surfaces
    ID3D11Texture2D* lastTarget = nullptr;
    ComPtr<ID3D11RenderTargetView> lastRtv;

    bool init_pipeline() {
        if (pipelineReady) return true;
        if (pipelineFailed) return false;
        auto* dev = G().d3d.Get();
        auto vsF = compile("VS_Full", "vs_4_0");
        auto vsG = compile("VS_Glass", "vs_4_0");
        auto pC = compile("PS_Copy", "ps_4_0");
        auto pD = compile("PS_Down", "ps_4_0");
        auto pU = compile("PS_Up", "ps_4_0");
        auto pG = compile("PS_Glass", "ps_4_0");
        if (!vsF || !vsG || !pC || !pD || !pU || !pG) {
            pipelineFailed = true;
            return false;
        }
        dev->CreateVertexShader(vsF->GetBufferPointer(), vsF->GetBufferSize(), nullptr, &vsFull);
        dev->CreateVertexShader(vsG->GetBufferPointer(), vsG->GetBufferSize(), nullptr, &vsGlass);
        dev->CreatePixelShader(pC->GetBufferPointer(), pC->GetBufferSize(), nullptr, &psCopy);
        dev->CreatePixelShader(pD->GetBufferPointer(), pD->GetBufferSize(), nullptr, &psDown);
        dev->CreatePixelShader(pU->GetBufferPointer(), pU->GetBufferSize(), nullptr, &psUp);
        dev->CreatePixelShader(pG->GetBufferPointer(), pG->GetBufferSize(), nullptr, &psGlass);

        auto mkcb = [&](UINT size, ComPtr<ID3D11Buffer>& out) {
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = (size + 15) & ~15u;
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            dev->CreateBuffer(&bd, nullptr, &out);
        };
        mkcb(sizeof(BlurCB), cbBlur);
        mkcb(sizeof(GlassCB), cbGlass);
        mkcb(sizeof(ShapeGpu) * 32, cbShapes);
        mkcb(sizeof(HoleCB), cbHoles);

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&sd, &sampler);

        D3D11_BLEND_DESC bl{};
        bl.RenderTarget[0].BlendEnable = TRUE;
        bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        dev->CreateBlendState(&bl, &blendPremul);

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.ScissorEnable = TRUE;
        rd.DepthClipEnable = TRUE;
        dev->CreateRasterizerState(&rd, &rasterScissor);

        HMONITOR hm = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(hm, &mi);
        monitor = mi.rcMonitor;
        UINT mw = monitor.right - monitor.left, mh = monitor.bottom - monitor.top;
        make_rt(half, mw / 2, mh / 2);
        make_rt(quarter, mw / 4, mh / 4);
        make_rt(eighth, mw / 8, mh / 8);
        make_rt(result, mw / 4, mh / 4);
        make_rt(wallResult, mw / 4, mh / 4);
        pipelineReady = true;
        return true;
    }

    void create_dup() {
        dup.Reset();
        ULONGLONG now = GetTickCount64();
        if (now < dupRetryAt) return;
        HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        ComPtr<IDXGIOutput> out;
        for (UINT j = 0; G().adapter->EnumOutputs(j, &out) != DXGI_ERROR_NOT_FOUND; ++j) {
            DXGI_OUTPUT_DESC od{};
            out->GetDesc(&od);
            if (od.Monitor == primary) break;
            out.Reset();
        }
        ComPtr<IDXGIOutput1> out1;
        if (!out || FAILED(out.As(&out1))) {
            dupRetryAt = now + 30000;
            return;
        }
        HRESULT hr = out1->DuplicateOutput(G().d3d.Get(), &dup);
        if (FAILED(hr)) {
            ADA_LOG(L"DuplicateOutput failed 0x%08X, using wallpaper backdrop", (unsigned)hr);
            dupRetryAt = now + 5000;
        }
    }

    void load_wallpaper() {
        wallpaperLoaded = true;
        build_wallpaper();
        full = wall;
        fullSrv = wallSrv;
        pendingBlur = true;
    }

    void build_wallpaper() {
        if (wallTried) return;
        wallTried = true;
        std::wstring path = Backdrop::wallpaper_path();
        UINT mw = monitor.right - monitor.left, mh = monitor.bottom - monitor.top;
        ComPtr<IWICBitmapSource> img;
        if (!path.empty()) img = decode_image_file(path, std::max(mw, mh));
        std::vector<uint32_t> px((size_t)mw * mh);
        if (img) {
            // Cover-fit the wallpaper into the monitor rect (CPU, once).
            UINT iw = 0, ih = 0;
            img->GetSize(&iw, &ih);
            std::vector<uint32_t> ipx((size_t)iw * ih);
            img->CopyPixels(nullptr, iw * 4, (UINT)(ipx.size() * 4), reinterpret_cast<BYTE*>(ipx.data()));
            float s = std::max((float)mw / iw, (float)mh / ih);
            float ox = (iw * s - mw) * 0.5f, oy = (ih * s - mh) * 0.5f;
            for (UINT y = 0; y < mh; ++y) {
                UINT sy = std::min(ih - 1, (UINT)((y + oy) / s));
                for (UINT x = 0; x < mw; ++x) {
                    UINT sx = std::min(iw - 1, (UINT)((x + ox) / s));
                    px[(size_t)y * mw + x] = ipx[(size_t)sy * iw + sx];
                }
            }
        } else {
            DWORD c = GetSysColor(COLOR_DESKTOP);
            uint32_t bgra = 0xFF000000u | (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
            std::fill(px.begin(), px.end(), bgra);
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = mw;
        td.Height = mh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{px.data(), mw * 4, 0};
        wall.Reset();
        wallSrv.Reset();
        if (SUCCEEDED(G().d3d->CreateTexture2D(&td, &init, &wall)))
            G().d3d->CreateShaderResourceView(wall.Get(), nullptr, &wallSrv);
    }

    bool ensure_full(const D3D11_TEXTURE2D_DESC& srcDesc) {
        if (full == wall) { // was showing the wallpaper fallback: never copy captures into it
            full.Reset();
            fullSrv.Reset();
        }
        if (full) {
            D3D11_TEXTURE2D_DESC fd{};
            full->GetDesc(&fd);
            if (fd.Width == srcDesc.Width && fd.Height == srcDesc.Height && fd.Format == srcDesc.Format &&
                (fd.BindFlags & D3D11_BIND_SHADER_RESOURCE))
                return true;
        }
        D3D11_TEXTURE2D_DESC td = srcDesc;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = 0;
        td.MiscFlags = 0;
        full.Reset();
        fullSrv.Reset();
        if (FAILED(G().d3d->CreateTexture2D(&td, nullptr, &full))) return false;
        return SUCCEEDED(G().d3d->CreateShaderResourceView(full.Get(), nullptr, &fullSrv));
    }

    void pass(ID3D11ShaderResourceView* in, UINT inW, UINT inH, RT& out, ID3D11PixelShader* ps) {
        auto* ctx = G().ctx.Get();
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(ctx->Map(cbBlur.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            auto* cb = (BlurCB*)m.pData;
            cb->texel[0] = 1.f / inW;
            cb->texel[1] = 1.f / inH;
            ctx->Unmap(cbBlur.Get(), 0);
        }
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx->PSSetShaderResources(0, 1, &nullSrv);
        ctx->OMSetRenderTargets(1, out.rtv.GetAddressOf(), nullptr);
        D3D11_VIEWPORT vp{0, 0, (float)out.w, (float)out.h, 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &in);
        ctx->Draw(3, 0);
    }

    // Desktop areas covered only by our capture-excluded windows: there the capture is black.
    HoleCB holes{};
    ULONGLONG holesAt = 0; // 0 = recompute (our own windows changed)
    void update_holes() {
        // Walking all windows is too costly for every video frame behind the glass.
        const ULONGLONG now = GetTickCount64();
        if (!holesAt || now - holesAt >= 120) {
            holes = HoleCB{};
            if (full && full != wall) {
                build_wallpaper();
                if (wallSrv) holes.info[0] = (float)compute_holes(holes.holes, kMaxHoles, monitor);
            }
            holesAt = now;
        }
        const HoleCB& cb = holes;
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(G().ctx->Map(cbHoles.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            memcpy(m.pData, &cb, sizeof(cb));
            G().ctx->Unmap(cbHoles.Get(), 0);
        }
    }

    void blur() {
        if (!fullSrv) return;
        auto* ctx = G().ctx.Get();
        D3D11_TEXTURE2D_DESC fd{};
        full->GetDesc(&fd);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(vsFull.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, cbBlur.GetAddressOf());
        ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        ctx->RSSetState(nullptr);
        update_holes();
        ctx->PSSetConstantBuffers(3, 1, cbHoles.GetAddressOf());
        ctx->PSSetShaderResources(2, 1, wallSrv.GetAddressOf());
        pass(fullSrv.Get(), fd.Width, fd.Height, half, psCopy.Get());
        ID3D11ShaderResourceView* nullWall = nullptr;
        ctx->PSSetShaderResources(2, 1, &nullWall);
        pass(half.srv.Get(), half.w, half.h, quarter, psDown.Get());
        pass(quarter.srv.Get(), quarter.w, quarter.h, eighth, psDown.Get());
        pass(eighth.srv.Get(), eighth.w, eighth.h, result, psUp.Get());
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx->PSSetShaderResources(0, 1, &nullSrv);
        ID3D11RenderTargetView* nullRtv = nullptr;
        ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
        haveImage = true;
        pendingBlur = false;
        lastBlur = GetTickCount64();
    }

    // One-off blur of the wallpaper (static glass). Uses the shared intermediates, so it must not run
    // in the middle of blur().
    bool blur_wall() {
        if (wallBlurred) return true;
        if (!init_pipeline()) return false;
        build_wallpaper();
        if (!wallSrv) return false;
        auto* ctx = G().ctx.Get();
        D3D11_TEXTURE2D_DESC wd{};
        wall->GetDesc(&wd);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(vsFull.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, cbBlur.GetAddressOf());
        ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        ctx->RSSetState(nullptr);
        HoleCB none{};
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(ctx->Map(cbHoles.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            memcpy(m.pData, &none, sizeof(none));
            ctx->Unmap(cbHoles.Get(), 0);
        }
        ctx->PSSetConstantBuffers(3, 1, cbHoles.GetAddressOf());
        pass(wallSrv.Get(), wd.Width, wd.Height, half, psCopy.Get());
        pass(half.srv.Get(), half.w, half.h, quarter, psDown.Get());
        pass(quarter.srv.Get(), quarter.w, quarter.h, eighth, psDown.Get());
        pass(eighth.srv.Get(), eighth.w, eighth.h, wallResult, psUp.Get());
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx->PSSetShaderResources(0, 1, &nullSrv);
        ID3D11RenderTargetView* nullRtv = nullptr;
        ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
        wallBlurred = true;
        // The live blur shares the intermediates: make sure it is redone before next use.
        pendingBlur = true;
        return true;
    }

    bool poll() {
        if (!init_pipeline()) return false;
        if (!dup && !forceWallpaper) create_dup();
        bool changed = false;
        if (dup) {
            DXGI_OUTDUPL_FRAME_INFO info{};
            ComPtr<IDXGIResource> res;
            HRESULT hr = dup->AcquireNextFrame(0, &info, &res);
            if (SUCCEEDED(hr)) {
                if (info.LastPresentTime.QuadPart != 0 && res) {
                    ComPtr<ID3D11Texture2D> tex;
                    if (SUCCEEDED(res.As(&tex))) {
                        D3D11_TEXTURE2D_DESC sd{};
                        tex->GetDesc(&sd);
                        if (ensure_full(sd)) {
                            G().ctx->CopyResource(full.Get(), tex.Get());
                            pendingBlur = true;
                        }
                    }
                }
                dup->ReleaseFrame();
            } else if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
                dup.Reset();
            } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
                dup.Reset();
                dupRetryAt = GetTickCount64() + 2000;
            }
        }
        if (!dup && !full && !wallpaperLoaded) load_wallpaper();
        // Throttle re-blurs to ~30 Hz; video playing behind glass won't cost more than that.
        if (pendingBlur && (GetTickCount64() - lastBlur >= 30 || !haveImage)) {
            blur();
            changed = true;
        }
        return changed;
    }

    void reset() {
        dup.Reset();
        full.Reset();
        fullSrv.Reset();
        half = quarter = eighth = result = wallResult = RT{};
        wallBlurred = false;
        wall.Reset();
        wallSrv.Reset();
        wallTried = false;
        cbHoles.Reset();
        vsFull.Reset();
        vsGlass.Reset();
        psCopy.Reset();
        psDown.Reset();
        psUp.Reset();
        psGlass.Reset();
        cbBlur.Reset();
        cbGlass.Reset();
        cbShapes.Reset();
        sampler.Reset();
        blendPremul.Reset();
        rasterScissor.Reset();
        lastRtv.Reset();
        lastTarget = nullptr;
        pipelineReady = false;
        haveImage = false;
        wallpaperLoaded = false;
    }
};

Backdrop& Backdrop::get() {
    static Backdrop b;
    return b;
}
Backdrop::Impl& Backdrop::impl() {
    if (!d) d = new Impl();
    return *d;
}
void Backdrop::acquire() {
    auto& i = impl();
    i.users++;
    i.holesAt = 0;
    i.pendingBlur = true; // the set of our windows changed: recompute the desktop holes
}
void Backdrop::release() {
    auto& i = impl();
    if (i.users > 0 && --i.users == 0) {
        i.lastRelease = GetTickCount64();
        // Free the duplication right away: it keeps DWM doing extra work while alive.
        i.dup.Reset();
    }
}
bool Backdrop::active() const { return d && d->users > 0; }
bool Backdrop::poll() { return active() ? impl().poll() : false; }
void Backdrop::reset() {
    if (d) d->reset();
}
std::wstring Backdrop::wallpaper_path() {
    if (demo_on() && GetFileAttributesW(demo_file(L"wallpaper.png").c_str()) != INVALID_FILE_ATTRIBUTES)
        return demo_file(L"wallpaper.png");
    std::wstring path;
    ComPtr<IDesktopWallpaper> wp;
    if (SUCCEEDED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&wp)))) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(wp->GetMonitorDevicePathAt(0, &id))) {
            LPWSTR p = nullptr;
            if (SUCCEEDED(wp->GetWallpaper(id, &p)) && p) {
                path = p;
                CoTaskMemFree(p);
            }
            CoTaskMemFree(id);
        }
    }
    return path;
}

void Backdrop::set_force_wallpaper(bool on) {
    auto& i = impl();
    if (i.forceWallpaper == on) return;
    i.forceWallpaper = on;
    i.dup.Reset();
    i.full.Reset();
    i.fullSrv.Reset();
    i.wallpaperLoaded = false;
    i.haveImage = false;
}

void Backdrop::wallpaper_changed() {
    if (d) {
        d->wallpaperLoaded = false;
        if (!d->dup) d->full.Reset();
        d->wall.Reset();
        d->wallSrv.Reset();
        d->wallTried = false;
        d->wallBlurred = false;
        d->holesAt = 0;
        d->pendingBlur = true;
    }
}

void draw_glass(ID2D1DeviceContext* dc, POINT screenOrigin, const GlassShape* shapes, int count,
                D2D1_POINT_2F targetOffset, D2D1_SIZE_U surfaceSize) {
    if (count <= 0) return;
    auto& bd = Backdrop::get().impl();
    if (!bd.init_pipeline()) return;
    const bool staticGlass = shapes[0].wallpaperOnly;
    if (staticGlass) {
        if (!bd.blur_wall()) return;
    } else if (!bd.haveImage) {
        bd.poll();
        if (!bd.haveImage) return;
    }
    if (FAILED(dc->Flush())) return;

    ComPtr<ID2D1Image> img;
    dc->GetTarget(&img);
    ComPtr<ID2D1Bitmap1> bmp;
    if (!img || FAILED(img.As(&bmp))) return;
    ComPtr<IDXGISurface> surf;
    if (FAILED(bmp->GetSurface(&surf))) return;
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(surf.As(&tex))) return;
    if (tex.Get() != bd.lastTarget) {
        bd.lastRtv.Reset();
        if (FAILED(G().d3d->CreateRenderTargetView(tex.Get(), nullptr, &bd.lastRtv))) return;
        bd.lastTarget = tex.Get();
    }

    auto* ctx = G().ctx.Get();
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ctx->Map(bd.cbGlass.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        auto* cb = (GlassCB*)m.pData;
        cb->targetSize[0] = (float)surfaceSize.width;
        cb->targetSize[1] = (float)surfaceSize.height;
        cb->screenOrigin[0] = (float)(screenOrigin.x - bd.monitor.left);
        cb->screenOrigin[1] = (float)(screenOrigin.y - bd.monitor.top);
        cb->monitorSize[0] = (float)(bd.monitor.right - bd.monitor.left);
        cb->monitorSize[1] = (float)(bd.monitor.bottom - bd.monitor.top);
        cb->lightDir[0] = -0.70f;
        cb->lightDir[1] = -0.72f;
        ctx->Unmap(bd.cbGlass.Get(), 0);
    }
    for (int base = 0; base < count; base += 32) {
        int n = std::min(32, count - base);
        if (SUCCEEDED(ctx->Map(bd.cbShapes.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            auto* sg = (ShapeGpu*)m.pData;
            for (int k = 0; k < n; ++k) {
                const GlassShape& s = shapes[base + k];
                sg[k] = ShapeGpu{{s.rect.left, s.rect.top, s.rect.right, s.rect.bottom},
                                 {s.tint.r, s.tint.g, s.tint.b, s.tint.a},
                                 {s.radius, s.opacity, s.refraction, s.rim},
                                 {s.shadow, s.saturation, s.brightness, 0}};
            }
            ctx->Unmap(bd.cbShapes.Get(), 0);
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(bd.vsGlass.Get(), nullptr, 0);
        ctx->PSSetShader(bd.psGlass.Get(), nullptr, 0);
        ID3D11Buffer* cbs[3] = {bd.cbBlur.Get(), bd.cbGlass.Get(), bd.cbShapes.Get()};
        ctx->VSSetConstantBuffers(0, 3, cbs);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ID3D11ShaderResourceView* srvs[2] = {nullptr, staticGlass ? bd.wallResult.srv.Get() : bd.result.srv.Get()};
        ctx->PSSetShaderResources(0, 2, srvs);
        ctx->PSSetSamplers(0, 1, bd.sampler.GetAddressOf());
        ctx->OMSetBlendState(bd.blendPremul.Get(), nullptr, 0xFFFFFFFF);
        ctx->RSSetState(bd.rasterScissor.Get());
        ctx->OMSetRenderTargets(1, bd.lastRtv.GetAddressOf(), nullptr);
        D3D11_VIEWPORT vp{targetOffset.x, targetOffset.y, (float)surfaceSize.width, (float)surfaceSize.height, 0, 1};
        ctx->RSSetViewports(1, &vp);
        D3D11_RECT sc{(LONG)targetOffset.x, (LONG)targetOffset.y, (LONG)(targetOffset.x + surfaceSize.width),
                      (LONG)(targetOffset.y + surfaceSize.height)};
        ctx->RSSetScissorRects(1, &sc);
        ctx->Draw(6 * n, 0);
    }
    ID3D11ShaderResourceView* nulls[2] = {nullptr, nullptr};
    ctx->PSSetShaderResources(0, 2, nulls);
    ID3D11RenderTargetView* nullRtv = nullptr;
    ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
    ctx->RSSetState(nullptr);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}

} // namespace ada::gfx
