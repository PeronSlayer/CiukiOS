/* SPDX-License-Identifier: MIT
 * fx-bc-st2: ST-14 ACCOUNT/OWNER recovery bindings (backup-recovery-contract.md,
 * user-security-contract.md 3.4/3.5). Private service code, not an SDK ABI.
 *
 * Capture: the account service is the single ACCOUNT writer. freeze runs with
 * the worker lock (no request executing), refuses an unfinished batch or local
 * intent, encodes the published accounts.db and the OWNER binding map of every
 * account at one owner generation, and then holds the service barrier: every
 * management request answers EAGAIN until thaw, so REGISTRY and FILES can be
 * captured against the same generation pair. The ACCOUNT stream carries the
 * verifiers and goes only to the trusted recovery broker, never to a Files
 * client. thaw re-reads both generations; a change is EAGAIN (retry).
 *
 * Import: an offline Setup restore into an identified destination store. A new
 * G is reserved above the destination's own high watermark (never the source
 * generation), next_uid stays above every reserved and imported uid, and the
 * whole vector goes through the ordinary acct_store_commit batch (KEEP, CREATE,
 * RETIRE). A source account whose uid is retired on the destination gets a
 * fresh uid (retired roots are never reassigned); the map tells the FILES
 * participant where its profile now lives. An account that still exists on the
 * destination keeps the destination's credential, so a restore never revives
 * an older password (3.4: "an acknowledged password reset must not later
 * silently revive an older password"). */
#include "accounts.h"
#include "wire.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int try_lock(atomic_flag *f)
{ return !atomic_flag_test_and_set_explicit(f, memory_order_acquire); }
static void unlock(atomic_flag *f)
{ atomic_flag_clear_explicit(f, memory_order_release); }

static void release_bytes(struct acct_service *s, uint8_t **p, size_t cap)
{
    if (*p) { acct_wipe(*p, cap); s->store.kernel.deallocate(s->store.kernel.ctx, *p, cap); *p = NULL; }
}
void acct_recovery_release(struct acct_service *s, struct acct_recovery_capture *c)
{
    if (!s || !c) return;
    if (c->barrier && s->recovery_barrier == c->barrier) s->recovery_barrier = 0;
    release_bytes(s, &c->account, ACCT_FILE_MAX);
    release_bytes(s, &c->owner, ACCT_RECOVERY_OWNER_MAX);
    memset(c, 0, sizeof(*c));
}
/* The OWNER stream: the binding of every account at owner generation g.
 * Locators stay OWNER-private and are not exported. */
