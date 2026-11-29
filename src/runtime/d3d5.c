/*
 * Direct3D for MechWarrior 2's DX5DRAW.DLL: DirectX 5 immediate mode, drawn
 * by raster.c into softdd's surfaces.
 *
 * The plugin QueryInterfaces softdd's IDirectDraw for IDirect3D and
 * IDirect3D2, enumerates devices, makes an IDirect3DDevice2 on the back
 * buffer, and draws pre-transformed triangles (D3DVT_TLVERTEX) with
 * DrawPrimitive. Its textures are IDirect3DTexture2 interfaces of softdd
 * surfaces, bound by handle through D3DRENDERSTATE_TEXTUREHANDLE. From GTA2's
 * Direct3D 3 layer (gta2-recomp src/video/d3d.c), one interface generation
 * down. Every method nothing has needed yet logs once and fails.
 */
#include "raster.h"
#include "gpu3d/gpu3d.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int video_log = -1;
#define VLOG(...) do { if (video_log < 0) video_log = getenv("MW2_D3DLOG") != NULL; \
    if (video_log) fprintf(stderr, __VA_ARGS__); } while (0)

/* What the game asks of Direct3D, counted: d3d5_report() prints it (the
 * watchdog, the end of a run). Every value each render state was set to, the
 * primitive and vertex types and DrawPrimitive flags, the light states, the
 * clears and the textures' formats. */
static struct {
    long rs_calls[256]; DWORD rs_vals[256][8]; int rs_nvals[256];
    long prim[8], vtype[4], ls[16], clears[4], indexed;
    DWORD dpflags[8]; int ndpflags;
    struct { int bpp, w, h; DWORD r, g, b, a; int ck; long n; } tex[32]; int ntex;
} g_census;
static void census_rs(DWORD s, DWORD v) {
    if (s >= 256) return;
    g_census.rs_calls[s]++;
    for (int i = 0; i < g_census.rs_nvals[s]; i++) if (g_census.rs_vals[s][i] == v) return;
    if (g_census.rs_nvals[s] < 8) g_census.rs_vals[s][g_census.rs_nvals[s]++] = v;
}
static void census_tex(Surf* s) {
    for (int i = 0; i < g_census.ntex; i++)
        if (g_census.tex[i].bpp == s->bpp && g_census.tex[i].w == s->w && g_census.tex[i].h == s->h &&
            g_census.tex[i].r == s->rmask && g_census.tex[i].a == s->amask && g_census.tex[i].ck == s->has_ck) {
            g_census.tex[i].n++;
            return;
        }
    if (g_census.ntex == 32) return;
    g_census.tex[g_census.ntex].bpp = s->bpp, g_census.tex[g_census.ntex].w = s->w, g_census.tex[g_census.ntex].h = s->h;
    g_census.tex[g_census.ntex].r = s->rmask, g_census.tex[g_census.ntex].g = s->gmask;
    g_census.tex[g_census.ntex].b = s->bmask, g_census.tex[g_census.ntex].a = s->amask;
    g_census.tex[g_census.ntex].ck = s->has_ck, g_census.tex[g_census.ntex++].n = 1;
}
void d3d5_report(void) {
    fprintf(stderr, "[d3d] census: render states (calls: values)\n");
    for (int s = 0; s < 256; s++) {
        if (!g_census.rs_calls[s]) continue;
        fprintf(stderr, "  %3d x%-7ld", s, g_census.rs_calls[s]);
        for (int i = 0; i < g_census.rs_nvals[s]; i++) fprintf(stderr, " %lX", g_census.rs_vals[s][i]);
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[d3d] census: prims point %ld line %ld strip %ld tri %ld tstrip %ld fan %ld (indexed %ld); vertex types tl %ld l %ld v %ld\n",
            g_census.prim[1], g_census.prim[2], g_census.prim[3], g_census.prim[4], g_census.prim[5], g_census.prim[6],
            g_census.indexed, g_census.vtype[3], g_census.vtype[2], g_census.vtype[1]);
    fprintf(stderr, "[d3d] census: DrawPrimitive flags");
    for (int i = 0; i < g_census.ndpflags; i++) fprintf(stderr, " %lX", g_census.dpflags[i]);
    fprintf(stderr, "; light states");
    for (int i = 0; i < 16; i++) if (g_census.ls[i]) fprintf(stderr, " %d x%ld", i, g_census.ls[i]);
    fprintf(stderr, "; clears target %ld z %ld both %ld\n", g_census.clears[1], g_census.clears[2], g_census.clears[3]);
    for (int i = 0; i < g_census.ntex; i++)
        fprintf(stderr, "[d3d] census: texture %dx%d %d-bit masks %lX %lX %lX %lX%s: %ld bound\n", g_census.tex[i].w,
                g_census.tex[i].h, g_census.tex[i].bpp, g_census.tex[i].r, g_census.tex[i].g, g_census.tex[i].b,
                g_census.tex[i].a, g_census.tex[i].ck ? " colour key" : "", g_census.tex[i].n);
}
#define UNIMPL(what) do { static int once; if (!once++) fprintf(stderr, "[d3d] unimplemented: %s\n", what); } while (0)
#define NI(name, ...) static HRESULT WINAPI name(void* t, __VA_ARGS__) { (void)t; UNIMPL(#name); return DDERR_UNSUPPORTED; }
#define NI0(name) static HRESULT WINAPI name(void* t) { (void)t; UNIMPL(#name); return DDERR_UNSUPPORTED; }

typedef struct { void* vt; LONG refs; } Obj;
typedef struct { void* vt; LONG refs; D3DMATERIAL m; } Mat;
typedef struct { void* vt; LONG refs; D3DVIEWPORT2 vp; Mat* bg; } VP;
typedef struct {
    void* vt; void* vt1;     /* IDirect3DDevice2, and the same object as IDirect3DDevice */
    LONG refs;
    Surf* target;
    VP* vp;
    DWORD rs[256];
    long draws, tris;
} Dev;

static void* d3d1_vt[9];
static void* d3d2_vt[9];
static void* dev2_vt[33];
static void* dev1_vt[22];
static void* vp_vt[18];
static void* mat1_vt[9];
static void* mat2_vt[6];
static void* tex1_vt[8];
static void* tex2_vt[6];

/* One IDirect3D object, both versions: vt2 sits right after vt1. */
static struct { void* vt1; void* vt2; LONG refs; } g_d3d = { d3d1_vt, d3d2_vt, 1 };
#define D3D1 ((void*)&g_d3d.vt1)
#define D3D2 ((void*)&g_d3d.vt2)
static Dev* g_dev;

