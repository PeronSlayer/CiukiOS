/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: the converted model VxD (vxd_model.h) executed as i386
 * code in a 32-bit process: relocated by its own .reloc, its NDIS.SYS import
 * bound to a stdcall routine of this test, then DriverEntry (the
 * Sys_Dynamic_Device_Init routine) and the DriverUnload it stores
 * (Sys_Dynamic_Device_Exit). Checks the stack balance of each call, the
 * arguments the VxD's thunks deliver, and that an unserved link traps. */
#define _GNU_SOURCE
#include <assert.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include "src/kernel/ndis/vxd.h"
#include "tests/host/ndis/vxd_model.h"

static uint32_t r32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void w32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void *take(void *ctx, uint32_t bytes) { (void)ctx; return calloc(1, bytes); }
static void give(void *ctx, void *p, uint32_t bytes) { (void)ctx; (void)bytes; free(p); }
static const struct vxd_allocator heap = { 0, take, give };
static int served(void *ctx, const char *module, const char *name)
{ (void)ctx; return !strcmp(module, "NDIS.SYS") && !strcmp(name, "NdisFreeMemory"); }

static uint32_t freed[3]; static unsigned free_calls;
static void __attribute__((stdcall)) free_memory(void *p, uint32_t length, uint32_t flags)
{ freed[0] = (uint32_t)(uintptr_t)p; freed[1] = length; freed[2] = flags; free_calls++; }

/* A stdcall call with one or two arguments; *delta is the stack pointer's
 * change across it (0 when the callee popped exactly its arguments). */
static uint32_t call(uint32_t fn, unsigned argc, uint32_t a, uint32_t b, int32_t *delta)
{
    uint32_t result; int32_t d;
    if (argc == 2)
        __asm__ volatile("movl %%esp, %%esi\n\tpushl %[b]\n\tpushl %[a]\n\tcall *%[fn]\n\t"
                         "movl %%esi, %%edi\n\tsubl %%esp, %%edi\n\tmovl %%esi, %%esp\n\t"
                         : "=a"(result), "=&D"(d) : [fn] "r"(fn), [a] "r"(a), [b] "r"(b) : "esi", "ecx", "edx", "memory", "cc");
    else
        __asm__ volatile("movl %%esp, %%esi\n\tpushl %[a]\n\tcall *%[fn]\n\t"
                         "movl %%esi, %%edi\n\tsubl %%esp, %%edi\n\tmovl %%esi, %%esp\n\t"
                         : "=a"(result), "=&D"(d) : [fn] "r"(fn), [a] "r"(a) : "esi", "ecx", "edx", "memory", "cc");
    *delta = d;
    return result;
}

static sigjmp_buf trap_return; static uint32_t trap_eip;
static void on_sigill(int sig, siginfo_t *info, void *context)
{
    (void)sig; (void)info;
    ucontext_t *uc = context;
    trap_eip = (uint32_t)uc->uc_mcontext.gregs[REG_EIP];
    siglongjmp(trap_return, 1);
}

