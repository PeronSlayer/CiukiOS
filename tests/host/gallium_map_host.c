/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: the host-OS mechanics of the client-mapping
 * end-to-end test (gallium_map_kernel.c): the memfd "physical RAM" arena,
 * real aliasing mappings of its pages, absent (PROT_NONE) pages, and
 * SIGSEGV as the page fault. A unit of its own: the CiukiOS headers of the
 * kernel half define PROT_*, MAP_* and SEGV_* with the kernel's values,
 * which cannot share a unit with the C library's <sys/mman.h>/<signal.h>. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "tests/host/gallium_map_host.h"

static int arena_fd = -1;
static unsigned char *arena;
static size_t arena_bytes;
static int (*fault_handler)(void *address);
static sigjmp_buf *armed;

unsigned char *hm_arena(unsigned pages)
{
    arena_bytes = (size_t)pages * 4096u;
    arena_fd = memfd_create("ciuki-ram", 0);
    if (arena_fd < 0 || ftruncate(arena_fd, (off_t)arena_bytes)) return NULL;
    arena = mmap(NULL, arena_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, arena_fd, 0);
    return arena == MAP_FAILED ? NULL : arena;
}
void hm_arena_close(void)
{
    munmap(arena, arena_bytes);
    close(arena_fd);
}
unsigned char *hm_reserve(unsigned pages)
{
    void *va = mmap(NULL, (size_t)pages * 4096u, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return va == MAP_FAILED ? NULL : va;
}
int hm_map(unsigned char *va, unsigned arena_page, int writable)
{
    return mmap(va, 4096u, PROT_READ | (writable ? PROT_WRITE : 0), MAP_SHARED | MAP_FIXED, arena_fd,
                (off_t)arena_page * 4096) == MAP_FAILED ? -1 : 0;
}
int hm_absent(unsigned char *va, unsigned pages)
{
    return mmap(va, (size_t)pages * 4096u, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED ? -1 : 0;
}
void hm_release(unsigned char *va, unsigned pages) { munmap(va, (size_t)pages * 4096u); }

static void on_segv(int sig, siginfo_t *si, void *uc)
{
    (void)sig; (void)uc;
    if (fault_handler && !fault_handler(si->si_addr)) return;   /* resolved: the access runs again */
    if (armed) siglongjmp(*armed, 1);
    fprintf(stderr, "FAIL unexpected SIGSEGV at %p\n", si->si_addr);
    _exit(2);
}
int hm_fault_handler(int (*handler)(void *address))
{
    fault_handler = handler;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_segv;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    return sigaction(SIGSEGV, &sa, NULL);
}
void kernel_arm(void *env) { armed = env; }
