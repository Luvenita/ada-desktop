#include "pch.h"
#include "features/island/api/lyrics.h"
#include "lib/runtime/log.h"

#include <winhttp.h>
#include <winrt/Windows.Data.Json.h>

#include <cstdio>

#pragma comment(lib, "winhttp.lib")

namespace ada::sys {
namespace {

using winrt::Windows::Data::Json::IJsonValue;
using winrt::Windows::Data::Json::JsonArray;
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValueType;

constexpr wchar_t kUserAgent[] = L"Ada Desktop Shell/1.0 (+https://lrclib.net)";
constexpr wchar_t kHost[] = L"lrclib.net";
constexpr int kTimeoutMs = 6000;
constexpr size_t kMaxResponseBytes = 4 * 1024 * 1024;
constexpr uint64_t kMissTtlTicks = 3ULL * 24ULL * 60ULL * 60ULL * 10'000'000ULL; // 3 days in 100-ns FILETIME units

struct WinHttpHandle {
    HINTERNET h = nullptr;
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) : h(handle) {}
    ~WinHttpHandle() { if (h) WinHttpCloseHandle(h); }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

struct FileHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    FileHandle() = default;
    explicit FileHandle(HANDLE handle) : h(handle) {}
    ~FileHandle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};

std::string to_utf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()),
                                     nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()),
                        out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring from_utf8(std::string_view utf8) {
    if (utf8.size() >= 3 &&
        static_cast<unsigned char>(utf8[0]) == 0xEF &&
        static_cast<unsigned char>(utf8[1]) == 0xBB &&
        static_cast<unsigned char>(utf8[2]) == 0xBF) {
        utf8.remove_prefix(3);
    }
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                     nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                        out.data(), needed);
    return out;
}

std::wstring to_lower_invariant(std::wstring_view ws) {
    if (ws.empty()) return {};
    int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                               ws.data(), static_cast<int>(ws.size()),
                               nullptr, 0, nullptr, nullptr, 0);
    if (needed <= 0) return std::wstring(ws);
    std::wstring out(static_cast<size_t>(needed), L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                  ws.data(), static_cast<int>(ws.size()),
                  out.data(), needed, nullptr, nullptr, 0);
    return out;
}

uint64_t fnv1a_64(std::string_view data) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (unsigned char c : data) {
        h ^= static_cast<uint64_t>(c);
        h *= 0x100000001b3ULL;
    }
    return h;
}

