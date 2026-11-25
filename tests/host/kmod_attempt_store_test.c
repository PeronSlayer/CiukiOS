/* fx-kmod K1, lane attempt: the raw CKA1 attempt store of audio and network
 * modules (core/keyed_attempt.c, docs/design/kernel-modules.md KM11, owner
 * decision R2-2) on an in-memory block device, with the production
 * core/bootstat.c linked for the binding and completion tests.
 *
 *   codec        encode/decode, CRC, field ranges, the reason order;
 *   binding      adoption of zero sectors only with the black-box descriptor,
 *                foreign patterns, test requests, volatile devices, a
 *                saturated sequence;
 *   writes       A/B alternation, a write cut at every byte of the
 *                non-current copy, one write for a CLEAR and the next BEGIN;
 *   recovery     one damaged copy repaired, both rebuilt with every reason,
 *                an absent key evaluated as a malformed DM8 record, the
 *                `recovered` flag cleared by the first completed boot;
 *   policy       the DM8 vectors (two failures hold the key, the unrelated
 *                panic exemption, the user's retry, activated history) run on
 *                this store through include/ciuki/keyed_attempt.h; the DM8
 *                store runs them in display_attempt_asd_test.c;
 *   capacity     14 entries, the eviction order, attempt_store_full.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/keyed_attempt.h>
#include <ciuki/bootstat.h>
#include <ciuki/boot_info.h>
#include <ciuki/abi.h>
#include <ciuki/blackbox.h>
#include <ciuki/hangdiag.h>
#include "../../src/kernel/fs/blkdev.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

struct ciuki_boot_info g_boot;
unsigned fs_host_page_fail, fs_host_contig_fail, fs_host_contig_live;
static unsigned failures, reported;
/* A group's PASS line only when no check failed since the previous line. */
#define PASS_LINE(text) do { if (failures == reported) puts(text); else fprintf(stderr, "FAILED: %s\n", text); reported = failures; } while (0)
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

#define START 2048u
#define SECTORS 200u
static uint8_t disk[(START + SECTORS) * 512];
static unsigned writes, flushes, fail_writes, fail_flushes;
static int cut_at = -1;              /* >= 0: the next write stores only this many bytes, then reports an error */
static char logs[16384];
void klog(const char *f, ...)
{
    va_list a; va_start(a, f);
    size_t n = strlen(logs);
    vsnprintf(logs + n, sizeof(logs) - n, f, a);
    va_end(a);
    strncat(logs, "\n", sizeof(logs) - strlen(logs) - 1);
}
static bool logged(const char *text) { return strstr(logs, text) != NULL; }
static int rd(struct blkdev *d, uint64_t lba, uint32_t n, void *b)
{
    if (blkdev_range(d, lba, n)) return -FS_EINVAL;
    memcpy(b, disk + lba * 512, n * 512); return 0;
}
static int wr(struct blkdev *d, uint64_t lba, uint32_t n, const void *b)
{
    if (blkdev_range(d, lba, n)) return -FS_EINVAL;
    if (cut_at >= 0) { memcpy(disk + lba * 512, b, (size_t)cut_at); cut_at = -1; return -FS_EIO; }
    if (fail_writes) { fail_writes--; return -FS_EIO; }
    memcpy(disk + lba * 512, b, n * 512); writes++; return 0;
}
static int fl(struct blkdev *d) { (void)d; flushes++; if (fail_flushes) { fail_flushes--; return -FS_EIO; } return 0; }
static struct blkdev dev = { .read = rd, .write = wr, .flush = fl, .capacity = START + SECTORS,
                             .sector_size = 512, .write_cache_state = BLKDEV_CACHE_ENABLED };

/* The previous boot's end, as the policy reads it (core/hangdiag.c and
 * core/blackbox.c in the kernel). */
static char replay[4096];
bool hangdiag_previous(struct hd_prev *out) { (void)out; return false; }
const char *blackbox_replay(size_t *n) { *n = strlen(replay); return replay; }
#define PANIC_ON(task) \
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000267 probe=panic event=DATA group=context task=" task " if=1 state=1 " \
        "crit=none_held crit_site=c02da895 crit_owner=- holds=0 sys=257:00000000 inside=1\n" \
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000269 probe=panic event=PANIC vector=none reason=test\n"

static uint8_t *sector(unsigned n) { return disk + (START + n) * 512; }
static void volume(bool descriptor)
{
    memset(disk, 0, sizeof(disk));
    if (descriptor) {
        uint8_t *d = sector(BLACKBOX_DESCRIPTOR);
        memcpy(d, "CBB1", 4); bootstat_wr32(d + 4, 1); bootstat_wr32(d + 8, BLACKBOX_FIRST);
        bootstat_wr32(d + 12, BLACKBOX_SECTORS);
    }
    writes = flushes = fail_writes = fail_flushes = 0; cut_at = -1; replay[0] = 0; logs[0] = 0;
    dev.write_cache_state = BLKDEV_CACHE_ENABLED;
}
static uint32_t boots;
static int boot_flags(uint32_t flags)
{
    g_boot.flags = flags;
    logs[0] = 0;
    return kattempt_bind(&dev, START, SECTORS, ++boots);
}
static int boot(void) { return boot_flags(0); }

static struct kattempt_key key(const char *id, unsigned kind, uint16_t vendor, uint16_t device)
{
    struct kattempt_key k;
    CHECK(kattempt_key_make(&k, id, kind, vendor, device));
    return k;
}
static struct kattempt_key snd(void) { return key("es1371", KATTEMPT_PCI, 0x1274, 0x1371); }
static struct kattempt_key nic(void) { return key("rtl8139", KATTEMPT_PCI, 0x10ec, 0x8139); }
static struct kattempt_image on_disk(unsigned n, unsigned *reason)
{
    struct kattempt_image img; memset(&img, 0, sizeof(img));
    unsigned r = kattempt_decode(sector(n), &img);
    if (reason) *reason = r;
    return img;
}
static struct kattempt_status status_of(struct kattempt_key k)
{
    struct kattempt_status s; CHECK(!kattempt_status(&k, &s)); return s;
}
static bool begin(struct kattempt_key k) { return kattempt_begin(&k, KATTEMPT_CTX_DRIVERS_INIT) == 0; }
static void clear(struct kattempt_key k) { CHECK(!kattempt_clear(&k, false)); }

