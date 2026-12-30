#include "pch.h"
#include "features/launcher/api/file-index.h"
#include "features/launcher/api/search-text.h"

#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"

#include <ctime>

namespace ada::sys {

namespace {

constexpr unsigned long long kMaxAgeMs = 30000;
constexpr size_t kMaxItems = 1000000; // per root; keeps memory bounded on huge disks

struct Item {
    uint32_t text;     // offset in names and in folded (each name ends with a 0)
    uint32_t folded;
    uint32_t dir;      // index in dirs
    uint32_t modified; // unix seconds
};

struct Root {
    std::wstring path;              // without a trailing backslash: "C:", "C:\Users\x"
    std::vector<std::wstring> skip; // folders not entered, full paths
};

bool same_text(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_EQUAL;
}

std::wstring known_folder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) out = raw;
    CoTaskMemFree(raw);
    while (!out.empty() && out.back() == L'\\') out.pop_back();
    return out;
}

const std::wstring& profile_folder() {
    static const std::wstring dir = known_folder(FOLDERID_Profile);
    return dir;
}

uint32_t to_unix(const FILETIME& ft) {
    const uint64_t t = ((uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000000ull;
    return t > 11644473600ull ? (uint32_t)std::min<uint64_t>(t - 11644473600ull, UINT32_MAX) : 0;
}

bool skipped_folder(const WIN32_FIND_DATAW& fd) {
    // Junctions and symbolic links lead to places that are scanned anyway, or in circles. OneDrive folders
    // are reparse points too, but not of this kind.
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(fd.dwReserved0)) return true;
    static constexpr const wchar_t* kNames[] = {L"AppData", L"node_modules", L"__pycache__", L"Windows.old", L"WindowsApps"};
    for (auto* n : kNames)
        if (_wcsicmp(fd.cFileName, n) == 0) return true;
    return fd.cFileName[0] == L'.' || fd.cFileName[0] == L'$';
}

std::vector<Root> find_roots() {
    std::vector<Root> roots;
    const std::wstring profile = profile_folder();
    if (!profile.empty()) roots.push_back({profile, {}});
    std::vector<std::wstring> system{profile, known_folder(FOLDERID_Windows), known_folder(FOLDERID_ProgramFilesX64),
                                     known_folder(FOLDERID_ProgramFilesX86)};
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) continue;
        const std::wstring drive{(wchar_t)(L'A' + i), L':'};
        const UINT type = GetDriveTypeW((drive + L"\\").c_str());
        if (type == DRIVE_FIXED || type == DRIVE_REMOVABLE) roots.push_back({drive, system});
    }
    return roots;
}

} // namespace

struct FileIndex::Shard {
    std::wstring root;
    std::vector<std::wstring> dirs;
    std::wstring names;  // as on disk
    std::wstring folded; // for searching, same order
    std::vector<Item> items;
};

