/* Read-only FAT inputs for the private nlplan-1 planner.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_MEASURE_H
#define CIUKI_NATIVE_LAYOUT_MEASURE_H
#include "fat.h"
struct nl_tree_measurement {
    uint64_t bytes;
    uint64_t files;
    uint64_t directories;
    uint32_t clusters;
    uint8_t sha256[32];
};
/* Caller owns a drained namespace/volume reservation. No mount, repairs,
 * directory creation, reservations or FSInfo trust. Compare every FAT copy.
 * Outputs are published only on success, including the sequence recheck. */
int fat_layout_measure_free(struct fat_volume *,uint32_t *clusters);
/* visited has ceil(volume.clusters/8) caller-owned bytes; cleared here and
 * used to reject crosslinked/cyclic chains. No volume-sized allocation.
 * prefix_units counts the DOS drive prefix, destination parent and its separator, so native
 * relocation cannot silently create an unopenable Windows path. A directory
 * fingerprint includes actual LFN/SFN, chain, attributes, raw FAT times and
 * current file bytes, in physical enumeration order. It is plan freshness
 * evidence, never an OWNER identity or authorization. */
int fat_layout_measure_tree(struct fat_volume *,const struct fat_entry *,unsigned prefix_units,
                             uint8_t *visited,size_t,struct nl_tree_measurement *);
#endif
