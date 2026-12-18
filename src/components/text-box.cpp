#include "pch.h"
#include "components/text-box.h"

namespace ada::ui {

void TextBox::erase_selection() {
    if (caret == anchor) return;
    size_t a = std::min(caret, anchor), b = std::max(caret, anchor);
    text.erase(a, b - a);
    caret = anchor = a;
}

bool TextBox::on_char(wchar_t ch) {
    if (ch < 32 || ch == 127) return false;
    erase_selection();
    if (text.size() >= 400) return true;
    text.insert(text.begin() + (ptrdiff_t)caret, ch);
    caret = anchor = caret + 1;
    blinkStart = GetTickCount64();
    return true;
}

bool TextBox::on_key(UINT vk) {
    bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    blinkStart = GetTickCount64();
    auto move = [&](size_t pos) {
        caret = pos;
        if (!shift) anchor = caret;
    };
    switch (vk) {
    case VK_LEFT:
        if (!shift && caret != anchor) move(std::min(caret, anchor));
        else if (caret > 0) move(caret - 1);
        return true;
    case VK_RIGHT:
        if (!shift && caret != anchor) move(std::max(caret, anchor));
        else if (caret < text.size()) move(caret + 1);
        return true;
    case VK_HOME: move(0); return true;
    case VK_END: move(text.size()); return true;
    case VK_BACK:
        if (caret != anchor) erase_selection();
        else if (caret > 0) {
            text.erase(caret - 1, 1);
            caret = anchor = caret - 1;
        }
        return true;
    case VK_DELETE:
        if (caret != anchor) erase_selection();
        else if (caret < text.size()) text.erase(caret, 1);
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
                    for (auto& ch : s)
                        if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
                    erase_selection();
                    s = s.substr(0, 400 - std::min<size_t>(400, text.size()));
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

} // namespace ada::ui
