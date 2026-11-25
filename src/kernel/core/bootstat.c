/* G14 boot status and the Automatic Skip Driver agent (CBS1, partition
 * sector 9; docs/design/startup-recovery.md section 2.1). The loader marks
 * every start "in progress"; this module blames the driver classes that
 * were activating when the previous start died, skips a class at its
 * second failure (Windows 98 ASD), records each activation before it runs
 * and marks the start complete once the desktop has presented a frame.
 * Raw sector I/O only, like the black box: no FAT, cache or allocation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/bootstat.h>
#include <ciuki/boot_info.h>
#include <ciuki/abi.h>
#include <ciuki/blackbox.h>
#include <ciuki/update.h>
#include "../fs/blkdev.h"

#ifdef FS_HOST
extern struct ciuki_boot_info g_boot;
#endif
extern void klog(const char *, ...) __attribute__((weak));
/* fx-kmod K1 (docs/design/kernel-modules.md KM11): the raw CKA1 attempt store
 * of audio and network modules binds on the same device and partition, under
 * the same conditions, right after this record, and follows its completion.
 * Weak: units that exercise this record alone link without core/keyed_attempt.c. */
struct blkdev;
int kattempt_bind(struct blkdev *, uint64_t start, uint64_t count, uint32_t boot) __attribute__((weak));
void kattempt_reset(void) __attribute__((weak));
void kattempt_boot_complete(void) __attribute__((weak));
int kattempt_service(void) __attribute__((weak));

_Static_assert(CIUKI_BOOT_SAFE_MODE == CBI_F_SAFE_MODE && CIUKI_BOOT_VERBOSE == CBI_F_VERBOSE &&
               CIUKI_BOOT_HW_CHECK == CBI_F_HW_CHECK && CIUKI_BOOT_FAILED == CBI_F_BOOT_FAILED &&
               CIUKI_BOOT_STEP == CBI_F_STEP && CIUKI_BOOT_CMD_ONLY == CBI_F_CMD_ONLY &&
               CIUKI_BOOT_SAFE_STORAGE == CBI_F_SAFE_STORAGE && CIUKI_BOOT_SCANDISK == CBI_F_SCANDISK &&
               CIUKI_BOOT_SCANDISK_SKIP == CBI_F_SCANDISK_SKIP && CIUKI_BOOT_MENU_SHOWN == CBI_F_MENU_SHOWN &&
               CIUKI_BOOT_SKIP_SHIFT == CBI_F_SKIP_SHIFT, "boot flags ABI mirror");
_Static_assert(CIUKI_RECOVERY_CLASS_MASK == BOOTSTAT_CLASS_MASK && CIUKI_RECOVERY_CLASSES == BOOTSTAT_CLASSES &&
               CIUKI_RECOVERY_SOUND == 1u << BOOTSTAT_SOUND && CIUKI_RECOVERY_STARTUP == 1u << BOOTSTAT_STARTUP &&
               CIUKI_RECOVERY_REQ_MENU == BOOTSTAT_REQ_MENU, "recovery classes ABI mirror");

static struct blkdev *device;
static uint64_t lba;
static struct bootstat_record rec;
static bool bound, presented, completed, dirty, hold;
static uint8_t ran, newly;
static fs_lock guard;

static int store(void)
{
    uint8_t b[512];
    fs_lock_take(&guard);
    bootstat_encode(b, &rec);
    dirty = false;
    fs_lock_drop(&guard);
    int e = device->write ? device->write(device, lba, 1, b) : -FS_EROFS;
    if (!e && device->write_cache_state != BLKDEV_CACHE_DISABLED)
        e = device->flush ? device->flush(device) : -FS_EROFS;
    if (e) {
        fs_lock_take(&guard); dirty = true; fs_lock_drop(&guard);
        if (klog) klog("[bootstat] write error=%d", e);
    }
    return e;
}

void bootstat_reset(void)
{
    device = 0; lba = 0; bound = presented = completed = dirty = hold = false; ran = newly = 0;
    memset(&rec, 0, sizeof(rec));
    if (kattempt_reset) kattempt_reset();
}

/* The boot partition, after the black box and before FAT. Refuses test
 * requests (probes own their disk evidence), foreign sector contents and a
 * device that cannot make the record durable. */
