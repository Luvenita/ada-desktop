#include "pch.h"
#include "features/launcher/api/catalog.h"

#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"
#include "config/settings.h"
#include "config/demo.h"

#include <cwchar>
#include <deque>
#include <propsys.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <unordered_set>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "uuid.lib")

namespace ada::sys {

namespace {

// -----------------------------------------------------------------------------
// RAII wrappers & basic utilities
// -----------------------------------------------------------------------------

struct UniqueHandle {
    HANDLE h = nullptr;
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : h(handle) {}
    ~UniqueHandle() { reset(); }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    void reset(HANDLE next = nullptr) noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
        }
        h = next;
    }
    HANDLE get() const noexcept { return h; }
    explicit operator bool() const noexcept { return h != nullptr && h != INVALID_HANDLE_VALUE; }
};

struct UniqueHBitmap {
    HBITMAP h = nullptr;
    UniqueHBitmap() = default;
    explicit UniqueHBitmap(HBITMAP bm) : h(bm) {}
    ~UniqueHBitmap() { reset(); }
    UniqueHBitmap(const UniqueHBitmap&) = delete;
    UniqueHBitmap& operator=(const UniqueHBitmap&) = delete;
    void reset(HBITMAP next = nullptr) noexcept {
        if (h != nullptr) {
            DeleteObject(h);
        }
        h = next;
    }
    HBITMAP get() const noexcept { return h; }
    explicit operator bool() const noexcept { return h != nullptr; }
};

long long filetime_to_unix(const FILETIME& ft) {
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff = 116444736000000000ULL;
    if (ui.QuadPart < kEpochDiff) return 0;
    return static_cast<long long>((ui.QuadPart - kEpochDiff) / 10000000ULL);
}

uint64_t filetime_to_u64(const FILETIME& ft) {
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return ui.QuadPart;
}

long long now_unix_seconds() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return filetime_to_unix(ft);
}

std::wstring to_lower_invariant(std::wstring_view s) {
    if (s.empty()) return {};
    const int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                                     s.data(), static_cast<int>(s.size()),
                                     nullptr, 0, nullptr, nullptr, 0);
    if (needed <= 0) {
        std::wstring out(s);
        for (wchar_t& ch : out) {
            if (ch >= L'A' && ch <= L'Z') {
                ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
        }
        return out;
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                                      s.data(), static_cast<int>(s.size()),
                                      out.data(), needed, nullptr, nullptr, 0);
    if (written > 0) {
        out.resize(static_cast<size_t>(written));
    }
    return out;
}

bool iequals(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    if (a.empty()) return true;
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
                                b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool ends_with_ci(std::wstring_view s, std::wstring_view suffix) {
    if (s.size() < suffix.size()) return false;
    return iequals(s.substr(s.size() - suffix.size()), suffix);
}

void trim_inplace(std::wstring& s) {
    auto is_space = [](wchar_t ch) {
        return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
    };
    size_t start = 0;
    while (start < s.size() && is_space(s[start])) ++start;
    size_t end = s.size();
    while (end > start && is_space(s[end - 1])) --end;
    if (start > 0 || end < s.size()) {
        s = s.substr(start, end - start);
    }
}

std::wstring_view trim_view(std::wstring_view s) {
    auto is_space = [](wchar_t ch) {
        return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
    };
    size_t start = 0;
    while (start < s.size() && is_space(s[start])) ++start;
    size_t end = s.size();
    while (end > start && is_space(s[end - 1])) --end;
    return s.substr(start, end - start);
}

std::wstring_view file_name_of(std::wstring_view path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring_view::npos) ? path : path.substr(pos + 1);
}

std::wstring folder_of(std::wstring_view path) {
    const size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring_view::npos) return {};
    if (pos == 2 && path[1] == L':') {
        return std::wstring(path.substr(0, 3));
    }
    return std::wstring(path.substr(0, pos));
}

std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                            out.data(), needed, nullptr, nullptr);
    if (written <= 0) return {};
    out.resize(static_cast<size_t>(written));
    return out;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                           nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                            out.data(), needed);
    if (written <= 0) return {};
    out.resize(static_cast<size_t>(written));
    return out;
}

std::wstring expand_env_strings(const std::wstring& s) {
    if (s.find(L'%') == std::wstring::npos) return s;
    const DWORD needed = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
    if (needed == 0) return s;
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const DWORD written = ExpandEnvironmentStringsW(s.c_str(), out.data(), needed);
    if (written == 0 || written > needed) return s;
    if (!out.empty() && out[static_cast<size_t>(written) - 1] == L'\0') {
        out.resize(static_cast<size_t>(written) - 1);
    } else {
        out.resize(static_cast<size_t>(written));
    }
    return out;
}

