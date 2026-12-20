/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 8: the host half of a client's GTT mapping (see
 * i915_aperture_host.h): addresses below 4 GiB reserved per mapping, the
 * SIGSEGV of a first access, the page loaded with what the CPU reads
 * through the aperture, the client's changes written back before the
 * kernel runs or at a revoke. Its own translation unit: the host C
 * library's <signal.h> and <unistd.h> collide with CiukiOS's abi.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "i915_aperture_host_api.h"
#ifndef MAP_32BIT
#define MAP_32BIT 0
#endif

struct aph_map {
    struct aph_map *next;
    void *map;                 /* the adapter's record (linuxdrm_ciuki_map) */
    uint8_t *base;
    uint32_t pages, prot;
    uint8_t *loaded;
    uint32_t *frame;
    uint8_t *pristine;
};
static struct aph_map *maps;
static struct aph_ops ops;
static struct aph_stats st;
/* fx-intelops round 4: a fault outside every client mapping may belong to
 * another host half of the same harness (tests/host/i915_uxa_fault_host.c:
 * the kernel's lazy native aliases of the X server the client presents
 * through, tests/host/mesa_i915_uxa_wgl_client.c). It returns 1 when it
 * took the fault; absent, the fault is this file's failure as before. */
int aph_foreign_fault(int sig, siginfo_t *si, void *uc) __attribute__((weak));

static void die(const char *what)
{
    fprintf(stderr, "FAIL i915_aperture_host: %s\n", what);
    abort();
}
static void drop(struct aph_map *a, uint32_t i)
{
    if (!a->loaded[i]) return;
    uint8_t *page = a->base + (size_t)i * 4096u, *old = a->pristine + (size_t)i * 4096u;
    for (uint32_t at = 0; at < 4096u;) {
        if (page[at] == old[at]) { at++; continue; }
        uint32_t end = at;
        while (end < 4096u && page[end] != old[end]) end++;
        if (ops.rw(a->frame[i], at, page + at, end - at, 1) && !st.failure) st.failure = "write-back fault";
        st.writebacks++;
        st.written_bytes += end - at;
        at = end;
    }
    if (mprotect(page, 4096u, PROT_NONE)) die("mprotect");
    a->loaded[i] = 0;
}
void aph_sync(void)
{
    for (struct aph_map *a = maps; a; a = a->next)
        for (uint32_t i = 0; i < a->pages; i++) drop(a, i);
}
static void segv(int sig, siginfo_t *si, void *uc)
{
    (void)uc;
    uintptr_t addr = (uintptr_t)si->si_addr;
    for (struct aph_map *a = maps; a; a = a->next) {
        if (addr < (uintptr_t)a->base || addr - (uintptr_t)a->base >= (size_t)a->pages * 4096u) continue;
        uint32_t i = (uint32_t)((addr - (uintptr_t)a->base) >> 12), frame = 0;
        if (a->loaded[i]) break;                            /* a store to a read-only mapping */
        int kernel = 0;
        if (ops.frame(a->map, i, &frame, &kernel)) break;   /* the kernel delivers SIGSEGV */
        if (kernel) st.kernel_faults++;
        uint8_t *page = a->base + (size_t)i * 4096u;
        if (mprotect(page, 4096u, PROT_READ | PROT_WRITE)) die("mprotect");
        if (ops.rw(frame, 0, page, 4096u, 0)) break;
        memcpy(a->pristine + (size_t)i * 4096u, page, 4096u);
        if (!(a->prot & 2u) && mprotect(page, 4096u, PROT_READ)) die("mprotect");
        a->frame[i] = frame;
        a->loaded[i] = 1;
        st.loads++;
        if (ops.is_aperture(frame)) st.aperture_pages++;
        return;
    }
    if (aph_foreign_fault && aph_foreign_fault(sig, si, uc)) return;
    fprintf(stderr, "FAIL i915_aperture_host: unhandled fault at %p\n", si->si_addr);
    signal(sig, SIG_DFL);
    raise(sig);
}
void aph_init(const struct aph_ops *o)
{
    static int installed;
    ops = *o;
    if (installed) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = segv;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSEGV, &sa, NULL)) die("sigaction");
    installed = 1;
}
int aph_map(void *map, uint32_t pages, uint32_t prot, uint32_t *address, void **cookie)
{
    size_t bytes = (size_t)pages * 4096u;
    struct aph_map *a = calloc(1, sizeof(*a));
    uint8_t *base = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (!a || base == MAP_FAILED || (uint64_t)(uintptr_t)base + bytes > 0xffffffffull) {
        if (base != MAP_FAILED) munmap(base, bytes);
        free(a);
        return -12;                                         /* ENOMEM */
    }
    a->map = map; a->base = base; a->pages = pages; a->prot = prot;
    a->loaded = calloc(pages, 1); a->frame = calloc(pages, sizeof(uint32_t)); a->pristine = malloc(bytes);
    if (!a->loaded || !a->frame || !a->pristine) die("allocation");
    a->next = maps; maps = a;
    st.maps++; st.live++;
    *address = (uint32_t)(uintptr_t)base;
    *cookie = a;
    return 0;
}
void aph_revoke(void *cookie, uint32_t first, uint32_t count)
{
    struct aph_map *a = cookie;
    for (uint32_t i = first; i < first + count && i < a->pages; i++) drop(a, i);
    st.revoked_pages += count;
}
void *aph_unmap(void *cookie)
{
    struct aph_map *a = cookie;
    for (uint32_t i = 0; i < a->pages; i++) drop(a, i);
    for (struct aph_map **at = &maps; *at; at = &(*at)->next)
        if (*at == a) { *at = a->next; break; }
    if (munmap(a->base, (size_t)a->pages * 4096u)) die("munmap");
    void *map = a->map;
    free(a->loaded); free(a->frame); free(a->pristine); free(a);
    st.unmaps++; st.live--;
    return map;
}
const struct aph_stats *aph_stats(void) { return &st; }
