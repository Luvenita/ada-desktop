#pragma once
// File shelf: a temporary tray of file references living in the island.
// Files are referenced (not copied); dragging out performs a normal shell copy/move.
#include <functional>
#include <string>
#include <vector>

namespace ada::sys {

struct ShelfItem {
    std::wstring path;
    std::wstring name;
    ComPtr<ID2D1Bitmap1> thumb; // created lazily on the UI thread
    ComPtr<IWICBitmapSource> pendingThumb;
};

class Shelf {
public:
    void load();
    void save();
    std::vector<ShelfItem>& items() { return items_; }
    void add(const std::vector<std::wstring>& paths);
    void remove(size_t i);
    void clear();
    void prune_missing();
    std::function<void()> on_changed; // UI thread

private:
    void request_thumb(size_t i);
    std::vector<ShelfItem> items_;
};

// OLE drop target forwarding to callbacks (UI thread).
class DropTarget : public IDropTarget {
public:
    std::function<void(POINT screen)> on_enter;
    std::function<void(POINT screen)> on_over;
    std::function<void()> on_leave;
    std::function<void(const std::vector<std::wstring>& files)> on_drop;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD keys, POINTL pt, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD keys, POINTL pt, DWORD* effect) override;

private:
    std::atomic<ULONG> ref_{1};
    bool accept_ = false;
    ComPtr<IDropTargetHelper> helper_;
};

// Starts a modal shell drag of the given files (copy/move/link). Returns the effect.
DWORD drag_files_out(HWND source, const std::vector<std::wstring>& paths);

// Opens the file with its default handler.
void open_file(const std::wstring& path);

} // namespace ada::sys
