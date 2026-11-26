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
 *     as "%lu" (cvg init/parse.c:1028-1052 GetRegistryKey).
 * At process detach the glue is unbound; the kernel ends a session left
 * open when the process exits (voodoo_process_exit). */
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

typedef unsigned long cg_dword;
__declspec(dllimport) void *__stdcall VirtualAlloc(void *, unsigned long, cg_dword, cg_dword);
__declspec(dllimport) int __stdcall VirtualFree(void *, unsigned long, cg_dword);
__declspec(dllimport) long __stdcall RegOpenKeyExA(void *, const char *, cg_dword, cg_dword, void **);
__declspec(dllimport) long __stdcall RegQueryValueExA(void *, const char *, cg_dword *, cg_dword *, unsigned char *,
                                                      cg_dword *);
__declspec(dllimport) long __stdcall RegCloseKey(void *);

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
        struct cm_voodoo_glide_io io = {cm_voodoo_glide_exchange_call, window, CM_VOODOO_OPEN_FULLSCREEN, registry};
        cm_voodoo_glide_bind(&io);
    } else if (reason == 0u && window) {                   /* DLL_PROCESS_DETACH */
        cm_voodoo_glide_bind(0);
        VirtualFree(window, 0, 0x8000u);
        window = 0;
    }
    return 1;
}
/* The MSVC ABI marker for floating-point use (no C runtime startup here). */
int _fltused = 0x9875;
