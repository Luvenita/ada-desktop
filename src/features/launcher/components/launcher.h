#pragma once
// Ada's Start menu: search (apps, Settings pages, recent files, commands, web), pinned apps,
// recommendations, the full app list and power actions, in the same liquid-glass style as the rest
// of Ada. Opened from the Dock's Start item or a lone Win key press (replaces the Windows Start menu).
#include "lib/graphics/surface.h"
#include "features/launcher/api/catalog.h"
#include "components/text-box.h"
#include "components/widgets.h"

namespace ada::ui {

class Launcher : public Surface {
public:
    bool init();
    void toggle();
    void open();
    void close();
    bool is_open() const { return open_; }
    void catalog_changed();

    // Developer tooling.
    void debug_query(const std::wstring& q);
    void debug_all_apps(bool on);
    bool debugPin_ = false; // ignore focus loss (snapshot tooling steals focus)

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    int ambient_interval_ms() const override;
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_mouse_up(float x, float y, int button) override;
    void on_wheel(float x, float y, float delta) override;
    void on_key(UINT vk, bool down) override;
    void on_char(wchar_t ch) override;
    void on_activate(bool active) override;
    HCURSOR cursor_at(float x, float y) override;

private:
    enum class Mode { Home, AllApps, Search };
    enum Action { aOpen = 1, aAdmin, aLocation, aPin, aUnpin, aUninstall, aLock, aSignOut, aSleep, aRestart, aShutdown };
    struct Target {
        sys::ResultKind kind = sys::ResultKind::App;
        int app = -1;
        sys::SearchResult result; // for non-app results
    };
    struct MenuItem {
        int action;
        std::wstring label;
        const icon::Glyph* glyph;
    };
    struct Rec {
        bool isApp = false;
        int app = -1;
        std::wstring path, title, subtitle;
    };
    struct Row {
        bool header = false;
        std::wstring letter;
        int app = -1;
        float y = 0, h = 0;
    };

    Mode mode() const;
    D2D1_RECT_F card() const;
    void place();
    void update_search();
    void build_rows();
    void build_recs();
    void load_user();
public:
    void reload_user() { // demo mode toggled (app/devtools.cpp)
        userLoaded_ = false;
        load_user();
    }
private:
    ID2D1Bitmap1* app_bitmap(int app);
    ID2D1Bitmap1* file_bitmap(const std::wstring& path);
    void draw_app_icon(Canvas& c, int app, D2D1_RECT_F r);
    void draw_result_icon(Canvas& c, const sys::SearchResult& res, D2D1_RECT_F r);
    std::vector<MenuItem> actions_for(const Target& t) const;
    void paint_search_box(Canvas& c, D2D1_RECT_F cr);
    void paint_home(Canvas& c, D2D1_RECT_F body);
    void paint_all(Canvas& c, D2D1_RECT_F body);
    void paint_search(Canvas& c, D2D1_RECT_F body);
    void paint_footer(Canvas& c, D2D1_RECT_F cr);
    void paint_menu(Canvas& c);
    void open_menu(const Target& t, std::vector<MenuItem> items, D2D1_POINT_2F at, bool above);
    void click(int id, float x, float y);
    void run_action(int action, const Target& t);
    void open_result(int index, bool admin);
    bool hover_row(Canvas& c, int id, D2D1_RECT_F r, float radius, float strength = 0.10f);
    std::wstring relative_time(long long unixSeconds) const;
    void clamp_scroll();

    bool open_ = false;
    ULONGLONG closedAt_ = 0;
    Spring appear_{0.f, springs::snappy};
    TextBox search_;
    D2D1_RECT_F searchRect_{};
    std::wstring lastQuery_;
    std::vector<sys::SearchResult> results_;
    int sel_ = 0;
    bool allApps_ = false;
    Spring viewT_{0.f, springs::smooth}; // cross-fade when the body changes
    Mode lastMode_ = Mode::Home;

    std::vector<Row> rows_;
    float listH_ = 0, listViewH_ = 0;
    Spring scroll_{0.f, springs::smooth};
    float scrollTarget_ = 0;
    std::vector<Rec> recs_;

    struct Icon {
        unsigned ver = ~0u;
        ComPtr<ID2D1Bitmap1> bmp;
    };
    std::unordered_map<std::wstring, Icon> appIcons_;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap1>> fileIcons_;

    bool menuOpen_ = false;
    D2D1_POINT_2F menuAt_{};
    bool menuAbove_ = false;
    Target menuTarget_;
    std::vector<MenuItem> menuItems_;
    Spring menuT_{0.f, springs::snappy};

    std::wstring userName_;
    ComPtr<IWICBitmapSource> avatarSrc_;
    ComPtr<ID2D1Bitmap1> avatar_;
    bool userLoaded_ = false;

    HitList hits_;
    AnimMap hl_;
    int hot_ = -1;
    int pressed_ = -1;
    float W_ = 640.f, H_ = 664.f, pad_ = 30.f;
};

} // namespace ada::ui