std::wstring url_encode_utf8(std::wstring_view ws) {
    std::string utf8 = to_utf8(ws);
    static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    std::wstring out;
    out.reserve(utf8.size() * 2);
    for (unsigned char c : utf8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<wchar_t>(c));
        } else {
            out.push_back(L'%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::wstring_view trim_ws(std::wstring_view sv) {
    while (!sv.empty() && (sv.front() == L' ' || sv.front() == L'\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == L' ' || sv.back() == L'\t')) sv.remove_suffix(1);
    return sv;
}

bool is_ascii_digit(wchar_t c) { return c >= L'0' && c <= L'9'; }

// Parses mm:ss, mm:ss.x, mm:ss.xx, mm:ss.xxx (also accepts ':' as fractional separator).
bool try_parse_timestamp(std::wstring_view tag, int& outMs) {
    size_t i = 0;
    size_t n = tag.size();

    if (i >= n || !is_ascii_digit(tag[i])) return false;
    int64_t minutes = 0;
    while (i < n && is_ascii_digit(tag[i])) {
        minutes = minutes * 10 + (tag[i] - L'0');
        if (minutes > 100000) return false;
        ++i;
    }

    if (i >= n || tag[i] != L':') return false;
    ++i;

    size_t secStart = i;
    int64_t seconds = 0;
    while (i < n && is_ascii_digit(tag[i])) {
        seconds = seconds * 10 + (tag[i] - L'0');
        ++i;
    }
    size_t secDigits = i - secStart;
    if (secDigits == 0 || secDigits > 2 || seconds >= 60) return false;

    int64_t ms = 0;
    if (i < n) {
        if (tag[i] != L'.' && tag[i] != L':') return false;
        ++i;
        size_t fracStart = i;
        int64_t fracVal = 0;
        size_t fracUsed = 0;
        while (i < n && is_ascii_digit(tag[i])) {
            if (fracUsed < 3) {
                fracVal = fracVal * 10 + (tag[i] - L'0');
                ++fracUsed;
            }
            ++i;
        }
        if (i == fracStart || i != n) return false;
        if (fracUsed == 1) ms = fracVal * 100;
        else if (fracUsed == 2) ms = fracVal * 10;
        else ms = fracVal;
    }

    int64_t total = minutes * 60000 + seconds * 1000 + ms;
    if (total > INT_MAX) return false;
    outMs = static_cast<int>(total);
    return true;
}

bool try_parse_offset(std::wstring_view tag, int& outOffsetMs) {
    static constexpr wchar_t kPrefix[] = L"offset:";
    constexpr size_t kPrefixLen = 7;
    if (tag.size() < kPrefixLen) return false;
    for (size_t i = 0; i < kPrefixLen; ++i) {
        wchar_t c = tag[i];
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        if (c != kPrefix[i]) return false;
    }

    std::wstring_view valStr = trim_ws(tag.substr(kPrefixLen));
    if (valStr.empty()) return false;

    int64_t sign = 1;
    size_t i = 0;
    if (valStr[i] == L'+') {
        ++i;
    } else if (valStr[i] == L'-') {
        sign = -1;
        ++i;
    }

    if (i >= valStr.size() || !is_ascii_digit(valStr[i])) return false;
    int64_t mag = 0;
    while (i < valStr.size() && is_ascii_digit(valStr[i])) {
        mag = mag * 10 + (valStr[i] - L'0');
        if (mag > 3600000) mag = 3600000;
        ++i;
    }
    if (i != valStr.size()) return false;

    outOffsetMs = static_cast<int>(sign * mag);
    return true;
}

Lyrics parse_plain_lyrics(std::wstring_view text) {
    Lyrics out;
    out.synced = false;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find(L'\n', pos);
        std::wstring_view line = (nl == std::wstring_view::npos)
            ? text.substr(pos)
            : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);
        out.lines.push_back(LyricLine{0, std::wstring(line)});
        if (nl == std::wstring_view::npos) break;
        pos = nl + 1;
    }
    // Trim trailing empty lines caused by a terminating newline.
    while (!out.lines.empty() && out.lines.back().text.empty()) {
        out.lines.pop_back();
    }
    return out;
}

void ensure_directory_recursive(const std::wstring& dir) {
    if (dir.empty()) return;
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return;

    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parent = dir.substr(0, slash);
        // Stop before drive root (e.g. "C:")
        if (!(parent.size() == 2 && parent[1] == L':')) {
            ensure_directory_recursive(parent);
        }
    }
    CreateDirectoryW(dir.c_str(), nullptr);
}

std::wstring build_cache_path(const std::wstring& cacheDir,
                              const std::wstring& artist,
                              const std::wstring& title) {
    if (cacheDir.empty()) return {};
    // "v2:" = stricter matching rules; older cache entries (possibly wrong search guesses) are ignored.
    std::string key = "v2:" + to_utf8(to_lower_invariant(artist));
    key.push_back('\n');
    key += to_utf8(to_lower_invariant(title));

    uint64_t hash = fnv1a_64(key);
    wchar_t hex[24]{};
    swprintf_s(hex, L"%016llx.lrc", static_cast<unsigned long long>(hash));

    std::wstring path = cacheDir;
    if (path.back() != L'\\' && path.back() != L'/') path.push_back(L'\\');
    path += hex;
    return path;
}

