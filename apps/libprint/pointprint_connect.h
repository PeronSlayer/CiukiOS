/* Shared user-mode Point and Print preparation controller. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_CONNECT_H
#define CIUKI_POINTPRINT_CONNECT_H
#include "pointprint_native.h"
struct pp_package;
struct pp_connect;
struct pp_local_disk;
enum pp_connect_protocol { PP_CONNECT_AUTO, PP_CONNECT_NT, PP_CONNECT_WIN98 };
enum pp_connect_state {
    PP_CONNECT_SELECTED, PP_CONNECT_DISCOVERING, PP_CONNECT_CONFIRM,
    PP_CONNECT_SOURCE, PP_CONNECT_COPY, PP_CONNECT_COPYING,
    PP_CONNECT_PACKAGE, PP_CONNECT_FAILED, PP_CONNECT_CANCELLED
};
struct pp_connect_view {
    enum pp_connect_state state;
    uint64_t ticket;
    int error;
    char target[PP_PATH];
    struct pp_metadata metadata;
};
/* One retained initiating-user source per controller; no secrets, privilege,
 * registry, queue or driver-host authority. The source poll must check the
 * live initiating subject/session. All calls are serialized by its owner,
 * except cancel (atomic, callable while a worker is blocked). Join the worker
 * before view/close or any other call; callbacks must not close/reenter it.
 * Inputs/callback table are copied before callbacks. No networking on open.
 * AUTO tries NT, then RAP only for absent/unsupported service; never after
 * authentication, malformed-response, timeout or transport failures. */
int pp_connect_open(const char *, enum pp_connect_protocol, const struct pp_native_ops *, struct pp_connect **);
void pp_connect_close(struct pp_connect *);
void pp_connect_cancel(struct pp_connect *);
int pp_connect_view(const struct pp_connect *, struct pp_connect_view *);
/* discover is also retry: it invalidates old consent/package/tickets. Failed
 * server copy needs fresh discovery and consent. Cancellation is permanent. */
int pp_connect_discover(struct pp_connect *);
/* Answer for the exact displayed metadata revision. Decline cancels; allow
 * permits only user-mode copying. This is not broker consent evidence. */
int pp_connect_confirm(struct pp_connect *, uint64_t ticket, int allow);
int pp_connect_copy(struct pp_connect *, uint64_t ticket, struct pp_stage *);
/* Model-only or explicit Have Disk: exact discovered model, explicit source
 * INF/layout/root; no server model replacement or automatic media guessing. */
int pp_connect_media(struct pp_connect *, uint64_t ticket, const struct pp_inf_input *,
                     const struct pp_inf_input *layout, const char *root, struct pp_stage *);
/* Have Disk on an explicit local/removable INF; exact retained model, same
 * consent ticket/lifetime and byte-only outcome as the network media path.
 * Recoverable media errors leave SOURCE with view.error for Retry/Have Disk;
 * lifetime failures and timeouts fail the attempt. No installed verdict. */
int pp_connect_local_media(struct pp_connect *, uint64_t ticket, const char *inf_path, struct pp_stage *);
/* Same consent/lifetime/retry state machine, with explicit mounted disk roots.
 * Copies the disk map before any session callback; no mount/installation. */
int pp_connect_local_media_disks(struct pp_connect *, uint64_t ticket, const char *inf_path,
                                 const struct pp_local_disk *, unsigned count, struct pp_stage *);
/* Transfers only an immutable byte/structure snapshot. No signed/usable/
 * installed verdict exists. Late cancellation/lifetime failure discards it. */
int pp_connect_package(struct pp_connect *, uint64_t ticket, struct pp_package **);
#endif