/* ---- codec -------------------------------------------------------------- */
static void test_codec(void)
{
    struct kattempt_image img; memset(&img, 0, sizeof(img));
    img.seq = 7; img.boot = 3; img.recovered = true; img.recovered_boot = 3; img.count = 2;
    img.e[0] = (struct kattempt_entry){ .key = snd(), .open = 1, .failures = 1, .exempt = 0, .phase = KATTEMPT_ARMED,
        .context = KATTEMPT_CTX_WORKER, .boot = 9 };
    img.e[1] = (struct kattempt_entry){ .key = key("pnp-sb16", KATTEMPT_ISAPNP, 0x0e8e, 0x1234), .phase = KATTEMPT_ACTIVATED,
        .context = KATTEMPT_CTX_DRIVERS_INIT, .failures = 2, .exempt = 1, .boot = 4 };
    uint8_t b[512];
    kattempt_encode(b, &img);
    /* The layout of the contract, byte by byte. */
    CHECK(!memcmp(b, "CKA1", 4) && b[4] == 1 && b[5] == 0 && b[6] == 2 && b[7] == 1);
    CHECK(bootstat_rd32(b + 8) == 7 && bootstat_rd32(b + 12) == 3 && bootstat_rd32(b + 16) == 3);
    CHECK(!memcmp(b + 32, "es1371", 7) && b[32 + 16] == 1 && b[32 + 17] == 1 && b[32 + 18] == 1 && b[32 + 19] == 0 &&
          b[32 + 20] == KATTEMPT_ARMED && b[32 + 21] == 2 && b[32 + 24] == 0x74 && b[32 + 25] == 0x12 &&
          b[32 + 26] == 0x71 && b[32 + 27] == 0x13 && bootstat_rd32(b + 32 + 28) == 9);
    CHECK(bootstat_rd32(b + 508) == ~bootstat_crc_update(~0u, b, 508));
    struct kattempt_image back; memset(&back, 0, sizeof(back));
    CHECK(kattempt_decode(b, &back) == 0);
    CHECK(back.seq == 7 && back.boot == 3 && back.recovered && back.recovered_boot == 3 && back.count == 2);
    CHECK(!memcmp(&back.e[0].key, &img.e[0].key, sizeof(back.e[0].key)) && back.e[0].open == 1 && back.e[0].failures == 1 &&
          back.e[0].context == 2 && back.e[1].phase == KATTEMPT_ACTIVATED && back.e[1].key.kind == KATTEMPT_ISAPNP);

    /* The reason order: magic, version, crc, field, duplicate. */
    uint8_t c[512];
    memcpy(c, b, 512); c[0] = 'X'; CHECK(kattempt_decode(c, &back) == KATTEMPT_R_MAGIC);
    memcpy(c, b, 512); c[4] = 2; CHECK(kattempt_decode(c, &back) == KATTEMPT_R_VERSION);
    memcpy(c, b, 512); c[100] ^= 1; CHECK(kattempt_decode(c, &back) == KATTEMPT_R_CRC);
    /* A magic failure outranks a version failure, a version failure a CRC failure. */
    memcpy(c, b, 512); c[0] = 'X'; c[4] = 2; CHECK(kattempt_decode(c, &back) == KATTEMPT_R_MAGIC);
    memcpy(c, b, 512); c[4] = 2; c[100] ^= 1; CHECK(kattempt_decode(c, &back) == KATTEMPT_R_VERSION);

    /* Field ranges (each with a valid CRC, so only the field check can refuse). */
    struct { const char *what; unsigned off; uint8_t value; } bad[] = {
        {"count 15", 6, 15}, {"flags bit 1", 7, 2}, {"reserved 20", 20, 1}, {"reserved 31", 31, 1},
        {"entry kind 0", 32 + 16, 0}, {"entry kind 3", 32 + 16, 3}, {"open 2", 32 + 17, 2}, {"failures 3", 32 + 18, 3},
        {"exempt 2", 32 + 19, 2}, {"phase 4", 32 + 20, 4}, {"context 0", 32 + 21, 0}, {"context 3", 32 + 21, 3},
        {"entry reserved 22", 32 + 22, 1}, {"entry reserved 23", 32 + 23, 1},
        {"id upper case", 32, 'E'}, {"id not NUL padded", 32 + 9, 'x'}, {"id empty", 32, 0},
        {"unused entry area", 32 + 3 * 32, 1}, {"tail 480", 480, 1}, {"tail 507", 507, 1},
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memcpy(c, b, 512); c[bad[i].off] = bad[i].value;
        bootstat_wr32(c + 508, ~bootstat_crc_update(~0u, c, 508));
        if (kattempt_decode(c, &back) != KATTEMPT_R_FIELD) { fprintf(stderr, "field case not refused: %s\n", bad[i].what); failures++; }
    }
    /* recovered_boot without the flag is foreign. */
    memcpy(c, b, 512); c[7] = 0; bootstat_wr32(c + 508, ~bootstat_crc_update(~0u, c, 508));
    CHECK(kattempt_decode(c, &back) == KATTEMPT_R_FIELD);
    /* Duplicate keys make a copy invalid. */
    struct kattempt_image dup = img; dup.e[1] = dup.e[0];
    kattempt_encode(c, &dup); CHECK(kattempt_decode(c, &back) == KATTEMPT_R_DUPLICATE);
    /* The same id with another device is another key. */
    dup.e[1] = dup.e[0]; dup.e[1].key.device++;
    kattempt_encode(c, &dup); CHECK(kattempt_decode(c, &back) == 0);
    /* Fourteen entries fit exactly. */
    struct kattempt_image full; memset(&full, 0, sizeof(full)); full.count = 14;
    for (unsigned i = 0; i < 14; i++)
        full.e[i] = (struct kattempt_entry){ .key = key("drv", KATTEMPT_PCI, 0x1000, (uint16_t)(0x2000 + i)),
            .phase = KATTEMPT_ARMED, .context = 1 };
    kattempt_encode(c, &full); CHECK(kattempt_decode(c, &back) == 0 && back.count == 14);
    /* Key grammar: 1..15 characters of [a-z0-9_-]. */
    struct kattempt_key k;
    CHECK(kattempt_key_make(&k, "a", KATTEMPT_PCI, 1, 2) && kattempt_key_make(&k, "abcdefghijklmno", KATTEMPT_PCI, 1, 2));
    CHECK(!kattempt_key_make(&k, "abcdefghijklmnop", KATTEMPT_PCI, 1, 2) && !kattempt_key_make(&k, "", KATTEMPT_PCI, 1, 2) &&
          !kattempt_key_make(&k, "Up", KATTEMPT_PCI, 1, 2) && !kattempt_key_make(&k, "a b", KATTEMPT_PCI, 1, 2) &&
          !kattempt_key_make(&k, "ok", 0, 1, 2) && !kattempt_key_make(&k, "ok", 3, 1, 2) && !kattempt_key_make(&k, NULL, KATTEMPT_PCI, 1, 2));
    PASS_LINE("codec: layout, CRC, reason order, 20 field cases, duplicate, 14 entries, key grammar PASS");
}

