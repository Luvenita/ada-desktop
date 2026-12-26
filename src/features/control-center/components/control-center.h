#pragma once
#include "config/settings.h"
#include "lib/graphics/surface.h"
#include "components/text-box.h"
#include "components/widgets.h"
#include "app/app.h"

namespace ada::ui {

class ControlCenter : public Surface {
public:
    bool init();
    void open();
    void close();
    bool is_open() const { return open_; }

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_mouse_up(float x, float y, int button) override;
    void on_wheel(float x, float y, float delta) override;
    void on_key(UINT vk, bool down) override;
    void on_char(wchar_t ch) override;
    int ambient_interval_ms() const override; // caret blink while the note is being edited
    void on_activate(bool active) override;
    HCURSOR cursor_at(float x, float y) override;
    void refresh() { invalidate(); }
    void debug_edit() {
        edit_ = !edit_;
        editT_.set(edit_ ? 1.f : 0.f);
        relayout();
    }

private:
    struct TileAnim {
        Spring x, y, w, h, alpha;
        bool init = false;
    };
    struct Placed {
        size_t slot;
        int col, row, w, h;
        D2D1_RECT_F rect; // target rect (DIPs, relative to grid origin)
    };

    void relayout();                       // computes placements + window size
    std::vector<std::pair<int, int>> allowed_sizes(const std::wstring& id) const;
    void paint_tile(Canvas& c, const TileSlot& t, D2D1_RECT_F r, int index, float alpha);
    void paint_toggle(Canvas& c, D2D1_RECT_F r, const icon::Glyph& g, const std::wstring& title,
                      const std::wstring& sub, bool on, D2D1_COLOR_F onColor, int index);
    void paint_media(Canvas& c, D2D1_RECT_F r, int index);
    void paint_slider(Canvas& c, D2D1_RECT_F r, bool display, int index);
    void paint_focus(Canvas& c, D2D1_RECT_F r, int index);
    void paint_note(Canvas& c, D2D1_RECT_F r);
    void note_changed();
    void activate_tile(int index, float x, float y);
    int tile_at(float x, float y) const;
    void set_slider(int index, float x);
    std::vector<std::wstring> hidden_tiles() const;
    D2D1_RECT_F grid_origin() const;

    bool open_ = false;
    bool edit_ = false;
    Spring appear_{0.f, springs::snappy};
    Spring editT_{0.f, springs::smooth};
    std::vector<Placed> placed_;
    std::map<std::wstring, TileAnim> anims_;
    std::vector<float> rowY_, rowH_;
    float gridH_ = 0;
    float pad_ = 26.f;
    HitList hits_;
    AnimMap hover_;
    int hot_ = -1;

    // interaction
    enum class Drag { None, Slider, Resize, Move, NoteSelect } drag_ = Drag::None;
    int dragIndex_ = -1;
    D2D1_POINT_2F dragStart_{};
    D2D1_POINT_2F dragPos_{};
    D2D1_RECT_F dragRect0_{};
    bool timerPicker_ = false;
    TextBox note_;
};

enum CcId { kTileBase = 100, kRemoveBase = 200, kResizeBase = 300, kAddBase = 400, kEditBtn = 500, kResetBtn,
            kDoneBtn, kTimerPresetBase = 600, kMediaPrev = 700, kMediaPlay, kMediaNext,
            kNoteClear = 800 };

} // namespace ada::ui
