/* G14 boot-status sector CBS1: the Windows 98 Wnbbotng.sts signature and the
 * Automatic Skip Driver agent's memory, kept in partition sector 9 of the
 * system volume (docs/design/startup-recovery.md section 2.1). The loader
 * reads it and changes only `state`; the kernel owns every other byte.
 * Pure helpers here are shared by the kernel and the host tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BOOTSTAT_H
#define CIUKI_BOOTSTAT_H

#include <stdbool.h>
#include <stdint.h>
/* Freestanding kernel and hosted tests alike: no <string.h> here. */
#define BOOTSTAT_MEMCMP __builtin_memcmp
#define BOOTSTAT_MEMCPY __builtin_memcpy
#define BOOTSTAT_MEMSET __builtin_memset

#define BOOTSTAT_SECTOR        9u      /* partition-relative; black box is 8 and 32-159 */
#define BOOTSTAT_VERSION       1u
#define BOOTSTAT_CLASSES       8u
#define BOOTSTAT_SKIP_AFTER    2u      /* "After two failed attempts to load, ASD disables" */

/* Driver classes: bit numbers of disabled/skipped/active and of boot flag
 * bits 24-31 (CBI_F_SKIP_SHIFT). */
enum bootstat_class {
    BOOTSTAT_DISPLAY = 0,   /* accelerated display driver probe */
    BOOTSTAT_SOUND = 1,
    BOOTSTAT_NETWORK = 2,
    BOOTSTAT_USB = 3,
    BOOTSTAT_PORTS = 4,     /* serial, parallel, floppy, game port */
    BOOTSTAT_POWER = 5,     /* APM, ACPI power owner, platform power driver */
    BOOTSTAT_STARTUP = 6,   /* startup programs (desktop) */
};
#define BOOTSTAT_CLASS_MASK    0x7Fu
/* fx-glacc round 2: classes whose Automatic Skip Driver count is kept per
 * device by their own agent, the one policy for them. Windows 98 ASD
 * "tracks device load failures by identifying the specific device(s)" and
 * disables that device after two failed attempts (Resource Kit chapter 27):
 * the display class's per-device record is DM8's
 * (drivers/video/attempt.c, accel-<id>-<vvvv>-<dddd>-asd.cfg), which also
 * takes the user's retry. A failed start still blames such a class (that
 * record reads `blamed`); bootstat_blame never counts or skips it, so a
 * second counter cannot disable it before the device's own policy does, nor
 * keep a retried device off. Deliberate exclusions (selective startup's
 * `disabled`, Step-by-step, safe mode) stay. */
#define BOOTSTAT_KEYED_CLASSES (1u << BOOTSTAT_DISPLAY)

/* request bits */
#define BOOTSTAT_REQ_SCANDISK  1u
#define BOOTSTAT_REQ_THOROUGH  2u
#define BOOTSTAT_REQ_MENU      4u
#define BOOTSTAT_REQ_MASK      7u

/* Byte offsets of the 512-byte record. */
#define BOOTSTAT_OFF_STATE     4u
#define BOOTSTAT_OFF_VERSION   5u
#define BOOTSTAT_OFF_DISABLED  6u
#define BOOTSTAT_OFF_SKIPPED   7u
#define BOOTSTAT_OFF_ACTIVE    8u
#define BOOTSTAT_OFF_REQUEST   9u
#define BOOTSTAT_OFF_FAILURES  10u
#define BOOTSTAT_OFF_BLAMED    11u
#define BOOTSTAT_OFF_COUNTS    12u
#define BOOTSTAT_OFF_BOOTS     20u
#define BOOTSTAT_OFF_COMPLETED 24u
#define BOOTSTAT_OFF_SKIPPED_AT 28u
/* fx-ota: the update agent's Last Known Good bytes (docs/design/ciukios-update.md
 * section 5). Byte 4, the loader's and outside the CRC, carries besides the
 * in-progress bit the failed starts of an ARMED version (bits 4-6) and the
 * loader's request for the rollback set (bit 7); the kernel owns byte 60
 * (ARMED/FALLBACK), the limit, the flags and the generation. */
#define BOOTSTAT_STATE_PROGRESS    0x01u
/* fx-ota M5: bits 1-3 count consecutive failed starts of a trial machine
 * (automatic restarts); at the cap the loader opens the Startup menu again. */
