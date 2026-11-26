/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the DLL entry of one Glide game DLL build
 * (glide2x-voodoo1.dll, glide2x-voodoo2.dll, glide3x-voodoo1.dll,
 * glide3x-voodoo2.dll: dll.py), the part a Mesa module does for its linked
 * Glide (sdk/voodoo/mesa/frontend.c) done at process attach, because a
 * Glide game calls grGlideInit directly:
 *   - the board window: CM_VOODOO_GLIDE_WINDOW_BYTES reserved without
 *     access, its glue-owned part (ring and LFB window) committed (glue.h);
 *   - the transport: the CiukiOS render3d call (CIUKI_SYS_W32 through the
 *     system-call gate at 0x7ffe0100, as the Win32 DLLs reach the kernel)
 *     carrying the CM_VOODOO_* records under CIUKI_DRM_VOODOO_TOKEN
 *     (transport.c builds the record);
 *   - the session flags: full screen, as a Glide game on Windows 9x takes
 *     the board's output through the pass-through cable; the kernel may
 *     refuse the relay (another program's full-screen lease, DOS full
 *     screen) and the session then runs without it;
 *   - the registry reader of Glide3x/Glide2x cvg's sst1InitGetenv
 *     (glue.h cm_voodoo_glide_io.registry): advapi32 RegOpenKeyExA/
 *     RegQueryValueExA under HKEY_LOCAL_MACHINE, REG_SZ as it is, REG_DWORD
 *     as "%lu" (cvg init/parse.c:1028-1052 GetRegistryKey);
 *   - fx-voodoo12 round 4: the window system of the window copy (window.h)
 *     for a session without the relay: user32 GetActiveWindow (Glide's
 *     NULL hWnd), GetForegroundWindow (the activation that takes the board
 *     again), IsWindow/IsWindowVisible/IsIconic/GetClientRect (a window
 *     that can show the frame), GetDC/ReleaseDC and gdi32 StretchDIBits of
 *     a top-down 32-bit BI_RGB DIB, COLORONCOLOR when the size differs
 *     (SetStretchBltMode; the default BLACKONWHITE ANDs dropped rows).
 *   - fx-voodoo12 round 5 (point 4), Voodoo Graphics builds: the SET lines
 *     of %WINDIR%\GLIDEENV.BAT (the board's Display Properties page, in the
 *     format of 3dfx's 3DFXPS.DLL) enter the environment before the program
 *     calls grGlideInit (glue.h cm_voodoo_glide_glideenv).
 * At process detach (round 5 point 1) an open session is closed as
 * upstream's DllMain runs grGlideShutdown at DLL_PROCESS_DETACH (cvg
 * glide3/src/gpci.c:341-347, sst1 gpci.c:162-167, Glide2x sst1 gpci.c:
 * 141-146): grSstWinClose's CLOSE, which shuts the board down; then the
 * glue is unbound. The kernel ends a session whose process exits without
 * it (voodoo_process_exit). */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#ifdef CIUKI_MESA_PE
#define _WIN32 1
#endif
#include <ciuki/abi.h>
#ifdef CIUKI_MESA_PE
#undef _WIN32
#endif
#include "glue.h"
#include "glue_internal.h"   /* round 5: cm_voodoo_glide_close at detach */
#include "window.h"

typedef unsigned long cg_dword;
__declspec(dllimport) void *__stdcall VirtualAlloc(void *, unsigned long, cg_dword, cg_dword);
__declspec(dllimport) int __stdcall VirtualFree(void *, unsigned long, cg_dword);
__declspec(dllimport) long __stdcall RegOpenKeyExA(void *, const char *, cg_dword, cg_dword, void **);
__declspec(dllimport) long __stdcall RegQueryValueExA(void *, const char *, cg_dword *, cg_dword *, unsigned char *,
                                                      cg_dword *);
__declspec(dllimport) long __stdcall RegCloseKey(void *);
struct cg_rect { long left, top, right, bottom; };
struct cg_bitmapinfo {               /* BITMAPINFOHEADER, BI_RGB: no colour table */
    uint32_t size;
    int32_t width, height;
    uint16_t planes, bits;
    uint32_t compression, image_bytes;
    int32_t x_ppm, y_ppm;
    uint32_t used, important;
};
__declspec(dllimport) void *__stdcall GetActiveWindow(void);
__declspec(dllimport) void *__stdcall GetForegroundWindow(void);
__declspec(dllimport) int __stdcall IsWindow(void *);
__declspec(dllimport) int __stdcall IsWindowVisible(void *);
__declspec(dllimport) int __stdcall IsIconic(void *);
__declspec(dllimport) int __stdcall GetClientRect(void *, struct cg_rect *);
__declspec(dllimport) void *__stdcall GetDC(void *);
__declspec(dllimport) int __stdcall ReleaseDC(void *, void *);
__declspec(dllimport) int __stdcall SetStretchBltMode(void *, int);
__declspec(dllimport) int __stdcall StretchDIBits(void *, int, int, int, int, int, int, int, int, const void *,
                                                  const struct cg_bitmapinfo *, unsigned, cg_dword);

/* The CiukiOS system-call gate: eax = call, ebx/ecx/edx = arguments, the
 * gate's return address pushed, then a return into the gate page at
 * 0x7ffe0100 (the convention of sdk/win32's per-DLL gate.S units). */
