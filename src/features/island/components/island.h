#pragma once
#include "lib/graphics/surface.h"
#include "features/island/api/shelf.h"
#include "components/widgets.h"
#include "app/app.h"

namespace ada::ui {

class Island : public Surface {
public:
    enum class View { Idle, Music, Lyrics, Volume, Battery, Timer, Player, LyricsFull, Shelf, TimerDone };

    bool init();
    void destroy_island();
    void reposition();

    // Events from the App.
    void show_volume(float vol, bool muted);
    void show_battery_activity(bool charging, int percent, bool low);
    void show_shelf();
    void timer_finished();
    void media_changed();
    void artwork_changed(); // the picture for the current track landed (or was cleared)
    void lyrics_changed();
    void settings_changed();
    void debug_expand(bool on) {
        leaveSince_ = on ? GetTickCount64() + 600000 : 0;
        expand(on);
    }

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    int ambient_interval_ms() const override;
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_mouse_up(float x, float y, int button) override;
    void on_wheel(float x, float y, float delta) override;
    HCURSOR cursor_at(float x, float y) override;
    LRESULT on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;

private:
    View resolve_view() const;   // what should be shown right now
    void set_view(View v);
    D2D1_SIZE_F view_size(View v, Canvas* c) const;
    float scale_factor() const;
    void update_window();
    D2D1_RECT_F shape_rect() const; // current animated island rect (DIPs, window-relative)
    void draw_shape(Canvas& c, D2D1_RECT_F r, float radius);
    void paint_compact(Canvas& c, D2D1_RECT_F r, View v, float a);
    void paint_player(Canvas& c, D2D1_RECT_F r, float a);
    void paint_lyrics_full(Canvas& c, D2D1_RECT_F r, float a);
    void paint_shelf(Canvas& c, D2D1_RECT_F r, float a);
    void paint_timer_done(Canvas& c, D2D1_RECT_F r, float a);
    void paint_eq(Canvas& c, D2D1_POINT_2F rightCenter, float height, float a);
    void expand(bool on);
    D2D1_COLOR_F accent() const;
    void ensure_art();
    std::wstring current_lyric(int* index = nullptr) const;

    View view_ = View::Idle;
    bool expanded_ = false;      // user expanded (hover/click)
    bool shelfOpen_ = false;
    bool dragOver_ = false;
    ULONGLONG volumeUntil_ = 0, batteryUntil_ = 0, doneUntil_ = 0;
    ULONGLONG hoverSince_ = 0, leaveSince_ = 0;
    bool hovering_ = false;
    float osdVolume_ = 0;
    bool osdMuted_ = false;
    bool batCharging_ = false, batLow_ = false;
    int batPercent_ = 0;

    Spring W_{200.f}, H_{34.f}, R_{17.f};
    Spring content_{1.f, springs::smooth};
    Spring lyricShift_{0.f, springs::gentle};
    int lastLyricIndex_ = -1;
    float eq_[5]{};
    float peak_ = 0;
    float peakMax_ = 0.02f;
    float eqPhase_ = 0;
    D2D1_COLOR_F accent_ = white();
    Spring accentT_{1.f, springs::gentle};
    D2D1_COLOR_F accentFrom_ = white(), accentTo_ = white();

    ComPtr<ID2D1Bitmap1> art_;
    unsigned artVersion_ = ~0u;

    HitList hits_;
    AnimMap hover_;
    int hot_ = -1;
    bool scrubbing_ = false;
    D2D1_RECT_F progressRect_{};
    int pressedShelf_ = -1;
    D2D1_POINT_2F pressPos_{};
    float margin_ = 22.f; // shadow margin around the shape inside the window
    // The window is larger than the visible shape (shadow + coarse size steps). A window region keeps
    // only the shape clickable, so tabs / buttons right under a compact island stay usable.
    void apply_hit_region();
    RECT regionRc_{-1, -1, -1, -1};
    sys::DropTarget* drop_ = nullptr;
    bool glassHeld_ = false;
};

enum IslandId { kIPrev = 100, kIPlay, kINext, kILyrics, kIShelfBtn, kIProgress, kIBackToPlayer, kIClearShelf,
                kIShelfItemBase = 200, kITimerOk = 300, kIVolume = 310 };

} // namespace ada::ui
