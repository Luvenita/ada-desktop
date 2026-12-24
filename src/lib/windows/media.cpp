#include "pch.h"
#include "lib/windows/media.h"
#include "lib/runtime/dispatch.h"
#include "lib/graphics/gfx.h"
#include "lib/runtime/log.h"
#include "config/demo.h"

#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

namespace ada::sys {

namespace MC = winrt::Windows::Media::Control;
namespace SS = winrt::Windows::Storage::Streams;

struct Media::Impl : std::enable_shared_from_this<Media::Impl> {
    mutable std::mutex mx;
    MediaInfo info;
    ComPtr<IWICBitmapSource> art;
    uint32_t accent = 0;
    std::wstring artKey;
    ULONGLONG artKeyStamp = 0;   // when artKey last changed
    uint64_t artHash = 0;        // hash of the encoded thumbnail currently shown

    MC::GlobalSystemMediaTransportControlsSessionManager mgr{nullptr};
    MC::GlobalSystemMediaTransportControlsSession session{nullptr};
    winrt::event_token tokSessionChanged{};
    MC::GlobalSystemMediaTransportControlsSession::MediaPropertiesChanged_revoker revProps;
    MC::GlobalSystemMediaTransportControlsSession::PlaybackInfoChanged_revoker revPlayback;
    MC::GlobalSystemMediaTransportControlsSession::TimelinePropertiesChanged_revoker revTimeline;

    std::atomic<bool> alive{true};
    std::atomic<bool> refreshQueued{false};
    std::atomic<bool> propsStale{true}; // title / artist may have changed: read them again
    std::atomic<bool> notifyQueued{false};
    Media* owner = nullptr; // only touched on UI thread

    void notify() {
        if (notifyQueued.exchange(true)) return;
        auto self = shared_from_this();
        ui_post([self] {
            self->notifyQueued = false;
            if (self->alive && self->owner && self->owner->on_changed) self->owner->on_changed();
        });
    }

    void queue_refresh(bool props) {
        if (props) propsStale = true;
        if (refreshQueued.exchange(true)) return;
        auto self = shared_from_this();
        bg_run([self] {
            self->refreshQueued = false;
            if (self->alive) self->refresh();
        });
    }

    void bind_session() { // bg thread
        revProps.revoke();
        revPlayback.revoke();
        revTimeline.revoke();
        session = mgr ? mgr.GetCurrentSession() : nullptr;
        if (session) {
            std::weak_ptr<Impl> w = weak_from_this();
            revProps = session.MediaPropertiesChanged(winrt::auto_revoke, [w](auto&&, auto&&) {
                if (auto s = w.lock()) s->queue_refresh(true);
            });
            revPlayback = session.PlaybackInfoChanged(winrt::auto_revoke, [w](auto&&, auto&&) {
                if (auto s = w.lock()) s->queue_refresh(true);
            });
            // Players send this every few seconds just to report the position.
            revTimeline = session.TimelinePropertiesChanged(winrt::auto_revoke, [w](auto&&, auto&&) {
                if (auto s = w.lock()) s->queue_refresh(false);
            });
        }
        propsStale = true;
        refresh();
    }

