#include "pch.h"
#include "lib/windows/apps.h"

#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"

#include <appmodel.h>
#include <cwchar>
#include <propsys.h>
#include <shobjidl.h>
#include <winver.h>
#include <initguid.h>
#include <propkey.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "uuid.lib")

#ifndef EVENT_OBJECT_CLOAKED
#define EVENT_OBJECT_CLOAKED 0x8017
#endif
#ifndef EVENT_OBJECT_UNCLOAKED
#define EVENT_OBJECT_UNCLOAKED 0x8018
#endif
#ifndef HSHELL_HIGHBIT
#define HSHELL_HIGHBIT 0x8000
#endif
#ifndef HSHELL_FLASH
#define HSHELL_FLASH (HSHELL_REDRAW | HSHELL_HIGHBIT)
#endif
#ifndef HSHELL_RUDEAPPACTIVATED
#define HSHELL_RUDEAPPACTIVATED (HSHELL_WINDOWACTIVATED | HSHELL_HIGHBIT)
#endif

namespace ada::sys {

namespace {

struct UniqueHandle {
    HANDLE h = nullptr;
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : h(handle) {}
    ~UniqueHandle() { reset(); }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    UniqueHandle(UniqueHandle&& other) noexcept : h(other.h) { other.h = nullptr; }
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset();
            h = other.h;
            other.h = nullptr;
        }
        return *this;
    }
    void reset(HANDLE next = nullptr) noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
        }
        h = next;
    }
    HANDLE get() const noexcept { return h; }
    explicit operator bool() const noexcept { return h != nullptr && h != INVALID_HANDLE_VALUE; }
};

struct UniqueIcon {
    HICON h = nullptr;
    UniqueIcon() = default;
    explicit UniqueIcon(HICON icon) : h(icon) {}
    ~UniqueIcon() { reset(); }
    UniqueIcon(const UniqueIcon&) = delete;
    UniqueIcon& operator=(const UniqueIcon&) = delete;
    UniqueIcon(UniqueIcon&& other) noexcept : h(other.h) { other.h = nullptr; }
    UniqueIcon& operator=(UniqueIcon&& other) noexcept {
        if (this != &other) {
            reset();
            h = other.h;
            other.h = nullptr;
        }
        return *this;
    }
    void reset(HICON next = nullptr) noexcept {
        if (h != nullptr) {
            DestroyIcon(h);
        }
        h = next;
    }
    HICON get() const noexcept { return h; }
    explicit operator bool() const noexcept { return h != nullptr; }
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

std::wstring to_lower(std::wstring_view s) {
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

std::wstring_view file_name_of(std::wstring_view path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring_view::npos) ? path : path.substr(pos + 1);
}

std::wstring file_stem_of(std::wstring_view path) {
    std::wstring_view name = file_name_of(path);
    const size_t dot = name.rfind(L'.');
    if (dot != std::wstring_view::npos && dot > 0) {
        name = name.substr(0, dot);
    }
    return std::wstring(name);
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

int parse_digits_in_range(std::wstring_view s, size_t pos, wchar_t closeCh) {
    size_t i = pos;
    if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return 0;
    int value = 0;
    int digits = 0;
    while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') {
        if (digits < 5) {
            value = value * 10 + static_cast<int>(s[i] - L'0');
        }
        ++digits;
        ++i;
    }
    if (i >= s.size() || s[i] != closeCh) return 0;
    if (digits > 4 || value < 1 || value > 9999) return 0;
    return value;
}

int parse_title_badge(std::wstring_view title) {
    if (title.size() < 3) return 0;

    if (title[0] == L'(' || title[0] == L'[') {
        const wchar_t closeCh = (title[0] == L'(') ? L')' : L']';
        const int n = parse_digits_in_range(title, 1, closeCh);
        if (n > 0) return n;
    }

    size_t pos = 0;
    while ((pos = title.find(L" (", pos)) != std::wstring_view::npos) {
        const int n = parse_digits_in_range(title, pos + 2, L')');
        if (n > 0) return n;
        pos += 2;
    }
    return 0;
}

void recompute_entry_aggregates(AppEntry& e) {
    int maxBadge = 0;
    bool anyFlash = false;
    for (const auto& w : e.windows) {
        if (w.titleBadge > maxBadge) maxBadge = w.titleBadge;
        if (w.flashing) anyFlash = true;
    }
    e.badge = maxBadge;
    e.attention = anyFlash;
}

std::wstring get_window_title(HWND hwnd) {
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring title(static_cast<size_t>(len) + 1, L'\0');
    const int copied = GetWindowTextW(hwnd, title.data(), len + 1);
    if (copied <= 0) return {};
    title.resize(static_cast<size_t>(copied));
    return title;
}

std::wstring get_window_class(HWND hwnd) {
    wchar_t buf[256] = {};
    const int len = GetClassNameW(hwnd, buf, static_cast<int>(std::size(buf)));
    if (len <= 0) return {};
    return std::wstring(buf, static_cast<size_t>(len));
}

std::wstring read_aumid_from_store(IPropertyStore* store) {
    if (!store) return {};
    PROPVARIANT pv;
    PropVariantInit(&pv);
    std::wstring result;
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &pv))) {
        if (pv.vt == VT_LPWSTR && pv.pwszVal != nullptr) {
            result = pv.pwszVal;
        } else if (pv.vt == VT_BSTR && pv.bstrVal != nullptr) {
            result = pv.bstrVal;
        }
        PropVariantClear(&pv);
    }
    return result;
}

std::wstring get_window_aumid(HWND hwnd) {
    ComPtr<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store))) || !store) {
        return {};
    }
    return read_aumid_from_store(store.Get());
}

std::wstring get_process_aumid(HANDLE hProc) {
    if (!hProc) return {};
    UINT32 len = 256;
    std::wstring buf(len, L'\0');
    LONG rc = GetApplicationUserModelId(hProc, &len, buf.data());
    if (rc == ERROR_INSUFFICIENT_BUFFER && len > 0) {
        buf.resize(len);
        rc = GetApplicationUserModelId(hProc, &len, buf.data());
    }
    if (rc != ERROR_SUCCESS || len == 0) return {};
    if (len <= buf.size() && buf[len - 1] == L'\0') {
        buf.resize(len - 1);
    } else {
        buf.resize(wcsnlen(buf.c_str(), buf.size()));
    }
    return buf;
}

std::wstring get_process_exe_path(HANDLE hProc) {
    if (!hProc) return {};
    DWORD cap = 512;
    while (cap <= 32768) {
        std::wstring buf(cap, L'\0');
        DWORD size = cap;
        if (QueryFullProcessImageNameW(hProc, 0, buf.data(), &size)) {
            buf.resize(size);
            return buf;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            return {};
        }
        cap *= 2;
    }
    return {};
}