static HRESULT WINAPI no_qi(void* t, REFIID r, void** o) {
    (void)t;
    fprintf(stderr, "[d3d] QueryInterface {%08lX-%04X-%04X} refused\n", r->Data1, r->Data2, r->Data3);
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI o_AddRef(Obj* o) { return ++o->refs; }
static ULONG WINAPI o_Release(Obj* o) { return o->refs > 0 ? --o->refs : 0; }   /* ponytail: never freed */

/* ------------------------------------------------------------- caps */

static void device_desc(D3DDEVICEDESC* d, int hal) {
    DWORD size = d->dwSize && d->dwSize < sizeof *d ? d->dwSize : sizeof *d;
    D3DDEVICEDESC c;
    memset(&c, 0, sizeof c);
    c.dwSize = size;
    if (hal) {
        D3DPRIMCAPS p;
        memset(&p, 0, sizeof p);
        p.dwSize = sizeof p;
        p.dwMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW;
        p.dwRasterCaps = D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_SUBPIXEL | D3DPRASTERCAPS_FOGVERTEX |
                         D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_FOGTABLE;
        p.dwZCmpCaps = p.dwAlphaCmpCaps = 0xFF;
        p.dwSrcBlendCaps = p.dwDestBlendCaps = 0x1FFF;
        p.dwShadeCaps = D3DPSHADECAPS_COLORFLATRGB | D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB |
                        D3DPSHADECAPS_ALPHAFLATBLEND | D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD;
        p.dwTextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_TRANSPARENCY | D3DPTEXTURECAPS_ALPHA |
                          D3DPTEXTURECAPS_POW2;
        p.dwTextureFilterCaps = D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_LINEAR;
        p.dwTextureBlendCaps = 0xFF;
        p.dwTextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_CLAMP;
        c.dwFlags = 0x7FF;
        c.dcmColorModel = D3DCOLOR_RGB;
        c.dwDevCaps = D3DDEVCAPS_FLOATTLVERTEX | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY | D3DDEVCAPS_TEXTUREVIDEOMEMORY |
                      D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_EXECUTESYSTEMMEMORY;
        c.dpcLineCaps = c.dpcTriCaps = p;
        c.dwDeviceRenderBitDepth = DDBD_16;
        c.dwDeviceZBufferBitDepth = DDBD_16;
        c.dwMaxBufferSize = 0;
        c.dwMaxVertexCount = 65535;
        c.dwMinTextureWidth = c.dwMinTextureHeight = 1;
        c.dwMaxTextureWidth = c.dwMaxTextureHeight = 256;
        c.dwMinStippleWidth = c.dwMinStippleHeight = 0;
    }
    memcpy(d, &c, size);
}

/* ------------------------------------------------------------- IDirect3D, IDirect3D2 */

static HRESULT WINAPI d_QueryInterface(void* t, REFIID r, void** o) {
    (void)t;
    return d3d5_dd_query(r, o);
}

/* Callbacks are guest code: native32 enters them through the exec fault. */
static HRESULT WINAPI d_EnumDevices(void* t, LPD3DENUMDEVICESCALLBACK cb, void* ctx) {
    (void)t;
    D3DDEVICEDESC full, none;
    full.dwSize = none.dwSize = sizeof full;
    device_desc(&full, 1);
    device_desc(&none, 0);
    GUID hal = IID_IDirect3DHALDevice;
    HRESULT r = cb(&hal, "MechWarrior 2 recomp software rasterizer", "Direct3D HAL", &full, &none, ctx);
    VLOG("[d3d] EnumDevices: callback -> %ld\n", r);
    return DD_OK;
}
static HRESULT WINAPI d_FindDevice(void* t, D3DFINDDEVICESEARCH* s, D3DFINDDEVICERESULT* r) {
    (void)t; (void)s;
    r->guid = IID_IDirect3DHALDevice;
    r->ddHwDesc.dwSize = r->ddSwDesc.dwSize = sizeof(D3DDEVICEDESC);
    device_desc(&r->ddHwDesc, 1);
    device_desc(&r->ddSwDesc, 0);
    return DD_OK;
}

static Dev* device_new(Surf* s) {
    Dev* d = (Dev*)calloc(1, sizeof *d);
    d->vt = dev2_vt, d->vt1 = dev1_vt, d->refs = 1, d->target = s;
    DWORD* rs = d->rs;
    rs[D3DRENDERSTATE_TEXTUREPERSPECTIVE] = 1;
    rs[D3DRENDERSTATE_ZENABLE] = s->zbuf != NULL;
    rs[D3DRENDERSTATE_ZWRITEENABLE] = 1;
    rs[D3DRENDERSTATE_SHADEMODE] = D3DSHADE_GOURAUD;
    rs[D3DRENDERSTATE_SRCBLEND] = D3DBLEND_ONE;
    rs[D3DRENDERSTATE_DESTBLEND] = D3DBLEND_ZERO;
    rs[D3DRENDERSTATE_TEXTUREMAPBLEND] = D3DTBLEND_MODULATE;
    rs[D3DRENDERSTATE_CULLMODE] = D3DCULL_CCW;
    rs[D3DRENDERSTATE_ZFUNC] = D3DCMP_LESSEQUAL;
    rs[D3DRENDERSTATE_ALPHAFUNC] = D3DCMP_ALWAYS;
    rs[D3DRENDERSTATE_TEXTUREMAG] = D3DFILTER_NEAREST;
    rs[D3DRENDERSTATE_TEXTUREMIN] = D3DFILTER_NEAREST;
    rs[D3DRENDERSTATE_TEXTUREADDRESS] = D3DTADDRESS_WRAP;
    g_dev = d;
    fprintf(stderr, "[d3d] device on a %dx%d %d-bit target%s\n", s->w, s->h, s->bpp, s->zbuf ? " with a z-buffer" : "");
    return d;
}

static HRESULT WINAPI d_CreateDevice(void* t, REFCLSID cls, void* target, void** out) {
    (void)t; (void)cls;
    Surf* s = softdd_surf(target);
    if (!s) return DDERR_INVALIDPARAMS;
    *out = device_new(s);
    return DD_OK;
}
static HRESULT WINAPI d_CreateViewport(void* t, void** out, void* outer) {
    (void)t; (void)outer;
    VP* v = (VP*)calloc(1, sizeof *v);
    v->vt = vp_vt, v->refs = 1;
    *out = v;
    return DD_OK;
}
static Mat* mat_new(void** vt) {
    Mat* m = (Mat*)calloc(1, sizeof *m);
    m->vt = vt, m->refs = 1;
    return m;
}
static HRESULT WINAPI d1_CreateMaterial(void* t, void** out, void* outer) { (void)t; (void)outer; *out = mat_new(mat1_vt); return DD_OK; }
static HRESULT WINAPI d2_CreateMaterial(void* t, void** out, void* outer) { (void)t; (void)outer; *out = mat_new(mat2_vt); return DD_OK; }
static HRESULT WINAPI d_Initialize(void* t, REFCLSID c) { (void)t; (void)c; return DDERR_ALREADYINITIALIZED; }
NI(d_CreateLight, void** l, void* o)
static ULONG WINAPI d_AddRef(void* t) { (void)t; return ++g_d3d.refs; }
static ULONG WINAPI d_Release(void* t) { (void)t; return g_d3d.refs > 0 ? --g_d3d.refs : 0; }

static void* d3d1_vt[9] = { d_QueryInterface, d_AddRef, d_Release, d_Initialize, d_EnumDevices, d_CreateLight,
                            d1_CreateMaterial, d_CreateViewport, d_FindDevice };
static void* d3d2_vt[9] = { d_QueryInterface, d_AddRef, d_Release, d_EnumDevices, d_CreateLight, d2_CreateMaterial,
                            d_CreateViewport, d_FindDevice, d_CreateDevice };

HRESULT d3d5_dd_query(REFIID r, void** out) {
    if (IsEqualGUID(r, &IID_IDirect3D)) { g_d3d.refs++; *out = D3D1; fprintf(stderr, "[d3d] IDirect3D -> software Direct3D\n"); return S_OK; }
    if (IsEqualGUID(r, &IID_IDirect3D2)) { g_d3d.refs++; *out = D3D2; fprintf(stderr, "[d3d] IDirect3D2 -> software Direct3D\n"); return S_OK; }
    *out = NULL;
    return E_NOINTERFACE;
}

/* ------------------------------------------------------------- material */
static HRESULT WINAPI m_SetMaterial(Mat* m, D3DMATERIAL* d) { m->m = *d; return DD_OK; }
static HRESULT WINAPI m_GetMaterial(Mat* m, D3DMATERIAL* d) { *d = m->m; return DD_OK; }
static HRESULT WINAPI m_GetHandle(Mat* m, void* dev, D3DMATERIALHANDLE* h) { (void)dev; *h = (D3DMATERIALHANDLE)(uintptr_t)m; return DD_OK; }
static HRESULT WINAPI m_Initialize(Mat* m, void* d) { (void)m; (void)d; return DDERR_ALREADYINITIALIZED; }
static HRESULT WINAPI m_Reserve(Mat* m) { (void)m; return DD_OK; }
static void* mat1_vt[9] = { no_qi, o_AddRef, o_Release, m_Initialize, m_SetMaterial, m_GetMaterial, m_GetHandle,
                            m_Reserve, m_Reserve };
static void* mat2_vt[6] = { no_qi, o_AddRef, o_Release, m_SetMaterial, m_GetMaterial, m_GetHandle };

/* ------------------------------------------------------------- viewport */

static uint32_t to_argb(const D3DCOLORVALUE* c) {
    float f[4] = { c->a, c->r, c->g, c->b };
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int k = (int)(f[i] * 255 + 0.5f);
        v = v << 8 | (uint32_t)(k < 0 ? 0 : k > 255 ? 255 : k);
    }
    return v;
}

