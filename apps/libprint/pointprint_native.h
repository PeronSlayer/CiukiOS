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
/* The user's answer to a denied share ("Enter Network Password"): connect the
 * exact \\server\share device-less with the entered account/password, through
 * the initiating session's own mapping store (never SYSTEM or another user's
 * credentials, no raw RPC). PP_PASSWORD_SAVE keeps an accepted password in the
 * user's Windows 98-style password list. An existing device-less connection to
 * the same share is replaced (forced disconnect, then connect); lettered drive
 * mappings are never touched. -EACCES is a refused password/account. The record
 * sent to the redirector is erased before return; the caller erases its own
 * buffers. user may be empty (the session's account). */
#define PP_PASSWORD_SAVE 1u
int pp_native_connect_share(const char *resource,const char *user,const char *password,unsigned flags,
                            const struct pp_native_ops *,uint64_t deadline);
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
