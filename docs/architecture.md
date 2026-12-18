# Architecture

## Unidirectional dependencies

Code flows in one direction, as in bulletproof-react:

```
shared (lib, config, components, stores)  ──►  features  ──►  app
```

- **Shared layers** may include each other, but never `features/` or `app/`.
- **A feature** may include shared layers and its own files. It must not include another feature.
- **The app layer** (`src/app`) may include everything. It is the only place where features meet.

`tools/check-architecture.ps1` enforces these rules (the counterpart of bulletproof-react's
`import/no-restricted-paths` ESLint rule) and runs before every build, so a violation fails the build.

## The application context

Features need shared runtime state (the current monitor, open panel, timer) and occasionally need another
feature to react (the control center asks the menu bar to repaint). In a React app this is what context
providers are for. Here the equivalent is `App` in `app/app.h`:

- `App` owns every system service (`audio`, `media`, `wifi`, …) and every surface.
- Features include `app/app.h` (the only file of the app layer they may include) and call `App::get()`.
- When a feature needs another feature, it calls an `App` method (for example `App::refresh_bar()`,
  `App::show_shelf()`, `App::toggle_focus_panel()`); only `app/app.cpp` includes feature headers.

This keeps features independent: a feature folder can be removed or rewritten without touching the others,
only `app/app.cpp` changes.

## Surfaces

Every window (menu bar, island, dock, panels, launcher, settings) derives from `Surface`
(`lib/graphics/surface.h`): a layered DirectComposition window drawn with Direct2D through `Canvas`.
Surfaces are immediate mode: they repaint from state in `paint()`, animate with springs in `tick()`, and the
App frame loop only runs while something is animating, so the idle CPU cost is near zero.

## Threading

- The UI thread runs the Win32 message loop and owns all surfaces.
- Blocking work (WinRT async operations, network, file system, WMI) runs through `bg_run` and posts results
  back with `ui_post` (`lib/runtime/dispatch.h`).
- Service callbacks (`on_changed`, …) are always delivered on the UI thread.

## Windows versions

Windows 10 is the primary target. Behaviour that differs on Windows 11 is gated on `os::is_win11()` /
`os::new_shell_flyouts()` (`lib/windows/os-version.h`) so the Windows 10 code paths stay unchanged.

## Adding a feature

1. Create `src/features/<name>/components/` (and `api/` if it needs system or data access).
2. Derive its window from `Surface`; use `components/` widgets and `config/` strings and settings.
3. Create and own it in `App` (`app/app.h`, `app/app.cpp`), and add `App` methods for whatever other
   features need to trigger.
4. Run `tools/build.ps1`; the architecture check runs first.
