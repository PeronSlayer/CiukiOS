/* fx-bc-st2: the SYSTEM capture broker binding of struct sr_capture_ops
 * (backup-recovery-contract.md "Coherent capture interface"). It runs in the
 * registry broker, the SYSTEM service that already owns the machine registry
 * export (rc_snapshot). Providers are trusted code linked into that service,
 * never a request callback table:
 *   account_*  the account service's ACCOUNT/OWNER barrier and immutable
 *              copies (apps/accounts/recovery.c acct_recovery_freeze/thaw);
 *   registry   the machine CRB image (rc_snapshot, no ScanReg rotation);
 *   files      a broker-owned spool archive of every profile root, written
 *              by the existing archive engine (its checksums and final
 *              metadata checks reject files changed during capture).
 * REGISTRY and FILES are taken while the ACCOUNT/OWNER barrier is held, and
 * the barrier is released before hashing. Copies stay immutable after thaw;
 * the spool's identity (size, inode, device) is revalidated at every read.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "recovery_set.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static struct sr_broker *broker_of(void *ctx) { return ctx; }
static int b_authorize(void *ctx, uintptr_t auth)
{
    struct sr_broker *b = broker_of(ctx);
    return b->p.authorize(b->p.ctx, auth);
}
static int b_freeze(void *ctx, uintptr_t auth, struct sr_identity *id, uintptr_t *barrier)
{
    struct sr_broker *b = broker_of(ctx);
    if (b->frozen || b->account_open) return -EBUSY;
    int e = b->p.authorize(b->p.ctx, auth);
    uint64_t transaction = 0;
    if (!e) e = b->p.entropy(b->p.ctx, &transaction, sizeof(transaction));
    if (!e && !transaction) e = -EAGAIN;
    if (e) return e;
    memset(&b->account, 0, sizeof(b->account));
    e = b->p.account_freeze(b->p.ctx, &b->account);
    if (e) return e;
    if (!b->account.barrier || !b->account.account || !b->account.owner || !b->account.account_bytes ||
        !b->account.owner_bytes || !b->account.account_generation || !b->account.owner_generation) {
        b->p.account_release(b->p.ctx, &b->account);
        return -EIO;
    }
    b->frozen = 1; b->account_open = 1; b->transaction = transaction;
    *id = (struct sr_identity){transaction, b->account.volume, b->account.account_generation,
                               b->account.owner_generation, {b->account.sid[0], b->account.sid[1], b->account.sid[2]}};
    *barrier = (uintptr_t)b;
    return 0;
}
static int spool_identity(struct sr_broker *b, int fd)
{
    struct stat st;
    if (fstat(fd, &st)) return -errno;
    if (!S_ISREG(st.st_mode) || st.st_size <= 0) return -EILSEQ;
    b->spool_bytes = (uint64_t)st.st_size; b->spool_inode = (uint64_t)st.st_ino; b->spool_device = (uint64_t)st.st_dev;
    return 0;
}
static int b_snapshot(void *ctx, uintptr_t barrier, unsigned part, struct sr_stream *s, uintptr_t *lease)
{
    struct sr_broker *b = broker_of(ctx);
    if (barrier != (uintptr_t)b || !b->frozen || part >= SR_PARTS) return -EINVAL;
    int e = b->p.account_held(b->p.ctx, &b->account);     /* still one generation pair */
    if (e) return e;
    memset(s, 0, sizeof(*s));
    if (part == SR_REGISTRY) {
        e = b->p.registry(b->p.ctx, &b->registry, &b->registry_bytes);
        if (!e && (!b->registry || !b->registry_bytes)) e = -EIO;
        if (e) { free(b->registry); b->registry = NULL; b->registry_bytes = 0; return e; }
        s->bytes = b->registry_bytes; s->generation = b->transaction;
    } else if (part == SR_ACCOUNTS) {
        s->bytes = b->account.account_bytes; s->generation = b->account.account_generation;
    } else if (part == SR_OWNERS) {
        s->bytes = b->account.owner_bytes; s->generation = b->account.owner_generation;
    } else {
        unlink(b->spool);
        e = b->p.files(b->p.ctx, b->spool);
        int fd = e ? -1 : open(b->spool, O_RDONLY);
        if (!e && fd < 0) e = -errno;
        if (!e) e = spool_identity(b, fd);
        if (e) { if (fd >= 0) close(fd); unlink(b->spool); return e; }
        b->spool_fd = fd;
        s->bytes = b->spool_bytes; s->generation = b->transaction;
    }
    b->leases |= 1u << part;
    *lease = (uintptr_t)part + 1;
    return 0;
}
static int b_thaw(void *ctx, uintptr_t barrier)
{
    struct sr_broker *b = broker_of(ctx);
    if (barrier != (uintptr_t)b || !b->frozen) return -EINVAL;
    int e = b->p.account_thaw(b->p.ctx, &b->account);
    if (!e) b->frozen = 0;          /* a failed thaw keeps the barrier for a retry */
    if (!e && b->account_open && !(b->leases & ((1u << SR_ACCOUNTS) | (1u << SR_OWNERS)))) {
        b->p.account_release(b->p.ctx, &b->account);     /* failed before those parts */
        b->account_open = 0;
    }
    return e;
}
static int b_validate(void *ctx, uintptr_t lease, const struct sr_identity *id, unsigned part)
{
    struct sr_broker *b = broker_of(ctx);
    if (!lease || lease - 1 != part || part >= SR_PARTS || !(b->leases & (1u << part)) ||
        id->transaction != b->transaction) return -EAGAIN;
    if (part == SR_FILES) {
        struct stat st;
        if (b->spool_fd < 0 || fstat(b->spool_fd, &st)) return -EAGAIN;
        if ((uint64_t)st.st_size != b->spool_bytes || (uint64_t)st.st_ino != b->spool_inode ||
            (uint64_t)st.st_dev != b->spool_device) return -EAGAIN;
    }
    return 0;
}
static int b_read(void *ctx, uintptr_t lease, uint64_t at, void *out, unsigned n)
{
    struct sr_broker *b = broker_of(ctx);
    unsigned part = (unsigned)lease - 1;
    if (!lease || part >= SR_PARTS || !(b->leases & (1u << part))) return -EINVAL;
    const uint8_t *from = part == SR_REGISTRY ? b->registry : part == SR_ACCOUNTS ? b->account.account :
                          part == SR_OWNERS ? b->account.owner : NULL;
    if (from) { memcpy(out, from + at, n); return 0; }
    uint8_t *p = out;
    while (n) {
        ssize_t k = pread(b->spool_fd, p, n, (off_t)at);
        if (k < 0) { if (errno == EINTR) continue; return -errno; }
        if (!k) return -EIO;
        p += k; n -= (unsigned)k; at += (uint64_t)k;
    }
    return 0;
}
static void b_close(void *ctx, uintptr_t lease)
{
    struct sr_broker *b = broker_of(ctx);
    unsigned part = (unsigned)lease - 1;
    if (!lease || part >= SR_PARTS || !(b->leases & (1u << part))) return;
    b->leases &= ~(1u << part);
    if (part == SR_REGISTRY) {
        memset(b->registry, 0, b->registry_bytes); free(b->registry);
        b->registry = NULL; b->registry_bytes = 0;
    } else if (part == SR_FILES) {
        if (b->spool_fd >= 0) close(b->spool_fd);
        b->spool_fd = -1; unlink(b->spool);
    }
    /* The ACCOUNT copy carries verifiers: wiped by the account service once
     * neither ACCOUNT nor OWNER is leased and no barrier is held. */
    if (b->account_open && !b->frozen && !(b->leases & ((1u << SR_ACCOUNTS) | (1u << SR_OWNERS)))) {
        b->p.account_release(b->p.ctx, &b->account);
        b->account_open = 0;
    }
}
int sr_broker_init(struct sr_broker *b, const struct sr_capture_providers *p, const char *spool)
{
    if (!b || !p || !spool || !*spool || strlen(spool) >= sizeof(b->spool) || !p->authorize || !p->entropy ||
        !p->account_freeze || !p->account_held || !p->account_thaw || !p->account_release || !p->registry ||
        !p->files) return -EINVAL;
    memset(b, 0, sizeof(*b));
    b->p = *p; b->spool_fd = -1;
    memcpy(b->spool, spool, strlen(spool) + 1);
    return 0;
}
void sr_broker_ops(struct sr_broker *b, struct sr_capture_ops *ops)
{
    *ops = (struct sr_capture_ops){b, b_authorize, b_freeze, b_snapshot, b_thaw, b_validate, b_read, b_close};
}
/* After sr_capture_end: a barrier that closing the leases could not release
 * (failed thaw retried by sr_capture_end) still owns the account copies. */
void sr_broker_close(struct sr_broker *b)
{
    if (!b) return;
    for (unsigned i = 0; i < SR_PARTS; i++) if (b->leases & (1u << i)) b_close(b, (uintptr_t)i + 1);
    if (b->account_open && !b->frozen) { b->p.account_release(b->p.ctx, &b->account); b->account_open = 0; }
}
