/* SPDX-License-Identifier: MIT. Private little-endian spool protocol. */
#ifndef CIUKI_PRINT_OWNER_H
#define CIUKI_PRINT_OWNER_H
#include <stdint.h>
#define CP_OWNER_MAGIC 0x324f5043u
#define CP_OWNER_DOS 1u
struct cp_owner {
    uint32_t pid; /* first word preserves legacy readers */
    uint32_t magic;
    char boot[64]; /* boot-N on target; host UUID in replay fixtures */
    uint32_t flags;
    uint32_t printer;
};
_Static_assert(sizeof(struct cp_owner)==80,"private spool owner record");
#endif
