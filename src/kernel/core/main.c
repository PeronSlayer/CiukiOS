/* Ciuki VMM F0 entry after paging is on (docs/design/boot-memory.md,
 * "Early kernel sequence").
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mtrr.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/mm.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/dosvm.h>
#include <ciuki/task.h>
#include <ciuki/probe.h>
#include <ciuki/registry.h>
#include <ciuki/display.h>
#include <ciuki/version.h>
#include <ciuki/timing.h>
#include <ciuki/setup_mode.h>
#include <ciuki/hid_linux.h>
#include <ciuki/vbe_firmware.h>
#include "loader_progress.inc"
#pragma weak ciuki_hid_platform_reserve

struct ciuki_boot_info g_boot;
/* The validated boot record, read-only (kernel.h; the module-facing accessor). */
#if !__STDC_HOSTED__
const struct ciuki_boot_info *bootinfo_get(void) { return &g_boot; }
#endif

#ifndef CIUKI_BUILD_ID
#define CIUKI_BUILD_ID "unknown"
#endif

static __attribute__((noreturn)) void early_fail(const char *why)
{
    /* Before validation nothing from the handoff is trusted: default COM1
     * and the VGA text buffer. */
    serial_init(0x3F8, 3);
    console_init_text();
    panic("invalid loader handoff: %s", why);
}