    void refresh() { // bg thread
        MediaInfo ni;
        auto s = session;
        if (!s) {
            {
                std::lock_guard lk(mx);
                info = ni;
                art.Reset();
                accent = 0;
                artKey.clear();
            }
            notify();
            return;
        }
        try {
            ni.hasSession = true;
            ni.app = std::wstring(s.SourceAppUserModelId());
            auto pb = s.GetPlaybackInfo();
            ni.playing = pb.PlaybackStatus() == MC::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
            auto ctl = pb.Controls();
            ni.canNext = ctl.IsNextEnabled();
            ni.canPrev = ctl.IsPreviousEnabled();
            ni.canSeek = ctl.IsPlaybackPositionEnabled();

            auto tl = s.GetTimelineProperties();
            auto start = tl.StartTime();
            auto end = tl.EndTime();
            auto pos = tl.Position();
            ni.durationMs = (int)std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
            int posMs = (int)std::chrono::duration_cast<std::chrono::milliseconds>(pos - start).count();
            // Timeline is a snapshot taken at LastUpdatedTime: advance it to "now".
            auto updated = tl.LastUpdatedTime();
            auto now = winrt::clock::now();
            if (ni.playing && updated.time_since_epoch().count() > 0) {
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - updated).count();
                if (elapsed > 0 && elapsed < 6 * 3600 * 1000) posMs += (int)elapsed;
            }
            if (ni.durationMs > 0) posMs = std::clamp(posMs, 0, ni.durationMs);
            ni.positionMs = std::max(0, posMs);
            ni.stampTick = GetTickCount64();

            // Position only: keep the texts and the picture. For a while after a track change (longer
            // when no picture arrived yet) everything is read again, see `reload` below.
            if (!propsStale.exchange(false)) {
                std::lock_guard lk(mx);
                const ULONGLONG age = GetTickCount64() - artKeyStamp;
                if (info.hasSession && info.app == ni.app && age >= (art ? 6000u : 30000u)) {
                    ni.title = info.title;
                    ni.artist = info.artist;
                    ni.album = info.album;
                    ni.artVersion = info.artVersion;
                    info = ni;
                    notify();
                    return;
                }
            }

            auto props = s.TryGetMediaPropertiesAsync().get();
            if (props) {
                ni.title = std::wstring(props.Title());
                ni.artist = std::wstring(props.Artist());
                ni.album = std::wstring(props.AlbumTitle());
                if (ni.artist.empty()) ni.artist = std::wstring(props.AlbumArtist());
            }
            std::wstring key = ni.app + L"\x1f" + ni.title + L"\x1f" + ni.artist + L"\x1f" + ni.album;
            bool artChanged = false, reload = false;
            {
                std::lock_guard lk(mx);
                artChanged = key != artKey;
                ni.artVersion = info.artVersion + (artChanged ? 1 : 0);
                info = ni;
                if (artChanged) {
                    // Never keep showing the previous app's / track's picture while the new one loads.
                    artKey = key;
                    artKeyStamp = GetTickCount64();
                    art.Reset();
                    accent = 0;
                    artHash = 0;
                }
                // Players (Spotify, browsers) often publish the thumbnail a moment after the title:
                // re-read it for a few seconds after a change, and whenever we still have none.
                reload = artChanged || !art || GetTickCount64() - artKeyStamp < 6000;
            }
            notify();
            if (reload) load_artwork(props, key);
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"media refresh error 0x%08X", (unsigned)e.code().value);
        }
    }

    void load_artwork(MC::GlobalSystemMediaTransportControlsSessionMediaProperties const& props, const std::wstring& key) {
        ComPtr<IWICBitmapSource> bmp;
        uint32_t acc = 0;
        uint64_t hash = 0;
        try {
            auto ref = props ? props.Thumbnail() : nullptr;
            if (ref) {
                auto stream = ref.OpenReadAsync().get();
                uint32_t size = (uint32_t)std::min<uint64_t>(stream.Size(), 16u << 20);
                if (size) {
                    SS::DataReader reader(stream);
                    reader.LoadAsync(size).get();
                    std::vector<uint8_t> bytes(size);
                    reader.ReadBytes(bytes);
                    uint64_t h = 1469598103934665603ull;
                    for (size_t i = 0; i < bytes.size(); i += 7) h = (h ^ bytes[i]) * 1099511628211ull;
                    h ^= bytes.size();
                    {
                        std::lock_guard lk(mx);
                        if (artKey != key || (art && h == artHash)) return; // stale or unchanged
                    }
                    hash = h;
                    bmp = gfx::decode_image(bytes.data(), bytes.size(), 256);
                    if (bmp) {
                        UINT w = 0, ht = 0;
                        bmp->GetSize(&w, &ht);
                        std::vector<uint8_t> px((size_t)w * ht * 4);
                        if (SUCCEEDED(bmp->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data())))
                            acc = vivid_color(px.data(), (int)w, (int)ht, (int)w * 4);
                    }
                }
            }
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"artwork load error 0x%08X", (unsigned)e.code().value);
        }
        {
            std::lock_guard lk(mx);
            if (artKey != key) return; // a newer track arrived meanwhile
            if (!bmp && art) return;   // a late empty snapshot must not erase a picture we have
            art = bmp;
            accent = acc;
            artHash = hash;
        }
        auto self = shared_from_this();
        ui_post([self] {
            if (self->alive && self->owner && self->owner->on_artwork) self->owner->on_artwork();
        });
    }
};

