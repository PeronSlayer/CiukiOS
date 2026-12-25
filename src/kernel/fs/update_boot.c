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
#include <ciuki/system_settings.h>
#include <ciuki/splash.h>
#include <ciuki/abi.h>
#include <ciuki/bootstat.h>
#include <ciuki/boot_info.h>
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/reboot.h>
#include <ciuki/task.h>
#include "vfs.h"
#include "native_executor.h"
#include "owner_system.h"
#pragma weak nl_exec_request_write
#pragma weak native_layout_active
#pragma weak owner_system_state
#pragma weak owner_system_generations
#pragma weak owner_system_volume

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
static bool watchdog_off;                 /* fx-layout-exec: this start ran the layout executor */
void update_watchdog_suspend(void) { watchdog_off = true; }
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
    char path[64];
    if (!system_settings_path(path, sizeof(path), "C:", UPDATE_TRIAL_LEAF)) return -FS_EINVAL;
    int fd = vfs_open(t, path, VFS_READ, VFS_DENY_WRITE, 0);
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
/* ---- fx-layout-exec: the migration trigger ----
 * The applied package carries capability=layout-migration=nlm1 and the
 * volume is still layout 0. Once this version is confirmed (the desktop's
 * first frame, or ciuki-update confirm) the agent seals the request the
 * executor runs at the next start: the volume identity, the committed
 * ACCOUNT and OWNER generations and this version's identity. It is sealed
 * again when an account change moves a generation, so the next start never
 * finds a request for another account state. A refused or undone migration
 * (MIGRATE.BAD) is not asked again until another update is applied. */
static uint8_t migration_identity[32];
static bool file_present(struct vfs_table *t, const char *path)
{ struct fat_entry e; return vfs_stat(t, path, &e) == 0; }
static void migration_watch(void *arg)
{
    (void)arg;
    struct storage *s = storage_get();
    struct vfs_table *t = fs_contig_alloc(sizeof(*t));
    if (!t || vfs_table_init(&s->vfs, t, 2)) { if (t) fs_contig_free(t, sizeof(*t)); task_exit(0); }
    struct nl_exec_request sealed = { 0 };
    for (;;) {
        task_sleep_ms(5000);
        struct bootstat_record r; bootstat_update_get(&r);
        if (r.update_state == BOOTSTAT_UPDATE_FALLBACK || s->stopped) break;
        if (r.update_state != BOOTSTAT_UPDATE_NONE) continue;            /* not confirmed yet */
        if (file_present(t, "C:" NL_EXEC_BAD)) break;
        struct nl_exec_request q = { .action = NL_EXEC_MIGRATE };
        q.volume = owner_system_volume ? owner_system_volume() : 0;
        if (!q.volume) continue;                                          /* OWNER has not bound the volume yet */
        q.generations = owner_system_generations && !owner_system_generations(&q.accounts, &q.owners);
        if (!q.generations && owner_system_state && owner_system_state() != OWNER_SYSTEM_UNPROVISIONED) continue;
        __builtin_memcpy(q.update, migration_identity, 32);
        if (sealed.action && q.volume == sealed.volume && q.accounts == sealed.accounts && q.owners == sealed.owners &&
            q.generations == sealed.generations && file_present(t, "C:" NL_EXEC_REQUEST)) continue;
        int e = nl_exec_request_write(t, 2, &q);
        klog("[update] layout migration request sealed result=%d accounts=%llu owners=%llu: it runs at the next start",
             e, (unsigned long long)q.accounts, (unsigned long long)q.owners);
        if (!e) sealed = q;
    }
    vfs_table_destroy(t); fs_contig_free(t, sizeof(*t));
    task_exit(0);
}
static void migration_trigger(const struct update_status *st)
{
    if (!st->layout_migration || !nl_exec_request_write || (native_layout_active && native_layout_active())) return;
    if (update_unhex(st->identity, migration_identity, 32)) __builtin_memset(migration_identity, 0, 32);
    struct task *task = task_create_kernel("layout-request", migration_watch, 0, P_NORMAL);
    if (task) task_start(task);
    else klog("[update] layout migration request task unavailable");
}
/* fx-safedisc round 7: C:\WINDOWS\WIN.INI exists as on Windows 98. A
 * system updated from a version without it gets it at its next ordinary
 * start, from the default the update refreshes (update.c
 * update_seed_absent; never replaced). A task: the volume's write session
 * may open after this service on a large disk (wait_writable). */
static void seed_watch(void *arg)
{
    (void)arg;
    struct storage *s = storage_get();
    struct vfs_table *t = s && wait_writable(s) ? fs_contig_alloc(sizeof(*t)) : 0;
    if (!t || vfs_table_init(&s->vfs, t, 2)) {
        if (t) fs_contig_free(t, sizeof(*t));
        klog("[update] seed path=/WINDOWS/WIN.INI result=unwritable");
        task_exit(0);
    }
    int e = update_seed_absent(t, 2, "/WINDOWS/WIN.INI", "/System/Win32/WIN.INI");
    if (e != 1) klog("[update] seed path=/WINDOWS/WIN.INI result=%d", e);   /* 0: created */
    leave(t);
    task_exit(0);
}
static void seed_trigger(void)
{
    struct task *task = task_create_kernel("update-seed", seed_watch, 0, P_NORMAL);
    if (task) task_start(task);
    else klog("[update] seed task unavailable");
}
static void record(void)
{
    /* One log record (<= 254 bytes): identity and base in full, the applied
     * target by its first 16 hex digits (the apply record names it in full). */
    char short_applied[20]; copy(short_applied, sizeof(short_applied), applied);
    if (update_slen(applied) > 19) { __builtin_memcpy(short_applied, applied, 16); short_applied[16] = 0; }
    klog("[update] identity=%s base=%s applied=%s rollback=%s", identity, base, short_applied, rollback);
}
/* Re-enter only when this installing/recovering start changed the kernel
 * loaded by the loader. The original orderly flush/retry budget is shared. */
