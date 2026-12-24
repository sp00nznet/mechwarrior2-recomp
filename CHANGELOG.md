# Changelog

All notable changes. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Fixed

- softdd: text and pictures the game draws with GDI on an 8-bit surface get
  the current palette. The surface kept the colors it was made with, often
  from before the palette was set. Found by
  [@CodaLilitari](https://github.com/CodaLilitari) (sp00nznet/swgb-recomp#8).

## [0.1.0] - 2026-12-04

### Added

- `Setup.cmd` (`tools/setup.ps1`): unpacks your MechWarrior 2 disc image,
  rebases, catalogs, lifts and builds, and leaves a MechWarrior 2 shortcut;
  `-Yes` and `-GameDir` for recomp-launcher, whose installer
  (`launcher/launcher.json`, `.github/workflows/installer.yml`) is on each
  release.
- **The 3D on the GPU.** `d3d5.c` hands the sim's Direct3D 5 `DrawPrimitive`
  triangles to pcrecomp's `gpu3d` (Direct3D 11, pcrecomp#223). They are
  drawn at the size of the picture, with 4x MSAA and 16x anisotropic
  filtering, and the sim's 2D is composited over them. About 40 frames a
  second at 1920x1080 on an RX 6700 (offscreen); the software path manages 2.6.
  `--classic` keeps the original software 3D at 640x480.
- **Hor+.** By default the 3D is as wide as the picture's shape. The renderer
  plugin's clip rectangle, the sim's object culling and its sky-colour fill are
  widened to match. `--wide X` sets the factor (`1`: 4:3).
- **The sim's clock.** Miles' timers run, their callbacks on the game's thread as they come
  due: the sim counts its time on one, so missions had stood still, and the cockpit HUD
  (radar, compass, weapons, heat, speed, damage) now draws.
- **The window**: pcrecomp's presenter (`present_attach`): F10's menu, F11 and Alt+Enter,
  the window's place and `mw2recomp.ini`. gpu3d follows its size and Hor+ its shape.
- **Real input** when played (no `--keys` input steps): the keyboard, and the mouse mapped
  into the game's picture.
- **The Xbox pad as the joystick** (winmm `joyGetPosEx`), with its bindings added to the
  sim's `INPUTW.MAP`: steer, throttle, torso twist and tilt, fire, cycle, target, jump.
- The lifted C is optimised by default (`PCRECOMP_GEN_OPT`): 33 -> 40 fps at 1920x1080.
- `--res WxH` (the headless picture's size), `--msaa N`, `--filter`.
- `cmp=FILE` in `--keys`: the next 3D frame drawn by both renderers.
- A frame-rate log every 5 s, and a census of what the game asks of Direct3D
  and DirectDraw, printed by the watchdog.
- `docs/remaster.md`, `ROADMAP.md`, this file.

## [0.1.0-dev] - 2026-11-23

### Added

- All three Titanium Trilogy games lifted with 0 errors; *MechWarrior 2* plays
  from its title screen into an Instant Action mission, in the cockpit, on a
  software Direct3D. *Ghost Bear's Legacy* reaches its pilot roster and
  *Mercenaries* its title screen (`docs/bringup.md`).
