/* SPDX-License-Identifier: MIT
 * fx-i915 round 8, PE profile: posix_memalign, one of the two POSIX calls
 * libdrm 2.4.110 libdrm_intel makes that msvcrt.dll does not export
 * (sdk/mesa/compat-pe/msvcrt-exports.json; the other, getpagesize, is
 * pe_runtime.c's), over msvcrt alone (no kernel32 import), so the Wine
 * test of tests/host/test_gallium_profiles.py links this unit by itself. */
#include <errno.h>
#include <stddef.h>
#include <malloc.h>   /* msvcrt's _aligned_malloc/_aligned_free (Wine corecrt_malloc.h) */
#include <stdlib.h>
#include <string.h>
void cg_pe_free(void *);
void *cg_pe_realloc(void *, size_t);
int posix_memalign(void **out, size_t alignment, size_t size);

/* posix_memalign (POSIX.1-2008; round 8: any power-of-two alignment that is
 * a multiple of sizeof(void *), as the C library must give it, where round
 * 7 answered ENOMEM above msvcrt's 8 bytes): a block up to 8-byte alignment
 * is msvcrt's malloc block; a larger alignment takes msvcrt's
 * _aligned_malloc (an msvcrt.dll export), recorded here. Such a block must
 * be releasable with free() and resizable with realloc() (libdrm frees its
 * userptr probe page so, intel_bufmgr_gem.c has_userptr 980-998, and
 * drm_intel_bufmgr_gem_destroy), and msvcrt's free accepts only its own
 * malloc blocks: the units that call posix_memalign (libdrm_intel's, the
 * only caller in the module: Mesa's PE profile builds without
 * HAVE_POSIX_MEMALIGN, profiles.py) take free and realloc through
 * cg_pe_free and cg_pe_realloc (compat/pe/aligned_free.h, a forced include
 * of their PE build, build.py), which release a recorded block with
 * _aligned_free and give every other block to msvcrt's free/realloc
 * unchanged. A realloc of a recorded block returns a malloc block (POSIX
 * realloc keeps only malloc's alignment). The record holds
 * CG_PE_ALIGNED_BLOCKS live blocks at once (ENOMEM beyond, as for an
 * exhausted heap). */
#define CG_PE_ALIGNED_BLOCKS 256u
static struct { void *block; size_t size; } aligned_blocks[CG_PE_ALIGNED_BLOCKS];
static volatile char aligned_lock;
static void aligned_enter(void) {
    while (__atomic_test_and_set(&aligned_lock, __ATOMIC_ACQUIRE))
        ;
}
static void aligned_leave(void) { __atomic_clear(&aligned_lock, __ATOMIC_RELEASE); }
/* The record of `p`: its size, the slot cleared when `take`; -1 when p is
 * not a recorded block. */
static long long aligned_lookup(void *p, int take) {
    long long size = -1;
    aligned_enter();
    for (unsigned i = 0; i < CG_PE_ALIGNED_BLOCKS && size < 0; i++)
        if (aligned_blocks[i].block == p) {
            size = (long long)aligned_blocks[i].size;
            if (take)
                aligned_blocks[i].block = NULL;
        }
    aligned_leave();
    return size;
}
int posix_memalign(void **out, size_t alignment, size_t size) {
    if (!alignment || (alignment & (alignment - 1)) || alignment % sizeof(void *))
        return EINVAL;
    if (alignment <= 8) {
        void *p = malloc(size ? size : 1);
        if (!p)
            return ENOMEM;
        *out = p;
        return 0;
    }
    void *p = _aligned_malloc(size ? size : 1, alignment);
    if (!p)
        return ENOMEM;
    int recorded = 0;
    aligned_enter();
    for (unsigned i = 0; i < CG_PE_ALIGNED_BLOCKS && !recorded; i++)
        if (!aligned_blocks[i].block) {
            aligned_blocks[i].block = p;
            aligned_blocks[i].size = size;
            recorded = 1;
        }
    aligned_leave();
    if (!recorded) {
        _aligned_free(p);
        return ENOMEM;
    }
    *out = p;
    return 0;
}
void cg_pe_free(void *p) {
    if (p && aligned_lookup(p, 1) >= 0)
        _aligned_free(p);
    else
        free(p);
}
void *cg_pe_realloc(void *p, size_t size) {
    long long old = p ? aligned_lookup(p, 0) : -1;
    if (old < 0)
        return realloc(p, size);
    if (!size) {
        cg_pe_free(p);
        return NULL;
    }
    void *q = malloc(size);
    if (!q)
        return NULL;                 /* the old block stays valid, as realloc's */
    memcpy(q, p, (size_t)old < size ? (size_t)old : size);
    cg_pe_free(p);
    return q;
}
