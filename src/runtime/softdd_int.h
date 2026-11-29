/* softdd's objects. */
#pragma once
#define CINTERFACE
#include <windows.h>
#include <ddraw.h>
#include <stdint.h>
#include <stddef.h>

typedef struct Surf {
    IDirectDrawSurfaceVtbl* lpVtbl;
    IDirectDrawSurface3Vtbl* v3;         /* the same object as IDirectDrawSurface2/3 */
    LONG      refs;
    DWORD     caps;
    int       w, h, pitch, bpp;
    uint32_t  rmask, gmask, bmask, amask;    /* 16 and 32 bits; 8 is palettized */
    uint8_t*  bits;
    HBITMAP   hbm;
    HDC       hdc;                       /* lazily, for GetDC */
    struct Surf* back;                   /* primary -> its back buffer */
    struct Surf* zbuf;                   /* AddAttachedSurface'd depth buffer */
    DWORD     ck_lo, ck_hi;
    int       has_ck;
    IDirectDrawPalette* pal;
    IDirectDrawClipper* clip;
    uint32_t  version;                   /* bumped on every write: textures re-upload */
    void*     vtex;                      /* IDirect3DTexture/Texture2 of this surface (d3d5.c) */
    float*    depth;                     /* a z-buffer's depth values (raster.c) */
    void*     tcache;                    /* raster.c's converted texture */
    uint32_t  tcache_ver;
    void*     gtex;                      /* the GPU's copy (gpu3d_tex), freed with the surface */
} Surf;

/* The GPU (the remaster's): the 3D through gpu3d, at the window's size.
 * d3d5.c fills the viewport with KEY16 when a frame's 3D begins; softdd's
 * present makes those pixels holes the 3D shows through. */
#define KEY16 0x0001u
extern int d3d5_gpu;                     /* the host's switch: 0 is the original, raster.c */
extern float d3d5_wide;                  /* Hor+: how much wider than the 2D the 3D is */
extern void (*d3d5_on_frame)(void);      /* the host's, at each frame's first 3D */
int  d3d5_frame_3d(void);                /* this frame has 3D */
void d3d5_frame_done(void);
void d3d5_compare(void);                 /* the next 3D frame drawn by both renderers */
const Surf* d3d5_compare_shadow(void);   /* ... the software one's, while that frame is open */
int  softdd_gpu_open(void);              /* gpu3d on the game's window (offscreen headless); 0 if it can't */
extern HWND softdd_gpu_wnd;              /* the game's window (the host's CreateWindowExA) */
extern int  softdd_gpu_w, softdd_gpu_h;  /* headless: the offscreen picture's size */
extern int  softdd_window_owned;         /* the presenter places the window: softdd leaves it alone */
extern volatile LONG softdd_resized;     /* set: gpu3d follows the window's new size at the next present */

/* d3d5.c: Direct3D (DirectX 5) over these surfaces. softdd hands it the
 * QueryInterface calls it does not answer itself. */
HRESULT d3d5_dd_query(REFIID riid, void** out);          /* IDirect3D, IDirect3D2 */
HRESULT d3d5_surf_query(Surf* s, REFIID riid, void** out); /* textures, a v1 device */
void d3d5_report(void);                                  /* what the game asked of Direct3D */
extern double d3d5_draw_ms;                              /* time spent drawing, for the frame-rate log */
#define SURF_OF_TEX(p) ((Surf*)((char*)(p) - offsetof(Surf, vtex)))

typedef struct {
    IDirectDrawVtbl* lpVtbl;
    IDirectDraw2Vtbl* v2;
    LONG  refs;
    HWND  hwnd;
    DWORD coop;
    int   w, h, bpp;
    Surf* primary;
} DD;

typedef struct {
    IDirectDrawPaletteVtbl* lpVtbl;
    LONG refs;
    DWORD caps;
    PALETTEENTRY e[256];
} Pal;

Surf* softdd_surf(void* iface);          /* any of a surface's interfaces -> the surface */
DD*   softdd_dd(void);

