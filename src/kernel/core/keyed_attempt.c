/* The raw CKA1 attempt store: device-keyed Automatic Skip Driver attempts of
 * audio and network modules (docs/design/kernel-modules.md KM11, owner
 * decision R2-2). Two copies of one record in partition sectors 10 and 11 of
 * the system volume (the reserved range that Setup's formatter leaves zero,
 * sdk/libdisk/disk.c DISK_R_RESERVED; sector 9 is bootstat's CBS1, sector 8
 * and 32-159 the black box). Raw sector I/O only, like bootstat and the
 * black box: no FAT, cache or allocation.
 *
 * The policy is the DM8 policy of include/ciuki/keyed_attempt.h; this file
 * is the store: layout, A/B write order, validity, binding, recovery,
 * capacity and eviction. DM8's own store (drivers/video/attempt.c) keeps its
 * accel-*.cfg files and uses the same header.
 *
 * Differences from DM8's files, all forced by the store being one sector:
 *  - a write is atomic for the record, so a count and the re-arm of its
 *    leftover (DM8's phase "counted", two writes) are one write here; the
 *    phase is still honoured when read;
 *  - the entry's `open` byte plays the part of DM8's marker file.
 * Windows 98 Resource Kit chapter 27 (Automatic Skip Driver) is the model:
 * a failed device is tracked by its identity and skipped at the second
 * failed attempt; the user can enable it again.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/keyed_attempt.h>
#include <ciuki/boot_info.h>
#include <ciuki/abi.h>
#include "../fs/blkdev.h"

#ifdef FS_HOST
extern struct ciuki_boot_info g_boot;
#endif
extern void klog(const char *, ...) __attribute__((weak));
/* The class bracket handover of KM11: a pending bootstat_end reaches disk
 * before the BEGIN. Weak: a fixture without the boot-status module. */
int bootstat_flush(void) __attribute__((weak));

_Static_assert(KATTEMPT_OFF_ENTRIES + KATTEMPT_ENTRIES * KATTEMPT_ENTRY_BYTES == 480, "CKA1 entries end at 480");
_Static_assert(KATTEMPT_SECTOR_A == BOOTSTAT_SECTOR + 1 && KATTEMPT_SECTOR_B == KATTEMPT_SECTOR_A + 1 &&
               KATTEMPT_SECTOR_B < BLACKBOX_FIRST, "CKA1 sectors sit between CBS1 and the black box ring");

static struct {
    struct blkdev *dev;
    uint64_t lba[2];
    bool bound, dirty;
    uint8_t cur;                    /* 0 or 1: the current copy; 2: none written yet */
    uint8_t reason;                 /* enum kattempt_reason */
    uint32_t boot;
    struct kattempt_image img;
    bool (*present)(const struct kattempt_key *);
} st;
static fs_lock guard;               /* held across a whole operation, I/O included: task context only */
static uint32_t complete_pending;   /* bootstat's completion, memory only */

