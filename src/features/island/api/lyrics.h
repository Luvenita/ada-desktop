#pragma once
// Synced lyrics from LRCLIB (https://lrclib.net) with an on-disk cache.
#include <optional>
#include <string>
#include <vector>

namespace ada::sys {

struct LyricLine {
    int timeMs;          // start time of the line
    std::wstring text;   // may be empty for instrumental gaps
};

struct Lyrics {
    bool synced = false;              // true if timestamps are meaningful
    std::vector<LyricLine> lines;     // sorted by timeMs
};

// Parses an LRC document ("[mm:ss.xx] text"). Handles multiple timestamps per line,
// [offset:+/-ms] tags, ignores metadata tags ([ar:], [ti:] ...). Result sorted by time.
Lyrics parse_lrc(const std::wstring& lrc);

// BLOCKING network call - only call from a background thread.
// Looks in cacheDir first (file name derived from a hash of artist+title).
// Queries GET https://lrclib.net/api/get?artist_name=&track_name=&album_name=&duration=
// and falls back to /api/search?track_name=&artist_name= picking the best duration match.
// Prefers syncedLyrics; falls back to plainLyrics (synced=false, timeMs=0 for all lines).
// Caches both hits and misses (a miss is cached as an empty file for 3 days).
std::optional<Lyrics> fetch_lyrics(const std::wstring& artist, const std::wstring& title,
                                   const std::wstring& album, int durationSec,
                                   const std::wstring& cacheDir);

// Index of the line active at posMs (last line with timeMs <= posMs), or -1 before first.
int lyric_index_at(const Lyrics& lyrics, int posMs);

} // namespace ada::sys
