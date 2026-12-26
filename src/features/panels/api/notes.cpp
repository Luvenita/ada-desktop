#include "pch.h"
#include "features/panels/api/notes.h"
#include "lib/runtime/log.h"
#include "config/demo.h"

#include <winrt/Windows.Data.Json.h>

namespace ada::sys {
namespace J = winrt::Windows::Data::Json;

namespace {
Notes* g_pending = nullptr;
constexpr wchar_t kQuick[] = L"quick";
std::wstring path() { return app_data_dir() + L"\\notes.json"; }
void CALLBACK save_proc(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    if (g_pending) g_pending->save_now();
}
} // namespace

std::wstring Notes::key(int y, int m, int d) {
    wchar_t b[16];
    swprintf_s(b, L"%04d-%02d-%02d", y, m, d);
    return b;
}

void Notes::load() {
    data_.clear();
    HANDLE h = CreateFileW(path().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    std::string buf((size_t)std::min<LONGLONG>(sz.QuadPart, 8 << 20), '\0');
    DWORD rd = 0;
    ReadFile(h, buf.data(), (DWORD)buf.size(), &rd, nullptr);
    CloseHandle(h);
    buf.resize(rd);
    try {
        J::JsonObject o;
        if (!J::JsonObject::TryParse(winrt::to_hstring(buf), o)) return;
        for (auto const& kv : o) {
            if (kv.Value().ValueType() != J::JsonValueType::Array) continue;
            std::vector<std::wstring> list;
            for (auto const& v : kv.Value().GetArray())
                if (v.ValueType() == J::JsonValueType::String) list.emplace_back(v.GetString());
            if (!list.empty()) data_[std::wstring(kv.Key())] = std::move(list);
        }
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"notes load error %s", e.message().c_str());
    }
}

void Notes::save_now() {
    try {
        J::JsonObject o;
        for (auto& [k, list] : data_) {
            if (list.empty()) continue;
            J::JsonArray a;
            for (auto& s : list) a.Append(J::JsonValue::CreateStringValue(s));
            o.SetNamedValue(k, a);
        }
        std::string utf8 = winrt::to_string(o.Stringify());
        std::wstring tmp = path() + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD w;
        WriteFile(h, utf8.data(), (DWORD)utf8.size(), &w, nullptr);
        CloseHandle(h);
        MoveFileExW(tmp.c_str(), path().c_str(), MOVEFILE_REPLACE_EXISTING);
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"notes save error %s", e.message().c_str());
    }
}

void Notes::save_soon() {
    g_pending = this;
    if (timer_) KillTimer(nullptr, timer_);
    timer_ = SetTimer(nullptr, 0, 600, save_proc);
}

namespace {
bool demo_today(int y, int m, int d) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return st.wYear == y && st.wMonth == m && st.wDay == d;
}
} // namespace

const std::vector<std::wstring>& Notes::get(int y, int m, int d) const {
    static const std::vector<std::wstring> empty;
    if (demo_on()) { // sample notes on today only
        static const std::vector<std::wstring> sample{L"Design review at 14:00", L"Pick up the new keyboard"};
        return demo_today(y, m, d) ? sample : empty;
    }
    auto it = data_.find(key(y, m, d));
    return it == data_.end() ? empty : it->second;
}

bool Notes::has(int y, int m, int d) const {
    if (demo_on()) return demo_today(y, m, d);
    auto it = data_.find(key(y, m, d));
    return it != data_.end() && !it->second.empty();
}

void Notes::add(int y, int m, int d, const std::wstring& text) {
    if (text.empty()) return;
    data_[key(y, m, d)].push_back(text);
    save_soon();
}

void Notes::update(int y, int m, int d, size_t index, const std::wstring& text) {
    auto it = data_.find(key(y, m, d));
    if (it == data_.end() || index >= it->second.size()) return;
    if (text.empty())
        it->second.erase(it->second.begin() + (ptrdiff_t)index);
    else
        it->second[index] = text;
    if (it->second.empty()) data_.erase(it);
    save_soon();
}

void Notes::remove(int y, int m, int d, size_t index) { update(y, m, d, index, L""); }

const std::wstring& Notes::quick() const {
    static const std::wstring empty, sample = L"Call the printer about the posters\nNew idea: weekly digest";
    if (demo_on()) return sample;
    auto it = data_.find(kQuick);
    return it == data_.end() || it->second.empty() ? empty : it->second.front();
}

void Notes::set_quick(const std::wstring& text) {
    if (demo_on() || text == quick()) return;
    if (text.empty()) data_.erase(kQuick);
    else data_[kQuick] = {text};
    save_soon();
}

} // namespace ada::sys
