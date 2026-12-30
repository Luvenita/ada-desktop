# Ada

A native, macOS-inspired desktop shell for Windows 10 (and 11), written in C++20 with Direct3D 11,
Direct2D and DirectComposition. Ada replaces the taskbar, tray flyouts and Start menu with its own
menu bar, dynamic island, control center, dock and launcher, while staying near zero CPU when idle.

> Ada is an independent project. It is not affiliated with Apple or Microsoft.

![Ada on the desktop: menu bar, dynamic island and dock](docs/images/desktop.jpg)

## Screenshots

<table>
  <tr>
    <td align="center"><b>Dynamic island: now playing</b><br><img src="docs/images/island-player.png" width="400" alt="Island music player"></td>
    <td align="center"><b>Synced lyrics</b><br><img src="docs/images/island-lyrics.png" width="400" alt="Island lyrics"></td>
  </tr>
  <tr>
    <td align="center"><b>Control center</b><br><img src="docs/images/control-center.png" width="320" alt="Control center"></td>
    <td align="center"><b>Launcher</b><br><img src="docs/images/launcher.png" width="420" alt="Launcher"></td>
  </tr>
  <tr>
    <td align="center"><b>Focus timer</b><br><img src="docs/images/focus-timer.png" width="340" alt="Focus timer"></td>
    <td align="center"><b>Calendar with notes</b><br><img src="docs/images/calendar.png" width="320" alt="Calendar"></td>
  </tr>
  <tr>
    <td colspan="2" align="center"><b>Settings</b><br><img src="docs/images/settings.png" width="700" alt="Settings window"></td>
  </tr>
</table>

<sub>Screenshots use Ada's demo mode: sample user, song, lyrics, files and a generated wallpaper.</sub>

## Features

- **Menu bar**: status icons (Wi-Fi, Bluetooth, sound, battery, clock), smart auto-hide over maximized
  windows, per-icon pills over full-screen apps, visible or hidden in screenshots.
- **Dynamic island**: now playing with album colour matching, synced lyrics (LRCLIB), volume and
  brightness indicator, battery activity, timer, file shelf.
- **Control center**: editable tile grid (Wi-Fi, Bluetooth, airplane mode, media, display and sound
  sliders, Do Not Disturb, screenshot, calendar, timer, focus) and a quick note that stays until you
  delete it.
- **Dock**: pinned and running apps, drag to reorder, notification badges, magnification, live window previews,
  show-desktop sliver.
- **Launcher**: Start menu replacement with pinned apps, all apps, recommendations and search across
  apps, settings and files (names of files and folders on all local drives); opens with the Win key.
- **Focus timer**: pomodoro widget with focus/break sessions and selectable alarm sounds.
- **Panels**: sound output, Wi-Fi networks, Bluetooth devices, battery, calendar with notes.
- **Liquid glass** rendering, Turkish and English UI, light/dark settings window.

## Requirements

- Windows 10 version 2004 or later, x64. Windows 11 is supported with a few differences (see below).
- To build: Visual Studio 2022 Build Tools with the "Desktop development with C++" workload
  (MSVC, CMake, Ninja) and the Windows 10/11 SDK (10.0.22621 or later). No third-party libraries.

## Build and run

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1          # Release
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Config Debug
```

The build first runs the architecture check, then CMake + Ninja. The output goes to
`%USERPROFILE%\ada-build\<Config>\Ada.exe` (outside the source tree, so cloud-synced folders do not lock
object files), with `assets\` copied next to it.

Run `Ada.exe`. Settings live in `%APPDATA%\Ada`, logs in `%LOCALAPPDATA%\Ada\ada.log`.
If Ada exits unexpectedly, a small watchdog process restores the Windows taskbar.

Developer commands for a running instance: `tools\ada-debug.ps1 -Cmd <n> [-Arg <n>]` (see the script header).

README screenshots are taken in demo mode, which replaces personal data with samples: run `tools\make-demo-assets.ps1`,
then `tools\ada-debug.ps1 -Cmd 77 -Arg 1` (demo on) and `-Cmd 30 -Arg 1` (snapshot to `%LOCALAPPDATA%\Ada\snap.png`).

## Windows 11

Everything runs on Windows 11 too. On Windows 11 22H2 and later, two things behave differently,
because Windows does not let other apps control them:

- The system volume/brightness flyout cannot be hidden, so it appears next to Ada's island indicator.
- The Do Not Disturb tile opens the Windows notification settings instead of toggling directly.

Windows 11 support has been built but has had little real-world testing; issue reports are welcome.

## Project structure

The source follows the feature-based structure and unidirectional dependency rules of
[bulletproof-react](https://github.com/alan2207/bulletproof-react), adapted to C++:

```
src/
  app/          composition root (App, entry point, developer tools)
  components/   shared UI building blocks
  config/       settings and TR/EN strings
  features/     menu-bar, island, control-center, dock, launcher, focus-timer, panels, settings
  lib/          graphics engine, runtime (threading, logging), Windows integration
  stores/       global state
```

- [docs/project-structure.md](docs/project-structure.md): folders and naming
- [docs/architecture.md](docs/architecture.md): dependency rules, surfaces, threading
- [docs/project-standards.md](docs/project-standards.md): coding standards

## Privacy

Ada works offline, with one exception: synced lyrics are fetched from [LRCLIB](https://lrclib.net), which
receives the title, artist, album and length of the song that is playing. Lyrics can be turned off in Settings.

## Credits

- [Inter](https://rsms.me/inter/) typeface, SIL Open Font License (`assets/Inter-LICENSE.txt`)
- [Fluent System Icons](https://github.com/microsoft/fluentui-system-icons), MIT License (`assets/FluentSystemIcons-LICENSE.txt`)
- Lyrics by [LRCLIB](https://lrclib.net)
- Alarm sounds: see [assets/sounds/CREDITS.md](assets/sounds/CREDITS.md)

## License

Ada is released under the [MIT License](LICENSE). Bundled fonts, icons and sounds keep their own licenses
(listed above and in [LICENSE](LICENSE)).
