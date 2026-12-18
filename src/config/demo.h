#pragma once
// Demo mode, for README screenshots only (tools/ada-debug.ps1 -Cmd 77 -Arg 1, see tools/take-screenshots.ps1).
// While on, personal data is replaced with neutral sample data: now playing and lyrics, Wi-Fi name, user name
// and picture, recent files, calendar notes; the glass samples a sample wallpaper. Never persisted.
// Sample assets live in %LOCALAPPDATA%\Ada\demo (written by tools/make-demo-assets.ps1).
#include <string>

namespace ada {

struct DemoData {
    bool on = false;
    std::wstring dir;          // folder with wallpaper.png, cover.png, avatar.png and files\ (sample recent files)
    std::wstring savedLanguage; // restored when demo mode ends
    unsigned long long startTick = 0;
};

inline DemoData& demo() {
    static DemoData d;
    return d;
}
inline bool demo_on() { return demo().on; }
inline std::wstring demo_file(const wchar_t* name) { return demo().dir + L"\\" + name; }

} // namespace ada
