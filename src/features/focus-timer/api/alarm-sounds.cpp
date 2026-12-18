#include "pch.h"
#include "features/focus-timer/api/alarm-sounds.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"
#include "config/settings.h"

#include <mmsystem.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Media.Core.h>
#include <winrt/Windows.Media.Playback.h>
#include <winrt/Windows.Storage.h>
#pragma comment(lib, "winmm.lib")

namespace ada::sys {
namespace {

namespace MP = winrt::Windows::Media::Playback;
namespace MCore = winrt::Windows::Media::Core;
namespace J = winrt::Windows::Data::Json;

constexpr int kPreviewMs = 4000;
constexpr int kLoopMaxMs = 20000; // a looping alarm never rings longer than this
constexpr int kFadeMs = 450;
constexpr double kBaseVolume = 0.7;

// All player state lives on worker threads; this mutex guards it.
std::mutex g_mx;
MP::MediaPlayer g_player{nullptr};
std::atomic<unsigned> g_gen{0};
std::atomic<bool> g_playing{false};

void silence_now() {
    std::lock_guard lk(g_mx);
    if (!g_player) return;
    try {
        g_player.Pause();
        g_player.Source(nullptr);
    } catch (...) {
    }
    g_playing = false;
}

std::wstring exe_dir() {
    wchar_t p[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, p, (DWORD)std::size(p));
    std::wstring s(p, n);
    return s.substr(0, s.find_last_of(L'\\'));
}

winrt::Windows::Foundation::TimeSpan ms(int v) { return std::chrono::milliseconds(v); }

// Volume ramp to silence, then pause. Runs on a worker thread; aborts if a newer sound started.
void fade_out(unsigned gen) {
    double v0;
    {
        std::lock_guard lk(g_mx);
        if (!g_player || g_gen != gen) return;
        v0 = g_player.Volume();
    }
    for (int t = 0; t <= kFadeMs; t += 30) {
        {
            std::lock_guard lk(g_mx);
            if (!g_player || g_gen != gen) return;
            g_player.Volume(v0 * (1.0 - (double)t / kFadeMs));
        }
        Sleep(30);
    }
    std::lock_guard lk(g_mx);
    if (!g_player || g_gen != gen) return;
    try {
        g_player.Pause();
        g_player.Source(nullptr);
    } catch (...) {
    }
    g_playing = false;
}

} // namespace

void Sounds::init() {
    dir_ = exe_dir() + L"\\assets\\sounds";
    list_.clear();
    // Metadata (names, trim points, loudness).
    std::wstring json = dir_ + L"\\sounds.json";
    if (HANDLE f = CreateFileW(json.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        f != INVALID_HANDLE_VALUE) {
        std::string bytes(GetFileSize(f, nullptr), '\0');
        DWORD got = 0;
        ReadFile(f, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
        CloseHandle(f);
        bytes.resize(got);
        try {
            auto arr = J::JsonArray::Parse(winrt::to_hstring(bytes));
            for (auto const& v : arr) {
                if (v.ValueType() != J::JsonValueType::Object) continue;
                auto o = v.GetObject();
                SoundInfo s;
                s.id = o.GetNamedString(L"id", L"").c_str();
                s.nameTr = o.GetNamedString(L"nameTr", s.id.c_str()).c_str();
                s.nameEn = o.GetNamedString(L"nameEn", s.id.c_str()).c_str();
                s.startMs = (int)o.GetNamedNumber(L"startMs", 0);
                s.playMs = std::clamp((int)o.GetNamedNumber(L"playMs", 8000), 1000, 30000);
                s.loop = o.GetNamedBoolean(L"loop", false);
                s.gainDb = (float)std::clamp(o.GetNamedNumber(L"gainDb", 0), -18.0, 6.0);
                if (!s.id.empty() && GetFileAttributesW((dir_ + L"\\" + s.id + L".mp3").c_str()) != INVALID_FILE_ATTRIBUTES)
                    list_.push_back(std::move(s));
            }
        } catch (winrt::hresult_error const&) {
            ADA_LOG(L"sounds.json is invalid");
        }
    }
    // Any other shipped MP3 without metadata.
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir_ + L"\\*.mp3").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            std::wstring id = n.substr(0, n.size() - 4);
            if (!find(id)) {
                SoundInfo s;
                s.id = s.nameTr = s.nameEn = id;
                list_.push_back(std::move(s));
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

void Sounds::shutdown() {
    g_gen++;
    std::lock_guard lk(g_mx);
    if (g_player) {
        try {
            g_player.Pause();
            g_player.Close();
        } catch (...) {
        }
        g_player = nullptr;
    }
}

const SoundInfo* Sounds::find(const std::wstring& id) const {
    for (auto& s : list_)
        if (s.id == id) return &s;
    return nullptr;
}

std::vector<std::wstring> Sounds::choices() const {
    std::vector<std::wstring> v{L"none", L"system"};
    for (auto& s : list_) v.push_back(s.id);
    return v;
}

std::wstring Sounds::display_name(const std::wstring& id) const {
    bool tr = lang_tr();
    if (id == L"none") return tr ? L"Sessiz" : L"None";
    if (id == L"system") return tr ? L"Windows sesi" : L"Windows sound";
    if (auto* s = find(id)) return tr ? s->nameTr : s->nameEn;
    return id;
}

bool Sounds::playing() const { return g_playing; }

void Sounds::stop() {
    if (!g_playing) return;
    unsigned gen = g_gen;
    bg_run([gen] { fade_out(gen); });
}

void Sounds::play(const std::wstring& id, bool preview) {
    unsigned gen = ++g_gen;
    if (id == L"none" || id.empty()) {
        stop();
        return;
    }
    if (id == L"system" || !find(id)) {
        bg_run([] { silence_now(); }); // stop anything still ringing
        PlaySoundW(L"SystemNotification", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
        return;
    }
    SoundInfo s = *find(id);
    std::wstring path = dir_ + L"\\" + id + L".mp3";
    g_playing = true;
    bg_run([s, path, gen, preview] {
        try {
            auto file = winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(path).get();
            int len = preview ? std::min(kPreviewMs, s.playMs) : s.playMs;
            MP::MediaPlaybackItem item(MCore::MediaSource::CreateFromStorageFile(file), ms(s.startMs), ms(len));
            double vol = std::clamp(kBaseVolume * std::pow(10.0, s.gainDb / 20.0), 0.0, 1.0);
            {
                std::lock_guard lk(g_mx);
                if (g_gen != gen) return;
                if (!g_player) {
                    g_player = MP::MediaPlayer();
                    g_player.AudioCategory(MP::MediaPlayerAudioCategory::Alerts);
                    g_player.CommandManager().IsEnabled(false); // no media overlay / SMTC session
                    g_player.MediaFailed([](auto&&, MP::MediaPlayerFailedEventArgs const& e) {
                        ADA_LOG(L"sound failed: %s", e.ErrorMessage().c_str());
                    });
                    g_player.MediaOpened([](MP::MediaPlayer const& p, auto&&) {
                        ADA_LOG(L"sound opened (%lld ms)", (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                                               p.PlaybackSession().NaturalDuration()).count());
                    });
                }
                g_player.IsLoopingEnabled(s.loop && !preview);
                g_player.Volume(vol);
                g_player.Source(item);
                g_player.Play();
            }
            // Stop after the clip (or after the loop cap), with a fade.
            int total = s.loop && !preview ? kLoopMaxMs : len;
            for (int t = 0; t < total - kFadeMs; t += 50) {
                if (g_gen != gen) return;
                Sleep(50);
            }
            fade_out(gen);
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"sound play failed 0x%08X", (unsigned)e.code().value);
            if (g_gen == gen) g_playing = false;
        }
    });
}

} // namespace ada::sys