#define BOOTSTAT_STATE_RESTART_SHIFT 1u
#define BOOTSTAT_STATE_RESTART_MASK  0x0Eu
#define BOOTSTAT_TRIAL_RESTART_CAP   5u
#define BOOTSTAT_STATE_FAILS_SHIFT 4u
#define BOOTSTAT_STATE_FAILS_MASK  0x70u
#define BOOTSTAT_STATE_FALLBACK    0x80u
#define BOOTSTAT_STATE_VALID       0xFFu
#define BOOTSTAT_OFF_UPDATE_STATE  60u
#define BOOTSTAT_OFF_UPDATE_LIMIT  62u
#define BOOTSTAT_OFF_UPDATE_FLAGS  63u
#define BOOTSTAT_OFF_UPDATE_GEN    64u
#define BOOTSTAT_OFF_TAIL          68u
#define BOOTSTAT_OFF_CRC       508u

#define BOOTSTAT_UPDATE_NONE      0u  /* no unconfirmed update */
#define BOOTSTAT_UPDATE_ARMED     1u  /* a new version boots for the first time(s) */
#define BOOTSTAT_UPDATE_FALLBACK  2u  /* restore the rollback set at this start */
#define BOOTSTAT_UPDATE_DEFAULT_LIMIT 2u /* Windows 10 bootstatuspolicy: two failed starts */
#define BOOTSTAT_UPDATE_LIMIT_MAX 7u     /* three counter bits in the loader's byte */
#define BOOTSTAT_UPF_TRIAL        1u  /* trial configuration: no key waits, auto restart */
#define BOOTSTAT_UPF_ROLLBACK_SET 2u  /* C:\SYSTEM\ROLLBACK holds a previous version */

struct bootstat_record {
    uint8_t state, version, disabled, skipped, active, request, failures, blamed;
    uint8_t fail_count[BOOTSTAT_CLASSES];
    uint32_t boots, completed;
    uint32_t skipped_at[BOOTSTAT_CLASSES];
    uint8_t update_state, update_fails, update_limit, update_flags;
    uint32_t update_generation;
    uint8_t auto_restarts; /* trial: consecutive failed starts (byte 4 bits 1-3) */
};

static inline const char *bootstat_class_name(unsigned c)
{
    static const char *const names[BOOTSTAT_CLASSES] = {
        "display", "sound", "network", "usb", "ports", "power", "startup", "reserved" };
    return c < BOOTSTAT_CLASSES ? names[c] : "unknown";
}

static inline uint32_t bootstat_crc_update(uint32_t x, const uint8_t *b, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        x ^= b[i];
        for (unsigned j = 0; j < 8; j++) x = (x >> 1) ^ (0xedb88320u & -(x & 1));
    }
    return x;
}
/* zlib CRC-32 of bytes 0-3 and 5-507: byte 4 (state) is the loader's. */
static inline uint32_t bootstat_crc(const uint8_t b[512])
{
    uint32_t x = bootstat_crc_update(~0u, b, BOOTSTAT_OFF_STATE);
    x = bootstat_crc_update(x, b + BOOTSTAT_OFF_STATE + 1, BOOTSTAT_OFF_CRC - BOOTSTAT_OFF_STATE - 1);
    return ~x;
}
static inline uint32_t bootstat_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void bootstat_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline bool bootstat_blank(const uint8_t b[512])
{
    for (unsigned i = 0; i < 512; i++) if (b[i]) return false;
    return true;
}
/* Valid: magic, version, CRC, a 0/1 state, no reserved class bits and a
 * zero tail. Anything else is foreign data the kernel never overwrites. */