static HRESULT WINAPI v_Initialize(VP* v, void* d) { (void)v; (void)d; return DD_OK; }
static HRESULT WINAPI v_GetViewport(VP* v, D3DVIEWPORT* o) {
    memset(o, 0, sizeof *o);
    o->dwSize = sizeof *o, o->dwX = v->vp.dwX, o->dwY = v->vp.dwY, o->dwWidth = v->vp.dwWidth, o->dwHeight = v->vp.dwHeight;
    o->dvMinZ = v->vp.dvMinZ, o->dvMaxZ = v->vp.dvMaxZ;
    return DD_OK;
}
static HRESULT WINAPI v_SetViewport(VP* v, D3DVIEWPORT* i) {
    v->vp.dwX = i->dwX, v->vp.dwY = i->dwY, v->vp.dwWidth = i->dwWidth, v->vp.dwHeight = i->dwHeight;
    v->vp.dvMinZ = i->dvMinZ, v->vp.dvMaxZ = i->dvMaxZ;
    return DD_OK;
}
static HRESULT WINAPI v_GetViewport2(VP* v, D3DVIEWPORT2* o) { *o = v->vp; return DD_OK; }
static HRESULT WINAPI v_SetViewport2(VP* v, D3DVIEWPORT2* i) { v->vp = *i; return DD_OK; }
static HRESULT WINAPI v_SetBackground(VP* v, D3DMATERIALHANDLE h) { v->bg = (Mat*)(uintptr_t)h; return DD_OK; }
static HRESULT WINAPI v_GetBackground(VP* v, D3DMATERIALHANDLE* h, BOOL* valid) {
    *h = (D3DMATERIALHANDLE)(uintptr_t)v->bg; *valid = v->bg != NULL; return DD_OK;
}
static int begin_gpu(Dev* d);
static void fill_key(Surf* t, RECT r);
static HRESULT WINAPI v_Clear(VP* v, DWORD n, D3DRECT* rects, DWORD flags) {
    g_census.clears[flags & 3]++;
    Surf* rt = g_dev ? g_dev->target : NULL;
    if (!rt) return DD_OK;
    uint32_t argb = v->bg ? to_argb(&v->bg->m.diffuse) : 0;
    if (d3d5_gpu && begin_gpu(g_dev)) {   /* the 3D target; a target clear makes the 2D there holes too */
        D3DRECT whole = { (LONG)v->vp.dwX, (LONG)v->vp.dwY, (LONG)(v->vp.dwX + v->vp.dwWidth), (LONG)(v->vp.dwY + v->vp.dwHeight) };
        if (!n || !rects) n = 1, rects = &whole;
        for (DWORD i = 0; i < n; i++) {
            gpu3d_clear(rects[i].x1, rects[i].y1, rects[i].x2, rects[i].y2, flags & D3DCLEAR_TARGET, argb & 0xFFFFFFu,
                        flags & D3DCLEAR_ZBUFFER, 1.0f);
            if (flags & D3DCLEAR_TARGET) { RECT r = { rects[i].x1, rects[i].y1, rects[i].x2, rects[i].y2 }; fill_key(rt, r); }
        }
        return DD_OK;
    }
    RECT whole = { (LONG)v->vp.dwX, (LONG)v->vp.dwY, (LONG)(v->vp.dwX + v->vp.dwWidth), (LONG)(v->vp.dwY + v->vp.dwHeight) };
    if (!n || !rects) { raster_clear(rt, &whole, flags & D3DCLEAR_TARGET, argb, flags & D3DCLEAR_ZBUFFER, 1.0f); return DD_OK; }
    for (DWORD i = 0; i < n; i++) {
        RECT r = { rects[i].x1, rects[i].y1, rects[i].x2, rects[i].y2 };
        raster_clear(rt, &r, flags & D3DCLEAR_TARGET, argb, flags & D3DCLEAR_ZBUFFER, 1.0f);
    }
    return DD_OK;
}
static HRESULT WINAPI v_AddLight(VP* v, void* l) { (void)v; (void)l; return DD_OK; }
NI(v_TransformVertices, DWORD n, void* d, DWORD f, DWORD* o)
NI(v_LightElements, DWORD n, void* d)
NI(v_SetBackgroundDepth, void* s)
NI(v_GetBackgroundDepth, void** s, BOOL* b)
NI(v_NextLight, void* a, void** b, DWORD f)
static void* vp_vt[18] = { no_qi, o_AddRef, o_Release, v_Initialize, v_GetViewport, v_SetViewport,
                           v_TransformVertices, v_LightElements, v_SetBackground, v_GetBackground,
                           v_SetBackgroundDepth, v_GetBackgroundDepth, v_Clear, v_AddLight, v_AddLight,
                           v_NextLight, v_GetViewport2, v_SetViewport2 };

