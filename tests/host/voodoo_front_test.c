/* SPDX-License-Identifier: MIT
 * fx-hlupd12u: the front of glide2x.dll / glide3x.dll (sdk/voodoo/glide/
 * front.c, the production unit) with a fake kernel gate and loader, built
 * -m32 by tests/host/test_voodoo_front.py.
 *
 * Windows 9x had GLIDE2X.DLL only where a 3dfx kit had installed its board.
 * The trial of upd12u (boot 84, S3 Savage/IX) showed the image's front DLL
 * loading on a machine without a board: Half-Life's gldrv\3dfxgl.dll, which
 * imports glide2x.dll, bound to its stubs and the game start failed after
 * the mode change; hl.exe 1.0 also takes a successful
 * LoadLibraryA("glide2x") for a 3dfx card and makes "3dfxgl.dll" its OpenGL
 * driver. Cases:
 *   no board (the kernel's ENODEV, a failed call, an unknown device): the
 *     DLL refuses DLL_PROCESS_ATTACH, asks for no other DLL, and the
 *     loader's DLL_PROCESS_DETACH after the refusal frees nothing;
 *   Voodoo Graphics / Voodoo2: the DLL attaches without loading anything
 *     (not inside DllMain), the first export call loads the board's build
 *     once and forwards, a missing name raises a loader error, detach frees it;
 *   a board whose build is missing: STATUS_DLL_NOT_FOUND on each call. */
#include <stdint.h>
#include <setjmp.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/abi.h>
#include "voodoo_wire.h"

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

/* ---- the generated table of dll.py, three exports ---- */
void *cg_front_resolve(unsigned index);
int __attribute__((stdcall)) CgGlideFrontMain(void *module, unsigned long reason, void *reserved);
const unsigned cg_front_count = 3u;
const char *const cg_front_names[] = {"_grGlideInit@0", "_grSstQueryBoards@4", "_grSstScreenWidth@0"};
void *cg_front_slots[3];
static int fallback_calls;
void cg_front_unavailable(unsigned);
static int fallback0(void) { fallback_calls++; cg_front_unavailable(0); return -1; }
static int fallback1(void) { fallback_calls++; cg_front_unavailable(1); return -1; }
static int fallback2(void) { fallback_calls++; cg_front_unavailable(2); return -1; }
void *const cg_front_fallbacks[] = {(void *)fallback0, (void *)fallback1, (void *)fallback2};
typedef int (*export_fn)(void);
static int resolve0(void) { return ((export_fn)cg_front_resolve(0))(); }
static int resolve1(void) { return ((export_fn)cg_front_resolve(1))(); }
static int resolve2(void) { return ((export_fn)cg_front_resolve(2))(); }
void *const cg_front_resolvers[] = {(void *)resolve0, (void *)resolve1, (void *)resolve2};
static int call_export(unsigned i) { return ((export_fn)cg_front_slots[i])(); }

/* ---- the kernel: CIUKI_SYS_W32 / W32_RENDER3D / CIUKI_R3D_DRM control CM_VOODOO_QUERY ---- */
static uint32_t kernel_device;   /* the bound board's PCI device, 0: none (ENODEV) */
static int kernel_fails;         /* the call itself fails */
static int queries;
uint32_t cg_front_gate(uint32_t call, uint32_t a, uint32_t b, uint32_t c)
{
    struct ciuki_w32_render3d_args *r = (void *)(uintptr_t)a;
    queries++;
    if (call != CIUKI_SYS_W32 || b != sizeof(*r) || c || r->header.operation != W32_RENDER3D ||
        r->action != CIUKI_R3D_DRM || r->kind != CIUKI_DRM_CONTROL || r->token != CIUKI_DRM_VOODOO_TOKEN ||
        r->resource != CM_VOODOO_IDENTITY || r->bytes != sizeof(struct cm_voodoo_info) || !r->address)
        return (uint32_t)-22;
    if (kernel_fails) return (uint32_t)-5;
    if (!kernel_device) { r->error = 19u; r->result = 0; return 0; }   /* ENODEV without a board */
    struct cm_voodoo_info *info = (void *)(uintptr_t)r->address;
    memset(info, 0, sizeof(*info));
    info->device = kernel_device; info->fbi_mb = 4; info->tmus = 1; info->tmu_mb[0] = 4;
    r->result = sizeof(*info); r->error = 0;
    return 0;
}