static int owner_map(struct acct_service *s, uint64_t g, uint8_t *p, size_t *bytes)
{
    const struct acct_db *d = &s->db;
    memset(p, 0, ACCT_RECOVERY_OWNER_MAX);
    memcpy(p, "CIUKIORS", 8); w32(p + 8, 1); w32(p + 12, 96); w32(p + 16, d->count); w32(p + 20, 96);
    for (unsigned i = 0; i < 3; ++i) w32(p + 24 + 4 * i, d->sid[i]);
    w64(p + 40, s->store.volume); w64(p + 48, g); w64(p + 56, d->generation);
    for (unsigned i = 0; i < d->count; ++i) {
        struct acct_owner_binding b = {0}; char root[64] = {0};
        int e = s->store.owner.binding(s->store.owner.ctx, s->store.volume, d->records[i].uid, root, &b);
        if (e) return e == -EAGAIN ? e : -EIO;
        if (b.uid != d->records[i].uid || !b.key || !b.generation || b.volume != s->store.volume ||
            b.action == ACCT_OWNER_RETIRE || !acct_profile_root_valid(root)) return -EIO;
        uint8_t *r = p + 96 + 96 * i;
        w32(r, b.uid); w32(r + 4, 1); w64(r + 8, b.key); w64(r + 16, b.generation); memcpy(r + 32, root, 64);
    }
    *bytes = 96 + 96u * d->count;
    sha256(p, *bytes, p + 64);     /* digest field zero while hashed */
    return 0;
}
int acct_recovery_owner_decode(const void *v, size_t n, struct acct_recovery_owner *o)
{
    const uint8_t *p = v;
    if (!p || !o || n < 96 || memcmp(p, "CIUKIORS", 8) || a32(p + 8) != 1 || a32(p + 12) != 96 ||
        a32(p + 16) < 2 || a32(p + 16) > ACCT_MAX || a32(p + 20) != 96 || n != 96 + 96u * a32(p + 16) ||
        !a64(p + 40) || !a64(p + 48) || !a64(p + 56) || azero(p + 24, 12) || a32(p + 36)) return -EINVAL;
    uint8_t sum[32]; struct sha256_ctx h; static const uint8_t zero32[32];
    sha256_init(&h); sha256_update(&h, p, 64); sha256_update(&h, zero32, 32); sha256_update(&h, p + 96, n - 96);
    sha256_final(&h, sum);
    if (!acct_equal_secret(sum, p + 64, 32)) return -EINVAL;
    memset(o, 0, sizeof(*o));
    o->count = a32(p + 16);
    for (unsigned i = 0; i < 3; ++i) o->sid[i] = a32(p + 24 + 4 * i);
    o->volume = a64(p + 40); o->owner_generation = a64(p + 48); o->account_generation = a64(p + 56);
    for (unsigned i = 0; i < o->count; ++i) {
        const uint8_t *r = p + 96 + 96 * i;
        o->uid[i] = a32(r); o->key[i] = a64(r + 8); o->generation[i] = a64(r + 16); memcpy(o->root[i], r + 32, 64);
        if (a32(r + 4) != 1 || a32(r + 24) || a32(r + 28) || !o->key[i] || !o->generation[i] ||
            !apadded(o->root[i], 64) || !acct_profile_root_valid(o->root[i]) || (i && o->uid[i - 1] >= o->uid[i])) return -EINVAL;
    }
    return 0;
}
static int quiet(struct acct_service *s)
{
    uint8_t probe[1]; size_t n;
    if (s->store.pending_intent) return -EAGAIN;
    int e = s->store.io.read(s->store.io.ctx, "accounts.db.txn", probe, 1, &n);
    if (e != -ENOENT) return e ? e : -EAGAIN;
    e = s->store.io.read(s->store.io.ctx, "accounts.local", probe, 1, &n);
    return e == -ENOENT ? 0 : e ? e : -EAGAIN;
}
static int freeze_locked(struct acct_service *s, const struct acct_subject *broker, struct acct_recovery_capture *c)
{
    memset(c, 0, sizeof(*c));
    /* Only the retained SYSTEM registry broker (the recovery capture host). */
    if (broker->uid || broker->role != ACCT_ROLE_REGISTRY || !broker->retained) return -EPERM;
    struct acct_kernel *k = &s->store.kernel;
    if (k->peer_alive(k->ctx, broker) != 1) return -ESRCH;
    if (!s->leased || !s->available || s->faulted) return -EIO;
    if (s->recovery_barrier) return -EBUSY;
    int e = quiet(s);
    uint64_t before = 0, after = 0;
    if (!e) e = s->store.owner.generation(s->store.owner.ctx, &before);
    if (!e && !before) e = -EIO;
    if (!e) {
        c->account = k->allocate(k->ctx, ACCT_FILE_MAX);
        c->owner = k->allocate(k->ctx, ACCT_RECOVERY_OWNER_MAX);
        if (!c->account || !c->owner) e = -ENOMEM;
    }
    if (!e) e = acct_encode(&s->db, 0, c->account, ACCT_FILE_MAX, &c->account_bytes);
    if (!e) e = owner_map(s, before, c->owner, &c->owner_bytes);
    if (!e) e = s->store.owner.generation(s->store.owner.ctx, &after);
    if (!e && after != before) e = -EAGAIN;
    uint64_t token = 0;
    if (!e) {
        e = k->entropy(k->ctx, &token, sizeof(token));
        if (!e && !token) e = -EAGAIN;
    }
    if (!e) {
        c->barrier = token; c->account_generation = s->db.generation; c->owner_generation = before;
        c->volume = s->store.volume; memcpy(c->sid, s->db.sid, sizeof(c->sid));
        s->recovery_barrier = token;
        s->recovery_touched = k->monotonic_ms(k->ctx);
    }
    if (e) acct_recovery_release(s, c);
    return e;
}
int acct_recovery_freeze(struct acct_service *s, const struct acct_subject *broker, struct acct_recovery_capture *c)
{
    if (!s || !broker || !c) return -EINVAL;
    memset(c, 0, sizeof(*c));
    if (!try_lock(&s->worker_lock)) return -EBUSY;
    int e = freeze_locked(s, broker, c);
    unlock(&s->worker_lock);
    return e;
}
int acct_recovery_held(const struct acct_service *s, const struct acct_recovery_capture *c)
{
    return s && c && c->barrier && s->recovery_barrier == c->barrier &&
           s->db.generation == c->account_generation ? 0 : -EAGAIN;
}
static int thaw_locked(struct acct_service *s, struct acct_recovery_capture *c)
{
    if (s->recovery_barrier != c->barrier) return -EAGAIN;
    uint64_t g = 0;
    int e = s->store.owner.generation(s->store.owner.ctx, &g);
    if (!e && (g != c->owner_generation || s->db.generation != c->account_generation)) e = -EAGAIN;
    /* A failed generation read keeps the barrier for an explicit retry; a
     * proved change releases it: the capture is incoherent and is retried. */
    if (e != -EIO || s->faulted) s->recovery_barrier = 0;
    return e;
}
int acct_recovery_thaw(struct acct_service *s, struct acct_recovery_capture *c)
{
    if (!s || !c || !c->barrier) return -EINVAL;
    if (s->recovery_barrier != c->barrier) return -EAGAIN;
    if (!try_lock(&s->worker_lock)) return -EBUSY;     /* retained; caller retries thaw */
    int e = thaw_locked(s, c);
    unlock(&s->worker_lock);
    return e;
}
/* A broker that froze the accounts and then died (or stopped asking) must
 * not block account management forever: the idle barrier expires. */