/* ---- binding ------------------------------------------------------------ */
static void test_binding(void)
{
    /* All-zero sectors on a CiukiOS volume: adopted empty, nothing written. */
    volume(true); boots = 0;
    CHECK(!boot() && kattempt_bound() && writes == 0 && logged("attempt_store bound entries=0"));
    struct kattempt_info info; kattempt_info(&info);
    CHECK(info.bound && !info.recovered && info.entries == 0 && info.seq == 0 && info.current == 2 && info.reason == 0);
    CHECK(!status_of(snd()).present);
    /* Without the black-box descriptor the store stays unbound, zero or not. */
    volume(false);
    CHECK(boot() == -FS_ENOENT && !kattempt_bound() && writes == 0);
    CHECK(kattempt_begin(&(struct kattempt_key){ .id = "es1371", .kind = 1 }, 1) == -ENOENT);
    volume(false); memset(sector(KATTEMPT_SECTOR_A), 0xA5, 512);
    CHECK(boot() == -FS_ENOENT && !kattempt_bound() && writes == 0 && sector(KATTEMPT_SECTOR_A)[0] == 0xA5);
    /* A foreign pattern on a volume without the descriptor is never overwritten, one valid copy or not. */
    volume(true); memset(sector(KATTEMPT_SECTOR_A), 0xA5, 512); memset(sector(KATTEMPT_SECTOR_B), 0x5A, 512);
    uint8_t keep[512]; memcpy(keep, sector(KATTEMPT_SECTOR_A), 512);
    memset(sector(BLACKBOX_DESCRIPTOR), 0, 512);
    CHECK(boot() == -FS_ENOENT && !kattempt_bound() && !memcmp(keep, sector(KATTEMPT_SECTOR_A), 512));
    /* A test-request boot never binds. */
    volume(true);
    CHECK(boot_flags(CBI_F_TEST_REQUEST) == -FS_EOPNOTSUPP && !kattempt_bound() && writes == 0);
    /* A volatile device (write cache on, no flush) is refused. */
    volume(true); struct blkdev vol = dev; vol.flush = NULL;
    g_boot.flags = 0;
    CHECK(kattempt_bind(&vol, START, SECTORS, 1) == -FS_EROFS && !kattempt_bound());
    /* A partition too small for sector 11. */
    CHECK(kattempt_bind(&dev, START, KATTEMPT_SECTOR_B, 1) == -FS_EINVAL && !kattempt_bound());
    /* A saturated sequence refuses the bind, as bootstat refuses a saturated boot counter. */
    volume(true);
    struct kattempt_image img; memset(&img, 0, sizeof(img)); img.seq = UINT32_MAX - 1;
    kattempt_encode(sector(KATTEMPT_SECTOR_A), &img);
    CHECK(boot() == -FS_EIO && !kattempt_bound());
    img.seq = UINT32_MAX - 2; kattempt_encode(sector(KATTEMPT_SECTOR_A), &img);
    CHECK(!boot() && kattempt_bound());
    /* ... and the write that would reach the saturated sequence is refused. */
    CHECK(kattempt_begin(&(struct kattempt_key){ .id = "x", .kind = 1 }, 1) == -EOVERFLOW);
    /* Bad contexts. */
    volume(true); CHECK(!boot());
    struct kattempt_key k = snd();
    CHECK(kattempt_begin(&k, 0) == -EINVAL && kattempt_begin(&k, 3) == -EINVAL && kattempt_begin(NULL, 1) == -EINVAL);
    PASS_LINE("binding: zero adopted only with the descriptor, foreign data untouched, test request, volatile device, small partition, saturated sequence PASS");
}

/* ---- writes ------------------------------------------------------------- */
static void test_alternation(void)
{
    volume(true); boots = 0; CHECK(!boot());
    struct kattempt_key a = snd(), b = nic();
    unsigned r;
    CHECK(begin(a) && writes == 1 && flushes == 1);
    struct kattempt_image d = on_disk(KATTEMPT_SECTOR_A, &r);
    CHECK(!r && d.seq == 1 && d.count == 1 && d.e[0].open && d.e[0].context == 1 && d.e[0].boot == boots && d.boot == boots);
    CHECK(sector(KATTEMPT_SECTOR_B)[0] == 0);   /* the other copy is untouched */
    clear(a);                                   /* no history: the entry disappears */
    d = on_disk(KATTEMPT_SECTOR_B, &r);
    CHECK(!r && d.seq == 2 && d.count == 0 && writes == 2);
    CHECK(begin(b));
    d = on_disk(KATTEMPT_SECTOR_A, &r);
    CHECK(!r && d.seq == 3 && d.count == 1 && !memcmp(d.e[0].key.id, "rtl8139", 8));
    struct kattempt_info info; kattempt_info(&info);
    CHECK(info.seq == 3 && info.current == 0 && info.entries == 1 && !info.dirty);
    /* A device that disables its write cache needs no flush. */
    dev.write_cache_state = BLKDEV_CACHE_DISABLED; flushes = 0;
    clear(b); CHECK(flushes == 0 && writes == 4);
    dev.write_cache_state = BLKDEV_CACHE_ENABLED;
    /* A failed write or flush leaves the previous state in memory. */
    fail_writes = 1; CHECK(kattempt_begin(&a, 1) == -FS_EIO && !status_of(a).present);
    fail_flushes = 1; CHECK(kattempt_begin(&a, 1) == -FS_EIO && !status_of(a).present);
    CHECK(begin(a) && status_of(a).open);
    /* Reading it back after a reboot sees the committed state. */
    CHECK(!boot());
    CHECK(status_of(a).present && status_of(a).open);
    PASS_LINE("alternation: copies alternate, sequence +1, flush per write, failed write or flush keeps the previous state PASS");
}

