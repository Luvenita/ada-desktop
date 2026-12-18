#pragma once
#include "components/widgets.h"

namespace ada::ui {

// Minimal single-line text editor (caret, selection, clipboard).
class TextBox {
public:
    std::wstring text;
    size_t caret = 0, anchor = 0;
    bool focused = false;
    ULONGLONG blinkStart = 0;
    bool chrome = true;      // draw the field background / focus ring (off: caller draws its own)
    float fontSize = 13.f;

    void set(const std::wstring& t) { text = t; caret = anchor = t.size(); }
    bool on_key(UINT vk);      // returns true if handled (Enter/Escape are NOT handled here)
    bool on_char(wchar_t ch);
    void paint(Canvas& c, D2D1_RECT_F r, const std::wstring& placeholder);
    void click(Canvas* c, float localX); // positions caret (needs last layout)
    void click_at(float localX);

private:
    void erase_selection();
    float scroll_ = 0;
    ComPtr<IDWriteTextLayout> layout_;
};

} // namespace ada::ui
