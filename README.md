# MechWarrior 2: Titanium Trilogy — Static Recompilation

Static recompilation of **MechWarrior 2** as Activision shipped it in the
**Titanium Trilogy** (1998): *MechWarrior 2: 31st Century Combat*, *Ghost
Bear's Legacy* and *MechWarrior 2: Mercenaries*, the Windows 95 high-colour
builds, from their shipping executables and DLLs to native C. Each game builds
from your own disc into its own `mw2recomp.exe`, `gblrecomp.exe` or
`mercsrecomp.exe`.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain
(main, from pcrecomp#223: the GPU renderer, `runtime/gpu3d`). The family: the first MechWarrior (1989, DOS) is recompiled in
[mechwarrior1-recomp](https://github.com/sp00nznet/mechwarrior1-recomp), and
MechWarrior 3 in [mechwarrior3-recomp](https://github.com/sp00nznet/mechwarrior3-recomp).

![In the cockpit, on the GPU at 1920x1080, Hor+](docs/screenshots/cockpit-1080p.png)

## Getting Started

You need **your own copy**: the three Titanium Trilogy discs (as `.iso`/`.bin`
images with their `.cue`, raw 2352-byte sectors as IsoBuster writes them, or
2048-byte ISOs), Windows 10 or 11, and about 6 GB free. Nothing from the game
is in this repository or downloaded for you.

### Installer

1. Download `MW2-Recomp-Installer-windows-x64.exe` from the
   [latest release](https://github.com/sp00nznet/mechwarrior2-recomp/releases/latest).
   It isn't signed: if Windows SmartScreen asks, click **More info**, then
   **Run anyway**.
2. Choose the folder holding your MechWarrior 2 disc image (`MW2_TT_1.iso`,
   with its `.cue` for the CD music; unzip it first if it came as a `.zip`),
   then **Build**. It fetches this repository and pcrecomp as source, installs
   Python and the Visual Studio Build Tools if they are missing (Windows asks
   for permission once) and runs `Setup.cmd`. Nothing from the game is
   downloaded.
3. Click **Play**.

### Setup.cmd

Double-click **`Setup.cmd`** in a download of this repository. It checks for
Python with `pefile`, `capstone` and `unicorn`, pcrecomp (beside this folder
as `..\tools`, cloned there if missing) and the Visual Studio 2022 C++
compiler, and asks before installing any of them. Then it unpacks the
MechWarrior 2 disc image (`Setup.cmd -GameDir <folder>` skips the question,
`-Yes` answers yes), rebases, catalogs, lifts and builds, and leaves a
**MechWarrior 2** shortcut in the folder. A rerun skips finished steps; the
details go to `setup.log`. From a fresh clone on an 8-core Windows VM it
took about 6 minutes, then the game reached its title screen. It runs steps
0 to 5 below for MechWarrior 2;
Ghost Bear's Legacy and Mercenaries are built by hand, with the same steps
and their own discs.

Prerequisites: **Python 3.10+** with `pefile`, `capstone`, `unicorn` and
`Pillow`, **Visual Studio 2022** (or its Build Tools) with *Desktop development
with C++*, **CMake 3.20+** and **Ninja**, and pcrecomp beside this
folder as `tools`:

```
somewhere\mechwarrior2-recomp\
somewhere\tools\              <- pcrecomp
```

### Step by step

```bat
:: 0. the toolkit
git clone https://github.com/sp00nznet/pcrecomp ..\tools
py -3 -m pip install --user pefile capstone unicorn pillow

:: 1. your discs -> game\MW2, game\GBL, game\MERCS (+ the installed layout and
::    the unpacked launchers in work\). Nothing is mounted or run.
py -3 tools\gamefiles.py D:\images\MW2_TT_1.iso D:\images\GBL_TT_2.iso D:\images\MERCS_TT_3.iso

:: 2-4. per title (MW2, GBL, MERCS): rebase, catalog, lift
py -3 tools\rebase.py --title MW2
py -3 tools\catalog.py --title MW2
py -3 run_lift.py --title MW2

:: 5. the hosts -> build\mw2recomp.exe (and gbl/mercs for what is lifted)
build.cmd
```

Then `build\mw2recomp.exe --run`. On a machine with
[recomp-netlab](https://github.com/sp00nznet/recomp-netlab), `netlab build
mechwarrior2-recomp` builds all three on the farm instead; the lifted C goes
over, the game does not.

## Status

**v0.1.0, playable.** All three games lift with 0 errors. *MechWarrior 2*
runs from its title screen through Instant Action into a mission, in the 3D
cockpit, with its HUD. The game's own Direct3D renderer draws it on the GPU
(Direct3D 11) at any resolution, widescreen as Hor+, at about 40 frames a
second at 1920x1080. It plays in a window with the presenter's F10 menu and
fullscreen, from the real mouse and keyboard or an Xbox pad. The original
draws it in software at 640x480 and 2.6 frames a second.
*Ghost Bear's Legacy* reaches its pilot roster and *Mercenaries* its title
screen.

| | MechWarrior 2 | Ghost Bear's Legacy | Mercenaries |
|---|---|---|---|
| Functions found (`disasm32`, no IDA) | 7,310 | 7,411 | 9,686 |
| Code coverage: launcher / shell / sim / renderer | 83 / 94 / 97 / 94 % | 83 / 95 / 97 / 94 % | 83 / 97 / 97 / 94 % |
| Lifted to C | 7,310, 0 errors | 7,411, 0 errors | 9,686, 0 errors |
| Imports bound | 600, 0 unresolved | builds and binds | builds and binds |
| Furthest point | **a mission, in the cockpit** | Sibko roster (shell) | title screen |

What is missing is in [ROADMAP.md](ROADMAP.md): there is no sound (Miles is silenced) or music (the CD audio
answers but plays nothing), and cutscenes are skipped (no Smacker decoder yet).

## What the remaster adds

Every addition is on by default; `--classic` gives the original.

- **The 3D on the GPU.** The sim's Direct3D 5 triangles are drawn with Direct3D
  11 through pcrecomp's `gpu3d` at the size of the picture. It uses 4x MSAA and
  16x anisotropic filtering over mipmaps (`--msaa N`, `--filter game|...`).
  Measured at about 40 frames a second at 1920x1080 on an RX 6700, offscreen
  (the sim is the limit); the software path manages 2.6.
- **Hor+.** A wider picture shows more to the sides. The sim's culling and
  the renderer's clipping are widened to match, so mountains off
  the 4:3 edges are drawn. `--wide X` sets the factor, and `--wide 1` gives
  4:3.
- **The window, the mouse, the keyboard and the pad.** The window is
  pcrecomp's presenter's: F10's settings menu, F11 or Alt+Enter for
  fullscreen, its place remembered in `mw2recomp.ini`. The real mouse and
  keyboard are read. An Xbox pad is the game's joystick: the left stick steers
  and works the throttle, the right stick twists and tilts the torso, and A
  fires.
- **The sim's clock and its HUD.** Miles' timers run, so the mission moves and
  the cockpit HUD is drawn. Both stood still while every Miles call answered
  nothing.
- **A same-frame check.** `--keys "...,60:cmp=F"` draws one frame with both
  renderers (`F-soft.bmp`, `F-gpu.bmp`).

How it works, what the game asks of Direct3D, and how it was measured:
[docs/remaster.md](docs/remaster.md).

| Original (software, 640x480) | Remaster (GPU, the same frame) |
|---|---|
| ![software](docs/screenshots/compare-soft.png) | ![GPU](docs/screenshots/compare-gpu.png) |

![21:9 at 2560x1080](docs/screenshots/cockpit-2560x1080.png)

| In a window, F11 to fullscreen | F10's menu |
|---|---|
| ![fullscreen](docs/screenshots/window-fullscreen.png) | ![menu](docs/screenshots/window-menu.png) |

## Screenshots

Taken headlessly by the recompiled game, from its own frame buffer.

| | |
|---|---|
| ![Title](docs/screenshots/main-menu.png) | ![Instant Action](docs/screenshots/instant-action.png) |
| ![Ghost Bear's Legacy](docs/screenshots/gbl-sibko-roster.png) | ![Mercenaries](docs/screenshots/mercs-title.png) |

## How it works

Each game is a Shrinker-compressed launcher (`MW2WIN.EXE`, `GBLWIN.EXE`,
`MERCSWIN.EXE`) that checks for the CD, then alternates between two DLLs: the
shell (`MW2SHELL.DLL`: menus, 'Mech lab, briefings) and the sim (`MERCSW.DLL`,
the Mercenaries engine, which all three Titanium games run on). The sim draws
3D through a renderer plugin from `PLUGIN\`: `DX5DRAW.DLL` (Direct3D 5),
`ZGLIDE.DLL` (3dfx Glide) or `ZREDLINE.DLL` (Rendition). The launcher, shell,
sim and `DX5DRAW` are lifted; the other two plugins are refused, never run.

The launcher is unpacked by emulating Shrinker's stub headless
(pcrecomp `tools/drm/emu_unpack.py --stop-at`); the four modules are rebased
apart and lifted as one program per game. The host answers DirectDraw with
softdd (the 640x480 modes in a window, the desktop untouched), Direct3D 5 with
`d3d5.c` on pcrecomp's `gpu3d` (Direct3D 11), or with `--classic` over a
software rasterizer (`raster.c`, from the GTA2 recomp), and
serves the disc tree to the game as a CD-ROM drive inside the process only.
The shell's 8-bit GDI frames and the sim's 16-bit DirectDraw frames both reach
the frame hook for screenshots.

## Usage

```
build\mw2recomp.exe                         map and bind the four modules, then stop
build\mw2recomp.exe --run                   play (a window)
build\mw2recomp.exe --run --headless        on a private desktop of its own, muted
  --keys "10:click:320:340,18:enter,26:click:315:410,60:shot=cockpit.bmp"
                                            scripted input and screenshots
  --watchdog S   --frames N   --sound   --files   --native-trace   --peek ADDR:LEN
  --classic                                 the original: software 3D at 640x480
  --res WxH                                 headless: the picture's size (1920x1080)
  --wide X                                  Hor+ factor (default: the picture's shape; 1: 4:3)
  --msaa N   --filter game|nearest|bilinear|trilinear|anisotropic
  --fullscreen   --windowed   --vsync 0|1   --no-pad
```

Played, the window takes F10 (settings), F11 and Alt+Enter (fullscreen). The
pad's buttons are in [docs/remaster.md](docs/remaster.md).

`CD_DRIVE=E` uses a real drive (your disc, or a mounted image) instead of the
disc tree in `game\`.

## Documentation

- [docs/bringup.md](docs/bringup.md): what is in the trilogy, the walls hit so far and their fixes
- [docs/remaster.md](docs/remaster.md): the 3D on the GPU, Hor+, and how they were checked
- [ROADMAP.md](ROADMAP.md) and [CHANGELOG.md](CHANGELOG.md)

## Contributors

See [CONTRIBUTING.md](CONTRIBUTING.md). No outside contributions yet.

## License

MIT for this repository's own code ([LICENSE](LICENSE)). MechWarrior 2 and its
expansions are © Activision; none of their files, and nothing generated from
them, is in this repository ([NOTICE.md](NOTICE.md)).