/* One write carries a CLEAR and the next BEGIN: N modules cost N+1 writes. */
static void test_combined_write(void)
{
    volume(true); boots = 0; CHECK(!boot());
    struct kattempt_key k[3] = { snd(), nic(), key("sb16", KATTEMPT_ISAPNP, 0x0e8e, 0x0001) };
    CHECK(begin(k[0]) && writes == 1);
    for (unsigned i = 1; i < 3; i++) {
        CHECK(!kattempt_clear(&k[i - 1], true));                 /* memory only */
        struct kattempt_info info; kattempt_info(&info);
        CHECK(info.dirty && writes == i);
        CHECK(begin(k[i]) && writes == i + 1);                   /* the BEGIN carries the CLEAR */
    }
    /* A power cut here: the last module is the only open entry. */
    struct kattempt_image top = on_disk(KATTEMPT_SECTOR_A, NULL), other = on_disk(KATTEMPT_SECTOR_B, NULL);
    if (other.seq > top.seq) top = other;
    CHECK(top.count == 1 && !memcmp(top.e[0].key.id, "sb16", 5) && top.e[0].open);
    CHECK(!kattempt_clear(&k[2], true) && writes == 3);
    CHECK(kattempt_flush() == 0 && writes == 4);                 /* N+1 */
    CHECK(kattempt_flush() == 0 && writes == 4);                 /* nothing dirty: no write */
    top = on_disk(KATTEMPT_SECTOR_A, NULL); other = on_disk(KATTEMPT_SECTOR_B, NULL);
    if (other.seq > top.seq) top = other;
    CHECK(top.count == 0 && top.seq == 4);
    /* A failed BEGIN keeps the deferred CLEAR pending; the service persists it. */
    CHECK(begin(k[0]) && !kattempt_clear(&k[0], true));
    fail_writes = 1; CHECK(kattempt_begin(&k[1], 1) == -FS_EIO);
    CHECK(!status_of(k[1]).present && !status_of(k[0]).open);
    unsigned before = writes;
    CHECK(kattempt_service() == 0 && writes == before + 1);
    PASS_LINE("combined: a deferred CLEAR rides on the next BEGIN (N modules, N+1 writes), flush is idempotent, a failed BEGIN keeps the CLEAR pending PASS");
}

/* A write cut at every byte of the non-current copy leaves the previous state. */
static void cut_scenario(unsigned scenario, int cut, const uint8_t *reference_sector, bool *new_state_seen)
{
    volume(true); boots = 0; CHECK(!boot());
    struct kattempt_key a = snd(), b = nic();
    CHECK(begin(a));                               /* seq 1 in sector 10 */
    unsigned target = KATTEMPT_SECTOR_B;
    if (scenario == 1) { CHECK(begin(b)); target = KATTEMPT_SECTOR_A; }   /* seq 2 in sector 11; the next write overwrites sector 10 */
    struct kattempt_key c = key("cs4232", KATTEMPT_PCI, 0x1013, 0x6003);
    cut_at = cut;
    CHECK(kattempt_begin(scenario == 1 ? &c : &b, 1) == -FS_EIO);
    CHECK(cut_at == -1);
    bool equals_new = reference_sector && !memcmp(sector(target), reference_sector, 512);
    bool was_zero = true;
    for (unsigned i = 0; i < 512; i++) if (sector(target)[i]) was_zero = false;
    /* Reboot: the bind sees the previous state, or the new one when the cut
     * reached every byte that differs. */
    CHECK(!boot());
    struct kattempt_info info; kattempt_info(&info);
    struct kattempt_key nk = scenario == 1 ? c : b;
    if (equals_new) {
        CHECK(status_of(nk).present && info.seq == (scenario == 1 ? 3u : 2u));
        *new_state_seen = true;
    } else {
        CHECK(!status_of(nk).present && info.seq == (scenario == 1 ? 2u : 1u));
        CHECK(status_of(a).present);
        if (scenario == 1) CHECK(status_of(b).present);
        /* A copy that is neither valid nor all zero is reported repaired. */
        bool torn_valid = !kattempt_decode(sector(target), &(struct kattempt_image){0});
        if (!was_zero && !torn_valid) CHECK(logged("attempt_store repaired copy="));
        /* The next write overwrites the damaged copy, and both are valid again. */
        CHECK(begin(nk));
        CHECK(!kattempt_decode(sector(KATTEMPT_SECTOR_A), &(struct kattempt_image){0}) &&
              !kattempt_decode(sector(KATTEMPT_SECTOR_B), &(struct kattempt_image){0}));
    }
}
static void test_cut_writes(void)
{
    for (unsigned scenario = 0; scenario < 2; scenario++) {
        /* The reference: what the full write puts in the target sector. */
        volume(true); boots = 0; CHECK(!boot());
        struct kattempt_key a = snd(), b = nic(), c = key("cs4232", KATTEMPT_PCI, 0x1013, 0x6003);
        CHECK(begin(a));
        if (scenario == 1) CHECK(begin(b));
        CHECK(begin(scenario == 1 ? c : b));
        uint8_t reference[512];
        memcpy(reference, sector(scenario == 1 ? KATTEMPT_SECTOR_A : KATTEMPT_SECTOR_B), 512);
        bool full_seen = false;
        for (int cut = 0; cut <= 512; cut++) cut_scenario(scenario, cut, reference, &full_seen);
        CHECK(full_seen);   /* the cut at 512 bytes is the whole write */
    }
    PASS_LINE("cuts: 2 x 513 cut points of the non-current copy (fresh and over an older valid copy) never lose the previous state PASS");
}