uint64_t filetime_to_u64(FILETIME ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

enum class CacheStatus { NotFound, Hit, CachedMiss };

CacheStatus read_cache(const std::wstring& path, std::optional<Lyrics>& outLyrics) {
    if (path.empty()) return CacheStatus::NotFound;

    FileHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return CacheStatus::NotFound;

    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.h, &info)) return CacheStatus::NotFound;

    uint64_t size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size == 0) {
        FILETIME nowFt{};
        GetSystemTimeAsFileTime(&nowFt);
        uint64_t nowTicks = filetime_to_u64(nowFt);
        uint64_t writeTicks = filetime_to_u64(info.ftLastWriteTime);
        if (nowTicks >= writeTicks && (nowTicks - writeTicks) < kMissTtlTicks) {
            return CacheStatus::CachedMiss;
        }
        return CacheStatus::NotFound;
    }

    if (size > kMaxResponseBytes) return CacheStatus::NotFound;

    std::string bytes(static_cast<size_t>(size), '\0');
    size_t totalRead = 0;
    while (totalRead < bytes.size()) {
        DWORD toRead = static_cast<DWORD>(std::min<size_t>(bytes.size() - totalRead, 65536));
        DWORD nRead = 0;
        if (!ReadFile(file.h, bytes.data() + totalRead, toRead, &nRead, nullptr) || nRead == 0) {
            return CacheStatus::NotFound;
        }
        totalRead += nRead;
    }

    std::wstring content = from_utf8(bytes);
    if (content.empty()) return CacheStatus::NotFound;

    // Detect "#plain" marker on the first line.
    size_t nl = content.find(L'\n');
    std::wstring_view firstLine = (nl == std::wstring::npos)
        ? std::wstring_view(content)
        : std::wstring_view(content).substr(0, nl);
    if (!firstLine.empty() && firstLine.back() == L'\r') firstLine.remove_suffix(1);

    if (firstLine == L"#plain") {
        std::wstring_view rest = (nl == std::wstring::npos)
            ? std::wstring_view{}
            : std::wstring_view(content).substr(nl + 1);
        Lyrics plain = parse_plain_lyrics(rest);
        if (plain.lines.empty()) return CacheStatus::NotFound;
        outLyrics = std::move(plain);
        return CacheStatus::Hit;
    }

    Lyrics synced = parse_lrc(content);
    if (synced.lines.empty()) return CacheStatus::NotFound;
    outLyrics = std::move(synced);
    return CacheStatus::Hit;
}

void write_cache(const std::wstring& cacheDir, const std::wstring& path, std::string_view utf8) {
    if (cacheDir.empty() || path.empty()) return;
    ensure_directory_recursive(cacheDir);

    wchar_t suffix[32]{};
    swprintf_s(suffix, L".%lu.tmp", GetCurrentThreadId());
    std::wstring tmpPath = path + suffix;

    {
        FileHandle file(CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) {
            ADA_LOG(L"lyrics: failed to create cache file (err=%lu)", GetLastError());
            return;
        }
        size_t writtenTotal = 0;
        while (writtenTotal < utf8.size()) {
            DWORD toWrite = static_cast<DWORD>(std::min<size_t>(utf8.size() - writtenTotal, 65536));
            DWORD nWritten = 0;
            if (!WriteFile(file.h, utf8.data() + writtenTotal, toWrite, &nWritten, nullptr) || nWritten == 0) {
                ADA_LOG(L"lyrics: failed to write cache file (err=%lu)", GetLastError());
                DeleteFileW(tmpPath.c_str());
                return;
            }
            writtenTotal += nWritten;
        }
    }

    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
    }
}

struct HttpResponse {
    bool transportOk = false;
    DWORD statusCode = 0;
    std::string body;
};

