# The remaster: MechWarrior 2's 3D on the GPU

The sim draws its 3D through a renderer plugin, `DX5DRAW.DLL`, which uses
**Direct3D 5**. Running it on today's Windows needs an answer to that Direct3D,
because today's DirectDraw has no hardware 3D. The bring-up's answer was a
software rasteriser (`raster.c`, from the GTA2 recomp) at 640x480: 3 to 4
frames a second, 95% of each frame spent in the rasteriser. The remaster draws
the same triangles with Direct3D 11 at the size of the picture, through
pcrecomp's `runtime/gpu3d` (pcrecomp#223, `docs/GPU3D.md` there).
`--classic` keeps the original software path.

## What the game asks of Direct3D

`d3d5.c` counts every call; the watchdog prints the census. In an Instant
Action mission:

| | |
|---|---|
| Interface | `IDirect3D2` / `IDirect3DDevice2`, `DrawPrimitive` (no execute buffers, no `DrawIndexedPrimitive`) |
| Vertices | `D3DVT_TLVERTEX` only: the sim transforms, lights and projects them itself |
| Primitives | triangle lists only, with `D3DDP_DONOTCLIP` |
| Textures | 128x128 and 64x64, 16-bit 5-6-5 and 4-4-4-4 (alpha) |
| States | per draw: the texture, its address mode (wrap or clamp), alpha blending on or off (`SRCALPHA`/`INVSRCALPHA`). Set once: no z-buffer (`ZENABLE` 0, the sim sorts), Gouraud, perspective-correct, the colour key, nearest or bilinear filtering, no culling, no fog, modulate |
| Clears | none: the sim fills its view with a screen-sized quad |

The plugin clips every polygon to a 2D rectangle of its own (the screen), then
hands Direct3D the pieces.

## The path

- **`d3d5.c`**: `DrawPrimitive` hands the TL vertices and a state block built
  from the render states to `gpu3d_triangles`.
- **The frame's 2D**: at a frame's first 3D draw, the back buffer becomes the
  layer under the 3D, and the view is filled with a key value. Whatever the sim
  draws after that (the message bars) is the layer over the 3D, with the key's
  pixels as holes.
- **`softdd.c`**: opens gpu3d on the game's window (offscreen when headless,
  at `--res`), presents through it, and frees GPU textures with their surfaces.
- **Shots**: `--keys "...,60:shot=F.bmp"` writes the GPU picture at its full
  size. `cmp=F` draws the next 3D frame with both renderers, giving
  `F-soft.bmp` (the original, 640x480) and `F-gpu.bmp`.
- **Options**: `--msaa N` (default 4) and `--filter
  game|nearest|bilinear|trilinear|anisotropic` (default anisotropic, 16x over
  mips) set the 3D's quality. The game's own filter is one level of bilinear
  or nearest.

## Hor+

A wider picture should show more to the sides, not the same view stretched or
cropped. By default the 3D is as wide as the picture's shape (16:9: 1.333 times
4:3). `--wide X` sets the factor, and `--wide 1` gives a pillarboxed 4:3 view.
The game is made to draw past the edges of its 640x480 screen in three places:

1. **The plugin's clip rectangle** (`DX5DRAW` 0x10614C70: x0, bottom, x1, top
   as floats) is widened every frame by (wide - 1) x 320 pixels each side. It
   is also widened when `SetState(15, rect)` sets it.
2. **The sim's object culling.** The camera (`*0x1029E954`) keeps a zoom
   (+0x18) from which `sub_1026AB1A` works out the projection's scale (+0x94 =
   half width x zoom) and the side planes' length (+0xA8 = sqrt(1 + zoom^2)).
   The culling functions, which the sim calls through a pointer at 0x1029E9B0
   (0x1026B02B, 0x1026B25C, 0x1026B430), cull an object by zoom x |x| - z
   against its radius x +0xA8. The host replaces the three entries; around
   each call the zoom is zoom / wide and +0xA8 matches, and both are restored
   afterwards. The culling sees the wider view, and the projection, already
   made, stays the game's.
3. **The sky-colour fill**: the screen-sized quad the sim draws first
   (x exactly 0 and 640, rhw 0) is stretched to the wider edges.

The game's 2D (the message bars) stays 4:3 in the middle.

**Not yet:** at the far right the cloud deck stops short of the edge (more so
at 21:9; the sky has a reach of its own), and the sky colour shows there. The
culling part is MechWarrior 2's only: *Ghost Bear's Legacy*'s and
*Mercenaries*' sims keep their camera at other addresses, so they get the
wider clipping and fill but cull to 4:3. The host checks the code bytes before
it hooks anything.

## How it was checked

All on the netlab GPU testbox (AMD Radeon RX 6700, passed through to a VM),
offscreen in session 0 over ssh, so no copy to the VM's display is in the
numbers. The run is the same scripted Instant Action mission each time,
sampled every 5 s.

| Run | Picture | Frames a second (steady) |
|---|---|---|
| `--classic` (software) | 640x480 | 2.1-2.2 (about 450 ms a frame drawing) |
| GPU, `--wide 1` | 1920x1080, 4:3 pillarboxed | 49-52 |
| GPU, Hor+ (default) | 1920x1080, 16:9 | 49-51 |
| GPU, Hor+ (default) | 2560x1080, 21:9 | 45-50 |
| GPU, Hor+ (default) | 3840x2160, 16:9 | 44-51 |

The GPU path spends about 1 ms a frame in drawing. The rest is the sim itself,
lifted at `/Od`.

`cmp=` frames match the software picture apart from resolution and filtering:
the same geometry, textures, blending and 2D (`docs/screenshots/cockpit.png` and `compare-gpu.png`).
pcrecomp's `gpu3d_selftest` passes 21/21 on the RX 6700 and on WARP.