/* ---- recovery ----------------------------------------------------------- */
static void damage(uint8_t sec[512], unsigned reason)
{
    struct kattempt_image img; memset(&img, 0, sizeof(img));
    img.seq = 5; img.count = 2;
    img.e[0] = (struct kattempt_entry){ .key = snd(), .open = 1, .failures = 1, .exempt = 1, .phase = KATTEMPT_ARMED, .context = 1, .boot = 2 };
    img.e[1] = (struct kattempt_entry){ .key = nic(), .phase = KATTEMPT_ACTIVATED, .context = 2, .boot = 3 };
    switch (reason) {
    case KATTEMPT_R_MAGIC: memset(sec, 0xA5, 512); return;
    case KATTEMPT_R_VERSION: kattempt_encode(sec, &img); sec[4] = 2; return;
    case KATTEMPT_R_CRC: kattempt_encode(sec, &img); sec[40] ^= 0x10; return;
    case KATTEMPT_R_FIELD: kattempt_encode(sec, &img); sec[6] = 15; bootstat_wr32(sec + 508, ~bootstat_crc_update(~0u, sec, 508)); return;
    case KATTEMPT_R_DUPLICATE: img.e[1] = img.e[0]; kattempt_encode(sec, &img); return;
    }
}
static void test_one_damaged_copy(void)
{
    volume(true); boots = 0; CHECK(!boot());
    struct kattempt_key a = snd(), b = nic();
    CHECK(begin(a) && begin(b));                  /* A seq 1 (a), B seq 2 (a, b) */
    /* Sector 10 never written: all zero is no damage. */
    volume(true); boots = 0; CHECK(!boot()); CHECK(begin(a));
    CHECK(!boot() && !logged("repaired") && status_of(a).present);
    /* Each damage of the older copy: the newer one is used, the damage is reported and overwritten. */
    for (unsigned reason = KATTEMPT_R_MAGIC; reason <= KATTEMPT_R_DUPLICATE; reason++) {
        volume(true); boots = 0; CHECK(!boot());
        CHECK(begin(a) && begin(b));
        damage(sector(KATTEMPT_SECTOR_A), reason);
        CHECK(!boot() && kattempt_bound());
        CHECK(logged("attempt_store repaired copy=0") && !logged("recovered reason"));
        struct kattempt_info info; kattempt_info(&info);
        CHECK(!info.recovered && info.seq == 2 && info.current == 1 && info.entries == 2 && info.reason == 0);
        CHECK(status_of(a).present && status_of(b).present);
        CHECK(!kattempt_clear(&b, false));
        CHECK(!kattempt_decode(sector(KATTEMPT_SECTOR_A), &(struct kattempt_image){0}));   /* overwritten */
    }
    /* The newer copy damaged: the older one is the state. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a) && begin(b));
    damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    CHECK(!boot() && logged("repaired copy=1") && status_of(a).present && !status_of(b).present);
    PASS_LINE("repair: one damaged copy (5 damages) is skipped, reported and overwritten by the next write; a never-written copy is no damage PASS");
}
static void test_rebuild(void)
{
    static const char *const names[] = { "none", "magic", "version", "crc", "field", "duplicate" };
    for (unsigned reason = KATTEMPT_R_MAGIC; reason <= KATTEMPT_R_DUPLICATE; reason++) {
        volume(true); boots = 4;
        damage(sector(KATTEMPT_SECTOR_A), reason); damage(sector(KATTEMPT_SECTOR_B), reason);
        CHECK(!boot() && kattempt_bound());
        char want[64]; snprintf(want, sizeof(want), "attempt_store recovered reason=%s", names[reason]);
        CHECK(logged(want));
        struct kattempt_info info; kattempt_info(&info);
        CHECK(info.recovered && info.recovered_boot == boots && info.entries == 0 && info.reason == reason && info.current == 1);
        unsigned ra, rb;
        struct kattempt_image da = on_disk(KATTEMPT_SECTOR_A, &ra), db = on_disk(KATTEMPT_SECTOR_B, &rb);
        CHECK(!ra && !rb && da.recovered && db.recovered && da.recovered_boot == boots && db.recovered_boot == boots &&
              da.count == 0 && db.count == 0 && db.seq == da.seq + 1);   /* both copies, B current */
        CHECK(writes == 2 && flushes == 2);
        /* A later boot, with no completed boot between, keeps `recovered`; the reason is then an earlier boot's. */
        CHECK(!boot());
        kattempt_info(&info);
        CHECK(info.recovered && info.recovered_boot == boots - 1 && info.reason == KATTEMPT_R_EARLIER && !logged("recovered reason"));
    }
    /* One damaged copy and the other never written: no valid copy, rebuilt with the damaged one's reason. */
    volume(true); boots = 0; damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_CRC);
    CHECK(!boot() && logged("recovered reason=crc"));
    volume(true); boots = 0; damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_FIELD);
    CHECK(!boot() && logged("recovered reason=field"));
    /* Two different damages: the first copy's reason. */
    volume(true); boots = 0; damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_VERSION); damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    CHECK(!boot() && logged("recovered reason=version"));
    /* Without the descriptor a damaged record is foreign data: never rebuilt. */
    volume(false); boots = 0; damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_CRC); damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    CHECK(boot() == -FS_ENOENT && !kattempt_bound() && writes == 0);
    /* A failed rebuild leaves the store unbound (the asd=unavailable path), not half bound. */
    volume(true); boots = 0; damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_CRC); damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    fail_writes = 1; CHECK(boot() == -FS_EIO && !kattempt_bound());
    /* A cut between the two rebuild writes: copy A is the rebuilt record, B damaged: repaired, still recovered. */
    volume(true); boots = 0; damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_CRC); damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    CHECK(!boot()); memcpy(sector(KATTEMPT_SECTOR_B), "CKA1junk", 8);
    CHECK(!boot() && logged("repaired copy=1"));
    struct kattempt_info info; kattempt_info(&info);
    CHECK(info.recovered && info.seq == 1 && info.current == 0);
    PASS_LINE("rebuild: both copies damaged or foreign -> empty `recovered` record in both copies, every reason, reason of the first damaged copy, descriptor required PASS");
}

/* An absent key while recovered is a malformed DM8 record: one failure, the
 * exemption used, armed; a driver that hung before the damage keeps one more
 * try and is held if it hangs again. `recovered` clears at the first
 * completed boot. */
static void test_recovered_policy(void)
{
    struct kattempt_key a = snd(), b = nic();
    volume(true); boots = 0;
    damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_CRC); damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    CHECK(!boot());
    CHECK(!kattempt_held(&a));                          /* no history is no hold */
    CHECK(begin(a));
    struct kattempt_status s = status_of(a);
    CHECK(s.present && s.open && s.failures == 1 && s.exempt == 1 && s.phase == KATTEMPT_ARMED && !s.held);
    /* It hangs again: held (failures 2), and the load is refused. */
    CHECK(!boot());
    CHECK(kattempt_held(&a) && status_of(a).held && status_of(a).failures == 2 && status_of(a).phase == KATTEMPT_HELD);
    CHECK(kattempt_begin(&a, 1) == -EACCES && logged("attempt disabled key=es1371"));
    /* An earlier-boot rebuild is still recovered: the other key gets the same treatment. */
    CHECK(begin(b) && status_of(b).failures == 1 && status_of(b).exempt == 1);
    clear(b);                                           /* it completes: history ends at the next boot */
    CHECK(status_of(b).phase == KATTEMPT_ACTIVATED && !status_of(b).open);
    CHECK(!boot() && !kattempt_held(&b) && !status_of(b).present && logged("attempt history cleared key=rtl8139"));
    /* The first completed boot clears `recovered`; a key begun after it has a clean entry. */
    struct kattempt_info info; kattempt_info(&info);
    CHECK(info.recovered);
    kattempt_boot_complete();
    CHECK(kattempt_service() == 0);
    kattempt_info(&info);
    CHECK(!info.recovered && info.recovered_boot == 0 && !info.dirty && logged("recovered cleared"));
    struct kattempt_image d = on_disk(info.current, NULL);
    CHECK(!d.recovered && d.recovered_boot == 0);
    struct kattempt_key c = key("cs4232", KATTEMPT_PCI, 0x1013, 0x6003);
    CHECK(begin(c) && status_of(c).failures == 0 && status_of(c).exempt == 0);
    /* A completion with nothing recovered writes nothing. */
    clear(c); unsigned w = writes; kattempt_boot_complete(); CHECK(kattempt_service() == 0 && writes == w);
    PASS_LINE("recovered policy: absent key = malformed record (1 failure, exemption used, armed), held on the second hang, cleared by the first completed boot PASS");
}

