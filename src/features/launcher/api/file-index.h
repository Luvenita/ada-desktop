#pragma once
// Names of the files and folders on this PC's own drives, for the launcher's search.
//
// Windows' own search index only covers part of the disk (no second drive, and it can leave folders in the
// user profile out), so Ada reads the names itself. Only names, folders and dates are kept, in memory.
// Nothing runs until something is typed in the launcher; a scan is repeated when the last one is older than
// kMaxAgeMs, and the previous names stay searchable while it runs.
//
// Left out: hidden and system items, folders starting with a dot, AppData, node_modules and similar, links to other
// folders, and the Windows / Program Files folders.
//
// Threading: public members are UI-thread only. Each root (user profile, then every drive) is scanned on
// one background worker and handed over as a finished, read-only shard.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ada::sys {

struct FileHit {
    std::wstring name;
    std::wstring path;
    std::wstring folder; // for display: relative to the user profile when inside it
    float score = 0.f;   // about 15..110, comparable with the launcher's text scores
};

// A folder as shown in results: relative to the user profile when inside it ("Downloads").
std::wstring display_folder(const std::wstring& dir);

class FileIndex {
public:
    FileIndex() = default;
    ~FileIndex();
    FileIndex(const FileIndex&) = delete;
    FileIndex& operator=(const FileIndex&) = delete;

    void refresh(); // starts a scan if needed; on_changed fires as shards arrive
    void clear();   // drops everything and stops a running scan
    // Items whose name contains every word of the query, best first. Needs at least two characters.
    std::vector<FileHit> search(std::wstring_view query, size_t max) const;

    std::function<void()> on_changed;

    struct Shard;

private:
    void add_shard(std::shared_ptr<const Shard> shard);

    std::vector<std::shared_ptr<const Shard>> shards_;
    std::shared_ptr<std::atomic<bool>> stop_; // set while a scan is running
    unsigned long long scannedAt_ = 0;        // tick count at the end of the last scan, 0 = never
};

} // namespace ada::sys
