#pragma once
// Default render endpoint volume / mute / peak meter + output device switching (Core Audio).
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ada::sys {

struct AudioDevice {
    std::wstring id;
    std::wstring name;
    bool isDefault = false;
};

class Audio {
public:
    Audio();
    ~Audio();
    bool init();      // UI thread
    void shutdown();

    float volume() const;      // 0..1
    bool muted() const;
    void set_volume(float v);  // 0..1
    void set_muted(bool m);
    float peak();              // current output peak 0..1 (cheap; call per frame)

    std::vector<AudioDevice> outputs();
    void set_default_output(const std::wstring& id);
    std::wstring default_output_name();

    // UI-thread callbacks.
    std::function<void(float volume, bool muted, bool fromUs)> on_volume;
    std::function<void()> on_devices_changed;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace ada::sys