std::wstring url_encode_utf8(std::wstring_view text) {
    const std::string utf8 = wide_to_utf8(text);
    static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    std::wstring out;
    out.reserve(utf8.size() * 3);
    for (unsigned char c : utf8) {
        const bool unreserved =
            (c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(static_cast<wchar_t>(c));
        } else {
            out.push_back(L'%');
            out.push_back(kHex[(c >> 4) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

// -----------------------------------------------------------------------------
// Search text normalisation & Turkish diacritic folding
// -----------------------------------------------------------------------------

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

struct IndexedText {
    std::wstring norm;
    std::wstring initials;
    std::vector<uint16_t> wordStarts;
};

void append_normalized_unit(wchar_t ch, std::wstring& out) {
    if (ch < 0x80) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
        out.push_back(ch);
        return;
    }

    wchar_t pre = fold_turkish_char(ch);
    if (pre < 0x80) {
        out.push_back(pre);
        return;
    }

    wchar_t lowerBuf[8] = {};
    int lowerN = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_LOWERCASE,
                               &pre, 1, lowerBuf, static_cast<int>(std::size(lowerBuf)),
                               nullptr, nullptr, 0);
    if (lowerN <= 0) {
        lowerBuf[0] = pre;
        lowerN = 1;
    }
    for (int i = 0; i < lowerN; ++i) {
        lowerBuf[i] = fold_turkish_char(lowerBuf[i]);
    }

    wchar_t foldBuf[16] = {};
    int foldN = FoldStringW(MAP_COMPOSITE, lowerBuf, lowerN,
                            foldBuf, static_cast<int>(std::size(foldBuf)));
    if (foldN <= 0) {
        for (int i = 0; i < lowerN; ++i) {
            out.push_back(lowerBuf[i]);
        }
        return;
    }

    WORD c3[16] = {};
    GetStringTypeW(CT_CTYPE3, foldBuf, foldN, c3);
    for (int i = 0; i < foldN; ++i) {
        if (is_combining_mark(foldBuf[i], c3[i])) continue;
        out.push_back(fold_turkish_char(foldBuf[i]));
    }
}

IndexedText build_indexed_text(std::wstring_view raw) {
    IndexedText idx;
    if (raw.empty()) return idx;

    idx.norm.reserve(raw.size());
    std::vector<WORD> c1(raw.size(), 0);
    GetStringTypeW(CT_CTYPE1, raw.data(), static_cast<int>(raw.size()), c1.data());

    bool prevSep = true;
    for (size_t i = 0; i < raw.size(); ++i) {
        const wchar_t ch = raw[i];

        // Preserve surrogate pairs verbatim.
        if (IS_HIGH_SURROGATE(ch) && i + 1 < raw.size() && IS_LOW_SURROGATE(raw[i + 1])) {
            idx.norm.push_back(ch);
            idx.norm.push_back(raw[i + 1]);
            prevSep = false;
            ++i;
            continue;
        }

        if (is_word_separator(ch)) {
            idx.norm.push_back(ch);
            prevSep = true;
            continue;
        }

        const bool curUpper = (c1[i] & C1_UPPER) != 0;
        const bool prevLower = (i > 0) && ((c1[i - 1] & C1_LOWER) != 0);
        const bool prevUpper = (i > 0) && ((c1[i - 1] & C1_UPPER) != 0);
        const bool nextLower = (i + 1 < raw.size()) && ((c1[i + 1] & C1_LOWER) != 0);
        const bool camelBoundary = curUpper && (prevLower || (prevUpper && nextLower));

        const size_t offsetBefore = idx.norm.size();
        append_normalized_unit(ch, idx.norm);

        if ((prevSep || camelBoundary) && idx.norm.size() > offsetBefore) {
            if (offsetBefore <= 0xFFFFu) {
                idx.wordStarts.push_back(static_cast<uint16_t>(offsetBefore));
            }
            idx.initials.push_back(idx.norm[offsetBefore]);
        }
        prevSep = false;
    }

    return idx;
}

float score_indexed_text(const IndexedText& text, std::wstring_view q) {
    if (q.empty() || text.norm.empty()) return 0.f;
    const std::wstring_view norm = text.norm;

    if (norm == q) return 100.f;
    if (norm.starts_with(q)) return 90.f;

    for (uint16_t start : text.wordStarts) {
        if (start == 0) continue;
        if (start < norm.size() && norm.substr(start).starts_with(q)) {
            return 75.f;
        }
    }

    if (q.size() >= 2 && !text.initials.empty()) {
        if (text.initials.find(q) != std::wstring::npos) {
            return 65.f;
        }
    }

    if (norm.find(q) != std::wstring_view::npos) {
        return 50.f;
    }

    // Subsequence fuzzy match (20..40, shorter span scores higher).
    if (q.size() >= 2 && q.size() <= norm.size()) {
        size_t qi = 0;
        size_t endIdx = 0;
        for (size_t i = 0; i < norm.size() && qi < q.size(); ++i) {
            if (norm[i] == q[qi]) {
                ++qi;
                if (qi == q.size()) {
                    endIdx = i;
                }
            }
        }
        if (qi == q.size()) {
            // Backward tightening pass finds the minimal-span ending at endIdx.
            size_t bi = q.size();
            size_t startIdx = endIdx;
            for (size_t i = endIdx + 1; i > 0 && bi > 0; --i) {
                if (norm[i - 1] == q[bi - 1]) {
                    --bi;
                    startIdx = i - 1;
                }
            }
            const size_t span = endIdx - startIdx + 1;
            const float compactness = static_cast<float>(q.size()) / static_cast<float>(span);
            return 20.f + 20.f * compactness;
        }
    }

    return 0.f;
}

bool contains_whole_word(std::wstring_view haystack, std::wstring_view word) {
    if (word.empty() || haystack.size() < word.size()) return false;
    auto is_alnum = [](wchar_t ch) {
        return (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9');
    };
    size_t pos = 0;
    while ((pos = haystack.find(word, pos)) != std::wstring_view::npos) {
        const bool leftOk = (pos == 0) || !is_alnum(haystack[pos - 1]);
        const size_t after = pos + word.size();
        const bool rightOk = (after >= haystack.size()) || !is_alnum(haystack[after]);
        if (leftOk && rightOk) return true;
        pos += 1;
    }
    return false;
}

// -----------------------------------------------------------------------------
// Static Settings pages table (search)
// -----------------------------------------------------------------------------

struct SettingSpec {
    const wchar_t* uri;
    const wchar_t* trTitle;
    const wchar_t* enTitle;
    const wchar_t* keywords;
};

struct IndexedSetting {
    const wchar_t* uri;
    const wchar_t* trTitle;
    const wchar_t* enTitle;
    IndexedText trIdx;
    IndexedText enIdx;
    IndexedText kwIdx;
};

const std::vector<IndexedSetting>& indexed_settings() {
    static const std::vector<IndexedSetting> kTable = []() {
        static constexpr SettingSpec kSpecs[] = {
            { L"ms-settings:display", L"Ekran", L"Display",
              L"ekran cozunurluk parlaklik monitor olcek screen resolution brightness monitor scale hdr" },
            { L"ms-settings:nightlight", L"Gece ışığı", L"Night light",
              L"gece isigi mavi isik blue light warm filter ekran" },
            { L"ms-settings:sound", L"Ses", L"Sound",
              L"ses hoparlor mikrofon duzey volume audio speaker microphone" },
            { L"ms-settings:sound-devices", L"Ses cihazları", L"Sound devices",
              L"ses cihazlari hoparlor mikrofon cikis giris output input audio devices" },
            { L"ms-settings:notifications", L"Bildirimler ve eylemler", L"Notifications & actions",
              L"bildirim bildirimler uyari notification alerts banner" },
            { L"ms-settings:quiethours", L"Odaklanma yardımı", L"Focus assist",
              L"odaklanma rahatsiz etme sessiz do not disturb dnd quiet hours" },
            { L"ms-settings:powersleep", L"Güç ve uyku", L"Power & sleep",
              L"guc uyku ekran kapanma power sleep standby" },
            { L"ms-settings:batterysaver", L"Pil", L"Battery",
              L"pil batarya tasarruf sarj battery saver power" },
            { L"ms-settings:storagesense", L"Depolama", L"Storage",
              L"depolama disk alan temizle storage sense disk space" },
            { L"ms-settings:multitasking", L"Çoklu görev", L"Multitasking",
              L"coklu gorev pencere tutturma snap virtual desktop sanal masaustu alt tab" },
            { L"ms-settings:clipboard", L"Pano", L"Clipboard",
              L"pano gecmis kopyala yapistir history copy paste" },
            { L"ms-settings:about", L"Hakkında", L"About",
              L"hakkinda sistem ram islemci bilgisayar adi system info specs pc name" },
            { L"ms-settings:bluetooth", L"Bluetooth ve diğer cihazlar", L"Bluetooth & other devices",
              L"bluetooth cihaz kulaklik baglan device pair wireless" },
            { L"ms-settings:printers", L"Yazıcılar ve tarayıcılar", L"Printers & scanners",
              L"yazici tarayici baski printer scanner print" },
            { L"ms-settings:mousetouchpad", L"Fare", L"Mouse",
              L"fare imlec hiz pointer cursor speed scroll click" },
            { L"ms-settings:devices-touchpad", L"Dokunmatik yüzey", L"Touchpad",
              L"dokunmatik yuzey touchpad trackpad mousetouchpad gesture" },
            { L"ms-settings:typing", L"Yazma", L"Typing",
              L"yazma klavye yazim denetimi otomatik duzeltme keyboard spell autocorrect" },
            { L"ms-settings:network-wifi", L"Wi-Fi", L"Wi-Fi",
              L"wifi wi-fi kablosuz ag internet wireless network" },
            { L"ms-settings:network-status", L"Ağ durumu", L"Network status",
              L"ag internet ethernet baglanti network connection status" },
            { L"ms-settings:network-vpn", L"VPN", L"VPN",
              L"vpn sanal ozel ag virtual private network" },
            { L"ms-settings:network-airplanemode", L"Uçak modu", L"Airplane mode",
              L"ucak modu kablosuz kapat airplane flight mode" },
            { L"ms-settings:personalization-background", L"Arka plan", L"Background",
              L"arka plan duvar kagidi kisisellestirme wallpaper desktop background personalization" },
            { L"ms-settings:colors", L"Renkler", L"Colors",
              L"renkler koyu mod acik mod tema vurgu dark mode light mode accent transparency" },
            { L"ms-settings:lockscreen", L"Kilit ekranı", L"Lock screen",
              L"kilit ekrani ekran koruyucu lock screen screensaver" },
            { L"ms-settings:themes", L"Temalar", L"Themes",
              L"temalar kisisellestirme gorunum themes personalization" },
            { L"ms-settings:fonts", L"Yazı tipleri", L"Fonts",
              L"yazi tipi fontlar tipografi fonts typeface" },
            { L"ms-settings:personalization-start", L"Başlat", L"Start",
              L"baslat menusu start menu personalization" },
            { L"ms-settings:taskbar", L"Görev çubuğu", L"Taskbar",
              L"gorev cubugu taskbar tray notification area" },
            { L"ms-settings:appsfeatures", L"Uygulamalar ve özellikler", L"Apps & features",
              L"uygulamalar program kaldir yukle apps programs uninstall features" },
            { L"ms-settings:defaultapps", L"Varsayılan uygulamalar", L"Default apps",
              L"varsayilan uygulamalar tarayici dosya iliskilendirme default browser file association" },
            { L"ms-settings:startupapps", L"Başlangıç uygulamaları", L"Startup apps",
              L"baslangic uygulamalari acilis startup boot autostart" },
            { L"ms-settings:yourinfo", L"Hesabınız", L"Your info",
              L"hesap kullanici profil microsoft hesabi account user profile" },
            { L"ms-settings:signinoptions", L"Oturum açma seçenekleri", L"Sign-in options",
              L"oturum acma parola sifre pin parmak izi windows hello password pin login" },
            { L"ms-settings:dateandtime", L"Tarih ve saat", L"Date & time",
              L"tarih saat saat dilimi takvim date time clock timezone" },
            { L"ms-settings:regionformatting", L"Bölge", L"Region",
              L"bolge ulke bicim para birimi region country format locale" },
            { L"ms-settings:regionlanguage", L"Dil", L"Language",
              L"dil klavye duzeni turkce ingilizce language keyboard layout" },
            { L"ms-settings:gaming-gamebar", L"Oyun", L"Gaming",
              L"oyun game bar xbox oyun modu gaming game mode" },
            { L"ms-settings:privacy", L"Gizlilik", L"Privacy",
              L"gizlilik izinler kamera mikrofon konum privacy permissions camera microphone location" },
            { L"ms-settings:windowsupdate", L"Windows Update", L"Windows Update",
              L"guncellestirme guncelleme windows update patch security" },
            { L"ms-settings:recovery", L"Kurtarma", L"Recovery",
              L"kurtarma sifirla geri yukle gelismis baslangic recovery reset restore" },
            { L"ms-settings:activation", L"Etkinleştirme", L"Activation",
              L"etkinlestirme lisans urun anahtari activation license product key" },
            { L"ms-settings:troubleshoot", L"Sorun giderme", L"Troubleshoot",
              L"sorun giderme onar tanilama troubleshoot fix diagnose" },
            { L"ms-settings:developers", L"Geliştiriciler için", L"For developers",
              L"gelistirici modu gelistiriciler developer mode sideload" },
        };

        std::vector<IndexedSetting> table;
        table.reserve(std::size(kSpecs));
        for (const auto& s : kSpecs) {
            IndexedSetting row;
            row.uri = s.uri;
            row.trTitle = s.trTitle;
            row.enTitle = s.enTitle;
            row.trIdx = build_indexed_text(s.trTitle);
            row.enIdx = build_indexed_text(s.enTitle);
            row.kwIdx = build_indexed_text(s.keywords);
            table.push_back(std::move(row));
        }
        return table;
    }();
    return kTable;
}

// -----------------------------------------------------------------------------
// Usage scoring & command detection
// -----------------------------------------------------------------------------

double frequent_score(unsigned launches, long long lastLaunch, long long nowUnix) {
    if (launches == 0) return 0.0;
    double daysSinceLast = 0.0;
    if (lastLaunch > 0 && nowUnix > lastLaunch) {
        daysSinceLast = static_cast<double>(nowUnix - lastLaunch) / 86400.0;
    }
    return static_cast<double>(launches) * std::pow(0.5, daysSinceLast / 14.0);
}

bool is_known_command_token(std::wstring_view tokenLower) {
    static constexpr std::wstring_view kKnown[] = {
        L"cmd", L"powershell", L"regedit", L"msconfig", L"control",
        L"taskmgr", L"notepad", L"calc", L"mspaint", L"services.msc",
        L"devmgmt.msc", L"diskmgmt.msc", L"appwiz.cpl", L"ncpa.cpl",
        L"explorer", L"winver", L"dxdiag",
    };
    for (const auto cmd : kKnown) {
        if (tokenLower == cmd) return true;
    }
    return false;
}

float command_query_score(std::wstring_view trimmed) {
    if (trimmed.empty()) return 0.f;

    // Drive path: C:\...
    if (trimmed.size() >= 3 &&
        ((trimmed[0] >= L'A' && trimmed[0] <= L'Z') || (trimmed[0] >= L'a' && trimmed[0] <= L'z')) &&
        trimmed[1] == L':' && trimmed[2] == L'\\') {
        return 60.f;
    }
    // UNC path: \\...
    if (trimmed.size() >= 2 && trimmed[0] == L'\\' && trimmed[1] == L'\\') {
        return 60.f;
    }
    // Environment variable path: %...
    if (trimmed.size() >= 2 && trimmed[0] == L'%') {
        return 60.f;
    }

    size_t sp = 0;
    while (sp < trimmed.size() && trimmed[sp] != L' ' && trimmed[sp] != L'\t') {
        ++sp;
    }
    const std::wstring firstLower = to_lower_invariant(trimmed.substr(0, sp));
    if (is_known_command_token(firstLower)) {
        return (sp == trimmed.size()) ? 95.f : 60.f;
    }
    return 0.f;
}

// -----------------------------------------------------------------------------
// Persistence: %APPDATA%\Ada\launcher.json
// -----------------------------------------------------------------------------

struct UsageRecord {
    unsigned launches = 0;
    long long lastLaunch = 0;
};

struct LauncherData {
    std::vector<std::wstring> pins;
    std::unordered_map<std::wstring, UsageRecord> usage;
};

std::wstring launcher_json_path() {
    std::wstring dir = ada::app_data_dir();
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    dir += L"launcher.json";
    return dir;
}

void append_json_string(std::wstring& out, std::wstring_view s) {
    out.push_back(L'"');
    for (wchar_t ch : s) {
        switch (ch) {
        case L'"':  out += L"\\\""; break;
        case L'\\': out += L"\\\\"; break;
        case L'\b': out += L"\\b";  break;
        case L'\f': out += L"\\f";  break;
        case L'\n': out += L"\\n";  break;
        case L'\r': out += L"\\r";  break;
        case L'\t': out += L"\\t";  break;
        default:
            if (static_cast<unsigned>(ch) < 0x20u) {
                wchar_t esc[8] = {};
                swprintf_s(esc, L"\\u%04x", static_cast<unsigned>(ch));
                out += esc;
            } else {
                out.push_back(ch);
            }
            break;
        }
    }
    out.push_back(L'"');
}

std::string serialize_launcher_json(const LauncherData& data) {
    std::wstring out;
    out.reserve(data.pins.size() * 64 + data.usage.size() * 96 + 64);
    out += L"{\n  \"pins\": [";
    if (!data.pins.empty()) {
        out += L"\n";
        for (size_t i = 0; i < data.pins.size(); ++i) {
            out += L"    ";
            append_json_string(out, data.pins[i]);
            out += (i + 1 < data.pins.size()) ? L",\n" : L"\n";
        }
        out += L"  ";
    }
    out += L"],\n  \"usage\": {";
    if (!data.usage.empty()) {
        // Stable deterministic key order.
        std::vector<std::wstring> keys;
        keys.reserve(data.usage.size());
        for (const auto& kv : data.usage) {
            if (kv.second.launches > 0) {
                keys.push_back(kv.first);
            }
        }
        std::sort(keys.begin(), keys.end());
        if (!keys.empty()) {
            out += L"\n";
            for (size_t i = 0; i < keys.size(); ++i) {
                const auto& rec = data.usage.at(keys[i]);
                wchar_t nums[64] = {};
                swprintf_s(nums, L"[%u, %lld]", rec.launches, rec.lastLaunch);
                out += L"    ";
                append_json_string(out, keys[i]);
                out += L": ";
                out += nums;
                out += (i + 1 < keys.size()) ? L",\n" : L"\n";
            }
            out += L"  ";
        }
    }
    out += L"}\n}\n";
    return wide_to_utf8(out);
}

class LauncherJsonReader {
public:
    explicit LauncherJsonReader(std::wstring_view src) : s_(src) {
        if (!s_.empty() && s_[0] == L'\xFEFF') {
            pos_ = 1;
        }
    }

    bool parse(LauncherData& out) {
        skip_ws();
        if (!consume(L'{')) return false;
        skip_ws();
        if (consume(L'}')) return true;

        for (;;) {
            std::wstring key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (!consume(L':')) return false;
            skip_ws();

            if (key == L"pins" && pos_ < s_.size() && s_[pos_] == L'[') {
                if (!parse_pins_array(out.pins)) return false;
            } else if (key == L"usage" && pos_ < s_.size() && s_[pos_] == L'{') {
                if (!parse_usage_object(out.usage)) return false;
            } else {
                if (!skip_value(0)) return false;
            }

            skip_ws();
            if (consume(L',')) {
                skip_ws();
                continue;
            }
            return consume(L'}');
        }
    }

private:
    std::wstring_view s_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < s_.size()) {
            const wchar_t c = s_[pos_];
            if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(wchar_t ch) {
        if (pos_ < s_.size() && s_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    static int hex_val(wchar_t ch) {
        if (ch >= L'0' && ch <= L'9') return ch - L'0';
        if (ch >= L'a' && ch <= L'f') return 10 + (ch - L'a');
        if (ch >= L'A' && ch <= L'F') return 10 + (ch - L'A');
        return -1;
    }

    bool parse_string(std::wstring& out) {
        out.clear();
        if (!consume(L'"')) return false;
        while (pos_ < s_.size()) {
            const wchar_t ch = s_[pos_++];
            if (ch == L'"') return true;
            if (ch == L'\\') {
                if (pos_ >= s_.size()) return false;
                const wchar_t esc = s_[pos_++];
                switch (esc) {
                case L'"':  out.push_back(L'"');  break;
                case L'\\': out.push_back(L'\\'); break;
                case L'/':  out.push_back(L'/');  break;
                case L'b':  out.push_back(L'\b'); break;
                case L'f':  out.push_back(L'\f'); break;
                case L'n':  out.push_back(L'\n'); break;
                case L'r':  out.push_back(L'\r'); break;
                case L't':  out.push_back(L'\t'); break;
                case L'u': {
                    if (pos_ + 4 > s_.size()) return false;
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const int v = hex_val(s_[pos_++]);
                        if (v < 0) return false;
                        code = (code << 4) | static_cast<unsigned>(v);
                    }
                    out.push_back(static_cast<wchar_t>(code));
                    break;
                }
                default:
                    return false;
                }
            } else {
                out.push_back(ch);
            }
        }
        return false;
    }

    bool parse_int64(long long& out) {
        skip_ws();
        if (pos_ >= s_.size()) return false;
        bool neg = false;
        if (s_[pos_] == L'-') {
            neg = true;
            ++pos_;
        }
        if (pos_ >= s_.size() || s_[pos_] < L'0' || s_[pos_] > L'9') return false;
        uint64_t val = 0;
        while (pos_ < s_.size() && s_[pos_] >= L'0' && s_[pos_] <= L'9') {
            const uint64_t digit = static_cast<uint64_t>(s_[pos_++] - L'0');
            if (val <= (UINT64_MAX - digit) / 10ULL) {
                val = val * 10ULL + digit;
            }
        }
        // Ignore optional fractional / exponent part if present.
        if (pos_ < s_.size() && s_[pos_] == L'.') {
            ++pos_;
            while (pos_ < s_.size() && s_[pos_] >= L'0' && s_[pos_] <= L'9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == L'e' || s_[pos_] == L'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == L'+' || s_[pos_] == L'-')) ++pos_;
            while (pos_ < s_.size() && s_[pos_] >= L'0' && s_[pos_] <= L'9') ++pos_;
        }
        if (neg) {
            out = (val > static_cast<uint64_t>(INT64_MAX)) ? INT64_MIN : -static_cast<long long>(val);
        } else {
            out = (val > static_cast<uint64_t>(INT64_MAX)) ? INT64_MAX : static_cast<long long>(val);
        }
        return true;
    }

    bool skip_value(int depth) {
        if (depth > 32) return false;
        skip_ws();
        if (pos_ >= s_.size()) return false;
        const wchar_t ch = s_[pos_];
        if (ch == L'"') {
            std::wstring ignored;
            return parse_string(ignored);
        }
        if (ch == L'{') {
            ++pos_;
            skip_ws();
            if (consume(L'}')) return true;
            for (;;) {
                std::wstring key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (!consume(L':')) return false;
                if (!skip_value(depth + 1)) return false;
                skip_ws();
                if (consume(L',')) {
                    skip_ws();
                    continue;
                }
                return consume(L'}');
            }
        }
        if (ch == L'[') {
            ++pos_;
            skip_ws();
            if (consume(L']')) return true;
            for (;;) {
                if (!skip_value(depth + 1)) return false;
                skip_ws();
                if (consume(L',')) {
                    skip_ws();
                    continue;
                }
                return consume(L']');
            }
        }
        if (s_.substr(pos_).starts_with(L"true"))  { pos_ += 4; return true; }
        if (s_.substr(pos_).starts_with(L"false")) { pos_ += 5; return true; }
        if (s_.substr(pos_).starts_with(L"null"))  { pos_ += 4; return true; }
        if (ch == L'-' || (ch >= L'0' && ch <= L'9')) {
            long long ignored = 0;
            return parse_int64(ignored);
        }
        return false;
    }

    bool parse_pins_array(std::vector<std::wstring>& pins) {
        if (!consume(L'[')) return false;
        skip_ws();
        if (consume(L']')) return true;
        std::unordered_set<std::wstring> seen;
        for (;;) {
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == L'"') {
                std::wstring id;
                if (!parse_string(id)) return false;
                id = to_lower_invariant(id);
                if (!id.empty() && seen.insert(id).second) {
                    pins.push_back(std::move(id));
                }
            } else {
                if (!skip_value(0)) return false;
            }
            skip_ws();
            if (consume(L',')) {
                continue;
            }
            return consume(L']');
        }
    }

    bool parse_usage_object(std::unordered_map<std::wstring, UsageRecord>& usage) {
        if (!consume(L'{')) return false;
        skip_ws();
        if (consume(L'}')) return true;
        for (;;) {
            std::wstring key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (!consume(L':')) return false;
            skip_ws();

            if (pos_ < s_.size() && s_[pos_] == L'[') {
                ++pos_;
                skip_ws();
                long long launchesVal = 0;
                long long lastLaunchVal = 0;
                if (!consume(L']')) {
                    if (!parse_int64(launchesVal)) return false;
                    skip_ws();
                    if (consume(L',')) {
                        skip_ws();
                        if (!parse_int64(lastLaunchVal)) return false;
                        skip_ws();
                        while (consume(L',')) {
                            if (!skip_value(0)) return false;
                            skip_ws();
                        }
                    }
                    if (!consume(L']')) return false;
                }
                const std::wstring lowerKey = to_lower_invariant(key);
                if (!lowerKey.empty() && launchesVal > 0) {
                    UsageRecord rec;
                    rec.launches = (launchesVal > static_cast<long long>(UINT_MAX))
                                       ? UINT_MAX
                                       : static_cast<unsigned>(launchesVal);
                    rec.lastLaunch = (lastLaunchVal > 0) ? lastLaunchVal : 0;
                    usage[lowerKey] = rec;
                }
            } else {
                if (!skip_value(0)) return false;
            }

            skip_ws();
            if (consume(L',')) {
                skip_ws();
                continue;
            }
            return consume(L'}');
        }
    }
};

enum class ReadFileResult {
    Ok,
    NotFound,
    Error,
};

ReadFileResult read_file_bytes(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return ReadFileResult::NotFound;
        }
        ADA_LOG(L"Catalog: CreateFileW(read) failed for '%s' (err=%lu)", path.c_str(), err);
        return ReadFileResult::Error;
    }
    UniqueHandle file(h);

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(file.get(), &fileSize) || fileSize.QuadPart < 0 ||
        fileSize.QuadPart > (16LL * 1024 * 1024)) {
        return ReadFileResult::Error;
    }

    const size_t total = static_cast<size_t>(fileSize.QuadPart);
    out.resize(total);
    size_t offset = 0;
    while (offset < total) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(total - offset, 1u << 20));
        DWORD bytesRead = 0;
        if (!ReadFile(file.get(), out.data() + offset, chunk, &bytesRead, nullptr)) {
            ADA_LOG(L"Catalog: ReadFile failed for '%s' (err=%lu)", path.c_str(), GetLastError());
            out.clear();
            return ReadFileResult::Error;
        }
        if (bytesRead == 0) break;
        offset += bytesRead;
    }
    out.resize(offset);
    return ReadFileResult::Ok;
}

