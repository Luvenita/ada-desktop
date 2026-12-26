#include "pch.h"
#include "components/text-box.h"

namespace ada::ui {

void TextBox::erase_selection() {
    if (caret == anchor) return;
    size_t a = std::min(caret, anchor), b = std::max(caret, anchor);
    text.erase(a, b - a);
    caret = anchor = a;
}

size_t TextBox::prev(size_t pos) const {
    if (pos == 0) return 0;
    --pos;
    if (pos > 0 && IS_LOW_SURROGATE(text[pos]) && IS_HIGH_SURROGATE(text[pos - 1])) --pos;
    return pos;
}

size_t TextBox::next(size_t pos) const {
    if (pos >= text.size()) return text.size();
    ++pos;
    if (pos < text.size() && IS_LOW_SURROGATE(text[pos]) && IS_HIGH_SURROGATE(text[pos - 1])) ++pos;
    return pos;
}

bool TextBox::on_char(wchar_t ch) {
    if (ch < 32 || ch == 127) return false;
    erase_selection();
    reveal_ = true;
    // An emoji arrives as two characters: only start one when both halves fit.
    if (text.size() + (IS_HIGH_SURROGATE(ch) ? 1 : 0) >= maxLength) return true;
    text.insert(text.begin() + (ptrdiff_t)caret, ch);
    caret = anchor = caret + 1;
    blinkStart = GetTickCount64();
    return true;
}

bool TextBox::on_key(UINT vk) {
    bool shift = GetKeyState(VK_SHIFT) < 0;
    bool ctrl = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0; // AltGr reports Ctrl+Alt
    blinkStart = GetTickCount64();
    reveal_ = true;
    auto move = [&](size_t pos) {
        caret = pos;
        if (!shift) anchor = caret;
    };
    switch (vk) {
    case VK_LEFT:
        if (!shift && caret != anchor) move(std::min(caret, anchor));
        else if (caret > 0) move(prev(caret));
        return true;
    case VK_RIGHT:
        if (!shift && caret != anchor) move(std::max(caret, anchor));
        else if (caret < text.size()) move(next(caret));
        return true;
    case VK_UP:
    case VK_DOWN:
        if (!multiline) return false;
        move(line_from(caret, vk == VK_UP ? -1 : 1));
        return true;
    case VK_RETURN:
        if (!multiline) return false;
        erase_selection();
        if (text.size() < maxLength) {
            text.insert(text.begin() + (ptrdiff_t)caret, L'\n');
            caret = anchor = caret + 1;
        }
        return true;
    case VK_HOME: {
        size_t br = multiline && !ctrl && caret > 0 ? text.rfind(L'\n', caret - 1) : std::wstring::npos;
        move(br == std::wstring::npos ? 0 : br + 1);
        return true;
    }
    case VK_END: {
        size_t br = multiline && !ctrl ? text.find(L'\n', caret) : std::wstring::npos;
        move(br == std::wstring::npos ? text.size() : br);
        return true;
    }
    case VK_BACK:
        if (caret != anchor) erase_selection();
        else if (caret > 0) {
            size_t p = prev(caret);
            text.erase(p, caret - p);
            caret = anchor = p;
        }
        return true;
    case VK_DELETE:
        if (caret != anchor) erase_selection();
        else if (caret < text.size()) text.erase(caret, next(caret) - caret);
        return true;
    }
    if (ctrl) {
        if (vk == 'A') {
            anchor = 0;
            caret = text.size();
            return true;
        }
        if (vk == 'C' || vk == 'X') {
            size_t a = std::min(caret, anchor), b = std::max(caret, anchor);
            if (a == b) return true;
            std::wstring sel = text.substr(a, b - a);
            if (OpenClipboard(nullptr)) {
                EmptyClipboard();
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (sel.size() + 1) * sizeof(wchar_t));
                if (g) {
                    memcpy(GlobalLock(g), sel.c_str(), (sel.size() + 1) * sizeof(wchar_t));
                    GlobalUnlock(g);
                    SetClipboardData(CF_UNICODETEXT, g);
                }
                CloseClipboard();
            }
            if (vk == 'X') erase_selection();
            return true;
        }
        if (vk == 'V') {
            if (OpenClipboard(nullptr)) {
                if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                    std::wstring s = static_cast<const wchar_t*>(GlobalLock(h));
                    GlobalUnlock(h);
                    if (multiline) std::erase(s, L'\r');
                    for (auto& ch : s)
                        if (ch == L'\r' || (ch == L'\n' && !multiline) || ch == L'\t') ch = L' ';
                    erase_selection();
                    s = s.substr(0, maxLength - std::min(maxLength, text.size()));
                    if (!s.empty() && IS_HIGH_SURROGATE(s.back())) s.pop_back();
                    text.insert(caret, s);
                    caret = anchor = caret + s.size();
                }
                CloseClipboard();
            }
            return true;
        }
    }
    return false;
}