int acct_recovery_expire(struct acct_service *s)
{
    if (!s->recovery_barrier) return 1;
    uint64_t now = s->store.kernel.monotonic_ms(s->store.kernel.ctx);
    if (now - s->recovery_touched < ACCT_RECOVERY_IDLE_MS) return 0;
    if (s->recovery.barrier == s->recovery_barrier) acct_recovery_release(s, &s->recovery);
    s->recovery_barrier = 0;
    return 1;
}
/* ACCOUNTS ops 10..13 (worker context, acct_work holds the worker lock).
 * FREEZE reply (64 bytes): version 1, account bytes @4, owner bytes @8,
 * barrier token @16, account G @24, owner G @32, volume @40, SID[3] @48.
 * READ (part 1 ACCOUNT, 2 OWNER, offset, length <= 256): the bytes.
 * HELD and THAW: status only; THAW wipes the copies whatever its result. */
int acct_recovery_execute(struct acct_service *s, struct acct_job *job, struct acct_response *out)
{
    const struct acct_subject *b = &job->subject;
    const struct acct_request *q = &job->request;
    if (b->uid || b->role != ACCT_ROLE_REGISTRY || q->service != ACCT_ENDPOINT_ACCOUNTS) return -EPERM;
    struct acct_kernel *k = &s->store.kernel;
    if (q->operation == ACCT_RECOVERY_FREEZE) {
        acct_recovery_expire(s);
        if (s->recovery_barrier) return -EBUSY;
        acct_recovery_release(s, &s->recovery);
        int e = freeze_locked(s, b, &s->recovery);
        if (e) return e;
        struct acct_recovery_capture *c = &s->recovery;
        uint8_t *p = out->body; memset(p, 0, 64);
        w32(p, 1); w32(p + 4, (uint32_t)c->account_bytes); w32(p + 8, (uint32_t)c->owner_bytes);
        w64(p + 16, c->barrier); w64(p + 24, c->account_generation); w64(p + 32, c->owner_generation);
        w64(p + 40, c->volume); for (unsigned i = 0; i < 3; ++i) w32(p + 48 + 4 * i, c->sid[i]);
        out->body_bytes = 64; out->generation = s->db.generation;
        return 0;
    }
    struct acct_recovery_capture *c = &s->recovery;
    if (!c->barrier || q->client_operation_id != c->barrier) return -EAGAIN;
    s->recovery_touched = k->monotonic_ms(k->ctx);
    out->generation = s->db.generation;
    if (q->operation == ACCT_RECOVERY_READ) {
        const uint8_t *from = q->flags == 1 ? c->account : c->owner;
        size_t total = q->flags == 1 ? c->account_bytes : c->owner_bytes;
        if (!from || q->uid > total || q->groups > total - q->uid || q->groups > sizeof(out->body)) return -EINVAL;
        memcpy(out->body, from + q->uid, q->groups); out->body_bytes = q->groups;
        return 0;
    }
    if (q->operation == ACCT_RECOVERY_HELD) return acct_recovery_held(s, c);
    int e = thaw_locked(s, c);
    if (!s->recovery_barrier) acct_recovery_release(s, c);
    return e;
}

