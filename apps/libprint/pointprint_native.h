/* User-mode binding to the session redirector. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_NATIVE_H
#define CIUKI_POINTPRINT_NATIVE_H
#include "pointprint.h"
struct pp_inf_input;
struct pp_stage;
/* Optional typed transport for host peers. Production leaves control/close
 * NULL to use /dev/net and ordinary close(2). No credential or raw RPC API.
 * The attempt owner supplies monotonic ms and a poll for cancellation/logoff.
 * control returns 0 or negative errno. It must honor timeout_ms in records. */
struct pp_native_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
    int (*control)(void *,unsigned,void *,unsigned);
    int (*close)(void *,int);
};
int pp_native_discover(const char *target,enum pp_peer,const struct pp_native_ops *,
                       uint64_t deadline,struct pp_metadata *);
/* Pins metadata by value, re-discovers before/after copying, reads only its
 * listed files through private native source descriptors and seals staging.
 * It supplies no consent, installation, signature or execution authority. */
int pp_native_download(const struct pp_metadata *,const char *target,const struct pp_native_ops *,
                       struct pp_stage *,struct pp_manifest *);
/* Explicitly selected INF/layout under the same authorized SMB source roots.
 * Re-read/resolve both inputs from root before/after media staging. Supports
 * model-only discovery's separate source-selection path, never installation. */
int pp_native_media_download(const struct pp_inf_input *,const struct pp_inf_input *layout,
                             const char *exact_model,enum pp_peer,const char *root,
                             const struct pp_native_ops *,struct pp_stage *,struct pp_manifest *);
#endif
