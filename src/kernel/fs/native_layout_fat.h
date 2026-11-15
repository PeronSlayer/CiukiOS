/* Pinned FAT adapter storage; private to the bridge.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_FAT_H
#define CIUKI_NATIVE_LAYOUT_FAT_H
#include "fat.h"
#include "native_layout.h"
struct nl_fat {
    struct fat_volume *volume;
    struct fat_entry files[8];
    struct nl_io hooks;
    uint32_t media_generation;
    uint64_t physical_base;
};
#endif
