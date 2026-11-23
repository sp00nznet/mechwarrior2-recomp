# MechWarrior 2: Titanium Trilogy — Static Recompilation

Static recompilation of **MechWarrior 2** as Activision shipped it in the
**Titanium Trilogy** (1998): *MechWarrior 2: 31st Century Combat*, *Ghost
Bear's Legacy* and *MechWarrior 2: Mercenaries*, the Windows 95 high-colour
builds, from their shipping executables and DLLs to native C. Each game builds
from your own disc into its own `mw2recomp.exe`, `gblrecomp.exe` or
`mercsrecomp.exe`.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain
(branch `mw2`). The family: the first MechWarrior (1989, DOS) is recompiled in
[mechwarrior1-recomp](https://github.com/sp00nznet/mechwarrior1-recomp), and
MechWarrior 3 in [mechwarrior3-recomp](https://github.com/sp00nznet/mechwarrior3-recomp).

![In the cockpit](docs/screenshots/cockpit.png)

## Getting Started

You need **your own copy**: the three Titanium Trilogy discs (as `.iso`/`.bin`
images with their `.cue`, raw 2352-byte sectors as IsoBuster writes them, or
2048-byte ISOs), Windows 10 or 11, and about 6 GB free. Nothing from the game
is in this repository or downloaded for you.

Prerequisites: **Python 3.10+** with `pefile`, `capstone`, `unicorn` and
`Pillow`, **Visual Studio 2022** (or its Build Tools) with *Desktop development
with C++*, **CMake 3.20+** and **Ninja**, and pcrecomp's `mw2` branch beside
this folder as `tools`:

```
somewhere\mechwarrior2-recomp\
somewhere\tools\              <- pcrecomp, branch mw2
```

### Step by step

```bat
:: 0. the toolkit
git clone -b mw2 https://github.com/sp00nznet/pcrecomp ..\tools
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

**v0.1.0-dev, bring-up.** All three games lift with 0 errors. *MechWarrior 2*
runs from its title screen through Instant Action into a mission, in the 3D
cockpit, drawn by the game's own Direct3D renderer on a software Direct3D.
*Ghost Bear's Legacy* reaches its pilot roster and *Mercenaries* its title
screen.

| | MechWarrior 2 | Ghost Bear's Legacy | Mercenaries |
|---|---|---|---|
| Functions found (`disasm32`, no IDA) | 7,310 | 7,411 | 9,686 |
| Code coverage: launcher / shell / sim / renderer | 83 / 94 / 97 / 94 % | 83 / 95 / 97 / 94 % | 83 / 97 / 97 / 94 % |
| Lifted to C | 7,310, 0 errors | 7,411, 0 errors | 9,686, 0 errors |
| Imports bound | 600, 0 unresolved | builds and binds | builds and binds |
| Furthest point | **a mission, in the cockpit** | Sibko roster (shell) | title screen |

What is missing is in [docs/bringup.md](docs/bringup.md): the cockpit HUD is
not drawn yet, there is no sound (Miles is silenced) or music (the CD audio
answers but plays nothing), and cutscenes are skipped (no Smacker decoder yet).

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
`d3d5.c` over a software rasterizer (`raster.c`, from the GTA2 recomp), and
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
```

`CD_DRIVE=E` uses a real drive (your disc, or a mounted image) instead of the
disc tree in `game\`.

## Documentation

- [docs/bringup.md](docs/bringup.md): what is in the trilogy, the walls hit so far and their fixes, and what is next

## Contributors

See [CONTRIBUTING.md](CONTRIBUTING.md). No outside contributions yet.

## License

MIT for this repository's own code ([LICENSE](LICENSE)). MechWarrior 2 and its
expansions are © Activision; none of their files, and nothing generated from
them, is in this repository ([NOTICE.md](NOTICE.md)).
