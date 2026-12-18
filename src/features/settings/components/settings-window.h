#pragma once
#include "lib/graphics/surface.h"
#include "components/widgets.h"

namespace ada::ui {

class SettingsWindow : public Surface {
public:
    bool init();
    void open();
    void debug_view(int page, bool bottom) { // snapshot tooling
        page_ = page;
        scroll_.snap(0.f);
        debugBottom_ = bottom;
        invalidate();
    }

    void paint(Canvas& c) override;
    bool tick(float dt) override;
    void on_mouse_move(float x, float y) override;
    void on_mouse_leave() override;
    void on_mouse_down(float x, float y, int button) override;
    void on_wheel(float x, float y, float delta) override;
    void on_key(UINT vk, bool down) override;
    HCURSOR cursor_at(float x, float y) override;
    LRESULT on_message(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;

private:
    struct Pal {
        D2D1_COLOR_F bg, sidebar, card, border, text, text2, hover, select, accent;
    };
    Pal pal() const;
    void sync_client_rect();
    float paint_general(Canvas& c, float x, float y, float w);
    float paint_appearance(Canvas& c, float x, float y, float w);
    float paint_about(Canvas& c, float x, float y, float w);
    float section(Canvas& c, float x, float y, float w, const wchar_t* title);
    float switch_row(Canvas& c, float x, float y, float w, int id, const wchar_t* title, const wchar_t* desc, bool on,
                     bool last);
    void card(Canvas& c, D2D1_RECT_F r);
    void island_preview(Canvas& c, D2D1_RECT_F r, int theme, int style);
    void click(int id);

    bool debugBottom_ = false;
    int page_ = 1; // 0 general, 1 appearance, 2 about
    Spring scroll_{0.f, springs::smooth};
    float contentH_ = 0;
    HitList hits_;
    AnimMap anim_;
    int hot_ = -1;
};

} // namespace ada::ui
