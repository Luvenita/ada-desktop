#pragma once
#include "lib/graphics/surface.h"
#include "components/text-box.h"
#include "components/widgets.h"
#include "app/app.h"

namespace ada::ui {

// One reusable floating glass panel anchored under a menu bar item.
class Popover : public Surface {
public:
    bool init();
    void open(Panel kind, int anchorXpx);
    void close();
    bool is_open() const { return open_; }
    Panel kind() const { return kind_; }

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
    void content_changed(); // relayout (device list changed etc.)

private:
    float content_width() const;
    float content_height();
    void place();
    void paint_sound(Canvas& c, D2D1_RECT_F r);
    void paint_bluetooth(Canvas& c, D2D1_RECT_F r);
    void paint_wifi(Canvas& c, D2D1_RECT_F r);
    void paint_battery(Canvas& c, D2D1_RECT_F r);
    void paint_menu(Canvas& c, D2D1_RECT_F r, bool power);
    void paint_calendar(Canvas& c, D2D1_RECT_F r);
    float row(Canvas& c, D2D1_RECT_F& r, int id, float h);
    void click(int id);
    void drag_to(float x);

    Panel kind_ = Panel::None;
    int anchorX_ = 0;
    bool open_ = false;
    Spring appear_{0.f, springs::snappy};
    Spring spinner_{0.f};
    float spinAngle_ = 0;
    HitList hits_;
    AnimMap anim_;
    int hot_ = -1;
    int dragging_ = -1;
    D2D1_RECT_F sliderRect_{};
    float pad_ = 26.f; // shadow margin around the card

    // calendar
    int calY_ = 0, calM_ = 0;          // displayed month
    int selY_ = 0, selM_ = 0, selD_ = 0;
    TextBox note_;
    D2D1_RECT_F noteRect_{};
    int editingIndex_ = -1;
};

// Item ids used by Popover (exposed for tests / keyboard navigation).
enum PopId {
    kSoundSlider = 100, kMute, kDeviceBase = 200, kBtToggle = 300, kBtAdd, kBtDeviceBase = 320,
    kWifiToggle = 400, kWifiSettings, kWifiNetBase = 420, kBatterySettings = 500,
    kSleep = 600, kRestart, kShutdown, kLock, kSignOut, kOpenShelf = 700, kOpenSettings, kQuit,
    kCalPrev = 800, kCalNext, kCalToday, kCalDayBase = 900, kNoteDeleteBase = 1000, kNoteBox = 1100,
    kNoteItemBase = 1200, kWinListBase = 1300
};

} // namespace ada::ui