std::wstring get_exe_file_description(const std::wstring& exePath) {
    if (exePath.empty()) return {};
    DWORD dummy = 0;
    const DWORD size = GetFileVersionInfoSizeW(exePath.c_str(), &dummy);
    if (size == 0) return {};

    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(exePath.c_str(), 0, size, data.data())) {
        return {};
    }

    struct LangAndCodePage {
        WORD language;
        WORD codePage;
    };

    auto query_desc = [&](const wchar_t* subBlock) -> std::wstring {
        wchar_t* value = nullptr;
        UINT valueLen = 0;
        if (VerQueryValueW(data.data(), subBlock, reinterpret_cast<LPVOID*>(&value), &valueLen) &&
            value != nullptr && valueLen > 0) {
            std::wstring res(value, wcsnlen(value, valueLen));
            trim_inplace(res);
            return res;
        }
        return {};
    };

    LangAndCodePage* translate = nullptr;
    UINT translateLen = 0;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                       reinterpret_cast<LPVOID*>(&translate), &translateLen) &&
        translate != nullptr && translateLen >= sizeof(LangAndCodePage)) {
        wchar_t subBlock[64] = {};
        swprintf_s(subBlock, L"\\StringFileInfo\\%04x%04x\\FileDescription",
                   translate[0].language, translate[0].codePage);
        std::wstring desc = query_desc(subBlock);
        if (!desc.empty()) return desc;
    }

    constexpr const wchar_t* kFallbackBlocks[] = {
        L"\\StringFileInfo\\040904b0\\FileDescription",
        L"\\StringFileInfo\\040904e4\\FileDescription",
    };
    for (const wchar_t* block : kFallbackBlocks) {
        std::wstring desc = query_desc(block);
        if (!desc.empty()) return desc;
    }
    return {};
}

std::wstring resolve_display_name_uncached(const std::wstring& aumid, const std::wstring& exePath) {
    if (!aumid.empty()) {
        std::wstring parsingName = L"shell:AppsFolder\\" + aumid;
        ComPtr<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName(parsingName.c_str(), nullptr, IID_PPV_ARGS(&item))) && item) {
            PWSTR rawName = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &rawName)) && rawName != nullptr) {
                std::wstring name(rawName);
                CoTaskMemFree(rawName);
                trim_inplace(name);
                if (!name.empty()) return name;
            }
        }
    }

    if (!exePath.empty()) {
        std::wstring desc = get_exe_file_description(exePath);
        if (!desc.empty()) return desc;
        std::wstring stem = file_stem_of(exePath);
        if (!stem.empty()) return stem;
    }

    return aumid;
}

struct CoreWindowSearch {
    DWORD hostPid = 0;
    DWORD childPid = 0;
};

BOOL CALLBACK find_core_window_proc(HWND child, LPARAM lp) {
    auto* ctx = reinterpret_cast<CoreWindowSearch*>(lp);
    wchar_t cls[128] = {};
    const int n = GetClassNameW(child, cls, static_cast<int>(std::size(cls)));
    if (n > 0 && std::wstring_view(cls, static_cast<size_t>(n)) == L"Windows.UI.Core.CoreWindow") {
        DWORD cpid = 0;
        GetWindowThreadProcessId(child, &cpid);
        if (cpid != 0 && cpid != ctx->hostPid) {
            ctx->childPid = cpid;
            return FALSE;
        }
        if (cpid != 0 && ctx->childPid == 0) {
            ctx->childPid = cpid;
        }
    }
    return TRUE;
}

bool is_eligible_window(HWND hwnd, std::wstring& outClass, std::wstring& outTitle, DWORD& outPid) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    if (!IsWindowVisible(hwnd)) return false;

    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & WS_CHILD) != 0) return false;

    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const bool hasAppWindow = (exStyle & WS_EX_APPWINDOW) != 0;
    const bool hasToolWindow = (exStyle & WS_EX_TOOLWINDOW) != 0;
    if (hasToolWindow && !hasAppWindow) return false;
    if (GetWindow(hwnd, GW_OWNER) != nullptr && !hasAppWindow) return false;

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    outClass = get_window_class(hwnd);
    if (outClass == L"Windows.UI.Core.CoreWindow" ||
        outClass == L"Progman" ||
        outClass == L"WorkerW" ||
        outClass == L"Shell_TrayWnd" ||
        outClass == L"Shell_SecondaryTrayWnd") {
        return false;
    }

    outPid = 0;
    GetWindowThreadProcessId(hwnd, &outPid);
    if (outPid == 0) return false;

    if (outPid == GetCurrentProcessId()) {
        if (outClass != L"Ada.Surface" || (style & WS_CAPTION) != WS_CAPTION) {
            return false;
        }
    }

    outTitle = get_window_title(hwnd);
    if (outTitle.empty()) return false;

    return true;
}

struct WindowIdentity {
    std::wstring id;
    std::wstring aumid;
    std::wstring exePath;
    bool isUwpHostFallback = false;
};

WindowIdentity resolve_window_identity(HWND hwnd, std::wstring_view cls, DWORD hostPid) {
    WindowIdentity ident;
    ident.aumid = get_window_aumid(hwnd);

    DWORD realPid = hostPid;
    bool foundCoreChild = false;
    if (cls == L"ApplicationFrameWindow") {
        CoreWindowSearch search{ hostPid, 0 };
        EnumChildWindows(hwnd, &find_core_window_proc, reinterpret_cast<LPARAM>(&search));
        if (search.childPid != 0 && search.childPid != hostPid) {
            realPid = search.childPid;
            foundCoreChild = true;
        } else {
            // Minimised / suspended UWP apps: the CoreWindow is detached from its frame and lives
            // as a hidden top-level window with the same title.
            struct TopSearch { std::wstring title; DWORD hostPid; DWORD pid; } ts{get_window_title(hwnd), hostPid, 0};
            if (!ts.title.empty()) {
                EnumWindows(
                    [](HWND h, LPARAM lp) -> BOOL {
                        auto* s = reinterpret_cast<TopSearch*>(lp);
                        wchar_t c[64] = {};
                        GetClassNameW(h, c, 64);
                        if (wcscmp(c, L"Windows.UI.Core.CoreWindow") != 0) return TRUE;
                        if (get_window_title(h) != s->title) return TRUE;
                        DWORD p = 0;
                        GetWindowThreadProcessId(h, &p);
                        if (p && p != s->hostPid) {
                            s->pid = p;
                            return FALSE;
                        }
                        return TRUE;
                    },
                    reinterpret_cast<LPARAM>(&ts));
            }
            if (ts.pid) {
                realPid = ts.pid;
                foundCoreChild = true;
            }
        }
    }

    UniqueHandle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, realPid));
    std::wstring pkgAumid;
    if (proc) {
        pkgAumid = get_process_aumid(proc.get());
        if (ident.aumid.empty() && !pkgAumid.empty()) {
            ident.aumid = pkgAumid;
        }
        if (pkgAumid.empty()) {
            ident.exePath = get_process_exe_path(proc.get());
        }
    }

    if (cls == L"CabinetWClass" && !ident.exePath.empty() &&
        iequals(file_name_of(ident.exePath), L"explorer.exe")) {
        ident.aumid = L"Microsoft.Windows.Explorer";
    }

    if (cls == L"ApplicationFrameWindow" && ident.aumid.empty() && !foundCoreChild) {
        ident.isUwpHostFallback = true;
    }

    ident.id = !ident.aumid.empty() ? to_lower(ident.aumid) : to_lower(ident.exePath);
    if (ident.aumid.empty() && iequals(file_name_of(ident.exePath), L"ApplicationFrameHost.exe")) {
        // The generic UWP host is not an app: never group unrelated apps under it.
        wchar_t buf[32];
        swprintf_s(buf, L"afh:%p", static_cast<void*>(hwnd));
        ident.id = buf;
        ident.exePath.clear();
        ident.isUwpHostFallback = true;
    }
    return ident;
}

