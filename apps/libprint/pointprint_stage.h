/* Attempt-owned user staging, never a privileged package store.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_STAGE_H
#define CIUKI_POINTPRINT_STAGE_H
#include "pointprint.h"
struct pp_stage {
    char path[PP_PATH];
    char names[PP_FILES][PP_NAME];
    unsigned owned, count, sealed;
    int fd;
};
/* parent must be the caller's already verified profile Temp directory.
 * nonce comes from the existing random service. No environment lookup. */
int pp_stage_init(struct pp_stage *, const char *parent, const uint8_t nonce[16]);
int pp_stage_begin(struct pp_stage *);
int pp_stage_open(struct pp_stage *, const char *name);
int pp_stage_write(struct pp_stage *, const void *, unsigned);
int pp_stage_finish(struct pp_stage *);
int pp_stage_seal(struct pp_stage *, const struct pp_manifest *);
/* Idempotent; never removes a directory whose exclusive creation failed. */
void pp_stage_abort(struct pp_stage *);
#endif
