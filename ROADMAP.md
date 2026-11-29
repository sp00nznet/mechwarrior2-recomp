# Roadmap

## Now

- **The cockpit HUD.** The sim draws only its message bars over the 3D: no
  radar, heat, damage or targeting. Nothing has been found missing yet (the one
  file the sim looks for and does not find, `mercs.hud`, is a saved setting).
- **The window, settings and pad**, on pcrecomp's shared presenter:
  `present_attach` for the window (F11/Alt+Enter, the F10 menu, the ini) and
  `present_pad_read` for an Xbox pad driving the game's joystick input
  (throttle and torso twist; the sim reads winmm's `joyGetPosEx`, which a
  shim can answer from the pad). Until then gpu3d draws into the game's own
  window at its size, with no F11 or resizing; that has not been tried on a
  desktop yet. Everything measured so far is offscreen (`--headless --res WxH`).
- **Hor+ edges.** The 3D widens to the picture's shape (16:9 at 1920x1080,
  21:9 at 2560x1080), with the sim's object culling widened to match. At the
  far right the cloud deck stops short of the edge (the sky has a reach of its
  own); the sky colour shows there.

## Next

- Sound: why Miles is silenced, then Miles 3/4 on the host's mixer and the CD
  music from `cdda/`.
- Smacker: the cutscenes and the shell's little movies.
- *Ghost Bear's Legacy* and *Mercenaries* into a mission (their sims sit at
  other addresses: Hor+'s culling is MW2's only).

## Out of scope

- The Glide (`ZGLIDE.DLL`) and Rendition (`ZREDLINE.DLL`) plugins: refused,
  never lifted. The Direct3D 5 plugin is the one the GPU path renders.
- Multiplayer (ActiveNet: `ANET2.DLL`, `NETSHELL.DLL`, `NETMECH.EXE`).