HttpResponse https_get(const std::wstring& pathAndQuery) {
    HttpResponse resp{};

    WinHttpHandle session(WinHttpOpen(kUserAgent,
                                      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                      WINHTTP_NO_PROXY_NAME,
                                      WINHTTP_NO_PROXY_BYPASS,
                                      0));
    if (!session) {
        ADA_LOG(L"lyrics: WinHttpOpen failed (err=%lu)", GetLastError());
        return resp;
    }

    WinHttpSetTimeouts(session.h, kTimeoutMs, kTimeoutMs, kTimeoutMs, kTimeoutMs);

    WinHttpHandle connect(WinHttpConnect(session.h, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!connect) {
        ADA_LOG(L"lyrics: WinHttpConnect failed (err=%lu)", GetLastError());
        return resp;
    }

    WinHttpHandle request(WinHttpOpenRequest(connect.h, L"GET", pathAndQuery.c_str(),
                                             nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_SECURE));
    if (!request) {
        ADA_LOG(L"lyrics: WinHttpOpenRequest failed (err=%lu)", GetLastError());
        return resp;
    }

    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        ADA_LOG(L"lyrics: WinHttpSendRequest failed (err=%lu)", GetLastError());
        return resp;
    }

    if (!WinHttpReceiveResponse(request.h, nullptr)) {
        ADA_LOG(L"lyrics: WinHttpReceiveResponse failed (err=%lu)", GetLastError());
        return resp;
    }

    DWORD statusSize = sizeof(resp.statusCode);
    if (!WinHttpQueryHeaders(request.h,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             &resp.statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        ADA_LOG(L"lyrics: WinHttpQueryHeaders failed (err=%lu)", GetLastError());
        return resp;
    }

    resp.transportOk = true;
    if (resp.statusCode != 200) return resp;

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request.h, &avail)) {
            resp.transportOk = false;
            return resp;
        }
        if (avail == 0) break;
        if (resp.body.size() + avail > kMaxResponseBytes) {
            ADA_LOG(L"lyrics: response exceeded size limit");
            resp.transportOk = false;
            resp.body.clear();
            return resp;
        }
        size_t oldSize = resp.body.size();
        resp.body.resize(oldSize + avail);
        DWORD bytesRead = 0;
        if (!WinHttpReadData(request.h, resp.body.data() + oldSize, avail, &bytesRead)) {
            resp.body.resize(oldSize);
            resp.transportOk = false;
            return resp;
        }
        resp.body.resize(oldSize + bytesRead);
        if (bytesRead == 0) break;
    }

    return resp;
}

std::optional<std::wstring> json_optional_string(const JsonObject& obj, const wchar_t* key) {
    if (!obj.HasKey(key)) return std::nullopt;
    IJsonValue val = obj.GetNamedValue(key);
    if (!val || val.ValueType() == JsonValueType::Null || val.ValueType() != JsonValueType::String) {
        return std::nullopt;
    }
    std::wstring s(val.GetString());
    if (s.empty()) return std::nullopt;
    return s;
}

std::optional<double> json_optional_number(const JsonObject& obj, const wchar_t* key) {
    if (!obj.HasKey(key)) return std::nullopt;
    IJsonValue val = obj.GetNamedValue(key);
    if (!val || val.ValueType() == JsonValueType::Null || val.ValueType() != JsonValueType::Number) {
        return std::nullopt;
    }
    return val.GetNumber();
}

struct Candidate {
    bool synced = false;
    double durationDiff = 1e9;
    std::wstring artistName; // as LRCLIB knows it
    std::wstring rawText;
    Lyrics parsed;
};

std::optional<Candidate> extract_candidate(const JsonObject& obj, int durationSec) {
    double diff = 1e9;
    if (durationSec > 0) {
        if (auto d = json_optional_number(obj, L"duration")) {
            diff = std::abs(*d - static_cast<double>(durationSec));
        }
    }

    if (auto syncedText = json_optional_string(obj, L"syncedLyrics")) {
        Lyrics parsed = parse_lrc(*syncedText);
        if (!parsed.lines.empty()) {
            return Candidate{true, diff, json_optional_string(obj, L"artistName").value_or(L""), std::move(*syncedText),
                             std::move(parsed)};
        }
    }

    if (auto plainText = json_optional_string(obj, L"plainLyrics")) {
        Lyrics parsed = parse_plain_lyrics(*plainText);
        if (!parsed.lines.empty()) {
            return Candidate{false, diff, json_optional_string(obj, L"artistName").value_or(L""), std::move(*plainText),
                             std::move(parsed)};
        }
    }

    return std::nullopt;
}

void save_candidate_to_cache(const std::wstring& cacheDir,
                             const std::wstring& cachePath,
                             const Candidate& cand) {
    if (cand.synced) {
        write_cache(cacheDir, cachePath, to_utf8(cand.rawText));
    } else {
        std::string data = "#plain\n";
        data += to_utf8(cand.rawText);
        write_cache(cacheDir, cachePath, data);
    }
}

} // namespace