/* ---- codec ------------------------------------------------------------- */
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static bool id_valid(const char *id)
{
    if (!id || !*id) return false;
    for (unsigned n = 0; id[n]; n++) {
        char c = id[n];
        if (n >= KATTEMPT_ID_BYTES - 1 || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}
bool kattempt_key_make(struct kattempt_key *key, const char *id, unsigned kind, uint16_t vendor, uint16_t device)
{
    if (!key || !id_valid(id) || (kind != KATTEMPT_PCI && kind != KATTEMPT_ISAPNP)) return false;
    __builtin_memset(key, 0, sizeof(*key));
    for (unsigned n = 0; id[n]; n++) key->id[n] = id[n];
    key->kind = (uint8_t)kind; key->vendor = vendor; key->device = device;
    return true;
}
static bool key_equal(const struct kattempt_key *a, const struct kattempt_key *b)
{
    return !__builtin_memcmp(a->id, b->id, KATTEMPT_ID_BYTES) && a->kind == b->kind &&
        a->vendor == b->vendor && a->device == b->device;
}
static bool zero(const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; i++) if (p[i]) return false;
    return true;
}

void kattempt_encode(uint8_t out[512], const struct kattempt_image *img)
{
    __builtin_memset(out, 0, 512);
    __builtin_memcpy(out, "CKA1", 4);
    wr16(out + 4, KATTEMPT_VERSION);
    out[KATTEMPT_OFF_COUNT] = img->count;
    out[KATTEMPT_OFF_FLAGS] = img->recovered ? KATTEMPT_FLAG_RECOVERED : 0;
    bootstat_wr32(out + KATTEMPT_OFF_SEQ, img->seq);
    bootstat_wr32(out + KATTEMPT_OFF_BOOT, img->boot);
    bootstat_wr32(out + KATTEMPT_OFF_RECOVERED_BOOT, img->recovered ? img->recovered_boot : 0);
    for (unsigned i = 0; i < img->count && i < KATTEMPT_ENTRIES; i++) {
        uint8_t *p = out + KATTEMPT_OFF_ENTRIES + i * KATTEMPT_ENTRY_BYTES;
        const struct kattempt_entry *e = &img->e[i];
        __builtin_memcpy(p, e->key.id, KATTEMPT_ID_BYTES);
        p[16] = e->key.kind; p[17] = e->open; p[18] = e->failures; p[19] = e->exempt;
        p[20] = e->phase; p[21] = e->context;
        wr16(p + 24, e->key.vendor); wr16(p + 26, e->key.device);
        bootstat_wr32(p + 28, e->boot);
    }
    bootstat_wr32(out + KATTEMPT_OFF_CRC, ~bootstat_crc_update(~0u, out, KATTEMPT_OFF_CRC));
}

/* A copy is valid when the magic, version and CRC are right, the count and
 * every field are in range, and no two entries have the same key (KM11). The
 * returned reason is the first check that failed, in that order. */
unsigned kattempt_decode(const uint8_t in[512], struct kattempt_image *img)
{
    if (__builtin_memcmp(in, "CKA1", 4)) return KATTEMPT_R_MAGIC;
    if (rd16(in + 4) != KATTEMPT_VERSION) return KATTEMPT_R_VERSION;
    if (bootstat_rd32(in + KATTEMPT_OFF_CRC) != ~bootstat_crc_update(~0u, in, KATTEMPT_OFF_CRC)) return KATTEMPT_R_CRC;
    unsigned count = in[KATTEMPT_OFF_COUNT];
    uint8_t flags = in[KATTEMPT_OFF_FLAGS];
    uint32_t recovered_boot = bootstat_rd32(in + KATTEMPT_OFF_RECOVERED_BOOT);
    if (count > KATTEMPT_ENTRIES || (flags & ~KATTEMPT_FLAG_RECOVERED) ||
        (!(flags & KATTEMPT_FLAG_RECOVERED) && recovered_boot) ||
        !zero(in + 20, 12) || !zero(in + KATTEMPT_OFF_ENTRIES + count * KATTEMPT_ENTRY_BYTES,
            480 - (KATTEMPT_OFF_ENTRIES + count * KATTEMPT_ENTRY_BYTES)) || !zero(in + 480, 28))
        return KATTEMPT_R_FIELD;
    struct kattempt_image out;
    __builtin_memset(&out, 0, sizeof(out));
    out.seq = bootstat_rd32(in + KATTEMPT_OFF_SEQ);
    out.boot = bootstat_rd32(in + KATTEMPT_OFF_BOOT);
    out.recovered = flags & KATTEMPT_FLAG_RECOVERED;
    out.recovered_boot = recovered_boot;
    out.count = (uint8_t)count;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *p = in + KATTEMPT_OFF_ENTRIES + i * KATTEMPT_ENTRY_BYTES;
        struct kattempt_entry *e = &out.e[i];
        unsigned len = 0;
        while (len < KATTEMPT_ID_BYTES && p[len]) len++;
        __builtin_memcpy(e->key.id, p, KATTEMPT_ID_BYTES);
        if (len == KATTEMPT_ID_BYTES || !id_valid(e->key.id) || !zero(p + len, KATTEMPT_ID_BYTES - len) ||
            (p[16] != KATTEMPT_PCI && p[16] != KATTEMPT_ISAPNP) || p[17] > 1 || p[18] > KATTEMPT_LIMIT ||
            p[19] > 1 || p[20] >= KATTEMPT_PHASES || (p[21] != KATTEMPT_CTX_DRIVERS_INIT && p[21] != KATTEMPT_CTX_WORKER) ||
            p[22] || p[23])
            return KATTEMPT_R_FIELD;
        e->key.kind = p[16]; e->open = p[17]; e->failures = p[18]; e->exempt = p[19];
        e->phase = p[20]; e->context = p[21];
        e->key.vendor = rd16(p + 24); e->key.device = rd16(p + 26);
        e->boot = bootstat_rd32(p + 28);
    }
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = i + 1; j < count; j++)
            if (key_equal(&out.e[i].key, &out.e[j].key)) return KATTEMPT_R_DUPLICATE;
    *img = out;
    return 0;
}

