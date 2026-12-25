/* F1 activation order: framebuffer, one input owner, then native ATA.
 * The copied loader flag is observed before the first driver call. An LFB
 * in safe mode is the required console, not an optional display takeover.
 * Firmware input failure permits one native attempt with normal lease checks.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/kmod.h>
#include <ciuki/files.h>
#include <ciuki/clock.h>
#include <ciuki/sntp.h>
#pragma weak sntp_service_start
#include <ciuki/init.h>
#include <ciuki/fbdev.h>
#include <ciuki/i8042.h>
#include <ciuki/ata.h>
#include <ciuki/biosvm.h>
#include <ciuki/registry.h>
#include <ciuki/storage.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#include <ciuki/task.h>
#pragma weak bootlog_snapshot
#pragma weak bootlog_sync
#pragma weak bootlog_set_diagnostic
#pragma weak blackbox_checkpoint
#pragma weak console_wake
#include <ciuki/system_settings.h>
#include <ciuki/audio.h>
#include <ciuki/net.h>
#include <ciuki/usb.h>
#include <ciuki/entropy.h>
#include <ciuki/splash.h>
#include <ciuki/smi.h>
#include <ciuki/hangdiag.h>
#pragma weak hangdiag_start
#include <ciuki/hungtask.h>
#pragma weak hungtask_start
#include <ciuki/com.h>
#include <ciuki/joystick.h>
#include <ciuki/joystick_settings.h>
extern void native_layout_boot(void) __attribute__((weak));
extern void display_panel_boot_sync(void) __attribute__((weak)); /* fx-panelbios */
extern void native_migrate_boot(void) __attribute__((weak));
#pragma weak joystick_storage_init
#pragma weak gameport_init
#pragma weak com_init
#include <ciuki/lpt.h>
#pragma weak lpt_init
#include <ciuki/firmware.h>
#pragma weak firmware_inventory_start
#include "../drivers/netlinux/native.h"
#pragma weak nlc_native_firmware_bind
#include "../drivers/floppy.h"
#pragma weak floppy_init
#include <ciuki/display_addin.h>
#pragma weak display_addin_boot   /* fx-integfix6 (DM12): 3D add-in boards, drivers/video/addin.c */
extern void apm_start(void) __attribute__((weak));
extern void fs_rtc_describe(char *, size_t) __attribute__((weak)); /* fx-e500in */
extern int power_platform_start(void) __attribute__((weak));
#pragma weak entropy_start
#pragma weak console_splash_phase
#pragma weak usb_init
#pragma weak audio_init
#pragma weak file_clock_snapshot /* fx-e500boot: harnesses that stub the clock start */
#pragma weak net_settings_load
extern void net_settings_load(struct vfs *);
#pragma weak net_init
extern void ndis_installed_start(void) __attribute__((weak));
int pccard_kernel_start(void) __attribute__((weak));
#pragma weak fbdev_accel_schedule
/* G14 (docs/design/startup-recovery.md 2.1-2.3): driver classes, the
 * Automatic Skip Driver record and safe mode with disks. */
#include <ciuki/bootstat.h>
#include <ciuki/update.h>
#include "../fs/shell_links.h"
#pragma weak shell_links_boot_service
#pragma weak bootstat_begin
#pragma weak bootstat_end

static struct drivers_state state;
static struct activation_entry activation_ledger[ACTIVATION_LEDGER_MAX];
static unsigned activation_count;
static bool boot_log_cancel(void *arg) { (void)arg; return false; }
static void boot_log_pause(void *arg) { (void)arg; task_sleep_ms(1); }
static void boot_log_checkpoint(void)
{
    if (!bootlog_sync || !bootlog_snapshot) return;
    /* The writer may have taken the pending activation from init. A
     * sync on an inactive sink returns immediately. Wait for activation
     * first, then flush a fixed watermark so new producers cannot extend
     * this boot checkpoint indefinitely. */
    uint64_t began=g_ticks;
    struct bootlog_stats log={0};
    for (unsigned turn=0;turn<BOOTLOG_SYNC_TIMEOUT_MS;turn++) {
        bootlog_snapshot(&log);
        if (log.active || log.error || g_ticks-began>=BOOTLOG_SYNC_TIMEOUT_MS) break;
        task_sleep_ms(1);
    }
    int e=log.error ? log.error : log.active ? bootlog_sync(boot_log_cancel,boot_log_pause,0) : -FS_EAGAIN;
    if (e) {
        klog("[init] early disk log checkpoint failed error=%d",e);
        if (console_wake) console_wake();
    }
}

