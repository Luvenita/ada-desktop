#pragma once
#include "components/widgets.h"

namespace ada::ui {

// Minimal text editor (caret, selection, clipboard). Single line by default; `multiline` wraps the
// text, takes Enter as a line break and scrolls vertically.
class TextBox {
public:
    std::wstring text;
    size_t caret = 0, anchor = 0;
    bool focused = false;
    ULONGLONG blinkStart = 0;
    bool chrome = true;      // draw the field background / focus ring (off: caller draws its own)
    float fontSize = 13.f;
    bool multiline = false;
    size_t maxLength = 400;

    void set(const std::wstring& t) {
        text = t;
        caret = anchor = t.size();
        reveal_ = true;
    }
    bool on_key(UINT vk);      // returns true if handled (Escape, and Enter in a single line, are NOT handled here)
    bool on_char(wchar_t ch);
    void paint(Canvas& c, D2D1_RECT_F r, const std::wstring& placeholder);
    void click(Canvas* c, float localX); // positions caret (needs last layout)
    void click_at(float localX);
    // Multiline only; coordinates are relative to the surface, like the rect given to paint().
    void click_point(float x, float y, bool extendSelection);
    bool scroll_by(float dy);  // true when the text moved

private:
    void erase_selection();
    size_t prev(size_t pos) const; // neighbouring caret positions, never inside a surrogate pair (emoji)
    size_t next(size_t pos) const;
    size_t line_from(size_t pos, int dir); // caret position one visual line up (-1) or down (+1)
    size_t hit(float x, float y);          // layout coordinates -> caret position
    void paint_multiline(Canvas& c, D2D1_RECT_F r, const std::wstring& placeholder);
    float scroll_ = 0;
    float maxScroll_ = 0;
    bool reveal_ = true;             // scroll the caret into view on the next paint
    D2D1_POINT_2F origin_{};         // where the multiline layout was drawn
    ComPtr<IDWriteTextLayout> layout_;
};

} // namespace ada::ui
