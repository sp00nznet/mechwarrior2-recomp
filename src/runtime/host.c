/*
 * MechWarrior 2 (Titanium Trilogy) - static recompilation host.
 *
 * A 32-bit host on pcrecomp's runtime/native32 (the native bridge, callbacks,
 * machine lock; see its header). A title is four lifted modules, mapped at
 * the bases tools/rebase.py gave them:
 *
 *   MW2WIN.EXE (GBLWIN / MERCSWIN)  the launcher: CD check, window, then
 *                                   ShellMain and SimMain in turn
 *   MW2SHELL.DLL                    the shell: menus, mechlab, briefings
 *   MERCSW.DLL                      the sim (the Mercenaries engine)
 *   PLUGIN\DX5DRAW.DLL              the DirectDraw software rasteriser
 *
 * What the host answers itself instead of a game DLL (none of the game's own
 * DLLs ever runs natively; an unlifted one fails to load):
 *   DirectDraw     softdd (softdd.c): the game's fullscreen mode in a window,
 *                  shots from its own front buffer, the desktop left alone
 *   Miles (wail32) silent: no digital or MIDI driver opens, the game runs
 *                  without sound, as it does on a machine without a card
 *   Smacker        no movie opens, so the game skips its cutscenes
 *   ActiveNet      single player only: every call fails or reports nobody
 *   the CD         the disc tree (game/<title>) as a drive letter the game
 *                  sees as a CD-ROM, as your disc would be; CD audio over MCI
 *                  answers "playing" silently
 *
 * Linked at /BASE:0x60000000 (CMakeLists.txt) so 0x00400000 and
 * 0x10000000..0x10680000 are free.
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "native32.h"
#include <math.h>
#include "recomp_trace.h"
#include "softdd.h"
#include "softdd_int.h"
#include "gpu3d/gpu3d.h"
#include "present/present.h"

#ifndef MW2_TITLE
#define MW2_TITLE "MW2"
#endif
/* Per-title addresses in the sim (MERCSW.DLL differs per title). */
#ifndef MW2_GDI_FRAME_ALLOC
#define MW2_GDI_FRAME_ALLOC 0x10245590u   /* MW2's */
#endif
#ifndef MW2_LAUNCHER
#define MW2_LAUNCHER "MW2WIN.EXE"
#endif

#define ARG(n) MEM32(g_esp + 4 + 4 * (n))

/* ---- the guest modules: same bases as tools/rebase.py ------------------ */
typedef struct { const char* name; uint32_t base; int attached; } module_t;
static module_t g_modules[] = {
    { MW2_LAUNCHER,   0x00400000u },
    { "MW2SHELL.DLL", 0x10000000u },
    { "MERCSW.DLL",   0x10200000u },
    { "DX5DRAW.DLL",  0x10600000u },
};
#define NMODULES ((int)(sizeof g_modules / sizeof g_modules[0]))
static module_t* g_exe = &g_modules[0];

static char g_install[MAX_PATH];     /* game/<title>/install: the installed game */
static char g_disc[MAX_PATH];        /* game/<title>: the disc */
static char g_cd = 0;                /* the disc's drive letter */
static char g_guest_cmdline[MAX_PATH + 512];
static DWORD g_watchdog_s;
static int g_headless, g_log_files;
static int g_classic;                /* --classic: the original's software 3D at 640x480 */

static int filter_from_name(const char* s) {
    static const char* const names[] = { "game", "nearest", "bilinear", "trilinear", "anisotropic" };
    for (int i = 0; i < 5; i++) if (!_stricmp(s, names[i])) return i;
    return GPU3D_FILTER_ANISOTROPIC;
}

