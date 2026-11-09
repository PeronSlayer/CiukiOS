/* fx-ota: the update agent's boot step (docs/design/ciukios-update.md 4-6):
 * after the system volume is mounted and before any system file is opened
 * (core/init.c, right after storage_init), the running kernel reads the
 * trial settings, then either restores the rollback set (the loader asked
 * for the previous version) or applies the staged package and restarts, the
 * way Windows 98's WININIT.EXE performs WININIT.INI's pending operations
 * before the rest of the system loads. It prints the one boot-log record
 * "[update] identity=... base=... applied=... rollback=...".
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/bootstat.h>
#include <ciuki/boot_info.h>
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/reboot.h>
#include <ciuki/task.h>
#include "vfs.h"

extern struct ciuki_boot_info g_boot;
/* fx-ota netlog lane (wt/beta-img34, ciuki/netlog.h): the streamed records
 * reach the collector before the apply boot restarts. Weak: this worktree
 * has no netlog; the integrated tree binds it. */
extern int netlog_flush(uint32_t timeout_ms) __attribute__((weak));
#define UPDATE_NETLOG_FLUSH_MS 1000u /* NETLOG_FLUSH_MS */
#define UPDATE_SYNC_ATTEMPTS 3u
#define UPDATE_SYNC_RETRY_MS 500u
/* fatal.c (trial configuration): restart this many seconds after a fatal
 * screen instead of waiting for a key; 0 keeps the Windows 98 behaviour. */
uint32_t fatal_restart_seconds;

static struct update_trial trial;
static bool trial_loaded, watchdog_hold; /* M5: no watchdog while applying or restoring */
static char identity[UPDATE_HEX] = "none", base[UPDATE_HEX] = "unknown";
static char applied[72] = "none", rollback[40] = "none";

const struct update_trial *update_trial_settings(void) { return trial_loaded ? &trial : 0; }