/* ------------------------------------------------------------- device */

#define DEV1(t) ((Dev*)((void**)(t) - 1))

static HRESULT WINAPI e_QueryInterface(Dev* d, REFIID r, void** o) {
    if (IsEqualGUID(r, &IID_IDirect3DDevice2) || IsEqualGUID(r, &IID_IUnknown)) { *o = d; d->refs++; return DD_OK; }
    if (IsEqualGUID(r, &IID_IDirect3DDevice)) { *o = &d->vt1; d->refs++; return DD_OK; }
    return no_qi(d, r, o);
}
static HRESULT WINAPI e_GetCaps(Dev* d, D3DDEVICEDESC* hal, D3DDEVICEDESC* hel) {
    (void)d;
    if (hal) device_desc(hal, 1);
    if (hel) device_desc(hel, 0);
    return DD_OK;
}
static HRESULT WINAPI e_AddViewport(Dev* d, VP* v) { if (!d->vp) d->vp = v; return DD_OK; }
static HRESULT WINAPI e_DeleteViewport(Dev* d, VP* v) { if (d->vp == v) d->vp = NULL; return DD_OK; }
static HRESULT WINAPI e_SetCurrentViewport(Dev* d, VP* v) { d->vp = v; return DD_OK; }
static HRESULT WINAPI e_GetCurrentViewport(Dev* d, VP** v) { *v = d->vp; if (d->vp) d->vp->refs++; return d->vp ? DD_OK : D3DERR_NOCURRENTVIEWPORT; }

/* The texture formats a 1997 card listed: 8-bit palettized first, then the
 * 16-bit ones. */
static HRESULT enum_texture_formats(LPD3DENUMTEXTUREFORMATSCALLBACK cb, void* ctx) {
    static const DWORD f[][5] = {   /* bits, R, G, B, A */
        { 8, 0, 0, 0, 0 },
        { 16, 0xF800, 0x07E0, 0x001F, 0 },
        { 16, 0x7C00, 0x03E0, 0x001F, 0x8000 },
        { 16, 0x0F00, 0x00F0, 0x000F, 0xF000 },
    };
    for (int i = 0; i < 4; i++) {
        DDSURFACEDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_PIXELFORMAT;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
        DDPIXELFORMAT* pf = &d.ddpfPixelFormat;
        pf->dwSize = sizeof *pf;
        pf->dwRGBBitCount = f[i][0];
        if (f[i][0] == 8) pf->dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
        else {
            pf->dwFlags = DDPF_RGB | (f[i][4] ? DDPF_ALPHAPIXELS : 0);
            pf->dwRBitMask = f[i][1], pf->dwGBitMask = f[i][2], pf->dwBBitMask = f[i][3], pf->dwRGBAlphaBitMask = f[i][4];
        }
        HRESULT r = cb(&d, ctx);
        VLOG("[d3d] EnumTextureFormats %lu-bit -> %ld\n", f[i][0], r);
        if (r == D3DENUMRET_CANCEL) break;
    }
    return DD_OK;
}
static HRESULT WINAPI e_EnumTextureFormats(Dev* d, LPD3DENUMTEXTUREFORMATSCALLBACK cb, void* ctx) { (void)d; return enum_texture_formats(cb, ctx); }
static HRESULT WINAPI e_BeginScene(Dev* d) { (void)d; return DD_OK; }
static HRESULT WINAPI e_EndScene(Dev* d) { (void)d; return DD_OK; }
static HRESULT WINAPI e_GetDirect3D(Dev* d, void** o) { (void)d; *o = D3D2; g_d3d.refs++; return DD_OK; }
static HRESULT WINAPI e_SetRenderTarget(Dev* d, void* s, DWORD f) { (void)f; Surf* t = softdd_surf(s); if (t) d->target = t; return DD_OK; }
static HRESULT WINAPI e_GetRenderTarget(Dev* d, void** s) { *s = d->target; d->target->refs++; return DD_OK; }
static HRESULT WINAPI e_GetRenderState(Dev* d, DWORD s, DWORD* v) { *v = s < 256 ? d->rs[s] : 0; return DD_OK; }
static HRESULT WINAPI e_SetRenderState(Dev* d, DWORD s, DWORD v) {
    if (s < 256) d->rs[s] = v;
    census_rs(s, v);
    if (s == D3DRENDERSTATE_TEXTUREHANDLE && v) census_tex((Surf*)(uintptr_t)v);
    VLOG("[d3d] SetRenderState(%lu, %lu)\n", s, v);
    return DD_OK;
}
static HRESULT WINAPI e_LightState(Dev* d, DWORD s, DWORD v) { (void)d; (void)v; g_census.ls[s & 15]++; return DD_OK; }
static HRESULT WINAPI e_Transform(Dev* d, DWORD s, void* m) { (void)d; (void)s; (void)m; return DD_OK; }
static HRESULT WINAPI e_ClipStatus(Dev* d, void* c) { (void)d; (void)c; return DD_OK; }
static HRESULT WINAPI e_GetStats(Dev* d, D3DSTATS* s) { (void)d; DWORD n = s->dwSize; memset(s, 0, n); s->dwSize = n; return DD_OK; }
static HRESULT WINAPI e_SwapTextureHandles(Dev* d, void* a, void* b) { (void)d; (void)a; (void)b; UNIMPL("SwapTextureHandles"); return DD_OK; }

