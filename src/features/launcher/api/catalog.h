#pragma once
// Everything Ada's Start menu (launcher) shows: the full list of installed applications (the same
// list as the Windows Start menu "All apps", i.e. shell:AppsFolder), pinned launcher apps, usage
// statistics, recent files, Settings pages and search over all of them.
//
// Threading: every public member is UI-thread only. Enumeration, icon loading and file resolving run
// on background threads (ada::bg_run); results are applied on the UI thread and announced through
// on_changed (coalesced: at most one pending notification).
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ada::sys {

struct CatalogApp {
    std::wstring id;          // stable key: lower-case parsing name inside shell:AppsFolder
    std::wstring name;        // display name ("Hesap Makinesi", "Google Chrome")
    std::wstring parsingName; // parsing name inside shell:AppsFolder (an AUMID or a known-folder path)
    std::wstring aumid;       // AUMID when the item has one (packaged apps and many desktop shortcuts)
    std::wstring target;      // file system path of the target when known (exe / lnk), else ""
    bool packaged = false;    // Store / MSIX app
    bool recentlyInstalled = false; // install/shortcut date within the last 7 days
    unsigned launches = 0;    // how many times it was started from Ada
    long long lastLaunch = 0; // unix seconds, 0 = never
    unsigned iconVersion = 0; // bumps when the icon finished loading
};

struct CatalogFile {
    std::wstring name;        // file name without the folder ("rapor.docx")
    std::wstring path;        // full path of the real file (the .lnk in Recent resolved)
    std::wstring folder;      // containing folder, for a subtitle
    long long modified = 0;   // unix seconds of last use (Recent .lnk write time)
    bool isFolder = false;
};

enum class ResultKind { App, Setting, File, Command, Web };

struct SearchResult {
    ResultKind kind = ResultKind::App;
    int app = -1;             // index into apps() for ResultKind::App
    std::wstring title;       // main line
    std::wstring subtitle;    // second line ("Uygulama", "Ayarlar", folder path, ...)
    std::wstring target;      // ms-settings: URI, file path, command line or web query
    float score = 0.f;        // higher is better; results are sorted by it
};

class Catalog {
public:
    Catalog();
    ~Catalog();
    Catalog(const Catalog&) = delete;
    Catalog& operator=(const Catalog&) = delete;

    void init();       // loads %APPDATA%\Ada\launcher.json and starts the first enumeration
    void shutdown();   // saves, cancels pending work (late results are dropped safely)
    void refresh();    // re-enumerate apps + recent files in the background (cheap to call often:
                       // ignored if the last refresh started less than 20 s ago)
    bool ready() const;// first enumeration finished

    // All apps sorted by name using the user's locale (CompareStringEx, LOCALE_NAME_USER_DEFAULT,
    // NORM_IGNORECASE | SORT_DIGITSASNUMBERS) so Turkish letters sort correctly.
    const std::vector<CatalogApp>& apps() const;
    int find(const std::wstring& id) const; // index or -1

    // Launcher pins (separate from the Dock's pins), in order. Indices into apps().
    std::vector<int> pinned() const;
    bool is_pinned(const std::wstring& id) const;
    void set_pinned(const std::wstring& id, bool pinned);
    void move_pinned(const std::wstring& id, int newIndex);

    std::vector<int> frequent(int n) const;         // most used (launch count with recency decay)
    std::vector<int> recently_installed(int n) const;
    const std::vector<CatalogFile>& recent_files() const; // newest first, at most 12

    // Search: apps, Settings pages, files and folders by name (file-index.h), a "run command" result when the query looks like a
    // path / command, and always one final Web result. Sorted by score, at most `max` items.
    std::vector<SearchResult> search(std::wstring_view query, int max) const;

    // Icons (premultiplied BGRA ~96-128 px). nullptr until loaded; loading starts on first request.
    ComPtr<IWICBitmapSource> app_icon(int app);
    ComPtr<IWICBitmapSource> file_icon(const std::wstring& path);

    // Actions. All are non-blocking (shell calls happen on a background thread).
    void launch(int app, bool asAdmin = false); // counts the launch, saves soon
    void open(const SearchResult& r);           // App -> launch; Setting/File -> open; Command -> run; Web -> browser
    void open_file(const std::wstring& path);
    void reveal_file(const std::wstring& path); // Explorer with the file selected
    void open_app_location(int app);            // Explorer at the target (or the AppsFolder item)
    void uninstall(int app);                    // packaged: ms-settings:appsfeatures-app; else appwiz.cpl

    std::function<void()> on_changed;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace ada::sys