/* ---- the DM8 policy vectors on this store -------------------------------- */
static void expect_state(struct kattempt_key k, bool present, unsigned f, unsigned e, unsigned phase, bool open, int line)
{
    struct kattempt_status s = status_of(k);
    if (s.present != present || (present && (s.failures != f || s.exempt != e || s.phase != phase || s.open != open))) {
        fprintf(stderr, "line %d: present=%d failures=%u exempt=%u phase=%u open=%u\n", line, s.present, s.failures, s.exempt, s.phase, s.open);
        failures++;
    }
}
#define STATE(k, ...) expect_state(k, __VA_ARGS__, __LINE__)

static void test_two_failures(void)
{
    volume(true); boots = 0; CHECK(!boot());
    struct kattempt_key a = snd();
    CHECK(!kattempt_held(&a));
    CHECK(begin(a));                                    /* the module hangs: no CLEAR */
    CHECK(!boot());
    CHECK(!kattempt_held(&a));                          /* failure 1: re-armed, the key tries again */
    STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
    CHECK(logged("attempt rearmed key=es1371 device=1274:1371 failures=1 limit=2"));
    CHECK(begin(a));                                    /* hangs again */
    CHECK(!boot());
    CHECK(kattempt_held(&a));                           /* failure 2: held */
    STATE(a, true, 2, 0, KATTEMPT_HELD, true);
    CHECK(logged("attempt disabled key=es1371 device=1274:1371 failures=2 limit=2"));
    CHECK(kattempt_begin(&a, 1) == -EACCES);
    unsigned w = writes;
    CHECK(!boot() && kattempt_held(&a) && writes == w);   /* held across boots, nothing written */
    CHECK(kattempt_held(&a) && writes == w);               /* once per boot */
    /* Held on its key only: another device of the same driver loads. */
    struct kattempt_key other = key("es1371", KATTEMPT_PCI, 0x1274, 0x5880);
    CHECK(!kattempt_held(&other) && begin(other));
    /* A user retry clears it. */
    CHECK(!kattempt_retry(&a));
    STATE(a, false, 0, 0, 0, false);
    CHECK(!kattempt_held(&a) && begin(a) && status_of(a).open && status_of(a).failures == 0);
    CHECK(logged("attempt retry key=es1371"));
    /* The retry of an absent key is a no-op. */
    struct kattempt_key none = nic(); w = writes;
    CHECK(!kattempt_retry(&none) && writes == w);
    PASS_LINE("vectors: a BEGUN key counts once per boot, two failures hold it (asd_skipped), a different device is independent, the retry clears it PASS");
}
static void test_exemption(void)
{
    struct kattempt_key a = snd();
    static const struct { const char *task; uint32_t ctx; bool unrelated; const char *why; } cases[] = {
        { "hl.exe#153", KATTEMPT_CTX_WORKER, true, "another task's panic" },
        { "kmod#7", KATTEMPT_CTX_DRIVERS_INIT, true, "kmod worker panic during a drivers_init attempt" },
        { "drivers_init#3", KATTEMPT_CTX_WORKER, true, "drivers_init panic during a kmod attempt" },
        { "kmod#7", KATTEMPT_CTX_WORKER, false, "the attempt's own worker" },
        { "kmodx#7", KATTEMPT_CTX_WORKER, true, "a prefix-only name is another task" },
        { "boot#0", KATTEMPT_CTX_WORKER, false, "the boot stack" },
        { "drivers_init#3", KATTEMPT_CTX_DRIVERS_INIT, false, "the attempt's own task" },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        unsigned before = failures;
        volume(true); boots = 0; CHECK(!boot());
        CHECK(kattempt_begin(&a, cases[i].ctx) == 0);
        snprintf(replay, sizeof(replay), PANIC_ON("%s"), cases[i].task);
        CHECK(!boot() && !kattempt_held(&a));
        if (cases[i].unrelated) { STATE(a, true, 0, 1, KATTEMPT_ARMED, false); CHECK(logged("reason=unrelated_panic")); }
        else STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
        if (failures != before) fprintf(stderr, "case: %s\n", cases[i].why);
    }
    /* An interrupt handler may run on any task's stack: IF clear, no critical section. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a));
    snprintf(replay, sizeof(replay), "%s", "[blackbox] x probe=panic event=DATA group=context task=hl.exe#1 if=0 state=1 crit=none holds=0\n"
        "[blackbox] x probe=panic event=PANIC vector=none reason=t\n");
    CHECK(!boot() && !kattempt_held(&a)); STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
    /* One exemption per run of failures: the next unrelated leftover counts. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); snprintf(replay, sizeof(replay), PANIC_ON("hl.exe#153"));
    CHECK(!boot() && !kattempt_held(&a)); STATE(a, true, 0, 1, KATTEMPT_ARMED, false);
    CHECK(begin(a)); CHECK(!boot() && !kattempt_held(&a)); STATE(a, true, 1, 1, KATTEMPT_ARMED, false);
    CHECK(begin(a)); CHECK(!boot() && kattempt_held(&a)); STATE(a, true, 2, 1, KATTEMPT_HELD, true);
    /* A panic record that is not the replay's last line proves nothing. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); snprintf(replay, sizeof(replay), PANIC_ON("hl.exe#153") "[blackbox] later line\n");
    CHECK(!boot() && !kattempt_held(&a)); STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
    PASS_LINE("exemption: unrelated panics (by the attempt context) are cleared without a count, once per run; own worker, boot stack, interrupt and cut records count PASS");
}
static void test_phases(void)
{
    struct kattempt_key a = snd();
    /* activated: a CLEAR after the re-arm ends the run of failures at the next boot without a leftover. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); CHECK(!boot()); CHECK(!kattempt_held(&a));       /* failure 1 */
    CHECK(begin(a)); clear(a);                                         /* a successful start */
    STATE(a, true, 1, 0, KATTEMPT_ACTIVATED, false);
    CHECK(!boot() && !kattempt_held(&a));
    STATE(a, false, 0, 0, 0, false); CHECK(logged("attempt history cleared key=es1371"));
    /* armed without a leftover: the BEGIN never ran (device absent, boot ended before it): the history stays. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); CHECK(!boot()); CHECK(!kattempt_held(&a));
    CHECK(!boot()); CHECK(!kattempt_held(&a));                        /* no BEGIN this boot */
    STATE(a, true, 1, 0, KATTEMPT_ARMED, false); CHECK(logged("attempt history kept"));
    CHECK(begin(a)); CHECK(!boot()); CHECK(kattempt_held(&a));        /* now the second failure holds it */
    /* A key begun and cleared by this boot is never a leftover. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); CHECK(!kattempt_held(&a)); STATE(a, true, 0, 0, KATTEMPT_ARMED, true);
    CHECK(kattempt_begin(&a, 1) == -EBUSY);                           /* already begun by this boot */
    clear(a); STATE(a, false, 0, 0, 0, false);
    /* A refusal after BEGIN clears the attempt: not a hang, not counted. */
    CHECK(begin(a)); clear(a); CHECK(!boot()); CHECK(!kattempt_held(&a)); STATE(a, false, 0, 0, 0, false);
    /* A cut re-arm: a COUNTED record is finished without a second count. */
    volume(true); boots = 0;
    struct kattempt_image img; memset(&img, 0, sizeof(img)); img.seq = 1; img.count = 1;
    img.e[0] = (struct kattempt_entry){ .key = a, .open = 1, .failures = 1, .exempt = 0, .phase = KATTEMPT_COUNTED, .context = 1, .boot = 1 };
    kattempt_encode(sector(KATTEMPT_SECTOR_A), &img);
    CHECK(!boot() && !kattempt_held(&a));
    STATE(a, true, 1, 0, KATTEMPT_ARMED, false); CHECK(logged("attempt rearm resumed"));
    /* A held record (the limit) stays held across a retry-less boot with its leftover. */
    volume(true); boots = 0;
    img.e[0].failures = 2; img.e[0].phase = KATTEMPT_HELD;
    kattempt_encode(sector(KATTEMPT_SECTOR_A), &img);
    CHECK(!boot() && kattempt_held(&a));
    /* Evaluation is once per boot: a second call counts nothing. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); CHECK(!boot()); unsigned w = writes;
    CHECK(!kattempt_held(&a) && !kattempt_held(&a)); STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
    CHECK(writes == w + 1);
    /* A failed evaluation fails closed and repeats. */
    volume(true); boots = 0; CHECK(!boot());
    CHECK(begin(a)); CHECK(!boot());
    fail_writes = 1; CHECK(kattempt_held(&a));
    bool held = false; CHECK(!kattempt_evaluate(&a, &held) && !held); STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
    /* An unbound store holds nothing and refuses nothing it cannot decide. */
    volume(false); CHECK(boot() == -FS_ENOENT); CHECK(!kattempt_held(&a) && kattempt_evaluate(&a, &held) == -ENOENT);
    CHECK(kattempt_clear(&a, false) == -ENOENT && kattempt_retry(&a) == -ENOENT && kattempt_flush() == 0 && kattempt_service() == 0);
    PASS_LINE("phases: activated ends the run, armed keeps it, a cut re-arm is finished once, held persists, evaluation once per boot, errors fail closed PASS");
}

