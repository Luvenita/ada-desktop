#include "pch.h"
#include "config/settings.h"
#include "config/demo.h"
#include "lib/runtime/log.h"

#include <winrt/Windows.Data.Json.h>

namespace ada {
namespace {
Settings g_settings;
std::vector<std::function<void()>> g_listeners;
UINT_PTR g_saveTimer = 0;

namespace J = winrt::Windows::Data::Json;

std::wstring path() { return app_data_dir() + L"\\settings.json"; }

bool get_bool(J::JsonObject const& o, const wchar_t* k, bool def) {
    if (o.HasKey(k) && o.GetNamedValue(k).ValueType() == J::JsonValueType::Boolean) return o.GetNamedBoolean(k);
    return def;
}
int get_int(J::JsonObject const& o, const wchar_t* k, int def, int lo, int hi) {
    if (o.HasKey(k) && o.GetNamedValue(k).ValueType() == J::JsonValueType::Number)
        return std::clamp((int)o.GetNamedNumber(k), lo, hi);
    return def;
}
std::wstring get_str(J::JsonObject const& o, const wchar_t* k, const std::wstring& def) {
    if (o.HasKey(k) && o.GetNamedValue(k).ValueType() == J::JsonValueType::String)
        return std::wstring(o.GetNamedString(k));
    return def;
}

void CALLBACK save_timer_proc(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    g_saveTimer = 0;
    settings_save_now();
}

} // namespace

Settings& settings() { return g_settings; }
bool lang_tr() { return g_settings.language != L"en"; }

std::vector<TileSlot> default_cc_layout() {
    // Mirrors the reference layout: 4 columns.
    return {
        {L"wifi", 2, 1},     {L"media", 2, 2},    {L"bluetooth", 2, 1}, {L"airplane", 2, 1},
        {L"calendar", 1, 1}, {L"snip", 1, 1},     {L"focus", 2, 1},    {L"dnd", 1, 1},
        {L"timer", 1, 1},    {L"note", 4, 1},     {L"display", 4, 1},  {L"sound", 4, 1},
    };
}

// Bump when a new tile should also appear in layouts saved by older versions (once: a tile the user
// removes afterwards stays removed).
constexpr int kCcLayoutVersion = 1;

static void upgrade_cc_layout(std::vector<TileSlot>& tiles, int from) {
    if (from < 1 && std::none_of(tiles.begin(), tiles.end(), [](const TileSlot& t) { return t.id == L"note"; })) {
        size_t at = tiles.size(); // under focus, bell and timer; at the end when none of them is shown
        for (size_t i = 0; i < tiles.size(); ++i)
            if (tiles[i].id == L"focus" || tiles[i].id == L"dnd" || tiles[i].id == L"timer") at = i + 1;
        tiles.insert(tiles.begin() + (ptrdiff_t)at, {L"note", 4, 1});
    }
}

void settings_load() {
    g_settings = Settings{};
    g_settings.ccLayout = default_cc_layout();
    HANDLE h = CreateFileW(path().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    std::string data((size_t)std::min<LONGLONG>(sz.QuadPart, 1 << 20), '\0');
    DWORD rd = 0;
    ReadFile(h, data.data(), (DWORD)data.size(), &rd, nullptr);
    CloseHandle(h);
    data.resize(rd);
    try {
        J::JsonObject o;
        if (!J::JsonObject::TryParse(winrt::to_hstring(data), o)) {
            ADA_LOG(L"settings.json is invalid, using defaults");
            return;
        }
        auto& s = g_settings;
        s.language = get_str(o, L"language", s.language);
        if (s.language != L"en" && s.language != L"tr") s.language = L"tr";
        s.settingsDark = get_bool(o, L"settingsDark", s.settingsDark);
        s.islandTheme = (IslandTheme)get_int(o, L"islandTheme", (int)s.islandTheme, 0, 2);
        s.islandStyle = (IslandStyle)get_int(o, L"islandStyle", (int)s.islandStyle, 0, 2);
        s.islandSize = get_int(o, L"islandSize", s.islandSize, 0, 2);
        s.colorMatch = get_bool(o, L"colorMatch", s.colorMatch);
        s.lyrics = get_bool(o, L"lyrics", s.lyrics);
        s.lyricsShown = get_bool(o, L"lyricsShown", s.lyricsShown);
        s.islandHover = get_bool(o, L"islandHover", s.islandHover);
        s.taskbar = (TaskbarMode)get_int(o, L"taskbar", (int)s.taskbar, 0, 2);
        s.menuBar = (MenuBarMode)get_int(o, L"menuBar", (int)s.menuBar, 0, 1);
        s.dock = (DockMode)get_int(o, L"dock", (int)s.dock, 0, 3);
        s.dockMagnify = get_bool(o, L"dockMagnify", s.dockMagnify);
        s.dockPreviews = get_bool(o, L"dockPreviews", s.dockPreviews);
        s.barInScreenshots = get_bool(o, L"barInScreenshots", s.barInScreenshots);
        s.replaceStart = get_bool(o, L"replaceStart", s.replaceStart);
        s.replaceOsd = get_bool(o, L"replaceOsd", s.replaceOsd);
        s.hookWinA = get_bool(o, L"hookWinA", s.hookWinA);
        s.autostart = get_bool(o, L"autostart", s.autostart);
        s.clock24h = get_bool(o, L"clock24h", s.clock24h);
        s.batteryPercent = get_bool(o, L"batteryPercent", s.batteryPercent);
        s.batteryActivity = get_bool(o, L"batteryActivity", s.batteryActivity);
        s.focusMinutes = get_int(o, L"focusMinutes", s.focusMinutes, 5, 120);
        s.breakMinutes = get_int(o, L"breakMinutes", s.breakMinutes, 1, 60);
        s.focusSound = get_str(o, L"focusSound", s.focusSound);
        s.breakSound = get_str(o, L"breakSound", s.breakSound);
        if (o.HasKey(L"ccLayout") && o.GetNamedValue(L"ccLayout").ValueType() == J::JsonValueType::Array) {
            std::vector<TileSlot> tiles;
            for (auto const& v : o.GetNamedArray(L"ccLayout")) {
                if (v.ValueType() != J::JsonValueType::Object) continue;
                auto t = v.GetObject();
                TileSlot slot{get_str(t, L"id", L""), get_int(t, L"w", 1, 1, 4), get_int(t, L"h", 1, 1, 2)};
                if (slot.id == L"prayer") { // prayer times were replaced by the Focus timer
                    slot.id = L"focus";
                    slot.h = 1;
                }
                if (!slot.id.empty()) tiles.push_back(slot);
            }
            if (!tiles.empty()) {
                upgrade_cc_layout(tiles, get_int(o, L"ccLayoutVersion", 0, 0, kCcLayoutVersion));
                s.ccLayout = tiles;
            }
        }
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"settings load error %s", e.message().c_str());
    }
}

void settings_save_now() {
    try {
        auto& s = g_settings;
        J::JsonObject o;
        // Demo mode switches the language for screenshots only: never persist that.
        o.SetNamedValue(L"language", J::JsonValue::CreateStringValue(demo_on() ? demo().savedLanguage : s.language));
        o.SetNamedValue(L"settingsDark", J::JsonValue::CreateBooleanValue(s.settingsDark));
        o.SetNamedValue(L"islandTheme", J::JsonValue::CreateNumberValue((int)s.islandTheme));
        o.SetNamedValue(L"islandStyle", J::JsonValue::CreateNumberValue((int)s.islandStyle));
        o.SetNamedValue(L"islandSize", J::JsonValue::CreateNumberValue(s.islandSize));
        o.SetNamedValue(L"colorMatch", J::JsonValue::CreateBooleanValue(s.colorMatch));
        o.SetNamedValue(L"lyrics", J::JsonValue::CreateBooleanValue(s.lyrics));
        o.SetNamedValue(L"lyricsShown", J::JsonValue::CreateBooleanValue(s.lyricsShown));
        o.SetNamedValue(L"islandHover", J::JsonValue::CreateBooleanValue(s.islandHover));
        o.SetNamedValue(L"taskbar", J::JsonValue::CreateNumberValue((int)s.taskbar));
        o.SetNamedValue(L"menuBar", J::JsonValue::CreateNumberValue((int)s.menuBar));
        o.SetNamedValue(L"dock", J::JsonValue::CreateNumberValue((int)s.dock));
        o.SetNamedValue(L"dockMagnify", J::JsonValue::CreateBooleanValue(s.dockMagnify));
        o.SetNamedValue(L"dockPreviews", J::JsonValue::CreateBooleanValue(s.dockPreviews));
        o.SetNamedValue(L"barInScreenshots", J::JsonValue::CreateBooleanValue(s.barInScreenshots));
        o.SetNamedValue(L"replaceStart", J::JsonValue::CreateBooleanValue(s.replaceStart));
        o.SetNamedValue(L"replaceOsd", J::JsonValue::CreateBooleanValue(s.replaceOsd));
        o.SetNamedValue(L"hookWinA", J::JsonValue::CreateBooleanValue(s.hookWinA));
        o.SetNamedValue(L"autostart", J::JsonValue::CreateBooleanValue(s.autostart));
        o.SetNamedValue(L"clock24h", J::JsonValue::CreateBooleanValue(s.clock24h));
        o.SetNamedValue(L"batteryPercent", J::JsonValue::CreateBooleanValue(s.batteryPercent));
        o.SetNamedValue(L"batteryActivity", J::JsonValue::CreateBooleanValue(s.batteryActivity));
        o.SetNamedValue(L"focusMinutes", J::JsonValue::CreateNumberValue(s.focusMinutes));
        o.SetNamedValue(L"breakMinutes", J::JsonValue::CreateNumberValue(s.breakMinutes));
        o.SetNamedValue(L"focusSound", J::JsonValue::CreateStringValue(s.focusSound));
        o.SetNamedValue(L"breakSound", J::JsonValue::CreateStringValue(s.breakSound));
        J::JsonArray arr;
        for (auto& t : s.ccLayout) {
            J::JsonObject to;
            to.SetNamedValue(L"id", J::JsonValue::CreateStringValue(t.id));
            to.SetNamedValue(L"w", J::JsonValue::CreateNumberValue(t.w));
            to.SetNamedValue(L"h", J::JsonValue::CreateNumberValue(t.h));
            arr.Append(to);
        }
        o.SetNamedValue(L"ccLayout", arr);
        o.SetNamedValue(L"ccLayoutVersion", J::JsonValue::CreateNumberValue(kCcLayoutVersion));
        std::string utf8 = winrt::to_string(o.Stringify());
        std::wstring tmp = path() + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD w = 0;
        WriteFile(h, utf8.data(), (DWORD)utf8.size(), &w, nullptr);
        CloseHandle(h);
        MoveFileExW(tmp.c_str(), path().c_str(), MOVEFILE_REPLACE_EXISTING);
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"settings save error %s", e.message().c_str());
    }
}

void settings_save_soon() {
    if (g_saveTimer) KillTimer(nullptr, g_saveTimer);
    g_saveTimer = SetTimer(nullptr, 0, 500, save_timer_proc);
}

void settings_subscribe(std::function<void()> fn) { g_listeners.push_back(std::move(fn)); }

void settings_changed() {
    for (auto& f : g_listeners) f();
    settings_save_soon();
}

} // namespace ada