int bootstat_bind(struct blkdev *d, uint64_t start, uint64_t count)
{
    bootstat_reset();
    if (g_boot.flags & CBI_F_TEST_REQUEST) return -FS_EOPNOTSUPP;
    if (!d || d->sector_size != 512 || count <= BOOTSTAT_SECTOR || blkdev_range(d, start, 160)) return -FS_EINVAL;
    if (!blkdev_durable(d)) return -FS_EROFS;
    uint8_t b[512], desc[512];
    int e = d->read(d, start + BOOTSTAT_SECTOR, 1, b);
    if (e) return e;
    bool adopt = false;
    if (!bootstat_decode(b, &rec)) {
        /* Setup's formatter and earlier images leave sector 9 zero. Adopt it
         * only on a CiukiOS volume: the black-box descriptor proves it. */
        if (!bootstat_blank(b)) return -FS_ENOENT;
        if ((e = d->read(d, start + BLACKBOX_DESCRIPTOR, 1, desc))) return e;
        if (memcmp(desc, "CBB1", 4) || bootstat_rd32(desc + 8) != BLACKBOX_FIRST) return -FS_ENOENT;
        memset(&rec, 0, sizeof(rec));
        adopt = true;
    }
    /* A saturated counter cannot identify another boot. Keep recovery
     * unbound rather than publishing an identity reused across boots. */
    if (rec.boots >= UINT32_MAX-1) return -FS_EIO;
    fs_lock_init(&guard);
    device = d; lba = start + BOOTSTAT_SECTOR;
    bool failed = (g_boot.flags & CBI_F_BOOT_FAILED) != 0;
    if (rec.boots != UINT32_MAX) rec.boots++;
    uint8_t blamed_before = rec.active;
    /* fx-glacc round 2: the loader ORed the record's skips into this start's
     * flags. A keyed class's automatic skip (an older kernel's) is lifted for
     * this start too, unless a deliberate choice may have set the same bit:
     * selective startup (`disabled`) or a Step-by-step answer, which the
     * flags cannot tell apart from the loader's copy. */
    uint8_t keyed_count = 0;
    for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++)
        if (BOOTSTAT_KEYED_CLASSES & (1u << c)) keyed_count |= rec.fail_count[c] ? (uint8_t)(1u << c) : 0;
    uint8_t handed = bootstat_hand_over(&rec);
    if (!(g_boot.flags & CBI_F_STEP))
        g_boot.flags &= ~((uint32_t)(handed & (uint8_t)~rec.disabled) << CBI_F_SKIP_SHIFT);
    newly = bootstat_blame(&rec, failed, rec.boots);
    rec.state = 1;
    /* The scheduled check is this start's; the loader already turned the
     * request into CBI_F_SCANDISK. The Diagnostic startup request is once. */
    rec.request &= (uint8_t)~(BOOTSTAT_REQ_SCANDISK | BOOTSTAT_REQ_THOROUGH | BOOTSTAT_REQ_MENU);
    g_boot.flags |= (uint32_t)(rec.skipped | rec.disabled) << CBI_F_SKIP_SHIFT;
    e = store();
    if (e) return e;
    bound = true; /* VALID requires a durably committed increment. */
    if (kattempt_bind) {
        /* A refusal leaves the module attempts without their store: the
         * loader logs asd=unavailable (KM9 step 14). It never blocks this record. */
        int k = kattempt_bind(d, start, count, rec.boots);
        if (k && klog) klog("[kmod] attempt_store unavailable error=%d", k);
    }
    if (klog) {
        klog("[bootstat] bound adopt=%u previous_failed=%u failures=%u blamed=0x%x disabled=0x%x skipped=0x%x boot=%u",
             adopt, failed, rec.failures, blamed_before, rec.disabled, rec.skipped, rec.boots);
        for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++) if (newly & (1u << c))
            klog("[asd] skip class=%s failures=%u boot=%u", bootstat_class_name(c), rec.fail_count[c], rec.boots);
        for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++) if ((handed | keyed_count) & (1u << c))
            klog("[asd] class=%s handed to its device record skipped=%u this_start=%u boot=%u", bootstat_class_name(c),
                 (handed >> c) & 1u, (unsigned)((g_boot.flags >> (CBI_F_SKIP_SHIFT + c)) & 1u), rec.boots);
    }
    return 0;
}