Lyrics parse_lrc(const std::wstring& lrc) {
    Lyrics out;
    out.synced = false;

    int offsetMs = 0;
    std::wstring_view src(lrc);
    size_t lineStart = 0;

    while (lineStart <= src.size()) {
        size_t nl = src.find(L'\n', lineStart);
        std::wstring_view line = (nl == std::wstring_view::npos)
            ? src.substr(lineStart)
            : src.substr(lineStart, nl - lineStart);
        if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);

        size_t pos = 0;
        while (pos < line.size() && (line[pos] == L' ' || line[pos] == L'\t')) ++pos;

        std::vector<int> stamps;
        while (pos < line.size() && line[pos] == L'[') {
            size_t close = line.find(L']', pos + 1);
            if (close == std::wstring_view::npos) break;

            std::wstring_view tag = line.substr(pos + 1, close - pos - 1);
            int ms = 0;
            if (try_parse_timestamp(tag, ms)) {
                stamps.push_back(ms);
                pos = close + 1;

                // Allow optional whitespace between chained timestamps on the same line.
                size_t next = pos;
                while (next < line.size() && (line[next] == L' ' || line[next] == L'\t')) ++next;
                if (next < line.size() && line[next] == L'[') {
                    size_t nextClose = line.find(L']', next + 1);
                    int dummy = 0;
                    if (nextClose != std::wstring_view::npos &&
                        try_parse_timestamp(line.substr(next + 1, nextClose - next - 1), dummy)) {
                        pos = next;
                    }
                }
            } else {
                if (stamps.empty()) {
                    try_parse_offset(tag, offsetMs);
                }
                break;
            }
        }

        if (!stamps.empty()) {
            std::wstring text(trim_ws(line.substr(pos)));
            for (int ms : stamps) {
                out.lines.push_back(LyricLine{ms, text});
            }
        }

        if (nl == std::wstring_view::npos) break;
        lineStart = nl + 1;
    }

    if (!out.lines.empty()) {
        if (offsetMs != 0) {
            // [offset:+N] shifts timestamps by +N ms, clamped to >= 0.
            for (auto& line : out.lines) {
                int64_t shifted = static_cast<int64_t>(line.timeMs) + offsetMs;
                line.timeMs = static_cast<int>(std::clamp<int64_t>(shifted, 0, INT_MAX));
            }
        }
        std::stable_sort(out.lines.begin(), out.lines.end(),
                         [](const LyricLine& a, const LyricLine& b) { return a.timeMs < b.timeMs; });
        out.synced = true;
    }

    return out;
}

// Letters and digits only, lower case: "Ayten Alpman - Topic" -> "aytenalpmantopic".
std::wstring artist_key(const std::wstring& s) {
    std::wstring r;
    for (wchar_t ch : to_lower_invariant(s))
        if (iswalnum(ch)) r.push_back(ch);
    return r;
}

// A search hit is only trusted when it is by the same artist (one name contains the other, so a YouTube
// channel such as "Artist - Topic" or "ArtistVEVO" still matches).
bool same_artist(const std::wstring& ours, const std::wstring& theirs) {
    std::wstring a = artist_key(ours), b = artist_key(theirs);
    if (a.empty() || b.empty()) return false;
    return a.find(b) != std::wstring::npos || b.find(a) != std::wstring::npos;
}

