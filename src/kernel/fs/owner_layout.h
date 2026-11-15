/* Detached ACCOUNT/OWNER bundle validation; never installs a live OWNER store.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_OWNER_LAYOUT_H
#define CIUKI_OWNER_LAYOUT_H
#include "native_layout.h"
struct owner_request;
struct nl_owner_snapshot {
    const uint8_t *profiles;
    uint32_t count;
    unsigned stride;
    uint64_t generation;
    uint32_t high_uid;
};
int owner_layout_read(struct nl_blob,unsigned layout,const uint32_t sid[3],uint64_t volume,
                      uint64_t account_generation,const uint8_t account_sha256[32],
                      struct owner_request *workspace,struct nl_owner_snapshot *);
const uint8_t *owner_layout_profile(const struct nl_owner_snapshot *,uint32_t uid);
#endif
