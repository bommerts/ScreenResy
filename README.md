# ScreenResy

Change a Windows display's resolution, refresh rate and scale, from a small window or from the command line.

ScreenResy is a lightweight native program written in pure C (~180 KB portable exe) with zero external runtime dependencies. Download the portable exe or run the Windows installer. Works on Windows 10 and Windows 11 (64-bit).

![ScreenResy window showing display, resolution, refresh rate, and scale selectors](docs/screenshot.png)

- **One step.** Set resolution, refresh rate and scale together in one command, so a shortcut or a hotkey can switch your whole setup.
- **Only what your display can do.** The window lists the modes and scales your display supports, and the command line refuses anything else and says why.
- **Automatic recovery.** After a mode change the window asks whether to keep it and restores the previous settings if you don't answer.
- **Any display.** Works on the primary display or any other one you pick.
- **Made for scripts.** Plain text output and exit codes a script can check.

## Why I wrote it

Typically I run my monitor at 4096x2160 with 150% scale. However, while coding WinForms apps on a large monitor, it helps to write code in 100% scale. While coding I prefer to run my monitor at 3000 x 1700 with 100% scale.

This app allows me to quickly swap between my two preferred resolutions and scale:

```
ScreenResy -x 3000 -y 1700 -d 100
ScreenResy -x 4096 -y 2160 -d 150
```

Put each line in a shortcut and switching is one click or one hotkey.

## Download