void TextBox::paint(Canvas& c, D2D1_RECT_F r, const std::wstring& placeholder) {
    if (multiline) return paint_multiline(c, r, placeholder);
    if (chrome) {
        c.fill_rrect(r, 9.f, white(focused ? 0.16f : 0.10f));
        if (focused) c.stroke_rrect(inset(r, -1, -1), 10.f, with_alpha(theme::blue(), 0.85f), 2.f);
    }
    D2D1_RECT_F tr = inset(r, 10, 0);
    if (text.empty()) {
        c.text(placeholder, tr, ts(fontSize, gfx::Weight::Regular, theme::text3()));
        layout_.Reset();
    }
    auto& G = gfx::G();
    layout_.Reset();
    G.dw->CreateTextLayout(text.c_str(), (UINT32)text.size(), gfx::text_format(fontSize, gfx::Weight::Regular), 4000.f, rh(tr),
                           &layout_);
    if (!layout_) return;
    layout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    float cx = 0, cy = 0;
    DWRITE_HIT_TEST_METRICS hm{};
    layout_->HitTestTextPosition((UINT32)caret, FALSE, &cx, &cy, &hm);
    float visible = rw(tr);
    if (cx - scroll_ > visible - 4) scroll_ = cx - visible + 4;
    if (cx - scroll_ < 0) scroll_ = cx;
    c.push_clip(tr);
    if (caret != anchor) {
        float ax = 0, ay = 0;
        layout_->HitTestTextPosition((UINT32)anchor, FALSE, &ax, &ay, &hm);
        float x0 = std::min(ax, cx) - scroll_, x1 = std::max(ax, cx) - scroll_;
        c.fill_rect(D2D1::RectF(tr.left + x0, r.top + 7, tr.left + x1, r.bottom - 7), with_alpha(theme::blue(), 0.55f));
    }
    if (!text.empty())
        c.dc()->DrawTextLayout(D2D1::Point2F(tr.left - scroll_, tr.top), layout_.Get(), c.brush(white(c.opacity())));
    bool blinkOn = ((GetTickCount64() - blinkStart) / 530) % 2 == 0;
    if (focused && blinkOn) {
        float x = tr.left + cx - scroll_;
        c.line(D2D1::Point2F(x, r.top + 8), D2D1::Point2F(x, r.bottom - 8), white(), 1.5f, false);
    }
    c.pop_clip();
}

void TextBox::click_at(float localX) {
    if (!layout_) {
        caret = anchor = text.size();
        return;
    }
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS hm{};
    layout_->HitTestPoint(localX - 10 + scroll_, 5, &trailing, &inside, &hm);
    caret = anchor = std::min(text.size(), (size_t)hm.textPosition + (trailing ? 1 : 0));
    blinkStart = GetTickCount64();
}

void TextBox::click(Canvas*, float localX) { click_at(localX); }

