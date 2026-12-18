#pragma once
// Focus (pomodoro) widget: a floating glass card under the menu bar with Focus / Break modes, a
// circular progress ring with the remaining time, reset / play-pause / skip buttons, session dots and
// a "- 25 min +" duration stepper. The timer itself lives in App (App::focus + App::timer), so the
// island shows the running countdown and the session survives closing the widget.
#include "lib/graphics/surface.h"
#include "components/widgets.h"

namespace ada::ui {

class FocusPanel : public Surface {
public:
    bool init();
    void open(int anchorXpx);   // card centred under this screen x (clamped to the monitor)
    void close();
    void toggle(int anchorXpx);
    bool is_open() const { return open_; }

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    int ambient_interval_ms() const override; // 250 ms while the timer runs (countdown + ring)
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_mouse_up(float x, float y, int button) override;
    void on_key(UINT vk, bool down) override; // Space = play/pause, Esc = close, R = reset
    void on_activate(bool active) override;   // closes on focus loss
    HCURSOR cursor_at(float x, float y) override;

private:
    void place();

    bool open_ = false;
    ULONGLONG closedAt_ = 0;
    int anchorX_ = 0;
    Spring appear_{0.f, springs::snappy};
    Spring ring_{0.f, springs::smooth};   // animated progress 0..1
    Spring modeT_{0.f, springs::snappy};  // 0 = Focus pill selected, 1 = Break pill selected
    HitList hits_;
    AnimMap hl_;
    int hot_ = -1;
    int pressed_ = -1;
    float W_ = 300.f, H_ = 336.f, pad_ = 26.f;
};

} // namespace ada::ui
