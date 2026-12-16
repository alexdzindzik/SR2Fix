# SR2Fix

**English** | [Português (Brasil)](README.pt-BR.md)

A fix for the PC version of Saints Row 2 (`SR2_pc.exe`, 32-bit, DirectX 9), written from scratch in C++. It works as a proxy `dinput8.dll`: every correction is applied in memory while the game runs. No game file is modified, and the Steam DRM is left alone.

> Work in progress. It has been tested on a single PC, so expect rough edges. The log is only in Portuguese for now.

## What it does

- **Timing and frame pacing:** own FPS limiter with steady frame times, fix for the clock bug that speeds the game up on some PCs, and removal of the pauses the game inserts after each frame.
- **Stability:** fixes a handle leak and a crash in animation blending, and writes a log and a minidump when the game crashes.
- **Loading:** preloads the game packages into the Windows file cache and can skip the logo videos.
- **Window:** borderless window, stable Alt+Tab, and your monitor's resolution in the video menu.
- **Image:** sharper and softer shadows, full-resolution ambient occlusion, anisotropic filtering, sharp HUD fonts, longer draw distance, optional color grading, and adjustable bloom, blur and cutscene bars.
- **Camera:** on-foot presets, field of view, an alternative car camera, and control over auto-centering and the handbrake swing.
- **Controller:** Xbox button icons that switch automatically with the keyboard, plus shortcuts.
- **In-game panel:** F4, or Back + D-pad down, changes the options while you play. It is available in English and Portuguese (`[Overlay] Language`, or the Panel page).

Each feature has its own switch in `sr2fix.ini`. The full list is in the [changelog](CHANGELOG.md), and how each one works is in the [technical notes](docs/technical.md).

## Compatibility

| Executable | Status |
|---|---|
| GOG | Where most testing happens. The game can use 4 GB of memory. |
| Steam | Same game build. Limited to 2 GB, so `Auto` settings pick lighter values. The newest options have not been retested on it. |

Keep the game at 60 FPS: its physics misbehaves above that.

## Install

1. Download the zip from the [latest release](https://github.com/alexdzindzik/SR2Fix/releases/latest) and extract it.
2. Close the game.
3. Open PowerShell in the extracted folder and run:

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\install.ps1 -Language en
```

The script finds the Steam installation by itself. For any other copy, such as GOG, add `-GamePath "C:\path\to\Saints Row 2"`. An existing `sr2fix.ini` is kept. The script refuses to run if the folder already has a `dinput8.dll` from something else.

To install by hand, copy `dinput8.dll` and `config\sr2fix.en.ini` to the game folder and rename the ini to `sr2fix.ini`.

The release settings also turn on color grading (F10) and maximum model detail (F7), which are off in the source code defaults. The `[Night]` options stay off because their in-game test is not finished.

### Optional files

With [Python](https://www.python.org/) plus `numpy` and `Pillow`, the installer also generates the sharp fonts, the draw distance tables and the button icons. Without it, the game uses its originals. The scripts read the packages of your own copy of the game and write edited copies to `sr2fix_files`. The original packages are never changed. You can also run them yourself:

| Script | What it generates |
|---|---|
| `python tools\font_hd.py <game folder>` | Sharp HUD fonts |
| `python tools\lod_files.py <game folder>` | Longer draw distance for cars and trees, lighter fog, purple sunset |
| `python tools\button_icons.py <game folder>` | Correct A and X button icons |
| `python tools\night_files.py <game folder>` | Night tables, used when `[Night] Tables=1` (the installer does not run it) |

## Build

You need Visual Studio 2022 (or its Build Tools) with the C++ toolset, CMake, and the Windows SDK.

```powershell
cmake --preset x86
cmake --build --preset release
ctest --preset release
```

The tests run in a temporary folder and never touch the game folder.

To install your own build, run `.\tools\install.ps1 -Language en` from the project folder.

## What changes in the game folder

Only new files are added:

- `dinput8.dll` and `sr2fix.ini`
- `sr2fix.ini.bak`, the panel's backup of your settings
- `sr2fix.log`, `sr2fix.prev.log` and the `crashes` folder
- `sr2fix_files`, the generated files listed above
- `sr2fix_memtrack.csv`, only if you turn on the memory meter

## Uninstall

```powershell
.\tools\uninstall.ps1        # removes the DLL and sr2fix.ini
.\tools\uninstall.ps1 -All   # also removes the logs and the crashes folder
```

Then delete `sr2fix_files` and `sr2fix.ini.bak` by hand if they exist. If you picked a resolution that only the fix adds to the menu, choose another one before uninstalling.

To turn off a single feature, set its option to the original value in `sr2fix.ini`. The comments there say which one it is.

## Legal

This is an unofficial fan project, not affiliated with or endorsed by the owners of Saints Row. It contains no game files, and you need your own copy of the game. The code is released under the [MIT license](LICENSE).
