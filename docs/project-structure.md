# Project structure

The layout follows the feature-based structure of
[bulletproof-react](https://github.com/alan2207/bulletproof-react/blob/master/docs/project-structure.md),
translated to a native C++ application. Most code lives in `src/`:

```
src
|
+-- app                 # application layer (composition root)
|   +-- main.cpp        # entry point: single instance, watchdog, message loop start
|   +-- app.h / app.cpp # App: owns every service and surface, wires them together
|   +-- devtools.cpp    # developer commands (tools/ada-debug.ps1), snapshots
|
+-- components          # shared UI building blocks used by several features
|                       # (theme colours, widgets, springs, hit lists, text box)
|
+-- config              # global configuration: persisted settings, TR/EN strings, demo mode (screenshots)
|
+-- features            # feature based modules (one folder per user-facing feature)
|
+-- lib                 # reusable libraries preconfigured for the application
|   +-- graphics        # D3D11/D2D/DirectComposition device, canvas, liquid glass, Surface base class
|   +-- runtime         # threading (ui_post / bg_run) and logging
|   +-- windows         # Windows integration shared by features: audio, media, network,
|                       # bluetooth, brightness, power, shell/taskbar, window tracking, OS version
|
+-- stores              # global state shared across features (timer / focus session)
|
+-- pch.h               # precompiled header (Windows, WinRT and STL includes)
```

A feature folder contains only what that feature needs:

```
src/features/awesome-feature
|
+-- api                 # data and system access used only by this feature (WinRT, files, network)
+-- components          # the feature's surfaces (windows) and their drawing / input code
```

Current features:

| Feature | Folder | Contents |
|---|---|---|
| Menu bar | `features/menu-bar` | top bar, status icons, smart auto-hide |
| Island | `features/island` | dynamic island, now playing, lyrics (`api/lyrics`), file shelf (`api/shelf`) |
| Control center | `features/control-center` | tile grid, sliders, edit mode, quick note, Do Not Disturb (`api/focus-assist`) |
| Dock | `features/dock` | dock, drag to reorder, badges, live window previews, show-desktop sliver |
| Launcher | `features/launcher` | Start menu replacement, search, app/file catalog (`api/catalog`), file name index (`api/file-index`) |
| Focus timer | `features/focus-timer` | pomodoro widget, alarm sounds (`api/alarm-sounds`) |
| Panels | `features/panels` | popovers under the menu bar: sound, Wi-Fi, Bluetooth, battery, calendar + notes (`api/notes`) |
| Settings | `features/settings` | settings window |

Other top-level folders:

| Folder | Contents |
|---|---|
| `assets/` | runtime files copied next to the executable: fonts, icon fonts, alarm sounds |
| `res/` | Windows resources (manifest, version info) |
| `tools/` | build, architecture check, developer and code generation scripts |
| `docs/` | documentation |

## Naming

- Folders and files use `kebab-case` (`control-center.cpp`, `alarm-sounds.h`), like bulletproof-react.
- Include paths are always project-relative from `src/`: `#include "features/dock/components/dock.h"`.
- Namespaces: `ada` (app, config, runtime, graphics), `ada::sys` (Windows integration and feature `api`),
  `ada::ui` (components and surfaces).

See [architecture.md](architecture.md) for the dependency rules and [project-standards.md](project-standards.md)
for coding standards.