static void state(Dev* d, rstate* s) {
    const DWORD* rs = d->rs;
    memset(s, 0, sizeof *s);
    s->tex = rs[D3DRENDERSTATE_TEXTUREHANDLE] ? (Surf*)(uintptr_t)rs[D3DRENDERSTATE_TEXTUREHANDLE] : NULL;
    DWORD mag = rs[D3DRENDERSTATE_TEXTUREMAG];
    s->bilinear = mag == D3DFILTER_LINEAR || mag >= D3DFILTER_MIPLINEAR;
    s->clamp = rs[D3DRENDERSTATE_TEXTUREADDRESS] == D3DTADDRESS_CLAMP;
    s->colorkey = rs[D3DRENDERSTATE_COLORKEYENABLE] && s->tex && s->tex->has_ck;
    s->texop = (int)rs[D3DRENDERSTATE_TEXTUREMAPBLEND];
    s->blend = rs[D3DRENDERSTATE_ALPHABLENDENABLE] != 0;
    s->src = (int)rs[D3DRENDERSTATE_SRCBLEND], s->dst = (int)rs[D3DRENDERSTATE_DESTBLEND];
    s->atest = rs[D3DRENDERSTATE_ALPHATESTENABLE] != 0;
    s->afunc = (int)rs[D3DRENDERSTATE_ALPHAFUNC], s->aref = (int)rs[D3DRENDERSTATE_ALPHAREF];
    s->ztest = rs[D3DRENDERSTATE_ZENABLE] != 0;
    s->zwrite = s->ztest && rs[D3DRENDERSTATE_ZWRITEENABLE];
    s->zfunc = (int)rs[D3DRENDERSTATE_ZFUNC];
    s->specular = rs[D3DRENDERSTATE_SPECULARENABLE] != 0;
    s->flat = rs[D3DRENDERSTATE_SHADEMODE] == D3DSHADE_FLAT;
    s->cull = (int)rs[D3DRENDERSTATE_CULLMODE];
    s->fog = rs[D3DRENDERSTATE_FOGENABLE] != 0;
    s->fogcolor = rs[D3DRENDERSTATE_FOGCOLOR];
    if (d->vp) raster_scissor((int)d->vp->vp.dwX, (int)d->vp->vp.dwY, (int)(d->vp->vp.dwX + d->vp->vp.dwWidth),
                              (int)(d->vp->vp.dwY + d->vp->vp.dwHeight));
    else raster_scissor(0, 0, d->target->w, d->target->h);
}

/* D3DTLVERTEX: sx sy sz rhw color specular tu tv. Only pre-transformed:
 * MechWarrior 2 transforms and lights itself. */
static int decode(DWORD vt, const D3DTLVERTEX* src, DWORD n, rvert* out) {
    if (vt != D3DVT_TLVERTEX) { UNIMPL("DrawPrimitive with untransformed vertices"); return 0; }
    for (DWORD i = 0; i < n; i++) {
        out[i].x = src[i].sx, out[i].y = src[i].sy, out[i].z = src[i].sz, out[i].rhw = src[i].rhw;
        out[i].diffuse = src[i].color, out[i].specular = src[i].specular;
        out[i].u = src[i].tu, out[i].v = src[i].tv;
    }
    return 1;
}