// -----------------------------------------------------------------------------
// Pin persistence (UTF-8 JSON in %APPDATA%\Ada\dock.json)
// -----------------------------------------------------------------------------

struct PinRecord {
    std::wstring id;
    std::wstring name;
    std::wstring exePath;
    std::wstring aumid;
    std::wstring launchPath;
};

std::wstring dock_json_path() {
    std::wstring dir = ada::app_data_dir();
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    dir += L"dock.json";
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

std::string serialize_pins_json(const std::vector<PinRecord>& pins) {
    if (pins.empty()) {
        return "[]\n";
    }
    std::wstring out;
    out.reserve(pins.size() * 256 + 16);
    out += L"[\n";
    for (size_t i = 0; i < pins.size(); ++i) {
        const auto& p = pins[i];
        out += L"  {\n";
        out += L"    \"id\": ";         append_json_string(out, p.id);         out += L",\n";
        out += L"    \"name\": ";       append_json_string(out, p.name);       out += L",\n";
        out += L"    \"exePath\": ";    append_json_string(out, p.exePath);    out += L",\n";
        out += L"    \"aumid\": ";      append_json_string(out, p.aumid);      out += L",\n";
        out += L"    \"launchPath\": "; append_json_string(out, p.launchPath); out += L"\n";
        out += (i + 1 < pins.size()) ? L"  },\n" : L"  }\n";
    }
    out += L"]\n";
    return wide_to_utf8(out);
}

class JsonReader {
public:
    explicit JsonReader(std::wstring_view src) : s_(src) {
        if (!s_.empty() && s_[0] == L'\xFEFF') {
            pos_ = 1;
        }
    }

    bool parse_pins(std::vector<PinRecord>& out) {
        skip_ws();
        if (pos_ >= s_.size()) return false;
        if (s_[pos_] == L'[') {
            return parse_pin_array(out);
        }
        if (s_[pos_] == L'{') {
            ++pos_;
            skip_ws();
            if (consume(L'}')) return true;
            for (;;) {
                std::wstring key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (!consume(L':')) return false;
                skip_ws();
                if (key == L"pins" && pos_ < s_.size() && s_[pos_] == L'[') {
                    if (!parse_pin_array(out)) return false;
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
        return false;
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
            if (s_[pos_] == L'-') ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < L'0' || s_[pos_] > L'9') return false;
            while (pos_ < s_.size() && s_[pos_] >= L'0' && s_[pos_] <= L'9') ++pos_;
            if (pos_ < s_.size() && s_[pos_] == L'.') {
                ++pos_;
                while (pos_ < s_.size() && s_[pos_] >= L'0' && s_[pos_] <= L'9') ++pos_;
            }
            if (pos_ < s_.size() && (s_[pos_] == L'e' || s_[pos_] == L'E')) {
                ++pos_;
                if (pos_ < s_.size() && (s_[pos_] == L'+' || s_[pos_] == L'-')) ++pos_;
                while (pos_ < s_.size() && s_[pos_] >= L'0' && s_[pos_] <= L'9') ++pos_;
            }
            return true;
        }
        return false;
    }

    bool parse_pin_object(PinRecord& rec) {
        if (!consume(L'{')) return false;
        skip_ws();
        if (consume(L'}')) return true;
        for (;;) {
            std::wstring key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (!consume(L':')) return false;
            skip_ws();

            auto read_opt_string = [&](std::wstring& target) -> bool {
                if (pos_ < s_.size() && s_[pos_] == L'"') {
                    return parse_string(target);
                }
                if (s_.substr(pos_).starts_with(L"null")) {
                    pos_ += 4;
                    target.clear();
                    return true;
                }
                return skip_value(0);
            };

            if (key == L"id") {
                if (!read_opt_string(rec.id)) return false;
            } else if (key == L"name") {
                if (!read_opt_string(rec.name)) return false;
            } else if (key == L"exePath") {
                if (!read_opt_string(rec.exePath)) return false;
            } else if (key == L"aumid") {
                if (!read_opt_string(rec.aumid)) return false;
            } else if (key == L"launchPath") {
                if (!read_opt_string(rec.launchPath)) return false;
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

    bool parse_pin_array(std::vector<PinRecord>& out) {
        if (!consume(L'[')) return false;
        skip_ws();
        if (consume(L']')) return true;
        for (;;) {
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == L'{') {
                PinRecord rec;
                if (!parse_pin_object(rec)) return false;
                out.push_back(std::move(rec));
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
        ADA_LOG(L"Apps: CreateFileW(read) failed for '%s' (err=%lu)", path.c_str(), err);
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
            ADA_LOG(L"Apps: ReadFile failed for '%s' (err=%lu)", path.c_str(), GetLastError());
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
        ADA_LOG(L"Apps: CreateFileW(write) failed for '%s' (err=%lu)", tmpPath.c_str(), GetLastError());
        return false;
    }
    UniqueHandle file(h);

    size_t offset = 0;
    while (offset < utf8.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(utf8.size() - offset, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(file.get(), utf8.data() + offset, chunk, &written, nullptr) || written == 0) {
            ADA_LOG(L"Apps: WriteFile failed for '%s' (err=%lu)", tmpPath.c_str(), GetLastError());
            file.reset();
            DeleteFileW(tmpPath.c_str());
            return false;
        }
        offset += written;
    }
    file.reset();

    if (!MoveFileExW(tmpPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ADA_LOG(L"Apps: MoveFileExW failed '%s' -> '%s' (err=%lu)",
                tmpPath.c_str(), path.c_str(), GetLastError());
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

std::vector<PinRecord> import_taskbar_pins() {
    std::vector<PinRecord> pins;

    PWSTR roamingRaw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roamingRaw)) &&
        roamingRaw != nullptr) {
        std::wstring folder(roamingRaw);
        CoTaskMemFree(roamingRaw);
        folder += L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar";

        std::vector<std::wstring> lnkNames;
        const std::wstring pattern = folder + L"\\*.lnk";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                    lnkNames.emplace_back(fd.cFileName);
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }

        std::sort(lnkNames.begin(), lnkNames.end(),
                  [](const std::wstring& a, const std::wstring& b) {
                      return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()),
                                                  b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_LESS_THAN;
                  });

        for (const auto& fileName : lnkNames) {
            const std::wstring lnkPath = folder + L"\\" + fileName;

            ComPtr<IShellLinkW> link;
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&link))) || !link) {
                continue;
            }
            ComPtr<IPersistFile> persist;
            if (FAILED(link.As(&persist)) || !persist) {
                continue;
            }
            if (FAILED(persist->Load(lnkPath.c_str(), STGM_READ))) {
                continue;
            }

            std::wstring exePath;
            wchar_t targetBuf[MAX_PATH * 4] = {};
            const HRESULT hrPath = link->GetPath(targetBuf, static_cast<int>(std::size(targetBuf)), nullptr, 0);
            if (hrPath == S_OK && targetBuf[0] != L'\0') {
                exePath = expand_env_strings(targetBuf);
            }

            std::wstring aumid;
            ComPtr<IPropertyStore> store;
            if (SUCCEEDED(link.As(&store)) && store) {
                aumid = read_aumid_from_store(store.Get());
            }

            if (aumid.empty() && !exePath.empty() &&
                iequals(file_name_of(exePath), L"explorer.exe")) {
                aumid = L"Microsoft.Windows.Explorer";
            }

            std::wstring id = !aumid.empty() ? to_lower(aumid) : to_lower(exePath);
            if (id.empty()) {
                continue;
            }

            const bool duplicate = std::any_of(pins.begin(), pins.end(),
                                               [&](const PinRecord& p) { return p.id == id; });
            if (duplicate) {
                continue;
            }

            std::wstring name = resolve_display_name_uncached(aumid, exePath);
            if (name.empty()) {
                name = file_stem_of(fileName);
            }

            PinRecord rec;
            rec.id = std::move(id);
            rec.name = std::move(name);
            rec.exePath = std::move(exePath);
            rec.aumid = std::move(aumid);
            rec.launchPath = lnkPath;
            pins.push_back(std::move(rec));
        }
    }

    if (pins.empty()) {
        PinRecord explorer;
        explorer.aumid = L"Microsoft.Windows.Explorer";
        explorer.id = L"microsoft.windows.explorer";
        explorer.launchPath = L"explorer.exe";
        explorer.name = resolve_display_name_uncached(explorer.aumid, L"");
        if (explorer.name.empty()) {
            explorer.name = L"File Explorer";
        }
        pins.push_back(std::move(explorer));
    }

    return pins;
}

