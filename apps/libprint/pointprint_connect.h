/* Shared user-mode Point and Print preparation controller. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_CONNECT_H
#define CIUKI_POINTPRINT_CONNECT_H
#include "pointprint_native.h"
#include "pointprint_local.h"
struct pp_package;
struct pp_connect;
enum pp_connect_protocol { PP_CONNECT_AUTO, PP_CONNECT_NT, PP_CONNECT_WIN98 };
enum pp_connect_state {
    PP_CONNECT_SELECTED, PP_CONNECT_DISCOVERING, PP_CONNECT_CONFIRM,
    PP_CONNECT_SOURCE, PP_CONNECT_COPY, PP_CONNECT_COPYING,
    PP_CONNECT_PACKAGE, PP_CONNECT_FAILED, PP_CONNECT_CANCELLED,
    PP_CONNECT_PASSWORD /* a share refused access: ask for its password */
};
struct pp_connect_view {
    enum pp_connect_state state;
    uint64_t ticket;
    int error;
    char target[PP_PATH];
    struct pp_metadata metadata;
    /* In SOURCE after a missing-media failure: the "Insert disk" prompt data.
     * Zero reason means a different source error (see error). */
    struct pp_local_need need;
    /* PASSWORD: the exact \\server\share that refused access (never a secret)
     * and the state the attempt resumes in after a connection succeeds. */
    char denied[PP_PATH];
    enum pp_connect_state resume;
    /* PASSWORD: 1 when the denied share's server uses user-level security (the prompt has a user name and a
     * password; empty user = the session's account), 0 for share level (password only). Unknown = 1. */
    unsigned user_level;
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
/* Continuation 21: the server-less preparation of the Add Printer Wizard's Have Disk and AddPrinterDriver. The controller starts in CONFIRM for the exact model
 * (no discovery: view.target is PP_LOCAL_TARGET, metadata.model the model, no files, nonzero ticket); pp_connect_confirm(allow) moves to SOURCE, and the source is
 * pp_connect_local_media_disks (an explicit INF, the Insert Disk flow) as for a model-only server. discover, copy and the network media call are -EINVAL on it.
 * The model is 1..127 printable ASCII characters without a backslash (it names the driver key). No networking, no source touched, no authority: the
 * user's consent and the administrator's install are the wizard's and the broker's. -EINVAL for a bad model or arguments. */
int pp_connect_open_local(const char *model, const struct pp_native_ops *, struct pp_connect **);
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
/* Source-password flow (Windows 98 "Enter Network Password"): when discovery,
 * the driver copy or the network media read is refused with EACCES while the
 * initiating session is still live, the state becomes PASSWORD with
 * view.denied naming the exact share. The answer connects only that share, in
 * the initiating session's own mapping store (pp_native_connect_share), keeps
 * every other mapping and password choice, and returns to view.resume with the
 * same consent ticket (no repeated consent after a copy was confirmed; discovery
 * has no consent yet). The server's security mode (view.user_level) is learned by a
 * negotiate-only probe when PASSWORD is entered: share-level servers take a password
 * only (a user name is EINVAL), user-level servers a user name and password. A refused
 * password stays in PASSWORD with no attempt limit: as in Windows, the prompt returns
 * until the user cancels (pp_connect_cancel). The controller keeps no password: the
 * caller erases its buffers. */
int pp_connect_password(struct pp_connect *, uint64_t ticket, const char *user,
                        const char *password, unsigned flags);
/* Interactive disk switching (Windows 98 SetupAPI "Insert Disk"): when a
 * disk-set attempt stops for missing media, view.need names the disk, tag,
 * description and sought file. Retry = call pp_connect_local_media_disks again
 * with the same map; Browse = pp_local_need_browse then call again; Cancel =
 * pp_connect_cancel. Every attempt re-reads and re-binds the whole source under
 * the same consent ticket; skipping files is never offered. */
/* Transfers only an immutable byte/structure snapshot. No signed/usable/
 * installed verdict exists. Late cancellation/lifetime failure discards it. */
int pp_connect_package(struct pp_connect *, uint64_t ticket, struct pp_package **);
#endif
