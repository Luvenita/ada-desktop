# Project standards (for every contributor, human or AI)

Ada is a native Windows 10/11 desktop shell overlay (top menu bar, control center,
dynamic island). Performance is the top priority: zero CPU when idle, no blocking on the
UI thread, no busy polling.

## Toolchain
- MSVC (VS 2022 Build Tools), C++20 (`/std:c++20 /permissive- /utf-8`), x64 only.
- Windows SDK 10.0.22621, C++/WinRT headers from the SDK (`<winrt/...>`), no NuGet, no third-party libs.
- `UNICODE` / `_UNICODE` defined. Use wide strings (`std::wstring`, `L""`) for all text.
- Include directory is `src/`. Every `.cpp` starts with `#include "pch.h"`, then its own header
  by project-relative path, e.g. `#include "features/island/api/lyrics.h"`.
- Folder layout and dependency rules: see [project-structure.md](project-structure.md) and
  [architecture.md](architecture.md). `tools/build.ps1` runs `tools/check-architecture.ps1` first.
- `pch.h` already includes `<windows.h>`, `<winrt/base.h>`, Foundation + Collections, STL containers,
  and `using Microsoft::WRL::ComPtr`. Add extra system headers in the `.cpp` that needs them.
- Link libraries with `#pragma comment(lib, "xxx.lib")` in the `.cpp` that needs them.

## Threading
- UI thread is a single-threaded apartment running a Win32 message loop.
- **Never block the UI thread** (no `.get()` on WinRT async ops, no network, no WMI there).
- Use `ada::bg_run(fn)` (from `lib/runtime/dispatch.h`) to run work on a background MTA thread,
  and `ada::ui_post(fn)` to deliver results back to the UI thread.
- Public callbacks such as `on_changed` are always invoked on the UI thread via `ada::ui_post`.
- Guard shared state with `std::mutex`; getters return copies.
- Objects may be destroyed while background work is pending: capture a `std::weak_ptr`
  / shared "alive" flag, never a raw `this`, in work posted from background threads.

## Style
- Namespaces: `ada` (app, config, runtime, graphics), `ada::sys` (Windows integration and feature `api`),
  `ada::ui` (components and surfaces).
- File and folder names: `kebab-case`.
- pImpl (`struct Impl; std::unique_ptr<Impl> d;`) for classes in public headers.
- Errors: never throw across module boundaries. Catch `winrt::hresult_error` and
  `std::exception` inside, log with `ADA_LOG(L"...")` (from `lib/runtime/log.h`), return a failure value.
- No exceptions from destructors. `shutdown()` must be idempotent.
- Keep allocations out of per-frame paths.
