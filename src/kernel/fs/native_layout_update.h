/* Migration-only signed manifest reader. No public staging capability.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_LAYOUT_UPDATE_H
#define CIUKI_NATIVE_LAYOUT_UPDATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct nl_migration_request {
    char version[48];
    char created[21];
    char base_image[65];
    uint8_t identity[32];
    uint8_t bridge[32];
    uint8_t recovery[32];
    uint8_t plan[32];
    uint64_t volume;
    uint64_t accounts;
    uint64_t owners;
};
/* Parser only: the existing ECDSA verifier must authenticate the original
 * bytes BEFORE any coordinator considers reservations. Ordinary cup=1/2
 * parsers and capability advertisements are deliberately unchanged. */
int nl_migration_parse(const char *,size_t,struct nl_migration_request *);
/* Compare with independent measured/confirmed bridge state, never a package's
 * own copies. Both state objects must have passed signature and plan checks. */
int nl_migration_match(const struct nl_migration_request *,const struct nl_migration_request *measured);
/* Verify ORIGINAL manifest bytes with the ordinary pinned update key, then
 * parse and bind to independent measured state. Output is atomic on error. */
int nl_migration_authenticate(const char *,size_t,const uint8_t *,size_t,
                              const struct nl_migration_request *,struct nl_migration_request *);
#endif
