/* SPDX-License-Identifier: MIT -- private libsetup/UI bridge, not SDK ABI. */
#ifndef ST_COPY_H
#define ST_COPY_H
#include <stdint.h>
struct st_copy_status {
    uint32_t total[2]; /* 0: system files, 1: programs/games/shared assets */
    uint32_t done[2];
    unsigned active; /* class + 1 through completion callbacks; zero during verification */
    unsigned verifying;
    uint32_t verified_files;
    uint64_t verified_bytes;
};
void st_copy_snapshot(struct st_copy_status *);
#endif