bool write_utf8_file_atomic(const std::wstring& path, const std::string& utf8) {
    const std::wstring tmpPath = path + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        ADA_LOG(L"Catalog: CreateFileW(write) failed for '%s' (err=%lu)", tmpPath.c_str(), GetLastError());
        return false;
    }
    UniqueHandle file(h);

    size_t offset = 0;
    while (offset < utf8.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(utf8.size() - offset, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(file.get(), utf8.data() + offset, chunk, &written, nullptr) || written == 0) {
            ADA_LOG(L"Catalog: WriteFile failed for '%s' (err=%lu)", tmpPath.c_str(), GetLastError());
            file.reset();
            DeleteFileW(tmpPath.c_str());
            return false;
        }
        offset += written;
    }
    file.reset();

    if (!MoveFileExW(tmpPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ADA_LOG(L"Catalog: MoveFileExW failed '%s' -> '%s' (err=%lu)",
                tmpPath.c_str(), path.c_str(), GetLastError());
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

// -----------------------------------------------------------------------------
// Property keys & shell:AppsFolder enumeration (background MTA thread)
// -----------------------------------------------------------------------------

struct AppPropKeys {
    PROPERTYKEY aumid{};
    PROPERTYKEY target{};
    PROPERTYKEY hostEnv{};
    PROPERTYKEY pkgFullName{};
    PROPERTYKEY pkgInstallPath{};
    PROPERTYKEY installDate{};
    PROPERTYKEY dateCreated{};
    PROPERTYKEY dateModified{};
    bool hasAumid = false;
    bool hasTarget = false;
    bool hasHostEnv = false;
    bool hasPkgFullName = false;
    bool hasPkgInstallPath = false;
    bool hasInstallDate = false;
    bool hasDateCreated = false;
    bool hasDateModified = false;
};

AppPropKeys resolve_app_prop_keys() {
    static constexpr PROPERTYKEY kFallbackAumid = {
        { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5
    };
    static constexpr PROPERTYKEY kFallbackTarget = {
        { 0xB9B4B3FC, 0x2B51, 0x4A42, { 0xB5, 0xD8, 0x32, 0x41, 0x46, 0xAF, 0xCF, 0x25 } }, 2
    };
    static constexpr PROPERTYKEY kFallbackHostEnv = {
        { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 14
    };
    static constexpr PROPERTYKEY kFallbackPkgInstallPath = {
        { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 15
    };
    static constexpr PROPERTYKEY kFallbackPkgFullName = {
        { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 21
    };
    static constexpr PROPERTYKEY kFallbackDateCreated = {
        { 0xB725F130, 0x47EF, 0x101A, { 0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC } }, 15
    };
    static constexpr PROPERTYKEY kFallbackDateModified = {
        { 0xB725F130, 0x47EF, 0x101A, { 0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC } }, 14
    };

    AppPropKeys keys;
    auto load_with_fallback = [](const wchar_t* name, const PROPERTYKEY& fb, PROPERTYKEY& dst, bool& ok) {
        if (SUCCEEDED(PSGetPropertyKeyFromName(name, &dst))) {
            ok = true;
        } else {
            dst = fb;
            ok = true;
        }
    };

    load_with_fallback(L"System.AppUserModel.ID", kFallbackAumid, keys.aumid, keys.hasAumid);
    load_with_fallback(L"System.Link.TargetParsingPath", kFallbackTarget, keys.target, keys.hasTarget);
    load_with_fallback(L"System.AppUserModel.HostEnvironment", kFallbackHostEnv, keys.hostEnv, keys.hasHostEnv);
    load_with_fallback(L"System.AppUserModel.PackageFullName", kFallbackPkgFullName, keys.pkgFullName, keys.hasPkgFullName);
    load_with_fallback(L"System.AppUserModel.PackageInstallPath", kFallbackPkgInstallPath, keys.pkgInstallPath, keys.hasPkgInstallPath);
    load_with_fallback(L"System.DateCreated", kFallbackDateCreated, keys.dateCreated, keys.hasDateCreated);
    load_with_fallback(L"System.DateModified", kFallbackDateModified, keys.dateModified, keys.hasDateModified);
    keys.hasInstallDate = SUCCEEDED(PSGetPropertyKeyFromName(L"System.AppUserModel.InstallDate", &keys.installDate));
    return keys;
}

std::wstring get_shell_string(IShellItem2* item, const PROPERTYKEY& key) {
    if (!item) return {};
    LPWSTR raw = nullptr;
    if (SUCCEEDED(item->GetString(key, &raw)) && raw != nullptr) {
        std::wstring val(raw);
        CoTaskMemFree(raw);
        return val;
    }
    return {};
}

long long get_shell_time_unix(IShellItem2* item, const PROPERTYKEY& key) {
    if (!item) return 0;
    FILETIME ft{};
    if (SUCCEEDED(item->GetFileTime(key, &ft))) {
        return filetime_to_unix(ft);
    }
    return 0;
}

bool should_skip_app_entry(std::wstring_view name, std::wstring_view target, std::wstring_view parsingName) {
    const std::wstring nameNorm = normalize_search_text(name);
    if (nameNorm.empty()) return true;

    static constexpr std::wstring_view kBadNameSubstrings[] = {
        L"uninstall",
        L"kaldir",
        L"readme",
        L"read me",
        L"beni oku",
        L"documentation",
        L"belgelendirme",
        L"dokumantasyon",
        L"release notes",
        L"surum notlari",
        L"website",
        L"web site",
        L"web sitesi",
        L"http://",
        L"https://",
        L".url",
    };
    for (const auto bad : kBadNameSubstrings) {
        if (nameNorm.find(bad) != std::wstring::npos) {
            return true;
        }
    }
    if (contains_whole_word(nameNorm, L"help") || contains_whole_word(nameNorm, L"yardim")) {
        return true;
    }

    if (!target.empty()) {
        const std::wstring targetLower = to_lower_invariant(target);
        if (ends_with_ci(targetLower, L".url") ||
            ends_with_ci(targetLower, L".chm") ||
            ends_with_ci(targetLower, L".hlp") ||
            ends_with_ci(targetLower, L".txt") ||
            ends_with_ci(targetLower, L".pdf") ||
            ends_with_ci(targetLower, L".htm") ||
            ends_with_ci(targetLower, L".html")) {
            return true;
        }
        if (targetLower.find(L"http://") != std::wstring::npos ||
            targetLower.find(L"https://") != std::wstring::npos) {
            return true;
        }
        const std::wstring_view targetFile = file_name_of(targetLower);
        if (targetFile.find(L"unins") != std::wstring_view::npos ||
            targetFile.find(L"readme") != std::wstring_view::npos) {
            return true;
        }
    }

    if (!parsingName.empty()) {
        const std::wstring parseLower = to_lower_invariant(parsingName);
        if (ends_with_ci(parseLower, L".url") ||
            parseLower.find(L"http://") != std::wstring::npos ||
            parseLower.find(L"https://") != std::wstring::npos) {
            return true;
        }
    }

    return false;
}

struct EnumeratedApp {
    CatalogApp app;
    long long installTs = 0;
};

std::vector<EnumeratedApp> enumerate_apps_bg() {
    std::vector<EnumeratedApp> result;

    ComPtr<IShellItem> folder;
    HRESULT hr = SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder));
    if (FAILED(hr) || !folder) {
        ADA_LOG(L"Catalog: SHGetKnownFolderItem(AppsFolder) failed: 0x%08X", static_cast<unsigned>(hr));
        return result;
    }

    ComPtr<IEnumShellItems> enumItems;
    hr = folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&enumItems));
    if (FAILED(hr) || !enumItems) {
        ADA_LOG(L"Catalog: BindToHandler(BHID_EnumItems) failed: 0x%08X", static_cast<unsigned>(hr));
        return result;
    }

    const AppPropKeys keys = resolve_app_prop_keys();
    const long long nowUnix = now_unix_seconds();
    constexpr long long kRecentWindowSec = 7LL * 86400LL;

    std::unordered_set<std::wstring> seenIds;
    std::unordered_set<std::wstring> seenNameTarget;

    ComPtr<IShellItem> item;
    ULONG fetched = 0;
    while (enumItems->Next(1, &item, &fetched) == S_OK && fetched == 1) {
        ComPtr<IShellItem> cur = std::move(item);
        item.Reset();

        std::wstring name;
        PWSTR rawName = nullptr;
        if (SUCCEEDED(cur->GetDisplayName(SIGDN_NORMALDISPLAY, &rawName)) && rawName != nullptr) {
            name = rawName;
            CoTaskMemFree(rawName);
        }
        trim_inplace(name);

        std::wstring parsingName;
        PWSTR rawParse = nullptr;
        if (SUCCEEDED(cur->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &rawParse)) && rawParse != nullptr) {
            parsingName = rawParse;
            CoTaskMemFree(rawParse);
        }
        trim_inplace(parsingName);

        if (name.empty() || parsingName.empty()) continue;

        std::wstring aumid;
        std::wstring target;
        bool packaged = false;
        long long installTs = 0;

        ComPtr<IShellItem2> item2;
        if (SUCCEEDED(cur.As(&item2)) && item2) {
            if (keys.hasAumid) {
                aumid = get_shell_string(item2.Get(), keys.aumid);
                trim_inplace(aumid);
            }
            if (keys.hasTarget) {
                target = get_shell_string(item2.Get(), keys.target);
                trim_inplace(target);
            }
            if (keys.hasHostEnv) {
                ULONG hostEnv = 0;
                if (SUCCEEDED(item2->GetUInt32(keys.hostEnv, &hostEnv)) && hostEnv != 0) {
                    packaged = true;
                }
            }
            if (!packaged && keys.hasPkgFullName) {
                if (!get_shell_string(item2.Get(), keys.pkgFullName).empty()) {
                    packaged = true;
                }
            }
            if (!packaged && keys.hasPkgInstallPath) {
                if (!get_shell_string(item2.Get(), keys.pkgInstallPath).empty()) {
                    packaged = true;
                }
            }
            if (keys.hasInstallDate) {
                installTs = get_shell_time_unix(item2.Get(), keys.installDate);
            }
            if (installTs <= 0 && keys.hasDateCreated) {
                installTs = get_shell_time_unix(item2.Get(), keys.dateCreated);
            }
            if (installTs <= 0 && keys.hasDateModified) {
                installTs = get_shell_time_unix(item2.Get(), keys.dateModified);
            }
        }

        if (should_skip_app_entry(name, target, parsingName)) {
            continue;
        }

        std::wstring id = to_lower_invariant(parsingName);
        if (id.empty() || !seenIds.insert(id).second) {
            continue;
        }

        std::wstring dedupKey = to_lower_invariant(name);
        dedupKey.push_back(L'\x1F');
        dedupKey += to_lower_invariant(target);
        if (!seenNameTarget.insert(dedupKey).second) {
            continue;
        }

        EnumeratedApp entry;
        entry.app.id = std::move(id);
        entry.app.name = std::move(name);
        entry.app.parsingName = std::move(parsingName);
        entry.app.aumid = std::move(aumid);
        entry.app.target = std::move(target);
        entry.app.packaged = packaged;
        entry.app.recentlyInstalled =
            (installTs > 0 && installTs <= nowUnix + 86400LL && (nowUnix - installTs) <= kRecentWindowSec);
        entry.installTs = installTs;
        result.push_back(std::move(entry));
    }

    std::sort(result.begin(), result.end(), [](const EnumeratedApp& a, const EnumeratedApp& b) {
        const int cmp = CompareStringEx(LOCALE_NAME_USER_DEFAULT,
                                        NORM_IGNORECASE | SORT_DIGITSASNUMBERS,
                                        a.app.name.c_str(), static_cast<int>(a.app.name.size()),
                                        b.app.name.c_str(), static_cast<int>(b.app.name.size()),
                                        nullptr, nullptr, 0);
        if (cmp == CSTR_LESS_THAN) return true;
        if (cmp == CSTR_GREATER_THAN) return false;
        return a.app.id < b.app.id;
    });

    return result;
}

// -----------------------------------------------------------------------------
// Recent files enumeration (background MTA thread)
// -----------------------------------------------------------------------------

std::vector<CatalogFile> enumerate_recent_files_bg() {
    std::vector<CatalogFile> files;

    PWSTR roamingRaw = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roamingRaw)) ||
        roamingRaw == nullptr) {
        return files;
    }
    std::wstring recentDir(roamingRaw);
    CoTaskMemFree(roamingRaw);
    recentDir += L"\\Microsoft\\Windows\\Recent";

    struct LnkCandidate {
        std::wstring lnkPath;
        FILETIME writeTime{};
        uint64_t writeKey = 0;
    };

    std::vector<LnkCandidate> candidates;
    const std::wstring pattern = recentDir + L"\\*.lnk";
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        return files;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        LnkCandidate cand;
        cand.lnkPath = recentDir + L"\\" + fd.cFileName;
        cand.writeTime = fd.ftLastWriteTime;
        cand.writeKey = filetime_to_u64(fd.ftLastWriteTime);
        candidates.push_back(std::move(cand));
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    std::sort(candidates.begin(), candidates.end(), [](const LnkCandidate& a, const LnkCandidate& b) {
        return a.writeKey > b.writeKey;
    });

    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link))) || !link) {
        return files;
    }
    ComPtr<IPersistFile> persist;
    if (FAILED(link.As(&persist)) || !persist) {
        return files;
    }

    constexpr size_t kMaxRecentFiles = 12;
    constexpr size_t kMaxInspect = 200;
    std::unordered_set<std::wstring> seenPaths;
    const size_t inspectLimit = std::min(candidates.size(), kMaxInspect);

    for (size_t i = 0; i < inspectLimit && files.size() < kMaxRecentFiles; ++i) {
        const auto& cand = candidates[i];
        if (FAILED(persist->Load(cand.lnkPath.c_str(), STGM_READ))) {
            continue;
        }

        wchar_t targetBuf[MAX_PATH * 4] = {};
        const HRESULT hr = link->GetPath(targetBuf, static_cast<int>(std::size(targetBuf)),
                                         nullptr, SLGP_UNCPRIORITY);
        if (hr != S_OK || targetBuf[0] == L'\0') {
            continue;
        }

        std::wstring targetPath = expand_env_strings(targetBuf);
        trim_inplace(targetPath);
        if (targetPath.empty()) continue;

        while (targetPath.size() > 3 && (targetPath.back() == L'\\' || targetPath.back() == L'/')) {
            targetPath.pop_back();
        }

        const DWORD attrs = GetFileAttributesW(targetPath.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            continue;
        }

        const std::wstring lowerPath = to_lower_invariant(targetPath);
        if (!seenPaths.insert(lowerPath).second) {
            continue;
        }

        CatalogFile cf;
        cf.name = std::wstring(file_name_of(targetPath));
        if (cf.name.empty()) {
            cf.name = targetPath;
        }
        cf.folder = folder_of(targetPath);
        cf.path = std::move(targetPath);
        cf.modified = filetime_to_unix(cand.writeTime);
        cf.isFolder = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
        files.push_back(std::move(cf));
    }

    return files;
}

