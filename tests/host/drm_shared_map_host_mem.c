/* SPDX-License-Identifier: MIT
 * fx-chromefin part 16: the host memory of drm_shared_map_host.c, apart
 * from the kernel headers (their ABI macros meet glibc's <unistd.h>). A
 * frame is a page of one memfd ("physical memory"); a view is a 32-bit
 * host range whose pages map frames.
 * Part 17 (review r8 finding 1): views are placed first-fit in one reserved
 * 32-bit window, the lowest free range first, as src/kernel/proc/uaddr.c
 * first_fit walks the extents from CIUKI_MMAP_BASE (ua_map_shared): an
 * address a removed view released is given to the next view that fits. A
 * released range is mapped PROT_NONE again, so a stale access faults. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "drm_shared_map_host.h"
#define SHM_FRAMES 64u
#define SHM_PAGE 4096u
#define SHM_WINDOW_PAGES 64u   /* the view window: 256 KiB of 32-bit addresses */
static int memfd = -1;
static unsigned char *physical;
static uint32_t frame_of[SHM_FRAMES];
static unsigned frames;
static uint32_t window;                 /* the window's first address */
static unsigned char used[SHM_WINDOW_PAGES];
void shm_mem_init(void)
{
    if (memfd >= 0) return;
    memfd = memfd_create("ciuki-shm-host", 0);
    assert(memfd >= 0 && !ftruncate(memfd, (off_t)SHM_FRAMES * SHM_PAGE));
    physical = mmap(NULL, SHM_FRAMES * SHM_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    assert(physical != MAP_FAILED);
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#ifdef MAP_32BIT
    if (sizeof(void *) > 4) flags |= MAP_32BIT;
#endif
    void *at = mmap(NULL, SHM_WINDOW_PAGES * SHM_PAGE, PROT_NONE, flags, -1, 0);
    assert(at != MAP_FAILED && (uintptr_t)at + SHM_WINDOW_PAGES * SHM_PAGE <= UINT32_MAX);
    window = (uint32_t)(uintptr_t)at;
}
static unsigned page_of(uint32_t frame)
{
    frame &= ~(SHM_PAGE - 1);
    for (unsigned i = 0; i < frames; i++) if (frame_of[i] == frame) return i;
    assert(frames < SHM_FRAMES);
    frame_of[frames] = frame;
    memset(physical + (size_t)frames * SHM_PAGE, 0, SHM_PAGE);
    return frames++;
}
unsigned char *shm_host_frame(uint32_t frame) { return physical + (size_t)page_of(frame) * SHM_PAGE; }
/* The lowest free run of whole pages (uaddr.c first_fit). */
uint32_t shm_mem_reserve(uint32_t bytes)
{
    unsigned pages = (bytes + SHM_PAGE - 1) / SHM_PAGE, run = 0;
    assert(pages && pages <= SHM_WINDOW_PAGES);
    for (unsigned i = 0; i < SHM_WINDOW_PAGES; i++) {
        run = used[i] ? 0 : run + 1;
        if (run == pages) {
            unsigned first = i + 1 - pages;
            memset(used + first, 1, pages);
            return window + first * SHM_PAGE;
        }
    }
    assert(!"shm host: view window full");
    return 0;
}
void shm_mem_install(uint32_t address, uint32_t frame)
{
    void *at = mmap((void *)(uintptr_t)address, SHM_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, memfd,
                    (off_t)page_of(frame) * SHM_PAGE);
    assert(at == (void *)(uintptr_t)address);
}
void shm_mem_release(uint32_t base, uint32_t bytes)
{
    unsigned pages = (bytes + SHM_PAGE - 1) / SHM_PAGE, first = (base - window) / SHM_PAGE;
    assert(base >= window && !((base - window) % SHM_PAGE) && first + pages <= SHM_WINDOW_PAGES);
    void *at = mmap((void *)(uintptr_t)base, (size_t)pages * SHM_PAGE, PROT_NONE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    assert(at == (void *)(uintptr_t)base);
    for (unsigned i = 0; i < pages; i++) { assert(used[first + i]); used[first + i] = 0; }
}