// -----------------------------------------------------------------------------
// WIC icon loading (runs on background MTA thread)
// -----------------------------------------------------------------------------

HICON query_window_icon_copy(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return nullptr;

    HICON raw = nullptr;
    DWORD_PTR res = 0;
    if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 100, &res) && res != 0) {
        raw = reinterpret_cast<HICON>(res);
    }
    if (!raw) {
        raw = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
    }
    if (!raw) {
        if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 100, &res) && res != 0) {
            raw = reinterpret_cast<HICON>(res);
        }
    }
    if (!raw) {
        raw = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
    }
    return raw ? CopyIcon(raw) : nullptr;
}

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

// Packaged (Store) apps: the shell hands out the small plated tile logo. Like the taskbar, use the
// "altform-unplated" asset from the package instead (transparent, full size).
ComPtr<IWICBitmapSource> load_packaged_logo(IWICImagingFactory* wic, const std::wstring& aumid) {
    if (!wic || aumid.find(L'!') == std::wstring::npos) return nullptr;
    ComPtr<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + aumid).c_str(), nullptr, IID_PPV_ARGS(&item))) || !item)
        return nullptr;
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
    std::wstring install = get(L"System.AppUserModel.PackageInstallPath");
    std::wstring logo = get(L"System.Tile.SmallLogoPath");
    if (install.empty() || logo.empty()) return nullptr;
    std::wstring full = logo.find(L':') != std::wstring::npos ? logo : install + L"\\" + logo;
    size_t slash = full.find_last_of(L"\\/");
    size_t dot = full.find_last_of(L'.');
    if (slash == std::wstring::npos || dot == std::wstring::npos || dot < slash) return nullptr;
    std::wstring dir = full.substr(0, slash), stem = full.substr(slash + 1, dot - slash - 1);

    // Pick the largest targetsize (<= 256) of the unplated variant.
    std::wstring best;
    int bestScore = -1;
    WIN32_FIND_DATAW fd{};
    HANDLE fh = FindFirstFileW((dir + L"\\" + stem + L"*.png").c_str(), &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            std::wstring lower = to_lower(n);
            if (lower.find(L"altform-unplated") == std::wstring::npos) continue;
            if (lower.find(L"contrast-") != std::wstring::npos) continue;
            int size = 44;
            size_t t = lower.find(L"targetsize-");
            if (t != std::wstring::npos) size = _wtoi(lower.c_str() + t + 11);
            int score = size <= 256 ? size : 256 - (size - 256) / 4;
            if (score > bestScore) {
                bestScore = score;
                best = dir + L"\\" + n;
            }
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    if (best.empty()) return nullptr;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(best.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)))
        return nullptr;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return nullptr;
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (w > 128 || h > 128) {
        ComPtr<IWICBitmapScaler> sc;
        if (SUCCEEDED(wic->CreateBitmapScaler(&sc)) &&
            SUCCEEDED(sc->Initialize(frame.Get(), 128, 128, WICBitmapInterpolationModeHighQualityCubic)))
            return materialise_pbgra(wic, sc.Get());
    }
    return materialise_pbgra(wic, frame.Get());
}

ComPtr<IWICBitmapSource> load_icon_from_parsing_name(IWICImagingFactory* wic, const std::wstring& parsingName) {
    if (!wic || parsingName.empty()) return nullptr;

    ComPtr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(parsingName.c_str(), nullptr, IID_PPV_ARGS(&factory))) || !factory) {
        return nullptr;
    }

    HBITMAP rawBm = nullptr;
    const SIZE sz{ 128, 128 };
    if (FAILED(factory->GetImage(sz, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &rawBm)) || !rawBm) {
        return nullptr;
    }
    UniqueHBitmap hbm(rawBm);

    ComPtr<IWICBitmap> wicBm;
    if (FAILED(wic->CreateBitmapFromHBITMAP(hbm.get(), nullptr, WICBitmapUsePremultipliedAlpha, &wicBm)) || !wicBm) {
        return nullptr;
    }
    return materialise_pbgra(wic, wicBm.Get());
}

ComPtr<IWICBitmapSource> load_icon_from_hicon(IWICImagingFactory* wic, HICON hIcon) {
    if (!wic || !hIcon) return nullptr;

    ComPtr<IWICBitmap> wicBm;
    if (FAILED(wic->CreateBitmapFromHICON(hIcon, &wicBm)) || !wicBm) {
        return nullptr;
    }
    return materialise_pbgra(wic, wicBm.Get());
}

void shell_execute_open(const std::wstring& path) {
    if (path.empty()) return;
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_ASYNCOK;
    sei.lpVerb = L"open";
    sei.lpFile = path.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        ADA_LOG(L"Apps: ShellExecuteExW failed for '%s' (err=%lu)", path.c_str(), GetLastError());
    }
}

struct AliveToken {
    bool alive = true;
};

struct SaveState {
    std::mutex mtx;
    uint64_t lastWrittenSeq = 0;
};

struct IconSlot {
    bool requested = false;
    ComPtr<IWICBitmapSource> bitmap;
};

} // namespace

struct Apps::Impl {
    Apps* owner = nullptr;
    HWND host = nullptr;
    UINT shellHookMsg = 0;
    bool shellHookRegistered = false;
    bool initialized = false;
    bool dirty = false;