static IMAGE_NT_HEADERS32* nt_of(uint32_t base) {
    uint8_t* b = (uint8_t*)(uintptr_t)base;
    return (IMAGE_NT_HEADERS32*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
}

static module_t* module_by_base(uint32_t h) {
    for (int i = 0; i < NMODULES; i++)
        if (g_modules[i].base == h) return &g_modules[i];
    return NULL;
}

static const char* base_name(const char* path) {
    const char* p = path;
    for (const char* s = path; *s; s++)
        if (*s == '\\' || *s == '/' || *s == ':') p = s + 1;
    return p;
}

static module_t* module_by_name(const char* path) {
    for (int i = 0; i < NMODULES; i++)
        if (!_stricmp(base_name(path), g_modules[i].name)) return &g_modules[i];
    return NULL;
}

static int attach(module_t* m) {
    if (m->attached) return 1;
    m->attached = 1;
    IMAGE_NT_HEADERS32* nt = nt_of(m->base);
    if (nt->FileHeader.Characteristics & IMAGE_FILE_DLL && nt->OptionalHeader.AddressOfEntryPoint) {
        uint32_t args[3] = { m->base, DLL_PROCESS_ATTACH, 0 };
        fprintf(stderr, "[load] %s: DllMain\n", m->name);
        native32_call_guest(m->base + nt->OptionalHeader.AddressOfEntryPoint, 3, args);
        if (!g_eax) { fprintf(stderr, "[load] %s: DllMain failed\n", m->name); return 0; }
    }
    return 1;
}

/* ---- the loader --------------------------------------------------------- */

/* A DLL of the game's that was not lifted (the Glide and Rendition plugins,
 * ActiveNet, Miles, Smacker): it would run as original machine code. */
static int is_game_file(const char* path) {
    char full[MAX_PATH];
    if (!GetFullPathNameA(path, MAX_PATH, full, NULL)) return 0;
    if (GetFileAttributesA(full) == INVALID_FILE_ATTRIBUTES) return 0;
    return !_strnicmp(full, g_install, strlen(g_install)) || !_strnicmp(full, g_disc, strlen(g_disc));
}

static void shim_LoadLibraryA(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    module_t* m = module_by_name(name);
    if (m) {
        fprintf(stderr, "[load] %s -> %s\n", name, m->name);
        g_eax = attach(m) ? m->base : 0;
    } else if (is_game_file(name)) {
        fprintf(stderr, "[load] %s: not lifted, refused\n", name);
        g_eax = 0;
        SetLastError(ERROR_MOD_NOT_FOUND);
    } else {
        g_eax = (uint32_t)(uintptr_t)LoadLibraryA(name);
        fprintf(stderr, "[load] %s native -> %08X\n", name, g_eax);
    }
    g_esp += 4 + 1 * 4;
}

static void shim_FreeLibrary(void) {
    g_eax = module_by_base(ARG(0)) ? TRUE : FreeLibrary((HMODULE)(uintptr_t)ARG(0));
    g_esp += 4 + 1 * 4;
}

static void shim_GetProcAddress(void) {
    uint32_t h = ARG(0);
    const char* name = (const char*)(uintptr_t)ARG(1);
    g_eax = module_by_base(h) ? native32_export(h, name)
                              : (uint32_t)(uintptr_t)GetProcAddress((HMODULE)(uintptr_t)h, name);
    if (module_by_base(h) && !g_eax && (uintptr_t)name > 0xFFFF)
        fprintf(stderr, "[load] GetProcAddress(%s, %s): no such export\n", module_by_base(h)->name, name);
    g_esp += 4 + 2 * 4;
}

static void shim_GetModuleHandleA(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    module_t* m = name ? module_by_name(name) : g_exe;
    g_eax = m ? m->base : (uint32_t)(uintptr_t)GetModuleHandleA(name);
    g_esp += 4 + 1 * 4;
}

static void shim_GetModuleFileNameA(void) {
    char* out = (char*)(uintptr_t)ARG(1);
    uint32_t size = ARG(2);
    module_t* m = ARG(0) ? module_by_base(ARG(0)) : g_exe;
    if (m) {
        char path[MAX_PATH];
        _snprintf(path, sizeof path - 1, "%s\\%s%s", g_install, m == &g_modules[3] ? "PLUGIN\\" : "", m->name);
        path[MAX_PATH - 1] = 0;
        uint32_t len = (uint32_t)strlen(path);
        if (size) {
            uint32_t k = len < size ? len : size - 1;
            memcpy(out, path, k);
            out[k] = 0;
            len = k;
        }
        g_eax = len;
    } else {
        g_eax = GetModuleFileNameA((HMODULE)(uintptr_t)ARG(0), out, size);
    }
    g_esp += 4 + 3 * 4;
}


/* ---- the CD ---------------------------------------------------------------
 * The launcher looks for ?:\INSTALL\HERV.DRV on a drive whose type is
 * DRIVE_CDROM, and the shell and sim read movies and missions from it. The
 * disc tree (game/<title>) is that drive, for this process only: a letter
 * no drive has is added to GetLogicalDriveStrings, reported as a CD-ROM,
 * and a path on it is turned into a path in the tree by the few calls that
 * open files. Nothing is mounted and nothing outside the process sees it.
 * CD_DRIVE=E uses a real drive (your disc, or a mounted image) instead. */
static int g_cd_virtual;

static void cd_pick(void) {
    char env[8];
    if (GetEnvironmentVariableA("CD_DRIVE", env, sizeof env)) {
        g_cd = (char)(env[0] & ~0x20);
        printf("  disc: %c: (CD_DRIVE)\n", g_cd);
        return;
    }
    DWORD used = GetLogicalDrives();
    for (char c = 'M'; c <= 'Z' && !g_cd; c++)
        if (!(used & (1u << (c - 'A')))) g_cd = c;
    g_cd_virtual = 1;
    printf("  disc: %s, seen by the game as %c:\n", g_disc, g_cd);
}

/* A path on the virtual CD -> the same path in the disc tree; else itself. */
static const char* cd_path(const char* p) {
    static __declspec(thread) char out[MAX_PATH * 2];
    if (!g_cd_virtual || !p || (p[0] & ~0x20) != g_cd || p[1] != ':') return p;
    _snprintf(out, sizeof out - 1, "%s%s%s", g_disc, p[2] == '\\' || p[2] == '/' ? "" : "\\", p + 2);
    out[sizeof out - 1] = 0;
    return out;
}

static void shim_GetLogicalDriveStringsA(void) {
    uint32_t n = ARG(0);
    char* out = (char*)(uintptr_t)ARG(1);
    char buf[512];
    DWORD len = GetLogicalDriveStringsA(sizeof buf - 8, buf);
    if (g_cd_virtual && len && len < sizeof buf - 8) {
        buf[len++] = g_cd, buf[len++] = ':', buf[len++] = '\\', buf[len++] = 0;
        buf[len] = 0;
    }
    if (len + 1 <= n && out) memcpy(out, buf, len + 1);
    g_eax = len + 1 <= n ? len : len + 1;
    g_esp += 4 + 2 * 4;
}

/* msvcrt's own, so FILE* and handles stay msvcrt's. */
static void* msvcrt_fn(const char* name) {
    static HMODULE h;
    if (!h) h = LoadLibraryA("msvcrt.dll");
    return (void*)GetProcAddress(h, name);
}
static const char* pad_map(const char* name);
static void shim_fopen(void) {   /* cdecl */
    static void* (__cdecl *f)(const char*, const char*);
    if (!f) f = (void* (__cdecl*)(const char*, const char*))msvcrt_fn("fopen");
    g_eax = (uint32_t)(uintptr_t)f(pad_map(cd_path((const char*)(uintptr_t)ARG(0))), (const char*)(uintptr_t)ARG(1));
    if (g_log_files) printf("[fopen] %s %s -> %s\n", (const char*)(uintptr_t)ARG(0), (const char*)(uintptr_t)ARG(1),
                            g_eax ? "ok" : "missing");
    g_esp += 4;
}
static void shim__open(void) {
    static int (__cdecl *f)(const char*, int, int);
    if (!f) f = (int (__cdecl*)(const char*, int, int))msvcrt_fn("_open");
    g_eax = (uint32_t)f(cd_path((const char*)(uintptr_t)ARG(0)), (int)ARG(1), (int)ARG(2));
    if (g_log_files) printf("[open] %s -> %s\n", (const char*)(uintptr_t)ARG(0), (int)g_eax >= 0 ? "ok" : "missing");
    g_esp += 4;
}
static void shim__findfirst(void) {
    static intptr_t (__cdecl *f)(const char*, void*);
    if (!f) f = (intptr_t (__cdecl*)(const char*, void*))msvcrt_fn("_findfirst");
    g_eax = (uint32_t)f(cd_path((const char*)(uintptr_t)ARG(0)), (void*)(uintptr_t)ARG(1));
    g_esp += 4;
}
static void shim_FindFirstFileA(void) {
    g_eax = (uint32_t)(uintptr_t)FindFirstFileA(cd_path((const char*)(uintptr_t)ARG(0)),
                                                (WIN32_FIND_DATAA*)(uintptr_t)ARG(1));
    g_esp += 4 + 2 * 4;
}
static void shim_GetFileAttributesA(void) {
    g_eax = GetFileAttributesA(cd_path((const char*)(uintptr_t)ARG(0)));
    g_esp += 4 + 1 * 4;
}

static void shim_GetDriveTypeA(void) {
    const char* r = (const char*)(uintptr_t)ARG(0);
    g_eax = r && (r[0] & ~0x20) == g_cd && r[1] == ':' ? DRIVE_CDROM : GetDriveTypeA(r);
    g_esp += 4 + 1 * 4;
}

/* CD audio (the music is redbook tracks on each disc): MCI's cdaudio device
 * opens and plays, silently. ponytail: silent; play game/<title>/cdda/ via
 * waveOut when a run is to be heard. */
#define CD_DEVICE 0x4D57u
static void shim_mciSendCommandA(void) {
    uint32_t id = ARG(0), msg = ARG(1), flags = ARG(2), parm = ARG(3);
    (void)flags;
    g_eax = 0;
    if (msg == MCI_OPEN) {
        MCI_OPEN_PARMSA* p = (MCI_OPEN_PARMSA*)(uintptr_t)parm;
        if (p) p->wDeviceID = CD_DEVICE;
    } else if (msg == MCI_STATUS && parm) {
        MCI_STATUS_PARMS* p = (MCI_STATUS_PARMS*)(uintptr_t)parm;
        switch (p->dwItem) {
        case MCI_STATUS_NUMBER_OF_TRACKS: p->dwReturn = 19; break;
        case MCI_STATUS_MEDIA_PRESENT: case MCI_STATUS_READY: p->dwReturn = TRUE; break;
        case MCI_STATUS_MODE: p->dwReturn = MCI_MODE_STOP; break;
        case MCI_CDA_STATUS_TYPE_TRACK: p->dwReturn = MCI_CDA_TRACK_AUDIO; break;
        default: p->dwReturn = 0; break;
        }
    } else if (msg == MCI_SYSINFO && parm) {      /* how many cdaudio devices: one */
        MCI_SYSINFO_PARMSA* p = (MCI_SYSINFO_PARMSA*)(uintptr_t)parm;
        if (p->lpstrReturn && p->dwRetSize >= 4) *(DWORD*)p->lpstrReturn = 1;
    } else if (id != CD_DEVICE && msg != MCI_CLOSE) {
        g_eax = MCIERR_INVALID_DEVICE_ID;
    }
    if (g_log_files) printf("[mci] dev %X msg %X -> %u\n", id, msg, g_eax);
    g_esp += 4 + 4 * 4;
}

/* ---- the desktop is never changed ------------------------------------------ */
static void shim_ChangeDisplaySettingsA(void) { g_eax = DISP_CHANGE_SUCCESSFUL; g_esp += 4 + 2 * 4; }

/* The screen is the game's own 640x480 mode. The sim runs fullscreen
 * (DirectDraw and the renderer plugin) only when the screen is no bigger
 * than its mode, else in a GDI window whose 8-bit buffer this 16-bit build
 * overruns (MERCSW 0x1021DA1D). softdd shows that mode in a window. */
static void shim_GetSystemMetrics(void) {
    int i = (int)ARG(0);
    g_eax = i == SM_CXSCREEN ? 640 : i == SM_CYSCREEN ? 480 : (uint32_t)GetSystemMetrics(i);
    g_esp += 4 + 1 * 4;
}

/* The shell draws its menus in a GDI window through an 8-bit palette, as on
 * the 256-colour desktop its launcher asks for; its palette is as big as
 * SIZEPALETTE says (MW2SHELL 0x10020E20). So the display is reported as a
 * palettized 8-bit one; the sim's own 16-bit mode is DirectDraw's. */
static void shim_GetDeviceCaps(void) {
    int i = (int)ARG(1);
    g_eax = (uint32_t)GetDeviceCaps((HDC)(uintptr_t)ARG(0), i);
    if (i == BITSPIXEL) g_eax = 8;
    else if (i == PLANES) g_eax = 1;
    else if (i == NUMCOLORS) g_eax = 20;
    else if (i == RASTERCAPS) g_eax |= RC_PALETTE;
    else if (i == SIZEPALETTE) g_eax = 256;
    else if (i == NUMRESERVED) g_eax = 20;
    g_esp += 4 + 2 * 4;
}

/* ...and its palette calls answer as a palette device's would. The system
 * palette is the 20 static colours at both ends, the middle black. */
static void shim_GetSystemPaletteEntries(void) {
    uint32_t start = ARG(1), n = ARG(2);
    PALETTEENTRY* out = (PALETTEENTRY*)(uintptr_t)ARG(3);
    static PALETTEENTRY sys[256];
    if (!sys[255].peRed) {
        HPALETTE h = (HPALETTE)GetStockObject(DEFAULT_PALETTE);   /* the 20 static colours */
        GetPaletteEntries(h, 0, 10, sys);
        GetPaletteEntries(h, 10, 10, sys + 246);
    }
    if (out) for (uint32_t i = 0; i < n && start + i < 256; i++) out[i] = sys[start + i];
    g_eax = out ? (start < 256 ? (n < 256 - start ? n : 256 - start) : 0) : 256;
    g_esp += 4 + 4 * 4;
}
static void shim_SetSystemPaletteUse(void) { g_eax = SYSPAL_STATIC; g_esp += 4 + 2 * 4; }
static void shim_RealizePalette(void) { RealizePalette((HDC)(uintptr_t)ARG(0)); g_eax = 256; g_esp += 4 + 1 * 4; }

/* BitBlt. The shell's GDI window counts a present as done when BitBlt
 * returns the blit's height (MW2SHELL 0x10021184), which Windows 95's did;
 * today's returns 1, and the shell called its window mode unusable. And a
 * blit of the shell's 8-bit DIB onto its window is a frame: it goes to
 * softdd as RGB565, coloured through the window's palette, for shots. */
static uint16_t g_gdi_frame[640 * 480];
static volatile LONG g_gdi_frames;
static void gdi_frame(HDC dst, HDC src, int w, int h) {
    DIBSECTION ds;
    HGDIOBJ bmp = GetCurrentObject(src, OBJ_BITMAP);
    if (w != 640 || h != 480 || !bmp || GetObjectA(bmp, sizeof ds, &ds) != sizeof ds ||
        ds.dsBm.bmBitsPixel != 8 || !ds.dsBm.bmBits)
        return;
    PALETTEENTRY pe[256] = { 0 };
    GetPaletteEntries((HPALETTE)GetCurrentObject(dst, OBJ_PAL), 0, 256, pe);
    uint16_t lut[256];
    for (int i = 0; i < 256; i++) lut[i] = (uint16_t)((pe[i].peRed >> 3) << 11 | (pe[i].peGreen >> 2) << 5 | pe[i].peBlue >> 3);
    /* the shell's DIB is top-down (GetObject reports its height positive) */
    for (int y = 0; y < 480; y++) {
        const uint8_t* row = (const uint8_t*)ds.dsBm.bmBits + y * ds.dsBm.bmWidthBytes;
        for (int x = 0; x < 640; x++) g_gdi_frame[y * 640 + x] = lut[row[x]];
    }
    InterlockedIncrement(&g_gdi_frames);
    softdd_present_565(g_gdi_frame, 640, 480);
}
static void shim_BitBlt(void) {
    HDC dst = (HDC)(uintptr_t)ARG(0), src = (HDC)(uintptr_t)ARG(5);
    int w = (int)ARG(3), h = (int)ARG(4);
    /* The remaster's window is drawn by the GPU (a flip-model swap chain, over
     * which GDI's drawing never shows): a blit of the shell's frame onto it is
     * the frame, presented through gpu3d. */
    if (d3d5_gpu && softdd_gpu_open() && !g_headless && src && WindowFromDC(dst) == softdd_gpu_wnd) {
        gdi_frame(dst, src, 640, 480);
        g_eax = (uint32_t)(h > 0 ? h : 1);
        g_esp += 4 + 9 * 4;
        return;
    }
    g_eax = BitBlt(dst, (int)ARG(1), (int)ARG(2), w, h, src, (int)ARG(6), (int)ARG(7), ARG(8));
    /* Headless in session 0 (ssh) there is no display to draw on and the blit
     * fails; the frame is read from the shell's own DIB, so it counts as shown. */
    if (!g_eax && g_headless) {
        static int once;
        if (!once++) printf("[host] BitBlt to the window failed (%lu): no display, counted as shown\n", GetLastError());
        g_eax = 1;
    }
    if (g_eax) {
        if (src && ARG(8) == SRCCOPY && !ARG(1) && !ARG(2)) gdi_frame(dst, src, w, h);
        g_eax = (uint32_t)(h > 0 ? h : 1);
    }
    g_esp += 4 + 9 * 4;
}

/* The launcher's window, the one both the shell and the sim draw in: the
 * GPU's (softdd_gpu_wnd) and, played in a window, the presenter's. */
static void window_made(HWND w);
static void shim_CreateWindowExA(void) {
    uint32_t a[12];
    for (int i = 0; i < 12; i++) a[i] = ARG(i);
    HWND h = CreateWindowExA(a[0], (LPCSTR)(uintptr_t)a[1], (LPCSTR)(uintptr_t)a[2], a[3], (int)a[4], (int)a[5],
                             (int)a[6], (int)a[7], (HWND)(uintptr_t)a[8], (HMENU)(uintptr_t)a[9],
                             (HINSTANCE)(uintptr_t)a[10], (LPVOID)(uintptr_t)a[11]);
    DWORD err = h ? 0 : GetLastError();
    if (h && !a[8] && !(a[3] & WS_CHILD) && !softdd_gpu_wnd) window_made(h);
    SetLastError(err);
    g_eax = (uint32_t)(uintptr_t)h;
    g_esp += 4 + 12 * 4;
}

static void shim_DirectDrawCreate(void) {
    g_eax = (uint32_t)softdd_create((void**)(uintptr_t)ARG(1));
    g_esp += 4 + 3 * 4;
}

/* DirectDrawEnumerateA(cb, ctx): one device, the primary display; the
 * callback is guest code (BOOL WINAPI cb(GUID*, LPSTR, LPSTR, LPVOID)). */
static void shim_DirectDrawEnumerateA(void) {
    static char desc[] = "Primary Display Driver", name[] = "display";
    uint32_t cb = ARG(0), ctx = ARG(1), esp = g_esp;
    uint32_t a[4] = { 0, (uint32_t)(uintptr_t)desc, (uint32_t)(uintptr_t)name, ctx };
    native32_call_guest(cb, 4, a);
    g_esp = esp;
    g_eax = DD_OK;
    g_esp += 4 + 2 * 4;
}

/* ---- messages and logs ------------------------------------------------------ */
/* The launcher's CRT startup takes its command line from msvcrt's _acmdln
 * (__p__acmdln), which native32_set_command_line does not cover: the guest's
 * line, not the host's flags. cdecl. */
static void shim___p__acmdln(void) {
    static char* line;
    line = g_guest_cmdline;
    g_eax = (uint32_t)(uintptr_t)&line;
    g_esp += 4;
}

static void shim_MessageBoxA(void) {
    printf("[messagebox] %s: %s\n", ARG(2) ? (char*)(uintptr_t)ARG(2) : "",
           ARG(1) ? (char*)(uintptr_t)ARG(1) : "");
    uint32_t b = ARG(3) & MB_TYPEMASK;
    g_eax = (b == MB_YESNO || b == MB_YESNOCANCEL) ? IDNO
          : (b == MB_RETRYCANCEL || b == MB_OKCANCEL) ? IDCANCEL
          : b == MB_ABORTRETRYIGNORE ? IDABORT : IDOK;
    g_esp += 4 + 4 * 4;
}

static void shim_OutputDebugStringA(void) {
    if (ARG(0)) printf("[dbg] %s", (const char*)(uintptr_t)ARG(0));
    g_esp += 4 + 1 * 4;
}

static void shim_CreateFileA(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    g_eax = (uint32_t)(uintptr_t)CreateFileA(cd_path(name), ARG(1), ARG(2), (LPSECURITY_ATTRIBUTES)(uintptr_t)ARG(3),
                                             ARG(4), ARG(5), (HANDLE)(uintptr_t)ARG(6));
    if (g_log_files) printf("[file] %s -> %s\n", name ? name : "(null)",
                            g_eax != (uint32_t)(uintptr_t)INVALID_HANDLE_VALUE ? "ok" : "missing");
    g_esp += 4 + 7 * 4;
}

static void shim_ExitProcess(void) {
    printf("[host] ExitProcess(%u) from sub_%08X\n", ARG(0), g_cur_func);
    softdd_finish();
    recomp_trace_flush();
    fflush(NULL);
    ExitProcess(ARG(0));
}

/* sscanf, cdecl: the sim parses each mission's world line (gclip, fog, sky
 * ...) in one call of 39 arguments, more than native32's bridge copies (24
 * words). ponytail: 48 forwarded; a longer format would need more. */
static void shim_sscanf(void) {
    uint32_t* a = (uint32_t*)(uintptr_t)(g_esp + 4);
#define A(i) (void*)(uintptr_t)a[i]
    g_eax = (uint32_t)sscanf((const char*)A(0), (const char*)A(1),
        A(2), A(3), A(4), A(5), A(6), A(7), A(8), A(9), A(10), A(11), A(12), A(13), A(14), A(15), A(16), A(17),
        A(18), A(19), A(20), A(21), A(22), A(23), A(24), A(25), A(26), A(27), A(28), A(29), A(30), A(31), A(32),
        A(33), A(34), A(35), A(36), A(37), A(38), A(39), A(40), A(41), A(42), A(43), A(44), A(45), A(46), A(47),
        A(48), A(49));
#undef A
    g_esp += 4;
}

/* HeapFree of memory the heap never gave out: the sim's GDI teardown frees
 * the bits of its CreateDIBSection (MERCSW 0x10245749), which Windows 95
 * answered with FALSE and today's heap ends the process for (0xC0000374).
 * So a block its heap does not own is refused, as then. */
static void shim_HeapFree(void) {
    HANDLE h = (HANDLE)(uintptr_t)ARG(0);
    void* p = (void*)(uintptr_t)ARG(2);
    if (getenv("MW2_HEAPDBG")) printf("[heapfree] %p %p dib=%08X\n", h, p, MEM32(0x102aea88));
    if (p && !HeapValidate(h, 0, p)) {
        static int once;
        if (!once++) printf("[host] HeapFree(%p) of a block the heap does not own: refused (from sub_%08X)\n", p, g_cur_func);
        g_eax = FALSE;
    } else {
        g_eax = HeapFree(h, ARG(1), p);
    }
    g_esp += 4 + 3 * 4;
}

/* The sim's GDI-window video driver (its mode 4, used for a moment as the
 * sim starts) allocates a w x h frame and this 16-bit build fills it at two
 * bytes a pixel: the allocation it makes gets room for that. */
static void shim_HeapAlloc(void) {
    uint32_t n = ARG(2);
    if (g_cur_func == MW2_GDI_FRAME_ALLOC) n *= 2;
    g_eax = (uint32_t)(uintptr_t)HeapAlloc((HANDLE)(uintptr_t)ARG(0), ARG(1), n);
    g_esp += 4 + 3 * 4;
}

/* ---- Miles (wail32.dll), silent ----------------------------------------------
 * Every import is _AIL_x@N (stdcall, N bytes of arguments). No driver opens,
 * so the game makes no sound and allocates no samples; the rest answer 0. */
#define AIL_STUB(n) static void ail_stub_##n(void) { g_eax = 0; g_esp += 4 + (n); }
AIL_STUB(0) AIL_STUB(4) AIL_STUB(8) AIL_STUB(12) AIL_STUB(16) AIL_STUB(20)
static void ail_fail_16(void) { g_eax = 1; g_esp += 4 + 16; }    /* waveOutOpen: MMSYSERR_ERROR */
static void ail_fail_12(void) { g_eax = 1; g_esp += 4 + 12; }    /* midiOutOpen */
static void ail_status_4(void) { g_eax = 2; g_esp += 4 + 4; }    /* SMP_DONE / SEQ_DONE */

/* Miles' timers. The sim's clock is one: a callback at 182 Hz (PIT divisor
 * 6556) that counts ticks (MERCSW 0x1026A144), so with no timer the mission
 * stood still, drawn but frozen. A timer's callbacks run on the game's thread,
 * as many as are due, whenever it asks for the time or the keys (ail_pump):
 * a Windows 95 timer interrupted the game at any instruction, so any point
 * between two calls is one it could have hit. */
static struct { uint32_t cb, user; double period_us, next_us; int on; } g_ail_timer[8];
static double now_us(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e6 / (double)f.QuadPart;
}
static void ail_pump(void) {
    static int busy;
    if (busy) return;   /* a callback that asks for the time */
    busy = 1;
    double now = now_us();
    for (int i = 0; i < 8; i++) {
        if (!g_ail_timer[i].on || g_ail_timer[i].period_us < 100) continue;
        if (now - g_ail_timer[i].next_us > 500000) g_ail_timer[i].next_us = now;   /* half a second behind: skip it */
        for (int n = 0; n < 200 && g_ail_timer[i].next_us <= now; n++) {
            uint32_t esp = g_esp, a[1] = { g_ail_timer[i].user };
            native32_call_guest(g_ail_timer[i].cb, 1, a);
            g_esp = esp;
            g_ail_timer[i].next_us += g_ail_timer[i].period_us;
        }
    }
    busy = 0;
}
static void ail_register_timer(void) {   /* (callback) -> handle, or -1 */
    int i = 0;
    while (i < 8 && g_ail_timer[i].cb) i++;
    if (i < 8) g_ail_timer[i].cb = ARG(0), g_ail_timer[i].period_us = 1e6 / 18.2, g_ail_timer[i].on = 0;
    g_eax = i < 8 ? (uint32_t)i : (uint32_t)-1;
    g_esp += 4 + 4;
}
#define AIL_T() (ARG(0) < 8 ? &g_ail_timer[ARG(0)] : NULL)
static void ail_set_timer_period(void) {   /* (h, microseconds) */
    if (AIL_T()) AIL_T()->period_us = ARG(1);
    g_eax = 0, g_esp += 4 + 8;
}
static void ail_set_timer_divisor(void) {  /* (h, PIT divisor: 1193182 Hz / it) */
    if (AIL_T()) AIL_T()->period_us = (ARG(1) ? ARG(1) : 65536) * 1e6 / 1193182.0;
    g_eax = 0, g_esp += 4 + 8;
}
static void ail_set_timer_frequency(void) {   /* (h, Hz) */
    if (AIL_T() && ARG(1)) AIL_T()->period_us = 1e6 / ARG(1);
    g_eax = 0, g_esp += 4 + 8;
}
static void ail_set_timer_user(void) {     /* (h, user) -> the old one */
    g_eax = AIL_T() ? AIL_T()->user : 0;
    if (AIL_T()) AIL_T()->user = ARG(1);
    g_esp += 4 + 8;
}
static void ail_start_timer(void) {
    if (AIL_T()) AIL_T()->on = 1, AIL_T()->next_us = now_us() + AIL_T()->period_us;
    g_eax = 0, g_esp += 4 + 4;
}
static void ail_stop_timer(void) { if (AIL_T()) AIL_T()->on = 0; g_eax = 0, g_esp += 4 + 4; }
static void ail_release_timer(void) { if (AIL_T()) memset(AIL_T(), 0, sizeof g_ail_timer[0]); g_eax = 0, g_esp += 4 + 4; }
static void shim_timeGetTime(void) { ail_pump(); g_eax = timeGetTime(); g_esp += 4; }
/* AIL_file_read(name, dest): the whole file, in memory the game frees with
 * MEM_free_lock. */
static void ail_file_read(void) {
    const char* name = (const char*)(uintptr_t)ARG(0);
    void* dest = (void*)(uintptr_t)ARG(1);
    g_eax = 0;
    FILE* f = name ? fopen(cd_path(name), "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        void* p = dest ? dest : malloc(n ? n : 1);
        if (p && fread(p, 1, n, f) == (size_t)n) g_eax = (uint32_t)(uintptr_t)p;
        fclose(f);
    }
    g_esp += 4 + 8;
}
static void ail_mem_free(void) { free((void*)(uintptr_t)ARG(0)); g_esp += 4 + 4; }

/* ---- Smacker (smackw32.dll, by ordinal): no movie opens ---------------------
 * ponytail: skipped; a decoder (GTA's shim is a stub too) when cutscenes matter. */
static void smk_open(void) { g_eax = 0; g_esp += 4 + 12; }
static void smk_1(void) { g_eax = 0; g_esp += 4 + 4; }
static void smk_2(void) { g_eax = 0; g_esp += 4 + 8; }
static void smk_3(void) { g_eax = 0; g_esp += 4 + 12; }
static void smk_4(void) { g_eax = 0; g_esp += 4 + 16; }
static void smk_7(void) { g_eax = 0; g_esp += 4 + 28; }


/* ---- ActiveNet (anet2.dll), single player: cdecl, nothing connected ---------- */
static void anet_zero(void) { g_eax = 0; g_esp += 4; }
static void anet_fail(void) { g_eax = 1; g_esp += 4; }

static void shim_SetWindowPos(void), shim_SetWindowLongA(void), shim_joyGetNumDevs(void), shim_joyGetDevCapsA(void),
    shim_joyGetPosEx(void);
static void shim_GetCursorPos(void), shim_SetCursorPos(void), shim_ScreenToClient(void),
    shim_ClientToScreen(void), shim_ClipCursor(void), shim_GetAsyncKeyState(void), shim_GetKeyState(void);

static native32_shim_t g_shims[] = {
    { "LoadLibraryA", shim_LoadLibraryA },
    { "FreeLibrary", shim_FreeLibrary },
    { "GetProcAddress", shim_GetProcAddress },
    { "GetModuleHandleA", shim_GetModuleHandleA },
    { "GetModuleFileNameA", shim_GetModuleFileNameA },
    { "GetDriveTypeA", shim_GetDriveTypeA },
    { "GetLogicalDriveStringsA", shim_GetLogicalDriveStringsA },
    { "fopen", shim_fopen }, { "_open", shim__open }, { "_findfirst", shim__findfirst },
    { "FindFirstFileA", shim_FindFirstFileA }, { "GetFileAttributesA", shim_GetFileAttributesA },
    { "mciSendCommandA", shim_mciSendCommandA },
    { "ChangeDisplaySettingsA", shim_ChangeDisplaySettingsA },
    { "GetDeviceCaps", shim_GetDeviceCaps }, { "BitBlt", shim_BitBlt },
    { "GetCursorPos", shim_GetCursorPos }, { "SetCursorPos", shim_SetCursorPos },
    { "ScreenToClient", shim_ScreenToClient }, { "ClientToScreen", shim_ClientToScreen },
    { "ClipCursor", shim_ClipCursor },
    { "GetAsyncKeyState", shim_GetAsyncKeyState }, { "GetKeyState", shim_GetKeyState },
    { "GetSystemPaletteEntries", shim_GetSystemPaletteEntries },
    { "SetSystemPaletteUse", shim_SetSystemPaletteUse }, { "RealizePalette", shim_RealizePalette },
    { "GetSystemMetrics", shim_GetSystemMetrics },
    { "DirectDrawCreate", shim_DirectDrawCreate },
    { "CreateWindowExA", shim_CreateWindowExA },
    { "SetWindowPos", shim_SetWindowPos }, { "SetWindowLongA", shim_SetWindowLongA },
    { "joyGetNumDevs", shim_joyGetNumDevs }, { "joyGetDevCapsA", shim_joyGetDevCapsA },
    { "joyGetPosEx", shim_joyGetPosEx },
    { "DirectDrawEnumerateA", shim_DirectDrawEnumerateA },
    { "MessageBoxA", shim_MessageBoxA },
    { "__p__acmdln", shim___p__acmdln },
    { "OutputDebugStringA", shim_OutputDebugStringA },
    { "CreateFileA", shim_CreateFileA },
    { "ExitProcess", shim_ExitProcess },
    { "sscanf", shim_sscanf },
    { "HeapFree", shim_HeapFree },
    { "HeapAlloc", shim_HeapAlloc },
    /* Miles */
    { "_AIL_waveOutOpen@16", ail_fail_16 },
    { "_AIL_midiOutOpen@12", ail_fail_12 },
    { "_AIL_sample_status@4", ail_status_4 },
    { "_AIL_sequence_status@4", ail_status_4 },
    { "_AIL_register_timer@4", ail_register_timer }, { "_AIL_set_timer_period@8", ail_set_timer_period },
    { "_AIL_set_timer_divisor@8", ail_set_timer_divisor }, { "_AIL_set_timer_frequency@8", ail_set_timer_frequency },
    { "_AIL_set_timer_user@8", ail_set_timer_user }, { "_AIL_start_timer@4", ail_start_timer },
    { "_AIL_stop_timer@4", ail_stop_timer }, { "_AIL_release_timer_handle@4", ail_release_timer },
    { "timeGetTime", shim_timeGetTime },
    { "_FILE_read@8", ail_file_read },
    { "_MEM_free_lock@4", ail_mem_free },
    /* the rest of wail32 by argument bytes: filled in by bind_miles() */
    /* Smacker by ordinal (SMACKW32.DLL's export table) */
    { "smackw32.dll#22", smk_open },        /* SmackOpen(name, flags, extrabuf) */
    { "smackw32.dll#14", smk_1 },           /* SmackClose */
    { "smackw32.dll#17", smk_1 },           /* SmackDoFrame */
    { "smackw32.dll#21", smk_1 },           /* SmackNextFrame */
    { "smackw32.dll#32", smk_1 },           /* SmackWait */
    { "smackw32.dll#20", smk_2 },           /* SmackGoto */
    { "smackw32.dll#25", smk_2 },           /* SmackSoundInTrack */
    { "smackw32.dll#19", smk_3 },           /* SmackGetTrackData */
    { "smackw32.dll#28", smk_7 },           /* SmackToBuffer */
    { "smackw32.dll#15", smk_4 },           /* SmackColorRemap(smk, pal, n, paltype) */
    /* ActiveNet */
    { "dpReportCrash", anet_zero }, { "dpReportAssertionFailure", anet_zero },
    { "dpNumPlayers", anet_zero }, { "dpEnumPlayers", anet_fail },
    { "dpReceive", anet_fail }, { "dpSend", anet_fail }, { "_dax8", anet_zero },
    { "dpReportScore", anet_zero }, { "dpini_readParameter", anet_fail }, { "dpini_findSection", anet_fail },
    /* room for bind_miles() */
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
    { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL }, { NULL },
};
static int g_nshims;

/* Every wail32 import the table above does not name, by its @N. */
static void bind_miles(void) {
    static char names[64][64];
    int nn = 0;
    while (g_shims[g_nshims].name) g_nshims++;
    for (int mi = 0; mi < NMODULES; mi++) {
        uint8_t* b = (uint8_t*)(uintptr_t)g_modules[mi].base;
        IMAGE_DATA_DIRECTORY dd = nt_of(g_modules[mi].base)->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(b + dd.VirtualAddress); dd.VirtualAddress && d->Name; d++) {
            if (_stricmp((char*)b + d->Name, "wail32.dll") && _stricmp((char*)b + d->Name, "mss32.dll")) continue;   /* Miles 3 (MW2, GBL), Miles 4 (Mercs) */
            for (uint32_t* t = (uint32_t*)(b + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk)); *t; t++) {
                if (*t & 0x80000000u) continue;
                const char* nm = (const char*)b + *t + 2;
                int have = 0;
                for (int i = 0; i < g_nshims; i++) have |= !strcmp(g_shims[i].name, nm);
                const char* at = strrchr(nm, '@');
                if (have || !at || nn == 64) continue;
                int n = atoi(at + 1);
                recomp_func_t f = n == 0 ? ail_stub_0 : n == 4 ? ail_stub_4 : n == 8 ? ail_stub_8 :
                                  n == 12 ? ail_stub_12 : n == 16 ? ail_stub_16 : n == 20 ? ail_stub_20 : NULL;
                if (!f || g_nshims >= (int)(sizeof g_shims / sizeof g_shims[0])) continue;
                lstrcpynA(names[nn], nm, sizeof names[nn]);
                g_shims[g_nshims].name = names[nn++];
                g_shims[g_nshims++].fn = f;
            }
        }
    }
}