/* f0-55: the boot splash bar follows these records (ciuki/splash.h). */
static void splash_report(enum splash_phase phase) { if (console_splash_phase) console_splash_phase(phase); }

void drivers_snapshot(struct drivers_state *out) { if (out) *out = state; }
/* fx-e500in: a loader platform match (CBI_F_INPUT_DETECTED) no longer
 * selects firmware input first. As Linux probes the 8042 directly when no
 * PnP node describes it (i8042-acpipnpio.h "Probing ports directly"), the
 * native driver runs first and the BIOS INT 15h C2/INT 16h path is used only
 * after the driver handed the controller back. FORCED and Safe mode keep the
 * firmware-first rule. */
bool drivers_input_firmware(void)
{
    if (state.initialized) return state.firmware;
    return !!(g_boot.flags & (CBI_F_INPUT_FORCED | CBI_F_SAFE_MODE));
}
bool drivers_input_native_first(void)
{
    if (state.initialized) return state.native_first;
    return (g_boot.flags & CBI_F_INPUT_DETECTED) &&
           !(g_boot.flags & (CBI_F_INPUT_FORCED | CBI_F_SAFE_MODE));
}
bool drivers_input_handback(void) { return state.input_handback; }
unsigned drivers_activation_count(void) { return activation_count; }
const struct activation_entry *drivers_activation_get(unsigned index)
{
    return index < activation_count ? &activation_ledger[index] : 0;
}

bool drivers_activation_ordered(void)
{
    if (!state.initialized || activation_count < 3 || state.flag_sequence != 1) return false;
    uint32_t seq = state.flag_sequence;
    uint64_t tick = 0;
    for (unsigned i = 0; i < activation_count; i++) {
        const struct activation_entry *e = &activation_ledger[i];
        if (e->seq <= seq || e->tick < tick || e->safe_flag_before != state.safe) return false;
        seq = e->seq;
        tick = e->tick;
    }
    return activation_ledger[0].seq == state.fb_sequence &&
           activation_ledger[1].seq == state.input_sequence &&
           activation_ledger[2].seq == state.ata_sequence;
}

static void activation_add(struct activation_entry entry)
{
    /* No allocation and no evidence sink at device activation time. */
    if (activation_count < ARRAY_SIZE(activation_ledger))
        activation_ledger[activation_count++] = entry;
    if (entry.kind == ACTIVATION_DEVICE)
        klog("[init] %s result=%s error=%d reason=%s activation_seq=%u tick=%llu safe_flag_before=%u",
             entry.device, entry.result, entry.error, entry.reason, entry.seq, entry.tick, entry.safe_flag_before);
    else
        klog("[storage] kind=%u disk=%u part=%u mode=%s error=%d writes=%llu qualified=%u reason=%s activation_seq=%u",
             entry.kind, entry.disk, entry.partition, entry.readonly ? "ro" : "rw", entry.error,
             entry.writes, entry.qualified, entry.reason, entry.seq);
    int phase = splash_storage_phase(entry.kind);
    if (phase >= 0) splash_report((enum splash_phase)phase);
}

void drivers_storage_add(struct activation_entry entry)
{
    entry.seq = activation_count + 2;
    entry.tick = g_ticks;
    entry.safe_flag_before = state.safe;
    activation_add(entry);
}

const struct activation_entry *drivers_mount_get(unsigned drive)
{
    for (unsigned i = 0; i < activation_count; i++)
        if (activation_ledger[i].kind == ACTIVATION_MOUNT && activation_ledger[i].drive == drive)
            return &activation_ledger[i];
    return 0;
}

