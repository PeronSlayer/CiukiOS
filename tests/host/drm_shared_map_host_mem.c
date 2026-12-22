/* SPDX-License-Identifier: MIT
 * fx-chromefin part 16: the host memory of drm_shared_map_host.c, apart
 * from the kernel headers (their ABI macros meet glibc's <unistd.h>). A
 * frame is a page of one memfd ("physical memory"); a view is a 32-bit
 * host range whose pages map frames. */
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
static int memfd = -1;
static unsigned char *physical;
static uint32_t frame_of[SHM_FRAMES];
static unsigned frames;
void shm_mem_init(void)
{
    if (memfd >= 0) return;
    memfd = memfd_create("ciuki-shm-host", 0);
    assert(memfd >= 0 && !ftruncate(memfd, (off_t)SHM_FRAMES * SHM_PAGE));
    physical = mmap(NULL, SHM_FRAMES * SHM_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    assert(physical != MAP_FAILED);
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
uint32_t shm_mem_reserve(uint32_t bytes)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#ifdef MAP_32BIT
    if (sizeof(void *) > 4) flags |= MAP_32BIT;
#endif
    void *at = mmap(NULL, bytes, PROT_NONE, flags, -1, 0);
    assert(at != MAP_FAILED && (uintptr_t)at + bytes <= UINT32_MAX);
    return (uint32_t)(uintptr_t)at;
}
void shm_mem_install(uint32_t address, uint32_t frame)
{
    void *at = mmap((void *)(uintptr_t)address, SHM_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, memfd,
                    (off_t)page_of(frame) * SHM_PAGE);
    assert(at == (void *)(uintptr_t)address);
}
void shm_mem_release(uint32_t base, uint32_t bytes) { assert(!munmap((void *)(uintptr_t)base, bytes)); }
