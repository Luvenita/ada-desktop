#include "pch.h"
#include "features/island/api/shelf.h"
#include "lib/runtime/dispatch.h"
#include "lib/graphics/gfx.h"
#include "lib/runtime/log.h"

namespace ada::sys {
namespace {
std::wstring shelf_file() { return local_data_dir() + L"\\shelf.txt"; }

std::vector<std::wstring> files_from(IDataObject* data) {
    std::vector<std::wstring> out;
    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM med{};
    if (FAILED(data->GetData(&fmt, &med))) return out;
    if (auto drop = static_cast<HDROP>(GlobalLock(med.hGlobal))) {
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring p(len, L'\0');
            DragQueryFileW(drop, i, p.data(), len + 1);
            out.push_back(std::move(p));
        }
        GlobalUnlock(med.hGlobal);
    }
    ReleaseStgMedium(&med);
    return out;
}

class DropSource : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_IDropSource) {
            *ppv = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (!r) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL esc, DWORD keys) override {
        if (esc) return DRAGDROP_S_CANCEL;
        if (!(keys & (MK_LBUTTON | MK_RBUTTON))) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
    std::atomic<ULONG> ref_{1};
};
} // namespace

void Shelf::load() {
    items_.clear();
    HANDLE h = CreateFileW(shelf_file().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    std::string buf((size_t)std::min<LONGLONG>(sz.QuadPart, 1 << 20), '\0');
    DWORD rd = 0;
    ReadFile(h, buf.data(), (DWORD)buf.size(), &rd, nullptr);
    CloseHandle(h);
    buf.resize(rd);
    std::wstring w = winrt::to_hstring(buf).c_str();
    std::vector<std::wstring> paths;
    size_t start = 0;
    while (start < w.size()) {
        size_t end = w.find(L'\n', start);
        if (end == std::wstring::npos) end = w.size();
        std::wstring line = w.substr(start, end - start);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (!line.empty()) paths.push_back(line);
        start = end + 1;
    }
    auto cb = on_changed;
    on_changed = nullptr;
    add(paths);
    on_changed = cb;
}

void Shelf::save() {
    std::wstring all;
    for (auto& i : items_) all += i.path + L"\n";
    std::string utf8 = winrt::to_string(all);
    HANDLE h = CreateFileW(shelf_file().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr;
    WriteFile(h, utf8.data(), (DWORD)utf8.size(), &wr, nullptr);
    CloseHandle(h);
}

void Shelf::add(const std::vector<std::wstring>& paths) {
    for (auto& p : paths) {
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        bool dup = std::any_of(items_.begin(), items_.end(), [&](auto& i) { return _wcsicmp(i.path.c_str(), p.c_str()) == 0; });
        if (dup) continue;
        ShelfItem it;
        it.path = p;
        it.name = PathFindFileNameW(p.c_str());
        items_.push_back(std::move(it));
        request_thumb(items_.size() - 1);
    }
    while (items_.size() > 24) items_.erase(items_.begin());
    save();
    if (on_changed) on_changed();
}

void Shelf::request_thumb(size_t i) {
    std::wstring path = items_[i].path;
    bg_run([this, path] {
        auto bmp = gfx::file_thumbnail(path, 96);
        if (!bmp) return;
        ui_post([this, path, bmp] {
            for (auto& it : items_)
                if (it.path == path) it.pendingThumb = bmp;
            if (on_changed) on_changed();
        });
    });
}

void Shelf::remove(size_t i) {
    if (i >= items_.size()) return;
    items_.erase(items_.begin() + (ptrdiff_t)i);
    save();
    if (on_changed) on_changed();
}

void Shelf::clear() {
    items_.clear();
    save();
    if (on_changed) on_changed();
}

void Shelf::prune_missing() {
    size_t before = items_.size();
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [](auto& i) { return GetFileAttributesW(i.path.c_str()) == INVALID_FILE_ATTRIBUTES; }),
                 items_.end());
    if (items_.size() != before) {
        save();
        if (on_changed) on_changed();
    }
}

HRESULT DropTarget::QueryInterface(REFIID riid, void** ppv) {
    if (riid == IID_IUnknown || riid == IID_IDropTarget) {
        *ppv = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

ULONG DropTarget::Release() {
    ULONG r = --ref_;
    if (!r) delete this;
    return r;
}

HRESULT DropTarget::DragEnter(IDataObject* data, DWORD, POINTL pt, DWORD* effect) {
    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    accept_ = data && SUCCEEDED(data->QueryGetData(&fmt));
    *effect = accept_ ? DROPEFFECT_LINK : DROPEFFECT_NONE;
    if (!helper_) CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper_));
    POINT p{pt.x, pt.y};
    if (helper_) helper_->DragEnter(nullptr, data, &p, *effect);
    if (accept_ && on_enter) on_enter(p);
    return S_OK;
}

HRESULT DropTarget::DragOver(DWORD, POINTL pt, DWORD* effect) {
    *effect = accept_ ? DROPEFFECT_LINK : DROPEFFECT_NONE;
    POINT p{pt.x, pt.y};
    if (helper_) helper_->DragOver(&p, *effect);
    if (accept_ && on_over) on_over(p);
    return S_OK;
}

HRESULT DropTarget::DragLeave() {
    if (helper_) helper_->DragLeave();
    if (accept_ && on_leave) on_leave();
    accept_ = false;
    return S_OK;
}

HRESULT DropTarget::Drop(IDataObject* data, DWORD, POINTL pt, DWORD* effect) {
    POINT p{pt.x, pt.y};
    *effect = accept_ ? DROPEFFECT_LINK : DROPEFFECT_NONE;
    if (helper_) helper_->Drop(data, &p, *effect);
    if (accept_ && on_drop) on_drop(files_from(data));
    accept_ = false;
    return S_OK;
}

DWORD drag_files_out(HWND, const std::vector<std::wstring>& paths) {
    if (paths.empty()) return DROPEFFECT_NONE;
    std::vector<PIDLIST_ABSOLUTE> pidls;
    for (auto& p : paths) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHParseDisplayName(p.c_str(), nullptr, &pidl, 0, nullptr))) pidls.push_back(pidl);
    }
    DWORD effect = DROPEFFECT_NONE;
    ComPtr<IShellItemArray> arr;
    if (!pidls.empty() &&
        SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)pidls.size(), (PCIDLIST_ABSOLUTE_ARRAY)pidls.data(), &arr))) {
        ComPtr<IDataObject> data;
        if (SUCCEEDED(arr->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) {
            auto* src = new DropSource();
            DoDragDrop(data.Get(), src, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
            src->Release();
        }
    }
    for (auto p : pidls) CoTaskMemFree(p);
    return effect;
}

void open_file(const std::wstring& path) {
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace ada::sys