bool bootstat_bound(void) { return bound; }
bool bootstat_skip(enum bootstat_class c)
{
    return (g_boot.flags >> CBI_F_SKIP_SHIFT) & (1u << c);
}
/* Before a class activation runs: the record names it on disk. */
void bootstat_begin(enum bootstat_class c)
{
    if (!bound) return;
    fs_lock_take(&guard);
    rec.active |= (uint8_t)(1u << c);
    rec.state = 1;
    fs_lock_drop(&guard);
    (void)store();
}
static void complete_locked(void)
{
    if (completed) return;
    bootstat_complete(&rec, ran);
    completed = true;
    dirty = true;
    if (kattempt_boot_complete) kattempt_boot_complete();   /* memory only; kattempt_service persists */
    if (klog) klog("[bootstat] start complete boot=%u completed=%u", rec.boots, rec.completed);
    /* fx-ota Last Known Good: the version that reached the desktop (or was
     * confirmed over SSH) is the known-good one; the rollback set stays
     * selectable from the Startup menu until the next update replaces it. */
    if (rec.update_state == BOOTSTAT_UPDATE_ARMED) {
        rec.update_state = BOOTSTAT_UPDATE_NONE; rec.update_fails = 0;
        if (klog) klog("[update] confirmed generation=%u boot=%u", rec.update_generation, rec.boots);
    }
}
/* Memory only, no I/O in the caller: the storage writer task (or the next
 * begin) persists it within one writer turn, so a later failure is not
 * blamed on a class that already finished. */
void bootstat_end(enum bootstat_class c)
{
    if (!bound) return;
    fs_lock_take(&guard);
    rec.active &= (uint8_t)~(1u << c);
    ran |= (uint8_t)(1u << c);
    dirty = true;
    if (completed) rec.state = rec.active ? 1 : 0;
    else if (presented && !rec.active) complete_locked();
    fs_lock_drop(&guard);
}
/* The desktop presented its first full frame (grants.c) or the hardware
 * check page is shown. Called on every frame: no I/O here. */
void bootstat_presented(void)
{
    if (!bound || presented) return;
    fs_lock_take(&guard);
    presented = true;
    if (!rec.active && !hold) complete_locked();
    fs_lock_drop(&guard);
}
bool bootstat_presented_frame(void) { return presented; }
/* fx-ota: update_confirm=manual keeps the start "in progress" past the first
 * frame; ciuki-update confirm releases it (and arms nothing else). */
void bootstat_hold_completion(bool h)
{
    if (!bound) return;
    fs_lock_take(&guard);
    hold = h;
    if (!hold && presented && !rec.active) complete_locked();
    fs_lock_drop(&guard);
}
/* fx-kmod K1: the module loader ends a class bracket (bootstat_end, memory
 * only) before a device-keyed BEGIN and needs it on disk before module code
 * runs, so that a hang inside the module is not also blamed on the class
 * (docs/design/kernel-modules.md KM11 "No double count"). Task context. */
int bootstat_flush(void)
{
    if (!bound) return 0;
    fs_lock_take(&guard);
    bool due = dirty;
    fs_lock_drop(&guard);
    return due ? store() : 0;
}
/* Storage writer task (P_DEVICE): persist ends and the completion. */
int bootstat_service(void)
{
    if (!bound) return 0;
    if (update_watchdog_poll) update_watchdog_poll();
    fs_lock_take(&guard);
    bool due = dirty;
    fs_lock_drop(&guard);
    int e = due ? store() : 0;
    if (kattempt_service) { int k = kattempt_service(); if (!e) e = k; }
    return e;
}

void bootstat_status(struct ciuki_recovery_status *out)
{
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_RECOVERY_VERSION;
    out->size = sizeof(*out);
    out->boot_flags = g_boot.flags;
    if (!bound) return;
    fs_lock_take(&guard);
    out->flags = CIUKI_RECOVERY_VALID | (completed ? CIUKI_RECOVERY_COMPLETE : 0);
    out->disabled = rec.disabled; out->skipped = rec.skipped; out->newly_skipped = newly;
    out->request = rec.request; out->failures = rec.failures; out->blamed = rec.blamed;
    out->active = rec.active;
    memcpy(out->fail_count, rec.fail_count, sizeof(out->fail_count));
    out->boots = rec.boots; out->completed = rec.completed;
    memcpy(out->skipped_at, rec.skipped_at, sizeof(out->skipped_at));
    fs_lock_drop(&guard);
}
/* System Configuration: selective startup and next-start requests. */
int bootstat_configure(uint8_t disabled, uint8_t request)
{
    if (!bound) return -FS_ENOENT;
    if ((disabled & ~BOOTSTAT_CLASS_MASK) || (request & ~BOOTSTAT_REQ_MASK)) return -FS_EINVAL;
    fs_lock_take(&guard);
    rec.disabled = disabled; rec.request = request;
    fs_lock_drop(&guard);
    if (klog) klog("[bootstat] configure disabled=0x%x request=0x%x", disabled, request);
    return store();
}
/* The ASD dialog's Enable: load the class again, forget its failures. */
int bootstat_enable(uint8_t classes)
{
    if (!bound) return -FS_ENOENT;
    if (classes & ~BOOTSTAT_CLASS_MASK) return -FS_EINVAL;
    fs_lock_take(&guard);
    rec.skipped &= (uint8_t)~classes;
    for (unsigned c = 0; c < BOOTSTAT_CLASSES; c++) if (classes & (1u << c)) { rec.fail_count[c] = 0; rec.skipped_at[c] = 0; }
    fs_lock_drop(&guard);
    if (klog) klog("[asd] enable classes=0x%x", classes);
    return store();
}
/* ScanDisk's Check Now on a volume in use: run at the next start. */
int bootstat_schedule_scan(bool thorough)
{
    if (!bound) return -FS_ENOENT;
    fs_lock_take(&guard);
    rec.request |= (uint8_t)(BOOTSTAT_REQ_SCANDISK | (thorough ? BOOTSTAT_REQ_THOROUGH : 0));
    fs_lock_drop(&guard);
    return store();
}