/* ---- device I/O -------------------------------------------------------- */
static int dev_write(unsigned copy, const struct kattempt_image *img)
{
    uint8_t b[512];
    kattempt_encode(b, img);
    int e = st.dev->write ? st.dev->write(st.dev, st.lba[copy], 1, b) : -FS_EROFS;
    if (!e && st.dev->write_cache_state != BLKDEV_CACHE_DISABLED)
        e = st.dev->flush ? st.dev->flush(st.dev) : -FS_EROFS;
    if (e && klog) klog("[kmod] attempt_store write error=%d copy=%u", e, copy);
    return e;
}
/* The write goes to the copy that is not current, then flushes; the new copy
 * becomes current only after the flush succeeds, so a cut damages only the
 * copy being written and the other still holds the previous state. */
static int commit(struct kattempt_image *next)
{
    if (st.img.seq >= UINT32_MAX - 2) return -EOVERFLOW;   /* saturated: as bootstat's counter */
    unsigned target = st.cur == 2 ? 0u : 1u - st.cur;
    next->seq = st.img.seq + 1;
    next->boot = st.boot;
    int e = dev_write(target, next);
    if (e) return e;
    st.img = *next;
    st.cur = (uint8_t)target;
    st.dirty = false;
    return 0;
}

/* ---- binding and recovery ---------------------------------------------- */
void kattempt_reset(void)
{
    bool (*present)(const struct kattempt_key *) = st.present;   /* the loader's hook outlives a re-bind */
    __builtin_memset(&st, 0, sizeof(st));
    st.present = present;
    st.cur = 2;
    __atomic_store_n(&complete_pending, 0, __ATOMIC_RELAXED);
}
bool kattempt_bound(void) { return st.bound; }
void kattempt_set_presence(bool (*present)(const struct kattempt_key *)) { st.present = present; }

/* The store binds with bootstat (core/bootstat.c bootstat_bind), on the same
 * device and partition, under the same conditions: not a test-request boot,
 * a durable device, and a CiukiOS volume proven by the black-box descriptor
 * (bootstat.c:63-87). */
