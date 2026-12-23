/* SPDX-License-Identifier: GPL-2.0-only
 * fx-h6vma: the record of the i915 host test's Linux-side helper
 * (tests/host/i915_port_linux.c), shared with the host side
 * (tests/host/i915_port_test.c). Freestanding: plain C types only. */
#ifndef I915_PORT_LINUX_H
#define I915_PORT_LINUX_H

/* The most pages one call examines. */
#define I915T_SHMEM_PAGES 4u

/* Run with linuxdrm_call (one layer operation). Cleans the cached pages
 * first..last (inclusive) of the shmem file whose address_space is `space`
 * as a Linux caller does (find_lock_page, clear_page_dirty_for_io,
 * unlock_page, put_page), then runs invalidate_mapping_pages(space, first,
 * last). Before the call, every page must be cached and held only by the
 * cache once the lookup's reference is put. Bit i of a mask is page
 * first + i. */
struct i915t_shmem_invalidate {
    const void *space;          /* in: the space NATIVE_MAPPER's map callback received */
    unsigned long first, last;  /* in: the page range, inclusive */
    unsigned long evicted;      /* out: invalidate_mapping_pages' answer */
    unsigned int mapped;        /* out: ldrm_file_range_mapped of each page before the call */
    unsigned int kept;          /* out: still cached after the call */
    unsigned int same;          /* out: kept, and the same struct page that was cleaned */
    int line;                   /* out: the helper line of a failed precondition (0: none) */
};
int i915t_shmem_invalidate_op(void *arg);
#endif
