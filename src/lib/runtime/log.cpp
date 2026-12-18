#include "pch.h"
#include "lib/runtime/log.h"

#include <cstdarg>
#include <cstdio>

namespace ada {
namespace {
std::mutex g_logMx;

std::wstring known_folder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}
} // namespace

std::wstring app_data_dir() {
    static std::wstring dir = [] {
        std::wstring d = known_folder(FOLDERID_RoamingAppData) + L"\\Ada";
        CreateDirectoryW(d.c_str(), nullptr);
        return d;
    }();
    return dir;
}

std::wstring local_data_dir() {
    static std::wstring dir = [] {
        std::wstring d = known_folder(FOLDERID_LocalAppData) + L"\\Ada";
        CreateDirectoryW(d.c_str(), nullptr);
        return d;
    }();
    return dir;
}

std::wstring exe_dir() {
    static std::wstring dir = [] {
        wchar_t buf[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
        std::wstring s(buf, n);
        return s.substr(0, s.find_last_of(L"\\/"));
    }();
    return dir;
}

void logf(const wchar_t* fmt, ...) {
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
    va_end(ap);

    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[2200];
    swprintf_s(line, L"%02d:%02d:%02d.%03d [%lu] %s\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
               GetCurrentThreadId(), buf);
    OutputDebugStringW(line);

    std::lock_guard lk(g_logMx);
    static HANDLE file = [] {
        std::wstring path = local_data_dir() + L"\\ada.log";
        // Keep the log small: start fresh each run.
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        return h;
    }();
    if (file != INVALID_HANDLE_VALUE) {
        char utf8[4400];
        int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (n > 1) {
            DWORD w;
            WriteFile(file, utf8, (DWORD)(n - 1), &w, nullptr);
        }
    }
}

} // namespace ada