int kattempt_bind(struct blkdev *d, uint64_t start, uint64_t count, uint32_t boot)
{
    kattempt_reset();
    if (g_boot.flags & CBI_F_TEST_REQUEST) return -FS_EOPNOTSUPP;
    if (!d || d->sector_size != 512 || count <= KATTEMPT_SECTOR_B || blkdev_range(d, start, 160)) return -FS_EINVAL;
    if (!blkdev_durable(d)) return -FS_EROFS;
    uint8_t raw[2][512];
    struct kattempt_image copy[2];
    unsigned reason[2];
    bool blank[2];
    for (unsigned i = 0; i < 2; i++) {
        int e = d->read(d, start + (i ? KATTEMPT_SECTOR_B : KATTEMPT_SECTOR_A), 1, raw[i]);
        if (e) return e;
        blank[i] = zero(raw[i], 512);
        reason[i] = blank[i] ? KATTEMPT_R_MAGIC : kattempt_decode(raw[i], &copy[i]);
    }
    bool valid[2] = { !blank[0] && !reason[0], !blank[1] && !reason[1] };
    fs_lock_init(&guard);
    st.dev = d;
    st.lba[0] = start + KATTEMPT_SECTOR_A; st.lba[1] = start + KATTEMPT_SECTOR_B;
    st.boot = boot;
    int cur = -1;
    if (valid[0] && valid[1]) cur = copy[1].seq > copy[0].seq ? 1 : 0;
    else if (valid[0] || valid[1]) cur = valid[1] ? 1 : 0;
    if (cur >= 0) {
        /* A saturated sequence refuses the bind, as bootstat refuses a
         * saturated boot counter (bootstat.c:84-86). */
        if (copy[cur].seq >= UINT32_MAX - 1) { st.dev = 0; return -FS_EIO; }
        st.img = copy[cur];
        st.cur = (uint8_t)cur;
        if (st.img.recovered) st.reason = KATTEMPT_R_EARLIER;
        /* One valid copy: used; a damaged (non-zero) other copy is overwritten
         * by the next write, which always goes to the non-current copy. A
         * copy that was never written is all zero and is no damage. */
        unsigned other = 1u - (unsigned)cur;
        if (!valid[other] && !blank[other] && klog) klog("[kmod] attempt_store repaired copy=%u", other);
        st.bound = true;
        if (klog) klog("[kmod] attempt_store bound entries=%u seq=%u recovered=%u",
            st.img.count, st.img.seq, st.img.recovered);
        return 0;
    }
    /* No valid copy. Either both are zero, or at least one holds damaged or
     * foreign bytes. Neither is touched without the black-box descriptor: it
     * proves a CiukiOS volume (as bootstat adopts its sector 9). */
    uint8_t desc[512];
    int e = d->read(d, start + BLACKBOX_DESCRIPTOR, 1, desc);
    if (e) { st.dev = 0; return e; }
    if (__builtin_memcmp(desc, "CBB1", 4) || bootstat_rd32(desc + 8) != BLACKBOX_FIRST) { st.dev = 0; return -FS_ENOENT; }
    if (blank[0] && blank[1]) {
        /* A fresh image or Setup's formatter: an empty record, adopted in
         * memory. The first write goes to sector 10. */
        st.bound = true;
        if (klog) klog("[kmod] attempt_store bound entries=0 seq=0 recovered=0");
        return 0;
    }
    /* Both copies damaged, or a foreign non-zero pattern: rebuild at once, an
     * empty record with `recovered` set and this boot, in both copies. The
     * reason is the first damaged copy's (a zero copy has none). */
    st.reason = (uint8_t)(!blank[0] ? reason[0] : reason[1]);
    struct kattempt_image fresh;
    __builtin_memset(&fresh, 0, sizeof(fresh));
    fresh.recovered = true; fresh.recovered_boot = boot; fresh.boot = boot;
    fresh.seq = 1;
    e = dev_write(0, &fresh);
    if (!e) { fresh.seq = 2; e = dev_write(1, &fresh); }
    if (e) { st.dev = 0; st.reason = 0; return e; }
    st.img = fresh;
    st.cur = 1;
    st.bound = true;
    if (klog) {
        klog("[kmod] attempt_store recovered reason=%s", kattempt_reason_name(st.reason));
        klog("[kmod] attempt_store bound entries=0 seq=%u recovered=1", st.img.seq);
    }
    return 0;
}

/* ---- the entries ------------------------------------------------------- */
static int find(const struct kattempt_image *img, const struct kattempt_key *key)
{
    for (unsigned i = 0; i < img->count; i++) if (key_equal(&img->e[i].key, key)) return (int)i;
    return -1;
}
static void remove_at(struct kattempt_image *img, unsigned i)
{
    for (; i + 1 < img->count; i++) img->e[i] = img->e[i + 1];
    img->count--;
    __builtin_memset(&img->e[img->count], 0, sizeof(img->e[0]));
}
static struct kattempt_record record_of(const struct kattempt_entry *e)
{
    return (struct kattempt_record){ .failures = e->failures, .exempt = e->exempt, .phase = e->phase,
        .boot = e->boot, .present = true };
}
/* A key is held while its entry is open, was not begun by this boot, and has
 * reached the limit: the leftover stays until the user's retry. */