/* ---- muted ---------------------------------------------------------------- */
static const GUID kCLSID_MMDeviceEnumerator =
    { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID kIID_IMMDeviceEnumerator =
    { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID kIID_IAudioSessionManager =
    { 0xBFA971F1, 0x4D5E, 0x40BB, { 0x93, 0x5E, 0x96, 0x70, 0x39, 0xBF, 0xBE, 0xE4 } };

/* 1: muted; 2: there is no audio device; 0: failed. */
static int mute_process(void) {
    IMMDeviceEnumerator* en = NULL;
    IMMDevice* dev = NULL;
    IAudioSessionManager* mgr = NULL;
    ISimpleAudioVolume* vol = NULL;
    HRESULT hr = CoCreateInstance(&kCLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                  &kIID_IMMDeviceEnumerator, (void**)&en);
    if (SUCCEEDED(hr)) hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &dev);
    if (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) { IMMDeviceEnumerator_Release(en); return 2; }
    if (SUCCEEDED(hr)) hr = IMMDevice_Activate(dev, &kIID_IAudioSessionManager, CLSCTX_ALL, NULL, (void**)&mgr);
    if (SUCCEEDED(hr)) hr = IAudioSessionManager_GetSimpleAudioVolume(mgr, &GUID_NULL, FALSE, &vol);
    if (SUCCEEDED(hr)) hr = ISimpleAudioVolume_SetMute(vol, TRUE, NULL);
    if (vol) ISimpleAudioVolume_Release(vol);
    if (mgr) IAudioSessionManager_Release(mgr);
    if (dev) IMMDevice_Release(dev);
    if (en) IMMDeviceEnumerator_Release(en);
    return SUCCEEDED(hr);
}

/* ---- scripted input and shots (--keys) ---------------------------------------
 * "SECONDS:what,..." what = a key name (esc, enter, space, tab, up, down,
 * left, right, f1..f10, a letter or digit), click:X:Y, move:X:Y, shot=FILE.
 * Posted to the game's window (a private desktop never has the real input). */
typedef struct { DWORD at, hold; int vk, x, y, click, move, cmp; char shot[MAX_PATH]; } step_t;
static step_t g_steps[128];
static int g_nsteps;
static const struct { const char* n; int vk; } g_keynames[] = {
    { "esc", VK_ESCAPE }, { "enter", VK_RETURN }, { "space", VK_SPACE }, { "tab", VK_TAB },
    { "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT }, { "right", VK_RIGHT },
    { "f1", VK_F1 }, { "f2", VK_F2 }, { "f3", VK_F3 }, { "f4", VK_F4 }, { "f5", VK_F5 },
    { "f6", VK_F6 }, { "f7", VK_F7 }, { "f8", VK_F8 }, { "f9", VK_F9 }, { "f10", VK_F10 },
    { "f11", VK_F11 }, { "f12", VK_F12 },
};

static void parse_keys(const char* spec) {
    char buf[4096];
    lstrcpynA(buf, spec, sizeof buf);
    for (char* tok = strtok(buf, ","); tok && g_nsteps < 128; tok = strtok(NULL, ",")) {
        step_t st = { 0 };
        char* c = strchr(tok, ':');
        if (!c) continue;
        st.at = (DWORD)(atof(tok) * 1000);
        char* what = c + 1;
        char* hk = NULL;
        if (!strncmp(what, "hold:", 5)) {          /* hold:KEY:SECONDS */
            what += 5;
            hk = strchr(what, ':');
            if (hk) { *hk = 0; st.hold = (DWORD)(atof(hk + 1) * 1000); }
        }
        if (!strncmp(what, "shot=", 5)) GetFullPathNameA(what + 5, MAX_PATH, st.shot, NULL);
        else if (!strncmp(what, "cmp=", 4)) st.cmp = 1, GetFullPathNameA(what + 4, MAX_PATH, st.shot, NULL);
        else if (!strncmp(what, "click:", 6) || !strncmp(what, "move:", 5)) {
            st.click = what[0] == 'c';
            st.move = 1;
            sscanf(strchr(what, ':') + 1, "%d:%d", &st.x, &st.y);
        } else {
            for (int i = 0; i < (int)(sizeof g_keynames / sizeof g_keynames[0]); i++)
                if (!_stricmp(what, g_keynames[i].n)) st.vk = g_keynames[i].vk;
            if (!st.vk && what[0] && !what[1] && isalnum((unsigned char)what[0])) st.vk = toupper((unsigned char)what[0]);
            if (!st.vk) { fprintf(stderr, "--keys: unknown key \"%s\"\n", what); exit(1); }
        }
        g_steps[g_nsteps++] = st;
    }
}

/* A dialog of ours that is up (the shell's Video Options, QuickTips...).
 * Headless over ssh (session 0) a dialog is never shown, but it is there and
 * modal all the same. */
static BOOL CALLBACK find_dialog(HWND w, LPARAM out) {
    char cls[16];
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && (IsWindowVisible(w) || g_headless) && GetClassNameA(w, cls, sizeof cls) &&
        !strcmp(cls, "#32770")) {
        *(HWND*)out = w;
        return FALSE;
    }
    return TRUE;
}

/* Every dialog that opens, with its controls' text, once: what a key script
 * must answer. */
static BOOL CALLBACK log_control(HWND w, LPARAM unused) {
    char t[96] = "", cls[32] = "";
    (void)unused;
    GetWindowTextA(w, t, sizeof t);
    GetClassNameA(w, cls, sizeof cls);
    if (t[0]) printf("[dialog]   %s \"%s\" id %d\n", cls, t, GetDlgCtrlID(w));
    return TRUE;
}
static char g_wins[2048];
static BOOL CALLBACK list_window(HWND w, LPARAM unused) {
    char t[64] = "", cls[32] = "";
    DWORD pid;
    (void)unused;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    GetWindowTextA(w, t, sizeof t);
    GetClassNameA(w, cls, sizeof cls);
    size_t n = strlen(g_wins);
    _snprintf(g_wins + n, sizeof g_wins - 1 - n, " [%s \"%s\"%s]", cls, t, IsWindowVisible(w) ? " visible" : "");
    return TRUE;
}
static DWORD WINAPI dialog_watch(LPVOID unused) {
    HWND last = NULL;
    DWORD t0 = GetTickCount();
    static char prev[2048];
    (void)unused;
    for (;;) {
        HWND dlg = NULL;
        Sleep(500);
        g_wins[0] = 0;
        EnumWindows(list_window, 0);
        if (strcmp(prev, g_wins)) {
            printf("[windows] %.1fs:%s\n", (GetTickCount() - t0) / 1000.0, g_wins);
            strcpy(prev, g_wins);
        }
        EnumWindows(find_dialog, (LPARAM)&dlg);
        if (dlg && dlg != last) {
            char t[128] = "";
            GetWindowTextA(dlg, t, sizeof t);
            printf("[dialog] \"%s\" opened at %.1fs\n", t, (GetTickCount() - t0) / 1000.0);
            EnumChildWindows(dlg, log_control, 0);
        }
        last = dlg;
    }
}

/* Where input goes: an open dialog first, else the game's window. */
static HWND game_window(void) {
    HWND dlg = NULL;
    EnumWindows(find_dialog, (LPARAM)&dlg);
    if (dlg) return dlg;
    DD* d = softdd_dd();
    return d && d->hwnd ? d->hwnd : FindWindowA(NULL, NULL);
}

/* What the game reads: the cursor in its 640x480 mode (the window is its
 * screen), and keys and buttons held by the script. While a script runs the
 * real mouse and keyboard are not read. */
static volatile LONG g_cur_x = 320, g_cur_y = 240;
static volatile DWORD g_vk_until[256];
static int held(int vk) { return (int)(g_vk_until[vk & 0xFF] - GetTickCount()) > 0; }
static int g_scripted;             /* --keys has input steps: the script is the only input */
/* Played (no script): the real cursor, in the game's 640x480 (the picture's,
 * however big the window is), and back. */
static void client_scale(int* x0, int* y0, float* kx, float* ky) {   /* game = (client - x0) * k */
    int ax = 300, ay = 300, bx = 400, by = 400;
    if (gpu3d_ready()) {
        gpu3d_to_game(&ax, &ay), gpu3d_to_game(&bx, &by);
        *kx = (bx - ax) / 100.0f, *ky = (by - ay) / 100.0f;
        *x0 = (int)(300 - ax / *kx), *y0 = (int)(300 - ay / *ky);
    } else {
        RECT c = { 0, 0, 640, 480 };
        if (softdd_gpu_wnd) GetClientRect(softdd_gpu_wnd, &c);
        *x0 = *y0 = 0, *kx = c.right > 0 ? 640.0f / c.right : 1, *ky = c.bottom > 0 ? 480.0f / c.bottom : 1;
    }
}
static void shim_GetCursorPos(void) {
    POINT* p = (POINT*)(uintptr_t)ARG(0);
    if (!g_scripted && softdd_gpu_wnd) {
        POINT q;
        int x0, y0;
        float kx, ky;
        GetCursorPos(&q);
        ScreenToClient(softdd_gpu_wnd, &q);
        client_scale(&x0, &y0, &kx, &ky);
        g_cur_x = (LONG)((q.x - x0) * kx), g_cur_y = (LONG)((q.y - y0) * ky);
    }
    if (p) p->x = g_cur_x, p->y = g_cur_y;
    g_eax = TRUE;
    g_esp += 4 + 1 * 4;
}
static void shim_SetCursorPos(void) {
    g_cur_x = (LONG)ARG(0), g_cur_y = (LONG)ARG(1);
    if (!g_scripted && softdd_gpu_wnd && GetForegroundWindow() == softdd_gpu_wnd) {
        int x0, y0;
        float kx, ky;
        client_scale(&x0, &y0, &kx, &ky);
        POINT q = { (LONG)(x0 + g_cur_x / kx), (LONG)(y0 + g_cur_y / ky) };
        ClientToScreen(softdd_gpu_wnd, &q);
        SetCursorPos(q.x, q.y);
    }
    g_eax = TRUE;
    g_esp += 4 + 2 * 4;
}
static void shim_ScreenToClient(void) { g_eax = TRUE; g_esp += 4 + 2 * 4; }
static void shim_ClientToScreen(void) { g_eax = TRUE; g_esp += 4 + 2 * 4; }
static void shim_ClipCursor(void) { g_eax = TRUE; g_esp += 4 + 1 * 4; }
/* Played: the real keyboard, while the game's window is in front. */
static int ours_in_front(void) {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
static void shim_GetAsyncKeyState(void) {
    int vk = (int)ARG(0);
    ail_pump();
    g_eax = g_scripted ? (held(vk) ? 0x8000u : 0) : ours_in_front() ? (uint16_t)GetAsyncKeyState(vk) : 0;
    g_esp += 4 + 1 * 4;
}
static void shim_GetKeyState(void) {
    int vk = (int)ARG(0);
    g_eax = g_scripted ? (held(vk) ? 0xFF80u : 0) : (uint16_t)GetKeyState(vk);
    g_esp += 4 + 1 * 4;
}
static void press(int vk, DWORD ms) { g_vk_until[vk & 0xFF] = GetTickCount() + ms; }

static DWORD WINAPI keys_thread(LPVOID unused) {
    (void)unused;
    DWORD t0 = GetTickCount();
    for (int i = 0; i < g_nsteps; i++) {
        step_t* st = &g_steps[i];
        DWORD at = t0 + st->at, now = GetTickCount();
        if ((int)(at - now) > 0) Sleep(at - now);
        if (st->cmp) {   /* the next 3D frame by both renderers: SHOT-soft.bmp, SHOT-gpu.bmp */
            softdd_compare(st->shot);
            continue;
        }
        if (st->shot[0]) {
            /* the next frame shown; an idle menu shows none, so its last one */
            LONG before = softdd_frames;
            softdd_shot(st->shot);
            Sleep(1500);
            if (softdd_frames == before && g_gdi_frames) softdd_present_565(g_gdi_frame, 640, 480);
            continue;
        }
        HWND w = game_window();
        {
            char t[128] = "";
            GetWindowTextA(w, t, sizeof t);
            char cls[16] = "";
            GetClassNameA(w, cls, sizeof cls);
            if (!strcmp(cls, "#32770")) printf("[keys] to the dialog \"%s\"\n", t);
        }
        if (st->move) {
            g_cur_x = st->x, g_cur_y = st->y;
            PostMessageA(w, WM_MOUSEMOVE, 0, MAKELPARAM(st->x, st->y));
            if (st->click) {
                Sleep(100);
                press(VK_LBUTTON, 200);
                PostMessageA(w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(st->x, st->y));
                Sleep(150);
                PostMessageA(w, WM_LBUTTONUP, 0, MAKELPARAM(st->x, st->y));
            }
            printf("[keys] %.1fs %s %d,%d\n", st->at / 1000.0, st->click ? "click" : "move", st->x, st->y);
        } else {
            UINT sc = MapVirtualKeyA(st->vk, 0);
            DWORD ms = st->hold ? st->hold : 200;
            press(st->vk, ms);
            native32_input_key((int)sc, 1);
            PostMessageA(w, WM_KEYDOWN, st->vk, 1 | (sc << 16));
            if (st->vk >= '0' && st->vk <= 'Z') PostMessageA(w, WM_CHAR, tolower(st->vk), 1 | (sc << 16));
            Sleep(st->hold ? 0 : 150);
            native32_input_key((int)sc, 0);
            PostMessageA(w, WM_KEYUP, st->vk, 1 | (sc << 16) | 0xC0000000u);
            printf("[keys] %.1fs key %02X\n", st->at / 1000.0, st->vk);
        }
    }
    return 0;
}

/* ---- reports ----------------------------------------------------------------- */
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

void recomp_not_lifted(uint32_t va) {
    fprintf(stderr, "\n[not-lifted] sub_%08X  (called from 0x%08X)\n", va, g_cur_func);
    recomp_dump_trace("not-lifted");
    native32_dump_icalls(8);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 2);
}

static const char* module_of(uint32_t va) {
    for (int i = 0; i < NMODULES; i++) {
        if (va < g_modules[i].base || !native32_in_guest(g_modules[i].base)) continue;
        if (va < g_modules[i].base + nt_of(g_modules[i].base)->OptionalHeader.SizeOfImage)
            return g_modules[i].name;
    }
    return "";
}

static char g_crash_buf[4096];
static int g_crash_len;
static void crash_emit(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(g_crash_buf + g_crash_len, sizeof g_crash_buf - 1 - g_crash_len, fmt, ap);
    va_end(ap);
    if (n > 0) g_crash_len += n;
}

static LONG CALLBACK crash(EXCEPTION_POINTERS* ep) {
    static volatile LONG once;
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    if ((r->ExceptionCode & 0xF0000000u) != 0xC0000000u) return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedExchange(&once, 1)) TerminateProcess(GetCurrentProcess(), 3);
    crash_emit("\n=== fault 0x%08lX at 0x%p, thread %lu ===\n", r->ExceptionCode, r->ExceptionAddress,
               GetCurrentThreadId());
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        ULONG_PTR op = r->ExceptionInformation[0];
        uint32_t at = (uint32_t)r->ExceptionInformation[1];
        crash_emit("  %s of 0x%08X %s\n", op == 0 ? "read" : op == 1 ? "write" : "execute", at, module_of(at));
    }
    crash_emit("  in lifted sub_%08X (%s), last native call %s\n", g_cur_func, module_of(g_cur_func), g_cur_import);
    crash_emit("  eax=%08X ecx=%08X edx=%08X ebx=%08X esp=%08X ebp=%08X esi=%08X edi=%08X\n",
               g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi);
    crash_emit("last indirect calls (newest first):\n");
    for (int i = 1; i <= 12 && i <= (int)g_icall_trace_idx; i++) {
        uint32_t k = (g_icall_trace_idx - i) & (ICALL_TRACE_SIZE - 1);
        const char* nm = native32_name(g_icall_trace[k]);
        crash_emit("  0x%08X  from 0x%08X  %s%s\n", g_icall_trace[k], g_icall_from[k], nm ? nm : "",
                   nm ? "" : module_of(g_icall_trace[k]));
    }
    DWORD w;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), g_crash_buf, (DWORD)g_crash_len, &w, NULL);
    recomp_trace_flush();
    softdd_finish();
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* --peek ADDR:LEN: guest memory in hex when the watchdog fires. */
static uint32_t g_peek_at[8], g_peek_len[8];
static int g_npeek;

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    Sleep(g_watchdog_s * 1000);
    for (int k = 0; k < g_npeek; k++) {
        uint32_t at = g_peek_at[k];
        if (at & 1u << 31) at = MEM32(at & 0x7FFFFFFFu);   /* *ADDR: where the pointer at ADDR points */
        for (uint32_t o = 0; at && o < g_peek_len[k]; o += 32) {
            fprintf(stderr, "[peek] %08X:", at + o);
            for (uint32_t j = 0; j < 32 && o + j < g_peek_len[k]; j++) fprintf(stderr, " %02X", MEM8(at + o + j));
            fprintf(stderr, "\n");
        }
    }
    fprintf(stderr, "\n[watchdog] %lu s: in sub_%08X (%s), last native call %s, %u indirect calls, %ld frames\n",
            g_watchdog_s, g_cur_func, module_of(g_cur_func), g_cur_import, g_icall_count, softdd_frames);
    d3d5_report();
    softdd_report();
    native32_dump_icalls(8);
    recomp_trace_flush();
    softdd_finish();
    fflush(NULL);
    TerminateProcess(GetCurrentProcess(), 4);
    return 0;
}