static inline bool bootstat_decode(const uint8_t b[512], struct bootstat_record *r)
{
    if (BOOTSTAT_MEMCMP(b, "CBS1", 4) || b[BOOTSTAT_OFF_VERSION] != BOOTSTAT_VERSION || (b[BOOTSTAT_OFF_STATE] & ~BOOTSTAT_STATE_VALID) ||
        bootstat_rd32(b + BOOTSTAT_OFF_CRC) != bootstat_crc(b) ||
        ((b[BOOTSTAT_OFF_DISABLED] | b[BOOTSTAT_OFF_SKIPPED] | b[BOOTSTAT_OFF_ACTIVE] | b[BOOTSTAT_OFF_BLAMED]) & ~BOOTSTAT_CLASS_MASK) ||
        (b[BOOTSTAT_OFF_REQUEST] & ~BOOTSTAT_REQ_MASK))
        return false;
    if (b[BOOTSTAT_OFF_UPDATE_STATE] > BOOTSTAT_UPDATE_FALLBACK || b[BOOTSTAT_OFF_UPDATE_STATE + 1] ||
        b[BOOTSTAT_OFF_UPDATE_LIMIT] > BOOTSTAT_UPDATE_LIMIT_MAX ||
        (b[BOOTSTAT_OFF_UPDATE_FLAGS] & ~(BOOTSTAT_UPF_TRIAL | BOOTSTAT_UPF_ROLLBACK_SET))) return false;
    for (unsigned i = BOOTSTAT_OFF_TAIL; i < BOOTSTAT_OFF_CRC; i++) if (b[i]) return false;
    r->state = b[BOOTSTAT_OFF_STATE] & BOOTSTAT_STATE_PROGRESS; r->version = b[BOOTSTAT_OFF_VERSION];
    r->disabled = b[BOOTSTAT_OFF_DISABLED]; r->skipped = b[BOOTSTAT_OFF_SKIPPED];
    r->active = b[BOOTSTAT_OFF_ACTIVE]; r->request = b[BOOTSTAT_OFF_REQUEST];
    r->failures = b[BOOTSTAT_OFF_FAILURES]; r->blamed = b[BOOTSTAT_OFF_BLAMED];
    BOOTSTAT_MEMCPY(r->fail_count, b + BOOTSTAT_OFF_COUNTS, BOOTSTAT_CLASSES);
    r->boots = bootstat_rd32(b + BOOTSTAT_OFF_BOOTS);
    r->completed = bootstat_rd32(b + BOOTSTAT_OFF_COMPLETED);
    for (unsigned i = 0; i < BOOTSTAT_CLASSES; i++) r->skipped_at[i] = bootstat_rd32(b + BOOTSTAT_OFF_SKIPPED_AT + 4 * i);
    r->update_state = (b[BOOTSTAT_OFF_STATE] & BOOTSTAT_STATE_FALLBACK) ? BOOTSTAT_UPDATE_FALLBACK : b[BOOTSTAT_OFF_UPDATE_STATE];
    r->update_fails = (uint8_t)((b[BOOTSTAT_OFF_STATE] & BOOTSTAT_STATE_FAILS_MASK) >> BOOTSTAT_STATE_FAILS_SHIFT);
    r->auto_restarts = (uint8_t)((b[BOOTSTAT_OFF_STATE] & BOOTSTAT_STATE_RESTART_MASK) >> BOOTSTAT_STATE_RESTART_SHIFT);
    r->update_limit = b[BOOTSTAT_OFF_UPDATE_LIMIT]; r->update_flags = b[BOOTSTAT_OFF_UPDATE_FLAGS];
    r->update_generation = bootstat_rd32(b + BOOTSTAT_OFF_UPDATE_GEN);
    return true;
}
static inline void bootstat_encode(uint8_t b[512], const struct bootstat_record *r)
{
    BOOTSTAT_MEMSET(b, 0, 512);
    BOOTSTAT_MEMCPY(b, "CBS1", 4);
    b[BOOTSTAT_OFF_STATE] = (uint8_t)((r->state ? BOOTSTAT_STATE_PROGRESS : 0) |
        ((r->auto_restarts > 7 ? 7 : r->auto_restarts) << BOOTSTAT_STATE_RESTART_SHIFT) |
        ((r->update_fails > BOOTSTAT_UPDATE_LIMIT_MAX ? BOOTSTAT_UPDATE_LIMIT_MAX : r->update_fails) << BOOTSTAT_STATE_FAILS_SHIFT) |
        (r->update_state == BOOTSTAT_UPDATE_FALLBACK ? BOOTSTAT_STATE_FALLBACK : 0));
    b[BOOTSTAT_OFF_VERSION] = BOOTSTAT_VERSION;
    b[BOOTSTAT_OFF_DISABLED] = r->disabled & BOOTSTAT_CLASS_MASK;
    b[BOOTSTAT_OFF_SKIPPED] = r->skipped & BOOTSTAT_CLASS_MASK;
    b[BOOTSTAT_OFF_ACTIVE] = r->active & BOOTSTAT_CLASS_MASK;
    b[BOOTSTAT_OFF_REQUEST] = r->request & BOOTSTAT_REQ_MASK;
    b[BOOTSTAT_OFF_FAILURES] = r->failures; b[BOOTSTAT_OFF_BLAMED] = r->blamed & BOOTSTAT_CLASS_MASK;
    BOOTSTAT_MEMCPY(b + BOOTSTAT_OFF_COUNTS, r->fail_count, BOOTSTAT_CLASSES);
    bootstat_wr32(b + BOOTSTAT_OFF_BOOTS, r->boots);
    bootstat_wr32(b + BOOTSTAT_OFF_COMPLETED, r->completed);
    for (unsigned i = 0; i < BOOTSTAT_CLASSES; i++) bootstat_wr32(b + BOOTSTAT_OFF_SKIPPED_AT + 4 * i, r->skipped_at[i]);
    b[BOOTSTAT_OFF_UPDATE_STATE] = r->update_state <= BOOTSTAT_UPDATE_FALLBACK ? r->update_state : 0;
    b[BOOTSTAT_OFF_UPDATE_LIMIT] = r->update_limit > BOOTSTAT_UPDATE_LIMIT_MAX ? BOOTSTAT_UPDATE_LIMIT_MAX : r->update_limit;
    b[BOOTSTAT_OFF_UPDATE_FLAGS] = r->update_flags & (BOOTSTAT_UPF_TRIAL | BOOTSTAT_UPF_ROLLBACK_SET);
    bootstat_wr32(b + BOOTSTAT_OFF_UPDATE_GEN, r->update_generation);
    bootstat_wr32(b + BOOTSTAT_OFF_CRC, bootstat_crc(b));
}
/* fx-ota: the loader's step at the start of a boot (docs/design/ciukios-update.md
 * section 5, startup.inc bootstat_read/bootstat_write): an ARMED version
 * whose previous start did not complete counts one failure in byte 4; at
 * the limit the loader also sets bit 7 and loads the rollback kernel. The
 * model of the loader's arithmetic, shared with the tests. */
