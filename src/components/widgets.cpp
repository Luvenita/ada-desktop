#include "pch.h"
#include "components/widgets.h"
#include "config/settings.h"

namespace ada::ui {

std::wstring format_clock(const SYSTEMTIME& st, bool h24, bool withDate) {
    const wchar_t* loc = lang_tr() ? L"tr-TR" : L"en-US";
    wchar_t date[64]{}, time[32]{};
    if (withDate)
        GetDateFormatEx(loc, 0, &st, lang_tr() ? L"d MMM ddd" : L"ddd, MMM d", date, 64, nullptr);
    GetTimeFormatEx(loc, 0, &st, h24 ? L"HH:mm" : L"h:mm tt", time, 32);
    std::wstring s;
    if (withDate) {
        s = date;
        s += lang_tr() ? L"  " : L", ";
    }
    s += time;
    return s;
}

std::wstring format_duration(int ms) {
    bool neg = ms < 0;
    if (neg) ms = -ms;
    int s = ms / 1000;
    wchar_t buf[32];
    if (s >= 3600)
        swprintf_s(buf, L"%s%d:%02d:%02d", neg ? L"-" : L"", s / 3600, (s / 60) % 60, s % 60);
    else
        swprintf_s(buf, L"%s%d:%02d", neg ? L"-" : L"", s / 60, s % 60);
    return buf;
}

} // namespace ada::ui
