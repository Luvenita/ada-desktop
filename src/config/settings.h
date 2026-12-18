#pragma once
// Persistent user settings (%APPDATA%\Ada\settings.json) + change notifications.
#include <functional>
#include <string>
#include <vector>

namespace ada {

struct TileSlot {
    std::wstring id; // tile identifier, e.g. L"wifi", L"media"
    int w = 1;       // columns (1..4)
    int h = 1;       // rows (1..2)
};

enum class IslandTheme { Black = 0, Gradient = 1, Frosted = 2 };
enum class IslandStyle { Island = 0, Notch = 1, Tab = 2 };
enum class TaskbarMode { Visible = 0, AutoHide = 1, Hidden = 2 };
enum class MenuBarMode { Always = 0, Smart = 1 };          // Smart: hides over maximised windows
enum class DockMode { Off = 0, Always = 1, Smart = 2, AutoHide = 3 }; // Smart: hides when a window overlaps it

struct Settings {
    std::wstring language = L"tr";       // "tr" or "en" (Ada only, not system-wide)
    bool settingsDark = true;
    IslandTheme islandTheme = IslandTheme::Black;
    IslandStyle islandStyle = IslandStyle::Island;
    int islandSize = 1;                   // 0 small, 1 medium, 2 large
    bool colorMatch = true;               // album-art accent colours
    bool lyrics = true;                   // fetch synced lyrics from LRCLIB
    bool lyricsShown = true;              // island shows lyrics while music plays (toggled from the island)
    bool islandHover = true;              // expand on hover (otherwise click)
    TaskbarMode taskbar = TaskbarMode::Hidden;
    MenuBarMode menuBar = MenuBarMode::Smart;
    DockMode dock = DockMode::Smart;
    bool dockMagnify = true;              // macOS style icon magnification
    bool dockPreviews = true;             // live window previews on hover
    bool barInScreenshots = true;         // menu bar + island visible in screen captures
    bool replaceStart = true;             // Win key / dock Start open Ada's launcher, not Windows Start
    bool replaceOsd = true;               // hide the Windows volume/media flyout
    bool hookWinA = true;                 // Win+A opens Ada's control center
    bool autostart = true;                // start with Windows (Run key); can be turned off in Settings
    bool clock24h = true;
    bool batteryPercent = true;
    bool batteryActivity = true;          // island live activity on plug/unplug/low
    int focusMinutes = 25;                // pomodoro lengths
    int breakMinutes = 5;
    std::wstring focusSound = L"daybreak"; // alarm when a focus session (or a plain timer) ends
    std::wstring breakSound = L"digital";  // alarm when a break ends
    std::vector<TileSlot> ccLayout;       // control center tile order & sizes
};

Settings& settings();
void settings_load();
void settings_save_soon();   // debounced (writes ~500 ms later on the UI thread)
void settings_save_now();
std::vector<TileSlot> default_cc_layout();

// Listeners are invoked on the UI thread after any change made through settings_changed().
void settings_subscribe(std::function<void()> fn);
void settings_changed();     // call after mutating settings(); notifies + schedules save

bool lang_tr();

} // namespace ada
