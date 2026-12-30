#include "pch.h"
#include "features/launcher/api/search-text.h"

namespace ada::sys {

wchar_t fold_turkish_char(wchar_t ch) {
    switch (ch) {
    case L'\u0131': // ı
    case L'\u0130': // İ
        return L'i';
    case L'\u015F': // ş
    case L'\u015E': // Ş
        return L's';
    case L'\u011F': // ğ
    case L'\u011E': // Ğ
        return L'g';
    case L'\u00FC': // ü
    case L'\u00DC': // Ü
        return L'u';
    case L'\u00F6': // ö
    case L'\u00D6': // Ö
        return L'o';
    case L'\u00E7': // ç
    case L'\u00C7': // Ç
        return L'c';
    default:
        return ch;
    }
}

bool is_combining_mark(wchar_t ch, WORD ctype3) {
    if ((ctype3 & C3_NONSPACING) != 0) return true;
    return (ch >= 0x0300 && ch <= 0x036F) ||
           (ch >= 0x1AB0 && ch <= 0x1AFF) ||
           (ch >= 0x1DC0 && ch <= 0x1DFF) ||
           (ch >= 0x20D0 && ch <= 0x20FF) ||
           (ch >= 0xFE20 && ch <= 0xFE2F);
}

std::wstring normalize_search_text(std::wstring_view src) {
    if (src.empty()) return {};

    // Fast path for pure ASCII strings (no diacritics, no locale surprises).
    bool pureAscii = true;
    for (wchar_t ch : src) {
        if (ch >= 0x80) {
            pureAscii = false;
            break;
        }
    }
    if (pureAscii) {
        std::wstring out;
        out.resize(src.size());
        for (size_t i = 0; i < src.size(); ++i) {
            wchar_t ch = src[i];
            if (ch >= L'A' && ch <= L'Z') {
                ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
            out[i] = ch;
        }
        return out;
    }

    // 1. Lower-case with user default locale.
    std::wstring lowered;
    const int lowerLen = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_LOWERCASE,
                                       src.data(), static_cast<int>(src.size()),
                                       nullptr, 0, nullptr, nullptr, 0);
    if (lowerLen > 0) {
        lowered.resize(static_cast<size_t>(lowerLen));
        const int written = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_LOWERCASE,
                                          src.data(), static_cast<int>(src.size()),
                                          lowered.data(), lowerLen, nullptr, nullptr, 0);
        if (written > 0) {
            lowered.resize(static_cast<size_t>(written));
        }
    } else {
        lowered.assign(src);
    }

    // 2. Fold Turkish characters directly before composite decomposition.
    for (wchar_t& ch : lowered) {
        ch = fold_turkish_char(ch);
    }

    // 3. Decompose remaining diacritics with FoldStringW(MAP_COMPOSITE).
    std::wstring folded;
    const int foldLen = FoldStringW(MAP_COMPOSITE, lowered.data(), static_cast<int>(lowered.size()),
                                    nullptr, 0);
    if (foldLen > 0) {
        folded.resize(static_cast<size_t>(foldLen));
        const int written = FoldStringW(MAP_COMPOSITE, lowered.data(), static_cast<int>(lowered.size()),
                                        folded.data(), foldLen);
        if (written > 0) {
            folded.resize(static_cast<size_t>(written));
        } else {
            folded = std::move(lowered);
        }
    } else {
        folded = std::move(lowered);
    }

    // 4. Drop combining marks and apply a final Turkish fold pass.
    std::vector<WORD> c3(folded.size(), 0);
    if (!folded.empty()) {
        GetStringTypeW(CT_CTYPE3, folded.data(), static_cast<int>(folded.size()), c3.data());
    }

    std::wstring out;
    out.reserve(folded.size());
    for (size_t i = 0; i < folded.size(); ++i) {
        const wchar_t ch = folded[i];
        if (is_combining_mark(ch, c3[i])) continue;
        out.push_back(fold_turkish_char(ch));
    }
    return out;
}

bool is_word_separator(wchar_t ch) {
    return ch == L' ' || ch == L'-' || ch == L'.' || ch == L'_' ||
           ch == L'/' || ch == L'\\' || ch == L'\t' || ch == L'(' ||
           ch == L')' || ch == L'&' || ch == L':';
}

} // namespace ada::sys