static inline uint8_t bootstat_loader_state(const uint8_t b[512], bool fallback_key)
{
    uint8_t s = b[BOOTSTAT_OFF_STATE];
    if (s & BOOTSTAT_STATE_PROGRESS) {
        if (b[BOOTSTAT_OFF_UPDATE_STATE] == BOOTSTAT_UPDATE_ARMED) {
            if ((s & BOOTSTAT_STATE_FAILS_MASK) != BOOTSTAT_STATE_FAILS_MASK) s = (uint8_t)(s + (1u << BOOTSTAT_STATE_FAILS_SHIFT));
            if (((s & BOOTSTAT_STATE_FAILS_MASK) >> BOOTSTAT_STATE_FAILS_SHIFT) >= b[BOOTSTAT_OFF_UPDATE_LIMIT]) s |= BOOTSTAT_STATE_FALLBACK;
        }
        /* M5: a trial machine counts every failed start toward the menu cap */
        if ((b[BOOTSTAT_OFF_UPDATE_FLAGS] & BOOTSTAT_UPF_TRIAL) && (s & BOOTSTAT_STATE_RESTART_MASK) != BOOTSTAT_STATE_RESTART_MASK)
            s = (uint8_t)(s + (1u << BOOTSTAT_STATE_RESTART_SHIFT));
    }
    if (fallback_key) s |= BOOTSTAT_STATE_FALLBACK;
    return (uint8_t)(s | BOOTSTAT_STATE_PROGRESS);
}
/* M5: whether the loader opens the Startup menu for this failed trial start
 * (the count after this start reached the cap). */
static inline bool bootstat_loader_menu_cap(const uint8_t b[512])
{
    uint8_t s = bootstat_loader_state(b, false);
    return (b[BOOTSTAT_OFF_STATE] & BOOTSTAT_STATE_PROGRESS) && (b[BOOTSTAT_OFF_UPDATE_FLAGS] & BOOTSTAT_UPF_TRIAL) &&
        ((s & BOOTSTAT_STATE_RESTART_MASK) >> BOOTSTAT_STATE_RESTART_SHIFT) >= BOOTSTAT_TRIAL_RESTART_CAP;
}

/* The Automatic Skip Driver step at the start of a boot that follows a
 * failed one: blame the classes that were active, skip a class at its
 * second failure (a keyed class is blamed only: BOOTSTAT_KEYED_CLASSES).
 * Returns the classes newly skipped by this call. */