/* ---- the window and the pad (the remaster) -----------------------------------
 * The launcher's window, which the shell and the sim both draw in, is handed
 * to pcrecomp's presenter (present_attach): F10's menu, F11 and Alt+Enter,
 * its place and the ini. gpu3d draws into it at its size, and the Hor+ view
 * follows its shape. Under the presenter's procedure, ours: the window's new
 * size for gpu3d (at the next present, on the game's thread), and the
 * mouse's client points in the game's 640x480. Headless or --classic, the
 * window is the game's as before. */
static WNDPROC g_game_proc;
static int g_attached;
static int g_pad_on = 1;           /* [mw2] pad: the Xbox pad as the game's joystick */
enum { ID_PAD = 1 };

static LRESULT CALLBACK host_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) InterlockedExchange(&softdd_resized, 1);
        break;
    case WM_ERASEBKGND:
        return 1;   /* the swap chain covers it */
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        if (gpu3d_ready()) {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            gpu3d_to_game(&x, &y);
            lp = MAKELPARAM(x, y);
        }
        break;
    }
    return CallWindowProcA(g_game_proc, h, m, wp, lp);
}

static void mw2_menu(void* menu) {
    AppendMenuA((HMENU)menu, MF_STRING | (g_pad_on ? MF_CHECKED : 0), ID_PAD, "Xbox pad");
}
static void mw2_command(int id) {
    if (id == ID_PAD) g_pad_on ^= 1, present_ini_set_int("mw2", "pad", g_pad_on);
}
present_hooks present_title = {
    .name = "MechWarrior 2", .section = "mw2", .shape_w = 16, .shape_h = 9,
    .menu = mw2_menu, .command = mw2_command,
};