    HWINEVENTHOOK hookMinimize = nullptr;
    HWINEVENTHOOK hookCloak = nullptr;

    std::shared_ptr<AliveToken> life = std::make_shared<AliveToken>();
    std::shared_ptr<SaveState> saveState = std::make_shared<SaveState>();
    uint64_t saveSeq = 0;

    std::vector<AppEntry> entries;
    std::unordered_map<std::wstring, std::wstring> nameCache;
    std::unordered_map<std::wstring, IconSlot> icons;
    HWND foregroundHwnd = nullptr;

    static Impl* s_active;

    static void CALLBACK win_event_proc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
        if (!s_active || !s_active->initialized || !hwnd || idObject != OBJID_WINDOW) {
            return;
        }
        try {
            s_active->refresh_window(hwnd, false);
        } catch (const winrt::hresult_error& ex) {
            ADA_LOG(L"Apps: WinEvent hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
        } catch (const std::exception& ex) {
            ADA_LOG(L"Apps: WinEvent exception: %hs", ex.what());
        } catch (...) {
            ADA_LOG(L"Apps: WinEvent unknown exception");
        }
    }

    static BOOL CALLBACK enum_windows_proc(HWND hwnd, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(lp);
        if (self) {
            self->refresh_window(hwnd, true);
        }
        return TRUE;
    }