/* ---- capacity ------------------------------------------------------------ */
static struct kattempt_key slot_key(unsigned i) { return key("drv", KATTEMPT_PCI, 0x1000, (uint16_t)(0x2000 + i)); }
static struct kattempt_entry slot_entry(unsigned i, bool open, unsigned phase, unsigned failures, uint32_t b)
{
    return (struct kattempt_entry){ .key = slot_key(i), .open = open, .failures = (uint8_t)failures, .phase = (uint8_t)phase,
        .context = 1, .boot = b };
}
static bool present_filter(const struct kattempt_key *k) { return k->device != 0x2000 + 3 && k->device != 0x2000 + 9; }
static void test_capacity(void)
{
    /* Fourteen open keys fill the store; the fifteenth is refused attempt_store_full. */
    volume(true); boots = 0; CHECK(!boot());
    for (unsigned i = 0; i < 14; i++) CHECK(begin(slot_key(i)));
    unsigned w = writes;
    CHECK(kattempt_begin(&(struct kattempt_key){ .id = "extra", .kind = 1, .vendor = 1, .device = 1 }, 1) == -ENOSPC);
    CHECK(logged("attempt_store full key=extra") && writes == w);
    struct kattempt_info info; kattempt_info(&info);
    CHECK(info.entries == 14);
    /* Eviction order (KM11): 1. the oldest entry that is neither open nor held. */
    volume(true); boots = 10;
    struct kattempt_image img; memset(&img, 0, sizeof(img)); img.seq = 1; img.count = 14;
    for (unsigned i = 0; i < 14; i++) img.e[i] = slot_entry(i, true, KATTEMPT_ARMED, 1, 5);          /* open, left over */
    img.e[3] = slot_entry(3, true, KATTEMPT_HELD, 2, 2);                                              /* held, boot 2 */
    img.e[9] = slot_entry(9, true, KATTEMPT_HELD, 2, 1);                                              /* held, boot 1 (older) */
    img.e[5] = slot_entry(5, false, KATTEMPT_ACTIVATED, 1, 7);                                        /* closed, boot 7 */
    img.e[6] = slot_entry(6, false, KATTEMPT_ARMED, 1, 4);                                            /* closed, boot 4: the oldest closed */
    img.e[8] = slot_entry(8, false, KATTEMPT_ARMED, 1, 4);                                            /* closed, boot 4 too: later in the record */
    kattempt_encode(sector(KATTEMPT_SECTOR_A), &img);
    CHECK(!boot());
    struct kattempt_key fresh1 = key("new1", KATTEMPT_PCI, 0x1111, 0x0001);
    CHECK(begin(fresh1));
    CHECK(!status_of(slot_key(6)).present && status_of(slot_key(8)).present && status_of(slot_key(5)).present && status_of(fresh1).open);
    struct kattempt_key fresh2 = key("new2", KATTEMPT_PCI, 0x1111, 0x0002);
    CHECK(begin(fresh2));
    CHECK(!status_of(slot_key(8)).present && status_of(slot_key(5)).present);   /* the tie goes to the first in the record */
    struct kattempt_key fresh3 = key("new3", KATTEMPT_PCI, 0x1111, 0x0003);
    CHECK(begin(fresh3));
    CHECK(!status_of(slot_key(5)).present);
    /* 2. otherwise the oldest held entry whose device is absent this boot; 3. otherwise full. */
    struct kattempt_key fresh4 = key("new4", KATTEMPT_PCI, 0x1111, 0x0004);
    CHECK(kattempt_begin(&fresh4, 1) == -ENOSPC);                     /* every entry open, or held for a present device */
    kattempt_set_presence(present_filter);
    CHECK(begin(fresh4));                                             /* devices 3 and 9 are absent; 9 is older */
    CHECK(!status_of(slot_key(9)).present && status_of(slot_key(3)).present && status_of(slot_key(3)).held);
    struct kattempt_key fresh5 = key("new5", KATTEMPT_PCI, 0x1111, 0x0005);
    CHECK(begin(fresh5));
    CHECK(!status_of(slot_key(3)).present);
    struct kattempt_key fresh6 = key("new6", KATTEMPT_PCI, 0x1111, 0x0006);
    CHECK(kattempt_begin(&fresh6, 1) == -ENOSPC);                     /* nothing else is evictable */
    /* The hook survives a re-bind. */
    CHECK(!boot());
    CHECK(kattempt_begin(&fresh6, 1) == -ENOSPC);
    kattempt_set_presence(NULL);
    /* A freed slot is reusable; a held entry stays until the user's retry. */
    struct kattempt_key s0 = slot_key(0);
    CHECK(!kattempt_retry(&s0) && begin(fresh6));
    PASS_LINE("capacity: 14 entries, eviction (oldest closed, ties by record order; then the oldest held absent device), attempt_store_full PASS");
}

