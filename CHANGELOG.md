# Changelog

All notable changes. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added

- **The 3D on the GPU.** `d3d5.c` hands the sim's Direct3D 5 `DrawPrimitive`
  triangles to pcrecomp's `gpu3d` (Direct3D 11, needs pcrecomp#223). They are
  drawn at the size of the picture, with 4x MSAA and 16x anisotropic
  filtering, and the sim's 2D is composited over them. About 50 frames a
  second at 1920x1080 on an RX 6700; the software path managed 3 to 4.
  `--classic` keeps the original software 3D at 640x480.
- **Hor+.** By default the 3D is as wide as the picture's shape. The renderer
  plugin's clip rectangle, the sim's object culling and its sky-colour fill are
  widened to match. `--wide X` sets the factor (`1`: 4:3).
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