namespace {

std::shared_ptr<FileIndex::Shard> scan(const Root& root, const std::atomic<bool>& stop) {
    auto out = std::make_shared<FileIndex::Shard>();
    out->root = root.path;
    out->dirs.push_back(root.path);
    for (size_t d = 0; d < out->dirs.size() && out->items.size() < kMaxItems; ++d) {
        if (stop) return nullptr;
        WIN32_FIND_DATAW fd{};
        const std::wstring dir = out->dirs[d];
        HANDLE h = FindFirstFileExW((L"\\\\?\\" + dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                    nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue; // no permission, or gone meanwhile
        do {
            const std::wstring_view name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (skipped_folder(fd)) continue;
                std::wstring path = dir + L"\\" + fd.cFileName;
                if (std::any_of(root.skip.begin(), root.skip.end(), [&](auto& s) { return same_text(s, path); })) continue;
                out->dirs.push_back(std::move(path));
            }
            out->items.push_back({(uint32_t)out->names.size(), (uint32_t)out->folded.size(), (uint32_t)d,
                                  to_unix(fd.ftLastWriteTime)});
            out->names.append(name).push_back(0);
            out->folded.append(normalize_search_text(name)).push_back(0);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    out->dirs.shrink_to_fit();
    out->names.shrink_to_fit();
    out->folded.shrink_to_fit();
    out->items.shrink_to_fit();
    return out;
}

// How well a name that contains every word matches. Same scale as the launcher's app search.
float score_name(std::wstring_view name, const std::vector<std::wstring>& words, std::wstring_view whole) {
    const std::wstring_view stem = name.substr(0, name.rfind(L'.'));
    if (name == whole || stem == whole) return 100.f;
    if (name.starts_with(whole)) return 90.f;
    size_t atStart = 0;
    for (auto& w : words) {
        for (size_t p = name.find(w); p != name.npos; p = name.find(w, p + 1)) {
            if (p == 0 || is_word_separator(name[p - 1])) {
                ++atStart;
                break;
            }
        }
    }
    if (atStart < words.size()) return 50.f;
    return name.starts_with(words[0]) ? 85.f : 75.f;
}

// Parts of programs and build output: findable, but after the files people make themselves.
bool technical_file(std::wstring_view name) {
    static constexpr std::wstring_view kExt[] = {L".dll", L".sys", L".obj", L".pdb", L".ilk", L".lib", L".inf",
                                                 L".cat", L".mui", L".map", L".pyc", L".tlog", L".cva"};
    const size_t dot = name.rfind(L'.');
    return dot != name.npos && std::find(std::begin(kExt), std::end(kExt), name.substr(dot)) != std::end(kExt);
}

float recency_bonus(uint32_t modified, long long now) {
    const long long days = (now - (long long)modified) / 86400;
    return days < 2 ? 8.f : days < 8 ? 6.f : days < 31 ? 4.f : days < 366 ? 2.f : 0.f;
}

} // namespace

std::wstring display_folder(const std::wstring& dir) {
    const std::wstring& profile = profile_folder();
    if (dir.size() == 2) return dir + L"\\"; // "D:" -> "D:\"
    if (!profile.empty() && dir.size() > profile.size() && dir[profile.size()] == L'\\' &&
        same_text(std::wstring_view(dir).substr(0, profile.size()), profile))
        return dir.substr(profile.size() + 1);
    return dir;
}

FileIndex::~FileIndex() {
    if (stop_) *stop_ = true;
}

void FileIndex::clear() {
    if (stop_) *stop_ = true;
    stop_.reset();
    shards_.clear();
    scannedAt_ = 0;
}

void FileIndex::refresh() {
    if (stop_ || (scannedAt_ && GetTickCount64() - scannedAt_ < kMaxAgeMs)) return;
    stop_ = std::make_shared<std::atomic<bool>>(false);
    // `this` is only touched on the UI thread, after checking that neither clear() nor the destructor ran.
    ada::bg_run([this, stop = stop_] {
        const ULONGLONG t0 = GetTickCount64();
        const int priority = GetThreadPriority(GetCurrentThread());
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::vector<std::wstring> done;
        size_t count = 0;
        try {
            for (auto& root : find_roots()) {
                std::shared_ptr<const Shard> shard = scan(root, *stop);
                if (!shard) break;
                done.push_back(root.path);
                count += shard->items.size();
                ada::ui_post([this, stop, shard] {
                    if (!*stop) add_shard(shard);
                });
            }
        } catch (const std::exception& ex) {
            ADA_LOG(L"FileIndex: scan exception: %hs", ex.what());
        }
        SetThreadPriority(GetCurrentThread(), priority);
        ADA_LOG(L"FileIndex: %zu names in %llu ms", count, GetTickCount64() - t0);
        ada::ui_post([this, stop, done = std::move(done)] {
            if (*stop) return;
            std::erase_if(shards_, [&](auto& s) { return std::find(done.begin(), done.end(), s->root) == done.end(); });
            stop_.reset();
            scannedAt_ = GetTickCount64();
        });
    });
}

void FileIndex::add_shard(std::shared_ptr<const Shard> shard) {
    auto it = std::find_if(shards_.begin(), shards_.end(), [&](auto& s) { return s->root == shard->root; });
    if (it != shards_.end()) *it = std::move(shard);
    else shards_.push_back(std::move(shard));
    if (on_changed) on_changed();
}

std::vector<FileHit> FileIndex::search(std::wstring_view query, size_t max) const {
    std::vector<FileHit> hits;
    std::vector<std::wstring> words;
    std::wstring whole = normalize_search_text(query);
    for (size_t i = 0; i < whole.size();) {
        const size_t end = std::min(whole.find(L' ', i), whole.size());
        if (end > i) words.push_back(whole.substr(i, end - i));
        i = end + 1;
    }
    if (words.empty() || whole.size() < 2 || max == 0) return hits;
    // The longest word is looked up in all names at once, the others only in the names it was found in.
    const std::wstring key = *std::max_element(words.begin(), words.end(),
                                               [](auto& a, auto& b) { return a.size() < b.size(); });

    struct Best {
        float score;
        const Shard* shard;
        uint32_t item;
    };
    std::vector<Best> best;
    const auto better = [](const Best& a, const Best& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.shard->items[a.item].modified > b.shard->items[b.item].modified;
    };
    const long long now = (long long)std::time(nullptr);
    for (auto& s : shards_) {
        for (size_t pos = s->folded.find(key); pos != std::wstring::npos;) {
            auto it = std::upper_bound(s->items.begin(), s->items.end(), pos,
                                       [](size_t p, const Item& i) { return p < i.folded; }) - 1;
            const std::wstring_view name = s->folded.c_str() + it->folded;
            pos = s->folded.find(key, it->folded + name.size());
            if (!std::all_of(words.begin(), words.end(), [&](auto& w) { return name.find(w) != name.npos; })) continue;
            const std::wstring& dir = s->dirs[it->dir];
            const float depth = (float)std::count(dir.begin(), dir.end(), L'\\');
            const float score = score_name(name, words, whole) + recency_bonus(it->modified, now) -
                                std::min(6.f, depth * 0.6f) - (technical_file(name) ? 30.f : 0.f);
            best.push_back({score, s.get(), (uint32_t)(it - s->items.begin())});
        }
    }
    max = std::min(max, best.size());
    std::partial_sort(best.begin(), best.begin() + (ptrdiff_t)max, best.end(), better);

    hits.reserve(max);
    for (size_t i = 0; i < max; ++i) {
        const Item& item = best[i].shard->items[best[i].item];
        const std::wstring& dir = best[i].shard->dirs[item.dir];
        FileHit hit;
        hit.name = best[i].shard->names.c_str() + item.text;
        hit.path = dir + L"\\" + hit.name;
        hit.folder = display_folder(dir);
        hit.score = best[i].score;
        hits.push_back(std::move(hit));
    }
    return hits;
}

} // namespace ada::sys