static inline uint8_t bootstat_blame(struct bootstat_record *r, bool previous_failed, uint32_t boot)
{
    uint8_t newly = 0;
    if (!previous_failed) { r->failures = 0; r->blamed = 0; r->active = 0; return 0; }
    if (r->failures < 255) r->failures++;
    r->blamed = r->active & BOOTSTAT_CLASS_MASK;
    for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++) {
        if (!(r->blamed & (1u << c)) || (BOOTSTAT_KEYED_CLASSES & (1u << c))) continue;
        if (r->fail_count[c] < 255) r->fail_count[c]++;
        if (r->fail_count[c] >= BOOTSTAT_SKIP_AFTER && !(r->skipped & (1u << c))) {
            r->skipped |= (uint8_t)(1u << c); r->skipped_at[c] = boot; newly |= (uint8_t)(1u << c);
        }
    }
    r->active = 0;
    return newly;
}
/* fx-glacc round 2: an automatic skip or count of a keyed class that an
 * older kernel recorded goes to the device's own record: the class forgets
 * it. Returns the keyed classes the record skipped. */
static inline uint8_t bootstat_hand_over(struct bootstat_record *r)
{
    uint8_t skipped = r->skipped & BOOTSTAT_KEYED_CLASSES;
    r->skipped &= (uint8_t)~BOOTSTAT_KEYED_CLASSES;
    for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++)
        if (BOOTSTAT_KEYED_CLASSES & (1u << c)) { r->fail_count[c] = 0; r->skipped_at[c] = 0; }
    return skipped;
}
/* A completed start: clean state, and the classes that finished this boot
 * (ran) forget their failure counts. */
static inline void bootstat_complete(struct bootstat_record *r, uint8_t ran)
{
    r->state = 0; r->active = 0; r->failures = 0; r->auto_restarts = 0;
    if (r->completed != UINT32_MAX) r->completed++;
    for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++) if (ran & (1u << c)) r->fail_count[c] = 0;
}

/* Kernel module (core/bootstat.c). Every call is a no-op until bound. */
struct blkdev;
struct ciuki_recovery_status;
int bootstat_bind(struct blkdev *, uint64_t start, uint64_t count);
void bootstat_reset(void);
bool bootstat_bound(void);
bool bootstat_skip(enum bootstat_class);      /* this start's flag bits 24-31 */
void bootstat_begin(enum bootstat_class);     /* writes the record */
void bootstat_end(enum bootstat_class);       /* memory only */
void bootstat_presented(void);                /* first full desktop frame */
int bootstat_service(void);                   /* storage writer: persist completion */
int bootstat_flush(void);                     /* persist pending ends now (task context; keyed BEGIN) */
void bootstat_status(struct ciuki_recovery_status *);
int bootstat_configure(uint8_t disabled, uint8_t request);
int bootstat_enable(uint8_t classes);
int bootstat_schedule_scan(bool thorough);
/* fx-ota (update_boot.c): the update bytes of the record. */
void bootstat_update_get(struct bootstat_record *out);
/* Arm an update: ARMED, fails 0, limit, ROLLBACK_SET set; generation+1 only
 * when `complete`. complete=false before the apply keeps this start "in
 * progress" so a death inside the apply is counted (H1); complete=true after
 * the apply marks the apply boot done (not a failure of the new version),
 * written and flushed before the caller reboots. */
int bootstat_update_arm(uint8_t limit, bool rollback_set, bool complete);
/* NONE (confirmed, or restored); keeps/clears the ROLLBACK_SET flag. */
int bootstat_update_settle(bool rollback_set);
/* Ask for the previous version at the next start (the menu's 0 from software). */
int bootstat_update_request_fallback(void);
/* The trial flag the loader reads (no key waits); written only when it changes. */
int bootstat_update_set_trial(bool trial);
/* fx-ota: with update_confirm=manual the start completes only when
 * ciuki-update confirm runs; until then the desktop frame does not settle it. */
void bootstat_hold_completion(bool hold);
bool bootstat_presented_frame(void);
/* fx-ota L2: an orderly shutdown of a held (unconfirmed) start ends it
 * cleanly (state 0, still ARMED) so the loader counts only unclean ends. */
void bootstat_clean_shutdown(void);
#endif
