# Bring-up

## What is in the Titanium Trilogy

Three CD images, each a raw 2352-byte-sector image (IsoBuster) whose `.cue`
lists one ISO 9660 data track and the redbook music after it:

| Disc | Data | CD audio | Launcher |
|---|---|---|---|
| `MW2_TT_1` | 1,774 files, 287 MB | 18 tracks | `MW2WIN.EXE` |
| `GBL_TT_2` | 1,673 files, 330 MB | 17 tracks | `GBLWIN.EXE` |
| `MERCS_TT_3` | 1,841 files, 298 MB | 21 tracks | `MERCSWIN.EXE` |

The images carry their audio tracks; `tools/gamefiles.py` writes them to
`game/<title>/cdda/trackNN.raw` (44.1 kHz 16-bit stereo PCM).

The installer is InstallShield 5, but the game files are loose on the disc:
`INSTALL/DATA` (shared data, Miles, Smacker, help) and two builds, `8BIT`
(the 1996-97 256-colour Windows 95 release) and `16BIT` (Titanium's
high-colour one). The install is `DATA` with `16BIT` over it. Nothing was
pre-patched: no crack or no-CD loader on any disc, and the CD check is kept as
shipped.

### The binaries (16BIT)

| File | What | Notes |
|---|---|---|
| `*WIN.EXE` | launcher: CD check, window, then `ShellMain` / `SimMain` in turn | **Shrinker**-compressed (Blink Inc, Lee Hasiuk, "Licensed to Activision"); 16 KB packed |
| `MW2SHELL.DLL` | the shell: menus, 'Mech lab, briefings, Smacker movies | VC5; exports `ShellMain`, `ShellWindowProc`. One build per title |
| `MERCSW.DLL` | the sim, the Mercenaries engine | VC5; `SimMain`, `SimWindowProc`. All three Titanium games run on it |
| `BATTLE.DLL` | the older (1997) MW2 sim | shipped in `16BIT` but not loaded by the Titanium launcher |
| `PLUGIN\DX5DRAW.DLL` | renderer: **Direct3D 5** (IDirect3D2, Device2, Viewport2, Texture2; HAL/RGB/MMX/Ramp devices) | identical on all three discs |
| `PLUGIN\ZGLIDE.DLL` | renderer: **3dfx Glide 2** (`glide2x.dll`) | not lifted, refused at load |
| `PLUGIN\ZREDLINE.DLL` | renderer: **Rendition Vérité** (RRedline) | not lifted, refused at load |
| `ANET2.DLL`, `NETSHELL.DLL`, `NETMECH.EXE`, `MERCNET.EXE` | ActiveNet multiplayer (modem, serial, IPX, TCP) | Shrinker-compressed; not lifted: single player only |
| `WAIL32.DLL` / `MSS32.DLL` | Miles Sound System 3 / 4 | shimmed (silent) |
| `SMACKW32.DLL` | Smacker video (`SMK\*.SMK` on the disc) | shimmed (no movie opens) |

No DirectPlay in the Titanium builds (the old `MW2.DLL` imports it);
multiplayer is ActiveNet. Music is the CD's redbook audio over MCI `cdaudio`.

## The pipeline

1. `tools/gamefiles.py`: the ISO 9660 tree and the audio tracks out of each
   raw image, the install laid out, the launcher unpacked by pcrecomp's
   `emu_unpack.py --stop-at 0x401A00` (Shrinker's stub emulated in Unicorn,
   headless; it maps its own file and decompresses over its own section, so
   the OEP is the first instruction above the stub: 0x401DC0).
2. `tools/rebase.py`: launcher at 0x00400000, shell 0x10000000, sim
   0x10200000, `DX5DRAW` 0x10600000.
3. `tools/catalog.py`: pcrecomp `disasm32` per module.
4. `run_lift.py`: one program per title, every module in one dispatch table.

## Walls, and their fixes

Every one is in `src/runtime/host.c` unless named.

- **The host's own flags reached the game.** msvcrt's `__getmainargs` and the
  launcher's `__p__acmdln` gave the guest the host's command line; the
  launcher took it as a sim command line and skipped the shell. Fixed with
  `native32_set_command_line` and a `__p__acmdln` shim.
- **`sscanf` with 39 arguments** (the sim's mission world line) is more than
  native32's 24-word bridge copies: a host `sscanf` forwards 48.
- **The CD.** The launcher wants `?:\INSTALL\HERV.DRV` on a `DRIVE_CDROM`. A
  first version gave the disc tree a drive letter with `DefineDosDevice`;
  that is visible to the whole logon session and leaked a letter per killed
  run, so it is gone. Now the process alone sees an extra letter
  (`GetLogicalDriveStringsA`, `GetDriveTypeA`) and the six calls that open
  files map paths on it into `game/<title>`.
- **The shell's palette.** The shell draws in a GDI window through an 8-bit
  palette sized by `GetDeviceCaps(SIZEPALETTE)`: the display is reported as a
  palettized 8-bit one, and the system-palette calls answer as such.
- **BitBlt's return value.** The shell's GDI window counts a present as good
  when `BitBlt` returns the blit's height; Windows 95 did, today's returns 1,
  so the shell called its window mode unusable ("vdriver error", exit 2).
- **The sim's GDI mode** (used for a moment at sim start) allocates w x h and
  this 16-bit build fills it at two bytes a pixel: that one allocation is
  doubled (`MW2_GDI_FRAME_ALLOC`, per title). Its teardown also `HeapFree`s
  a DIB section's bits, which Windows 95 shrugged off; such frees are refused.
- **Fullscreen or windowed.** The sim runs its DirectDraw + plugin path only
  when the screen is no bigger than 640x480: `GetSystemMetrics` reports the
  game's own mode.
- **Direct3D 5** for `DX5DRAW`: `d3d5.c` (IDirect3D/2, Device/Device2,
  Viewport2, Material/2, Texture/2, texture handles) over `raster.c`, the
  GTA2 recomp's software rasterizer, ported to softdd's surfaces and given
  8-bit palettized textures.
- **Input** on a private desktop: the shell and sim read `GetCursorPos`,
  `GetAsyncKeyState` and `GetKeyState` (no DirectInput), which the script
  drives; keys go to an open dialog first (QuickTips, Trials of Grievance).

## Next

- The cockpit HUD (not drawn yet), and steering the 'Mech from a script.
- Sound: Miles 3/4 on the host's mixer; the CD music from `cdda/`.
- Smacker: a decoder for the cutscenes and the shell's little movies.
- GBL and Mercenaries into a mission.
- A presenter (as RA2 and Gunman have) and a GPU backend behind `raster.h`.