    void schedule_notify() {
        if (dirty || !initialized) return;
        dirty = true;
        std::weak_ptr<AliveToken> weak = life;
        Impl* self = this;
        ada::ui_post([weak, self]() {
            auto tok = weak.lock();
            if (!tok || !tok->alive) return;
            self->dirty = false;
            if (self->owner && self->owner->on_changed) {
                try {
                    self->owner->on_changed();
                } catch (const winrt::hresult_error& ex) {
                    ADA_LOG(L"Apps: on_changed hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
                } catch (const std::exception& ex) {
                    ADA_LOG(L"Apps: on_changed exception: %hs", ex.what());
                } catch (...) {
                    ADA_LOG(L"Apps: on_changed unknown exception");
                }
            }
        });
    }

    std::wstring cached_display_name(const std::wstring& id,
                                     const std::wstring& aumid,
                                     const std::wstring& exePath) {
        auto it = nameCache.find(id);
        if (it != nameCache.end() && !it->second.empty()) {
            return it->second;
        }
        std::wstring name = resolve_display_name_uncached(aumid, exePath);
        if (!name.empty()) {
            nameCache[id] = name;
        }
        return name;
    }

    int pinned_count() const {
        int count = 0;
        for (const auto& e : entries) {
            if (!e.pinned) break;
            ++count;
        }
        return count;
    }

    std::optional<size_t> find_entry_by_id(const std::wstring& appId) const {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].id == appId) return i;
        }
        for (size_t i = 0; i < entries.size(); ++i) {
            if (iequals(entries[i].id, appId)) return i;
        }
        return std::nullopt;
    }

    std::optional<std::pair<size_t, size_t>> find_window(HWND hwnd) const {
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& wins = entries[i].windows;
            for (size_t j = 0; j < wins.size(); ++j) {
                if (wins[j].hwnd == hwnd) {
                    return std::make_pair(i, j);
                }
            }
        }
        return std::nullopt;
    }

    std::optional<size_t> find_matching_entry(const WindowIdentity& ident) const {
        auto search_range = [&](bool pinnedOnly) -> std::optional<size_t> {
            if (!ident.aumid.empty()) {
                for (size_t i = 0; i < entries.size(); ++i) {
                    if (entries[i].pinned != pinnedOnly) continue;
                    if (!entries[i].aumid.empty() && iequals(entries[i].aumid, ident.aumid)) {
                        return i;
                    }
                }
            }
            if (!ident.exePath.empty()) {
                for (size_t i = 0; i < entries.size(); ++i) {
                    if (entries[i].pinned != pinnedOnly) continue;
                    if (!entries[i].exePath.empty() && iequals(entries[i].exePath, ident.exePath)) {
                        return i;
                    }
                }
            }
            for (size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].pinned != pinnedOnly) continue;
                if (entries[i].id == ident.id) {
                    return i;
                }
            }
            return std::nullopt;
        };

        if (auto idx = search_range(true)) return idx;
        return search_range(false);
    }

    size_t ensure_entry(const WindowIdentity& ident) {
        if (auto existing = find_matching_entry(ident)) {
            return *existing;
        }
        AppEntry e;
        e.id = ident.id;
        e.aumid = ident.aumid;
        e.exePath = ident.exePath;
        e.name = cached_display_name(ident.id, ident.aumid, ident.exePath);
        e.pinned = false;
        auto iconIt = icons.find(e.id);
        if (iconIt != icons.end() && iconIt->second.bitmap) {
            e.iconVersion = 1;
        }
        entries.push_back(std::move(e));
        return entries.size() - 1;
    }

    bool remove_window_internal(HWND hwnd) {
        auto loc = find_window(hwnd);
        if (!loc) return false;

        const size_t entryIdx = loc->first;
        const size_t winIdx = loc->second;
        auto& entry = entries[entryIdx];
        entry.windows.erase(entry.windows.begin() + static_cast<ptrdiff_t>(winIdx));

        if (foregroundHwnd == hwnd) {
            foregroundHwnd = nullptr;
        }

        if (!entry.pinned && entry.windows.empty()) {
            entries.erase(entries.begin() + static_cast<ptrdiff_t>(entryIdx));
        } else {
            recompute_entry_aggregates(entry);
        }
        return true;
    }

    void remove_window(HWND hwnd) {
        if (!hwnd) return;
        if (remove_window_internal(hwnd)) {
            schedule_notify();
        }
    }

    void refresh_window(HWND hwnd, bool initialEnum) {
        if (!hwnd) return;

        std::wstring cls;
        std::wstring title;
        DWORD pid = 0;
        if (!is_eligible_window(hwnd, cls, title, pid)) {
            if (!initialEnum && remove_window_internal(hwnd)) {
                schedule_notify();
            }
            return;
        }

        const bool minimized = IsIconic(hwnd) != FALSE;
        const int badge = parse_title_badge(title);

        if (auto loc = find_window(hwnd)) {
            const size_t entryIdx = loc->first;
            const size_t winIdx = loc->second;

            // If a UWP window initially registered under ApplicationFrameHost before its CoreWindow
            // appeared, re-resolve identity now that events are arriving for it.
            if (cls == L"ApplicationFrameWindow" && entries[entryIdx].aumid.empty()) {
                WindowIdentity ident = resolve_window_identity(hwnd, cls, pid);
                if (!ident.id.empty() && !ident.aumid.empty() && ident.id != entries[entryIdx].id) {
                    const bool wasFlashing = entries[entryIdx].windows[winIdx].flashing;
                    const bool wasFg = (foregroundHwnd == hwnd);
                    remove_window_internal(hwnd);

                    const size_t targetIdx = ensure_entry(ident);
                    AppWindow w;
                    w.hwnd = hwnd;
                    w.title = std::move(title);
                    w.minimized = minimized;
                    w.flashing = wasFlashing;
                    w.titleBadge = badge;
                    if (wasFg) {
                        entries[targetIdx].windows.insert(entries[targetIdx].windows.begin(), std::move(w));
                        foregroundHwnd = hwnd;
                    } else {
                        entries[targetIdx].windows.push_back(std::move(w));
                    }
                    recompute_entry_aggregates(entries[targetIdx]);
                    if (!initialEnum) schedule_notify();
                    return;
                }
            }

            auto& entry = entries[entryIdx];
            auto& win = entry.windows[winIdx];
            bool changed = false;
            if (win.title != title) {
                win.title = std::move(title);
                changed = true;
            }
            if (win.minimized != minimized) {
                win.minimized = minimized;
                changed = true;
            }
            if (win.titleBadge != badge) {
                win.titleBadge = badge;
                changed = true;
            }
            if (changed) {
                recompute_entry_aggregates(entry);
                if (!initialEnum) schedule_notify();
            }
            return;
        }

        WindowIdentity ident = resolve_window_identity(hwnd, cls, pid);
        if (ident.id.empty()) return;

        const size_t targetIdx = ensure_entry(ident);
        auto& entry = entries[targetIdx];

        AppWindow win;
        win.hwnd = hwnd;
        win.title = std::move(title);
        win.minimized = minimized;
        win.flashing = false;
        win.titleBadge = badge;

        if (initialEnum) {
            // EnumWindows visits windows top-to-bottom in Z-order (most recent first).
            entry.windows.push_back(std::move(win));
        } else if (GetForegroundWindow() == hwnd) {
            entry.windows.insert(entry.windows.begin(), std::move(win));
            foregroundHwnd = hwnd;
        } else {
            entry.windows.push_back(std::move(win));
        }

        recompute_entry_aggregates(entry);
        if (!initialEnum) {
            schedule_notify();
        }
    }

    void handle_activated(HWND hwnd) {
        if (!hwnd) return;
        refresh_window(hwnd, false);

        auto loc = find_window(hwnd);
        if (!loc) return;

        auto& entry = entries[loc->first];
        auto& wins = entry.windows;
        bool changed = false;

        if (wins[loc->second].flashing) {
            wins[loc->second].flashing = false;
            changed = true;
        }
        if (loc->second != 0) {
            std::rotate(wins.begin(),
                        wins.begin() + static_cast<ptrdiff_t>(loc->second),
                        wins.begin() + static_cast<ptrdiff_t>(loc->second) + 1);
            changed = true;
        }
        if (foregroundHwnd != hwnd) {
            foregroundHwnd = hwnd;
            changed = true;
        }
        if (changed) {
            recompute_entry_aggregates(entry);
            schedule_notify();
        }
    }

    void handle_flash(HWND hwnd) {
        if (!hwnd) return;
        refresh_window(hwnd, false);

        auto loc = find_window(hwnd);
        if (!loc) return;

        auto& entry = entries[loc->first];
        auto& win = entry.windows[loc->second];
        if (!win.flashing) {
            win.flashing = true;
            recompute_entry_aggregates(entry);
            schedule_notify();
        }
    }

    void save_pins_async() {
        std::vector<PinRecord> snapshot;
        for (const auto& e : entries) {
            if (!e.pinned) break;
            PinRecord rec;
            rec.id = e.id;
            rec.name = e.name;
            rec.exePath = e.exePath;
            rec.aumid = e.aumid;
            rec.launchPath = e.launchPath;
            snapshot.push_back(std::move(rec));
        }

        const uint64_t seq = ++saveSeq;
        const std::wstring path = dock_json_path();
        auto state = saveState;

        ada::bg_run([seq, path, state, snapshot = std::move(snapshot)]() {
            try {
                const std::string utf8 = serialize_pins_json(snapshot);
                std::lock_guard<std::mutex> lock(state->mtx);
                if (seq < state->lastWrittenSeq) {
                    return;
                }
                if (write_utf8_file_atomic(path, utf8)) {
                    state->lastWrittenSeq = seq;
                }
            } catch (const std::exception& ex) {
                ADA_LOG(L"Apps: save_pins_async exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Apps: save_pins_async unknown exception");
            }
        });
    }

    void load_pins() {
        const std::wstring path = dock_json_path();
        std::string rawBytes;
        const ReadFileResult res = read_file_bytes(path, rawBytes);

        std::vector<PinRecord> loaded;
        bool shouldSave = false;

        if (res == ReadFileResult::NotFound) {
            loaded = import_taskbar_pins();
            shouldSave = true;
        } else if (res == ReadFileResult::Ok) {
            const std::wstring text = utf8_to_wide(rawBytes);
            JsonReader reader(text);
            if (!reader.parse_pins(loaded)) {
                ADA_LOG(L"Apps: failed to parse '%s'; starting with empty pin list", path.c_str());
                loaded.clear();
            }
        }

        for (auto& rec : loaded) {
            rec.id = to_lower(rec.id);
            if (rec.id.empty()) {
                rec.id = !rec.aumid.empty() ? to_lower(rec.aumid) : to_lower(rec.exePath);
            }
            if (rec.id.empty()) continue;

            if (find_entry_by_id(rec.id).has_value()) {
                continue;
            }

            if (rec.name.empty()) {
                rec.name = cached_display_name(rec.id, rec.aumid, rec.exePath);
                if (rec.name.empty() && !rec.launchPath.empty()) {
                    rec.name = file_stem_of(rec.launchPath);
                }
            } else {
                nameCache[rec.id] = rec.name;
            }

            AppEntry entry;
            entry.id = std::move(rec.id);
            entry.name = std::move(rec.name);
            entry.exePath = std::move(rec.exePath);
            entry.aumid = std::move(rec.aumid);
            entry.launchPath = std::move(rec.launchPath);
            entry.pinned = true;
            entries.push_back(std::move(entry));
        }

        if (shouldSave) {
            save_pins_async();
        }
    }

    void enumerate_initial_windows() {
        EnumWindows(&enum_windows_proc, reinterpret_cast<LPARAM>(this));

        HWND fg = GetForegroundWindow();
        if (fg) {
            if (auto loc = find_window(fg)) {
                auto& wins = entries[loc->first].windows;
                if (loc->second != 0) {
                    std::rotate(wins.begin(),
                                wins.begin() + static_cast<ptrdiff_t>(loc->second),
                                wins.begin() + static_cast<ptrdiff_t>(loc->second) + 1);
                }
                foregroundHwnd = fg;
            }
        }
    }
};

Apps::Impl* Apps::Impl::s_active = nullptr;

Apps::Apps() : d(std::make_unique<Impl>()) {
    d->owner = this;
}

Apps::~Apps() {
    try {
        shutdown();
    } catch (...) {
    }
}