Media::Media() : d(std::make_shared<Impl>()) { d->owner = this; }
Media::~Media() { shutdown(); }

bool Media::init() {
    auto impl = d;
    bg_run([impl] {
        try {
            impl->mgr = MC::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            if (!impl->mgr) return;
            std::weak_ptr<Impl> w = impl;
            impl->tokSessionChanged = impl->mgr.CurrentSessionChanged([w](auto&&, auto&&) {
                if (auto s = w.lock()) bg_run([s] {
                    if (s->alive) s->bind_session();
                });
            });
            impl->bind_session();
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"SMTC unavailable 0x%08X", (unsigned)e.code().value);
        }
    });
    return true;
}

void Media::shutdown() {
    if (!d) return;
    d->alive = false;
    d->owner = nullptr;
    auto impl = d;
    // Revoke on a background thread: WinRT objects were created there (MTA).
    bg_run([impl] {
        try {
            impl->revProps.revoke();
            impl->revPlayback.revoke();
            impl->revTimeline.revoke();
            if (impl->mgr && impl->tokSessionChanged.value) impl->mgr.CurrentSessionChanged(impl->tokSessionChanged);
            impl->session = nullptr;
            impl->mgr = nullptr;
        } catch (...) {
        }
    });
}

namespace {
// Demo mode (config/demo.h): a sample track instead of what is really playing.
constexpr int kDemoStartMs = 64000, kDemoDurationMs = 213000;
int demo_position_ms() {
    return (int)((kDemoStartMs + (GetTickCount64() - demo().startTick)) % kDemoDurationMs);
}
} // namespace

MediaInfo Media::info() const {
    std::lock_guard lk(d->mx);
    if (demo_on()) {
        MediaInfo i;
        i.hasSession = i.playing = i.canPrev = i.canNext = i.canSeek = true;
        i.title = L"Golden Hour";
        i.artist = L"Nova Lane";
        i.album = L"Night Signals";
        i.app = d->info.app;
        i.positionMs = demo_position_ms();
        i.stampTick = GetTickCount64();
        i.durationMs = kDemoDurationMs;
        i.artVersion = 0xDE40;
        return i;
    }
    return d->info;
}

MediaFlags Media::flags() const {
    if (demo_on()) return {true, true, true};
    std::lock_guard lk(d->mx);
    return {d->info.hasSession, d->info.playing, !d->info.title.empty()};
}

int Media::live_position_ms() const {
    if (demo_on()) return demo_position_ms();
    std::lock_guard lk(d->mx);
    const auto& i = d->info;
    if (!i.hasSession) return 0;
    long long p = i.positionMs;
    if (i.playing) p += (long long)(GetTickCount64() - i.stampTick);
    if (i.durationMs > 0) p = std::min<long long>(p, i.durationMs);
    return (int)p;
}

ComPtr<IWICBitmapSource> Media::artwork() const {
    if (demo_on()) {
        static ComPtr<IWICBitmapSource> cover = gfx::decode_image_file(demo_file(L"cover.png"), 512);
        return cover;
    }
    std::lock_guard lk(d->mx);
    return d->art;
}

uint32_t Media::accent() const {
    if (demo_on()) return 0xFF8A4C; // matches the sample cover
    std::lock_guard lk(d->mx);
    return d->accent;
}

