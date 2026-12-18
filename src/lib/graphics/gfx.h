#pragma once
// Shared GPU / text / imaging objects. One D3D11 device (on the adapter that drives the
// primary monitor), one D2D device, one DirectComposition device, DirectWrite with the
// bundled Inter + Fluent icon fonts.

namespace ada::gfx {

struct Context {
    ComPtr<ID3D11Device> d3d;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIDevice1> dxgi;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID2D1Factory3> d2dFactory;
    ComPtr<ID2D1Device2> d2dDevice;
    ComPtr<IDCompositionDesktopDevice> dcomp;
    ComPtr<IDWriteFactory5> dw;
    ComPtr<IDWriteFontCollection1> fonts;
    ComPtr<IWICImagingFactory2> wic;
    std::wstring textFamily = L"Inter";
    std::wstring iconRegularFamily;
    std::wstring iconFilledFamily;
    bool deviceLost = false;
};

Context& G();
bool init();
void shutdown();

// Returns true if the device was removed (caller should restart the renderer).
bool check_device(HRESULT hr);

enum class Weight { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };

// Cached text formats (size in DIPs * scale already applied by the caller = pixels).
IDWriteTextFormat* text_format(float sizePx, Weight w);
IDWriteTextFormat* icon_format(float sizePx, bool filled);

// Decode an encoded image (PNG/JPEG...) from memory into a premultiplied BGRA WIC bitmap.
ComPtr<IWICBitmapSource> decode_image(const uint8_t* data, size_t size, UINT maxEdge);
ComPtr<IWICBitmapSource> decode_image_file(const std::wstring& path, UINT maxEdge);

// Creates a GPU bitmap (usable by every device context of our D2D device). UI thread only.
ComPtr<ID2D1Bitmap1> make_bitmap(IWICBitmapSource* src);

// Shell thumbnail / icon of a file (premultiplied BGRA), any thread.
ComPtr<IWICBitmapSource> file_thumbnail(const std::wstring& path, int sizePx);

} // namespace ada::gfx