uint32_t cg_glide_gate(uint32_t call, uint32_t a, uint32_t b, uint32_t c);
__asm__(".text\n"
        ".globl _cg_glide_gate\n"
        "_cg_glide_gate:\n"
        " pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        " movl 20(%esp),%eax\n movl 24(%esp),%ebx\n movl 28(%esp),%ecx\n movl 32(%esp),%edx\n"
        " xorl %esi,%esi\n xorl %edi,%edi\n xorl %ebp,%ebp\n"
        " pushl $1f\n pushl $0x7ffe0100\n retl\n"
        "1:\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n retl\n");

static int exchange(void *ctx, void *args, void *payload)
{
    struct ciuki_w32_render3d_args *a = args;
    (void)ctx;
    a->address = (uint32_t)(uintptr_t)payload;
    a->result = a->error = 0;
    int32_t e = (int32_t)cg_glide_gate(CIUKI_SYS_W32, (uint32_t)(uintptr_t)a, (uint32_t)sizeof(*a), 0);
    return e < 0 ? e : a->error ? -(int)a->error : a->result ? 0 : -5;
}

static unsigned registry(const char *path, const char *name, char *value, unsigned bytes)
{
    void *key = 0;
    cg_dword type = 0, size = bytes ? bytes - 1u : 0u;
    unsigned n = 0;
    if (!value || bytes < 12u) return 0;
    if (RegOpenKeyExA((void *)(uintptr_t)0x80000002u /* HKEY_LOCAL_MACHINE */, path, 0, 0x20019u /* KEY_READ */, &key))
        return 0;
    if (!RegQueryValueExA(key, name, 0, &type, (unsigned char *)value, &size)) {
        if (type == 4u /* REG_DWORD */ && size == 4u) {
            uint32_t d;
            memcpy(&d, value, 4);
            n = (unsigned)snprintf(value, bytes, "%lu", (unsigned long)d);
        } else if (type == 1u /* REG_SZ */) {
            value[size < bytes ? size : bytes - 1u] = 0;
            n = (unsigned)strlen(value);
        }
    }
    RegCloseKey(key);
    return n;
}

/* ---- the window copy's window system (window.h) ---- */
static void *hwnd_of(uint32_t h) { return (void *)(uintptr_t)h; }
static uint32_t gdi_active(void *ctx) { (void)ctx; return (uint32_t)(uintptr_t)GetActiveWindow(); }
static uint32_t gdi_foreground(void *ctx) { (void)ctx; return (uint32_t)(uintptr_t)GetForegroundWindow(); }
static int gdi_client(void *ctx, uint32_t h, uint32_t *width, uint32_t *height)
{
    struct cg_rect r;
    (void)ctx;
    if (!IsWindow(hwnd_of(h)) || !IsWindowVisible(hwnd_of(h)) || IsIconic(hwnd_of(h)) || !GetClientRect(hwnd_of(h), &r) ||
        r.right <= r.left || r.bottom <= r.top) return 0;
    *width = (uint32_t)(r.right - r.left);
    *height = (uint32_t)(r.bottom - r.top);
    return 1;
}
static int gdi_draw(void *ctx, uint32_t h, uint32_t cw, uint32_t ch, const uint32_t *pixels, uint32_t width,
                    uint32_t height)
{
    (void)ctx;
    void *dc = GetDC(hwnd_of(h));
    if (!dc) return -5;
    struct cg_bitmapinfo bi = {40, (int32_t)width, -(int32_t)height, 1, 32, 0 /* BI_RGB */, 0, 0, 0, 0, 0};
    if (cw != width || ch != height) SetStretchBltMode(dc, 3 /* COLORONCOLOR */);
    int lines = StretchDIBits(dc, 0, 0, (int)cw, (int)ch, 0, 0, (int)width, (int)height, pixels, &bi,
                              0 /* DIB_RGB_COLORS */, 0x00CC0020u /* SRCCOPY */);
    ReleaseDC(hwnd_of(h), dc);
    return lines ? 0 : -5;
}

static unsigned char *window;
int __stdcall CgGlideDllMain(void *module, cg_dword reason, void *reserved)
{
    (void)module; (void)reserved;
    if (reason == 1u) {                                    /* DLL_PROCESS_ATTACH */
        window = VirtualAlloc(0, CM_VOODOO_GLIDE_WINDOW_BYTES, 0x2000u /* MEM_RESERVE */, 0x01u /* PAGE_NOACCESS */);
        if (!window) return 0;
        if (!VirtualAlloc(window + CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END - CM_VOODOO_GLIDE_RAM_FIRST,
                          0x1000u /* MEM_COMMIT */, 0x04u /* PAGE_READWRITE */)) {
            VirtualFree(window, 0, 0x8000u /* MEM_RELEASE */);
            window = 0;
            return 0;
        }
        cm_voodoo_glide_set_exchange(exchange, 0);
#if defined(CIUKI_GLIDE_SST1)
        (void)cm_voodoo_glide_glideenv(0);                 /* round 5 point 4 */
#endif
        struct cm_voodoo_glide_io io = {cm_voodoo_glide_exchange_call, window, CM_VOODOO_OPEN_FULLSCREEN, registry};
        cm_voodoo_glide_bind(&io);
        const struct cm_voodoo_glide_gdi gdi = {0, gdi_active, gdi_foreground, gdi_client, gdi_draw};
        cm_voodoo_glide_window_bind(&gdi);
    } else if (reason == 0u && window) {                   /* DLL_PROCESS_DETACH */
        (void)cm_voodoo_glide_close();                     /* round 5 point 1: DllMain's grGlideShutdown */
        cm_voodoo_glide_window_bind(0);
        cm_voodoo_glide_bind(0);
        VirtualFree(window, 0, 0x8000u);
        window = 0;
    }
    return 1;
}
/* The MSVC ABI marker for floating-point use (no C runtime startup here). */
int _fltused = 0x9875;
