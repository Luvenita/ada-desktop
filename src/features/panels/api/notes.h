#pragma once
// Per-date calendar notes, stored in %APPDATA%\Ada\notes.json as {"YYYY-MM-DD": ["note", ...]}.
#include <map>
#include <string>
#include <vector>

namespace ada::sys {

class Notes {
public:
    void load();
    void save_soon();
    void save_now();

    const std::vector<std::wstring>& get(int y, int m, int d) const;
    bool has(int y, int m, int d) const;
    void add(int y, int m, int d, const std::wstring& text);
    void update(int y, int m, int d, size_t index, const std::wstring& text);
    void remove(int y, int m, int d, size_t index);

private:
    static std::wstring key(int y, int m, int d);
    std::map<std::wstring, std::vector<std::wstring>> data_;
    UINT_PTR timer_ = 0;
};

} // namespace ada::sys
