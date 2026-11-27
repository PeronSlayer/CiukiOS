/* fx-bc-st2: System Recovery capture in the SYSTEM registry broker
 * (docs/design/backup-recovery-contract.md, docs/validation/fx-bc-st2.md).
 *
 * An administrator asks for a recovery set on a drive (RB_RECOVERY_CAPTURE).
 * The broker starts one worker thread, so it keeps serving the registry
 * while the set is written:
 *   1. ACCOUNTS ops 10/11 over the kernel-routed REGISTRY link: the account
 *      service freezes ACCOUNT/OWNER and hands immutable copies;
 *   2. the machine CRB and an archive of every profile root named by the
 *      OWNER map, while the barrier is held (HELD pings keep the barrier
 *      from expiring during a long archive). fx-w32fix round 4 (lead
 *      decision 2): the CRB's registry part is copied by the broker's thread
 *      between requests (rb_recovery_copy: the Win32 machine hive from its
 *      memory and the native roots' committed texts), as Registry Checker's
 *      backups are; the worker adds the configuration files and builds the
 *      CRB. Until then the request committed the hives (wr_flush) and the
 *      worker read the slot files while lazy commits rewrote them in place;
 *   3. THAW, then SHA-256 and the .crs set at C:\System\SysBckup\SYSTEM.CRS
 *      (fx-sfix-r7: SYSTEM-only; other drives are refused, see destination).
 * RB_RECOVERY_STATUS reports progress and the result. The set is written by
 * SYSTEM: the ACCOUNT verifiers never pass through a user process.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "recovery.h"
#include "broker.h"
#include "../sysrecovery/recovery_set.h"
#include "../sysrecovery/recovery_files.h"
#include "../sysrecovery/recovery.h"   /* after the system headers: kernel ABI macros */
#include <ciuki/sha256.h>