static void window_made(HWND w) {
    softdd_gpu_wnd = w;
    printf("[host] the game's window %p\n", (void*)w);
    if (g_classic || g_headless) return;
    /* the first client size: 16:9 at 85% of the work area's height (the
     * presenter puts it back where it last was, or fullscreen) */
    RECT wa, r;
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    int ch = (wa.bottom - wa.top) * 85 / 100;
    if (ch * 16 / 9 > (wa.right - wa.left) * 85 / 100) ch = (wa.right - wa.left) * 85 / 100 * 9 / 16;
    SetRect(&r, 0, 0, ch * 16 / 9, ch);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowLongA(w, GWL_STYLE, WS_OVERLAPPEDWINDOW | (GetWindowLongA(w, GWL_STYLE) & WS_VISIBLE));
    SetWindowPos(w, HWND_NOTOPMOST, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_FRAMECHANGED);
    g_game_proc = (WNDPROC)SetWindowLongPtrA(w, GWLP_WNDPROC, (LONG_PTR)host_wndproc);
    present_attach(w);
    g_attached = softdd_window_owned = 1;
    g_gpu3d.vsync = g_present.vsync;
    GetClientRect(w, &r);
    printf("[host] the window: %dx%d (F10 settings, F11 fullscreen)\n", (int)r.right, (int)r.bottom);
}