void kmain(uint32_t magic, uint32_t bi_phys)
{
    if (magic != CIUKI_BOOT_MAGIC_EAX)
        early_fail("magic");
    if (bi_phys < 0x500 || bi_phys > 0x1000000u - CIUKI_BOOT_INFO_V1_SIZE)
        early_fail("address");
    const struct ciuki_boot_info *src = P2V(bi_phys);
    if (src->size > 0x1000000u - bi_phys) early_fail("address_size");
    const char *why;
    if (bootinfo_validate(src, &why) != 0)
        early_fail(why);
    memset(&g_boot, 0, sizeof(g_boot));
    memcpy(&g_boot, src, src->size); /* v1 never reads the v2 extension */
    setup_mode_init(); /* f9-01: setup=1 recognized before any driver */

    bool text = (g_boot.flags & CBI_F_TEXT_MODE) != 0;
    if (text)
        console_init_text();
    serial_boot_init();
    klog("Ciuki VMM F0 build %s - CiukiOS", CIUKI_BUILD_ID);
    /* A separate line: scripts/test/physical.py and its host fixtures match
     * the banner above, so its text stays as it is. */
    klog("CiukiOS %s", CIUKI_VERSION_FULL);
    /* Only the current real-mode loader has this optional private trailer.
     * Read it before reclaim; klog retains protected early-boot records even
     * when both firmware and kernel UART probes find no serial port. */
    if (g_boot.loader_start>=0x500 && g_boot.loader_start<=0x100000u-24576 &&
        g_boot.loader_end>=g_boot.loader_start+24576)
        loader_progress_report(P2V(g_boot.loader_start+24544),32);
    /* fx-vbefull: the loader's copy of the firmware's VBE mode information
     * lies in its scratch after the last segment (ciuki/vbe_firmware.h).
     * Copy it before pmm_init: the loader extent is reserved only until
     * then. bootinfo_validate bounded the extent to the first MiB. */
    if (g_boot.loader_start>=0x500 && g_boot.loader_end-g_boot.loader_start>=VBE_CAPTURE_OFFSET+VBE_CAPTURE_BYTES) {
        unsigned blocks=vbe_firmware_capture(&g_boot,P2V(g_boot.loader_start+VBE_CAPTURE_OFFSET),VBE_CAPTURE_BYTES);
        klog("[display] vbe_firmware_capture blocks=%u modes=%u vbe=%x",blocks,g_boot.display.mode_count,
             g_boot.display.vbe_version);
    }

    cpu_detect();
    gdt_init();
    arch_vme_install(0, g_cpu_vme);
    idt_init();
    pic_init();
    pmm_init();
    vmm_init();
    kheap_init();
    /* Preserve the existing large-run reservations before smaller residents. */
    if (ciuki_hid_platform_reserve) ciuki_hid_platform_reserve();
    if (dosvm_init())
        klog("[dosvm] NORMAL slot storage unavailable; DOS creation disabled");
    /* Final map/heap are live; no scheduling or interrupts until all pointers
     * are zeroed and published. Active backing precedes diagnostic workspaces;
     * failed subsystems keep their unavailable state. */
    static const struct {int (*reserve)(void);const char *name;} residents[] = {
        {hungtask_buffers_reserve, "hungtask"},
        {at_buffers_reserve, "audiotrident"},
        {lwip_buffers_reserve, "lwip"},
        {fbdev_buffers_reserve, "fbdev_buffers"},
        {i8042_buffers_reserve, "i8042"},
        {process_snapshot_buffers_reserve, "process_snapshot_buffers"},
        {dos_image_buffers_reserve, "dos_image_buffers"},
        {audio_aux_buffers_reserve, "audio_aux_buffers"},
        {socket_buffers_reserve, "socket_buffers"},
        {bootinfo_probe_buffers_reserve, "bootinfo_probe"},
        {bootlog_reserve, "bootlog"},
        {blackbox_reserve, "blackbox"},
        {serial_reserve, "serial"},
        {console_history_reserve, "console_history"},
        {registry_buffers_reserve, "registry_buffers"},
        {audiomore_pnp_reserve, "audiomore_pnp"},
        {lease_input_reserve, "lease_input"},
        {ata_buffers_reserve, "ata_buffers"},
        {storage_reserve, "storage"},
        {owner_system_reserve, "owner_system"},
        {audio_vm_reserve, "audio_vm"},
        {cdaudio_reserve, "cdaudio"},
        {pagefile_reserve, "pagefile"},
        {image_cache_reserve, "image_cache"},
        {program_buffers_reserve, "program_buffers"},
        {midi_queue_reserve, "midi_queue"},
        {display_bands_reserve, "display_bands"},
        {joystick_settings_reserve, "joystick_settings"},
        {negative_cache_reserve, "negative_cache"},
        {netlog_reserve, "netlog"},
        {win32_activity_reserve, "win32_activity"},
        {devices_buffers_reserve, "devices_buffers"},
        {registry_fixture_buffers_reserve, "registry_fixture_buffers"},
        {hardware_storage_reserve, "hardware_storage"},
        {selftest_buffers_reserve, "selftest_buffers"},
        {play_buffers_reserve, "play_buffers"},
        {file_probe_buffers_reserve, "file_probe_buffers"},
        {title_probe_buffers_reserve, "title_probe_buffers"},
        {desktop_probe_buffers_reserve, "desktop_probe_buffers"},
        {installer_title_buffers_reserve, "installer_title_buffers"},
        {fat_probe_buffers_reserve, "fat_probe_buffers"},
    };
    for (unsigned i=0;i<ARRAY_SIZE(residents);i++) {
        int error=residents[i].reserve();
        if (error) klog("[bootmap] %s unavailable error=%d",residents[i].name,error);
    }
    df_tss_init(vmm_kernel_pd());
    /* A normal boot keeps the screen quiet (docs/boot.md); the decision is
     * logged so the serial capture shows which console behaviour applies. */
    console_set_quiet(!text && cbi_quiet_console(g_boot.flags));
    if (!text && !console_init_lfb()) {
        console_init_text();
        klog("[console] LFB unusable, text console");
    }
    if (console_quiet())
        klog("[console] quiet boot: log on serial and disk until the desktop starts");
    klog("[mm] usable RAM %u KiB, free DMA %u pages, free NORMAL %u pages",
         pmm_total_usable() * 4, pmm_zone_free(ZONE_DMA), pmm_zone_free(ZONE_NORMAL));
    struct vmm_tlb tlb;
    vmm_tlb_state(&tlb);
    klog("[mm] tlb pse=%u pge=%u large_pages=%u large_ro=%u kernel_tables=%u cpuid_pse=%u cpuid_pge=%u",
         tlb.pse, tlb.pge, tlb.large, tlb.large_ro, tlb.tables, g_cpu_pse, g_cpu_pge);
    /* fx-gpuplat round 5 (lead decision on round 4; gpu-platform-complete.md
     * 14.6): PAT index 1 becomes write-combining at boot on CPUs that have
     * PAT, as Linux programs it in the boot CPU's MTRR initialisation
     * (arch/x86/kernel/cpu/mtrr/mtrr.c mtrr_bp_init -> mtrr_bp_pat_init ->
     * pat_init), before any driver asks for a WC page; refused (and
     * logged) on CPUs without PAT or with another owner's layout, and
     * (fx-patwc) on the PAT-erratum parts Linux turns PAT off for
     * (result=pat-erratum cpu=<CPUID.1:EAX>). */
    (void)mtrr_pat_write_combining();
    /* fx-claude-exitcost: PVI is installed per PM return (dosvm_vme.inc
     * pvi_eligible); this boot line reports the policy, not a measurement.
     * The live outcome is vm_perf_pvi (checks, enabled, refusal reasons). */
    klog("[cpu] vme=%s pvi=per-return cpuid_vme_pvi=%u dos_policy=native-default pvi_policy=guarded-cli-nop-run", (read_cr4() & 1) ? "on" : "off", g_cpu_vme);
    registry_init();
    /* fx-pirq: PCI interrupt steering, before any driver reads a line. */
    pci_irq_init();
    display_detect_panel();
    fpu_init();
    sched_init();
    pit_init();
    /* No task is running during the full-accuracy PIT measurement. */
    sti();
    timing_calibrate();
    cli();
    struct task *t = task_create_kernel("probes", probes_main, 0, P_INTERACTIVE);
    if (!t)
        panic("cannot create the probe task");
    task_start(t);
    sched_start();
}
