#include "pch.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"

#include <condition_variable>
#include <deque>
#include <thread>

namespace ada {
namespace {

DWORD g_uiThread = 0;
HWND g_msgWnd = nullptr;
UINT g_msgId = 0;

std::mutex g_uiMx;
std::deque<std::function<void()>> g_uiQueue;

std::mutex g_bgMx;
std::condition_variable g_bgCv;
std::deque<std::function<void()>> g_bgQueue;
std::vector<std::thread> g_workers;
bool g_stop = false;

void worker_main() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock lk(g_bgMx);
            g_bgCv.wait(lk, [] { return g_stop || !g_bgQueue.empty(); });
            if (g_stop && g_bgQueue.empty()) break;
            job = std::move(g_bgQueue.front());
            g_bgQueue.pop_front();
        }
        try {
            job();
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"bg job winrt error 0x%08X %s", (unsigned)e.code().value, e.message().c_str());
        } catch (std::exception const& e) {
            ADA_LOG(L"bg job exception %S", e.what());
        } catch (...) {
            ADA_LOG(L"bg job unknown exception");
        }
    }
    winrt::uninit_apartment();
}

HWND g_sessionWnd = nullptr;
std::function<void()> g_onSessionEnd;

// Hidden top-level window: message-only windows do not receive the shutdown / log-off broadcast.
LRESULT CALLBACK SessionProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_QUERYENDSESSION) return TRUE;
    if (m == WM_ENDSESSION) {
        if (w && g_onSessionEnd) g_onSessionEnd();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_msgId) {
        dispatch_drain();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace

void dispatch_init() {
    g_uiThread = GetCurrentThreadId();
    g_msgId = RegisterWindowMessageW(L"Ada.Dispatch");
    WNDCLASSW wc{};
    wc.lpfnWndProc = MsgProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Ada.Dispatch";
    RegisterClassW(&wc);
    g_msgWnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    WNDCLASSW sc{};
    sc.lpfnWndProc = SessionProc;
    sc.hInstance = wc.hInstance;
    sc.lpszClassName = L"Ada.Session";
    RegisterClassW(&sc);
    g_sessionWnd = CreateWindowExW(WS_EX_TOOLWINDOW, sc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                   sc.hInstance, nullptr); // never shown
    g_stop = false;
    for (int i = 0; i < 3; ++i) g_workers.emplace_back(worker_main);
}

void dispatch_shutdown() {
    {
        std::lock_guard lk(g_bgMx);
        g_stop = true;
        g_bgQueue.clear();
    }
    g_bgCv.notify_all();
    for (auto& t : g_workers) {
        // Workers may be stuck in a long network call: don't hang shutdown forever.
        if (t.joinable()) t.detach();
    }
    g_workers.clear();
    if (g_msgWnd) DestroyWindow(g_msgWnd);
    g_msgWnd = nullptr;
    if (g_sessionWnd) DestroyWindow(g_sessionWnd);
    g_sessionWnd = nullptr;
}

void ui_post(std::function<void()> fn) {
    bool wasEmpty;
    {
        std::lock_guard lk(g_uiMx);
        wasEmpty = g_uiQueue.empty();
        g_uiQueue.push_back(std::move(fn));
    }
    if (wasEmpty && g_msgWnd) PostMessageW(g_msgWnd, g_msgId, 0, 0);
}

void bg_run(std::function<void()> fn) {
    {
        std::lock_guard lk(g_bgMx);
        if (g_stop) return;
        g_bgQueue.push_back(std::move(fn));
    }
    g_bgCv.notify_one();
}

bool on_ui_thread() { return GetCurrentThreadId() == g_uiThread; }

void set_session_end_handler(std::function<void()> fn) { g_onSessionEnd = std::move(fn); }

void dispatch_drain() {
    std::deque<std::function<void()>> batch;
    {
        std::lock_guard lk(g_uiMx);
        batch.swap(g_uiQueue);
    }
    for (auto& f : batch) {
        try {
            f();
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"ui job winrt error 0x%08X %s", (unsigned)e.code().value, e.message().c_str());
        } catch (std::exception const& e) {
            ADA_LOG(L"ui job exception %S", e.what());
        }
    }
}

unsigned dispatch_message_id() { return g_msgId; }

} // namespace ada