static int find(const struct acct_db *d, uint32_t uid)
{
    for (unsigned i = 0; i < d->count; ++i) if (d->records[i].uid == uid) return (int)i;
    return -1;
}
static void keep_credential(struct acct_record *to, const struct acct_record *from)
{
    const uint32_t mask = ACCT_PASSWORD_SET | ACCT_READY_BLANK | ACCT_CHANGE_REQUIRED | ACCT_BLANK;   /* fx-accounts2 */
    to->flags = (to->flags & ~mask) | (from->flags & mask);
    to->kdf = from->kdf; to->iterations = from->iterations; to->legacy_id = from->legacy_id;
    memcpy(to->salt, from->salt, 16); memcpy(to->verifier, from->verifier, 32);
    if (from->flags & ACCT_READY_BLANK) { to->groups = from->groups; to->flags |= ACCT_ENABLED; }
}
struct map_scope { const struct acct_recovery_map *map; unsigned count; };
static int map_taken(void *ctx, const char *root)
{
    const struct map_scope *scope = ctx;
    for (unsigned i = 0; i < scope->count; ++i)
        if (scope->map[i].root[0] && acct_root_equal(scope->map[i].root, root)) return 1;
    return 0;
}
int acct_recovery_plan(struct acct_store *s, const struct acct_db *current, const void *account, size_t bytes,
                       struct acct_db *next, struct acct_recovery_map *map, unsigned *count)
{
    if (!s || !current || !account || !next || !map || !count) return -EINVAL;
    *count = 0;
    struct acct_kernel *k = &s->kernel;
    struct acct_db *source = k->allocate(k->ctx, sizeof(*source));
    if (!source) return -ENOMEM;
    memset(source, 0, sizeof(*source));
    int e = acct_decode(source, 0, account, bytes);
    /* fx-sfix-r7 (review P1): accounts are matched by uid, which is only an
     * identity inside one installation; a set from another installation
     * (another SID) would give this installation's uid-1001 account the
     * other's name and profile with this one's password. Refused. */
    if (!e && memcmp(source->sid, current->sid, sizeof(current->sid))) e = -EXDEV;
    if (!e) e = acct_store_load_watermarks(s, current->sid);
    if (!e && s->high_generation == UINT64_MAX) e = -EOVERFLOW;
    if (!e && s->high_generation < current->generation) e = -EIO;
    if (!e) {
        memset(next, 0, sizeof(*next));
        next->generation = s->high_generation + 1;
        memcpy(next->sid, current->sid, sizeof(next->sid));   /* the destination installation */
        next->origin = current->origin;
        next->flags = current->flags & (ACCT_MIGRATED | ACCT_AUTO_RETIRED);
        next->auto_logon_uid = current->auto_logon_uid;
        uint32_t fresh = s->high_uid > current->next_uid ? s->high_uid : current->next_uid;
        if (source->next_uid > fresh && source->next_uid != UINT32_MAX) fresh = source->next_uid;
        for (unsigned i = 0; !e && i < source->count; ++i) {
            struct acct_record r = source->records[i];
            int at = find(current, r.uid);
            struct acct_owner_binding b = {0}; char root[64] = {0};
            if (at >= 0) keep_credential(&r, &current->records[at]);
            else {
                int bound = s->owner.binding(s->owner.ctx, s->volume, r.uid, root, &b);
                if (bound == -EACCES && r.uid >= 1000) {
                    /* Retired on the destination: the account comes back with
                     * a fresh uid and a new profile root. */
                    if (fresh == UINT32_MAX) { e = -ENOSPC; break; }
                    r.uid = fresh++;
                } else if (bound && bound != -ENOENT) { e = bound == -EAGAIN ? bound : -EIO; break; }
                if (r.flags & ACCT_READY_BLANK) {
                    /* A blank ready credential exists only on its own ready image. */
                    if (current->origin != ACCT_READY || (current->flags & ACCT_AUTO_RETIRED)) { e = -EACCES; break; }
                }
                if (r.legacy_id && current->origin != ACCT_UPGRADE) {
                    if (r.flags & ACCT_CHANGE_REQUIRED) { e = -EINVAL; break; }
                    r.legacy_id = 0;
                }
            }
            if (*count == ACCT_MAX) { e = -ENOSPC; break; }
            struct acct_recovery_map *m = &map[(*count)++];
            m->source_uid = source->records[i].uid; m->uid = r.uid;
            memset(root, 0, sizeof(root));
            /* A root the account already owns is kept; a new one is chosen
             * below, in the uid order of the commit's own allocation. */
            memset(m->root, 0, sizeof(m->root));
            if (!s->owner.binding(s->owner.ctx, s->volume, r.uid, root, &b) && root[0]) memcpy(m->root, root, 64);
            if (next->count == ACCT_MAX) { e = -ENOSPC; break; }
            next->records[next->count++] = r;
        }
        for (unsigned i = 1; !e && i < next->count; ++i) {
            struct acct_record r = next->records[i]; unsigned j = i;
            while (j && next->records[j - 1].uid > r.uid) { next->records[j] = next->records[j - 1]; --j; }
            next->records[j] = r;
        }
        for (unsigned i = 0; !e && i < next->count; ++i) {
            struct acct_recovery_map *m = NULL;
            for (unsigned j = 0; j < *count; ++j) if (map[j].uid == next->records[i].uid) m = &map[j];
            if (!m) { e = -EIO; break; }
            if (m->root[0]) continue;
            struct map_scope scope = { map, *count };
            struct acct_root_names batch = { &scope, map_taken };
            e = acct_store_profile_root(s, m->uid, next->records[i].name, &batch, m->root);
        }
        if (!e) {
            uint32_t high = fresh;
            for (unsigned i = 0; i < next->count; ++i) if (next->records[i].uid >= high) high = next->records[i].uid + 1;
            next->next_uid = high;
            if (next->auto_logon_uid) {
                int ready = find(next, next->auto_logon_uid);
                if (ready < 0 || !(next->records[ready].flags & ACCT_READY_BLANK)) next->auto_logon_uid = 0;
            }
            if (next->next_uid == UINT32_MAX) next->flags |= ACCT_EXHAUSTED;
            e = acct_validate(next, 0);
        }
    }
    acct_wipe(source, sizeof(*source));
    k->deallocate(k->ctx, source, sizeof(*source));
    if (e) { acct_wipe(next, sizeof(*next)); *count = 0; }
    return e;
}
int acct_recovery_import(struct acct_store *s, const struct acct_db *current, const void *account, size_t bytes,
                         struct acct_db *next, struct acct_recovery_map *map, unsigned *count)
{
    int e = acct_recovery_plan(s, current, account, bytes, next, map, count);
    if (!e) e = acct_store_commit(s, current, next, NULL, 0);
    if (e) { acct_wipe(next, sizeof(*next)); *count = 0; }
    return e;
}
