/* Private discovery adapter; no network or installation authority.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_SMB_H
#define CIUKI_POINTPRINT_SMB_H
#include "pointprint.h"
struct smb_client;
/* Caller serializes an already authenticated, session-owned IPC$ connection
 * with its existing deadline/cancellation. Does not attach the driver share. */
int pp_smb_discover98(struct smb_client *, const char *queue, struct pp_metadata *);
/* Same IPC$ ownership rule. poll checks cancellation/session liveness; the
 * smb_io owner enforces its blocking-operation deadline. server must be the
 * canonical server of this authenticated session, never a metadata referral. */
int pp_smb_discover_nt(struct smb_client *, const char *server, const char *queue,
                       int (*poll)(void *), void *poll_ctx, struct pp_metadata *);
#endif