bool Apps::init(HWND host) {
    try {
        if (d->initialized) {
            shutdown();
        }
        if (!host || !IsWindow(host)) {
            ADA_LOG(L"Apps::init: invalid host window");
            return false;
        }

        d->life = std::make_shared<AliveToken>();
        d->host = host;
        d->shellHookMsg = RegisterWindowMessageW(L"SHELLHOOK");
        if (d->shellHookMsg == 0) {
            ADA_LOG(L"Apps::init: RegisterWindowMessageW(SHELLHOOK) failed (err=%lu)", GetLastError());
            shutdown();
            return false;
        }

        if (!RegisterShellHookWindow(host)) {
            ADA_LOG(L"Apps::init: RegisterShellHookWindow failed (err=%lu)", GetLastError());
            shutdown();
            return false;
        }
        d->shellHookRegistered = true;

        Impl::s_active = d.get();

        d->hookMinimize = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND,
                                          nullptr, &Impl::win_event_proc, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (!d->hookMinimize) {
            ADA_LOG(L"Apps::init: SetWinEventHook(MINIMIZE) failed (err=%lu)", GetLastError());
        }

        d->hookCloak = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED,
                                       nullptr, &Impl::win_event_proc, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (!d->hookCloak) {
            ADA_LOG(L"Apps::init: SetWinEventHook(CLOAKED) failed (err=%lu)", GetLastError());
        }

        d->initialized = true;
        d->load_pins();
        d->enumerate_initial_windows();
        d->schedule_notify();
        return true;
    } catch (const winrt::hresult_error& ex) {
        ADA_LOG(L"Apps::init hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
        shutdown();
        return false;
    } catch (const std::exception& ex) {
        ADA_LOG(L"Apps::init exception: %hs", ex.what());
        shutdown();
        return false;
    } catch (...) {
        ADA_LOG(L"Apps::init unknown exception");
        shutdown();
        return false;
    }
}

void Apps::shutdown() {
    if (!d) return;

    if (d->life) {
        d->life->alive = false;
    }
    d->initialized = false;
    d->dirty = false;

    if (d->hookMinimize) {
        UnhookWinEvent(d->hookMinimize);
        d->hookMinimize = nullptr;
    }
    if (d->hookCloak) {
        UnhookWinEvent(d->hookCloak);
        d->hookCloak = nullptr;
    }
    if (d->shellHookRegistered && d->host) {
        DeregisterShellHookWindow(d->host);
        d->shellHookRegistered = false;
    }
    if (Impl::s_active == d.get()) {
        Impl::s_active = nullptr;
    }

    d->host = nullptr;
    d->shellHookMsg = 0;
    d->foregroundHwnd = nullptr;
    d->entries.clear();
    d->icons.clear();
    d->nameCache.clear();
}

bool Apps::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (!d->initialized || d->shellHookMsg == 0 || msg != d->shellHookMsg) {
        return false;
    }

    try {
        HWND hwnd = reinterpret_cast<HWND>(lp);
        if (wp == HSHELL_FLASH) {
            d->handle_flash(hwnd);
        } else {
            switch (wp & 0x7FFFu) {
            case HSHELL_WINDOWCREATED:
                d->refresh_window(hwnd, false);
                break;
            case HSHELL_WINDOWDESTROYED:
                d->remove_window(hwnd);
                break;
            case HSHELL_WINDOWACTIVATED:
                d->handle_activated(hwnd);
                break;
            case HSHELL_REDRAW:
                d->refresh_window(hwnd, false);
                break;
            default:
                break;
            }
        }
    } catch (const winrt::hresult_error& ex) {
        ADA_LOG(L"Apps::handle_message hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
    } catch (const std::exception& ex) {
        ADA_LOG(L"Apps::handle_message exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Apps::handle_message unknown exception");
    }
    return true;
}

const std::vector<AppEntry>& Apps::apps() const {
    return d->entries;
}

const AppEntry* Apps::find(const std::wstring& id) const {
    if (auto idx = d->find_entry_by_id(id)) {
        return &d->entries[*idx];
    }
    return nullptr;
}

HWND Apps::foreground_app_window() const {
    return d->foregroundHwnd;
}

ComPtr<IWICBitmapSource> Apps::icon(const std::wstring& appId) {
    try {
        const std::wstring key = to_lower(appId);
        if (key.empty()) return nullptr;

        auto it = d->icons.find(key);
        if (it != d->icons.end()) {
            if (it->second.bitmap) return it->second.bitmap;
            if (it->second.requested) return nullptr;
        }

        auto entryIdx = d->find_entry_by_id(key);
        if (!entryIdx) return nullptr;

        const AppEntry& entry = d->entries[*entryIdx];
        const std::wstring canonicalId = entry.id;
        auto& slot = d->icons[canonicalId];
        if (slot.bitmap) return slot.bitmap;
        if (slot.requested) return nullptr;
        slot.requested = true;

        // Capture HICON copy on the UI thread (SMTO_ABORTIFHUNG, 100 ms) before going off-thread.
        HICON fallbackIcon = nullptr;
        for (const auto& w : entry.windows) {
            fallbackIcon = query_window_icon_copy(w.hwnd);
            if (fallbackIcon) break;
        }

        const std::wstring aumid = entry.aumid;
        const std::wstring launchPath = entry.launchPath;
        const std::wstring exePath = entry.exePath;
        std::weak_ptr<AliveToken> weak = d->life;
        Impl* impl = d.get();

        ada::bg_run([weak, impl, canonicalId, aumid, launchPath, exePath, fallbackIcon]() {
            UniqueIcon ownedIcon(fallbackIcon);
            try {
                ComPtr<IWICImagingFactory> wic;
                if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                            IID_PPV_ARGS(&wic))) || !wic) {
                    return;
                }

                ComPtr<IWICBitmapSource> bmp;
                if (!aumid.empty()) {
                    bmp = load_packaged_logo(wic.Get(), aumid);
                    if (!bmp) bmp = load_icon_from_parsing_name(wic.Get(), L"shell:AppsFolder\\" + aumid);
                }
                if (!bmp && ends_with_ci(launchPath, L".lnk")) {
                    bmp = load_icon_from_parsing_name(wic.Get(), launchPath);
                }
                if (!bmp && !exePath.empty()) {
                    bmp = load_icon_from_parsing_name(wic.Get(), exePath);
                }
                if (!bmp && ownedIcon) {
                    bmp = load_icon_from_hicon(wic.Get(), ownedIcon.get());
                }

                if (!bmp) return;

                ada::ui_post([weak, impl, canonicalId, bmp = std::move(bmp)]() mutable {
                    auto tok = weak.lock();
                    if (!tok || !tok->alive) return;
                    impl->icons[canonicalId].bitmap = std::move(bmp);
                    if (auto idx = impl->find_entry_by_id(canonicalId)) {
                        ++impl->entries[*idx].iconVersion;
                    }
                    impl->schedule_notify();
                });
            } catch (const winrt::hresult_error& ex) {
                ADA_LOG(L"Apps::icon worker hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
            } catch (const std::exception& ex) {
                ADA_LOG(L"Apps::icon worker exception: %hs", ex.what());
            } catch (...) {
                ADA_LOG(L"Apps::icon worker unknown exception");
            }
        });
    } catch (const std::exception& ex) {
        ADA_LOG(L"Apps::icon exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Apps::icon unknown exception");
    }
    return nullptr;
}

