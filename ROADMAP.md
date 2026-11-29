# Roadmap

## Now

- **The cockpit's target display** (the black box at the bottom left) is
  black in both renderers with no target; with one it is untested.
- **The pad in the shell.** The pad drives the 'Mech; the shell's menus are
  still the mouse's.
- **A window on a hybrid or VM display.** Where the GPU drives no display, each
  frame is copied across adapters at the present (6-7 fps at 1088x612 on the
  testbox VM). A GPU that drives the display has no such copy, but a readback
  path for the hybrid case would help.
- **Hor+ edges.** The 3D widens to the picture's shape (16:9 at 1920x1080,
  21:9 at 2560x1080), with the sim's object culling widened to match. At the
  far right the cloud deck stops short of the edge (the sky has a reach of its
  own); the sky colour shows there.

## Next

- Sound: the host answers Miles (wail32) itself and opens no driver, so it is
  silent; its timers now run. Next, Miles 3/4's samples on the host's mixer,
  and the CD music from `cdda/`.
- Smacker: the cutscenes and the shell's little movies.
- *Ghost Bear's Legacy* and *Mercenaries* into a mission (their sims sit at
  other addresses: Hor+'s culling is MW2's only).

## Out of scope

- The Glide (`ZGLIDE.DLL`) and Rendition (`ZREDLINE.DLL`) plugins: refused,
  never lifted. The Direct3D 5 plugin is the one the GPU path renders.
- Multiplayer (ActiveNet: `ANET2.DLL`, `NETSHELL.DLL`, `NETMECH.EXE`).
