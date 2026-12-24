#pragma once
#include "lib/graphics/surface.h"
#include "components/widgets.h"
#include "app/app.h"

namespace ada::ui {

class MenuBar : public Surface {
public:
    bool init();
    void layout();               // position on the primary monitor + appbar
    void paint(Canvas& c) override;
    bool tick(float dt) override;
    int poll_interval_ms() const override;
    // A window was opened, closed, activated, minimised or renamed: look again soon. Not at once every
    // time, some apps animate their title.
    void windows_changed() { nextScan_ = nextPoll_ = std::min(nextPoll_, lastScan_ + 60); }
    bool tick_when_hidden() const override { return true; }
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_wheel(float x, float y, float delta) override;
    LRESULT on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;
    void set_active_panel(Panel p) { active_ = p; invalidate(); }
    void refresh() { invalidate(); }
    void set_suppressed(bool s); // fullscreen apps: hide completely
    bool auto_hidden() const { return autoHidden_; }

private:
    enum Item { kWifi = 1, kBluetooth, kVolume, kBattery, kControl, kMenu, kPower, kClock };
    Panel panel_for(int item) const;
    // Smart mode: the bar never reserves screen space (no work-area changes = no re-layout of every
    // maximised window). It slides away while the foreground window reaches under it, and holding the
    // pointer at the top edge reveals it as an overlay.
    void update_smart(ULONGLONG now);
    void set_reserved(bool on);
    void scan_windows(bool& fgCovers, bool& anyCovers) const;
    void apply_region();
    bool overWindow_ = false;   // some app window is under the bar: draw a solid background
    Spring solid_{0.f, springs::smooth};
    uint64_t regionKey_ = 0;    // signature of the current window region
    bool autoHidden_ = false;
    bool revealed_ = false;
    bool suppressed_ = false;
    bool reserved_ = true;
    bool wantHidden_ = false;
    ULONGLONG wantSince_ = 0;
    ULONGLONG edgeSince_ = 0;
    ULONGLONG leaveSince_ = 0;
    ULONGLONG nextPoll_ = 0;    // pointer / state check
    ULONGLONG nextScan_ = 0;    // window walk (the expensive part)
    ULONGLONG lastScan_ = 0;
    bool fgCovers_ = false, anyCovers_ = false;
    Spring slide_{0.f, springs::smooth}; // 0 visible, 1 slid away
    HitList hits_;
    AnimMap hover_;
    int hot_ = -1;
    Panel active_ = Panel::None;
    UINT appbarMsg_ = 0;
    UINT taskbarCreatedMsg_ = 0;
    bool appbar_ = false;
    std::wstring lastClock_;
    ULONGLONG nextClockCheck_ = 0;
};

} // namespace ada::ui
