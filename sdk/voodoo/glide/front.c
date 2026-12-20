/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the front of glide2x.dll / glide3x.dll (dll.py).
 * Windows 9x installed the Glide DLL of the one 3dfx board in the machine;
 * the CiukiOS image carries both chips' builds (glide<api>-voodoo1.dll for
 * the Voodoo Graphics, glide<api>-voodoo2.dll for the Voodoo2). At the first
 * call of any export (not in DllMain, where loading another DLL is unsafe)
 * the kernel's CM_VOODOO_QUERY (voodoo_wire.h; the board's identity and
 * Glide's own detection, what grGlideInit runs) names the board, that DLL
 * is loaded, and each export of this DLL (dll.py's generated table: the union of the two
 * builds' exports) jumps to the function of the same name there. A missing
 * library or export raises a noncontinuable loader exception in the calling
 * process; it never supplies a fabricated result for an original API.
 *
 * fx-hlupd12u: without a board the DLL does not load at all. Windows 9x had
 * GLIDE2X.DLL/GLIDE3X.DLL only where a 3dfx kit had installed its board
 * (Voodoo Graphics kit 3.01.00 voodoo.inf [Voodoo.Copy] and Voodoo2 kit
 * 3.02.02 voodoo2.inf [Voodoo2.Copy] copy them with the device, DestDir 11),
 * and programs read "the Glide DLL loads" as "a 3dfx card is here":
 * Half-Life 1.0's launcher makes "3dfxgl.dll" its OpenGL driver when
 * LoadLibraryA("glide2x") succeeds (hl.exe 0x40e14a, and 0x472aa6 in its
 * Video modes dialog), and its gldrv\3dfxgl.dll imports glide2x.dll
 * statically, so on a machine without the kit that driver's own load fails.
 * The image carries the DLLs for every machine (one image, detection at
 * boot); DLL_PROCESS_ATTACH therefore asks the kernel for the board and
 * returns FALSE without one: LoadLibrary fails and so does a module that
 * imports this DLL, as where no kit was installed (ERROR_DLL_INIT_FAILED
 * here, ERROR_MOD_NOT_FOUND there). CM_VOODOO_QUERY needs no session and
 * answers ENODEV without a board; opengl32's gl_board_query asks the same
 * question at any time. Trial upd12u boot 84 (S3 Savage/IX): the front
 * loaded, gldrv\3dfxgl.dll bound to the stubs, and Half-Life's game start
 * failed after its mode change instead of at the driver's load. The stubs
 * are replaced by explicit loader exceptions for missing libraries/names. */
#include <stdint.h>
#include <string.h>
#ifdef CIUKI_MESA_PE
#define _WIN32 1
#endif
#include <ciuki/abi.h>
#ifdef CIUKI_MESA_PE
#undef _WIN32
#endif
#include "voodoo_wire.h"

typedef unsigned long cg_dword;
__declspec(dllimport) void *__stdcall LoadLibraryA(const char *);
__declspec(dllimport) void *__stdcall GetProcAddress(void *, const char *);
__declspec(dllimport) int __stdcall FreeLibrary(void *);
__declspec(dllimport) void __stdcall RaiseException(uint32_t, uint32_t, uint32_t, const uintptr_t *);
__declspec(dllimport) void __stdcall ExitProcess(uint32_t);

extern const unsigned cg_front_count;
extern const char *const cg_front_names[];
extern void *cg_front_slots[];
extern void *const cg_front_fallbacks[];

uint32_t cg_front_gate(uint32_t call, uint32_t a, uint32_t b, uint32_t c);
#ifndef CG_FRONT_HOST_TEST   /* tests/host/voodoo_front_test.c supplies the gate and the loader */
__asm__(".text\n"
        ".globl _cg_front_gate\n"
        "_cg_front_gate:\n"
        " pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        " movl 20(%esp),%eax\n movl 24(%esp),%ebx\n movl 28(%esp),%ecx\n movl 32(%esp),%edx\n"
        " xorl %esi,%esi\n xorl %edi,%edi\n xorl %ebp,%ebp\n"
        " pushl $1f\n pushl $0x7ffe0100\n retl\n"
        "1:\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n retl\n");
#endif

/* The board's PCI device (0x0001 Voodoo Graphics, 0x0002 Voodoo2), or 0. */
static uint32_t board(void)
{
    struct cm_voodoo_info info;
    struct ciuki_w32_render3d_args a;
    memset(&info, 0, sizeof(info));
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = CIUKI_DRM_CONTROL;
    a.token = CIUKI_DRM_VOODOO_TOKEN;
    /* Select the original chip library before it loads its INI file. A
     * default DAC search here would reject a custom-only DAC in DllMain. */
    a.resource = CM_VOODOO_IDENTITY;
    a.bytes = sizeof(info);
    a.address = (uint32_t)(uintptr_t)&info;
    int32_t e = (int32_t)cg_front_gate(CIUKI_SYS_W32, (uint32_t)(uintptr_t)&a, (uint32_t)sizeof(a), 0);
    if (e < 0 || a.error || !a.result) return 0;
    return info.device == 1u || info.device == 2u ? info.device : 0u;
}

static void *chip;
static volatile int resolved;
static uint32_t attached;   /* the board DLL_PROCESS_ATTACH found */
extern void *const cg_front_resolvers[];
/* Each generated fallback thunk supplies its export index and cannot
 * return. Match the loader's missing-library/name failure instead of
 * pretending that a board-specific extension succeeded. */
void cg_front_unavailable(unsigned index)
{
    const char *dll = attached == 1u ? CG_FRONT_API "-voodoo1.dll" : CG_FRONT_API "-voodoo2.dll";
    uintptr_t details[2] = {(uintptr_t)(index < cg_front_count ? cg_front_names[index] : "?"), (uintptr_t)dll};
    uint32_t status = chip ? 0xc0000139u : 0xc0000135u;
    RaiseException(status, 1u, chip ? 2u : 1u, chip ? details : details + 1);
    /* A broken/unexpected exception handler must not resume a missing API. */
    ExitProcess(status);
    __builtin_trap();
}
/* The first call of any export: load the board's DLL (outside the loader's
 * DllMain), fill every slot, return the called export's target. */
void *cg_front_resolve(unsigned index)
{
    if (!resolved) {
        uint32_t device = attached;
        void *h = device ? LoadLibraryA(device == 1u ? CG_FRONT_API "-voodoo1.dll" : CG_FRONT_API "-voodoo2.dll") : 0;
        for (unsigned i = 0; i < cg_front_count; i++) {
            void *f = h ? GetProcAddress(h, cg_front_names[i]) : 0;
            cg_front_slots[i] = f ? f : cg_front_fallbacks[i];
        }
        chip = h;
        resolved = 1;
    }
    return cg_front_slots[index];
}
int __stdcall CgGlideFrontMain(void *module, cg_dword reason, void *reserved)
{
    (void)module; (void)reserved;
    if (reason == 1u) {                                    /* DLL_PROCESS_ATTACH */
        /* No 3dfx board: no Glide DLL (above). The loader calls
         * DLL_PROCESS_DETACH after a refused attach, as Windows does; it
         * finds nothing to undo. */
        attached = board();
        if (!attached) return 0;
        resolved = 0;
        for (unsigned i = 0; i < cg_front_count; i++) cg_front_slots[i] = cg_front_resolvers[i];
    } else if (reason == 0u) {                             /* DLL_PROCESS_DETACH */
        if (chip) {
            for (unsigned i = 0; i < cg_front_count; i++) cg_front_slots[i] = cg_front_fallbacks[i];
            FreeLibrary(chip);
            chip = 0;
        }
        attached = 0;
    }
    return 1;
}
int _fltused = 0x9875;
