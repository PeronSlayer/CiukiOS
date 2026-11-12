/* fx-bc-st2: the offline System Recovery run of the Setup rescue console,
 * UI-free (apps/setup/recovery.c drives it; the host end-to-end test too).
 * Participants: REGISTRY joins the installation's ScanReg backups as the next
 * start's restore (rc_import); ACCOUNT, OWNER and FILES are installed in
 * \System\Recovery with the PENDING marker for the account service's
 * first-start import (apps/accounts/recovery_boot.c).
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "recovery_set.h"
#include "recovery.h"
#include <errno.h>
#include <string.h>

/* ---- the engine (UI-free; the host end-to-end test drives it) ---------- */
static int p_subject(void *c, uintptr_t auth) { (void)c; return auth == 1 ? 0 : -EPERM; }
static int p_volume(void *c, uint64_t *v) { struct sr_offline_job *j = c; *v = j->volume; return j->volume ? 0 : -ENODEV; }
static int p_exclusive(void *c) { struct sr_offline_job *j = c; return j->exclusive ? j->exclusive(j->ctx) : 0; }
static int p_fault(void *c, const char *step) { struct sr_offline_job *j = c; return j->fault ? j->fault(j->ctx, step) : 0; }
static int a_apply(void *c, unsigned part, const char *staged, const struct sr_manifest *m)
{
    struct sr_offline_job *j = c;
    if (part == SR_REGISTRY) return rc_import(j->root, staged, j->crb);
    static const char *const names[SR_PARTS] = {NULL, SR_ACCOUNT_STREAM, SR_OWNER_STREAM, SR_FILES_STREAM};
    return sr_install_stream(j->root, staged, names[part], &m->stream[part]);
}
static int a_publish(void *c, const struct sr_manifest *m)
{ struct sr_offline_job *j = c; return sr_boot_pending_write(j->root, m); }

int sr_offline_restore(struct sr_offline_job *j)
{
    if (!j || !j->volume) return -EINVAL;
    struct sr_manifest journal; uint64_t txn = 0;
    int pending = sr_setup_pending(j->root, &txn, &journal);
    if (pending < 0) return pending;            /* a damaged journal keeps the volume closed */
    struct sr_setup *s = &j->setup; struct sr_restore_ops ops;
    struct sr_setup_platform pf = {j, p_subject, p_volume, p_exclusive, p_fault};
    struct sr_participant pt = {j, a_apply, a_publish};
    memset(&j->restore, 0, sizeof(j->restore));
    if (pending) {
        /* Finish (a durable decision) or abort (none) the interrupted run. */
        uint8_t digest[32];
        int e = sr_manifest_digest(&journal, digest);
        if (!e) e = sr_setup_init(s, j->root, j->volume, digest, &pf, &pt);
        if (e) return e;
        sr_setup_ops(s, &ops);
        e = sr_restore_recover(&j->restore, &ops, 1, &journal);
        j->resumed = pending;
        j->transaction = txn;
        return e ? e : j->restore.phase == SR_COMPLETE ? 1 : 2;
    }
    struct sr_set_file f; struct sr_source src;
    int e = sr_set_open(&f, j->set_path, &src);
    if (e) return e;
    uint8_t digest[32];
    e = sr_manifest_digest(&f.manifest, digest);
    if (!e && memcmp(digest, j->confirmed, 32)) e = -EACCES;       /* not the set the operator confirmed */
    /* fx-sfix-r7: only the installation the set was made on (same SID). */
    if (!e && (!(j->sid[0] | j->sid[1] | j->sid[2]) || memcmp(f.manifest.identity.sid, j->sid, sizeof(j->sid)))) e = -EXDEV;
    if (!e) e = sr_setup_init(s, j->root, j->volume, j->confirmed, &pf, &pt);
    if (!e) { sr_setup_ops(s, &ops); e = sr_restore_start(&j->restore, &ops, 1, &f.manifest, &src); }
    j->transaction = f.manifest.identity.transaction;
    sr_set_close(&f);
    return e ? e : j->restore.phase == SR_COMPLETE ? 1 : -EIO;
}