// -----------------------------------------------------------------------------
// WIC icon loading (background MTA thread)
// -----------------------------------------------------------------------------

ComPtr<IWICBitmapSource> materialise_pbgra(IWICImagingFactory* wic, IWICBitmapSource* src) {
    if (!wic || !src) return nullptr;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(&converter)) || !converter) {
        return nullptr;
    }
    if (FAILED(converter->Initialize(src, GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeMedianCut))) {
        return nullptr;
    }

    ComPtr<IWICBitmap> cached;
    if (FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &cached)) || !cached) {
        return nullptr;
    }

    ComPtr<IWICBitmapSource> out;
    if (FAILED(cached.As(&out))) return nullptr;
    return out;
}

// Packaged (Store) apps: use the "altform-unplated" asset from the package when available.
ComPtr<IWICBitmapSource> load_packaged_logo(IWICImagingFactory* wic, const std::wstring& aumid) {
    if (!wic || aumid.find(L'!') == std::wstring::npos) return nullptr;
    ComPtr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + aumid).c_str(), nullptr,
                                           IID_PPV_ARGS(&item))) || !item) {
        return nullptr;
    }
    auto get = [&](const wchar_t* canonical) -> std::wstring {
        PROPERTYKEY key{};
        if (FAILED(PSGetPropertyKeyFromName(canonical, &key))) return {};
        LPWSTR v = nullptr;
        std::wstring out;
        if (SUCCEEDED(item->GetString(key, &v)) && v) {
            out = v;
            CoTaskMemFree(v);
        }
        return out;
    };
    const std::wstring install = get(L"System.AppUserModel.PackageInstallPath");
    const std::wstring logo = get(L"System.Tile.SmallLogoPath");
    if (install.empty() || logo.empty()) return nullptr;
    const std::wstring full = logo.find(L':') != std::wstring::npos ? logo : install + L"\\" + logo;
    const size_t slash = full.find_last_of(L"\\/");
    const size_t dot = full.find_last_of(L'.');
    if (slash == std::wstring::npos || dot == std::wstring::npos || dot < slash) return nullptr;
    const std::wstring dir = full.substr(0, slash);
    const std::wstring stem = full.substr(slash + 1, dot - slash - 1);

    std::wstring best;
    int bestScore = -1;
    WIN32_FIND_DATAW fd{};
    HANDLE fh = FindFirstFileW((dir + L"\\" + stem + L"*.png").c_str(), &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName;
            const std::wstring lower = to_lower_invariant(n);
            if (lower.find(L"altform-unplated") == std::wstring::npos) continue;
            if (lower.find(L"contrast-") != std::wstring::npos) continue;
            int size = 44;
            const size_t t = lower.find(L"targetsize-");
            if (t != std::wstring::npos) size = _wtoi(lower.c_str() + t + 11);
            const int score = size <= 256 ? size : 256 - (size - 256) / 4;
            if (score > bestScore) {
                bestScore = score;
                best = dir + L"\\" + n;
            }
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    if (best.empty()) return nullptr;

    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(best.c_str(), nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnDemand, &dec)) || !dec) {
        return nullptr;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame)) || !frame) return nullptr;
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (w > 128 || h > 128) {
        ComPtr<IWICBitmapScaler> sc;
        if (SUCCEEDED(wic->CreateBitmapScaler(&sc)) && sc &&
            SUCCEEDED(sc->Initialize(frame.Get(), 128, 128, WICBitmapInterpolationModeHighQualityCubic))) {
            return materialise_pbgra(wic, sc.Get());
        }
    }
    return materialise_pbgra(wic, frame.Get());
}