static bool entry_held(const struct kattempt_entry *e)
{
    return e->open && !e->begun && e->failures >= KATTEMPT_LIMIT;
}
static bool device_present(const struct kattempt_key *key)
{
    return !st.present || st.present(key);
}
/* The capacity rule (KM11): the oldest entry that is neither open nor held;
 * otherwise the oldest held entry whose device is absent this boot;
 * otherwise -1 (attempt_store_full). Oldest = the lowest boot, then the
 * first in the record. */
static int victim(const struct kattempt_image *img)
{
    int best = -1;
    for (unsigned i = 0; i < img->count; i++) {
        const struct kattempt_entry *e = &img->e[i];
        if (e->open || e->phase == KATTEMPT_HELD) continue;
        if (best < 0 || e->boot < img->e[best].boot) best = (int)i;
    }
    if (best >= 0) return best;
    for (unsigned i = 0; i < img->count; i++) {
        const struct kattempt_entry *e = &img->e[i];
        if (e->phase != KATTEMPT_HELD || device_present(&e->key)) continue;
        if (best < 0 || e->boot < img->e[best].boot) best = (int)i;
    }
    return best;
}

/* The ASD step for one key, once per boot (DM8 asd_evaluate over the entry
 * as the record). Under `guard`. */
static int evaluate_locked(const struct kattempt_key *key, bool *held)
{
    *held = false;
    int idx = find(&st.img, key);
    if (idx < 0) return 0;   /* absent: no history, and while `recovered` the value is the malformed record with no leftover: kept */
    struct kattempt_entry *cur = &st.img.e[idx];
    if (cur->evald) { *held = entry_held(cur); return 0; }
    struct kattempt_image next = st.img;
    struct kattempt_entry *n = &next.e[idx];
    struct kattempt_record r = record_of(n);
    bool left = n->open && !n->begun;
    enum kattempt_action act = kattempt_classify(&r, left, false, false, st.boot);
    bool write = false;
    switch (act) {
    case KATTEMPT_RESUME:
        n->open = 0; n->phase = KATTEMPT_ARMED; write = true;
        if (klog) klog("[kmod] attempt rearm resumed key=%s device=%04x:%04x failures=%u exempt=%u",
            n->key.id, n->key.vendor, n->key.device, n->failures, n->exempt);
        break;
    case KATTEMPT_CLEAR_HISTORY:
        if (klog) klog("[kmod] attempt history cleared key=%s device=%04x:%04x failures=%u boot=%u",
            n->key.id, n->key.vendor, n->key.device, n->failures, st.boot);
        remove_at(&next, (unsigned)idx); write = true;
        break;
    case KATTEMPT_KEPT:
        if (klog) klog("[kmod] attempt history kept key=%s device=%04x:%04x failures=%u exempt=%u phase=%s boot=%u",
            n->key.id, n->key.vendor, n->key.device, n->failures, n->exempt, kattempt_phase_name(n->phase), st.boot);
        break;
    case KATTEMPT_DISABLED:
        if (klog) klog("[kmod] attempt disabled key=%s device=%04x:%04x failures=%u limit=%u since_boot=%u",
            n->key.id, n->key.vendor, n->key.device, n->failures, (unsigned)KATTEMPT_LIMIT, n->boot);
        break;
    case KATTEMPT_COUNT: {
        /* An open entry is the proof that an attempt was in progress: the
         * class bracket of bootstat was ended before BEGIN (KM11), so the
         * display class's "blamed" bit has no counterpart here. */
        struct kattempt_panic panic = {0};
        bool unrelated = !r.exempt && kattempt_unrelated_panic(kattempt_context_worker(n->context), &panic);
        struct kattempt_record after = kattempt_count(&r, st.boot, unrelated);
        n->failures = (uint8_t)after.failures; n->exempt = (uint8_t)after.exempt; n->boot = after.boot;
        if (after.phase == KATTEMPT_HELD) {
            n->phase = KATTEMPT_HELD;   /* the leftover stays: retained */
            if (klog) klog("[kmod] attempt disabled key=%s device=%04x:%04x failures=%u limit=%u task=%s",
                n->key.id, n->key.vendor, n->key.device, n->failures, (unsigned)KATTEMPT_LIMIT,
                panic.context ? panic.task : "-");
        } else {
            /* One write: the count and the re-arm of the leftover. */
            n->phase = KATTEMPT_ARMED; n->open = 0;
            if (klog) klog("[kmod] attempt %s key=%s device=%04x:%04x failures=%u limit=%u task=%s",
                unrelated ? "cleared reason=unrelated_panic" : "rearmed", n->key.id, n->key.vendor, n->key.device,
                n->failures, (unsigned)KATTEMPT_LIMIT, panic.context ? panic.task : "-");
        }
        write = true;
        break;
    }
    case KATTEMPT_NONE: case KATTEMPT_ALREADY: break;
    }
    if (write) {
        int e = commit(&next);
        if (e) return e;   /* unevaluated: the next call repeats it (every step is idempotent) */
        int j = find(&st.img, key);
        if (j >= 0) st.img.e[j].evald = true;
    } else
        cur->evald = true;
    int j = find(&st.img, key);
    *held = j >= 0 && entry_held(&st.img.e[j]);
    return 0;
}

