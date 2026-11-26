/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the front of glide2x.dll / glide3x.dll (dll.py).
 * Windows 9x installed the Glide DLL of the one 3dfx board in the machine;
 * the CiukiOS image carries both chips' builds (glide<api>-voodoo1.dll for
 * the Voodoo Graphics, glide<api>-voodoo2.dll for the Voodoo2). At the first
 * call of any export (not in DllMain, where loading another DLL is unsafe)
 * the kernel's CM_VOODOO_QUERY (voodoo_wire.h; the board's identity and
 * Glide's own detection, what grGlideInit runs) names the board, that DLL
 * is loaded, and each export of this DLL (dll.py's generated table: the union of the two
 * builds' exports) jumps to the function of the same name there. Without a
 * board, or for a name the loaded build lacks, the export is a stub of the
 * same stack size that returns 0 (FXFALSE, no boards; 0.0 for the float
 * functions), as a Glide DLL without hardware answers grSstQueryBoards and
 * grSstQueryHardware. */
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

extern const unsigned cg_front_count;
extern const char *const cg_front_names[];
extern void *cg_front_slots[];
extern void *const cg_front_fallbacks[];

uint32_t cg_front_gate(uint32_t call, uint32_t a, uint32_t b, uint32_t c);
__asm__(".text\n"
        ".globl _cg_front_gate\n"
        "_cg_front_gate:\n"
        " pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        " movl 20(%esp),%eax\n movl 24(%esp),%ebx\n movl 28(%esp),%ecx\n movl 32(%esp),%edx\n"
        " xorl %esi,%esi\n xorl %edi,%edi\n xorl %ebp,%ebp\n"
        " pushl $1f\n pushl $0x7ffe0100\n retl\n"
        "1:\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n retl\n");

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
    a.resource = CM_VOODOO_QUERY;
    a.bytes = sizeof(info);
    a.address = (uint32_t)(uintptr_t)&info;
    int32_t e = (int32_t)cg_front_gate(CIUKI_SYS_W32, (uint32_t)(uintptr_t)&a, (uint32_t)sizeof(a), 0);
    if (e < 0 || a.error || !a.result) return 0;
    return info.device == 1u || info.device == 2u ? info.device : 0u;
}

static void *chip;
static volatile int resolved;
extern void *const cg_front_resolvers[];
/* The first call of any export: load the board's DLL (outside the loader's
 * DllMain), fill every slot, return the called export's target. */
void *cg_front_resolve(unsigned index)
{
    if (!resolved) {
        uint32_t device = board();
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
        for (unsigned i = 0; i < cg_front_count; i++) cg_front_slots[i] = cg_front_resolvers[i];
    } else if (reason == 0u && chip) {                     /* DLL_PROCESS_DETACH */
        for (unsigned i = 0; i < cg_front_count; i++) cg_front_slots[i] = cg_front_fallbacks[i];
        FreeLibrary(chip);
        chip = 0;
    }
    return 1;
}
int _fltused = 0x9875;