ComPtr<IWICBitmapSource> load_icon_from_parsing_name(IWICImagingFactory* wic,
                                                     const std::wstring& parsingName,
                                                     int sizePx,
                                                     SIIGBF flags) {
    if (!wic || parsingName.empty()) return nullptr;

    ComPtr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(parsingName.c_str(), nullptr, IID_PPV_ARGS(&factory))) || !factory) {
        return nullptr;
    }

    HBITMAP rawBm = nullptr;
    const SIZE sz{ sizePx, sizePx };
    if (FAILED(factory->GetImage(sz, flags, &rawBm)) || !rawBm) {
        return nullptr;
    }
    UniqueHBitmap hbm(rawBm);

    ComPtr<IWICBitmap> wicBm;
    if (FAILED(wic->CreateBitmapFromHBITMAP(hbm.get(), nullptr, WICBitmapUsePremultipliedAlpha, &wicBm)) || !wicBm) {
        return nullptr;
    }
    return materialise_pbgra(wic, wicBm.Get());
}

// -----------------------------------------------------------------------------
// Shell actions (run on background threads)
// -----------------------------------------------------------------------------

void shell_execute_bg(std::wstring file, std::wstring verb, std::wstring params, ULONG mask) {
    if (file.empty()) return;
    ada::bg_run([file = std::move(file), verb = std::move(verb), params = std::move(params), mask]() {
        try {
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.fMask = mask;
            sei.lpVerb = verb.empty() ? nullptr : verb.c_str();
            sei.lpFile = file.c_str();
            sei.lpParameters = params.empty() ? nullptr : params.c_str();
            sei.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&sei)) {
                ADA_LOG(L"Catalog: ShellExecuteExW('%s') failed (err=%lu)",
                        file.c_str(), GetLastError());
            }
        } catch (const std::exception& ex) {
            ADA_LOG(L"Catalog: shell_execute_bg exception: %hs", ex.what());
        } catch (...) {
            ADA_LOG(L"Catalog: shell_execute_bg unknown exception");
        }
    });
}

void run_command_bg(std::wstring rawCommand) {
    if (rawCommand.empty()) return;
    ada::bg_run([rawCommand = std::move(rawCommand)]() {
        try {
            std::wstring expanded = expand_env_strings(rawCommand);
            trim_inplace(expanded);
            if (expanded.empty()) return;

            std::wstring file;
            std::wstring params;

            if (GetFileAttributesW(expanded.c_str()) != INVALID_FILE_ATTRIBUTES) {
                file = expanded;
            } else if (expanded[0] == L'"') {
                const size_t closeQuote = expanded.find(L'"', 1);
                if (closeQuote != std::wstring::npos) {
                    file = expanded.substr(1, closeQuote - 1);
                    if (closeQuote + 1 < expanded.size()) {
                        params = expanded.substr(closeQuote + 1);
                        trim_inplace(params);
                    }
                } else {
                    file = expanded.substr(1);
                }
            } else {
                const size_t sp = expanded.find_first_of(L" \t");
                if (sp != std::wstring::npos) {
                    file = expanded.substr(0, sp);
                    params = expanded.substr(sp + 1);
                    trim_inplace(params);
                } else {
                    file = expanded;
                }
            }

            if (file.empty()) return;
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
            sei.lpVerb = L"open";
            sei.lpFile = file.c_str();
            sei.lpParameters = params.empty() ? nullptr : params.c_str();
            sei.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&sei)) {
                ADA_LOG(L"Catalog: ShellExecuteExW(command '%s') failed (err=%lu)",
                        file.c_str(), GetLastError());
            }
        } catch (const std::exception& ex) {
            ADA_LOG(L"Catalog: run_command_bg exception: %hs", ex.what());
        } catch (...) {
            ADA_LOG(L"Catalog: run_command_bg unknown exception");
        }
    });
}

// -----------------------------------------------------------------------------
// Default first-run pins
// -----------------------------------------------------------------------------