/* ---- the loader ---- */
static char loaded[64];
static int loads, frees, chip_missing;
static int chip_calls;
static int chip_init(void) { chip_calls++; return 1; }
static int chip_boards(void) { chip_calls++; return 7; }
static char chip_handle;
void *__attribute__((stdcall)) LoadLibraryA(const char *name)
{
    loads++; snprintf(loaded, sizeof(loaded), "%s", name);
    return chip_missing ? 0 : &chip_handle;
}
void *__attribute__((stdcall)) GetProcAddress(void *module, const char *name)
{
    if (module != &chip_handle) return 0;
    if (!strcmp(name, "_grGlideInit@0")) return (void *)chip_init;
    if (!strcmp(name, "_grSstQueryBoards@4")) return (void *)chip_boards;
    return 0;   /* the build lacks _grSstScreenWidth@0 */
}
int __attribute__((stdcall)) FreeLibrary(void *module) { frees += module == &chip_handle; return 1; }

static jmp_buf exception;
static uint32_t exception_code;
void __attribute__((stdcall)) RaiseException(uint32_t code, uint32_t flags, uint32_t count, const uintptr_t *details)
{
    if (flags != 1 || count != (code == 0xc0000139u ? 2u : 1u) || !details || !details[0]) abort();
    exception_code = code;
    longjmp(exception, 1);
}
void __attribute__((stdcall)) ExitProcess(uint32_t code) { (void)code; abort(); }
static int unavailable(unsigned index, uint32_t code)
{
    exception_code = 0;
    if (!setjmp(exception)) { (void)call_export(index); return 0; }
    return exception_code == code;
}
static void reset(uint32_t device, int fails, int missing)
{
    kernel_device = device; kernel_fails = fails; chip_missing = missing;
    queries = loads = frees = chip_calls = fallback_calls = 0; loaded[0] = 0;
    memset(cg_front_slots, 0, sizeof(cg_front_slots));
}

static int no_board(uint32_t device, int fails, const char *what)
{
    reset(device, fails, 0);
    CHECK(CgGlideFrontMain(0, 1, 0) == 0);            /* DLL_PROCESS_ATTACH refused: LoadLibrary fails */
    CHECK(queries == 1 && loads == 0);
    CHECK(CgGlideFrontMain(0, 0, 0) == 1);            /* the loader's detach after the refusal */
    CHECK(loads == 0 && frees == 0);
    printf("PASS front %s: %s refuses DLL_PROCESS_ATTACH, loads nothing\n", CG_FRONT_API, what);
    return 0;
}

static int with_board(uint32_t device, const char *build)
{
    reset(device, 0, 0);
    CHECK(CgGlideFrontMain(0, 1, 0) == 1);
    CHECK(queries == 1 && loads == 0);                /* no DLL is loaded inside DllMain */
    for (unsigned i = 0; i < cg_front_count; i++) CHECK(cg_front_slots[i] == cg_front_resolvers[i]);
    CHECK(call_export(1) == 7 && loads == 1 && !strcmp(loaded, build) && chip_calls == 1);
    CHECK(call_export(0) == 1 && call_export(1) == 7 && loads == 1 && chip_calls == 3);
    CHECK(cg_front_slots[0] == (void *)chip_init && cg_front_slots[1] == (void *)chip_boards);
    CHECK(unavailable(2, 0xc0000139u) && fallback_calls == 1);   /* no fabricated result for a missing API */
    CHECK(queries == 1);                              /* the board named at attach */
    CHECK(CgGlideFrontMain(0, 0, 0) == 1 && frees == 1);
    for (unsigned i = 0; i < cg_front_count; i++) CHECK(cg_front_slots[i] == cg_front_fallbacks[i]);
    printf("PASS front %s: device %u attaches, first call loads %s once, forwards, frees it at detach\n",
           CG_FRONT_API, (unsigned)device, build);
    return 0;
}

int main(void)
{
    /* The trial machine: no 3dfx board. */
    if (no_board(0, 0, "no board (ENODEV)")) return 1;
    if (no_board(1, 1, "a failed kernel call")) return 1;
    if (no_board(3, 0, "an unknown device")) return 1;
    if (with_board(1, CG_FRONT_API "-voodoo1.dll")) return 1;
    if (with_board(2, CG_FRONT_API "-voodoo2.dll")) return 1;
    /* The board is there, its build is not: a loader failure on each call. */
    reset(2, 0, 1);
    CHECK(CgGlideFrontMain(0, 1, 0) == 1);
    CHECK(unavailable(1, 0xc0000135u) && unavailable(0, 0xc0000135u) && loads == 1 && fallback_calls == 2 && chip_calls == 0);
    CHECK(CgGlideFrontMain(0, 0, 0) == 1 && frees == 0);
    printf("PASS front %s: a missing board library raises STATUS_DLL_NOT_FOUND\n", CG_FRONT_API);
    return 0;
}
