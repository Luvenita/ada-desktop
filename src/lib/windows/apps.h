#pragma once
// Application windows as a taskbar sees them, grouped per application, plus pinned apps and
// notification badges. Feeds Ada's Dock and the open-windows list (the Windows taskbar is hidden).
//
// Threading: every public member is UI-thread only, except where noted. on_changed fires on the UI
// thread (coalesced: at most one pending notification).
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ada::sys {

struct AppWindow {
    HWND hwnd = nullptr;
    std::wstring title;
    bool minimized = false;
    bool flashing = false;   // FlashWindowEx / HSHELL_FLASH until the window is activated
    int titleBadge = 0;      // unread count parsed from the title: "(3) Discord", "Inbox (12) - Mail"
};

struct AppEntry {
    std::wstring id;         // stable key: lower-case AUMID if any, else lower-case exe path
    std::wstring name;       // display name
    std::wstring exePath;    // full path of the executable ("" for packaged apps)
    std::wstring aumid;      // AppUserModelID ("" if none)
    std::wstring launchPath; // .lnk or exe used to start a new instance ("" -> use aumid)
    bool pinned = false;
    std::vector<AppWindow> windows; // most recently active first
    int badge = 0;           // max titleBadge over windows
    bool attention = false;  // any window flashing
    unsigned iconVersion = 0;// bumps when the icon finished loading
};

class Apps {
public:
    Apps();
    ~Apps();
    Apps(const Apps&) = delete;
    Apps& operator=(const Apps&) = delete;

    // `host` is a hidden/visible window of ours on the UI thread; it is registered with
    // RegisterShellHookWindow. Forward its messages to handle_message().
    bool init(HWND host);
    void shutdown();
    bool handle_message(UINT msg, WPARAM wp, LPARAM lp); // true if consumed

    // In dock order. Like the Windows taskbar: pinned and merely running apps mix freely, a newly
    // started app goes to the end, and only pinned apps keep their place after they are closed.
    const std::vector<AppEntry>& apps() const;
    const AppEntry* find(const std::wstring& id) const;
    HWND foreground_app_window() const; // last activated window that belongs to an entry, or null

    // Icon (premultiplied BGRA, about 128x128). nullptr until loaded; loading starts on first request
    // and runs off the UI thread; on_changed fires when it is ready (iconVersion bumps).
    ComPtr<IWICBitmapSource> icon(const std::wstring& appId);

    // Actions.
    void activate(HWND hwnd);            // restore if minimized, bring to front
    void minimize(HWND hwnd);
    void close(HWND hwnd);               // polite WM_CLOSE
    void launch(const AppEntry& app);    // start a new instance
    void set_pinned(const std::wstring& appId, bool pinned);
    void move(const std::wstring& appId, int newIndex); // index in apps() once the app has been moved

    std::function<void()> on_changed;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace ada::sys