std::vector<std::wstring> compute_default_pins(const std::vector<CatalogApp>& apps) {
    struct DefaultRule {
        const wchar_t* idOrAumid;
        const wchar_t* name1;
        const wchar_t* name2;
    };
    static constexpr DefaultRule kDefaults[] = {
        { L"Microsoft.Windows.Explorer", L"File Explorer", L"Dosya Gezgini" },
        { L"MSEdge", L"Microsoft Edge", nullptr },
        { L"Chrome", L"Google Chrome", nullptr },
        { L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", L"Settings", L"Ayarlar" },
        { L"Microsoft.WindowsStore_8wekyb3d8bbwe!App", L"Microsoft Store", nullptr },
        { L"Microsoft.Windows.Photos_8wekyb3d8bbwe!App", L"Photos", L"Fotoğraflar" },
        { L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", L"Calculator", L"Hesap Makinesi" },
        { nullptr, L"Notepad", L"Not Defteri" },
        { nullptr, L"Spotify", nullptr },
        { nullptr, L"WhatsApp", nullptr },
        { nullptr, L"Discord", nullptr },
        { nullptr, L"Visual Studio Code", nullptr },
        { nullptr, L"Paint", nullptr },
    };

    std::vector<std::wstring> pins;
    std::unordered_set<std::wstring> added;
    constexpr size_t kMaxDefaultPins = 18;

    auto name_matches = [](const std::wstring& appName, const wchar_t* candidate) -> bool {
        if (!candidate || candidate[0] == L'\0') return false;
        const int candLen = static_cast<int>(wcslen(candidate));
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE,
                               appName.c_str(), static_cast<int>(appName.size()),
                               candidate, candLen,
                               nullptr, nullptr, 0) == CSTR_EQUAL;
    };

    for (const auto& rule : kDefaults) {
        if (pins.size() >= kMaxDefaultPins) break;

        int matched = -1;
        if (rule.idOrAumid != nullptr) {
            for (size_t i = 0; i < apps.size(); ++i) {
                if (iequals(apps[i].id, rule.idOrAumid) ||
                    (!apps[i].aumid.empty() && iequals(apps[i].aumid, rule.idOrAumid))) {
                    matched = static_cast<int>(i);
                    break;
                }
            }
        }
        if (matched < 0 && (rule.name1 != nullptr || rule.name2 != nullptr)) {
            for (size_t i = 0; i < apps.size(); ++i) {
                if (name_matches(apps[i].name, rule.name1) || name_matches(apps[i].name, rule.name2)) {
                    matched = static_cast<int>(i);
                    break;
                }
            }
        }

        if (matched >= 0) {
            const std::wstring& appId = apps[static_cast<size_t>(matched)].id;
            if (added.insert(appId).second) {
                pins.push_back(appId);
            }
        }
    }

    return pins;
}

// -----------------------------------------------------------------------------
// Shared state structs for lifetime & background saving
// -----------------------------------------------------------------------------

struct AliveToken {
    bool alive = true;
};

struct SaveState {
    std::mutex mtx;
    uint64_t lastWrittenSeq = 0;
};

struct AppIconSlot {
    bool requested = false;
    unsigned version = 0;
    ComPtr<IWICBitmapSource> bitmap;
};

struct FileIconSlot {
    bool requested = false;
    uint64_t lastUse = 0;
    ComPtr<IWICBitmapSource> bitmap;
};

struct IconJob {
    bool isFile = false;
    std::wstring key;
    std::wstring parsingName;
    std::wstring aumid;
    bool packaged = false;
};

} // namespace

// -----------------------------------------------------------------------------
// Catalog::Impl
// -----------------------------------------------------------------------------

struct Catalog::Impl {
    Catalog* owner = nullptr;
    bool initialized = false;
    bool ready = false;
    bool notifyPending = false;
    bool saveDirty = false;
    bool needsDefaultPins = false;
    ULONGLONG lastRefreshMs = 0;

    std::shared_ptr<AliveToken> life = std::make_shared<AliveToken>();
    std::shared_ptr<SaveState> saveState = std::make_shared<SaveState>();
    uint64_t saveSeq = 0;
    UINT_PTR saveTimerId = 0;

    std::vector<CatalogApp> apps;
    std::vector<IndexedText> appIndex;
    std::vector<long long> appInstallTs;
    std::unordered_map<std::wstring, int> idToIndex;

    std::vector<CatalogFile> recentFiles;
    std::vector<IndexedText> recentFileIndex;

    std::vector<std::wstring> pinIds;
    std::unordered_map<std::wstring, UsageRecord> usage;

    std::unordered_map<std::wstring, AppIconSlot> appIcons;
    std::unordered_map<std::wstring, FileIconSlot> fileIcons;
    uint64_t fileIconTick = 0;
    size_t iconsInFlight = 0;
    std::deque<IconJob> iconQueue;

    static constexpr size_t kMaxIconsInFlight = 4;
    static constexpr size_t kMaxFileIconCache = 64;
    static std::unordered_map<UINT_PTR, Impl*> s_saveTimers;

    static void CALLBACK save_timer_proc(HWND, UINT, UINT_PTR id, DWORD) {
        auto it = s_saveTimers.find(id);
        if (it == s_saveTimers.end()) {
            KillTimer(nullptr, id);
            return;
        }
        Impl* self = it->second;
        s_saveTimers.erase(it);
        KillTimer(nullptr, id);
        if (!self) return;
        self->saveTimerId = 0;
        if (self->saveDirty && self->initialized) {
            self->flush_save_async();
        }
    }

