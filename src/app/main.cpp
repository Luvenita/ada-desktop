#include "pch.h"
#include "app/app.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"
#include "lib/windows/shell.h"

#include <shellscalingapi.h>
#pragma comment(lib, "shcore.lib")

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    std::wstring cmd = cmdLine ? cmdLine : L"";

    // Watchdog mode: a tiny second process that restores the shell if Ada dies.
    if (size_t p = cmd.find(L"--watchdog"); p != std::wstring::npos) {
        unsigned long pid = wcstoul(cmd.c_str() + p + 10, nullptr, 10);
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        int r = ada::sys::shell::watchdog_main(pid);
        CoUninitialize();
        return r;
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\Ada.DesktopShell.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running: ask it to show the settings window.
        if (HWND h = FindWindowW(L"Ada.Surface", L"Ada Menu Bar")) {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(h, RegisterWindowMessageW(L"Ada.ShowSettings"), 0, 0);
        }
        return 1;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Our UI thread must stay responsive: raise it slightly above normal.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    if (FAILED(OleInitialize(nullptr))) return 2; // STA + OLE drag & drop
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ada::dispatch_init();

    int code = ada::App::get().run(cmd);

    ada::dispatch_shutdown();
    OleUninitialize();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return code;
}