/* Once the presenter has the window, the game's own sizes, places and styles
 * for it are not the window's: it is the player's. */
static void shim_SetWindowPos(void) {
    HWND h = (HWND)(uintptr_t)ARG(0);
    g_eax = g_attached && h == softdd_gpu_wnd ? TRUE
          : SetWindowPos(h, (HWND)(uintptr_t)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4), (int)ARG(5), ARG(6));
    g_esp += 4 + 7 * 4;
}
static void shim_SetWindowLongA(void) {
    HWND h = (HWND)(uintptr_t)ARG(0);
    int i = (int)ARG(1);
    if (g_attached && h == softdd_gpu_wnd && (i == GWL_STYLE || i == GWL_EXSTYLE)) g_eax = (uint32_t)GetWindowLongA(h, i);
    else if (g_attached && h == softdd_gpu_wnd && i == GWL_WNDPROC) {   /* under ours */
        g_eax = (uint32_t)(uintptr_t)g_game_proc;
        g_game_proc = (WNDPROC)(uintptr_t)ARG(2);
    } else g_eax = (uint32_t)SetWindowLongA(h, i, (LONG)ARG(2));
    g_esp += 4 + 3 * 4;
}

/* The sim's controls are INPUTW.MAP, the text the shell's Cockpit Controls
 * writes ("throttle { - joystick1 Throttle }"); the stock one has only the
 * keyboard and the mouse. With the pad on, the sim reads it with the pad's
 * lines after (pad_map: a copy beside the program), as if the Cockpit Controls
 * had a joystick with a throttle and rudder. */