std::optional<Lyrics> fetch_lyrics(const std::wstring& artist, const std::wstring& title,
                                   const std::wstring& album, int durationSec,
                                   const std::wstring& cacheDir) {
    try {
        if (artist.empty() && title.empty()) return std::nullopt;
        // Films and episodes (Netflix, YouTube videos ...) also report "now playing": songs are never this long.
        constexpr int kMaxSongSec = 15 * 60;
        if (durationSec > kMaxSongSec) return std::nullopt;

        std::wstring cachePath = build_cache_path(cacheDir, artist, title);
        std::optional<Lyrics> cached;
        CacheStatus status = read_cache(cachePath, cached);
        if (status == CacheStatus::Hit) return cached;
        if (status == CacheStatus::CachedMiss) return std::nullopt;

        bool authoritativeResponse = false;

        // 1) Exact lookup via /api/get when duration is available.
        if (!artist.empty() && !title.empty() && durationSec > 0) {
            std::wstring path = L"/api/get?artist_name=" + url_encode_utf8(artist) +
                                L"&track_name=" + url_encode_utf8(title) +
                                L"&album_name=" + url_encode_utf8(album) +
                                L"&duration=" + std::to_wstring(durationSec);
            HttpResponse resp = https_get(path);
            if (resp.transportOk) {
                if (resp.statusCode == 200) {
                    authoritativeResponse = true;
                    JsonObject obj{nullptr};
                    if (JsonObject::TryParse(winrt::hstring(from_utf8(resp.body)), obj)) {
                        if (auto cand = extract_candidate(obj, durationSec)) {
                            save_candidate_to_cache(cacheDir, cachePath, *cand);
                            return std::move(cand->parsed);
                        }
                    }
                } else if (resp.statusCode == 404) {
                    authoritativeResponse = true;
                }
            }
        }

        // 2) Fallback to /api/search, picking the best duration match (preferring synced). Only results by the
        //    same artist and (when known) of the same length are accepted: a title-only match is a guess and
        //    shows unrelated lyrics, e.g. for a video whose title happens to match some song.
        if (!title.empty() && !artist.empty()) {
            std::wstring path = L"/api/search?track_name=" + url_encode_utf8(title);
            if (!artist.empty()) {
                path += L"&artist_name=" + url_encode_utf8(artist);
            }

            HttpResponse resp = https_get(path);
            if (resp.transportOk) {
                if (resp.statusCode == 200) {
                    authoritativeResponse = true;
                    JsonArray arr{nullptr};
                    if (JsonArray::TryParse(winrt::hstring(from_utf8(resp.body)), arr)) {
                        std::optional<Candidate> bestSynced;
                        std::optional<Candidate> bestPlain;

                        uint32_t count = arr.Size();
                        for (uint32_t i = 0; i < count; ++i) {
                            IJsonValue itemVal = arr.GetAt(i);
                            if (!itemVal || itemVal.ValueType() != JsonValueType::Object) continue;
                            JsonObject item = arr.GetObjectAt(i);

                            auto cand = extract_candidate(item, durationSec);
                            if (!cand) continue;
                            if (!same_artist(artist, cand->artistName)) continue;
                            if (durationSec > 0 && cand->durationDiff > 8.0) continue;

                            if (cand->synced) {
                                if (!bestSynced || cand->durationDiff < bestSynced->durationDiff) {
                                    bestSynced = std::move(cand);
                                }
                            } else {
                                if (!bestPlain || cand->durationDiff < bestPlain->durationDiff) {
                                    bestPlain = std::move(cand);
                                }
                            }
                        }

                        std::optional<Candidate> chosen;
                        if (bestSynced && bestPlain) {
                            if (durationSec <= 0 ||
                                bestSynced->durationDiff <= 10.0 ||
                                bestSynced->durationDiff <= bestPlain->durationDiff + 5.0) {
                                chosen = std::move(bestSynced);
                            } else {
                                chosen = std::move(bestPlain);
                            }
                        } else if (bestSynced) {
                            chosen = std::move(bestSynced);
                        } else if (bestPlain) {
                            chosen = std::move(bestPlain);
                        }

                        if (chosen) {
                            save_candidate_to_cache(cacheDir, cachePath, *chosen);
                            return std::move(chosen->parsed);
                        }
                    }
                } else if (resp.statusCode == 404) {
                    authoritativeResponse = true;
                }
            }
        }

        // Cache confirmed misses as a 0-byte file (honoured for 3 days).
        if (authoritativeResponse) {
            write_cache(cacheDir, cachePath, {});
        }
        return std::nullopt;
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"lyrics: winrt error 0x%08X %s", static_cast<unsigned>(e.code().value), e.message().c_str());
        return std::nullopt;
    } catch (std::exception const& e) {
        ADA_LOG(L"lyrics: exception %S", e.what());
        return std::nullopt;
    } catch (...) {
        ADA_LOG(L"lyrics: unknown exception");
        return std::nullopt;
    }
}

int lyric_index_at(const Lyrics& lyrics, int posMs) {
    if (lyrics.lines.empty()) return -1;
    auto it = std::upper_bound(
        lyrics.lines.begin(), lyrics.lines.end(), posMs,
        [](int t, const LyricLine& line) { return t < line.timeMs; });
    if (it == lyrics.lines.begin()) return -1;
    return static_cast<int>(std::distance(lyrics.lines.begin(), it) - 1);
}

} // namespace ada::sys
