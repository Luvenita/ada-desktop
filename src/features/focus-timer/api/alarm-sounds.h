#pragma once
// Alarm sounds (Focus / timer end). MP3 files ship in <exe>\assets\sounds; their display names, trim points
// and loudness come from assets\sounds\sounds.json. Playback uses Windows.Media.Playback on a worker
// thread, so the UI thread never blocks.
#include <string>
#include <vector>

namespace ada::sys {

struct SoundInfo {
    std::wstring id;          // file stem: assets\sounds\<id>.mp3
    std::wstring nameTr, nameEn;
    int startMs = 0;          // skip leading silence
    int playMs = 8000;        // alarm length from startMs
    bool loop = false;        // short ring pattern: repeat until dismissed (capped)
    float gainDb = 0.f;       // loudness matching
};

class Sounds {
public:
    void init();
    void shutdown();

    // Choices for the settings UI: "none", "system", then every shipped sound.
    std::vector<std::wstring> choices() const;
    std::wstring display_name(const std::wstring& id) const;

    // Plays an alarm (preview = short sample for the settings page). Replaces whatever is playing.
    void play(const std::wstring& id, bool preview = false);
    void stop(); // fades out
    bool playing() const;

private:
    const SoundInfo* find(const std::wstring& id) const;
    std::vector<SoundInfo> list_;
    std::wstring dir_;
};

} // namespace ada::sys
