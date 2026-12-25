/* SPDX-License-Identifier: GPL-2.0-only
 * The Glide glue's board window for the native (x86-64) client tests, as the
 * module reserves it on CiukiOS (sdk/voodoo/glide/dll.c): page aligned in
 * 32-bit address space, because the session registers its LFB range with a
 * 32-bit address (CM_VOODOO_LFB_TRAP, fx-tdfxfin Part 11). These tests make
 * no LFB access, so the whole window is ordinary memory. */
#ifndef CIUKI_HOST_VOODOO_NATIVE_WINDOW_H
#define CIUKI_HOST_VOODOO_NATIVE_WINDOW_H
#include <stddef.h>
#include <sys/mman.h>
static inline unsigned char *voodoo_native_window(size_t bytes)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#ifdef MAP_32BIT
    if (sizeof(void *) > 4u) flags |= MAP_32BIT;   /* x86-64: the low 2 GiB */
#endif
    void *p = mmap(NULL, bytes, PROT_READ | PROT_WRITE, flags, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
#endif