/* G14: this start skips the class (selective startup, Step-by-step, ASD). */
static bool skipped(enum bootstat_class c)
{
    if (!((g_boot.flags >> CBI_F_SKIP_SHIFT) & (1u << c))) return false;
    klog("[init] class=%s skipped reason=startup_choice", bootstat_class_name(c));
    return true;
}
/* An activation the ASD agent can blame if the start dies inside it. */
static void class_begin(enum bootstat_class c) { if (bootstat_begin) bootstat_begin(c); }
static void class_end(enum bootstat_class c) { if (bootstat_end) bootstat_end(c); }
/* After USB: joystick settings and game port (f1-113b), the firmware
 * inventory, then floppy (f1-115), the APM suspend-service owner and APM
 * (f1-121), in that order: the owner must exist before APM connects. The
 * game port and floppy are the ports class; the platform power driver and
 * APM the power class (the ACPI thread records its own activation). */
static void platform_devices_start(bool safe)
{
    bool ports = !safe && !skipped(BOOTSTAT_PORTS), power = !safe && !skipped(BOOTSTAT_POWER);
    if (ports) class_begin(BOOTSTAT_PORTS);
    if (joystick_storage_init && ports) joystick_storage_init((storage_get() ? &storage_get()->vfs : 0));
    if (gameport_init && ports) gameport_init();
    if (ports) class_end(BOOTSTAT_PORTS);
    if (firmware_inventory_start) firmware_inventory_start();
    /* fx-voodoo12 round 2 point 8, fx-integfix6: 3D add-in boards' identity
     * and resource claim only; a board is brought up at its first session. */
    if (display_addin_boot && !safe) display_addin_boot();
    if (ports) class_begin(BOOTSTAT_PORTS);
    if (floppy_init && ports) floppy_init();
    if (ports) class_end(BOOTSTAT_PORTS);
    if (power) class_begin(BOOTSTAT_POWER);
    if (power_platform_start && power) (void)power_platform_start();
    if (apm_start && power) apm_start();
    if (power) class_end(BOOTSTAT_POWER);
}
void drivers_init(void)
{
    if (state.initialized) return;
    if (entropy_start) entropy_start();
    state.initialized = true;        /* one attempt, including failed activation */
    state.boot_flags = g_boot.flags;
    state.safe = !!(state.boot_flags & CBI_F_SAFE_MODE);
    state.firmware = !!(state.boot_flags & (CBI_F_INPUT_FORCED | CBI_F_SAFE_MODE));
    state.native_first = !state.firmware && (state.boot_flags & CBI_F_INPUT_DETECTED);
    state.flag_sequence = 1;
    klog("[init] flag safe_mode=%u boot_flags=%08x activation_seq=%u",
         state.safe, state.boot_flags, state.flag_sequence);
    splash_report(SPLASH_PHASE_DRIVERS);
    /* fx-testerlogs: "Start with diagnostic logging" (Startup menu 2). */
    if (cbi_diagnostic_logging(state.boot_flags) && bootlog_set_diagnostic) {
        bootlog_set_diagnostic(true);
        klog("[bootlog] diagnostic logging on: immediate drains, verbose records, black box every 250 ms");
    }
    if (state.native_first)
        klog("[init] input_policy=%s source=platform action=native_first fallback=firmware",
             g_boot.input_policy == CBI_INPUT_FIRMWARE ? "firmware" : "native");
    else if (g_boot.input_policy == CBI_INPUT_FIRMWARE && !state.firmware)
        klog("[init] input_policy=firmware source=unknown action=native");

    state.fb_sequence = 2;
    uint64_t tick = g_ticks;
    bool safe_flag_before = !!(g_boot.flags & CBI_F_SAFE_MODE);
    if (!(state.safe && ((g_boot.flags & CBI_F_TEXT_MODE) || !g_boot.fb_phys))) {
        state.fb_called = true;
        if (!state.safe) state.optional_activations++;
        state.fb_error = fbdev_init();
    }
    activation_add((struct activation_entry){ .seq = state.fb_sequence, .device = "framebuffer",
        .result = !state.fb_called ? "disabled" : state.fb_error ? "failed" : "ready",
        .reason = !state.fb_called ? "safe_text_console" : "boot_console", .error = state.fb_error,
        .tick = tick, .safe_flag_before = safe_flag_before, .required = state.safe });
    splash_report(SPLASH_PHASE_FRAMEBUFFER);

    state.input_sequence = 3;
    tick = g_ticks;
    safe_flag_before = !!(g_boot.flags & CBI_F_SAFE_MODE);
    if (state.firmware) {
        state.input_error = biosvm_init();
        if (!state.input_error) state.input_error = fwinput_adapter_init();
        if (state.input_error) {
            state.firmware_error = state.input_error;
            state.input_fallback = true;
            int handoff = biosvm_input_fallback();
            state.firmware = false;
            state.input_error = i8042_init();
            klog("[init] input fallback=native firmware_error=%d handoff_error=%d native_error=%d",
                 state.firmware_error, handoff, state.input_error);
        }
    } else {
        state.input_error = i8042_init();
        struct i8042_stats native = { 0 };
        if (state.input_error && state.native_first) i8042_snapshot(&native);
        if (native.handback) {
            /* fx-e500in: the controller did not answer the native driver,
             * which restored the firmware CTR and released its claims. */
            state.native_error = state.input_error;
            state.input_handback = state.firmware = true;
            state.input_error = biosvm_init();
            if (!state.input_error) state.input_error = fwinput_adapter_init();
            state.firmware_error = state.input_error;
            klog("[init] input fallback=firmware native_error=%d handback_error=%d firmware_error=%d",
                 state.native_error, native.handback_error, state.firmware_error);
        } else if (state.input_error && state.native_first) {
            klog("[init] input fallback=none native_error=%d handback=0", state.input_error);
        }
    }
    const char *input_reason = state.input_fallback ? "firmware_failed_native_fallback" :
                               state.input_handback ? "native_failed_firmware_fallback" :
                               state.firmware ? "firmware" : state.native_first ? "native_first" : "native";
    activation_add((struct activation_entry){ .seq = state.input_sequence, .device = "input",
        .result = state.input_error ? "failed" : "ready", .reason = input_reason,
        .error = state.input_error, .tick = tick, .safe_flag_before = safe_flag_before, .required = true });
    splash_report(SPLASH_PHASE_INPUT);
    /* A text handoff can retain usable linear or banked modes. With the
     * firmware service available the VESA driver tries them here, before
     * Setup/desktop start. An active boot framebuffer needs no retry. */
    if (state.fb_called && !state.fb_error && fbdev_windowed_start) {
        int late = fbdev_windowed_start();
        if (late) klog("[init] late_framebuffer error=%d console=text", late);
    }

    state.ata_sequence = 4;
    tick = g_ticks;
    safe_flag_before = !!(g_boot.flags & CBI_F_SAFE_MODE);
    /* G14: Safe mode from the Startup menu keeps the disks (Windows 98
     * Safe Mode repairs the configuration on them); safe=1 does not. */
    bool safe_storage = state.safe && (g_boot.flags & CBI_F_SAFE_STORAGE);
    if (!state.safe || safe_storage) {
        state.ata_called = true;
        state.optional_activations++;
        state.ata_error = ata_init();
    }
    /* ata_init returns success even when discovery found no disks. Report
     * retained quarantine independently; never manufacture writable storage. */
    bool storage = false, quarantine = false;
    if (state.ata_called) {
        for (unsigned c = 0; c < ATA_CHANNELS; c++)
            for (unsigned u = 0; u < ATA_DEVICES; u++)
                if (ata_device_get(c, u)) storage = true;
        for (unsigned i = 0; i < registry_count(); i++) {
            const struct resource *r = registry_get(i);
            if (r->state == RS_QUARANTINED && !strncmp(r->owner, "ata", 3)) quarantine = true;
        }
    }
    activation_add((struct activation_entry){ .seq = state.ata_sequence, .device = "ata",
        .result = !state.ata_called ? "disabled" : (state.ata_error || quarantine) ? "failed" : storage ? "ready" : "absent",
        .reason = safe_storage ? "safe_mode_storage" : state.safe ? "safe_mode" : "native_discovery", .error = state.ata_error,
        .tick = tick, .safe_flag_before = safe_flag_before, .present = storage, .quarantined = quarantine });
    splash_report(SPLASH_PHASE_ATA);
    storage_init();
    struct storage *boot_storage = storage_get();
    bool probe = (g_boot.flags & CBI_F_TEST_REQUEST) &&
        storage_probe_readonly(g_boot.test_request, g_boot.test_request_len);
    struct storage_start_policy policy = storage_start_policy(probe, boot_storage && boot_storage->setup_mode);
    /* The raw recorder has no path/view dependency. Persist mount/repair
     * records before migration or namespace selection can fail. BOOT.LOG
     * receives its replay after the selected layout is bound. */
    klog("[init] volumes mounted; selecting system layout");
    if (policy.bootlog && blackbox_checkpoint) {
        int e=blackbox_checkpoint();
        if (e) { klog("[init] mount checkpoint failed error=%d",e); if (console_wake) console_wake(); }
    }
    /* fx-layout R3-4: the system volume's layout is decided here, once,
     * before any system file is opened by name (update apply included). */
    /* fx-layout-exec: a requested or interrupted migration to the native
     * layout runs first; the probe then selects what the executor admitted. */
    if (native_migrate_boot) native_migrate_boot();
    if (native_layout_boot) native_layout_boot();
    /* fx-shutdownL: storage_init only mounts and starts the writer. No
     * logical system-file client may open before migration AND view binding:
     * releasing the migration hold alone left a worker race before the bind.
     * Logging starts as soon as binding is safe, before settings can fail.
     * Only the pagefile needs the settings policy. */
    if (boot_storage && boot_storage->ready) {
        storage_boot_services_start(boot_storage, policy.bootlog, false);
        klog("[init] layout bound; publishing early boot records");
        if (policy.bootlog) boot_log_checkpoint();
        struct storage_volume *system=&boot_storage->volumes[2];
        if (policy.bootlog && system->present && (system->error || system->fat.readonly || system->fat.layout_recovery || system->fat.mount_pending)) {
            klog("[init] system volume unavailable error=%d layout_recovery=%u pending=%u; recovery required",
                 system->error,system->fat.layout_recovery,system->fat.mount_pending);
            if (console_wake) console_wake();
        }
        if (system_settings_load) system_settings_load(&boot_storage->vfs);
        storage_boot_services_start(boot_storage, false, policy.pagefile);
    }
    file_clock_start(CIUKI_BUILD_EPOCH, true);
    if (file_clock_snapshot) {
        /* fx-e500boot: which clock this start runs on. An invalid RTC sample
         * (clock=build_epoch) is the state in which the zone was never loaded
         * before the first path lookup. */
        struct clock_seed seed;
        file_clock_snapshot(&seed);
        /* fx-e500in: the sample's registers and verdict (fs_port.c). */
        char rtc[160] = "";
        if (fs_rtc_describe) fs_rtc_describe(rtc, sizeof(rtc));
        klog("[time] step=boot rtc_valid=%u clock=%s %s", seed.valid ? 1u : 0u, seed.source ? "rtc" : "build_epoch", rtc);
    }
    /* fx-ota: pending update or rollback set, before any system file opens
     * (the apply restarts the machine; the rollback continues this start). */
    if (update_boot_service) update_boot_service();
    if (shell_links_boot_service) shell_links_boot_service();
    klog("[init] storage done; files bootstrap");
    splash_report(SPLASH_PHASE_STORAGE);
    bool ports = !state.safe && !skipped(BOOTSTAT_PORTS);
    if (ports) class_begin(BOOTSTAT_PORTS);
    if (com_init && ports) com_init();
    if (lpt_init && ports) lpt_init();
    if (ports) class_end(BOOTSTAT_PORTS);
    int native_files = boot_storage ? files_bootstrap(&boot_storage->vfs) : -ENOMEM;
    /* fx-kmod: the module manifest compiled into this kernel and the kmod
     * worker, before the first class that can bind a module (KM8, KM12). */
    if (kmod_init) kmod_init();
    klog("[init] files result=%d; audio init", native_files);
    splash_report(SPLASH_PHASE_FILES);
    if (audio_init && !skipped(BOOTSTAT_SOUND)) {
        class_begin(BOOTSTAT_SOUND);
        audio_init((storage_get() ? &storage_get()->vfs : 0));
        class_end(BOOTSTAT_SOUND);
    }
    klog("[init] audio init done");
    splash_report(SPLASH_PHASE_AUDIO);
    if (net_settings_load) net_settings_load((storage_get() ? &storage_get()->vfs : 0));
    if (sntp_service_start) sntp_service_start();
    /* fx-cardbus: the PC Card sockets before the network layer: Linux's
     * PC Card start (docs/design/pccard-cardbus.md 6); cards present now
     * are set up by pccardd within about a second and reach the network
     * layer through the registry's hot-plug notification. */
    if (pccard_kernel_start && !state.safe) pccard_kernel_start();
    if (net_init && !skipped(BOOTSTAT_NETWORK)) {
        class_begin(BOOTSTAT_NETWORK);
        if(nlc_native_firmware_bind)nlc_native_firmware_bind((storage_get() ? &storage_get()->vfs : 0));
        net_init();
        if(ndis_installed_start) ndis_installed_start();
        class_end(BOOTSTAT_NETWORK);
    }
    if (!skipped(BOOTSTAT_USB)) {
        class_begin(BOOTSTAT_USB);
        if (usb_init) usb_init();
        class_end(BOOTSTAT_USB);
    }
    platform_devices_start(state.safe);
    /* f1-94: after every UHCI handoff; SMI sampling and LEGACY_USB_EN. */
    if (smi_attribution_init) smi_attribution_init();
    splash_report(SPLASH_PHASE_DEVICES);
    /* fx-hangdiag: the previous boot's end (TCO status, breadcrumb, black
     * box), then the TCO reset of last resort and the NMI watchdog. */
    if (hangdiag_start) hangdiag_start();
    /* fx-hungdump: the hung-task scan, the desktop liveness check and the
     * Alt+SysRq+T/W task dump. */
    if (hungtask_start) hungtask_start();
    /* fx-kmod KM11: module code never runs before both have started. They
     * stay after the USB handoff and the SMI attribution (hangdiag's
     * tco_arm clears TCO_EN in SMI_EN, which smi_attribution_init samples),
     * so the audio and network module loads run in this pass instead; the
     * display module loads later, in its marker worker. */
    if (kmod_boot_pass) kmod_boot_pass();
    /* fx-regrelease: claims still held by finished owners (logging only, after the phase report). */
    registry_check_leaks("panel-detect");
    registry_check_leaks("probes");
    if (state.fb_error) registry_check_leaks("fbdev");
    if (state.input_error) registry_check_leaks("i8042");
    if (state.ata_error) {
        registry_check_leaks("ata0");
        registry_check_leaks("ata1");
    }
    if (native_files) {
        klog("[files] initialization failed: %d", native_files);
        if (console_wake) console_wake();
    }
    /* fx-panelbios: a Savage panel the boot lit by its register is handed to
     * the video BIOS before anything else sets a mode or starts the engine. */
    if (display_panel_boot_sync && state.fb_called && !state.fb_error) display_panel_boot_sync();
    /* fx-selftest: a T boot schedules the 2D activation itself, after its
     * pre-desktop mode checks (probes/selftest.c), like the H page avoids it. */
    if (fbdev_accel_schedule && !(g_boot.flags & CBI_F_HW_CHECK) && !(g_boot.flags & CBI_F_SELF_TEST))
        fbdev_accel_schedule((storage_get() ? &storage_get()->vfs : 0));
}