/* Local little-endian helpers: this unit links without the broker core. */
static void put32(void *v, uint32_t x) { uint8_t *p = v; for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(x >> (8 * i)); }
static void put64(void *v, uint64_t x) { put32(v, (uint32_t)x); put32((uint8_t *)v + 4, (uint32_t)(x >> 32)); }
static uint32_t get32(const void *v) { const uint8_t *p = v; return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const void *v) { return get32(v) | (uint64_t)get32((const uint8_t *)v + 4) << 32; }
static uint64_t now_ms(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_MONOTONIC, &t) ? 0 : (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static void say(struct rb_recovery *r, const char *line) { if (r->log) r->log(r->context, line); }
static void set_state(struct rb_recovery *r, unsigned state, int error)
{
    pthread_mutex_lock(&r->lock); r->state = state; r->error = error; pthread_mutex_unlock(&r->lock);
}
static int call(struct rb_recovery *r, uint32_t op, uint64_t token, uint32_t part, uint32_t offset, uint32_t length,
                void *out, uint32_t cap, uint32_t *used)
{
    uint8_t body[32] = {0};
    put32(body, 1); put32(body + 4, part); put32(body + 8, offset); put32(body + 12, length); put64(body + 16, token);
    uint32_t got = 0;
    int e = r->rpc(r->context, op, body, sizeof(body), out, cap, &got);
    if (used) *used = got;
    return e > 0 ? -e : e;
}
/* ---- providers of the capture broker ---------------------------------- */
static int p_authorize(void *c, uintptr_t auth) { (void)c; return auth == 1 ? 0 : -EPERM; }
static int p_entropy(void *c, void *out, size_t n)
{ struct rb_recovery *r = c; return r->entropy(r->context, out, n); }
static int fetch(struct rb_recovery *r, uint64_t token, uint32_t part, uint8_t *out, uint32_t bytes)
{
    for (uint32_t at = 0; at < bytes;) {
        uint32_t n = bytes - at < 256u ? bytes - at : 256u, used = 0;
        int e = call(r, 10 + 1, token, part, at, n, out + at, n, &used);
        if (e) return e;
        if (used != n) return -EIO;
        at += n;
    }
    return 0;
}
static int p_freeze(void *c, struct sr_account_copy *a)
{
    struct rb_recovery *r = c;
    uint8_t head[64]; uint32_t used = 0;
    int e = call(r, 10, 0, 0, 0, 0, head, sizeof(head), &used);
    if (e) return e;
    if (used != 64 || get32(head) != 1 || !get32(head + 4) || !get32(head + 8) ||
        get32(head + 4) > 96u + 256u * 18u || get32(head + 8) > 96u + 96u * 18u) return -EIO;
    memset(a, 0, sizeof(*a));
    a->account_bytes = get32(head + 4); a->owner_bytes = get32(head + 8); a->barrier = get64(head + 16);
    a->account_generation = get64(head + 24); a->owner_generation = get64(head + 32);
    a->volume = get64(head + 40); for (unsigned i = 0; i < 3; i++) a->sid[i] = get32(head + 48 + 4 * i);
    a->account = malloc(a->account_bytes); a->owner = malloc(a->owner_bytes);
    if (!a->account || !a->owner) e = -ENOMEM;
    if (!e) e = fetch(r, a->barrier, 1, a->account, (uint32_t)a->account_bytes);
    if (!e) e = fetch(r, a->barrier, 2, a->owner, (uint32_t)a->owner_bytes);
    if (e) {
        (void)call(r, 13, a->barrier, 0, 0, 0, NULL, 0, NULL);   /* open the barrier again */
        if (a->account) { memset(a->account, 0, a->account_bytes); free(a->account); }
        free(a->owner); memset(a, 0, sizeof(*a));
        return e;
    }
    r->token = a->barrier; r->held = 1; r->pinged = now_ms();
    memcpy(r->owner, a->owner, a->owner_bytes); r->owner_bytes = a->owner_bytes;
    return 0;
}
static int p_held(void *c, const struct sr_account_copy *a)
{ struct rb_recovery *r = c; return call(r, 12, a->barrier, 0, 0, 0, NULL, 0, NULL); }
static int p_thaw(void *c, struct sr_account_copy *a)
{
    struct rb_recovery *r = c;
    int e = call(r, 13, a->barrier, 0, 0, 0, NULL, 0, NULL);
    if (e != -EIO) r->held = 0;     /* THAW wipes the service copies whatever its result */
    return e;
}
static void p_release(void *c, struct sr_account_copy *a)
{
    struct rb_recovery *r = c;
    if (r->held) { (void)call(r, 13, a->barrier, 0, 0, 0, NULL, 0, NULL); r->held = 0; }
    if (a->account) { memset(a->account, 0, a->account_bytes); free(a->account); }
    free(a->owner); a->account = a->owner = NULL;
}
/* fx-w32fix round 4 (lead decision 2): the registry copy from the owner's
 * thread (rb_recovery_copy), asked for here while the barrier is held. */
static int p_registry(void *c, uint8_t **out, size_t *bytes)
{
    struct rb_recovery *r = c;
    struct rc_capture *copy = NULL;
    int e = 0;
    pthread_mutex_lock(&r->lock);
    if (r->copy == RB_COPY_EXPECTED) {
        r->copy = RB_COPY_WANTED;
        struct timespec until;
        clock_gettime(CLOCK_MONOTONIC, &until);
        until.tv_sec += RB_RECOVERY_COPY_WAIT_MS / 1000u;
        while (!e && r->copy == RB_COPY_WANTED && !r->closing) {
            int w = pthread_cond_timedwait(&r->wake, &r->lock, &until);
            if (w == ETIMEDOUT) e = -ETIMEDOUT;
            else if (w) e = -w;
        }
        if (r->copy == RB_COPY_GIVEN) { copy = r->copied; r->copied = NULL; e = r->copy_error; }
        else if (!e) e = -ECANCELED;
    } else e = -EINVAL;
    r->copy = RB_COPY_NONE;          /* a copy that comes later is refused (rb_recovery_copy) */
    pthread_mutex_unlock(&r->lock);
    if (!e) e = rc_capture_export(r->root, copy, "System Recovery", (int64_t)time(NULL), true, out, bytes);   /* l10n-ignore: stored comment */
    rc_capture_free(copy);
    return e;
}
int rb_recovery_pending(struct rb_recovery *r)
{
    if (!r || !r->wake_ready) return 0;
    pthread_mutex_lock(&r->lock);
    int pending = r->copy == RB_COPY_EXPECTED || r->copy == RB_COPY_WANTED;
    pthread_mutex_unlock(&r->lock);
    return pending;
}
int rb_recovery_wanted(struct rb_recovery *r)
{
    if (!r || !r->wake_ready) return 0;
    pthread_mutex_lock(&r->lock);
    int wanted = r->copy == RB_COPY_WANTED;
    pthread_mutex_unlock(&r->lock);
    return wanted;
}
void rb_recovery_copy(struct rb_recovery *r, int error, int hive_given, uint8_t *hive, size_t hive_bytes, unsigned hive_slot)
{
    if (!r || !rb_recovery_wanted(r)) { free(hive); return; }
    uint64_t t0 = now_ms();
    struct rc_capture *c = NULL;
    int e = error;
    if (e) free(hive);
    else e = rc_capture_registry(r->root, hive_given, hive, hive_bytes, hive_slot, &c);   /* takes hive */
    pthread_mutex_lock(&r->lock);
    if (r->copy == RB_COPY_WANTED) {
        r->copied = c; r->copy_error = e; r->copy = RB_COPY_GIVEN; r->copy_ms = now_ms() - t0; c = NULL;
        pthread_cond_broadcast(&r->wake);
    }
    pthread_mutex_unlock(&r->lock);
    rc_capture_free(c);              /* the worker stopped waiting meanwhile */
}
/* The archive engine's progress keeps the ACCOUNT/OWNER barrier alive. */
static void ping(void *c, const char *path, const struct bk_result *result)
{
    struct rb_recovery *r = c; (void)path;
    pthread_mutex_lock(&r->lock); r->files = result->files; r->bytes = result->bytes; pthread_mutex_unlock(&r->lock);
    uint64_t t = now_ms();
    if (r->held && t - r->pinged >= 5000u) { (void)call(r, 12, r->token, 0, 0, 0, NULL, 0, NULL); r->pinged = t; }
}
static int p_files(void *c, const char *spool)
{
    struct rb_recovery *r = c;
    /* The OWNER map names every profile root (sealed: CIUKIORS + SHA-256). */
    const uint8_t *p = r->owner; size_t n = r->owner_bytes;
    if (n < 96 || memcmp(p, "CIUKIORS", 8) || get32(p + 16) > 18 || n != 96u + 96u * get32(p + 16)) return -EILSEQ;
    uint8_t sum[32]; static const uint8_t zero[32]; struct sha256_ctx h;
    sha256_init(&h); sha256_update(&h, p, 64); sha256_update(&h, zero, 32); sha256_update(&h, p + 96, n - 96); sha256_final(&h, sum);
    if (memcmp(sum, p + 64, 32)) return -EILSEQ;
    unsigned count = get32(p + 16);
    char (*roots)[64] = calloc(count ? count : 1, 64);
    if (!roots) return -ENOMEM;
    for (unsigned i = 0; i < count; i++) { memcpy(roots[i], p + 96 + 96 * i + 32, 63); roots[i][63] = 0; }
    struct bk_callbacks cb = {.ctx = r, .progress = ping};
    int e = sr_profiles_archive(r->root, roots, count, spool, &cb);
    free(roots);
    return e;
}

/* fx-sfix-r7 (review P1): the set holds the PBKDF2 verifiers of every
 * account and every profile. Only the system volume's SYSTEM-only Registry
 * Checker folder keeps it from other users (kernel security_policy.c:
 * reading is denied only under POLICY_SECRET; removable FAT is shared
 * transport that Users read and write, user-security-contract.md 6.1, and
 * any other volume or folder is readable by every user). Until the ACCOUNT
 * and FILES streams can be sealed with a key only an administrator holds,
 * every other drive is refused. */
static int destination(const struct rb_recovery *r, unsigned drive, char *dir, char *file)
{
    if (drive != 2) return -EACCES;
    int a = snprintf(dir, SR_PATH, "%s" RC_BACKUP_DIR, r->root);
    int b = snprintf(file, SR_PATH, "%s" SR_SET_PATH, r->root);
    return a < 0 || b < 0 || a >= (int)SR_PATH || b >= (int)SR_PATH ? -ENAMETOOLONG : 0;
}
static void *worker(void *arg)
{
    struct rb_recovery *r = arg;
    char dir[SR_PATH], file[SR_PATH], spool[SR_PATH];
    int e = destination(r, r->drive, dir, file);
    if (!e && snprintf(spool, sizeof(spool), "%s/System/Recovery", r->root) >= (int)sizeof(spool)) e = -ENAMETOOLONG;
    if (!e && mkdir(spool, 0700) && errno != EEXIST) e = -errno;
    if (!e) { strncat(spool, "/capture.spl", sizeof(spool) - strlen(spool) - 1); unlink(spool); }
    if (!e && mkdir(dir, 0700) && errno != EEXIST) e = -errno;
    struct sr_capture_providers pv = {r, p_authorize, p_entropy, p_freeze, p_held, p_thaw, p_release, p_registry, p_files};
    struct sr_broker *b = e ? NULL : calloc(1, sizeof(*b));
    struct sr_capture *c = e ? NULL : calloc(1, sizeof(*c));
    if (!e && (!b || !c)) e = -ENOMEM;
    struct sr_capture_ops ops; struct sr_source src;
    if (!e) e = sr_broker_init(b, &pv, spool);
    if (!e) { sr_broker_ops(b, &ops); e = sr_capture_begin(c, &ops, 1); }
    if (!e) {
        e = sr_capture_source(c, &src);
        if (!e) e = sr_set_write(file, &c->manifest, &src);
        if (!e) { pthread_mutex_lock(&r->lock); r->transaction = c->manifest.identity.transaction; pthread_mutex_unlock(&r->lock); }
        int end = sr_capture_end(c);
        if (!e) e = end;
    }
    if (b) sr_broker_close(b);
    free(b); free(c);
    memset(r->owner, 0, sizeof(r->owner)); r->owner_bytes = 0;
    char line[160];
    pthread_mutex_lock(&r->lock);
    r->copy = RB_COPY_NONE; rc_capture_free(r->copied); r->copied = NULL;
    uint64_t copy_ms = r->copy_ms;
    pthread_mutex_unlock(&r->lock);
    snprintf(line, sizeof(line), "[registry] recovery capture drive=%c result=%d registry_copy_ms=%llu", 'A' + r->drive, e,
             (unsigned long long)copy_ms);
    say(r, line);
    set_state(r, e ? RB_RECOVERY_FAILED : RB_RECOVERY_DONE, e);
    return NULL;
}
int rb_recovery_init(struct rb_recovery *r)
{
    if (!r || !r->root || !r->rpc || !r->entropy) return -EINVAL;
    int e = pthread_mutex_init(&r->lock, NULL);
    if (e) return -e;
    pthread_condattr_t a;
    e = pthread_condattr_init(&a);
    if (!e) { e = pthread_condattr_setclock(&a, CLOCK_MONOTONIC); if (!e) e = pthread_cond_init(&r->wake, &a); pthread_condattr_destroy(&a); }
    if (e) { pthread_mutex_destroy(&r->lock); return -e; }
    r->wake_ready = 1; r->closing = 0; r->copy = RB_COPY_NONE; r->copied = NULL; r->copy_error = 0; r->copy_ms = 0;
    r->state = RB_RECOVERY_IDLE; r->started = 0;
    return 0;
}
static void join(struct rb_recovery *r)
{
    if (r->started) { pthread_join(r->thread, NULL); r->started = 0; }
}
void rb_recovery_destroy(struct rb_recovery *r)
{
    if (!r) return;
    if (r->wake_ready) {   /* fx-w32fix round 4: a worker waiting for the copy gives up */
        pthread_mutex_lock(&r->lock); r->closing = 1; pthread_cond_broadcast(&r->wake); pthread_mutex_unlock(&r->lock);
    }
    join(r);
    if (r->wake_ready) { rc_capture_free(r->copied); r->copied = NULL; pthread_cond_destroy(&r->wake); r->wake_ready = 0; }
    pthread_mutex_destroy(&r->lock);
}
int rb_recovery_exchange(struct rb_recovery *r, const struct rb_identity *c, unsigned op,
                         const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used)
{
    if (!r || !c || !in || !out || !used || n != 32 || cap < 64 || get32(in) != 1) return -EINVAL;
    int admin = !c->uid;
    for (unsigned i = 0; i < c->group_count && i < 8; i++) if (c->groups[i] == 544) admin = 1;
    if (!admin) return -EPERM;
    pthread_mutex_lock(&r->lock);
    unsigned state = r->state; int error = r->error; uint32_t files = r->files; uint64_t bytes = r->bytes, txn = r->transaction;
    pthread_mutex_unlock(&r->lock);
    if (op == RB_RECOVERY_STATUS) {
        for (unsigned i = 4; i < 32; i++) if (in[i]) return -EINVAL;
        memset(out, 0, 64); put32(out, 1); put32(out + 4, state); put32(out + 8, (uint32_t)error);
        put32(out + 12, r->drive); put32(out + 16, files); put64(out + 24, bytes); put64(out + 32, txn);
        *used = 64;
        return 0;
    }
    if (op != RB_RECOVERY_CAPTURE) return -EOPNOTSUPP;
    unsigned drive = get32(in + 4);
    for (unsigned i = 8; i < 32; i++) if (in[i]) return -EINVAL;
    if (drive < 2 || drive > 25) return -EINVAL;     /* fixed or removable drive letters C..Z */
    if (drive != 2) return -EACCES;                  /* fx-sfix-r7: only the system volume's SYSTEM-only folder */
    if (state == RB_RECOVERY_RUNNING) return -EBUSY;
    join(r);
    pthread_mutex_lock(&r->lock);
    r->drive = drive; r->files = 0; r->bytes = 0; r->transaction = 0; r->state = RB_RECOVERY_RUNNING; r->error = 0;
    rc_capture_free(r->copied); r->copied = NULL; r->copy_error = 0; r->copy_ms = 0;
    r->copy = RB_COPY_EXPECTED;      /* fx-w32fix round 4: the owner's loop polls until the copy is given */
    pthread_mutex_unlock(&r->lock);
    int e = pthread_create(&r->thread, NULL, worker, r);
    if (e) {
        pthread_mutex_lock(&r->lock); r->copy = RB_COPY_NONE; pthread_mutex_unlock(&r->lock);
        set_state(r, RB_RECOVERY_FAILED, -e); return -e;
    }
    r->started = 1;
    char line[128]; snprintf(line, sizeof(line), "[registry] recovery capture start uid=%u drive=%c", c->uid, 'A' + drive);
    say(r, line);
    memset(out, 0, 32); put32(out, 1); *used = 32;
    return 0;
}