void Apps::activate(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;

    if (IsIconic(hwnd)) {
        ShowWindowAsync(hwnd, SW_RESTORE);
    }

    AllowSetForegroundWindow(ASFW_ANY);
    if (SetForegroundWindow(hwnd)) {
        return;
    }

    HWND fg = GetForegroundWindow();
    const DWORD curTid = GetCurrentThreadId();
    const DWORD fgTid = (fg && !IsHungAppWindow(fg)) ? GetWindowThreadProcessId(fg, nullptr) : 0;

    bool attachedFg = false;
    if (fgTid != 0 && fgTid != curTid) {
        attachedFg = AttachThreadInput(curTid, fgTid, TRUE) != FALSE;
    }

    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);

    if (attachedFg) {
        AttachThreadInput(curTid, fgTid, FALSE);
    }
}

void Apps::minimize(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    ShowWindowAsync(hwnd, SW_MINIMIZE);
}

void Apps::close(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    // Apps with unsaved work answer WM_CLOSE with a "Save changes?" dialog. That dialog is owned by the
    // window, so bring the window forward first (restoring it if minimised), close it the same way the
    // caption X does, then make sure the dialog that may have appeared is in front and focused.
    PostMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
    std::weak_ptr<AliveToken> weak = d->life;
    ada::bg_run([hwnd, weak]() {
        bool raised = false;
        for (int i = 0; i < 12; ++i) {
            Sleep(i == 0 ? 180 : 120);
            if (!IsWindow(hwnd)) return;
            if (!raised) {
                // Still alive: it is asking something. Owned dialogs stay hidden while the owner is
                // minimised, so restore + raise the window itself first.
                raised = true;
                ada::ui_post([hwnd, weak]() {
                    auto tok = weak.lock();
                    if (!tok || !tok->alive || !IsWindow(hwnd)) return;
                    if (IsIconic(hwnd)) ShowWindowAsync(hwnd, SW_RESTORE);
                    AllowSetForegroundWindow(ASFW_ANY);
                    SetForegroundWindow(hwnd);
                });
                continue;
            }
            HWND pop = GetLastActivePopup(hwnd);
            if (pop && pop != hwnd && IsWindowVisible(pop)) {
                ada::ui_post([pop]() {
                    if (!IsWindow(pop)) return;
                    AllowSetForegroundWindow(ASFW_ANY);
                    if (!SetForegroundWindow(pop)) {
                        HWND fg = GetForegroundWindow();
                        DWORD cur = GetCurrentThreadId();
                        DWORD fgt = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
                        bool att = fgt && fgt != cur && AttachThreadInput(cur, fgt, TRUE);
                        SetForegroundWindow(pop);
                        BringWindowToTop(pop);
                        if (att) AttachThreadInput(cur, fgt, FALSE);
                    }
                    FlashWindow(pop, TRUE);
                });
                return;
            }
        }
    });
}

void Apps::launch(const AppEntry& app) {
    try {
        if (!app.launchPath.empty()) {
            shell_execute_open(app.launchPath);
            return;
        }
        if (!app.aumid.empty()) {
            std::wstring aumid = app.aumid;
            ada::bg_run([aumid = std::move(aumid)]() {
                try {
                    ComPtr<IApplicationActivationManager> mgr;
                    HRESULT hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr,
                                                  CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&mgr));
                    if (FAILED(hr) || !mgr) {
                        hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr,
                                              CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
                                              IID_PPV_ARGS(&mgr));
                    }
                    if (FAILED(hr) || !mgr) {
                        ADA_LOG(L"Apps::launch: CoCreateInstance(ApplicationActivationManager) failed: 0x%08X",
                                static_cast<unsigned>(hr));
                        return;
                    }
                    CoAllowSetForegroundWindow(mgr.Get(), nullptr);
                    DWORD pid = 0;
                    hr = mgr->ActivateApplication(aumid.c_str(), nullptr, AO_NONE, &pid);
                    if (FAILED(hr)) {
                        ADA_LOG(L"Apps::launch: ActivateApplication('%s') failed: 0x%08X",
                                aumid.c_str(), static_cast<unsigned>(hr));
                    }
                } catch (const winrt::hresult_error& ex) {
                    ADA_LOG(L"Apps::launch worker hresult_error: 0x%08X", static_cast<unsigned>(ex.code().value));
                } catch (const std::exception& ex) {
                    ADA_LOG(L"Apps::launch worker exception: %hs", ex.what());
                } catch (...) {
                    ADA_LOG(L"Apps::launch worker unknown exception");
                }
            });
            return;
        }
        if (!app.exePath.empty()) {
            shell_execute_open(app.exePath);
        }
    } catch (const std::exception& ex) {
        ADA_LOG(L"Apps::launch exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Apps::launch unknown exception");
    }
}

void Apps::set_pinned(const std::wstring& appId, bool pinned) {
    try {
        auto idxOpt = d->find_entry_by_id(appId);
        if (!idxOpt) return;

        const size_t idx = *idxOpt;
        auto& entries = d->entries;
        if (entries[idx].pinned == pinned) return;

        const size_t pinCount = static_cast<size_t>(d->pinned_count());

        if (pinned) {
            entries[idx].pinned = true;
            if (entries[idx].launchPath.empty() && !entries[idx].exePath.empty()) {
                entries[idx].launchPath = entries[idx].exePath;
            }
            if (idx > pinCount) {
                std::rotate(entries.begin() + static_cast<ptrdiff_t>(pinCount),
                            entries.begin() + static_cast<ptrdiff_t>(idx),
                            entries.begin() + static_cast<ptrdiff_t>(idx) + 1);
            }
        } else {
            entries[idx].pinned = false;
            if (entries[idx].windows.empty()) {
                entries.erase(entries.begin() + static_cast<ptrdiff_t>(idx));
            } else if (idx + 1 < pinCount) {
                std::rotate(entries.begin() + static_cast<ptrdiff_t>(idx),
                            entries.begin() + static_cast<ptrdiff_t>(idx) + 1,
                            entries.begin() + static_cast<ptrdiff_t>(pinCount));
            }
        }

        d->save_pins_async();
        d->schedule_notify();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Apps::set_pinned exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Apps::set_pinned unknown exception");
    }
}

void Apps::move_pinned(const std::wstring& appId, int newIndex) {
    try {
        const int pinCount = d->pinned_count();
        if (pinCount <= 1) return;

        auto idxOpt = d->find_entry_by_id(appId);
        if (!idxOpt) return;

        const int cur = static_cast<int>(*idxOpt);
        if (cur >= pinCount || !d->entries[*idxOpt].pinned) return;

        const int target = std::clamp(newIndex, 0, pinCount - 1);
        if (target == cur) return;

        auto& entries = d->entries;
        if (target < cur) {
            std::rotate(entries.begin() + target,
                        entries.begin() + cur,
                        entries.begin() + cur + 1);
        } else {
            std::rotate(entries.begin() + cur,
                        entries.begin() + cur + 1,
                        entries.begin() + target + 1);
        }

        d->save_pins_async();
        d->schedule_notify();
    } catch (const std::exception& ex) {
        ADA_LOG(L"Apps::move_pinned exception: %hs", ex.what());
    } catch (...) {
        ADA_LOG(L"Apps::move_pinned unknown exception");
    }
}

} // namespace ada::sys