    void schedule_notify() {
        if (notifyPending || !initialized) return;
        notifyPending = true;
        std::weak_ptr<AliveToken> weak = life;
        Impl* self = this;
        ada::ui_post([weak, self]() {
            auto tok = weak.lock();
            if (!tok || !tok->alive) return;
            self->notifyPending = false;
            if (self->owner && self->owner->on_changed) {
                try {
                    self->owner->on_changed();
                } catch (const winrt::hresult_error& ex) {
                    ADA_LOG(L"Catalog: on_changed hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
                } catch (const std::exception& ex) {
                    ADA_LOG(L"Catalog: on_changed exception: %hs", ex.what());
                } catch (...) {
                    ADA_LOG(L"Catalog: on_changed unknown exception");
                }
            }
        });
    }

    void mark_dirty() {
        saveDirty = true;
        if (saveTimerId == 0 && initialized) {
            const UINT_PTR id = SetTimer(nullptr, 0, 2000, &Impl::save_timer_proc);
            if (id != 0) {
                saveTimerId = id;
                s_saveTimers[id] = this;
            }
        }
    }

    LauncherData make_save_snapshot() const {
        LauncherData snap;
        snap.pins = pinIds;
        snap.usage = usage;
        return snap;
    }

    void flush_save_async() {
        saveDirty = false;
        LauncherData snap = make_save_snapshot();
        const uint64_t seq = ++saveSeq;
        const std::wstring path = launcher_json_path();
        auto state = saveState;

        ada::bg_run([seq, path, state, snap = std::move(snap)]() {
            try {
                const std::string utf8 = serialize_launcher_json(snap);
                std::lock_guard<std::mutex> lock(state->mtx);
                if (seq < state->lastWrittenSeq) {
                    return;
                }
                if (write_utf8_file_atomic(path, utf8)) {
                    state->lastWrittenSeq = seq;
                }
            } catch (const std::exception& ex) {
                ADA_LOG(L"Catalog: flush_save_async exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Catalog: flush_save_async unknown exception");
            }
        });
    }

    void flush_save_sync() {
        saveDirty = false;
        try {
            const LauncherData snap = make_save_snapshot();
            const std::string utf8 = serialize_launcher_json(snap);
            const std::wstring path = launcher_json_path();
            const uint64_t seq = ++saveSeq;
            std::lock_guard<std::mutex> lock(saveState->mtx);
            if (write_utf8_file_atomic(path, utf8)) {
                saveState->lastWrittenSeq = seq;
            }
        } catch (const std::exception& ex) {
            ADA_LOG(L"Catalog: flush_save_sync exception: %hs", ex.what());
        } catch (...) {
            ADA_LOG(L"Catalog: flush_save_sync unknown exception");
        }
    }

    void load_persistence() {
        pinIds.clear();
        usage.clear();
        needsDefaultPins = false;

        const std::wstring path = launcher_json_path();
        std::string rawBytes;
        const ReadFileResult res = read_file_bytes(path, rawBytes);
        if (res == ReadFileResult::NotFound) {
            needsDefaultPins = true;
            return;
        }
        if (res != ReadFileResult::Ok) {
            return;
        }

        const std::wstring text = utf8_to_wide(rawBytes);
        LauncherData loaded;
        LauncherJsonReader reader(text);
        if (!reader.parse(loaded)) {
            ADA_LOG(L"Catalog: failed to parse '%s'; using empty state", path.c_str());
            return;
        }
        pinIds = std::move(loaded.pins);
        usage = std::move(loaded.usage);
    }

    void apply_apps(std::vector<EnumeratedApp>&& rawApps) {
        std::vector<CatalogApp> nextApps;
        std::vector<IndexedText> nextIndex;
        std::vector<long long> nextInstallTs;
        std::unordered_map<std::wstring, int> nextIdMap;

        nextApps.reserve(rawApps.size());
        nextIndex.reserve(rawApps.size());
        nextInstallTs.reserve(rawApps.size());
        nextIdMap.reserve(rawApps.size());

        for (size_t i = 0; i < rawApps.size(); ++i) {
            CatalogApp app = std::move(rawApps[i].app);
            auto usageIt = usage.find(app.id);
            if (usageIt != usage.end()) {
                app.launches = usageIt->second.launches;
                app.lastLaunch = usageIt->second.lastLaunch;
            }
            auto iconIt = appIcons.find(app.id);
            if (iconIt != appIcons.end() && iconIt->second.bitmap) {
                app.iconVersion = iconIt->second.version;
            }

            nextIndex.push_back(build_indexed_text(app.name));
            nextInstallTs.push_back(rawApps[i].installTs);
            nextIdMap[app.id] = static_cast<int>(nextApps.size());
            nextApps.push_back(std::move(app));
        }

        apps = std::move(nextApps);
        appIndex = std::move(nextIndex);
        appInstallTs = std::move(nextInstallTs);
        idToIndex = std::move(nextIdMap);

        if (needsDefaultPins) {
            needsDefaultPins = false;
            pinIds = compute_default_pins(apps);
            mark_dirty();
        }

        ready = true;
        schedule_notify();
    }

    void apply_recent_files(std::vector<CatalogFile>&& nextFiles) {
        std::vector<IndexedText> nextIdx;
        nextIdx.reserve(nextFiles.size());
        for (const auto& f : nextFiles) {
            nextIdx.push_back(build_indexed_text(f.name));
        }
        recentFiles = std::move(nextFiles);
        recentFileIndex = std::move(nextIdx);
        schedule_notify();
    }

    void start_refresh() {
        lastRefreshMs = GetTickCount64();
        std::weak_ptr<AliveToken> weak = life;
        Impl* self = this;

        ada::bg_run([weak, self]() {
            try {
                std::vector<EnumeratedApp> enumerated = enumerate_apps_bg();
                ada::ui_post([weak, self, enumerated = std::move(enumerated)]() mutable {
                    auto tok = weak.lock();
                    if (!tok || !tok->alive) return;
                    try {
                        self->apply_apps(std::move(enumerated));
                    } catch (const std::exception& ex) {
                        ADA_LOG(L"Catalog: apply_apps exception: %hs", ex.what());
                    } catch (...) {
                        ADA_LOG(L"Catalog: apply_apps unknown exception");
                    }
                });
            } catch (const winrt::hresult_error& ex) {
                ADA_LOG(L"Catalog: app enum hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
            } catch (const std::exception& ex) {
                ADA_LOG(L"Catalog: app enum exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Catalog: app enum unknown exception");
            }
        });

        ada::bg_run([weak, self]() {
            try {
                std::vector<CatalogFile> files = enumerate_recent_files_bg();
                ada::ui_post([weak, self, files = std::move(files)]() mutable {
                    auto tok = weak.lock();
                    if (!tok || !tok->alive) return;
                    try {
                        self->apply_recent_files(std::move(files));
                    } catch (const std::exception& ex) {
                        ADA_LOG(L"Catalog: apply_recent_files exception: %hs", ex.what());
                    } catch (...) {
                        ADA_LOG(L"Catalog: apply_recent_files unknown exception");
                    }
                });
            } catch (const winrt::hresult_error& ex) {
                ADA_LOG(L"Catalog: recent files hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
            } catch (const std::exception& ex) {
                ADA_LOG(L"Catalog: recent files exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Catalog: recent files unknown exception");
            }
        });
    }

    void start_icon_job(IconJob&& job) {
        std::weak_ptr<AliveToken> weak = life;
        Impl* self = this;

        ada::bg_run([weak, self, job = std::move(job)]() mutable {
            ComPtr<IWICBitmapSource> bmp;
            try {
                ComPtr<IWICImagingFactory> wic;
                if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(&wic))) && wic) {
                    if (job.isFile) {
                        bmp = load_icon_from_parsing_name(wic.Get(), job.parsingName, 64, SIIGBF_ICONONLY);
                    } else {
                        if (job.packaged) {
                            const std::wstring& pkgKey = !job.aumid.empty() ? job.aumid : job.parsingName;
                            bmp = load_packaged_logo(wic.Get(), pkgKey);
                        }
                        if (!bmp && !job.parsingName.empty()) {
                            bmp = load_icon_from_parsing_name(wic.Get(),
                                                              L"shell:AppsFolder\\" + job.parsingName,
                                                              96,
                                                              SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY);
                        }
                    }
                }
            } catch (const winrt::hresult_error& ex) {
                ADA_LOG(L"Catalog: icon worker hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
            } catch (const std::exception& ex) {
                ADA_LOG(L"Catalog: icon worker exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Catalog: icon worker unknown exception");
            }

            ada::ui_post([weak, self, isFile = job.isFile, key = std::move(job.key), bmp = std::move(bmp)]() mutable {
                auto tok = weak.lock();
                if (!tok || !tok->alive) return;
                if (self->iconsInFlight > 0) {
                    --self->iconsInFlight;
                }

                if (bmp) {
                    if (isFile) {
                        auto it = self->fileIcons.find(key);
                        if (it != self->fileIcons.end()) {
                            it->second.bitmap = std::move(bmp);
                            it->second.lastUse = ++self->fileIconTick;
                            self->schedule_notify();
                        }
                    } else {
                        auto& slot = self->appIcons[key];
                        slot.bitmap = std::move(bmp);
                        ++slot.version;
                        auto idxIt = self->idToIndex.find(key);
                        if (idxIt != self->idToIndex.end()) {
                            self->apps[static_cast<size_t>(idxIt->second)].iconVersion = slot.version;
                        }
                        self->schedule_notify();
                    }
                }

                self->pump_icon_queue();
            });
        });
    }

    void pump_icon_queue() {
        while (iconsInFlight < kMaxIconsInFlight && !iconQueue.empty()) {
            IconJob job = std::move(iconQueue.front());
            iconQueue.pop_front();
            ++iconsInFlight;
            start_icon_job(std::move(job));
        }
    }

    void evict_file_icon_if_full() {
        while (fileIcons.size() >= kMaxFileIconCache) {
            auto victim = fileIcons.begin();
            for (auto it = fileIcons.begin(); it != fileIcons.end(); ++it) {
                if (it->second.lastUse < victim->second.lastUse) {
                    victim = it;
                }
            }
            if (victim == fileIcons.end()) break;
            fileIcons.erase(victim);
        }
    }

    int find_index(const std::wstring& id) const {
        if (id.empty()) return -1;
        auto it = idToIndex.find(id);
        if (it != idToIndex.end()) return it->second;
        const std::wstring lower = to_lower_invariant(id);
        it = idToIndex.find(lower);
        return (it != idToIndex.end()) ? it->second : -1;
    }
};

std::unordered_map<UINT_PTR, Catalog::Impl*> Catalog::Impl::s_saveTimers;

// -----------------------------------------------------------------------------
// Catalog public interface
// -----------------------------------------------------------------------------

Catalog::Catalog() : d(std::make_unique<Impl>()) {
    d->owner = this;
}

Catalog::~Catalog() {
    try {
        shutdown();
    } catch (...) {
    }
}

void Catalog::init() {
    try {
        if (d->initialized) {
            shutdown();
        }
        d->life = std::make_shared<AliveToken>();
        d->initialized = true;
        d->ready = false;
        d->notifyPending = false;
        d->saveDirty = false;
        d->lastRefreshMs = 0;

        d->load_persistence();
        d->start_refresh();
    } catch (const winrt::hresult_error& ex) {
        ADA_LOG(L"Catalog::init hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::init exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::init unknown exception");
    }
}

void Catalog::shutdown() {
    if (!d) return;

    if (d->saveTimerId != 0) {
        KillTimer(nullptr, d->saveTimerId);
        Impl::s_saveTimers.erase(d->saveTimerId);
        d->saveTimerId = 0;
    }

    if (d->initialized && (d->saveDirty || !d->needsDefaultPins)) {
        d->flush_save_sync();
    }

    if (d->life) {
        d->life->alive = false;
    }

    d->initialized = false;
    d->ready = false;
    d->notifyPending = false;
    d->saveDirty = false;
    d->needsDefaultPins = false;
    d->lastRefreshMs = 0;
    d->iconsInFlight = 0;

    d->iconQueue.clear();
    d->apps.clear();
    d->appIndex.clear();
    d->appInstallTs.clear();
    d->idToIndex.clear();
    d->recentFiles.clear();
    d->recentFileIndex.clear();
    d->pinIds.clear();
    d->usage.clear();
    d->appIcons.clear();
    d->fileIcons.clear();
}

void Catalog::refresh() {
    try {
        if (!d->initialized) return;
        const ULONGLONG now = GetTickCount64();
        if (d->lastRefreshMs != 0 && (now - d->lastRefreshMs) < 20000ULL) {
            return;
        }
        d->start_refresh();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::refresh exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::refresh unknown exception");
    }
}

bool Catalog::ready() const {
    return d->ready;
}

const std::vector<CatalogApp>& Catalog::apps() const {
    return d->apps;
}

int Catalog::find(const std::wstring& id) const {
    try {
        return d->find_index(id);
    } catch (...) {
        return -1;
    }
}

std::vector<int> Catalog::pinned() const {
    std::vector<int> out;
    try {
        out.reserve(d->pinIds.size());
        for (const auto& pid : d->pinIds) {
            auto it = d->idToIndex.find(pid);
            if (it != d->idToIndex.end()) {
                out.push_back(it->second);
            }
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

bool Catalog::is_pinned(const std::wstring& id) const {
    try {
        const std::wstring key = to_lower_invariant(id);
        if (key.empty()) return false;
        return std::find(d->pinIds.begin(), d->pinIds.end(), key) != d->pinIds.end();
    } catch (...) {
        return false;
    }
}

void Catalog::set_pinned(const std::wstring& id, bool pinned) {
    try {
        const std::wstring key = to_lower_invariant(id);
        if (key.empty()) return;

        auto it = std::find(d->pinIds.begin(), d->pinIds.end(), key);
        if (pinned) {
            if (it != d->pinIds.end()) return;
            d->pinIds.push_back(key);
        } else {
            if (it == d->pinIds.end()) return;
            d->pinIds.erase(it);
        }
        d->needsDefaultPins = false;
        d->mark_dirty();
        d->schedule_notify();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::set_pinned exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::set_pinned unknown exception");
    }
}

void Catalog::move_pinned(const std::wstring& id, int newIndex) {
    try {
        const std::wstring key = to_lower_invariant(id);
        if (key.empty() || d->pinIds.size() <= 1) return;

        std::vector<size_t> visibleSlots;
        visibleSlots.reserve(d->pinIds.size());
        for (size_t i = 0; i < d->pinIds.size(); ++i) {
            if (d->idToIndex.find(d->pinIds[i]) != d->idToIndex.end()) {
                visibleSlots.push_back(i);
            }
        }

        if (!visibleSlots.empty()) {
            int curVis = -1;
            for (size_t i = 0; i < visibleSlots.size(); ++i) {
                if (d->pinIds[visibleSlots[i]] == key) {
                    curVis = static_cast<int>(i);
                    break;
                }
            }
            if (curVis < 0 || visibleSlots.size() <= 1) return;

            const int targetVis = std::clamp(newIndex, 0, static_cast<int>(visibleSlots.size()) - 1);
            if (targetVis == curVis) return;

            const size_t curSlot = visibleSlots[static_cast<size_t>(curVis)];
            const size_t targetSlot = visibleSlots[static_cast<size_t>(targetVis)];
            if (targetSlot < curSlot) {
                std::rotate(d->pinIds.begin() + static_cast<ptrdiff_t>(targetSlot),
                            d->pinIds.begin() + static_cast<ptrdiff_t>(curSlot),
                            d->pinIds.begin() + static_cast<ptrdiff_t>(curSlot) + 1);
            } else {
                std::rotate(d->pinIds.begin() + static_cast<ptrdiff_t>(curSlot),
                            d->pinIds.begin() + static_cast<ptrdiff_t>(curSlot) + 1,
                            d->pinIds.begin() + static_cast<ptrdiff_t>(targetSlot) + 1);
            }
        } else {
            auto it = std::find(d->pinIds.begin(), d->pinIds.end(), key);
            if (it == d->pinIds.end()) return;
            const int cur = static_cast<int>(std::distance(d->pinIds.begin(), it));
            const int target = std::clamp(newIndex, 0, static_cast<int>(d->pinIds.size()) - 1);
            if (target == cur) return;
            if (target < cur) {
                std::rotate(d->pinIds.begin() + target,
                            d->pinIds.begin() + cur,
                            d->pinIds.begin() + cur + 1);
            } else {
                std::rotate(d->pinIds.begin() + cur,
                            d->pinIds.begin() + cur + 1,
                            d->pinIds.begin() + target + 1);
            }
        }

        d->mark_dirty();
        d->schedule_notify();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::move_pinned exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::move_pinned unknown exception");
    }
}

std::vector<int> Catalog::frequent(int n) const {
    std::vector<int> out;
    if (n <= 0) return out;
    try {
        const long long nowUnix = now_unix_seconds();
        struct ScoredApp {
            int idx;
            double score;
            long long lastLaunch;
        };
        std::vector<ScoredApp> scored;
        for (size_t i = 0; i < d->apps.size(); ++i) {
            const auto& app = d->apps[i];
            if (app.launches == 0) continue;
            scored.push_back({
                static_cast<int>(i),
                frequent_score(app.launches, app.lastLaunch, nowUnix),
                app.lastLaunch
            });
        }
        std::stable_sort(scored.begin(), scored.end(), [](const ScoredApp& a, const ScoredApp& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.lastLaunch > b.lastLaunch;
        });
        const size_t limit = std::min<size_t>(scored.size(), static_cast<size_t>(n));
        out.reserve(limit);
        for (size_t i = 0; i < limit; ++i) {
            out.push_back(scored[i].idx);
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

std::vector<int> Catalog::recently_installed(int n) const {
    std::vector<int> out;
    if (n <= 0) return out;
    try {
        struct RecentApp {
            int idx;
            long long ts;
        };
        std::vector<RecentApp> items;
        for (size_t i = 0; i < d->apps.size(); ++i) {
            if (!d->apps[i].recentlyInstalled) continue;
            const long long ts = (i < d->appInstallTs.size()) ? d->appInstallTs[i] : 0;
            items.push_back({ static_cast<int>(i), ts });
        }
        std::stable_sort(items.begin(), items.end(), [](const RecentApp& a, const RecentApp& b) {
            return a.ts > b.ts;
        });
        const size_t limit = std::min<size_t>(items.size(), static_cast<size_t>(n));
        out.reserve(limit);
        for (size_t i = 0; i < limit; ++i) {
            out.push_back(items[i].idx);
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

const std::vector<CatalogFile>& Catalog::recent_files() const {
    if (demo_on()) { // sample files from %LOCALAPPDATA%\Ada\demo\files
        static std::vector<CatalogFile> sample;
        if (sample.empty()) {
            std::wstring dir = demo_file(L"files");
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.cFileName[0] == L'.') continue;
                    CatalogFile f;
                    f.name = fd.cFileName;
                    f.path = dir + L"\\" + fd.cFileName;
                    f.folder = L"Documents";
                    f.isFolder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                    ULARGE_INTEGER t{{fd.ftLastWriteTime.dwLowDateTime, fd.ftLastWriteTime.dwHighDateTime}};
                    f.modified = (long long)(t.QuadPart / 10000000ULL) - 11644473600LL;
                    sample.push_back(std::move(f));
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(sample.begin(), sample.end(), [](auto& a, auto& b) { return a.modified > b.modified; });
        }
        return sample;
    }
    return d->recentFiles;
}

std::vector<SearchResult> Catalog::search(std::wstring_view query, int max) const {
    std::vector<SearchResult> results;
    if (max <= 0) return results;

    try {
        const std::wstring_view trimmed = trim_view(query);
        if (trimmed.empty()) return results;

        const std::wstring normQuery = normalize_search_text(trimmed);
        if (normQuery.empty()) return results;

        const bool tr = ada::lang_tr();
        const std::wstring appSub = tr ? L"Uygulama" : L"App";
        const std::wstring settingSub = tr ? L"Ayarlar" : L"Settings";
        const long long nowUnix = now_unix_seconds();

        results.reserve(32);

        // 1. Installed applications.
        const size_t appCount = std::min(d->apps.size(), d->appIndex.size());
        for (size_t i = 0; i < appCount; ++i) {
            const float base = score_indexed_text(d->appIndex[i], normQuery);
            if (base <= 0.f) continue;

            const auto& app = d->apps[i];
            const float usageBoost = static_cast<float>(
                std::min(15.0, frequent_score(app.launches, app.lastLaunch, nowUnix)));

            SearchResult r;
            r.kind = ResultKind::App;
            r.app = static_cast<int>(i);
            r.title = app.name;
            r.subtitle = appSub;
            r.score = base + usageBoost;
            results.push_back(std::move(r));
        }

        // 2. Settings pages.
        for (const auto& s : indexed_settings()) {
            const float sTr = score_indexed_text(s.trIdx, normQuery);
            const float sEn = score_indexed_text(s.enIdx, normQuery);
            const float sKw = score_indexed_text(s.kwIdx, normQuery);
            const float best = std::max(std::max(sTr, sEn), sKw);
            if (best <= 0.f) continue;

            SearchResult r;
            r.kind = ResultKind::Setting;
            r.app = -1;
            r.title = tr ? s.trTitle : s.enTitle;
            r.subtitle = settingSub;
            r.target = s.uri;
            r.score = best * 0.85f;
            results.push_back(std::move(r));
        }

        // 3. Recent files.
        const size_t fileCount = std::min(d->recentFiles.size(), d->recentFileIndex.size());
        for (size_t i = 0; i < fileCount; ++i) {
            const float base = score_indexed_text(d->recentFileIndex[i], normQuery);
            if (base <= 0.f) continue;

            const auto& f = d->recentFiles[i];
            SearchResult r;
            r.kind = ResultKind::File;
            r.app = -1;
            r.title = f.name;
            r.subtitle = f.folder;
            r.target = f.path;
            r.score = base * 0.8f;
            results.push_back(std::move(r));
        }

        // 4. Command / path / env var.
        const float cmdScore = command_query_score(trimmed);
        if (cmdScore > 0.f) {
            SearchResult r;
            r.kind = ResultKind::Command;
            r.app = -1;
            r.title = std::wstring(trimmed);
            r.subtitle = tr ? L"Komutu çalıştır" : L"Run command";
            r.target = r.title;
            r.score = cmdScore;
            results.push_back(std::move(r));
        }

        std::stable_sort(results.begin(), results.end(), [](const SearchResult& a, const SearchResult& b) {
            return a.score > b.score;
        });

        const size_t nonWebLimit = static_cast<size_t>(max - 1);
        if (results.size() > nonWebLimit) {
            results.resize(nonWebLimit);
        }

        // 5. Web search item is always last (counted toward max).
        SearchResult web;
        web.kind = ResultKind::Web;
        web.app = -1;
        web.title = std::wstring(trimmed);
        web.subtitle = tr ? L"Web'de ara" : L"Search the web";
        web.target = web.title;
        web.score = 0.f;
        results.push_back(std::move(web));
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::search exception: %hs", ex.what());
        results.clear();
    } catch (...) {
        ADA_LOG(L"Catalog::search unknown exception");
        results.clear();
    }

    return results;
}

ComPtr<IWICBitmapSource> Catalog::app_icon(int app) {
    try {
        if (app < 0 || static_cast<size_t>(app) >= d->apps.size()) return nullptr;
        const CatalogApp& entry = d->apps[static_cast<size_t>(app)];
        if (entry.id.empty()) return nullptr;

        auto& slot = d->appIcons[entry.id];
        if (slot.bitmap) return slot.bitmap;
        if (slot.requested) return nullptr;

        slot.requested = true;
        IconJob job;
        job.isFile = false;
        job.key = entry.id;
        job.parsingName = entry.parsingName;
        job.aumid = entry.aumid;
        job.packaged = entry.packaged;
        d->iconQueue.push_back(std::move(job));
        d->pump_icon_queue();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::app_icon exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::app_icon unknown exception");
    }
    return nullptr;
}

ComPtr<IWICBitmapSource> Catalog::file_icon(const std::wstring& path) {
    try {
        if (path.empty()) return nullptr;
        const std::wstring key = to_lower_invariant(path);
        if (key.empty()) return nullptr;

        auto it = d->fileIcons.find(key);
        if (it != d->fileIcons.end()) {
            it->second.lastUse = ++d->fileIconTick;
            if (it->second.bitmap) return it->second.bitmap;
            if (it->second.requested) return nullptr;
        }

        d->evict_file_icon_if_full();
        auto& slot = d->fileIcons[key];
        slot.requested = true;
        slot.lastUse = ++d->fileIconTick;

        IconJob job;
        job.isFile = true;
        job.key = key;
        job.parsingName = path;
        d->iconQueue.push_back(std::move(job));
        d->pump_icon_queue();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::file_icon exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::file_icon unknown exception");
    }
    return nullptr;
}

void Catalog::launch(int app, bool asAdmin) {
    try {
        if (app < 0 || static_cast<size_t>(app) >= d->apps.size()) return;
        CatalogApp& entry = d->apps[static_cast<size_t>(app)];
        if (entry.parsingName.empty()) return;

        ++entry.launches;
        entry.lastLaunch = now_unix_seconds();
        d->usage[entry.id] = UsageRecord{ entry.launches, entry.lastLaunch };
        d->mark_dirty();
        d->schedule_notify();

        const bool elevate = asAdmin && !entry.packaged;
        shell_execute_bg(L"shell:AppsFolder\\" + entry.parsingName,
                         elevate ? L"runas" : L"open",
                         L"",
                         SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::launch exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::launch unknown exception");
    }
}

void Catalog::open(const SearchResult& r) {
    try {
        switch (r.kind) {
        case ResultKind::App:
            launch(r.app, false);
            break;
        case ResultKind::Setting:
            if (!r.target.empty()) {
                shell_execute_bg(r.target, L"open", L"", SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
            }
            break;
        case ResultKind::File:
            open_file(r.target);
            break;
        case ResultKind::Command:
            run_command_bg(r.target);
            break;
        case ResultKind::Web:
            if (!r.target.empty()) {
                shell_execute_bg(L"https://www.bing.com/search?q=" + url_encode_utf8(r.target),
                                 L"open",
                                 L"",
                                 SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
            }
            break;
        }
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::open exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::open unknown exception");
    }
}

void Catalog::open_file(const std::wstring& path) {
    try {
        if (path.empty()) return;
        shell_execute_bg(path, L"open", L"", SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::open_file exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::open_file unknown exception");
    }
}

void Catalog::reveal_file(const std::wstring& path) {
    try {
        if (path.empty()) return;
        std::wstring target = path;
        ada::bg_run([target = std::move(target)]() {
            try {
                PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(target.c_str());
                if (!pidl) {
                    ADA_LOG(L"Catalog::reveal_file: ILCreateFromPathW('%s') failed", target.c_str());
                    return;
                }
                const HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                ILFree(pidl);
                if (FAILED(hr)) {
                    ADA_LOG(L"Catalog::reveal_file: SHOpenFolderAndSelectItems('%s') failed: 0x%08X",
                            target.c_str(), static_cast<unsigned>(hr));
                }
            } catch (const std::exception& ex) {
                ADA_LOG(L"Catalog::reveal_file exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Catalog::reveal_file unknown exception");
            }
        });
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::reveal_file outer exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::reveal_file outer unknown exception");
    }
}

void Catalog::open_app_location(int app) {
    try {
        if (app < 0 || static_cast<size_t>(app) >= d->apps.size()) return;
        const CatalogApp& entry = d->apps[static_cast<size_t>(app)];
        if (!entry.target.empty()) {
            reveal_file(entry.target);
        } else {
            shell_execute_bg(L"shell:AppsFolder", L"open", L"", SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
        }
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::open_app_location exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::open_app_location unknown exception");
    }
}

void Catalog::uninstall(int app) {
    try {
        if (app < 0 || static_cast<size_t>(app) >= d->apps.size()) return;
        const CatalogApp& entry = d->apps[static_cast<size_t>(app)];
        if (entry.packaged) {
            shell_execute_bg(L"ms-settings:appsfeatures-app",
                             L"open",
                             L"",
                             SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
        } else {
            shell_execute_bg(L"control.exe",
                             L"open",
                             L"appwiz.cpl",
                             SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC);
        }
    } catch (const std::exception& ex) {
        ADA_LOG(L"Catalog::uninstall exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Catalog::uninstall unknown exception");
    }
}

} // namespace ada::sys