static void restart_after_update(const char *operation)
{
    int sync=storage_sync();unsigned attempts=1;
    while(sync==-FS_EBUSY && attempts<UPDATE_SYNC_ATTEMPTS) {
        task_sleep_ms(UPDATE_SYNC_RETRY_MS);sync=storage_sync();attempts++;
    }
    klog("[update] restarting after %s sync=%d attempts=%u",operation,sync,attempts);
    if(netlog_flush)(void)netlog_flush(UPDATE_NETLOG_FLUSH_MS);
    kernel_reboot();
}
static void update_boot_progress(unsigned phase,unsigned done,unsigned total)
{
    const char *text=phase==CIUKI_UPDATE_PHASE_COPY ? "Copying files" :
                     phase==CIUKI_UPDATE_PHASE_FINALIZE ? "Finalizing installation" : "Verifying package";
    uint32_t level=phase==CIUKI_UPDATE_PHASE_COPY ? 100u+(total ? (uint32_t)((uint64_t)done*800u/total) : 0) :
                   phase==CIUKI_UPDATE_PHASE_FINALIZE ? 950u : 0;
    console_splash_update(text,level);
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
    struct update_status st={0};
    if (!update_status(t, 2, &st)) { copy(identity, sizeof(identity), st.identity); copy(base, sizeof(base), st.base); }
    if (st.rollback_set) copy(rollback, sizeof(rollback), r.update_state == BOOTSTAT_UPDATE_ARMED ? "armed" : "present");
    struct update_result out;
    if (r.update_state == BOOTSTAT_UPDATE_FALLBACK || st.rollback_recovery) {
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
        bool reload=!e && st.rollback_recovery && r.update_state!=BOOTSTAT_UPDATE_FALLBACK && out.kernel_changed;
        record();
        leave(t);
        if(reload)restart_after_update("rollback");
        return;
    }
    if(st.recovering && !st.pending) {
        (void)update_cancel(t,2);
        (void)update_recovery_finish(t,2);
    }
    if (st.pending) {
        if (!wait_writable(s)) { copy(applied, sizeof(applied), "deferred-readonly"); record(); leave(t); return; }
        /* H1: arm first with this start still "in progress": a death inside
         * the apply is counted by the loader, which loads the rollback kernel
         * at the limit; that kernel restores the set (FALLBACK) and cancels. */
        int armed = bootstat_update_arm(trial.fallback_boots, true, false);
        if (armed) klog("[update] boot status unavailable error=%d: no automatic fallback for this update", armed);
        watchdog_hold = true;
        update_progress_observer=update_boot_progress;
        update_boot_progress(CIUKI_UPDATE_PHASE_VERIFY,0,1);
        e = update_boot_apply(t, 2, &out);
        update_progress_observer=0;
        console_splash_update(e ? "Installation failed" : "Installation complete",1000);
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
        (void)vfs_delete(t, "C:" NL_EXEC_BAD); /* another version: a refused layout migration may be asked again */
        copy(applied, sizeof(applied), out.target);
        if (!update_status(t, 2, &st)) copy(base, sizeof(base), st.base);
        copy(rollback, sizeof(rollback), "armed");
        record();
        bool needs_kernel_restart=out.kernel_changed;
        leave(t);
        if(!needs_kernel_restart) {
            (void)bootstat_update_arm(trial.fallback_boots,true,true);
            (void)bootstat_update_settle(true);
            klog("[update] applied without kernel reload; continuing this start");
            seed_trigger();
            return;
        }
        /* The new files are on disk, the old kernel is in memory: restart
         * (this arm completes the apply boot: not a failure of the new version). */
        (void)bootstat_update_arm(trial.fallback_boots, true, true);
        restart_after_update("apply");
    }
    /* update_confirm=manual: the start completes only when ciuki-update
     * confirm runs (the lead's deploy script, over SSH), never on the frame. */
    if (r.update_state == BOOTSTAT_UPDATE_ARMED && trial.confirm_manual) bootstat_hold_completion(true);
    record();
    leave(t);
    seed_trigger();
    migration_trigger(&st);
}
/* Storage writer, once a second (bootstat_service): the trial boot watchdog.
 * A start that has not presented the desktop within the limit dies here;
 * the fatal screen restarts it (fatal_restart_seconds) and the loader counts
 * the failure toward the automatic fallback. */
void update_watchdog_poll(void)
{
    if (!trial.trial || !trial.boot_watchdog_seconds || bootstat_presented_frame() || watchdog_hold || watchdog_off) return;
    /* M5: interactive or long-running starts are exempt: probes, self-test,
     * hardware check, Safe mode, command prompt, step-by-step, a shown menu
     * and a start that runs ScanDisk first. */
    if (g_boot.flags & (CBI_F_TEST_REQUEST | CBI_F_SELF_TEST | CBI_F_HW_CHECK | CBI_F_SAFE_MODE | CBI_F_CMD_ONLY |
                        CBI_F_STEP | CBI_F_MENU_SHOWN | CBI_F_SCANDISK)) return;
    if (fs_now_ms() > trial.boot_watchdog_seconds * 1000u)
        panic("boot watchdog: no desktop frame within %u s (trial.cfg boot_watchdog_seconds)", trial.boot_watchdog_seconds);
}