int kattempt_evaluate(const struct kattempt_key *key, bool *held)
{
    *held = false;
    if (!st.bound) return -ENOENT;
    fs_lock_take(&guard);
    int e = evaluate_locked(key, held);
    fs_lock_drop(&guard);
    return e;
}
bool kattempt_held(const struct kattempt_key *key)
{
    if (!st.bound) return false;
    bool held;
    return kattempt_evaluate(key, &held) ? true : held;
}

int kattempt_begin(const struct kattempt_key *key, uint32_t context)
{
    if (!key || (context != KATTEMPT_CTX_DRIVERS_INIT && context != KATTEMPT_CTX_WORKER)) return -EINVAL;
    if (!st.bound) return -ENOENT;
    fs_lock_take(&guard);
    bool held = false;
    int e = evaluate_locked(key, &held);
    if (!e && held) e = -EACCES;
    if (e) goto out;
    int idx = find(&st.img, key);
    struct kattempt_image next = st.img;
    if (idx >= 0) {
        struct kattempt_entry *n = &next.e[idx];
        if (n->open && n->begun) { e = -EBUSY; goto out; }
        n->open = 1; n->context = (uint8_t)context; n->boot = st.boot; n->begun = true; n->evald = true;
    } else {
        if (next.count >= KATTEMPT_ENTRIES) {
            int v = victim(&next);
            if (v < 0) {
                if (klog) klog("[kmod] attempt_store full key=%s device=%04x:%04x", key->id, key->vendor, key->device);
                e = -ENOSPC;
                goto out;
            }
            remove_at(&next, (unsigned)v);
        }
        struct kattempt_entry *n = &next.e[next.count++];
        __builtin_memset(n, 0, sizeof(*n));
        n->key = *key; n->open = 1; n->context = (uint8_t)context; n->boot = st.boot;
        n->phase = KATTEMPT_ARMED; n->begun = true; n->evald = true;
        if (next.recovered) {
            /* An absent key while recovered evaluates as a malformed DM8
             * record: one failure, the exemption used, armed (KM11). */
            struct kattempt_record m = kattempt_malformed();
            n->failures = (uint8_t)m.failures; n->exempt = (uint8_t)m.exempt; n->phase = (uint8_t)m.phase;
        }
    }
    /* No double count (KM11): the loader ended the class bracket before this
     * BEGIN; that end is durable first, so a hang inside module code is
     * counted once, on this key. A device that cannot write refuses the BEGIN. */
    if (bootstat_flush && (e = bootstat_flush())) goto out;
    e = commit(&next);   /* carries any deferred CLEAR in st.img */
out:
    fs_lock_drop(&guard);
    return e;
}