Get the [latest release](https://github.com/bommerts/ScreenResy/releases/latest) in either format:

- The portable download includes `ScreenResy.exe` on its own or in `ScreenResy-3.0.1-win-x64.zip`. Put it anywhere and run it.
- The Windows installer, `ScreenResy-3.0.1-Setup.exe`, offers Start Menu and desktop shortcuts and optional `PATH` registration for running ScreenResy from a terminal.

Works on Windows 10 and Windows 11 (64-bit).

## The window

Start `ScreenResy.exe` with no arguments. Pick a display, resolution and refresh rate, then press **Apply**. To change just the scale, select it in the main window and press **Apply**.

When you change resolution, the scale list moves to the confirmation window so it can show the choices Windows supports at the new resolution. Select your scale and press **Keep changes** within 15 seconds. Press **Revert**, press Esc or let the countdown expire to restore the previous settings.

## The command line

```
ScreenResy [-x <width> -y <height>] [-r <hz>] [-d <percent>] [-m <display>]
ScreenResy --list [-m <display>]
```

| Option | Meaning |
| --- | --- |
| `-x`, `--width <pixels>` | Horizontal resolution. Use together with `-y`. |
| `-y`, `--height <pixels>` | Vertical resolution. Use together with `-x`. |
| `-r`, `--refresh <hz>` | Refresh rate (accepts `60` or `60Hz`). Without it, Windows picks one. |
| `-d`, `--scale <percent>` | Display scale (accepts `125` or `125%`): 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450 or 500. |
| `-m`, `--monitor <number>` | Display to change or list (see `--list`). Default: the primary display. |
| `-l`, `--list` | Show each display (or one with `-m`), its current settings and the modes it supports. |
| `-h`, `--help` | Show help. |
| `-v`, `--version` | Show the version. |

Both `--option value` and `--option=value` forms work, and any combination of resolution, refresh rate and scale works:

```
ScreenResy -x 1920 -y 1080 -d 125
ScreenResy --width=2560 --height=1440 --refresh=60Hz -m 2
ScreenResy -d 150%
ScreenResy --list -m 1
```

ScreenResy saves the display mode after all requested changes succeed. If a step fails, it tries to restore the previous settings and reports any recovery failure. If Windows cannot identify the primary display, use `--list` and specify the display with `-m`.

| Exit code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | Invalid arguments |
| 2 | Display detection or a settings change failed |

## Good to know

- **Scale** uses the same undocumented Windows request the Settings app uses, because Windows has no public API for it. It has worked unchanged since Windows 10, but a future Windows version could break it. Resolution and refresh rate use documented APIs.
- The highest scale a display allows depends on its resolution, so ScreenResy sets the resolution first and the scale second.
- **Before Windows 11 24H2**, a console window flashes briefly when you open the ScreenResy window from Explorer. Newer versions of Windows don't show it.
- In a terminal, `ScreenResy` with no arguments opens the window and the terminal waits until you close it.

## What's new

### 3.0.1

- Fix: A failed command no longer saves a new resolution before the scale change succeeds.
- Fix: Revert restores the settings that were active before the change, including temporary settings.
- Fix: A failed countdown now triggers an immediate revert.
- Fix: The confirmation window shows scale choices for the new resolution.
- Fix: ScreenResy asks you to select a display when it cannot identify the primary one.
- Fix: Uninstall leaves existing PATH entries alone.
- Fix: Release builds preserve unrelated files in the output folder.

### 3.0.0

- **Windows installer:** Added an Inno Setup 6 installer (`ScreenResy-3.0.0-Setup.exe`) alongside the portable `ScreenResy.exe`, with optional `PATH` registration and per-user or all-users install.
- **Application icon:** Added a native multi-resolution icon for the exe, window, taskbar and installer.
- **Zero-flicker mode confirmation:** Confirming "Keep changes" in the window now saves the active mode to the registry without triggering a second modeset, and CLI requests that match the current mode persist cleanly without unnecessary flicker or refresh-rate resets.
- **Window reliability fixes:** Fixed the Apply button staying disabled after picking a mode when the previous resolution wasn't listed; added automatic refresh on `WM_DISPLAYCHANGE`; clamped the main window and centered the revert dialog inside the monitor work area so they never end up off-screen.
- **Efficiency & CLI polish:** Eliminated heap allocations and sorting during mode validation and common CLI output; buffered `--list` output per line; added `--option=value` syntax, optional `%` and `Hz` suffixes, `--list -m <display>`, stricter numeric validation, link-time optimization (`/LTCG`), and a C unit test suite.

### 3.0

- Rewritten in C against the Windows API. ScreenResy no longer needs .NET: the download went from 44 MB to about 160 KB, and it starts several times faster.
- Everything else works as in 2.0.

### 2.0

- Lists of supported resolutions, refresh rates and scales instead of free-text boxes, showing the current settings.
- Keep-or-revert confirmation after a mode change.
- Multiple displays: choose one in the window or with `-m`.
- Refresh rate can be set (`-r`).
- `--list`, `--help` and `--version`.
- Resolution, scale and refresh rate can each be set alone. In 1.01, giving only some of them made the change and then reported "Invalid arguments".
- Clear error messages and exit codes. 1.01 reported success even when Windows refused the change, and crashed on non-numeric input in the window.
- A scale Windows doesn't offer (say 110) is refused. 1.01 silently set 100%.
- No longer sends an Enter keystroke to whichever window has the focus after a command-line run.
- Resolution changes from the command line now survive a restart, as scale changes always did.
- Sharp at every display scale.

## Building

ScreenResy is plain C (C11) and uses only the Windows API. Building it needs [CMake](https://cmake.org/download/) and Visual Studio with the "Desktop development with C++" workload. Building the installer also uses [Inno Setup 6](https://jrsoftware.org/isinfo.php).

```
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

To build the portable exe, portable zip and installer together into `dist/`:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-release.ps1
```

| File | Contents |
| --- | --- |
| `src/main.c` | Entry point: window with no arguments, command line otherwise. |
| `src/display.c` | Reads and changes resolution, refresh rate and scale. |
| `src/commandline.c` | The command line. |
| `src/window.c` | The window and the keep-or-revert dialog. |
| `src/ScreenResy.rc` | Dialog layouts, icon, version information and the manifest. |
| `src/ScreenResy.ico` | Multi-resolution application icon. |
| `src/version.h` | The version number. |
| `tests/test_screenresy.c` and `tests/fake_windows.h` | Tests for parsing, simulated monitors, rollback and hidden dialog controls. |
| `installer/ScreenResy.iss` | Inno Setup 6 Windows installer script. |
| `scripts/build-release.ps1` | Builds and packages the portable exe, zip and installer. |

## License

[GPL-3.0](LICENSE)
