#pragma once
// macOS style Dock: pinned + running apps with magnification, running dots, notification
// badges, smart hiding, drag to reorder, live window previews (DWM thumbnails) and a context menu.
#include "lib/graphics/surface.h"
#include "lib/windows/apps.h"
#include "components/widgets.h"

#include <dwmapi.h>

namespace ada::ui {

class DockPreview;

class Dock : public Surface {
public:
    Dock();
    ~Dock() override;
    bool init();
    void layout();                 // monitor / settings changed
    void apps_changed();           // Apps service notification
    void set_suppressed(bool s);   // fullscreen apps
    void settings_changed();

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    int poll_interval_ms() const override;
    bool tick_when_hidden() const override { return true; }
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_mouse_up(float x, float y, int button) override;
    HCURSOR cursor_at(float x, float y) override;
    LRESULT on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;

    // Used by the preview / menu surface.
    bool pointer_over_dock() const;
    D2D1_RECT_F item_screen_rect_px(const std::wstring& id) const;
    void preview_closed();
    // Developer tooling.
    void debug_preview(int index, bool menu) { open_preview(index, menu); }
    void debug_hover(int index) {
        if (index < 0 || index >= (int)items_.size()) return;
        resize_window(true);
        mouseX_ = items_[index].x + items_[index].w / 2;
        hot_ = index;
        hover_.set(1.f);
        invalidate();
    }
    DockPreview* preview() const { return preview_.get(); }
    int reservedPx_ = 0;
    RECT reservedMon_{};
    void debug_pin(bool on) { debugPin_ = on; nextPoll_ = 0; }
    bool debugPin_ = false;
    int item_count() const { return (int)items_.size(); }

    struct Item {
        enum Kind { Start, App, Separator, Trash, Desktop } kind = App;
        std::wstring id;
        std::wstring name;
        bool running = false;
        bool pinned = false;
        int badge = 0;
        bool attention = false;
        unsigned iconVersion = ~0u;
        ComPtr<ID2D1Bitmap1> icon;
        Spring appear{0.f, springs::smooth};
        Spring bounce{0.f, springs::bouncy};
        Spring shift{0.f, springs::snappy}; // horizontal distance from its slot (DIPs), reordering
        Spring lift{0.f, springs::snappy};  // 1 while it is carried by the pointer
        Spring rise{0.f, springs::snappy};  // how far the pointer pulled it up (DIPs)
        float x = 0, w = 0, scale = 1; // its slot, laid out each frame (DIPs, window-local)
        bool placed = false;           // x and w are valid
        float centre() const { return x + w / 2 + shift.value(); }
    };

private:
    void rebuild_items();
    void compute_layout(float mouseX, bool hovering);
    void update_visibility(ULONGLONG now);
    void resize_window(bool expanded);
    void click_item(Item& it, int button);
    void open_preview(int index, bool menu);
    int item_at(float x, float y) const;
    int index_of(const std::wstring& id) const;
    float rest_centre(int appIndex) const; // slot centre of the n-th app without magnification
    float carried_centre(const Item& it) const;
    void begin_drag(float x, float y);
    void drag_to(float x, float y);
    void end_drag(bool commit);
    D2D1_RECT_F base_rect_px() const; // the dock bar itself (screen px)
    bool any_window_overlaps(const RECT& r) const;
    void launch_start_menu();
    void open_trash();
    void toggle_desktop();
    ComPtr<ID2D1Bitmap1> trash_icon();

    std::vector<Item> items_;
    std::unique_ptr<DockPreview> preview_;
    Spring hover_{0.f, springs::snappy};   // magnification amount
    Spring show_{1.f, springs::smooth};    // 1 shown, 0 slid away
    float mouseX_ = -1;
    int hot_ = -1;
    int pressed_ = -1;
    ULONGLONG hotSince_ = 0;
    // Dragging an app to another place. The new order is only a preview until the button is released.
    bool dragging_ = false;
    bool releasing_ = false;    // the button came up: losing the mouse capture is expected
    std::wstring dragId_;
    int dragSlot_ = 0;          // place among the apps
    float pressX_ = 0, pressUp_ = 0; // where the button went down (DIPs; up = above the window bottom)
    float dragX_ = 0;           // pointer
    float grab_ = 0;            // where the icon was grabbed, -0.5 left edge .. 0.5 right edge
    float grabSkew_ = 0;        // slot centre - icon centre at the start (magnification moves icons)
    Spring gapX_{0.f, springs::snappy}; // the free slot under the carried icon, from the dock centre
    bool expanded_ = false;
    bool suppressed_ = false;
    bool wantVisible_ = true;
    bool reserved_ = false;
    bool appbar_ = false;
    UINT appbarMsg_ = 0;
    ULONGLONG nextPoll_ = 0, edgeSince_ = 0, leaveSince_ = 0;
    std::wstring itemsKey_;     // everything the dock shows about the apps, see apps_changed()
    ULONGLONG nextScan_ = 0;    // next look at the window positions (smart hiding)
    ULONGLONG lastScan_ = 0;
    bool covered_ = false;      // an app window reaches into the dock area
    bool revealed_ = false;
    float barW_ = 0;    // current dock background width (DIPs)
    float winW_ = 0;    // window width in DIPs
    ComPtr<ID2D1Bitmap1> trash_;
    bool trashTried_ = false;
};

// Floating panel above a dock icon: live window thumbnails, or the item's context menu.
class DockPreview : public Surface {
public:
    explicit DockPreview(Dock* dock) : dock_(dock) {}
    ~DockPreview() override;
    bool init();
    void open(const std::wstring& appId, float anchorXpx, float bottomPx, bool menu);
    void close();
    bool is_open() const { return open_; }
    const std::wstring& app_id() const { return appId_; }
    bool menu_mode() const { return menu_; }
    void refresh(); // app windows changed

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    HCURSOR cursor_at(float x, float y) override;

private:
    struct Thumb {
        HWND src = nullptr;
        HTHUMBNAIL thumb = nullptr;
        std::wstring title;
        D2D1_RECT_F card{};   // DIPs
        D2D1_RECT_F image{};  // DIPs, where the live thumbnail is shown
    };
    void build();
    void clear_thumbs();
    void place_thumbs();
    void menu_action(int id);

    Dock* dock_;
    std::wstring appId_;
    bool open_ = false;
    bool menu_ = false;
    float anchorX_ = 0, bottom_ = 0;
    std::vector<Thumb> thumbs_;
    HitList hits_;
    AnimMap hl_;
    int hot_ = -1;
    Spring appear_{0.f, springs::snappy};
    ULONGLONG closeAt_ = 0;
    float panelW_ = 0, panelH_ = 0;
};

} // namespace ada::ui
