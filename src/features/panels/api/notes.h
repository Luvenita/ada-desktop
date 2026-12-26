#pragma once
// Per-date calendar notes and the control center's quick note, stored in %APPDATA%\Ada\notes.json
// as {"YYYY-MM-DD": ["note", ...], "quick": ["text"]}.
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

    // One free text that stays until it is deleted (empty text deletes it).
    const std::wstring& quick() const;
    void set_quick(const std::wstring& text);

private:
    static std::wstring key(int y, int m, int d);
    std::map<std::wstring, std::vector<std::wstring>> data_;
    UINT_PTR timer_ = 0;
};

} // namespace ada::sys
