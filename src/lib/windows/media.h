#pragma once
// Now-playing information and transport control through the Windows System Media Transport
// Controls session manager (works with Spotify, browsers, Groove, VLC, ...).
#include <functional>
#include <memory>
#include <string>

struct IWICBitmapSource;

namespace ada::sys {

struct MediaInfo {
    bool hasSession = false;
    bool playing = false;
    std::wstring title, artist, album, app;
    int positionMs = 0;      // at `stampTick`
    int durationMs = 0;
    unsigned long long stampTick = 0; // GetTickCount64() when positionMs was valid
    bool canPrev = false, canNext = false, canSeek = false;
    unsigned artVersion = 0; // increments when the artwork changes
};

// The few facts the frame loop needs all the time, without copying strings.
struct MediaFlags {
    bool hasSession = false, playing = false, hasTitle = false;
};

class Media {
public:
    Media();
    ~Media();
    bool init();
    void shutdown();

    MediaInfo info() const;
    MediaFlags flags() const;
    int live_position_ms() const;                  // extrapolated while playing
    Microsoft::WRL::ComPtr<IWICBitmapSource> artwork() const; // may be null
    uint32_t accent() const;                       // 0xRRGGBB vivid colour from artwork (0 if none)

    void play_pause();
    void next();
    void previous();
    void seek(int ms);

    std::function<void()> on_changed;   // UI thread: metadata / playback state changed
    std::function<void()> on_artwork;   // UI thread: artwork & accent ready

private:
    struct Impl;
    std::shared_ptr<Impl> d;
};

// Picks a vivid, legible accent colour from premultiplied BGRA pixels. Returns 0xRRGGBB.
uint32_t vivid_color(const uint8_t* bgra, int w, int h, int stride);

} // namespace ada::sys