double d3d5_draw_ms;
static double now_ms(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* ---- the GPU (the remaster): gpu3d, at the window's size -------------------
 * The frame's first 3D takes what the back buffer holds as the picture under
 * the 3D and fills the viewport with KEY16; whatever the game draws there
 * after (text, the HUD) is the 2D over it, and softdd's present composites
 * the three. */
int d3d5_gpu;
float d3d5_wide;   /* the frame's Hor+; 0 at the start: as wide as the picture's shape (--wide sets it) */
static float g_wide_set = -1;   /* --wide's, or 0: the picture's shape */
void (*d3d5_on_frame)(void);   /* the host's, at each frame's first 3D (Hor+'s clip rect) */
static int g_began;
static int g_compare_frame;
int d3d5_frame_3d(void) { return g_began; }
void d3d5_frame_done(void) { g_began = 0, g_compare_frame = 0; }

static RECT view_rect(Dev* d) {
    Surf* t = d->target;
    RECT r = { 0, 0, t->w, t->h };
    if (d->vp && d->vp->vp.dwWidth && d->vp->vp.dwHeight) {
        r.left = (LONG)d->vp->vp.dwX, r.top = (LONG)d->vp->vp.dwY;
        r.right = (LONG)(d->vp->vp.dwX + d->vp->vp.dwWidth), r.bottom = (LONG)(d->vp->vp.dwY + d->vp->vp.dwHeight);
    }
    return r;
}

static void fill_key(Surf* t, RECT r) {
    if (r.left < 0) r.left = 0;
    if (r.top < 0) r.top = 0;
    if (r.right > t->w) r.right = t->w;
    if (r.bottom > t->h) r.bottom = t->h;
    for (int y = r.top; y < r.bottom; y++) {
        uint16_t* p = (uint16_t*)(t->bits + (size_t)y * t->pitch);
        for (int x = r.left; x < r.right; x++) p[x] = KEY16;
    }
    t->version++;
}

/* The side-by-side check (d3d5_compare): one frame drawn by both renderers.
 * The software one draws into a shadow of the back buffer, which starts as
 * the back buffer did; softdd's present lays the game's 2D over it and writes
 * both pictures. */
static Surf g_shadow;
static volatile LONG g_compare_due;
void d3d5_compare(void) { InterlockedExchange(&g_compare_due, 1); }
const Surf* d3d5_compare_shadow(void) { return g_compare_frame ? &g_shadow : NULL; }

static int begin_gpu(Dev* d) {
    Surf* t = d->target;
    if (!t || t->bpp != 16 || !softdd_gpu_open()) return 0;
    if (g_began) return 1;
    g_began = 1;
    if (g_wide_set < 0) g_wide_set = d3d5_wide;
    d3d5_wide = g_wide_set >= 1 ? g_wide_set : gpu3d_wide_max();   /* the window's shape can change */
    if (d3d5_wide < 1) d3d5_wide = 1;
    if (d3d5_on_frame) d3d5_on_frame();
    gpu3d_view(t->w, t->h, d3d5_wide);
    gpu3d_image under = { t->bits, t->w, t->h, t->pitch, 16, t->rmask, t->gmask, t->bmask, 0, NULL, 0, 0, 0 };
    gpu3d_begin(&under, KEY16);
    g_compare_frame = g_compare_due && InterlockedExchange(&g_compare_due, 0);
    if (g_compare_frame) {
        if (g_shadow.w != t->w || g_shadow.h != t->h) {
            free(g_shadow.bits);
            g_shadow = *t;
            g_shadow.bits = (uint8_t*)malloc((size_t)t->pitch * t->h);
            g_shadow.zbuf = NULL, g_shadow.tcache = NULL, g_shadow.gtex = NULL;
        }
        memcpy(g_shadow.bits, t->bits, (size_t)t->pitch * t->h);
    }
    fill_key(t, view_rect(d));
    return 1;
}

static void gpu_state(Dev* d, gpu3d_state* s) {
    const DWORD* rs = d->rs;
    Surf* tex = rs[D3DRENDERSTATE_TEXTUREHANDLE] ? (Surf*)(uintptr_t)rs[D3DRENDERSTATE_TEXTUREHANDLE] : NULL;
    memset(s, 0, sizeof *s);
    if (tex && tex->bits) {
        uint32_t pal[256];
        const PALETTEENTRY* e = tex->pal ? ((Pal*)tex->pal)->e : NULL;
        if (tex->bpp == 8 && e)
            for (int i = 0; i < 256; i++) pal[i] = (uint32_t)e[i].peRed << 16 | (uint32_t)e[i].peGreen << 8 | e[i].peBlue;
        gpu3d_image img = { tex->bits, tex->w, tex->h, tex->pitch, tex->bpp, tex->rmask, tex->gmask, tex->bmask,
                            tex->amask, tex->bpp == 8 && e ? pal : NULL, tex->has_ck, tex->ck_lo, tex->ck_hi };
        gpu3d_texture((gpu3d_tex**)&tex->gtex, tex->version, &img);   /* ponytail: an 8-bit texture's palette edits need PaletteChanged */
        s->tex = (gpu3d_tex*)tex->gtex;
    }
    DWORD mag = rs[D3DRENDERSTATE_TEXTUREMAG], addr = rs[D3DRENDERSTATE_TEXTUREADDRESS];
    s->linear = mag == D3DFILTER_LINEAR || mag >= D3DFILTER_MIPLINEAR;
    s->clamp = addr == D3DTADDRESS_CLAMP ? 1 : addr == D3DTADDRESS_MIRROR ? 2 : 0;
    s->perspective = rs[D3DRENDERSTATE_TEXTUREPERSPECTIVE] != 0;
    s->colorkey = rs[D3DRENDERSTATE_COLORKEYENABLE] != 0;
    s->texop = (int)rs[D3DRENDERSTATE_TEXTUREMAPBLEND];
    s->blend = rs[D3DRENDERSTATE_ALPHABLENDENABLE] != 0;
    s->src = (int)rs[D3DRENDERSTATE_SRCBLEND], s->dst = (int)rs[D3DRENDERSTATE_DESTBLEND];
    s->atest = rs[D3DRENDERSTATE_ALPHATESTENABLE] != 0;
    s->afunc = (int)rs[D3DRENDERSTATE_ALPHAFUNC], s->aref = (int)rs[D3DRENDERSTATE_ALPHAREF];
    s->ztest = rs[D3DRENDERSTATE_ZENABLE] != 0;
    s->zwrite = rs[D3DRENDERSTATE_ZWRITEENABLE] != 0;
    s->zfunc = (int)rs[D3DRENDERSTATE_ZFUNC];
    s->specular = rs[D3DRENDERSTATE_SPECULARENABLE] != 0;
    s->fog = rs[D3DRENDERSTATE_FOGENABLE] != 0;
    s->fogcolor = rs[D3DRENDERSTATE_FOGCOLOR] & 0xFFFFFFu;
    s->flat = rs[D3DRENDERSTATE_SHADEMODE] == D3DSHADE_FLAT;
    s->cull = (int)rs[D3DRENDERSTATE_CULLMODE];
}

/* Strips and fans as lists, in raster.c's vertex order (so flat shading takes
 * the same vertex's colour): the triangles' indices. */
static int gpu_draw(Dev* d, DWORD prim, const D3DTLVERTEX* v, DWORD nv, const WORD* idx, DWORD n) {
    static uint16_t* ib;
    static DWORD cap;
    DWORD nt = prim == D3DPT_TRIANGLELIST ? n / 3 : (prim == D3DPT_TRIANGLESTRIP || prim == D3DPT_TRIANGLEFAN) && n >= 3 ? n - 2 : 0;
    if (!nt) {
        if (prim != D3DPT_TRIANGLELIST && prim != D3DPT_TRIANGLESTRIP && prim != D3DPT_TRIANGLEFAN) UNIMPL("lines and points on the GPU");
        return 1;
    }
    if (nt * 3 > cap) { cap = nt * 3 + 768; ib = (uint16_t*)realloc(ib, cap * 2); }
#define I(k) (uint16_t)(idx ? idx[k] : (k))
    for (DWORD t = 0, o = 0; t < nt; t++, o += 3) {
        if (prim == D3DPT_TRIANGLELIST) ib[o] = I(3 * t), ib[o + 1] = I(3 * t + 1), ib[o + 2] = I(3 * t + 2);
        else if (prim == D3DPT_TRIANGLEFAN) ib[o] = I(0), ib[o + 1] = I(t + 1), ib[o + 2] = I(t + 2);
        else if (t & 1) ib[o] = I(t + 1), ib[o + 1] = I(t), ib[o + 2] = I(t + 2);
        else ib[o] = I(t), ib[o + 1] = I(t + 1), ib[o + 2] = I(t + 2);
    }
#undef I
    if (!begin_gpu(d)) return 0;
    {   /* MW2_HORLOG: how far left and right of the 640 view the game's vertices reach */
        static int on = -1;
        static float lo = 1e9f, hi = -1e9f;
        static long n;
        if (on < 0) on = getenv("MW2_HORLOG") != NULL;
        if (on) {
            for (DWORD i = 0; i < nv; i++) { if (v[i].sx < lo) lo = v[i].sx; if (v[i].sx > hi) hi = v[i].sx; }
            if (++n % 2000 == 0) fprintf(stderr, "[hor+] vertices x %.1f .. %.1f\n", lo, hi), lo = 1e9f, hi = -1e9f;
        }
    }
    gpu3d_state st;
    gpu_state(d, &st);
    if (d3d5_wide > 1) {   /* Hor+: a fill of the whole view (the sky's colour behind the sky) reaches the wider edges */
        float w = (float)d->target->w, e = (d3d5_wide - 1) * w / 2;
        DWORD i = 0;
        while (i < nv && v[i].rhw < 1e-6f && (v[i].sx == 0 || v[i].sx == w)) i++;
        if (i == nv && nv <= 64) {
            static D3DTLVERTEX wv[64];
            memcpy(wv, v, nv * sizeof *v);
            for (i = 0; i < nv; i++) wv[i].sx = wv[i].sx == 0 ? -e : w + e;
            v = wv;
        }
    }
    gpu3d_triangles((const gpu3d_vertex*)v, (int)nv, ib, (int)(nt * 3), &st);
    d->draws++, d->tris += (long)nt;
    if (g_compare_frame) {   /* the same triangles, in software, into the shadow */
        static rvert* rv;
        static DWORD rcap;
        rstate rs;
        if (nv > rcap) { rcap = nv + 256; rv = (rvert*)realloc(rv, rcap * sizeof *rv); }
        decode(D3DVT_TLVERTEX, v, nv, rv);
        state(d, &rs);
        for (DWORD k = 0; k < nt * 3; k += 3) raster_triangle(&g_shadow, &rv[ib[k]], &rv[ib[k + 1]], &rv[ib[k + 2]], &rs);
    }
    return 1;
}

static void draw(Dev* d, DWORD prim, const rvert* v, const WORD* idx, DWORD n) {
    rstate st;
    double t0 = now_ms();
    state(d, &st);
    d->draws++;
#define V(i) (&v[idx ? idx[i] : (i)])
    switch (prim) {
    case D3DPT_TRIANGLELIST:
        for (DWORD i = 0; i + 2 < n; i += 3) raster_triangle(d->target, V(i), V(i + 1), V(i + 2), &st), d->tris++;
        break;
    case D3DPT_TRIANGLESTRIP:
        for (DWORD i = 0; i + 2 < n; i++)
            if (i & 1) raster_triangle(d->target, V(i + 1), V(i), V(i + 2), &st), d->tris++;
            else raster_triangle(d->target, V(i), V(i + 1), V(i + 2), &st), d->tris++;
        break;
    case D3DPT_TRIANGLEFAN:
        for (DWORD i = 1; i + 1 < n; i++) raster_triangle(d->target, V(0), V(i), V(i + 1), &st), d->tris++;
        break;
    case D3DPT_LINELIST:
        for (DWORD i = 0; i + 1 < n; i += 2) raster_line(d->target, V(i), V(i + 1), &st);
        break;
    case D3DPT_LINESTRIP:
        for (DWORD i = 0; i + 1 < n; i++) raster_line(d->target, V(i), V(i + 1), &st);
        break;
    case D3DPT_POINTLIST:
        for (DWORD i = 0; i < n; i++) raster_line(d->target, V(i), V(i), &st);
        break;
    }
#undef V
    d3d5_draw_ms += now_ms() - t0;
}

static rvert* scratch(DWORD n) {
    static rvert* buf;
    static DWORD cap;
    if (n > cap) { cap = n + 256; buf = (rvert*)realloc(buf, cap * sizeof *buf); }
    return buf;
}

static void census_draw(DWORD prim, DWORD vt, DWORD flags) {
    g_census.prim[prim & 7]++, g_census.vtype[vt & 3]++;
    for (int i = 0; i < g_census.ndpflags; i++) if (g_census.dpflags[i] == flags) return;
    if (g_census.ndpflags < 8) g_census.dpflags[g_census.ndpflags++] = flags;
}

static HRESULT WINAPI e_DrawPrimitive(Dev* d, D3DPRIMITIVETYPE prim, D3DVERTEXTYPE vt, void* verts, DWORD n, DWORD flags) {
    census_draw(prim, vt, flags);
    if (d3d5_gpu && vt == D3DVT_TLVERTEX) {
        double t0 = now_ms();
        int done = gpu_draw(d, prim, (const D3DTLVERTEX*)verts, n, NULL, n);
        d3d5_draw_ms += now_ms() - t0;
        if (done) return DD_OK;
    }
    rvert* v = scratch(n);
    if (!decode(vt, (const D3DTLVERTEX*)verts, n, v)) return DDERR_INVALIDPARAMS;
    if (d->draws % 2000 == 0)
        VLOG("[d3d] draw %ld: prim %d n %lu v0 (%.1f %.1f %.3f %.3f) c %08X s %08X uv %.2f %.2f tex %p blend %lu tmb %lu ztest %lu cull %lu tris %ld\n",
             d->draws, prim, n, v[0].x, v[0].y, v[0].z, v[0].rhw, v[0].diffuse, v[0].specular, v[0].u, v[0].v,
             (void*)(uintptr_t)d->rs[D3DRENDERSTATE_TEXTUREHANDLE], d->rs[D3DRENDERSTATE_ALPHABLENDENABLE],
             d->rs[D3DRENDERSTATE_TEXTUREMAPBLEND], d->rs[D3DRENDERSTATE_ZENABLE], d->rs[D3DRENDERSTATE_CULLMODE], d->tris);
    draw(d, prim, v, NULL, n);
    return DD_OK;
}
static HRESULT WINAPI e_DrawIndexedPrimitive(Dev* d, D3DPRIMITIVETYPE prim, D3DVERTEXTYPE vt, void* verts, DWORD nv,
                                             WORD* idx, DWORD ni, DWORD flags) {
    census_draw(prim, vt, flags);
    g_census.indexed++;
    if (d3d5_gpu && vt == D3DVT_TLVERTEX) {
        double t0 = now_ms();
        int done = gpu_draw(d, prim, (const D3DTLVERTEX*)verts, nv, idx, ni);
        d3d5_draw_ms += now_ms() - t0;
        if (done) return DD_OK;
    }
    rvert* v = scratch(nv);
    if (!decode(vt, (const D3DTLVERTEX*)verts, nv, v)) return DDERR_INVALIDPARAMS;
    draw(d, prim, v, idx, ni);
    return DD_OK;
}

NI(e_NextViewport, void* a, void** b, DWORD f)
NI(e_Begin, DWORD a, DWORD b, DWORD c)
NI(e_BeginIndexed, DWORD a, DWORD b, void* c, DWORD d, DWORD e)
NI(e_Vertex, void* v)
NI(e_Index, WORD i)
NI(e_End, DWORD f)

static void* dev2_vt[33] = {
    e_QueryInterface, o_AddRef, o_Release, e_GetCaps, e_SwapTextureHandles, e_GetStats, e_AddViewport,
    e_DeleteViewport, e_NextViewport, e_EnumTextureFormats, e_BeginScene, e_EndScene, e_GetDirect3D,
    e_SetCurrentViewport, e_GetCurrentViewport, e_SetRenderTarget, e_GetRenderTarget, e_Begin, e_BeginIndexed,
    e_Vertex, e_Index, e_End, e_GetRenderState, e_SetRenderState, e_LightState /* Get */, e_LightState,
    e_Transform, e_Transform, e_Transform, e_DrawPrimitive, e_DrawIndexedPrimitive, e_ClipStatus, e_ClipStatus,
};

/* IDirect3DDevice (v1): the same device. Execute buffers are not drawn. */
static HRESULT WINAPI e1_QueryInterface(void* t, REFIID r, void** o) { return e_QueryInterface(DEV1(t), r, o); }
static ULONG WINAPI e1_AddRef(void* t) { return ++DEV1(t)->refs; }
static ULONG WINAPI e1_Release(void* t) { Dev* d = DEV1(t); return d->refs > 0 ? --d->refs : 0; }
static HRESULT WINAPI e1_Initialize(void* t, void* a, GUID* g, void* desc) { (void)t; (void)a; (void)g; (void)desc; return DDERR_ALREADYINITIALIZED; }
static HRESULT WINAPI e1_GetCaps(void* t, D3DDEVICEDESC* a, D3DDEVICEDESC* b) { return e_GetCaps(DEV1(t), a, b); }
static HRESULT WINAPI e1_EnumTextureFormats(void* t, LPD3DENUMTEXTUREFORMATSCALLBACK cb, void* ctx) { (void)t; return enum_texture_formats(cb, ctx); }
static HRESULT WINAPI e1_AddViewport(void* t, VP* v) { return e_AddViewport(DEV1(t), v); }
static HRESULT WINAPI e1_DeleteViewport(void* t, VP* v) { return e_DeleteViewport(DEV1(t), v); }
static HRESULT WINAPI e1_BeginScene(void* t) { (void)t; return DD_OK; }
static HRESULT WINAPI e1_GetDirect3D(void* t, void** o) { (void)t; *o = D3D1; g_d3d.refs++; return DD_OK; }
static HRESULT WINAPI e1_GetStats(void* t, D3DSTATS* s) { return e_GetStats(DEV1(t), s); }
NI(e1_SwapTextureHandles, void* a, void* b)
NI(e1_CreateExecuteBuffer, void* d, void** b, void* o)
NI(e1_Execute, void* b, void* v, DWORD f)
NI(e1_NextViewport, void* a, void** b, DWORD f)
NI(e1_Pick, void* b, void* v, DWORD f, void* r)
NI(e1_GetPickRecords, DWORD* n, void* r)
NI(e1_CreateMatrix, void* m)
NI(e1_SetMatrix, DWORD h, void* m)
NI(e1_GetMatrix, DWORD h, void* m)
NI(e1_DeleteMatrix, DWORD h)
static void* dev1_vt[22] = {
    e1_QueryInterface, e1_AddRef, e1_Release, e1_Initialize, e1_GetCaps, e1_SwapTextureHandles,
    e1_CreateExecuteBuffer, e1_GetStats, e1_Execute, e1_AddViewport, e1_DeleteViewport, e1_NextViewport,
    e1_Pick, e1_GetPickRecords, e1_EnumTextureFormats, e1_CreateMatrix, e1_SetMatrix, e1_GetMatrix,
    e1_DeleteMatrix, e1_BeginScene, e1_BeginScene, e1_GetDirect3D,
};

/* ------------------------------------------------------------- textures */
/* One interface pointer per surface (Surf.vtex) serves both versions: its
 * vtable is whichever was asked for last; the methods are the same object. */
static HRESULT WINAPI t_QueryInterface(void* t, REFIID r, void** o) {
    Surf* s = SURF_OF_TEX(t);
    return ((IDirectDrawSurface*)s)->lpVtbl->QueryInterface((IDirectDrawSurface*)s, r, o);
}
static ULONG WINAPI t_AddRef(void* t) { return ++SURF_OF_TEX(t)->refs; }
static ULONG WINAPI t_Release(void* t) { Surf* s = SURF_OF_TEX(t); return s->refs > 0 ? --s->refs : 0; }
static HRESULT WINAPI t_GetHandle(void* t, void* dev, D3DTEXTUREHANDLE* h) {
    (void)dev;
    *h = (D3DTEXTUREHANDLE)(uintptr_t)SURF_OF_TEX(t);
    return DD_OK;
}
static HRESULT WINAPI t_PaletteChanged(void* t, DWORD a, DWORD b) { (void)a; (void)b; SURF_OF_TEX(t)->version++; return DD_OK; }
static HRESULT WINAPI t_Load(void* t, void* src) {
    Surf* d = SURF_OF_TEX(t), * s = NULL;
    void* p = src;
    if (p && (*(void**)p == tex1_vt || *(void**)p == tex2_vt)) s = SURF_OF_TEX(p);
    if (!s) s = softdd_surf(p);
    if (!s || s->w != d->w || s->h != d->h || s->bpp != d->bpp) { UNIMPL("Texture::Load between different surfaces"); return DDERR_INVALIDPARAMS; }
    for (int y = 0; y < d->h; y++) memcpy(d->bits + y * d->pitch, s->bits + y * s->pitch, (size_t)d->w * d->bpp / 8);
    if (s->has_ck) d->ck_lo = s->ck_lo, d->ck_hi = s->ck_hi, d->has_ck = 1;
    if (s->pal && !d->pal) d->pal = s->pal;
    d->version++;
    return DD_OK;
}
static HRESULT WINAPI t_Initialize(void* t, void* d, void* s) { (void)t; (void)d; (void)s; return DDERR_ALREADYINITIALIZED; }
static HRESULT WINAPI t_Unload(void* t) { (void)t; return DD_OK; }
static void* tex1_vt[8] = { t_QueryInterface, t_AddRef, t_Release, t_Initialize, t_GetHandle, t_PaletteChanged, t_Load, t_Unload };
static void* tex2_vt[6] = { t_QueryInterface, t_AddRef, t_Release, t_GetHandle, t_PaletteChanged, t_Load };

HRESULT d3d5_surf_query(Surf* s, REFIID r, void** out) {
    if (IsEqualGUID(r, &IID_IDirect3DTexture) || IsEqualGUID(r, &IID_IDirect3DTexture2)) {
        s->vtex = IsEqualGUID(r, &IID_IDirect3DTexture) ? (void*)tex1_vt : (void*)tex2_vt;
        s->refs++;
        *out = &s->vtex;
        return S_OK;
    }
    /* DirectX 3's way to a device: QueryInterface the render target. */
    if (IsEqualGUID(r, &IID_IDirect3DHALDevice) || IsEqualGUID(r, &IID_IDirect3DRGBDevice)) {
        Dev* d = device_new(s);
        *out = &d->vt1;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