void TextBox::paint_multiline(Canvas& c, D2D1_RECT_F r, const std::wstring& placeholder) {
    layout_.Reset();
    if (FAILED(gfx::G().dw->CreateTextLayout(text.c_str(), (UINT32)text.size(), gfx::text_format(fontSize, gfx::Weight::Regular),
                                             rw(r), 100000.f, &layout_)))
        return;
    layout_->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK); // long links break instead of leaving the box
    layout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    layout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    float cx = 0, cy = 0;
    DWRITE_HIT_TEST_METRICS hm{};
    layout_->HitTestTextPosition((UINT32)caret, FALSE, &cx, &cy, &hm);
    DWRITE_TEXT_METRICS tm{};
    layout_->GetMetrics(&tm);
    float content = std::max(tm.height, cy + hm.height); // a trailing line break opens one more line
    maxScroll_ = std::max(0.f, content - rh(r));
    if (reveal_) {
        if (cy < scroll_) scroll_ = cy;
        if (cy + hm.height > scroll_ + rh(r)) scroll_ = cy + hm.height - rh(r);
        reveal_ = false;
    }
    scroll_ = std::clamp(scroll_, 0.f, maxScroll_);
    origin_ = D2D1::Point2F(r.left, r.top + std::max(0.f, (rh(r) - content) / 2) - scroll_);

    c.push_clip(r);
    if (text.empty()) c.text(placeholder, r, ts(fontSize, gfx::Weight::Regular, theme::text2()));
    if (caret != anchor) {
        UINT32 a = (UINT32)std::min(caret, anchor), n = (UINT32)std::max(caret, anchor) - a, count = 0;
        layout_->HitTestTextRange(a, n, origin_.x, origin_.y, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> rows(count);
        if (count && SUCCEEDED(layout_->HitTestTextRange(a, n, origin_.x, origin_.y, rows.data(), count, &count)))
            for (auto& m : rows)
                c.fill_rect(D2D1::RectF(m.left, m.top, m.left + std::max(m.width, 3.f), m.top + m.height),
                            with_alpha(theme::blue(), 0.55f));
    }
    if (!text.empty()) c.dc()->DrawTextLayout(origin_, layout_.Get(), c.brush(white(c.opacity())));
    if (focused && ((GetTickCount64() - blinkStart) / 530) % 2 == 0) {
        float x = std::min(origin_.x + cx + 0.75f, r.right - 1.f);
        c.line(D2D1::Point2F(x, origin_.y + cy + 1), D2D1::Point2F(x, origin_.y + cy + hm.height - 1), white(), 1.5f, false);
    }
    c.pop_clip();
}

size_t TextBox::hit(float x, float y) {
    if (!layout_) return text.size();
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS hm{};
    layout_->HitTestPoint(x, y, &trailing, &inside, &hm);
    size_t pos = std::min<size_t>(text.size(), hm.textPosition);
    // Past the end of a line the trailing edge of the line break would be the next line.
    if (trailing && !(pos < text.size() && text[pos] == L'\n')) pos = std::min<size_t>(text.size(), pos + hm.length);
    return pos;
}

size_t TextBox::line_from(size_t pos, int dir) {
    if (!layout_) return pos;
    float x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS hm{};
    layout_->HitTestTextPosition((UINT32)pos, FALSE, &x, &y, &hm);
    float target = y + hm.height * 0.5f + dir * hm.height;
    if (target < 0) return 0;
    float lastX = 0, lastY = 0;
    DWRITE_HIT_TEST_METRICS last{};
    layout_->HitTestTextPosition((UINT32)text.size(), FALSE, &lastX, &lastY, &last);
    if (target > lastY + last.height) return text.size();
    // On an empty last line there is no character to hit.
    if (target > lastY && !text.empty() && text.back() == L'\n') return text.size();
    return hit(x, target);
}

void TextBox::click_point(float x, float y, bool extendSelection) {
    float ly = y - origin_.y;
    float lastX = 0, lastY = 0;
    DWRITE_HIT_TEST_METRICS last{};
    if (layout_) layout_->HitTestTextPosition((UINT32)text.size(), FALSE, &lastX, &lastY, &last);
    bool emptyLast = !text.empty() && text.back() == L'\n' && ly > lastY;
    caret = emptyLast ? text.size() : hit(x - origin_.x, ly);
    if (!extendSelection) anchor = caret;
    reveal_ = true;
    blinkStart = GetTickCount64();
}

bool TextBox::scroll_by(float dy) {
    float to = std::clamp(scroll_ + dy, 0.f, maxScroll_);
    if (to == scroll_) return false;
    scroll_ = to;
    return true;
}

} // namespace ada::ui
