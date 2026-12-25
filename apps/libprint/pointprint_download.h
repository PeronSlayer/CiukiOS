/* Private authenticated SMB download binding. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_DOWNLOAD_H
#define CIUKI_POINTPRINT_DOWNLOAD_H
#include "pointprint.h"
struct smb_client;
struct pp_stage;
struct pp_smb_origin {
    struct smb_client *ipc;
    const char *server;
    const char *queue;
};
/* The session owner serializes the entire operation and retains the subject,
 * logon and origin connection. It supplies an independently authorized disk
 * lease for the exact source, including separate authentication of referrals.
 * No password is accepted here. acquire cleans its partial state on failure;
 * success must set both outputs. release always drops the lease, including
 * its remaining attempt-owned handles after transport/cancellation failures,
 * without cancelling preexisting mappings or another user's connections.
 * arm enforces deadline in the client's blocking smb_io, not just afterwards.
 * cleanup permits bounded file closure after cancellation, never new work.
 * This interface supplies no local machine-store installation authority. */
struct pp_smb_download_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);
    int (*arm)(void *, struct smb_client *, uint64_t deadline, int cleanup);
    int (*acquire)(void *, const char *source, uint64_t deadline,
                   struct smb_client **, void **lease);
    void (*release)(void *, void *lease);
};
/* Re-discovers the selected queue before and after actual disk-share copying.
 * The validated metadata is pinned by value. Only safe listed basenames are
 * opened. stage must have been initialized from the verified profile Temp.
 * Success means sealed user staging only; it never installs/executes a driver.
 * Every failure clears manifest and removes only this attempt's stage. */
int pp_smb_download(const struct pp_metadata *, const struct pp_smb_origin *,
                    const struct pp_smb_download_ops *, struct pp_stage *,
                    struct pp_manifest *);
#endif
