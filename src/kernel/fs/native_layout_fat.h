/* Pinned FAT adapter storage; private to the bridge.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_FAT_H
#define CIUKI_NATIVE_LAYOUT_FAT_H
#include "fat.h"
#include "native_layout.h"
#define NL_FAT_BOUND 0x4e4c4642u
struct nl_fat {
    struct fat_volume *volume;
    struct fat_entry files[8];
    struct nl_io hooks;
    /* Physical runs of the eight pinned files (one allocation). */
    struct nl_extent *extents; unsigned extent_count[8], extent_first[8], extent_total;
    uint32_t bound; /* NL_FAT_BOUND while extents is owned */
    uint32_t media_generation;
    uint64_t physical_base;
    /* The volume's write state before the fence. */
    bool was_readonly;
    const char *was_reason,*was_diagnostic;
    uint32_t was_cluster;
};
#endif