void Media::play_pause() {
    auto impl = d;
    {
        // Optimistic UI: flip immediately, the real state arrives via PlaybackInfoChanged.
        std::lock_guard lk(d->mx);
        if (d->info.hasSession) {
            int pos = 0;
            if (d->info.playing) pos = d->info.positionMs + (int)(GetTickCount64() - d->info.stampTick);
            else pos = d->info.positionMs;
            d->info.positionMs = pos;
            d->info.stampTick = GetTickCount64();
            d->info.playing = !d->info.playing;
        }
    }
    bg_run([impl] {
        if (impl->session) impl->session.TryTogglePlayPauseAsync().get();
    });
}

void Media::next() {
    auto impl = d;
    bg_run([impl] {
        if (impl->session) impl->session.TrySkipNextAsync().get();
    });
}

void Media::previous() {
    auto impl = d;
    bg_run([impl] {
        if (impl->session) impl->session.TrySkipPreviousAsync().get();
    });
}

void Media::seek(int ms) {
    auto impl = d;
    {
        std::lock_guard lk(d->mx);
        d->info.positionMs = ms;
        d->info.stampTick = GetTickCount64();
    }
    bg_run([impl, ms] {
        if (!impl->session) return;
        auto tl = impl->session.GetTimelineProperties();
        auto target = tl.StartTime() + std::chrono::milliseconds(ms);
        impl->session.TryChangePlaybackPositionAsync(target.count()).get();
    });
}

uint32_t vivid_color(const uint8_t* bgra, int w, int h, int stride) {
    // Hue histogram weighted by saturation and brightness; pick the strongest bucket.
    constexpr int kBuckets = 36;
    double weight[kBuckets]{}, sumR[kBuckets]{}, sumG[kBuckets]{}, sumB[kBuckets]{};
    double totalR = 0, totalG = 0, totalB = 0;
    int n = 0;
    int step = std::max(1, std::min(w, h) / 48);
    for (int y = 0; y < h; y += step) {
        const uint8_t* row = bgra + (size_t)y * stride;
        for (int x = 0; x < w; x += step) {
            const uint8_t* p = row + x * 4;
            float a = p[3] / 255.f;
            if (a < 0.5f) continue;
            float b = p[0] / 255.f / a, g = p[1] / 255.f / a, r = p[2] / 255.f / a;
            totalR += r;
            totalG += g;
            totalB += b;
            ++n;
            float mx = std::max({r, g, b}), mn = std::min({r, g, b});
            float delta = mx - mn;
            if (mx < 0.15f || delta < 0.08f) continue;
            float s = delta / mx;
            float hue;
            if (mx == r) hue = std::fmod((g - b) / delta, 6.f);
            else if (mx == g) hue = (b - r) / delta + 2.f;
            else hue = (r - g) / delta + 4.f;
            hue *= 60.f;
            if (hue < 0) hue += 360.f;
            int bk = std::min(kBuckets - 1, (int)(hue / (360.f / kBuckets)));
            double wgt = s * s * (0.35 + mx);
            weight[bk] += wgt;
            sumR[bk] += r * wgt;
            sumG[bk] += g * wgt;
            sumB[bk] += b * wgt;
        }
    }
    double r, g, b;
    int best = -1;
    double bw = 0;
    for (int i = 0; i < kBuckets; ++i) {
        double around = weight[i] + 0.5 * (weight[(i + 1) % kBuckets] + weight[(i + kBuckets - 1) % kBuckets]);
        if (around > bw) {
            bw = around;
            best = i;
        }
    }
    if (best >= 0 && weight[best] > 0) {
        r = sumR[best] / weight[best];
        g = sumG[best] / weight[best];
        b = sumB[best] / weight[best];
    } else if (n) {
        r = totalR / n;
        g = totalG / n;
        b = totalB / n;
    } else {
        return 0;
    }
    // Make sure it reads well on black: lift the value, keep the hue.
    double mx = std::max({r, g, b});
    if (mx < 0.85 && mx > 0.001) {
        double k = 0.85 / mx;
        r = std::min(1.0, r * k);
        g = std::min(1.0, g * k);
        b = std::min(1.0, b * k);
    }
    auto to8 = [](double v) { return (uint32_t)std::clamp((int)std::lround(v * 255), 0, 255); };
    return (to8(r) << 16) | (to8(g) << 8) | to8(b);
}

} // namespace ada::sys