/* ---- bootstat: binding, completion, no double count ---------------------- */
static uint8_t *cbs(void) { return sector(BOOTSTAT_SECTOR); }
static int bs_boot(void)
{
    /* The loader's step: a start that did not complete is a failed one. */
    struct bootstat_record r;
    uint32_t flags = 0;
    if (bootstat_decode(cbs(), &r)) {
        if (r.state) flags |= CBI_F_BOOT_FAILED;
        flags |= (uint32_t)((r.disabled | r.skipped) & 0x7f) << CBI_F_SKIP_SHIFT;
        cbs()[BOOTSTAT_OFF_STATE] = bootstat_loader_state(cbs(), false);
    }
    g_boot.flags = flags; logs[0] = 0;
    return bootstat_bind(&dev, START, SECTORS);
}
static void test_bootstat(void)
{
    struct kattempt_key a = snd(), n = nic();
    volume(true); bootstat_reset(); CHECK(!kattempt_bound());
    CHECK(!bs_boot() && bootstat_bound() && kattempt_bound() && logged("attempt_store bound"));
    /* A test-request boot binds neither. */
    volume(true); bootstat_reset();
    g_boot.flags = CBI_F_TEST_REQUEST; CHECK(bootstat_bind(&dev, START, SECTORS) == -FS_EOPNOTSUPP && !kattempt_bound());
    /* A failure inside module code is counted once, on its key, not on its class: the class
     * bracket is ended before BEGIN (KM11 "No double count"). */
    volume(true); bootstat_reset(); CHECK(!bs_boot());
    bootstat_begin(BOOTSTAT_SOUND); bootstat_end(BOOTSTAT_SOUND);   /* built-in work of the class is done */
    CHECK(begin(a));                                                  /* the module hangs inside init */
    CHECK(!bs_boot());
    struct bootstat_record r; CHECK(bootstat_decode(cbs(), &r));
    CHECK(r.failures == 1 && r.fail_count[BOOTSTAT_SOUND] == 0 && !r.skipped && !(r.blamed & (1u << BOOTSTAT_SOUND)));
    CHECK(!kattempt_held(&a)); STATE(a, true, 1, 0, KATTEMPT_ARMED, false);
    CHECK(begin(a));
    CHECK(!bs_boot()); CHECK(bootstat_decode(cbs(), &r) && r.fail_count[BOOTSTAT_SOUND] == 0 && !r.skipped);
    CHECK(kattempt_held(&a));                                         /* the key is held; the class is not skipped */
    CHECK(!bootstat_skip(BOOTSTAT_SOUND));
    /* The first completed boot clears `recovered` through bootstat_service. */
    volume(true); bootstat_reset();
    damage(sector(KATTEMPT_SECTOR_A), KATTEMPT_R_CRC); damage(sector(KATTEMPT_SECTOR_B), KATTEMPT_R_CRC);
    CHECK(!bs_boot()); struct kattempt_info info; kattempt_info(&info); CHECK(info.recovered);
    CHECK(begin(n)); clear(n);
    bootstat_presented(); CHECK(bootstat_service() == 0);
    kattempt_info(&info); CHECK(!info.recovered && !info.dirty);
    CHECK(on_disk(info.current, NULL).recovered == false);
    CHECK(!bs_boot() && kattempt_bound());
    kattempt_info(&info); CHECK(!info.recovered);
    /* A deferred CLEAR is persisted by the storage writer's turn. */
    CHECK(begin(a)); CHECK(!kattempt_clear(&a, true)); kattempt_info(&info); CHECK(info.dirty);
    CHECK(bootstat_service() == 0); kattempt_info(&info); CHECK(!info.dirty);
    PASS_LINE("bootstat: bound with CBS1, test request binds neither, a hang counts once on the key and not on the class, completion clears `recovered`, the writer persists a deferred CLEAR PASS");
}

int main(void)
{
    test_codec();
    test_binding();
    test_alternation();
    test_combined_write();
    test_cut_writes();
    test_one_damaged_copy();
    test_rebuild();
    test_recovered_policy();
    test_two_failures();
    test_exemption();
    test_phases();
    test_capacity();
    test_bootstat();
    if (failures) { fprintf(stderr, "kmod-attempt-store: %u FAILED\n", failures); return 1; }
    puts("kmod-attempt-store: PASS");
    return 0;
}