/* ---- fx-ota: the update agent's bytes (docs/design/ciukios-update.md 5) ---- */
void bootstat_update_get(struct bootstat_record *out)
{
    memset(out, 0, sizeof(*out));
    if (!bound) return;
    fs_lock_take(&guard);
    *out = rec;
    fs_lock_drop(&guard);
}
int bootstat_update_arm(uint8_t limit, bool rollback_set, bool complete)
{
    if (!bound) return -FS_ENOENT;
    fs_lock_take(&guard);
    rec.update_state = BOOTSTAT_UPDATE_ARMED; rec.update_fails = 0;
    rec.update_limit = limit ? limit : BOOTSTAT_UPDATE_DEFAULT_LIMIT;
    if (limit > BOOTSTAT_UPDATE_LIMIT_MAX) rec.update_limit = BOOTSTAT_UPDATE_LIMIT_MAX;
    if (rollback_set) rec.update_flags |= BOOTSTAT_UPF_ROLLBACK_SET; else rec.update_flags &= (uint8_t)~BOOTSTAT_UPF_ROLLBACK_SET;
    if (complete) {
        /* the apply boot ends here (the reboot follows): not a failure of
         * the new version, and not a restart to count */
        rec.state = 0; rec.active = 0; rec.auto_restarts = 0;
        if (rec.update_generation != UINT32_MAX) rec.update_generation++;
        completed = true;
    } else rec.state = 1; /* H1: a death inside the apply is a counted failure */
    fs_lock_drop(&guard);
    int e = store();
    if (klog) klog("[update] armed limit=%u generation=%u complete=%u result=%d", rec.update_limit, rec.update_generation, complete, e);
    return e;
}
void bootstat_clean_shutdown(void)
{
    if (!bound) return;
    /* fx-t34-reboot round 2 (T23 5dc4dfc5: the 13:41 restart's last durable
     * record is "shutdown stage=bootstat"): this runs after the storage stop,
     * so it never waits for the record's lock; a busy lock skips the mark. */
    if (!fs_lock_try_take(&guard)) { if (klog) klog("[update] clean shutdown mark skipped: record busy"); return; }
    bool due = !completed && hold && presented;
    if (due) { rec.state = 0; rec.active = 0; rec.auto_restarts = 0; dirty = false; }
    fs_lock_drop(&guard);
    if (due) { int e = store(); if (klog) klog("[update] clean shutdown of an unconfirmed start result=%d", e); }
}
int bootstat_update_settle(bool rollback_set)
{
    if (!bound) return -FS_ENOENT;
    fs_lock_take(&guard);
    rec.update_state = BOOTSTAT_UPDATE_NONE; rec.update_fails = 0;
    if (rollback_set) rec.update_flags |= BOOTSTAT_UPF_ROLLBACK_SET; else rec.update_flags &= (uint8_t)~BOOTSTAT_UPF_ROLLBACK_SET;
    fs_lock_drop(&guard);
    return store();
}
int bootstat_update_request_fallback(void)
{
    if (!bound) return -FS_ENOENT;
    fs_lock_take(&guard);
    bool set = rec.update_flags & BOOTSTAT_UPF_ROLLBACK_SET;
    if (set) rec.update_state = BOOTSTAT_UPDATE_FALLBACK;
    fs_lock_drop(&guard);
    return set ? store() : -FS_ENOENT;
}
int bootstat_update_set_trial(bool trial)
{
    if (!bound) return -FS_ENOENT;
    fs_lock_take(&guard);
    bool was = rec.update_flags & BOOTSTAT_UPF_TRIAL;
    if (trial) rec.update_flags |= BOOTSTAT_UPF_TRIAL; else rec.update_flags &= (uint8_t)~BOOTSTAT_UPF_TRIAL;
    fs_lock_drop(&guard);
    return was == trial ? 0 : store();
}