static void copy(char *out, size_t cap, const char *s)
{
    size_t n = 0;
    while (s[n] && n + 1 < cap) { out[n] = s[n]; n++; }
    out[n] = 0;
}
static int read_trial(struct vfs_table *t)
{
    update_trial_defaults(&trial);
    int fd = vfs_open(t, "C:" UPDATE_TRIAL_CFG, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd;
    char *text = fs_contig_alloc(2048); size_t n = 0;
    if (!text) { (void)vfs_close(t, fd); return -FS_ENOMEM; }
    int e = vfs_read(t, fd, text, 2047, &n);
    (void)vfs_close(t, fd);
    if (!e && !update_trial_parse(text, n, &trial)) { update_trial_defaults(&trial); e = -FS_EINVAL; }
    fs_contig_free(text, 2048);
    return e;
}
/* The system volume's write session may open after the integrity gate on a
 * large disk; the apply waits a bounded time for it (the writer task). */
static bool wait_writable(struct storage *s)
{
    for (unsigned waited = 0; waited < 60000; waited += 100) {
        if (s->volumes[2].present && !s->volumes[2].error && !s->volumes[2].fat.readonly) return true;
        if (s->volumes[2].error || s->writer_error) return false;
        task_sleep_ms(100);
    }
    return false;
}
static void leave(struct vfs_table *t) { vfs_table_destroy(t); fs_contig_free(t, sizeof(*t)); }
static void record(void)
{
    /* One log record (<= 254 bytes): identity and base in full, the applied
     * target by its first 16 hex digits (the apply record names it in full). */
    char short_applied[20]; copy(short_applied, sizeof(short_applied), applied);
    if (update_slen(applied) > 19) { __builtin_memcpy(short_applied, applied, 16); short_applied[16] = 0; }
    klog("[update] identity=%s base=%s applied=%s rollback=%s", identity, base, short_applied, rollback);
}
void update_boot_service(void)
{
    struct storage *s = storage_get();
    /* L1: a probe, Setup or Safe mode without disks cannot touch the volume
     * or the boot status; a FALLBACK request (byte 4 bit 7) then stays, and
     * the next ordinary start restores the set; logged for the evidence. */
    if (!s || !s->ready || s->stopped || s->setup_mode || (g_boot.flags & CBI_F_TEST_REQUEST) ||
        (g_boot.flags & (CBI_F_SAFE_MODE | CBI_F_SAFE_STORAGE)) == CBI_F_SAFE_MODE) {
        struct bootstat_record r; bootstat_update_get(&r);
        klog("[update] skipped (probe, Setup or no disks) update_state=%u pending=unknown", r.update_state);
        return;
    }
    struct vfs_table *tp = s->vfs.volumes[2] ? fs_contig_alloc(sizeof(*tp)) : 0;
    if (!tp || vfs_table_init(&s->vfs, tp, 2)) { if (tp) fs_contig_free(tp, sizeof(*tp)); record(); return; }
    struct vfs_table *t = tp; /* every exit below runs leave() */
    int e = read_trial(t);
    trial_loaded = e == 0;
    if (e && e != -FS_ENOENT) klog("[update] trial.cfg invalid error=%d; defaults", e);
    fatal_restart_seconds = trial.trial ? trial.fatal_restart_seconds : 0;
    (void)bootstat_update_set_trial(trial.trial);
    struct bootstat_record r; bootstat_update_get(&r);
    struct update_status st;
    if (!update_status(t, 2, &st)) { copy(identity, sizeof(identity), st.identity); copy(base, sizeof(base), st.base); }
    if (st.rollback_set) copy(rollback, sizeof(rollback), r.update_state == BOOTSTAT_UPDATE_ARMED ? "armed" : "present");
    struct update_result out;
    if (r.update_state == BOOTSTAT_UPDATE_FALLBACK) {
        if (!wait_writable(s)) { copy(rollback, sizeof(rollback), "deferred-readonly"); record(); leave(t); return; }
        watchdog_hold = true;
        e = update_boot_rollback(t, 2, &out);
        watchdog_hold = false;
        klog("[update] rollback result=%d files=%u restored=%u skipped=%u version=%s", e, out.files, out.applied, out.skipped, out.version);
        if (!e || e == -FS_ENOENT) {
            (void)bootstat_update_settle(false);
            copy(rollback, sizeof(rollback), e ? "none" : "restored");
            (void)update_identity(t, 2, identity);
        } else copy(rollback, sizeof(rollback), "failed");
        record();
        leave(t);
        return;
    }
    if (st.pending) {
        if (!wait_writable(s)) { copy(applied, sizeof(applied), "deferred-readonly"); record(); leave(t); return; }
        /* H1: arm first with this start still "in progress": a death inside
         * the apply is counted by the loader, which loads the rollback kernel
         * at the limit; that kernel restores the set (FALLBACK) and cancels. */
        int armed = bootstat_update_arm(trial.fallback_boots, true, false);
        if (armed) klog("[update] boot status unavailable error=%d: no automatic fallback for this update", armed);
        watchdog_hold = true;
        e = update_boot_apply(t, 2, &out);
        watchdog_hold = false;
        klog("[update] apply result=%d files=%u changed=%u skipped=%u kernel=%u rolled_back=%u version=%s target=%s",
             e, out.files, out.applied, out.skipped, out.kernel_changed, out.rolled_back, out.version, out.target);
        if (e) {
            /* H2: update_boot_apply restored the set and cancelled the package
             * (rolled_back), or there was nothing to apply; either way this
             * start continues on a consistent file set, unarmed. */
            copy(applied, sizeof(applied), e == -FS_ENOENT ? "none" : "failed");
            copy(rollback, sizeof(rollback), e == -FS_ENOENT ? rollback : out.rolled_back ? "restored" : "failed");
            (void)bootstat_update_settle(false);
            (void)update_identity(t, 2, identity);
            record();
            leave(t);
            return;
        }
        (void)update_identity(t, 2, identity);
        copy(applied, sizeof(applied), out.target);
        if (!update_status(t, 2, &st)) copy(base, sizeof(base), st.base);
        copy(rollback, sizeof(rollback), "armed");
        record();
        leave(t);
        /* The new files are on disk, the old kernel is in memory: restart
         * (this arm completes the apply boot: not a failure of the new version). */
        (void)bootstat_update_arm(trial.fallback_boots, true, true);
        /* fx-reboot-busy: no program runs yet; a refusal here is a kernel
         * holder (the boot log's drain, a writer batch), named by its
         * "[storage] shutdown busy" record: retry within a bound before the
         * restart instead of restarting on the first refusal. */
        int sync = storage_sync();
        unsigned attempts = 1;
        while (sync == -FS_EBUSY && attempts < UPDATE_SYNC_ATTEMPTS) {
            task_sleep_ms(UPDATE_SYNC_RETRY_MS);
            sync = storage_sync(); attempts++;
        }
        klog("[update] restarting after apply sync=%d attempts=%u", sync, attempts);
        if (netlog_flush) (void)netlog_flush(UPDATE_NETLOG_FLUSH_MS);
        kernel_reboot();
    }
    /* update_confirm=manual: the start completes only when ciuki-update
     * confirm runs (the lead's deploy script, over SSH), never on the frame. */
    if (r.update_state == BOOTSTAT_UPDATE_ARMED && trial.confirm_manual) bootstat_hold_completion(true);
    record();
    leave(t);
}
/* Storage writer, once a second (bootstat_service): the trial boot watchdog.
 * A start that has not presented the desktop within the limit dies here;
 * the fatal screen restarts it (fatal_restart_seconds) and the loader counts
 * the failure toward the automatic fallback. */
void update_watchdog_poll(void)
{
    if (!trial.trial || !trial.boot_watchdog_seconds || bootstat_presented_frame() || watchdog_hold) return;
    /* M5: interactive or long-running starts are exempt: probes, self-test,
     * hardware check, Safe mode, command prompt, step-by-step, a shown menu
     * and a start that runs ScanDisk first. */
    if (g_boot.flags & (CBI_F_TEST_REQUEST | CBI_F_SELF_TEST | CBI_F_HW_CHECK | CBI_F_SAFE_MODE | CBI_F_CMD_ONLY |
                        CBI_F_STEP | CBI_F_MENU_SHOWN | CBI_F_SCANDISK)) return;
    if (fs_now_ms() > trial.boot_watchdog_seconds * 1000u)
        panic("boot watchdog: no desktop frame within %u s (trial.cfg boot_watchdog_seconds)", trial.boot_watchdog_seconds);
}