/* Map the converted image at base, apply its relocations, bind its import. */
static uint8_t *load(const uint8_t *pe, uint32_t bytes, uint32_t base)
{
    uint8_t *m = mmap((void *)(uintptr_t)base, bytes, PROT_READ | PROT_WRITE | PROT_EXEC,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    assert(m != MAP_FAILED && (uint32_t)(uintptr_t)m == base);
    memcpy(m, pe, bytes);
    const uint8_t *o = m + r32(m + 0x3c) + 24;
    uint32_t preferred = r32(o + 28), delta = base - preferred;
    uint32_t reloc = r32(o + 96 + 8 * 5), size = r32(o + 96 + 8 * 5 + 4);
    for (uint32_t at = reloc; at < reloc + size;) {
        uint32_t page = r32(m + at), block = r32(m + at + 4);
        assert(block >= 8 && !(block & 3));
        for (uint32_t k = 8; k < block; k += 2) {
            uint16_t e = (uint16_t)(m[at + k] | m[at + k + 1] << 8);
            if (e >> 12 == 3) w32(m + page + (e & 4095u), r32(m + page + (e & 4095u)) + delta);
            else assert(e >> 12 == 0);
        }
        at += block;
    }
    uint32_t desc = r32(o + 96 + 8 * 1);
    assert(desc && !strcmp((const char *)m + r32(m + desc + 12), "NDIS.SYS"));
    uint32_t ilt = r32(m + desc), iat = r32(m + desc + 16), bound = 0;
    for (uint32_t i = 0; r32(m + ilt + 4 * i); i++) {
        const char *name = (const char *)m + r32(m + ilt + 4 * i) + 2;
        assert(!strcmp(name, "NdisFreeMemory"));
        w32(m + iat + 4 * i, (uint32_t)(uintptr_t)free_memory); bound++;
    }
    assert(bound == 1 && !r32(m + desc + 20));
    return m;
}

int main(void)
{
    struct sigaction sa; memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_sigill; sa.sa_flags = SA_SIGINFO; sigemptyset(&sa.sa_mask);
    assert(!sigaction(SIGILL, &sa, 0));
    static uint8_t file[8192];
    uint32_t n = vxd_model_build(file, 0);
    struct vxd_census c; const char *why = 0; uint8_t *pe; uint32_t pe_bytes;
    assert(vxd_convert(file, n, served, 0, &heap, &pe, &pe_bytes, &c, &why) || (fprintf(stderr, "%s\n", why), 0));
    uint32_t entry, exit_rva;
    assert(vxd_routines(pe, pe_bytes, &entry, &exit_rva));
    const uint32_t base = 0x20000000u;
    uint8_t *m = load(pe, pe_bytes, base);
    static uint32_t driver_object[64];
    int32_t delta = -1;
    uint32_t status = call(base + entry, 2, (uint32_t)(uintptr_t)driver_object, 0, &delta);
    assert(status == 0 && delta == 0);
    /* Control_Proc ran Sys_Dynamic_Device_Init: EBX the VM block, the DDB
     * address through entry ordinal 1, NdisFreeMemory(g100, 10h, 5678h)
     * through the VxDJmp thunk, the spin-lock "ret" (cdecl) balanced. */
    assert(r32(m + 0x2100) == 0x11223344u && r32(m + 0x2188) == base + 0x2000u);
    assert(r32(m + 0x2180) == base + 0x5000u);
    assert(free_calls == 1 && freed[0] == base + 0x2100u && freed[1] == 0x10 && freed[2] == 0x5678);
    assert(driver_object[0x34 / 4] == base + exit_rva);
    status = call(driver_object[0x34 / 4], 1, (uint32_t)(uintptr_t)driver_object, 0, &delta);
    assert(delta == 0 && r32(m + 0x2184) == 1);
    /* The unreferenced NdisRegisterMac thunk traps (UD2 in .vxdstub). */
    if (!sigsetjmp(trap_return, 1)) { (void)call(base + 0x1000u + VXD_MODEL_T1, 1, 0, 0, &delta); assert(0); }
    assert(trap_eip >= base + 0x4000u && trap_eip < base + 0x5000u && m[trap_eip - base] == 0x0f && m[trap_eip - base + 1] == 0x0b);
    vxd_release(&heap, pe, pe_bytes);
    /* A failing init: Control_Proc returns with CF set. */
    n = vxd_model_build(file, VXD_MODEL_FAIL);
    assert(vxd_convert(file, n, served, 0, &heap, &pe, &pe_bytes, &c, &why));
    const uint32_t base2 = 0x21000000u;
    uint8_t *m2 = load(pe, pe_bytes, base2);
    memset(driver_object, 0, sizeof(driver_object));
    status = call(base2 + entry, 2, (uint32_t)(uintptr_t)driver_object, 0, &delta);
    assert(status == 0xc0000001u && delta == 0 && free_calls == 2 && r32(m2 + 0x2184) == 0);
    vxd_release(&heap, pe, pe_bytes);
    printf("PASS round 33 i386 converted VxD: Sys_Dynamic_Device_Init/Exit through Control_Proc, "
           "NdisGetVersion in image, VxDJmp to a stdcall export, cdecl return, invalid link trapped, failed init\n");
    return 0;
}
