/* SPDX-License-Identifier: MIT
 * fx-nv30 round 4: the records of the host test's Linux-side helpers
 * (tests/host/nv30_port_linux.c), shared with the host side
 * (tests/host/nv30_port_test.c). Freestanding: plain C types only. */
#ifndef NV30_PORT_LINUX_H
#define NV30_PORT_LINUX_H

#define NV30T_MAP_PAGES 1024u

struct linuxdrm_file;
struct linuxdrm_device;

/* One mapping request: the GEM object `handle` of `file`, its first `pages`
 * pages; out: the mmap offset and every page's frame and caching
 * (LINUXDRM_CACHING_*). */
struct nv30t_map {
    struct linuxdrm_file *file;
    unsigned handle, pages;
    unsigned long long offset;
    unsigned long pfn[NV30T_MAP_PAGES];
    int caching[NV30T_MAP_PAGES];
    unsigned char seen[NV30T_MAP_PAGES];
};

struct nv30t_info {
    struct linuxdrm_device *device;
    unsigned long long ram_user, vram_available, gart_available, kernel_push_addr;
    int kernel_chid, kernel_push_vram, fence_class;
};

/* Run with linuxdrm_call (one layer operation each). */
int nv30t_map_op(void *arg);
int nv30t_info_op(void *arg);
#endif