static int pad_on_now(void);
static const char* pad_map(const char* name) {
    static char out[MAX_PATH];
    static const char k_pad[] =
        "\n# the remaster: an Xbox pad as the joystick (mechwarrior2-recomp's host)\n"
        "legs_pan_delta {\n\t+ joystick1\tLeft/Right\n}\n"
        "torso_tilt {\n\t- joystick1\tDown/Up\n}\n"
        "torso_pan {\n\t- joystick1\tRudder\n}\n"
        "throttle {\n\t- joystick1\tThrottle\n}\n"
        "weapon_fire {\n\t+ joystick1\tButton1\n}\n"
        "weapon_fire {\n\t+ joystick1\tButton8\n}\n"
        "weapon_cycle {\n\t+ joystick1\tButton2\n}\n"
        "advance_target {\n\t+ joystick1\tButton3\n}\n"
        "target_reticle {\n\t+ joystick1\tButton4\n}\n"
        "jumpjet_enabled {\n\t+ joystick1\tButton6\n}\n";
    size_t n = name ? strlen(name) : 0;
    if (n < 10 || _stricmp(name + n - 10, "inputw.map") || !pad_on_now()) return name;
    FILE* in = fopen(name, "rb");
    if (!in) return name;
    GetModuleFileNameA(NULL, out, MAX_PATH);
    char* sl = strrchr(out, '\\');
    lstrcpyA(sl ? sl + 1 : out, "mw2recomp-inputw.map");
    FILE* o = fopen(out, "wb");
    if (!o) { fclose(in); return name; }
    char buf[4096];
    size_t k;
    while ((k = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, k, o);
    fputs(k_pad, o);
    fclose(in), fclose(o);
    printf("[pad] the sim's controls: %s and the pad's (%s)\n", name, out);
    return out;
}

/* The pad as the game's joystick (winmm's joy* API, which the shell and the
 * sim read): the left stick steers (X) and its up and down move the throttle
 * (Z, which stays where it is left, as a throttle lever does; LB is all
 * stop), the right stick twists the torso (R) and pitches it (Y). The
 * buttons are A, B, X, Y, LB, RB, the triggers, Back and Start: 1-10. */
extern int present_pad_on;         /* the presenter's: --no-pad */
static float g_throttle;           /* -1 full reverse .. 1 full ahead */
static int pad_on_now(void) { return g_pad_on && present_pad_on && !g_scripted && !g_classic; }
/* The pad's state; with it away (unplugged, the window behind), released. */
static int pad_now(present_pad* p) {
    if (!pad_on_now()) return 0;
    if (!present_pad_read(p)) memset(p, 0, sizeof *p);
    return 1;
}
static uint32_t axis(float v) {    /* -1..1 -> 0..65535 */
    if (v < -1) v = -1;
    if (v > 1) v = 1;
    return (uint32_t)((v + 1) * 32767.5f);
}
#define JOYLOG(...) do { static int n_; if (n_ < 6 && getenv("MW2_JOYLOG")) n_++, printf(__VA_ARGS__); } while (0)
static void shim_joyGetNumDevs(void) { JOYLOG("[joy] joyGetNumDevs\n"); g_eax = 16; g_esp += 4; }
static void shim_joyGetDevCapsA(void) {
    JOYCAPSA* c = (JOYCAPSA*)(uintptr_t)ARG(1);
    present_pad p;
    JOYLOG("[joy] joyGetDevCapsA(%u, size %u)\n", ARG(0), ARG(2));
    uint32_t id = ARG(0), size = ARG(2);
    g_esp += 4 + 3 * 4;
    if (id != 0 || !c || size < sizeof *c || !pad_now(&p)) { g_eax = JOYERR_UNPLUGGED; return; }
    memset(c, 0, sizeof *c);
    c->wMid = 0x045E, c->wPid = 0x028E;   /* Microsoft, Xbox 360 controller */
    strcpy(c->szPname, "Xbox controller");
    c->wXmax = c->wYmax = c->wZmax = c->wRmax = c->wUmax = c->wVmax = 65535;
    c->wNumButtons = 10, c->wMaxButtons = 32, c->wNumAxes = 4, c->wMaxAxes = 6;
    c->wPeriodMin = 10, c->wPeriodMax = 1000;
    c->wCaps = JOYCAPS_HASZ | JOYCAPS_HASR;
    g_eax = JOYERR_NOERROR;
}
static void shim_joyGetPosEx(void) {
    JOYINFOEX* j = (JOYINFOEX*)(uintptr_t)ARG(1);
    present_pad p;
    static DWORD last;
    JOYLOG("[joy] joyGetPosEx(%u, flags %X)\n", ARG(0), j ? (unsigned)j->dwFlags : 0);
    uint32_t id = ARG(0);
    g_esp += 4 + 2 * 4;
    if (id != 0 || !j || !pad_now(&p)) { g_eax = JOYERR_UNPLUGGED; return; }
    DWORD now = GetTickCount();
    float dt = last && now - last < 200 ? (now - last) / 1000.0f : 0;
    last = now;
    if (fabsf(p.ly) > 0.2f) g_throttle -= p.ly * dt;   /* y is down: up is ahead, full in a second */
    if (g_throttle > 1) g_throttle = 1;
    if (g_throttle < -1) g_throttle = -1;
    if (p.buttons & PRESENT_PAD_LB) g_throttle = 0;
    j->dwXpos = axis(p.lx), j->dwYpos = axis(p.ry), j->dwZpos = axis(-g_throttle), j->dwRpos = axis(p.rx);
    j->dwUpos = j->dwVpos = 32767;
    static const unsigned bit[] = { PRESENT_PAD_A, PRESENT_PAD_B, PRESENT_PAD_X, PRESENT_PAD_Y, PRESENT_PAD_LB,
                                    PRESENT_PAD_RB, 0, 0, PRESENT_PAD_BACK, PRESENT_PAD_START };
    j->dwButtons = 0;
    for (int i = 0; i < 10; i++) if (p.buttons & bit[i]) j->dwButtons |= 1u << i;
    if (p.lt > 0.5f) j->dwButtons |= 1u << 6;
    if (p.rt > 0.5f) j->dwButtons |= 1u << 7;
    j->dwButtonNumber = 0;
    for (DWORD b = j->dwButtons; b; b &= b - 1) j->dwButtonNumber++;
    j->dwPOV = JOY_POVCENTERED;
    g_eax = JOYERR_NOERROR;
}

/* ---- Hor+ ------------------------------------------------------------------
 * The sim projects into a 640x480 view and the renderer plugin clips each
 * polygon to a 2D clip rect: x0, bottom, x1, top as floats at DX5DRAW
 * 0x10614C70, set when its device is made (0..640) and by SetState(15,
 * &rect), which only a view smaller than the screen calls. Widened by
 * (wide - 1) x 320 pixels each side, the polygons that cross the 4:3 edges
 * keep their outer parts, and gpu3d draws them into the wider picture.
 * d3d5_wide is the frame's: --wide, or as wide as the picture's shape. */
void sub_106014F0(void);           /* DX5DRAW's SetState, lifted */
#define HOR_EXTRA ((d3d5_wide - 1) * 320)
#define DX5_CLIP 0x10614C70u

/* The sim's culling. MW2's camera (*0x1029E954) keeps a zoom (+0x18: 1 over
 * tan of half its field of view), from which sub_1026AB1A works out the
 * projection's scales (+0x94 = half width x zoom ...) and the side planes'
 * length (+0xA8 = sqrt(1 + zoom^2)). The culling functions the sim calls
 * through a pointer (0x1029E9B0: 0x1026B02B, 0x1026B25C, 0x1026B430) cull an
 * object by zoom x |x| - z against its radius x +0xA8, so whatever is wholly
 * outside 4:3 was never drawn. Around each of them the zoom is the wider
 * view's (zoom / wide) and given back after: the culling sees the Hor+ view,
 * and the projection, made before, stays the game's. */
#define MW2_CAM 0x1029E954u
static const uint32_t g_cull_va[3] = { 0x1026B02Bu, 0x1026B25Cu, 0x1026B430u };
static recomp_func_t g_cull_fn[3];
static void cull_wide(int k) {
    static int depth;
    uint32_t cam = MEM32(MW2_CAM);
    static long n[3];
    if (getenv("MW2_HORLOG") && (++n[k] == 1 || n[k] % 20000 == 0)) printf("[hor+] culling %d: %ld calls\n", k, n[k]);
    if (!cam || depth || d3d5_wide <= 1) { g_cull_fn[k](); return; }
    float z = MEMF(cam + 0x18), p = MEMF(cam + 0xA8), w = z / d3d5_wide;
    MEMF(cam + 0x18) = w, MEMF(cam + 0xA8) = sqrtf(1 + w * w);
    depth++;
    g_cull_fn[k]();
    depth--;
    MEMF(cam + 0x18) = z, MEMF(cam + 0xA8) = p;
}
static void hook_cull0(void) { cull_wide(0); }
static void hook_cull1(void) { cull_wide(1); }
static void hook_cull2(void) { cull_wide(2); }
static void hor_culling(void) {    /* MW2's sim only: GBL's and Mercenaries' are elsewhere */
    static const recomp_func_t hooks[3] = { hook_cull0, hook_cull1, hook_cull2 };
    if (strcmp(MW2_TITLE, "MW2") || g_classic) return;
    for (int k = 0; k < 3; k++) {
        if (memcmp((const void*)(uintptr_t)g_cull_va[k], "\x55\x8B\xEC", 3) || !(g_cull_fn[k] = recomp_lookup(g_cull_va[k]))) {
            fprintf(stderr, "[hor+] the sim's culling is not where it was: 4:3's\n");
            return;
        }
    }
    for (int k = 0; k < 3; k++) native32_replace(g_cull_va[k], hooks[k]);
}

static void hor_frame(void) {      /* d3d5.c, at each frame's first 3D */
    float* r = (float*)(uintptr_t)DX5_CLIP;
    if (r[0] <= 0 && r[2] >= 639) r[0] = -HOR_EXTRA, r[2] = 640 + HOR_EXTRA;   /* the screen's rect, not a panel's */
}
static void hook_SetState(void) {
    if (ARG(0) == 15 && ARG(1)) {
        float* r = (float*)(uintptr_t)ARG(1);
        static int logged;
        if (logged < 12 && getenv("MW2_HORLOG")) logged++, printf("[hor+] clip rect %.1f %.1f %.1f %.1f\n", r[0], r[1], r[2], r[3]);
        if (d3d5_wide > 1 && r[0] <= 0 && r[2] >= 639) r[0] -= HOR_EXTRA, r[2] += HOR_EXTRA;   /* the main view, not a HUD panel's */
    }
    sub_106014F0();
}

int main(int argc, char** argv) {
    const char* game = "game\\" MW2_TITLE;
    char rebased[MAX_PATH] = "work\\" MW2_TITLE "\\rebased", tail[512] = "";
    int run = 0, sound = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    /* --headless: run again on a private desktop of our own (native32_headless,
     * a unique name per run), muted. */
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--headless")) {
            int rc;
            if (!GetEnvironmentVariableA("PCRECOMP_MUTE", NULL, 0)) SetEnvironmentVariableA("PCRECOMP_MUTE", "1");
            if ((rc = native32_headless()) >= 0) return rc;
        }
    present_load_settings();   /* the ini beside the program; the command line wins */
    g_pad_on = present_ini_int("mw2", "pad", 1) != 0;
    for (int i = 1; i < argc; i++) {
        int n = recomp_trace_arg(argc, argv, i);
        if (n) { i += n - 1; continue; }
        if (present_arg(argc, argv, &i)) continue;   /* --fullscreen, --windowed, --vsync 0|1, --no-pad */
        if (!strcmp(argv[i], "--run")) run = 1;
        else if (!strcmp(argv[i], "--sound")) sound = 1;
        else if (!strcmp(argv[i], "--headless")) g_headless = softdd_headless = 1;
        else if (!strcmp(argv[i], "--files")) g_log_files = 1;
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--rebased") && i + 1 < argc) strcpy_s(rebased, sizeof rebased, argv[++i]);
        else if (!strcmp(argv[i], "--peek") && i + 1 < argc && g_npeek < 8) {
            char* c = strchr(argv[++i], ':');
            g_peek_at[g_npeek] = argv[i][0] == '*' ? 0x80000000u | strtoul(argv[i] + 1, NULL, 16) : strtoul(argv[i], NULL, 16);
            g_peek_len[g_npeek++] = c ? strtoul(c + 1, NULL, 0) : 64;
        }
        else if (!strcmp(argv[i], "--watchdog") && i + 1 < argc) g_watchdog_s = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--keys") && i + 1 < argc) parse_keys(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) softdd_stop_after = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc) softdd_scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--classic")) g_classic = 1;
        else if (!strcmp(argv[i], "--res") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &softdd_gpu_w, &softdd_gpu_h);
        else if (!strcmp(argv[i], "--msaa") && i + 1 < argc) g_gpu3d.msaa = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--filter") && i + 1 < argc) g_gpu3d.filter = filter_from_name(argv[++i]);
        else if (!strcmp(argv[i], "--wide") && i + 1 < argc) d3d5_wide = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--native-trace")) native32_trace_native = 1;
        else if (!strcmp(argv[i], "--callbacks")) native32_trace_callbacks = 1;
        else if (!strcmp(argv[i], "--")) {
            for (i++; i < argc; i++) { strcat_s(tail, sizeof tail, " "); strcat_s(tail, sizeof tail, argv[i]); }
        } else {
            printf("usage: %s [--run] [--headless] [--sound] [--keys SCRIPT] [--watchdog S]\n"
                   "       [--frames N] [--files] [--game game\\%s] [--rebased work\\%s\\rebased]\n"
                   "       [--classic] [--res WxH] [--wide X] [--msaa N] [--filter game|nearest|bilinear|trilinear|anisotropic]\n"
                   "       [--native-trace] [--callbacks] [-- launcher arguments]\n"
                   "  --classic   the original: software 3D at 640x480\n"
                   "  --res WxH   headless (offscreen): the picture's size (1920x1080)\n"
                   "  --wide X    Hor+: the 3D X times as wide as 4:3 (1: 4:3; default: the picture's shape)\n"
                   "  --fullscreen --windowed --vsync 0|1 --no-pad   the window (F10 settings, F11 fullscreen)\n",
                   argv[0], MW2_TITLE, MW2_TITLE);
            recomp_trace_help();
            return argv[i][1] == 'h' || argv[i][2] == 'h' ? 0 : 1;
        }
    }
    d3d5_gpu = !g_classic;   /* the remaster draws its 3D on the GPU; --classic is the original's software */
    for (int i = 0; i < g_nsteps; i++) g_scripted |= g_steps[i].move || g_steps[i].vk;
    g_scripted |= g_headless;   /* a private desktop has no real input */
    if (!g_classic && !g_headless) present_dpi_aware();   /* the window's real pixels */
    if (g_classic) d3d5_wide = 1;
    d3d5_on_frame = hor_frame;
    GetFullPathNameA(game, MAX_PATH, g_disc, NULL);
    _snprintf(g_install, sizeof g_install - 1, "%s\\install", g_disc);
    _snprintf(g_guest_cmdline, sizeof g_guest_cmdline - 1, "\"%s\\%s\"%s", g_install, MW2_LAUNCHER, tail);

    native32_init();
    native32_guest_seh = 1;
    AddVectoredExceptionHandler(0, crash);
    printf("MechWarrior 2 (%s) recomp host\n  lifted functions in dispatch: %u\n", MW2_TITLE, recomp_dispatch_count);
    /* The game's own registry keys (the installer's, and what it saves) live
     * in a box of their own; the real registry is only read. */
    native32_registry_sandbox("mechwarrior2-recomp-" MW2_TITLE);
    native32_set_command_line(g_guest_cmdline);   /* not the host's flags: GetCommandLineA and __getmainargs */

    for (int i = 0; i < NMODULES; i++) {
        char path[MAX_PATH];
        module_t* m = &g_modules[i];
        _snprintf(path, sizeof path - 1, "%s\\%s", rebased, m->name);
        path[MAX_PATH - 1] = 0;
        uint32_t span = native32_map(path, m->base);
        if (!span) { fprintf(stderr, "cannot map %s at 0x%08X\n", path, m->base); return 1; }
        printf("  mapped %-14s 0x%08X-0x%08X\n", m->name, m->base, m->base + span);
    }
    bind_miles();
    native32_replace(0x106014F0u, hook_SetState);   /* DX5DRAW's SetState: Hor+'s clip rect (the same plugin on all three discs) */
    hor_culling();
    int missing = 0;
    for (int i = 0; i < NMODULES; i++) missing += native32_bind(g_modules[i].base, g_shims, g_nshims);
    if (missing) fprintf(stderr, "warning: %d imports unresolved\n", missing);

    uint32_t entry = g_exe->base + nt_of(g_exe->base)->OptionalHeader.AddressOfEntryPoint;
    printf("  guest %s\n", g_guest_cmdline);
    if (!run) {
        printf("\n(dry run: mapped and bound; --run enters 0x%08X)\n", entry);
        return 0;
    }
    cd_pick();
    if (!SetCurrentDirectoryA(g_install)) { fprintf(stderr, "cannot enter %s\n", g_install); return 1; }
    CoInitialize(NULL);
    int m = sound ? 1 : mute_process();
    if (!m) { fprintf(stderr, "cannot mute the process; pass --sound to run with sound\n"); return 1; }
    printf("  audio: %s\n", sound ? "on" : m == 2 ? "muted (no audio device)" : "muted");
    if (g_watchdog_s) CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
    if (g_nsteps) CloseHandle(CreateThread(NULL, 0, keys_thread, NULL, 0, NULL));
    if (g_nsteps) CloseHandle(CreateThread(NULL, 0, dialog_watch, NULL, 0, NULL));
    if (!attach(g_exe)) return 1;
    printf("  entering 0x%08X\n\n", entry);
    native32_call_guest(entry, 0, NULL);
    printf("\nentry returned eax=%08X\n", g_eax);
    softdd_finish();
    return (int)g_eax;
}