static int flush_locked(void)
{
    if (!st.dirty) return 0;
    struct kattempt_image next = st.img;
    return commit(&next);
}
int kattempt_clear(const struct kattempt_key *key, bool defer)
{
    if (!key) return -EINVAL;
    if (!st.bound) return -ENOENT;
    fs_lock_take(&guard);
    int idx = find(&st.img, key);
    if (idx >= 0 && st.img.e[idx].open) {
        struct kattempt_entry *n = &st.img.e[idx];
        n->open = 0; n->begun = false;
        /* A key with no history leaves no entry; a key with history records
         * that a CLEAR ended an attempt after the re-arm (DM8 asd_activated). */
        if (!n->failures && !n->exempt && n->phase == KATTEMPT_ARMED) remove_at(&st.img, (unsigned)idx);
        else n->phase = KATTEMPT_ACTIVATED;
        st.dirty = true;
    }
    int e = defer ? 0 : flush_locked();
    fs_lock_drop(&guard);
    return e;
}
int kattempt_flush(void)
{
    if (!st.bound) return 0;
    fs_lock_take(&guard);
    int e = flush_locked();
    fs_lock_drop(&guard);
    return e;
}
int kattempt_retry(const struct kattempt_key *key)
{
    if (!key) return -EINVAL;
    if (!st.bound) return -ENOENT;
    fs_lock_take(&guard);
    int e = 0;
    int idx = find(&st.img, key);
    if (idx >= 0) {
        struct kattempt_image next = st.img;
        remove_at(&next, (unsigned)idx);
        e = commit(&next);
        if (!e && klog) klog("[kmod] attempt retry key=%s device=%04x:%04x", key->id, key->vendor, key->device);
    } else
        e = flush_locked();
    fs_lock_drop(&guard);
    return e;
}

void kattempt_boot_complete(void) { __atomic_store_n(&complete_pending, 1, __ATOMIC_RELEASE); }
int kattempt_service(void)
{
    if (!st.bound) return 0;
    if (!fs_lock_try_take(&guard)) return 0;   /* a load is writing: the next turn */
    if (__atomic_exchange_n(&complete_pending, 0, __ATOMIC_ACQUIRE) && st.img.recovered) {
        /* The first completed boot after a rebuild: by now every present
         * device has been attempted. */
        st.img.recovered = false; st.img.recovered_boot = 0;
        st.dirty = true;
        if (klog) klog("[kmod] attempt_store recovered cleared boot=%u", st.boot);
    }
    int e = flush_locked();
    fs_lock_drop(&guard);
    return e;
}

int kattempt_status(const struct kattempt_key *key, struct kattempt_status *out)
{
    __builtin_memset(out, 0, sizeof(*out));
    if (!st.bound) return -ENOENT;
    fs_lock_take(&guard);
    int idx = find(&st.img, key);
    if (idx >= 0) {
        const struct kattempt_entry *e = &st.img.e[idx];
        out->present = true; out->open = e->open; out->held = entry_held(e);
        out->failures = e->failures; out->exempt = e->exempt; out->phase = e->phase;
        out->context = e->context; out->boot = e->boot;
    }
    fs_lock_drop(&guard);
    return 0;
}
void kattempt_info(struct kattempt_info *out)
{
    __builtin_memset(out, 0, sizeof(*out));
    out->current = 2;
    if (!st.bound) return;
    fs_lock_take(&guard);
    out->bound = true; out->recovered = st.img.recovered; out->dirty = st.dirty;
    out->reason = st.reason; out->entries = st.img.count; out->current = st.cur;
    out->seq = st.img.seq; out->boot = st.boot; out->recovered_boot = st.img.recovered_boot;
    fs_lock_drop(&guard);
}
