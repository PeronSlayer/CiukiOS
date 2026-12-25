/* T0: production DOS lifecycle/BIOS/disk/monitor and paging functions.
 * Only CPU, scheduler, PMM and VFS transport are fake. No DOS boot claimed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#ifdef CIUKI_DOSVM_GUEST_CPU
#include "dosvm_guest.h"
#endif
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/abi.h>
#include <ciuki/sha256.h>
#define CIUKI_CPU_H
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/input.h>
#include <ciuki/dosvm.h>
#include <ciuki/work.h>
static void host_clock_tick(void);

#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
#define KERNEL_VBASE 0xC0000000u
#define P2V(p) ((void *)(ram + (p)))
#define V2P(p) ((uint32_t)((uint8_t *)(p) - ram))
/* T23-sized host: window isolation tests keep multiple default VMs live. */
#ifndef HOST_PAGES
#define HOST_PAGES (256u * 1024u * 1024u / PAGE_SIZE)
#endif
static unsigned checks, used_pages, heap_blocks, allocation_calls, fail_at;
static unsigned withheld_pages; /* model other host consumers for admission */
static bool allocated[HOST_PAGES];
static unsigned page_owner[HOST_PAGES];
static unsigned contiguous_calls, fail_contiguous_at;
static uint8_t *ram;
void *dosvm_host_physical(uint32_t address) { return ram + address; }
static unsigned cr3_reloads;
static uint32_t cpu_cr3, cpu_flags = V86_IF, next_pfn = 4096;
static uint32_t kpd[1024], kpd_phys;
static struct task caller;
struct task *g_current = &caller;
uint32_t g_task_count, g_user_mappings;
volatile uint64_t g_ticks;
static unsigned lazy_notifications;
void proc_notify(void) { lazy_notifications++; }
volatile bool g_need_resched;
struct ciuki_boot_info g_boot;
static uint32_t read_cr3(void) { return cpu_cr3; }
uint64_t g_tsc_per_ms;
static uint64_t fake_tsc;
static uint64_t (*tsc_clock_hook)(void);
/* fx-exitcost: primitive counts per exit for dosvm_exit_bench's P-III model
 * (RDTSC alone, RDTSC between two CPUIDs, PUSHF/CLI/POPF sections). */
unsigned long long fake_tsc_reads[2], fake_irq_saves; /* global: read only by the bench */
static uint64_t read_tsc_serialized(void) { fake_tsc_reads[1]++; return tsc_clock_hook ? tsc_clock_hook() : fake_tsc; }
/* fx-doomwin: exit boundary stamps (dosvm_perf_stamp) read the same fake TSC. */
static uint64_t read_tsc_unserialized(void) { fake_tsc_reads[0]++; return tsc_clock_hook ? tsc_clock_hook() : fake_tsc; }
static void write_cr3(uint32_t x) { cpu_cr3 = x; cr3_reloads++; }
static uint32_t fake_cr2 = 0xDEAD000;
static uint32_t read_cr2(void) { return fake_cr2; }
static void cli(void) { cpu_flags = 0; }
static void sti(void) { cpu_flags = V86_IF; }
static unsigned invalidations;
static void invlpg(uint32_t va) { (void)va; invalidations++; }
static uint32_t *table_va(uint32_t p) { return P2V(p); }
static uint32_t irq_save(void) { fake_irq_saves++; uint32_t f=cpu_flags; cli(); return f; }
static void irq_restore(uint32_t f) { cpu_flags=f; }
uint32_t vm_audio_host_irq_save(void) { return irq_save(); }
void vm_audio_host_irq_restore(uint32_t f) { irq_restore(f); }
/* f3-04 architectural seams: LDT register, debug registers, CPUID family. */
static const void *ldt_loaded; static unsigned ldt_entries;
static uint32_t debug_dr7, debug_addr[4], debug_dr6;
bool g_cpu_vme;
static uint32_t vme_cr4;
struct tss g_tss;
static uint32_t read_cr4(void) { return vme_cr4; }
static void write_cr4(uint32_t value) { vme_cr4 = value; }
#include "../../src/kernel/arch/io_permissions.h"
#include "../../src/kernel/arch/vme_install.inc"
#define vme_installed ((vme_cr4 & 1u) != 0)
#define vme_installed_map g_tss.int_redirection
void arch_ldt_load(const void *base, unsigned entries) { if (!entries) base=0; ldt_loaded=base; ldt_entries=base?entries:0; }
void arch_debug_load(const uint32_t a[4], uint32_t dr7) { debug_dr7=dr7; for (unsigned i=0;i<4;i++) debug_addr[i]=dr7?a[i]:0; }
uint32_t arch_debug_take(void) { uint32_t d=debug_dr6; debug_dr6=0; return d; }
uint8_t arch_cpu_family(void) { return 6; }
#include "../../src/kernel/vm/dosvm_internal.h"
#include <ciuki/edid.h>
static bool edid_inventory;
const struct dos_video_mode *dos_video_firmware_mode(uint16_t number)
{
    static struct dos_video_mode modes[CBI_DISPLAY_MAX];
    if (!edid_inventory || !(g_boot.flags&CBI_F_VBE_CTRL_VALID)) return NULL;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *b=&g_boot.display.modes[i];
        if (b->id!=number) continue;
        modes[i]=(struct dos_video_mode){b->id,b->width,b->height,b->pitch,(uint8_t)b->bpp,0,b->id};
        return &modes[i];
    }
    return NULL;
}
const struct dos_video_mode *dos_video_hardware_mode(uint16_t number)
{
    static struct dos_video_mode modes[DOS_VBE_DETECTED_COUNT];
    if (!edid_inventory || number<DOS_VBE_DETECTED_FIRST ||
        number>=DOS_VBE_DETECTED_FIRST+DOS_VBE_DETECTED_COUNT) return NULL;
    unsigned i=number-DOS_VBE_DETECTED_FIRST;
    return dos_video_detected_mode(&g_boot.display,g_boot.vbe_mode,number,&modes[i]) ? &modes[i] : NULL;
}
int dos_video_hardware_available(uint16_t number)
{
    const struct dos_video_mode *m=dos_video_firmware_mode(number);
    if (!m) m=dos_video_hardware_mode(number);
    if (!m) return 0;
    struct ciuki_monitor_info monitor={.flags=CIUKI_MONITOR_PANEL|CIUKI_MONITOR_PANEL_ACTIVE,
        .native_width=g_boot.panel_width,.native_height=g_boot.panel_height};
    return ciuki_monitor_mode_allows(&monitor,m->width,m->height,m->firmware_mode==g_boot.vbe_mode);
}
static int simulated_file_cleanup,simulated_file_error;
int dosvm_file_destroy(struct dosvm *v) { v->info.cleanup_error=simulated_file_cleanup; return simulated_file_error; }
#include "dosvm_fullscreen_seams.inc"
/* fx-vbefull: the loader's boot capture of the firmware's mode information
 * (core/vbe_firmware.c in the kernel): the fake firmware's own block of each
 * table entry, and its product revision string. Off for a loader without it. */
static bool fs_capture;
static const char *fs_capture_revision="";
const uint8_t *dos_video_firmware_info(uint16_t number)
{
    static uint8_t block[CBI_DISPLAY_MAX][256];
    if (!fs_capture || !edid_inventory || !(g_boot.flags&CBI_F_VBE_CTRL_VALID)) return NULL;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        if (g_boot.display.modes[i].id!=number) continue;
        fs_bios_mode_info(dos_video_firmware_mode(number),block[i]);
        return block[i];
    }
    return NULL;
}
const char *dos_video_firmware_revision(void) { return fs_capture ? fs_capture_revision : NULL; }
static bool allocation_fails(void) { return ++allocation_calls == fail_at; }
/* Deterministic work accounting, enabled only for the F0-41 replay. */
static bool creation_cost_enabled, creation_cost_points;
static uint64_t creation_cost_ns, creation_cost_span, creation_cost_max;
static void creation_cost_charge(uint64_t ns)
{ if (creation_cost_enabled) { creation_cost_ns += ns; creation_cost_span += ns; } }
static void creation_cost_boundary(void)
{
    if (creation_cost_span > creation_cost_max) creation_cost_max = creation_cost_span;
    creation_cost_span = 0;
}
/* f3-46: production-shaped PFN descriptors, reset at allocation and free
 * as core/pmm.c does; freeing a pinned page fails like pmm_free's panic. */
static struct mm_page_descriptor host_descriptors[HOST_PAGES];
struct mm_page_descriptor *pmm_descriptor(uint32_t phys)
{ return phys / PAGE_SIZE < HOST_PAGES ? &host_descriptors[phys / PAGE_SIZE] : 0; }
uint32_t pmm_descriptor_count(void) { return HOST_PAGES; }
bool pmm_page_free(uint32_t pfn) { return pfn >= HOST_PAGES || !allocated[pfn]; }
uint32_t pmm_alloc(void)
{
    creation_cost_charge(4000);
    if (allocation_fails()) return 0;
    /* Deliberately separate consecutive mappings in physical memory. */
    for (unsigned n = 0; n < HOST_PAGES; n++) {
        unsigned p = next_pfn; next_pfn += 2;
        if (next_pfn >= HOST_PAGES) next_pfn = 4096 + ((next_pfn & 1) ^ 1);
        if (!allocated[p]) {
            allocated[p] = true; page_owner[p] = MM_KERNEL; used_pages++; memset(P2V(p * PAGE_SIZE),0xA5,PAGE_SIZE);
            host_descriptors[p] = (struct mm_page_descriptor){.refs = 1, .reserved = MM_KERNEL};
            return p * PAGE_SIZE;
        }
    }
    return 0;
}
uint32_t pmm_alloc_contig(uint32_t pages)
{
    creation_cost_charge(4000 * pages);
    if (allocation_fails() || ++contiguous_calls == fail_contiguous_at) return 0;
    for (unsigned first = PMM_NORMAL_START_PFN; pages && pages <= HOST_PAGES && first <= HOST_PAGES - pages; first++) {
        unsigned n = 0;
        while (n < pages && !allocated[first + n]) n++;
        if (n != pages) { first += n; continue; }
        for (n = 0; n < pages; n++) {
            allocated[first + n] = true; page_owner[first + n] = MM_KERNEL; used_pages++;
            host_descriptors[first + n] = (struct mm_page_descriptor){.refs = 1, .reserved = MM_KERNEL};
        }
        return first * PAGE_SIZE;
    }
    return 0;
}
uint32_t pmm_alloc_normal_run(uint32_t pages)
{
    uint32_t phys = pmm_alloc_contig(pages);
    if (phys) memset(P2V(phys),0xA5,pages*PAGE_SIZE);
    return phys;
}
void ledger_move(uint32_t phys, uint32_t pages, enum mm_owner from, enum mm_owner to)
{
    (void)from;
    for (unsigned p = phys / PAGE_SIZE; p < phys / PAGE_SIZE + pages; p++) {
        CHECK(p < HOST_PAGES && allocated[p]); page_owner[p] = to;
        host_descriptors[p].reserved = (uint16_t)((host_descriptors[p].reserved & ~MM_PAGE_OWNER_MASK) | to);
    }
}
uint32_t pmm_alloc_zone(int zone) { CHECK(zone == ZONE_NORMAL); return pmm_alloc(); }
void pmm_free(uint32_t p)
{
    creation_cost_charge(6000);
    CHECK(p >= 0x1000000 && !(p & 4095) && p / PAGE_SIZE < HOST_PAGES && allocated[p / PAGE_SIZE]);
    CHECK(!host_descriptors[p / PAGE_SIZE].pins && !host_descriptors[p / PAGE_SIZE].io_in_flight);
    host_descriptors[p / PAGE_SIZE] = (struct mm_page_descriptor){0};
    allocated[p / PAGE_SIZE] = false; used_pages--;
}
uint32_t pmm_free_count(void) { return HOST_PAGES - 4096 - used_pages - withheld_pages; }
uint32_t vmm_kernel_pd(void) { return kpd_phys; }
void panic(const char *fmt, ...) { fprintf(stderr,"unexpected panic: %s\n",fmt); abort(); }
static unsigned dosvm_logs;
static unsigned dpmi_fail_logs;
static char last_dpmi_fail_log[256];
static unsigned dpmi_memory_logs;
static char last_dpmi_memory_log[256];
static char last_dosvm_log[256];
static char last_return_log[256];       /* fx-22: [dosvm] fullscreen_return */
static char last_status_log[256];       /* fx-war2ret: [dosvm] fullscreen_status */
static unsigned status_logs;
static char last_ports_log[256], last_sr_log[256]; /* fx-t30-dosvga: fullscreen_ports, fullscreen_sr_restore */
static unsigned sr_logs;
static char last_panel_log[256], last_scanout_log[256]; /* fx-dosblack: fullscreen_panel, fullscreen_scanout */
static char last_firmware_log[256]; /* fx-egavideo: fullscreen_firmware */
static char last_firmware_guest_log[256]; /* fx-egavideo round 2: fullscreen_firmware_guest */
static unsigned panel_logs, scanout_logs;
static unsigned destroy_display_failures; /* fx-22 */
static char last_disk_log[256], last_launch_log[256];
static unsigned log_sequence, launch_stages, launch_errors, launch_stage_sequence, launch_error_sequence;
static unsigned launch_stage_pages;
static unsigned vm_audio_logs;
static unsigned output_logs[DOSVM_LIMIT][3];
static uint64_t output_at[DOSVM_LIMIT];
static char output_record[DOSVM_LIMIT][3][256];
static char lifecycle_stop[256],lifecycle_cleanup[256];
static char last_refusal_log[256]; /* fx-4 creation refusal record */
static unsigned refusal_logs, refusal_sequence;
static char last_vm_audio_log[256];
/* Ignore the ordinary periodic profile; retain the bounded SB stall rows. */
static char rottirq_wait_record[256], rottirq_vector_record[3][256];
static unsigned rottirq_wait_records, rottirq_vector_records;
static char perf_hot_record[256]; /* fx-dosvm-beta1: the window's hottest INT */
static unsigned perf_hot_records;
static char dpmi_exception_log[256], dpmi_exit_log[256]; /* fx-dosvm-beta1 */
static unsigned dpmi_exception_logs, dpmi_exit_logs;
static char rte200_log[256];
static unsigned rte200_logs;
static void (*rte200_log_hook)(void); /* serial backpressure at the actual sink */
static char dpmi_resident_log[256]; static unsigned dpmi_resident_logs;
static char dpmi_end_log[256]; static unsigned dpmi_end_logs;  /* fx-jazznp: "[dpmi] exit vm=" */
static char dpmi_refused_log[256]; static unsigned dpmi_refused_logs; /* fx-dpmi21 */
static char key_records[DOSVM_KBD_EXPOSURES][256], pm_flags_record[256];
static char pvi_serial[DOSVM_PVI_REFUSALS + 1][256];
static unsigned pvi_serial_count;
static unsigned key_records_count, pm_flags_records;
static char protect_log[256]; static unsigned protect_logs;   /* fx-bc-dos3 */
/* fx-accdos: klog_periodic (boot log and wire) and klog_wire (the wire only:
 * windows fx-t23logs D2 keeps out of the boot log) share these sinks. */
static unsigned wire_logs;   /* [dos-output] rows published on the wire only */
static void periodic_record(const char *fmt, va_list args)
{
    if (!strncmp(fmt, "[dos-output]", 12)) {
        CHECK(cpu_flags & V86_IF);
        CHECK(kwork_current());
        char line[256], path[8]; unsigned id, generation;
        int n = vsnprintf(line, sizeof(line), fmt, args);
        CHECK(n > 0 && n < (int)sizeof(line));
        CHECK(sscanf(line, "[dos-output] vm=%u gen=%u path=%7s", &id, &generation, path) == 3);
        CHECK(id && id <= DOSVM_LIMIT && generation);
        unsigned p = !strcmp(path, "pcm") ? 0 : !strcmp(path, "opl") ? 1 : 2;
        CHECK(p < 2 || !strcmp(path, "sink"));
        output_logs[id-1][p]++; output_at[id-1] = g_ticks;
        strcpy(output_record[id-1][p], line);
        return;
    }
    char *line = 0;
    if (strstr(fmt, "[dosvm] key ")) { line = key_records[key_records_count++ % DOSVM_KBD_EXPOSURES]; }
    else if (strstr(fmt, "[dosvm] pm_flags ")) { line = pm_flags_record; pm_flags_records++; }
    else if (strstr(fmt, "[dosvm] pvi ")) line = pvi_serial[pvi_serial_count++ % ARRAY_SIZE(pvi_serial)];
    else if (strstr(fmt, "[dosvm] irq_wait ")) { line = rottirq_wait_record; rottirq_wait_records++; }
    else if (strstr(fmt, "[dosvm] perf_cost ") && strstr(fmt, " irq0=")) { line = perf_hot_record; perf_hot_records++; }
    else if (strstr(fmt, "[dosvm] perf_vector ")) {
        line = rottirq_vector_record[rottirq_vector_records++ % 3];
    }
    if (!line) return;
    CHECK(cpu_flags & V86_IF);
    int n = vsnprintf(line, 256, fmt, args);
    CHECK(n > 0 && n < 256);
}
void klog_periodic(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); periodic_record(fmt, ap); va_end(ap);
}
void klog_wire(const char *fmt, ...)
{
    if (!strncmp(fmt, "[dos-output]", 12)) wire_logs++;
    va_list ap; va_start(ap, fmt); periodic_record(fmt, ap); va_end(ap);
}

static unsigned boot_cancel_logs; /* fx-sessionr3 A: "[dosvm] boot cancelled" */
static char input_audit_log[4][256]; /* fx-stuckfire: mouse, keys, keyloss, release */
static unsigned input_audit_logs;
static char area_runtime_log[256], area_proof_log[256];
/* fx-vbefull: the two records acc-dos-extenders waits for at gw-vesa and
 * pmw-vesa (scripts/test/dos_extender_matrix.py), in order of emission. */
static char fs_mode_records[8][96];
static unsigned fs_mode_record_count;
/* fx-e500dos: the restore's firmware decisions (dosvm_vga_vbe.c vbe_restore_record). */
static char vbe_restore_log[256];
static unsigned vbe_restore_logs;
void klog(const char *fmt, ...)
{
    log_sequence++;
    if (!strncmp(fmt,"[dosvm] vbe_restore ",20)) {
        va_list ap;va_start(ap,fmt);
        int n=vsnprintf(vbe_restore_log,sizeof(vbe_restore_log),fmt,ap);va_end(ap);
        CHECK(n>0 && n<(int)sizeof(vbe_restore_log)); vbe_restore_logs++;
        if (getenv("CIUKI_VM_E500DOS_TRACE")) puts(vbe_restore_log);
    }
    if (!strncmp(fmt,"[dosvm] fullscreen=1 vm=",24) || !strncmp(fmt,"[dosvm] fullscreen_mode vm=",27)) {
        va_list ap;va_start(ap,fmt);
        int n=vsnprintf(fs_mode_records[fs_mode_record_count++%ARRAY_SIZE(fs_mode_records)],96,fmt,ap);va_end(ap);
        CHECK(n>0 && n<96); /* and the common "[dosvm]" bookkeeping below */
    }
    if(!strncmp(fmt,"[dosarea] ",10) || !strncmp(fmt,"[dosproof] ",11)) {
        char *out=!strncmp(fmt,"[dosarea] ",10) ? area_runtime_log:area_proof_log;
        va_list ap;va_start(ap,fmt);int n=vsnprintf(out,256,fmt,ap);va_end(ap);
        CHECK(n>0 && n<256);return;
    }
    if (!strncmp(fmt, "[dosvm] boot cancelled", 22)) { boot_cancel_logs++; return; }
    CHECK(strncmp(fmt, "[dos-output]", 12)); /* never protected UART admission */
    if (strstr(fmt, "[dosvm] compat rte200 ")) {
        if (rte200_log_hook) rte200_log_hook();
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(rte200_log, sizeof(rte200_log), fmt, ap); va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(rte200_log)); rte200_logs++;
        return;
    }
    if (!strncmp(fmt, "[dpmi] memory ", 14)) {
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(last_dpmi_memory_log, sizeof(last_dpmi_memory_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(last_dpmi_memory_log));
        dpmi_memory_logs++;
        return;
    }
    if (!strncmp(fmt, "[dpmi] exception ", 17) || !strncmp(fmt, "[dpmi] exit_in_irq ", 19)) {
        bool exception = fmt[7] == 'e' && fmt[8] == 'x' && fmt[9] == 'c';
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(exception ? dpmi_exception_log : dpmi_exit_log, 256, fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < 256);
        if (exception) dpmi_exception_logs++; else dpmi_exit_logs++;
        return;
    }
    if (!strncmp(fmt, "[dpmi] exit vm=", 15)) {
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(dpmi_end_log, sizeof(dpmi_end_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(dpmi_end_log)); dpmi_end_logs++;
        return;
    }
    if (!strncmp(fmt, "[dpmi] resident ", 16)) {
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(dpmi_resident_log, sizeof(dpmi_resident_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(dpmi_resident_log)); dpmi_resident_logs++;
        return;
    }
    if (!strncmp(fmt, "[dpmi] dos_refused ", 19)) {
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(dpmi_refused_log, sizeof(dpmi_refused_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(dpmi_refused_log)); dpmi_refused_logs++;
        return;
    }
    if (!strncmp(fmt, "[dpmi] fail ", 12)) {
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(last_dpmi_fail_log, sizeof(last_dpmi_fail_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(last_dpmi_fail_log));
        dpmi_fail_logs++;
        return;
    }
    if (!strncmp(fmt, "[launch", 7)) {
        CHECK(cpu_flags & V86_IF);
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(last_launch_log, sizeof(last_launch_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(last_launch_log));
        if (!strncmp(fmt, "[launch-stage]", 14)) {
            launch_stages++; launch_stage_sequence = log_sequence; launch_stage_pages = used_pages;
        } else { launch_errors++; launch_error_sequence = log_sequence; }
        return;
    }
    if (!strncmp(fmt, "[vm-audio]", 10)) {
        CHECK(cpu_flags & V86_IF);
        va_list ap; va_start(ap, fmt);
        int n = vsnprintf(last_vm_audio_log, sizeof(last_vm_audio_log), fmt, ap);
        va_end(ap);
        CHECK(n > 0 && n < (int)sizeof(last_vm_audio_log)); vm_audio_logs++; return;
    }
    if (strncmp(fmt, "[dosvm]", 7)) return;
    CHECK(cpu_flags & V86_IF);
    if (!strncmp(fmt, "[dosvm] protected_violation", 27)) {
        va_list pa; va_start(pa, fmt);
        int pn = vsnprintf(protect_log, sizeof(protect_log), fmt, pa); va_end(pa);
        CHECK(pn > 0 && pn < (int)sizeof(protect_log)); protect_logs++;
    }
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(last_dosvm_log, sizeof(last_dosvm_log), fmt, ap);
    va_end(ap);
    CHECK(n > 0 && n < (int)sizeof(last_dosvm_log));
    if (!strncmp(fmt, "[dosvm] disk", 12)) strcpy(last_disk_log, last_dosvm_log);
    if (strstr(last_dosvm_log,"lifecycle stage=stop")) strcpy(lifecycle_stop,last_dosvm_log);
    if (strstr(last_dosvm_log,"lifecycle stage=cleanup")) strcpy(lifecycle_cleanup,last_dosvm_log);
    if (strstr(last_dosvm_log,"fullscreen_return ")) strcpy(last_return_log,last_dosvm_log);
    if (strstr(last_dosvm_log,"fullscreen_status ")) { strcpy(last_status_log,last_dosvm_log); status_logs++; }
    if (strstr(last_dosvm_log,"fullscreen_ports ")) strcpy(last_ports_log,last_dosvm_log);   /* fx-t30-dosvga */
    if (strstr(last_dosvm_log,"fullscreen_sr_restore ")) { strcpy(last_sr_log,last_dosvm_log); sr_logs++; }
    if (strstr(last_dosvm_log,"fullscreen_panel ")) { strcpy(last_panel_log,last_dosvm_log); panel_logs++; }
    if (strstr(last_dosvm_log,"fullscreen_scanout ")) { strcpy(last_scanout_log,last_dosvm_log); scanout_logs++; }
    if (strstr(last_dosvm_log,"fullscreen_firmware ")) strcpy(last_firmware_log,last_dosvm_log); /* fx-egavideo */
    if (strstr(last_dosvm_log,"fullscreen_firmware_guest ")) strcpy(last_firmware_guest_log,last_dosvm_log);
    if (strstr(last_dosvm_log,"failure stage=destroy-display")) destroy_display_failures++;
    if (strstr(last_dosvm_log,"[dosvm] input-audit ")) {   /* fx-stuckfire */
        unsigned part=strstr(last_dosvm_log,"part=mouse ") ? 0 : strstr(last_dosvm_log,"part=keys ") ? 1 :
            strstr(last_dosvm_log,"part=keyloss ") ? 2 : 3;
        strcpy(input_audit_log[part],last_dosvm_log); input_audit_logs++;
    }
    if (!strncmp(fmt,"[dosvm] create refused",22)) {
        strcpy(last_refusal_log,last_dosvm_log); refusal_logs++; refusal_sequence=log_sequence;
    }
    dosvm_logs++;
}
void klog_diag(const char *fmt,...)
{
    if (!(g_boot.flags & CBI_F_DIAG_VERBOSE)) return;
    CHECK(cpu_flags & V86_IF);
    va_list ap;va_start(ap,fmt);
    int n=vsnprintf(last_vm_audio_log,sizeof(last_vm_audio_log),fmt,ap);va_end(ap);
    CHECK(n>0 && n<128);vm_audio_logs++;
}
/* The production heap (core/kheap.c) has power-of-two classes up to 2048
 * bytes with an 8-byte header: larger requests always fail there, so they
 * fail here too (f3-06 lookup table, vm-window QEMU 2026-10-12). The fake
 * scheduler's own task/stack storage uses harness_alloc instead. */
static void *harness_alloc(size_t n) { if (allocation_fails()) return 0; void *p = malloc(n); if (p) heap_blocks++; return p; }
void *(kmalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) return 0; return harness_alloc(n); }
void kfree(void *p) { if (p) { CHECK(heap_blocks); heap_blocks--; free(p); } }
/* Generated from the unmodified production user-address-space section. */
#define AS_AUDIT_CHARGE creation_cost_charge
#include "dosvm_aspace.inc"

static struct { struct task *t; void (*fn)(void *); void *arg; } tasks[DOSVM_LIMIT];
static jmp_buf guest_return, worker_return;
static void (*sleep_hook)(void);
static void (*schedule_hook)(void);
static void (*preempt_hook)(void);
static unsigned preempt_points;
static void (*guest_enter_hook)(const struct v86_frame *);
static unsigned native_progress, guest_enters;
static bool guest_halt;
static bool sleep_tsc_clock;
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    CHECK(!strcmp(name,"dosvm") && prio == P_NORMAL);
    struct task *t = harness_alloc(sizeof(*t));
    if (!t) return 0;
    memset(t,0,sizeof(*t)); t->state = T_BLOCKED;
    t->prio=P_NORMAL; t->base_priority=t->effective_priority=7;
    t->kstack = harness_alloc(KSTACK_SIZE); t->fpu_alloc = harness_alloc(512);
    if (!t->kstack || !t->fpu_alloc) { kfree(t->kstack); kfree(t->fpu_alloc); kfree(t); return 0; }
    t->fpu_area = t->fpu_alloc;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) if (!tasks[i].t) { tasks[i].t=t; tasks[i].fn=fn; tasks[i].arg=arg; g_task_count++; return t; }
    CHECK(false); return 0;
}
void task_start(struct task *t) { CHECK(t->state == T_BLOCKED); t->state = T_READY; }
static struct task *priority_transition_task;
static const bool *priority_transition_hold;
void task_set_base(struct task *t,enum task_prio p,unsigned level)
{ if (t==priority_transition_task) CHECK(*priority_transition_hold); t->prio=p; t->base_priority=t->configured_priority=t->effective_priority=level; }
void task_input_delivered(struct task *t) { (void)t; }
static unsigned input_forwards;
static struct task *forward_source,*forward_target;
void task_input_forward(struct task *source,struct task *target) { input_forwards++; forward_source=source; forward_target=target; target->input_priority=9; target->input_expiry=g_ticks+20; }
void task_input_withdraw(struct task *target) { target->input_priority=0; target->input_expiry=0; }
bool task_alive(const struct task *t) { return t->state < T_ZOMBIE; }
void task_kill(struct task *t, int reason) { t->state = T_ZOMBIE; t->exit_code = reason; }
void task_reap(struct task *t)
{
    CHECK(t != g_current && t->state == T_ZOMBIE);
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) if (tasks[i].t == t) tasks[i].t=0;
    g_task_count--; kfree(t->kstack); kfree(t->fpu_alloc); kfree(t);
}
void task_exit(int reason) { task_kill(g_current,reason); longjmp(worker_return,1); }
void schedule(void) { native_progress++; g_need_resched = false; if (schedule_hook) schedule_hook(); }
void kpreempt_point(void)
{
    if (!(cpu_flags & V86_IF) || (g_current && g_current->preempt_holds)) return;
    if (creation_cost_enabled && creation_cost_points) {
        creation_cost_charge(200); creation_cost_boundary();
    }
    preempt_points++;
    if (preempt_hook) preempt_hook();
    if (g_need_resched) schedule();
}
unsigned long long fake_crit[2]; /* fx-exitcost: crit_begin/crit_end, one RDTSC each in the kernel */
void crit_begin(void) { fake_crit[0]++; }
void crit_end(void) { fake_crit[1]++; }
void task_sleep_ms(uint32_t ms)
{
    CHECK(cpu_flags & V86_IF);
    if (sleep_tsc_clock && ms)
        fake_tsc += (uint64_t)ms * g_tsc_per_ms - fake_tsc % g_tsc_per_ms;
    g_ticks += ms; host_clock_tick(); native_progress++;
    if (sleep_hook) sleep_hook();
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) if (tasks[i].t) {
        struct dosvm *v = tasks[i].arg;
        if (v->info.state == DOSVM_STOPPING) task_kill(tasks[i].t,v->info.reason);
    }
}
void tss_set_kernel_stack(uint32_t sp) { (void)sp; }
void fpu_handle_nm(void) { CHECK(g_current->fpu_area != 0); }
gen_t gen_alloc(void) { static gen_t generation; return ++generation; }
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
bool deadline_passed(uint64_t t) { return g_ticks - t < (1ull << 63); }
void kwait_init(struct kwait *q) { q->head=0; }
static struct kwait *host_wait_queue;
static kwait_cond_fn host_wait_condition;
static void *host_wait_arg;
static unsigned host_present_wakes;
static bool host_wait_notified;
void kwait_wake_all(struct kwait *q)
{ if (q == host_wait_queue) host_wait_notified=true; }
void kwait_wake_io(struct kwait *q) { kwait_wake_all(q); }
void kwait_wake_ready(struct kwait *q)
{ if (q == host_wait_queue && host_wait_condition && host_wait_condition(host_wait_arg)) {
    host_present_wakes++; host_wait_notified=true;
} }
void kwait_set_owner(struct kwait *q, struct task *t) { q->owner=t; }
void kmutex_init(struct kmutex *m) { memset(m,0,sizeof(*m)); }
void kmutex_lock(struct kmutex *m) { CHECK((cpu_flags&V86_IF) && !m->owner); m->owner=g_current; }
void kmutex_unlock(struct kmutex *m) { CHECK(m->owner==g_current); m->owner=0; }
static unsigned wait_calls;
static uint64_t wait_deadline;
static void (*wait_register_hook)(void);
bool kwait_wait_until(struct kwait *q, kwait_cond_fn fn, void *arg, uint64_t until)
{
    wait_calls++; wait_deadline = until;
    struct kwait *previous=host_wait_queue;
    kwait_cond_fn previous_fn=host_wait_condition;
    void *previous_arg=host_wait_arg;
    bool previous_notified=host_wait_notified;
    host_wait_queue=q; host_wait_condition=fn; host_wait_arg=arg;
    host_wait_notified=false;
    q->head=(struct kwaiter *)&until;
    if (wait_register_hook) wait_register_hook();
    /* Recheck after enqueue, then evaluate only on a real notification or
     * the deadline. Clock ticks run the production deferred VM worker; they
     * must not silently poll the wait predicate on the caller's behalf. */
    bool ready=fn(arg);
    while (!ready && !deadline_passed(until)) {
        while (!host_wait_notified && !deadline_passed(until)) task_sleep_ms(1);
        host_wait_notified=false;
        ready=fn(arg);
    }
    q->head=0;
    host_wait_queue=previous; host_wait_condition=previous_fn; host_wait_arg=previous_arg;
    host_wait_notified=previous_notified;
    return ready;
}
static bool input_pending;
static struct input_event input_next;
bool input_read(struct input_event *e) { if (!input_pending) return false; *e=input_next; input_pending=false; return true; }
void v86_leave(uint32_t continuation) { CHECK(continuation == 0x12345678); sti(); longjmp(guest_return,1); }
void v86_enter(const struct v86_frame *initial, uint32_t *continuation)
{
    *continuation=0x12345678; guest_enters++;
    sti(); /* trap_return's IRET enables physical IF in either guest mode */
    if (guest_enter_hook) { guest_enter_hook(initial); return; }
    struct v86_frame f = *initial; f.tf.vector=13; f.tf.edx=DOSVM_FAULT_PORT;
    if (guest_halt) {
        uint8_t opcode=0xF4;
        for (unsigned i=0;i<DOSVM_LIMIT;i++) if (tasks[i].t==g_current)
            CHECK(!dosvm_write(tasks[i].arg,f.tf.eip,&opcode,1));
    }
    CHECK(dosvm_task_cr3(g_current,0) == cpu_cr3 && dosvm_task_esp0(g_current,0) == *continuation);
    if (!setjmp(guest_return)) { dosvm_trap(&f.tf); CHECK(false); }
}
static void run_worker(struct dosvm *v)
{
    for (unsigned i=0;i<DOSVM_LIMIT;i++) if (tasks[i].t==v->task) {
        g_current=v->task;
        if (!setjmp(worker_return)) tasks[i].fn(tasks[i].arg);
        g_current=&caller; sti(); CHECK(cpu_cr3==kpd_phys); return;
    }
    CHECK(false);
}

/* File-backed fake VFS transport. Production overlay indexing remains real. */
static struct storage store = {.ready=true};
static struct { struct vfs_table *table; FILE *cow; bool base_open, cow_open, identity_open, unified_identity, floppy_open, floppy_writable, store; uint64_t floppy_pos, pos[2], base_bytes; char path[80]; void (*base_sector)(uint32_t, void *); } files[DOSVM_LIMIT];
static struct vfs_table *floppy_image_owner;
static uint8_t *floppy_image_bytes;
static uint32_t floppy_image_size=1440u*1024;
static unsigned handles, tables, scratch, disk_reads, disk_writes, commits, deletes, base_seeks;
static unsigned io_calls, io_fail_at;
static bool short_read, short_write, fail_delete, fail_commit, fail_close, bad_signature;
static bool fail_read_ahead;
static void (*disk_read_hook)(void);
static void (*disk_base_sector)(uint32_t, void *);
static bool io_fails(void) { return ++io_calls == io_fail_at; }
static unsigned file_slot(struct vfs_table *table) { for (unsigned i=0;i<DOSVM_LIMIT;i++) if (files[i].table==table) return i; CHECK(false); return 0; }
static void disk_owned(struct vfs_table *table)
{ struct dosvm *v=(void *)((uint8_t *)table - offsetof(struct dosvm,disk_table)); CHECK(v->disk_busy); }
struct storage *storage_get(void) { return &store; }
int vfs_table_init(struct vfs *vfs, struct vfs_table *table, unsigned drive)
{
    CHECK(vfs==&store.vfs && drive==2);
    if (io_fails()) return -V86_EIO;
    for (unsigned i=0;i<DOSVM_LIMIT;i++) if (!files[i].table) { memset(&files[i],0,sizeof(files[i])); files[i].table=table; tables++; return 0; }
    return -ENOSPC;
}
/* fx-dosc: a closed desktop C: journal stays on the volume; the transport
 * records its size and forgets its backing file with the table. */
static unsigned desktop_kept; static long desktop_kept_bytes;
void vfs_table_destroy(struct vfs_table *table)
{
    unsigned i=file_slot(table);
    if (files[i].store && files[i].cow && !files[i].cow_open) {
        CHECK(fseek(files[i].cow,0,SEEK_END)==0); desktop_kept_bytes=ftell(files[i].cow); desktop_kept++;
        CHECK(fclose(files[i].cow)==0 && unlink(files[i].path)==0); files[i].cow=0; files[i].store=false; scratch--;
    }
    CHECK(!files[i].cow && !files[i].base_open && !files[i].cow_open && !files[i].identity_open); files[i].table=0; tables--;
}
/* f3-06: the canonical payload or a further workload base image. The fake
 * workload disk is drive D: and exists only while workload_disk is set; the
 * bundled games disk (owner decision 2026-10-12) is C:\\GAMES\\CIUKIGAM.IMG,
 * present while bundled_disk is set, bundled_bytes long (cut images). */
static char last_base[32];
static bool reference_present,reference_checksum_missing,unified_present=true,unified_checksum_missing;
static char reference_identity[66];
static char unified_identity[66];
static bool workload_disk, bundled_disk = true, bundled_directory;
static char workload_drive = 'D';
static uint32_t bundled_bytes = DOSVM_SECTORS * 512u;
static unsigned workload_scans, bundled_scans;
static int fixture_errors[26], bundled_error, bundled_open_error;
static bool fixture_path(const char *path) { return strlen(path) == 15 && path[0] >= 'D' && path[0] <= 'Z' && path[1] == ':' && !strcmp(path + 2, "\\CIUKIGAM.IMG"); }
static bool base_path(const char *path) { return !strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.IMG") || !strcmp(path,"C:\\SYSTEM\\DOS\\FREEDOS.IMG") || !strcmp(path,"C:\\SYSTEM\\DOS\\DOSBOOT.IMG") || fixture_path(path) || !strcmp(path,"C:\\GAMES\\CIUKIGAM.IMG"); }
static uint64_t base_bytes(const char *path) { return (!strcmp(path,"C:\\GAMES\\CIUKIGAM.IMG") || !strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.IMG") || !strcmp(path,"C:\\SYSTEM\\DOS\\FREEDOS.IMG")) ? bundled_bytes : DOSVM_SECTORS * 512u; }
int vfs_stat(struct vfs_table *table, const char *path, struct fat_entry *entry)
{
    (void)file_slot(table);
    if (!strcmp(path,"C:\\SYSTEM\\DOS\\FREEDOS.IMG") && !reference_present) return -ENOENT;
    if (!strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.IMG")) { bundled_scans++; if (!unified_present || !bundled_disk) return -ENOENT; if (bundled_error) return bundled_error; }
    if (fixture_path(path)) {
        CHECK(path[0] >= 'D' && path[0] <= 'Z');
        if (path[0] == 'D') workload_scans++;
        if (fixture_errors[path[0] - 'A']) return fixture_errors[path[0] - 'A'];
        if (!workload_disk || path[0] != workload_drive) return -ENOENT;
    }
    if (!strcmp(path,"C:\\GAMES\\CIUKIGAM.IMG")) { bundled_scans++; if (bundled_error) return bundled_error; if (!bundled_disk) return -ENOENT; }
    CHECK(base_path(path)); snprintf(last_base,sizeof(last_base),"%s",path); if (io_fails()) return -V86_EIO;
    memset(entry,0,sizeof(*entry)); entry->size=(uint32_t)base_bytes(path);
    if (bundled_directory && (!strcmp(path,"C:\\GAMES\\CIUKIGAM.IMG") || !strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.IMG"))) entry->attr=0x10;
    return 0;
}
int vfs_open(struct vfs_table *table, const char *path, unsigned access, enum vfs_share share, uint8_t attr)
{
    unsigned i=file_slot(table); CHECK(attr==0); if (io_fails()) return -V86_EIO;
    if (!strcmp(path,"C:\\TESTFLOP.IMG")) {
        CHECK((access==VFS_READ || access==(VFS_READ|VFS_WRITE)) && share==VFS_DENY_ALL);
        if (floppy_image_owner) return -FS_EACCES;
        floppy_image_owner=table; files[i].floppy_open=true; files[i].floppy_writable=access&VFS_WRITE;
        files[i].floppy_pos=0; handles++; return 3;
    }
    if (!strcmp(path,"C:\\SYSTEM\\DOS\\FREEDOS.SHA") || !strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.SHA")) {
        files[i].unified_identity=!strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.SHA");
        if (files[i].unified_identity ? unified_checksum_missing : reference_checksum_missing) return -ENOENT;
        CHECK(!files[i].identity_open && access==VFS_READ && share==VFS_DENY_WRITE);
        files[i].identity_open=true; handles++; return 2;
    }
    if ((!strcmp(path,"C:\\GAMES\\CIUKIGAM.IMG") || !strcmp(path,"C:\\SYSTEM\\DOS\\UNIFIED.IMG")) && bundled_open_error) return bundled_open_error;
    if (base_path(path)) { CHECK(access==VFS_READ && share==VFS_DENY_WRITE); files[i].base_open=true; files[i].base_bytes=base_bytes(path); files[i].base_sector=disk_base_sector; handles++; return 0; }
    CHECK(access==(VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE) && share==VFS_DENY_ALL && strstr(path,".COW"));
    snprintf(files[i].path,sizeof(files[i].path),"build/host/dosvm-cow-XXXXXX");
    int fd=mkstemp(files[i].path); CHECK(fd>=0); files[i].cow=fdopen(fd,"w+b"); CHECK(files[i].cow);
    files[i].cow_open=true; scratch++; handles++; return 1;
}
/* f3-51c content version of the open base. The fake models a VFS write
 * (write generation) whenever a test changes the base bytes: content
 * function and boot signature fold into the version, as do the fixture's
 * location (path), attachment, modification time and write counter. */
static uint64_t base_mount=1, base_writes;
static uint32_t base_location, base_mtime;
static int version_error;
static unsigned version_calls;
static void (*version_hook)(void);
int vfs_version_pin(struct vfs_table *t,int h,const struct vfs_file_version *v,struct vfs_version_pin *pin)
{ (void)t; (void)h; (void)v; *pin=(struct vfs_version_pin){0}; return 0; }
void vfs_version_unpin(struct vfs_version_pin *pin) { *pin=(struct vfs_version_pin){0}; }
int vfs_handle_version(struct vfs_table *table, int handle, struct vfs_file_version *out)
{
    unsigned i=file_slot(table); CHECK(handle==0 && files[i].base_open && out);
    version_calls++;
    if (version_hook) version_hook();
    if (version_error) return version_error;
    uint32_t path=0; for (const char *c=last_base;*c;c++) path=path*31u+(uint8_t)*c;
    memset(out,0,sizeof(*out));
    out->mount=base_mount; out->drive=(uint32_t)(last_base[0]-'A'); out->drive_generation=1;
    out->parent=path; out->index=base_location;
    out->first=(uint32_t)(uintptr_t)files[i].base_sector ^ (bad_signature ? 0x80000000u : 0);
    out->size=(uint32_t)files[i].base_bytes; out->write_date=(uint16_t)(base_mtime>>16); out->write_time=(uint16_t)base_mtime;
    out->write_generation=base_writes;
    return 0;
}
int vfs_close(struct vfs_table *table, int handle)
{ unsigned i=file_slot(table); if (handle==3) { CHECK(files[i].floppy_open && floppy_image_owner==table); files[i].floppy_open=false;floppy_image_owner=0; }
  else if (handle==0) { CHECK(files[i].base_open); files[i].base_open=false; } else if (handle==2) { CHECK(files[i].identity_open); files[i].identity_open=false; }
  else { CHECK(handle==1 && files[i].cow_open); files[i].cow_open=false; } handles--; return fail_close ? -V86_EIO : 0; }
int vfs_delete(struct vfs_table *table, const char *path)
{ unsigned i=file_slot(table); CHECK(strstr(path,".COW") && !files[i].cow_open); if (fail_delete) return -V86_EIO; CHECK(files[i].cow); CHECK(fclose(files[i].cow)==0 && unlink(files[i].path)==0); files[i].cow=0; scratch--; deletes++; return 0; }
int vfs_seek(struct vfs_table *table, int handle, int64_t offset, enum vfs_whence whence, uint64_t *position)
{ unsigned i=file_slot(table); disk_owned(table); CHECK(handle>=0 && (handle<=1 || handle==3) && whence==VFS_SEEK_SET && offset>=0); if (!handle) base_seeks++; if (io_fails()) return -V86_EIO; if(handle==3) files[i].floppy_pos=offset;else files[i].pos[handle]=offset; *position=offset; return 0; }
int vfs_handle_stat(struct vfs_table *table,int handle,struct fat_entry *entry,uint64_t *position)
{ unsigned i=file_slot(table); CHECK(handle==3);if(!files[i].floppy_open)return -FS_EBADF;
  if(entry){memset(entry,0,sizeof(*entry));entry->size=floppy_image_size;}if(position)*position=files[i].floppy_pos;return 0; }
/* A valid sparse FAT16 oracle; physical zero tails may be cut. */
static uint32_t managed_test_sectors = DOSVM_SECTORS;
static void synthetic_base_sector(uint32_t lba, void *data)
{
    uint8_t *b=data; memset(b,lba%251,512);
    if (lba) return;
    memset(b,0,512); b[0]=0xEE;
    fs_wr16(b+11,512); b[13]=managed_test_sectors>DOSVM_SECTORS ? 16 : 8;
    fs_wr16(b+14,73); b[16]=2; fs_wr16(b+17,512); b[21]=0xf8;
    fs_wr16(b+22,managed_test_sectors>DOSVM_SECTORS ? 256 : 128);
    fs_wr16(b+24,63); fs_wr16(b+26,16); fs_wr32(b+32,managed_test_sectors);
    fs_wr16(b+510,bad_signature ? 0 : 0xaa55);
}
int vfs_read(struct vfs_table *table, int handle, void *data, size_t bytes, size_t *done)
{
    unsigned i=file_slot(table); disk_owned(table);
    if (handle==3) {
        CHECK(files[i].floppy_open && files[i].floppy_pos+bytes<=floppy_image_size);
        if(io_fails())return -FS_EIO;
        *done=short_read ? bytes-1 : bytes;memcpy(data,floppy_image_bytes+files[i].floppy_pos,*done);files[i].floppy_pos+=*done;return 0;
    }
    if (handle==2) {
        CHECK(files[i].identity_open && bytes==66); *done=65;
        if (files[i].unified_identity && !unified_identity[0]) {
            /* Independent synthetic identity for ordinary window fixtures;
             * explicit identity tests provide their own sidecar bytes. */
            static uint64_t cached_size, cached_writes=UINT64_MAX;
            static void (*cached_sector)(uint32_t,void *);
            static bool cached_bad;
            static char hex[65];
            if (cached_size!=files[i].base_bytes || cached_sector!=files[i].base_sector ||
                cached_bad!=bad_signature || cached_writes!=base_writes) {
            struct sha256_ctx ctx; uint8_t sector[512], binary[32];
            sha256_init(&ctx);
            for (uint32_t lba=0;lba<files[i].base_bytes/512;lba++) {
                if (files[i].base_sector) files[i].base_sector(lba,sector);
                else synthetic_base_sector(lba,sector);
                sha256_update(&ctx,sector,sizeof(sector));
            }
            sha256_final(&ctx,binary); sha256_hex(binary,hex);
            cached_size=files[i].base_bytes; cached_sector=files[i].base_sector;
            cached_bad=bad_signature; cached_writes=base_writes;
            }
            memcpy(data,hex,64); ((char *)data)[64]='\n';
        } else memcpy(data,files[i].unified_identity ? unified_identity : reference_identity,65);
        return 0;
    }
    CHECK(bytes && !(bytes % 512) && bytes <= DOSVM_READ_SECTORS * 512u && (!handle || bytes == 512));
    disk_reads++;
    if (disk_read_hook) disk_read_hook();
    if (io_fails() || (fail_read_ahead && bytes > 512)) return -V86_EIO;
    *done=short_read ? 511 : bytes;
    if (!handle) {
        CHECK(files[i].pos[0]+bytes<=files[i].base_bytes);
        for (size_t at=0;at<bytes;at+=512) {
            uint32_t lba=(uint32_t)(files[i].pos[0]/512+at/512);
            if (files[i].base_sector) files[i].base_sector(lba,(uint8_t *)data+at);
            else synthetic_base_sector(lba,(uint8_t *)data+at);
        }
        if (!files[i].base_sector && !files[i].pos[0]) { ((uint8_t *)data)[0]=0xEE; ((uint8_t *)data)[510]=bad_signature ? 0 : 0x55; ((uint8_t *)data)[511]=0xAA; }
    }
    else { CHECK(fseek(files[i].cow,(long)files[i].pos[1],SEEK_SET)==0); CHECK(fread(data,1,*done,files[i].cow)==*done); }
    files[i].pos[handle]+=*done; /* as vfs_read: sequential reads continue */
    return 0;
}
int vfs_write(struct vfs_table *table, int handle, const void *data, size_t bytes, size_t *done)
{ unsigned i=file_slot(table); disk_owned(table);if(handle==3){CHECK(files[i].floppy_open && files[i].floppy_writable && files[i].floppy_pos+bytes<=floppy_image_size);if(io_fails())return -FS_EIO;*done=short_write ? bytes-1 : bytes;memcpy(floppy_image_bytes+files[i].floppy_pos,data,*done);files[i].floppy_pos+=*done;return 0;}
  CHECK(handle==1 && bytes==512); disk_writes++; if (io_fails()) return -V86_EIO; *done=short_write ? 511 : bytes; CHECK(fseek(files[i].cow,(long)files[i].pos[1],SEEK_SET)==0); CHECK(fwrite(data,1,*done,files[i].cow)==*done); return 0; }
int vfs_commit(struct vfs_table *table, int handle)
{ unsigned i=file_slot(table);if(handle==3){CHECK(files[i].floppy_open);return fail_commit ? -FS_EIO : 0;}
  CHECK(handle==1); commits++; if (fail_commit) return -V86_EIO; CHECK(fflush(files[i].cow)==0); return 0; }

static char last_record[256];
static char recent_records[8][256];
static unsigned records, guest_records, max_record;
static void (*diag_time_hook)(void);
static void (*evidence_hook)(void);
static bool evidence_active = true;
bool rec_active(void) { return evidence_active; }
static unsigned disk_records;
static char tracker_record[256], vm_start_record[256], game_launch_record[256], page_records[3][256];
static char fault_pc_record[256], fault_regs_record[256], fault_stack_record[256];
static unsigned fault_pc_records, fault_regs_records, fault_stack_records;
static char phase_rows[4][256]; /* fx-exitcost: vm_perf_phase rows */
static char cpu_row[256];       /* fx-oplpoll: the last vm_perf_cpu row */
static char share_row[256];     /* fx-wc2-pmflags: the last vm_perf_share row (oplw=) */
static char ems_row[256];       /* fx-wc2-ems: the last vm_perf_ems row */
static char pm_flags_row[256];  /* fx-t20-dospm: PM flags/PVI window counters */
static char if_rows[3][256];
static unsigned if_row_count;
static char pvi_rows[DOSVM_PVI_REFUSALS + 1][256];
static unsigned pvi_row_count;
static unsigned phase_row_count;
static void cad_capture(const char *wire); /* fx-dosvideo r2 (dosvm_dosvideo2_test.inc) */
static void mouse_row_capture(const char *wire); /* fx-war2cur (dosvm_war2cur_test.inc) */
void rec_diag_disk_bootlog(const char *probe,const char *fmt,...)
{
    char extra[240],wire[256]; va_list ap; va_start(ap,fmt);
    int n=vsnprintf(extra,sizeof(extra),fmt,ap); va_end(ap);
    CHECK(n>=0 && n<(int)sizeof(extra));
    n=snprintf(wire,sizeof(wire),"CIUKI_TEST v=1 run=00000000 seq=999999 probe=%s event=DATA %s",probe,extra);
    CHECK(n>0 && n<=240); disk_records++;
    if (strstr(extra, "group=vm_perf_tracker ")) strcpy(tracker_record, wire);
    if (strstr(extra, "group=vm_start ")) strcpy(vm_start_record, wire);
    if (strstr(extra, "group=vm_perf_page ")) strcpy(page_records[strstr(extra, "part=wait") ? 1 : strstr(extra, "part=cache") ? 2 : 0], wire);
    if (strstr(extra, "group=game_launch ")) strcpy(game_launch_record, wire);
    if (strstr(extra, "group=vm_fault_pc ")) { strcpy(fault_pc_record, wire); fault_pc_records++; }
    if (strstr(extra, "group=vm_fault ")) { strcpy(fault_regs_record, wire); fault_regs_records++; }
    if (strstr(extra, "group=vm_stack part=0 ")) { strcpy(fault_stack_record, wire); fault_stack_records++; }
    if (strstr(extra, "group=vm_perf_phase ")) strcpy(phase_rows[phase_row_count++ % 4], wire);
    if (strstr(extra, "group=vm_perf_cpu ")) strcpy(cpu_row, wire);
    if (strstr(extra, "group=vm_perf_share ")) strcpy(share_row, wire);
    if (strstr(extra, "group=vm_perf_ems ")) strcpy(ems_row, wire);
    if (strstr(extra, "group=vm_perf_pm_flags ")) strcpy(pm_flags_row, wire);
    if (strstr(extra, "group=vm_perf_if ")) strcpy(if_rows[if_row_count++ % ARRAY_SIZE(if_rows)], wire);
    if (strstr(extra, "group=vm_perf_pvi ")) strcpy(pvi_rows[pvi_row_count++ % ARRAY_SIZE(pvi_rows)], wire);
    cad_capture(wire); mouse_row_capture(wire);
    if ((unsigned)n > max_record) max_record = n;
}
void rec_emit(const char *probe, const char *event, const char *fmt, ...)
{
    char extra[240]; va_list ap; va_start(ap,fmt); int n=vsnprintf(extra,sizeof(extra),fmt,ap); va_end(ap);
    CHECK(n>=0 && n<(int)sizeof(extra) && (!strcmp(probe,"vm-boot") || !strcmp(probe,"vm-video") || !strcmp(probe,"vm-window") || !strcmp(probe,"vm-fullscreen") ||
          !strcmp(probe,"vm-game")));   /* f3-61b: the window path's owners */
    n=snprintf(last_record,sizeof(last_record),"CIUKI_TEST v=1 run=12345678 seq=%06u probe=%s event=%s %s",++records,probe,event,extra);
    CHECK(n>0 && n<=240); if ((unsigned)n>max_record) max_record=n;
    memcpy(recent_records[(records - 1) % 8], last_record, sizeof(last_record));
    if (strstr(extra,"group=guest ")) guest_records++;
    if (evidence_hook) { void (*hook)(void)=evidence_hook;evidence_hook=0;hook(); }
}
void rec_diag(const char *probe, const char *fmt, ...)
{
    if (!(g_boot.flags & (CBI_F_VERBOSE | CBI_F_DIAG_VERBOSE))) return;
    CHECK(cpu_flags & V86_IF);
    char extra[240]; va_list ap; va_start(ap,fmt);
    int n=vsnprintf(extra,sizeof(extra),fmt,ap); va_end(ap);
    CHECK(n>=0 && n<(int)sizeof(extra));
    rec_emit(probe,"DATA","%s",extra);
    if (diag_time_hook) diag_time_hook();
}
#include "../../src/kernel/vm/dosvm_pic.c"
#include "../../src/kernel/vm/v86.c"
/* Native controller-cache boundary: these monitor replays have no device.
 * Real HID/analog attachment and RC durations live in joystick/run.sh. */
void joystick_snapshot(const struct joystick_route *r, int32_t axes[4], uint8_t *mask, uint8_t *buttons)
{ (void)r; memset(axes, 0, 4 * sizeof(*axes)); *mask = *buttons = 0; }
#include "../../src/kernel/drivers/joystick_virtual.c"
#include "../../src/kernel/vm/dosvm_joystick.c"
#include "dosvm_work.inc"
static void *creation_cost_clear(void *p, int value, size_t n)
{ creation_cost_charge(n * 8000 / PAGE_SIZE); return memset(p, value, n); }
static void *creation_cost_copy(void *to, const void *from, size_t n)
{ creation_cost_charge(n * 8000 / PAGE_SIZE); return memcpy(to, from, n); }
static int creation_cost_map(struct aspace *as, uint32_t va, uint32_t phys, uint32_t flags)
{ creation_cost_charge(6000); return as_map(as, va, phys, flags); }
static uint8_t creation_cost_peek(const cvga_state *v, uint32_t at)
{ creation_cost_charge(2000); return cvga_peek_vram(v, at); }
static void creation_cost_store(cvga_state *v, uint32_t at, uint8_t byte)
{ creation_cost_charge(2000); cvga_write_vram(v, at, byte); }
#define memset creation_cost_clear
#define memcpy creation_cost_copy
#define as_map creation_cost_map
#define cvga_peek_vram creation_cost_peek
#define cvga_write_vram creation_cost_store
#include "../../src/kernel/vm/dosvm.c"
#include "dosvm_request_context.inc"
/* This historical transport models only transient files. Persistent title
 * storage has a production FAT/VFS harness in dos/persistent_saves_test.c;
 * here exercise the supported read-only system-volume launch path. */
void fs_service(void) { }
/* fx-dosc: a user window's desktop C: (namespace 0) in its own profile. The
 * transport chooses the answer: held by another window (the default, so every
 * older window case keeps its transient overlay), absent on a read-only
 * system volume, or a fresh production journal on the fake .COW file, with
 * desktop_spread rows replayed one per index page (a long-used C:). */
enum { DESKTOP_IN_USE, DESKTOP_READ_ONLY, DESKTOP_FRESH, DESKTOP_RO_JOURNAL, DESKTOP_REFUSED, DESKTOP_BUSY };
static unsigned desktop_store=DESKTOP_IN_USE, desktop_opens, desktop_spread;
static char desktop_path[DOS_SAVE_PATH];
static int desktop_read(void *arg,uint32_t at,void *out,unsigned n)
{
    struct dos_save_file *f=arg; uint64_t pos; size_t done=0;
    int e=vfs_seek(f->table,f->fd,at,VFS_SEEK_SET,&pos); if (!e) e=vfs_read(f->table,f->fd,out,n,&done);
    return e ? e : done==n ? 0 : -FS_EIO;
}
static int desktop_write(void *arg,uint32_t at,const void *in,unsigned n)
{
    struct dos_save_file *f=arg; uint64_t pos; size_t done=0;
    int e=vfs_seek(f->table,f->fd,at,VFS_SEEK_SET,&pos); if (!e) e=vfs_write(f->table,f->fd,in,n,&done);
    return e ? e : done==n ? 0 : -FS_EIO;
}
static int desktop_flush(void *arg) { struct dos_save_file *f=arg; return vfs_commit(f->table,f->fd); }
#include "dos/save_store_absent.inc"
int dos_save_store_open(struct dos_save_file *f,struct dos_save *s,const struct dos_save_identity *id,
                        const char *root,char path[DOS_SAVE_PATH],unsigned *archived)
{
    *archived=0; f->fd=-1; f->absent=true;
    snprintf(path,DOS_SAVE_PATH,"%s\\G%uK%u%s.COW",root,id->game,id->kernel,id->base);
    if (id->game==DOS_SAVE_DESKTOP) {
        CHECK(id->kernel==2 && (!strncmp(root,"C:\\Windows\\Profiles\\",20) || !strcmp(root,DOS_SAVE_ROOT)));
        desktop_opens++; snprintf(desktop_path,sizeof(desktop_path),"%s",path);
        if (desktop_store==DESKTOP_IN_USE) return -VFS_ESHARE; /* explicit VFS sharing conflict */
        if (desktop_store==DESKTOP_RO_JOURNAL || desktop_store==DESKTOP_REFUSED) return -FS_EACCES;
        if (desktop_store==DESKTOP_BUSY) return -FS_EBUSY;
        if (desktop_store==DESKTOP_READ_ONLY) return -FS_EROFS;
        f->fd=vfs_open(f->table,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
        if (f->fd<0) return f->fd;
        files[file_slot(f->table)].store=true; f->writable=true;
        struct dos_save_io io={desktop_read,desktop_write,desktop_flush,0,f};
        int e=dos_save_open(s,&io,id,0);
        uint8_t sector[512]; memset(sector,0x6b,sizeof(sector));
        for (unsigned i=0;!e && i<desktop_spread;i++) e=dos_save_write(s,i*1024u,sector);
        if (!e && desktop_spread) e=dos_save_commit(s,true);
        if (e) { dos_save_release(s); (void)vfs_close(f->table,f->fd); f->fd=-1; }
        return e;
    }
    (void)s; CHECK(!strcmp(root,DOS_SAVE_ROOT)); /* internal/bootstrap identities: machine namespace */
    return -FS_EROFS;
}
/* sec-k05: the scratch and title directories exist in this transport; the
 * identity adapter's host-view gate is never reached (no D:/E: here). */
static char last_mkdir[DOS_IDENTITY_PATH];
int vfs_mkdir(struct vfs_table *table,const char *path,uint8_t attr)
{
    (void)file_slot(table);
    CHECK(!attr && (!strcmp(path,"C:\\SYSTEM\\DOS") || !strcmp(path,"C:\\SYSTEM\\DOS\\SAVES") ||
          !strncmp(path,"C:\\Windows\\Profiles\\",20)) && strlen(path)<sizeof(last_mkdir));
    strcpy(last_mkdir,path);
    return -FS_EEXIST;
}
void vfs_lock(struct vfs *v,uint32_t mask) { (void)v; (void)mask; CHECK(false); }
void vfs_unlock(struct vfs *v) { (void)v; CHECK(false); }
#include "../../src/kernel/vm/dos_save.c"
#include "../../src/kernel/vm/dosvm_disk.c"
#include "../../src/kernel/vm/dosvm_bios.c"
#include "../../src/kernel/vm/dosvm_floppy.c"
#include "../../src/kernel/vm/floppy_model.c"
#include "../../src/kernel/drivers/floppy_media.c"
#include "../../src/kernel/vm/dosvm_pit.c"
#include "../../src/kernel/vm/dosvm_kbd.c"
#include "../../src/kernel/vm/dosvm_mouse.c"
#include "dosvm_uart_seams.inc"
#include "../../src/kernel/vm/uart16550.c"
#include "../../src/kernel/vm/dosvm_uart.c"
#include "../../src/kernel/vm/dosvm_xms.c"
#include "../../src/kernel/vm/dosvm_pool.c"
#include "../../src/kernel/vm/dosvm_umb.c"
#include "../../src/kernel/vm/dosvm_ems.c"
/* f3-02 production VGA adapter and native window boundary; fakes and cases
 * in dosvm_video_test.inc. The font table is generated from the asset the
 * VM ROM includes (scripts/test/host_kernel_tests.sh). */
#include "dosvm_font.inc"
/* Count interpreter entries from the monitor, not instructions in the
 * reference CPU. fx-war2lag bounds work for one recognized palette loop. */
static unsigned vga_decoder_calls;
static int vga_count_decode(cvx_cpu *cpu, const cvx_bus *bus, uint32_t budget, cvx_result *result)
{ vga_decoder_calls++; return cvx_execute(cpu,bus,budget,result); }
#define cvx_execute vga_count_decode
#include "../../src/kernel/vm/dosvm_vga.c"
#undef cvx_execute
#include "../../src/kernel/vm/dosvm_vga_vbe.c"
static unsigned program_calls;
static int program_result;
int dosvm_game_program(unsigned game,bool remove,uint32_t *size)
{ CHECK(game && game<=CIUKI_DOSVM_GAME_COUNT);(void)remove;program_calls++;*size=8192;return program_result; }
/* fx-4: the production inventory names its failed step; this fixture
 * reports the step/detail a case selects (dosvm_fx4_test.inc). */
static const char *program_step="fixture",*program_detail="none";
int dosvm_game_program_checked(unsigned game,bool remove,uint32_t *size,const char **step,const char **detail)
{
    int e=dosvm_game_program(game,remove,size);
    *step=e ? program_step : "none"; *detail=e ? program_detail : "none"; return e;
}
/* fx-4: zone-split free pages for the refusal record. The host models only
 * NORMAL (pmm_alloc_zone CHECKs it); a case may set the DMA figure. */
static uint32_t fake_dma_free_pages;
uint32_t pmm_zone_free(int zone) { return zone==ZONE_NORMAL ? pmm_free_count() : zone==ZONE_DMA ? fake_dma_free_pages : 0; }
/* sec-k05: the store the caller's identity names (own data only). */
static char game_data_root[DOS_IDENTITY_PATH];
static uint32_t game_data_uid;
int dosvm_game_data(unsigned game,unsigned op,struct ciuki_dosvm_command *c,const struct dos_identity *owner)
{
    CHECK(game<=CIUKI_DOSVM_GAME_COUNT && ((op>=14 && op<=16) || op==CIUKI_DOSVM_SAVE_MIGRATE) && owner && !owner->system);
    CHECK(!dos_identity_root(owner,DOS_ROOT_STORE,game_data_root,sizeof(game_data_root)));
    game_data_uid=owner->credential.uid;
    c->changed=1024; c->reason=DOS_SAVE_QUOTA; return 0;
}
#include "../../src/kernel/vm/dosvm_client.c"
int dosvm_save_versions(unsigned op,struct ciuki_dosvm_save_version *v,const struct dos_identity *owner)
{
    CHECK((op==CIUKI_DOSVM_SAVE_VERSIONS || op==CIUKI_DOSVM_SAVE_RESTORE) && owner && !owner->system);
    if (v->version!=1 || v->size!=sizeof(*v) || v->game>CIUKI_DOSVM_GAME_COUNT) return -EINVAL;
    CHECK(!dos_identity_root(owner,DOS_ROOT_STORE,game_data_root,sizeof(game_data_root)));
    game_data_uid=owner->credential.uid; v->bytes=1024; return 0;
}
static unsigned title_lists,title_pages;
int dosvm_titles_list(const struct dos_identity *owner,uint32_t text,uint32_t cap,uint32_t *bytes,uint32_t *count,uint32_t *journal)
{
    CHECK(owner && cap>=16);(void)text;title_lists++;*bytes=63;*count=9;*journal=1;return 0;
}
int dosvm_titles_page(const struct dos_identity *owner,uint32_t text,uint32_t cap,uint32_t *bytes,uint32_t *count,uint32_t *journal,const char *after,uint32_t *more)
{
    CHECK(owner && cap>=16);(void)text;title_pages++;
    CHECK(!*after || !strcmp(after,"EIGHT"));*count=*after ? 1 : 8;*more=*after ? 0 : 1;*bytes=100;*journal=1;return 0;
}
#include "../../src/kernel/vm/vga_hardware.c"
#include "../../src/kernel/core/power_quiesce.c"
#include "../../src/kernel/vm/dosvm_fullscreen.c"
#include "../../src/kernel/vm/dosvm_dma.c"
#include "../../src/kernel/vm/dosvm_opl.c"
#include "../../src/kernel/vm/dosvm_sb16.c"
#undef cvga_write_vram
#undef cvga_peek_vram
#undef as_map
#undef memcpy
#undef memset
#include "../../src/kernel/vm/dos_identity.c"
#include "dosvm_network_seams.inc"
#include "../../src/kernel/vm/dpmi_desc.c"
#include "../../src/kernel/vm/dpmi_switch.c"
#include "../../src/kernel/vm/dpmi_dispatch.c"
#include "../../src/kernel/vm/dpmi_dos.c"
#include "../../src/kernel/vm/dpmi.c"
#include "dosvm_paging_model.inc"

/* f3-46: physical pages a VM owns now (the pool only while resident). */
static unsigned vm_owned_pages(const struct dosvm *v)
{
    return DOSVM_PAGES + v->memory.pool.resident + v->memory.pool.dir_pages + v->as.tables + 1 +
           v->audio.q.page_count + v->read_pages + v->save.index_pages + v->save.buffer_pages;
}
static struct dosvm *create(void)
{ struct dosvm *v; struct dosvm_config c={.commitment=DOSVM_LOW_CAP}; CHECK(dosvm_create(&c,&v)==0 && v); CHECK(v->info.state==DOSVM_CREATING && v->info.resident<=DOSVM_LOW_CAP); return v; }
/* Teardown of synthetic workloads explicitly completes them before closing;
 * active-window CLOSE refusal is tested separately in dosvm_video_test.inc. */
static int dosvm_call(unsigned,struct ciuki_dosvm_command *,uint32_t);
static int finish_test_vm(struct ciuki_dosvm_command *c,unsigned bytes)
{
    CHECK(!dosvm_stop((struct dosvm_key){c->id,c->generation},DOSVM_EXIT));
    return dosvm_call(CIUKI_DOSVM_CLOSE,c,bytes);
}
static unsigned slot_storage_pages(void)
{ return PAGE_ALIGN_UP(sizeof(*slots)*DOSVM_LIMIT)/PAGE_SIZE; }
static void empty(void)
{ struct dosvm_ledger l; dosvm_snapshot(&l); CHECK(!l.vms && !l.pages && !l.tasks && !l.handles && !l.devices && !l.resident && !l.reserved); CHECK(used_pages==slot_storage_pages() && !heap_blocks && !handles && !tables && !scratch && !g_task_count && !g_user_mappings); for (unsigned i=0;i<DOSVM_LIMIT;i++) CHECK(!slots[i].disk_busy); }
static void init_slot_storage(void)
{
    CHECK(!slots && !used_pages);
    unsigned before = allocation_calls;
    struct dosvm_ledger ledger;
    dosvm_snapshot(&ledger); CHECK(!ledger.vms && !ledger.pages && !ledger.reserved);
    CHECK(!dosvm_lookup((struct dosvm_key){1,1}) && !owner(&caller));
    CHECK(!dosvm_task_audio_irq() && !dosvm_task_focus() && !dosvm_task_present());
    uint32_t generation = 0;
    CHECK(!dosvm_clock_turn(0,&generation));
    dosvm_tick(); dosvm_disk_poll(); dosvm_task_switch(&caller);
    CHECK(!dosvm_game_remove_reserve(1)); dosvm_game_remove_release(1);
    struct dosvm *v = (void *)1;
    CHECK(dosvm_create(0,&v)==-ENOMEM && !v && allocation_calls==before);
    fail_at = allocation_calls + 1;
    CHECK(dosvm_init()==-ENOMEM && !slots && !used_pages);
    fail_at = 0;
    CHECK(dosvm_init()==0 && slots);
    uint32_t phys = V2P(slots), pages = slot_storage_pages();
    CHECK(phys>=0x1000000 && !(phys&(PAGE_SIZE-1)) && used_pages==pages);
    CHECK(!((uintptr_t)slots%_Alignof(struct dosvm)));
    bool zero = true;
    for (size_t at=0;at<sizeof(*slots)*DOSVM_LIMIT;at++) if (((uint8_t *)slots)[at]) zero = false;
    CHECK(zero);
    for (uint32_t p=phys/PAGE_SIZE;p<phys/PAGE_SIZE+pages;p++) CHECK(allocated[p] && page_owner[p]==MM_KERNEL);
    before = allocation_calls;
    struct dosvm *storage = slots;
    CHECK(!dosvm_init() && slots==storage && allocation_calls==before);
    dosvm_tick(); dosvm_disk_poll(); CHECK(allocation_calls==before);
    empty();
}
static void destroy(struct dosvm *v, bool forced)
{ struct dosvm_key key=dosvm_key(v); CHECK(dosvm_destroy(key,forced)==0); CHECK(dosvm_destroy(key,forced)==0 && !dosvm_valid(key) && !dosvm_keyboard(key,'X') && !dosvm_irq_raise(key,0)); }
static void line(struct dosvm *v, const char *text)
{ while (*text) CHECK(dosvm_record_byte(v,*text++)==0); CHECK(dosvm_record_byte(v,10)==0); }
static void test_admission(void)
{
    struct dosvm_admission a;
    const uint64_t minimum = (uint64_t)DOSVM_LOW_CAP + DOSVM_HEADROOM;
    CHECK(dosvm_admit(minimum,0,0,DOSVM_LOW_CAP,&a) && a.outstanding_bytes==0 && a.headroom_bytes==DOSVM_HEADROOM);
    CHECK(!dosvm_admit(minimum-1,0,0,DOSVM_LOW_CAP,&a));
    CHECK(dosvm_admit(minimum+(7ull<<20),8ull<<20,1ull<<20,DOSVM_LOW_CAP,&a) && a.outstanding_bytes==(7ull<<20));
    CHECK(!dosvm_admit(minimum+(7ull<<20)-1,8ull<<20,1ull<<20,DOSVM_LOW_CAP,0));
    const uint64_t maximum = (uint64_t)DOSVM_RESIDENT_CAP + DOSVM_HEADROOM;
    CHECK(dosvm_admit(maximum,0,0,DOSVM_RESIDENT_CAP,&a));
    CHECK(!dosvm_admit(maximum-1,0,0,DOSVM_RESIDENT_CAP,&a));
    CHECK(dosvm_admit(maximum+(7ull<<20),8ull<<20,1ull<<20,DOSVM_RESIDENT_CAP,&a));
    CHECK(!dosvm_admit(maximum+(7ull<<20)-1,8ull<<20,1ull<<20,DOSVM_RESIDENT_CAP,&a));
    CHECK(!dosvm_admit(UINT64_MAX,1,2,DOSVM_LOW_CAP,0));
    CHECK(!dosvm_admit(UINT64_MAX,0,0,DOSVM_LOW_CAP-1,0));
    CHECK(!dosvm_admit(UINT64_MAX,0,0,DOSVM_RESIDENT_CAP+4096,0));
}
static void test_creation_failures(void)
{
    allocation_calls=0; struct dosvm *v=create(); unsigned allocations=allocation_calls; destroy(v,true); empty();
    for (unsigned i=1;i<=allocations;i++) { allocation_calls=0; fail_at=i; v=(void *)1; CHECK(dosvm_create(0,&v)==-ENOMEM && !v); fail_at=0; empty(); }
    for (unsigned i=1;i<=4;i++) { io_calls=0; io_fail_at=i; CHECK(dosvm_create(0,&v)<0 && !v); io_fail_at=0; empty(); }
    store.stopped=true; CHECK(dosvm_create(0,&v)<0 && !v); store.stopped=false; empty();
    v=create(); bad_signature=true; CHECK(dosvm_boot(v)<0 && v->info.state==DOSVM_CREATING); bad_signature=false; destroy(v,true); empty();
    printf("DOS creation failures: %u allocation sites + 4 VFS sites unwound\n",allocations);
}
static void test_memory_disk(void)
{
    struct dosvm *a=create(), *b=create(); uint8_t bytes[512], got[512]; memset(bytes,0x7B,sizeof(bytes));
    CHECK(a->frames[0]>=0x1000000 && a->frames[1]!=a->frames[0]+4096);
    CHECK(dosvm_write(a,0xFFF,bytes,sizeof(bytes))==0 && dosvm_read(a,0xFFF,got,sizeof(got))==0 && !memcmp(bytes,got,512));
    CHECK(dosvm_read(b,0xFFF,got,512)==0 && memcmp(bytes,got,512));
    CHECK(!dosvm_range(a,0x10FFEF,2,true) && !dosvm_range(a,UINT32_MAX,512,true));
    CHECK(dosvm_write(a,0xF0000,bytes,1)==-EFAULT);
    CHECK(dosvm_write(a,0xBFFF0,bytes,32)==-EFAULT); CHECK(dosvm_read(a,0xBFFF0,got,16)==0 && got[0]==0x20 && got[1]==0x07); /* f3-02: cleared mode 3 text cell through the VGA model */
    uint32_t x=0x12345678,y=0; CHECK(dosvm_write(a,0,&x,4)==0 && dosvm_set_a20(a,false)==0);
    CHECK(dosvm_read(a,0x100000,&y,4)==0 && y==x); CHECK(dosvm_set_a20(a,true)==0 && dosvm_read(a,0x100000,&y,4)==0 && !y);
    /* fx-d2adv2: same 32-byte read spans ROM/HMA with A20 on and
     * ROM/low-memory with A20 off, using production mappings/copies. */
    uint8_t saved_low[16],saved_hma[16],rom[16],cross[32];
    CHECK(!dosvm_read(a,0,saved_low,16) && !dosvm_read(a,0x100000,saved_hma,16));
    CHECK(!dosvm_read(a,0xffff0,rom,16));
    memset(bytes,0x39,16); CHECK(!dosvm_write(a,0,bytes,16));
    memset(bytes,0xc6,16); CHECK(!dosvm_write(a,0x100000,bytes,16));
    for (unsigned enabled=0;enabled<2;enabled++) {
        CHECK(!dosvm_set_a20(a,enabled));
        CHECK(!dosvm_read(a,0xffff0,cross,sizeof(cross)) && !memcmp(cross,rom,16));
        for (unsigned i=16;i<32;i++) CHECK(cross[i]==(enabled ? 0xc6 : 0x39));
        CHECK(dosvm_write(a,0xffff0,bytes,32)==-EFAULT);
        CHECK(!dosvm_read(a,0xffff0,got,32) && !memcmp(got,cross,32));
        CHECK(dosvm_range(a,0x10ffe0,16,true) && !dosvm_range(a,0x10ffe0,17,true));
        memset(bytes,0x5a,17); CHECK(!dosvm_write(a,0x10ffe0,bytes,16));
        CHECK(dosvm_write(a,0x10ffe0,bytes,17)==-EFAULT);
        CHECK(!dosvm_read(a,0x10ffe0,got,16) && !memcmp(got,bytes,16));
    }
    CHECK(!dosvm_write(a,0,saved_low,16) && !dosvm_write(a,0x100000,saved_hma,16));
    memset(bytes,0x7b,sizeof(bytes));
    puts("fx-d2adv2 dosvm: PASS A20 crossing, ROM permissions, exact upper bound");
    CHECK(dosvm_disk_write(a,77,bytes)==0 && dosvm_disk_read(a,77,got)==0 && !memcmp(bytes,got,512));
    CHECK(dosvm_disk_read(b,77,got)==0 && memcmp(bytes,got,512));
    memset(bytes,0x42,512); CHECK(dosvm_disk_write(a,77,bytes)==0 && a->sector_count==1);
    short_write=true; CHECK(dosvm_disk_write(a,78,bytes)<0 && a->sector_count==1); short_write=false;
    CHECK(dosvm_disk_read(a,78,got)==0 && got[0]==78);
    short_read=true; CHECK(dosvm_disk_read(a,128,got)<0); short_read=false;
    CHECK(dosvm_disk_write(a,DOSVM_SECTORS,bytes)==-EINVAL);
    for (unsigned i=0;i<DOSVM_OVERLAY_SECTORS;i++) if (i!=77) CHECK(dosvm_disk_write(a,i,bytes)==0);
    unsigned issued=disk_writes; CHECK(dosvm_disk_write(a,1024,bytes)==-ENOSPC && disk_writes==issued);
    CHECK(dosvm_set_a20(a,false)==0); destroy(a,true); CHECK(a->info.data_loss); destroy(b,false); empty();
}
static struct v86_frame disk_frame(unsigned ax)
{ return (struct v86_frame){.tf={.eax=ax,.edx=0x80,.ecx=1,.ebx=0xFFF,.eflags=V86_VM|V86_IF|2},.es=0x1000,.ds=0x2000}; }
static void test_bios_bounds(void)
{
    struct dosvm *v=create(); struct v86_frame f=disk_frame(0x0202); uint8_t data[1024];
    CHECK(dosvm_bios(v,&f,0x13)==0 && !(f.tf.eflags&V86_CF)); CHECK(dosvm_read(v,0x10FFF,data,1024)==0 && data[510]==0x55 && data[512]==1);
    unsigned reads=disk_reads,writes=disk_writes;
    f=disk_frame(0x0201); f.tf.edx=0x81; CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_reads==reads);
    f=disk_frame(0x0202); f.tf.ebx=0xFFFF; CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_reads==reads);
    f=disk_frame(0x0201); f.es=0xF000; CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_reads==reads);
    f=disk_frame(0x0300); CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_writes==writes);
    uint8_t dap[16]={16,0,2,0,0xFF,0x0F,0,0x10,0xFE,0xFF,3,0,0,0,0,0};
    CHECK(dosvm_write(v,0x20000,dap,16)==0); f=disk_frame(0x4200); CHECK(!dosvm_bios(v,&f,0x13) && !(f.tf.eflags&V86_CF) && disk_reads==reads+1);
    CHECK(!dosvm_read(v,0x10FFF,data,1024) && data[0]==(DOSVM_SECTORS-2)%251 && data[512]==(DOSVM_SECTORS-1)%251);
    reads=disk_reads; dap[2]=3; CHECK(dosvm_write(v,0x20000,dap,16)==0); f=disk_frame(0x4200); CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_reads==reads);
    CHECK(dosvm_read(v,0x20000,data,16)==0 && data[2]==3);
    dap[2]=1; dap[12]=1; CHECK(dosvm_write(v,0x20000,dap,16)==0); f=disk_frame(0x4300); CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_writes==writes);
    dap[12]=0; dap[0]=24; CHECK(dosvm_write(v,0x20000,dap,16)==0); f=disk_frame(0x4200); CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.eflags&V86_CF) && disk_reads==reads);
    f=disk_frame(0x0800); CHECK(!dosvm_bios(v,&f,0x13) && (f.tf.ecx&63)==63 && (f.tf.edx>>8)==15);
    f=disk_frame(0x4100); f.tf.ebx=0x55AA; CHECK(!dosvm_bios(v,&f,0x13) && (uint16_t)f.tf.ebx==0xAA55);
    f=disk_frame(0xE820); CHECK(!dosvm_bios(v,&f,0x15) && (f.tf.eflags&V86_CF));
    v->clock_ms=3661000; f=disk_frame(0x0200); CHECK(!dosvm_bios(v,&f,0x1A) && f.tf.ecx==0x0101 && f.tf.edx==0x0100);
    v->clock_ms=86400000; f=disk_frame(0x0400); CHECK(!dosvm_bios(v,&f,0x1A) && f.tf.ecx==0x2026 && f.tf.edx==0x1012);
    /* Exercise the actual guest INT -> ROM service -> IRET convention,
     * including carry propagation into the original saved FLAGS. */
    const uint8_t instruction[]={0xCD,0x13}; CHECK(!dosvm_write(v,0x2000,instruction,2));
    f=disk_frame(0x0201); f.tf.cs=0; f.tf.eip=0x2000; f.tf.user_ss=0; f.tf.user_esp=0x3000; f.tf.edx=0x81;
    v->monitor.state=V86_RUNNING; v->monitor.vif=true;
    CHECK(!v86_emulate(&v->monitor,&f) && f.tf.cs==0xF000 && f.tf.eip==0x130);
    CHECK(!v86_emulate(&v->monitor,&f) && f.tf.eip==0x132 && (f.tf.eflags&V86_CF));
    CHECK(!v86_emulate(&v->monitor,&f) && f.tf.cs==0 && f.tf.eip==0x2002 && f.tf.user_esp==0x3000 && v->monitor.vif && (f.tf.eflags&V86_CF));
    destroy(v,false); empty();
}
static int port_handler(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{ CHECK(v && port==0x300 && width==4 && !write && arg==(void *)7); *value=0xBEEF; return 0; }
static struct dosvm *waiting;
static void enqueue_key(void) { CHECK(dosvm_keyboard(dosvm_key(waiting),0x1E61)); sleep_hook=0; }
static void test_area_runtime_records(void)
{
    struct dosvm *v=create();CHECK(!dosvm_boot(v));
    line(v,"AREAIDLE BEGIN");
    CHECK(dosvm_input_focus(v->info.key,true));
    g_ticks+=1000;line(v,"AREAIDLE TICK");CHECK(!v->area_runtime.background_ticks);
    CHECK(dosvm_input_focus(v->info.key,false));
    g_ticks+=1000;line(v,"AREAIDLE TICK");
    v->fullscreen_pause=true;g_ticks+=1000;line(v,"AREAIDLE TICK");
    CHECK(v->area_runtime.background_ticks==1);
    v->fullscreen_pause=false;g_ticks+=1000;line(v,"AREAIDLE TICK");
    v->idle.count[DOSVM_IDLE_16]=100;line(v,"AREAIDLE POLL");
    v->idle.count[DOSVM_IDLE_16]++;line(v,"AREAIDLE PASS");
    CHECK(strstr(area_runtime_log,"result=pass background_ticks=2 idle16=1 sensitivity=50"));
    CHECK(strstr(area_proof_log,"fixture=AREAIDLE result=pass"));
    line(v,"AREAIDLE PASS");CHECK(strstr(area_runtime_log,"result=fail"));
    line(v,"AREAIDLE BEGIN");line(v,"AREAIDLE POLL");
    line(v,"AREAIDLE PASS");CHECK(strstr(area_runtime_log,"result=fail"));
    const char *names[]={"AREAIN","AREALFN"};
    for(unsigned i=0;i<ARRAY_SIZE(names);i++) {
        char text[32];snprintf(text,sizeof(text),"%s PASS",names[i]);line(v,text);
        CHECK(strstr(area_proof_log,names[i]) && strstr(area_proof_log,"result=pass"));
        snprintf(text,sizeof(text),"%s FAIL",names[i]);line(v,text);
        CHECK(strstr(area_proof_log,names[i]) && strstr(area_proof_log,"result=fail"));
    }
    destroy(v,true);empty();
    puts("PASS cx5 production DOS record routing: focus/pause/idle deltas, missing progress and replay refusal");
}
static void test_lifecycle_records(void)
{
    struct dosvm *v=create(); struct dosvm_key expired=dosvm_key(v); CHECK(dosvm_boot(v)==0 && v->info.state==DOSVM_BOOTING && !(v->frame.tf.eflags&0x3000));
    g_ticks+=1000; line(v,"DOSREADY 05.00 free=8000 C\r"); CHECK(v->info.dos_ready && v->info.free_paragraphs==0x8000 && v->info.drive==2 && v->info.state==DOSVM_RUNNABLE);
    unsigned count=guest_records; line(v,"CIUKI_TEST event=END status=PASS"); CHECK(guest_records==count+1 && strstr(last_record,"group=guest") && !strstr(last_record,"status=PASS"));
    for(unsigned i=0;i<80;i++) CHECK(!dosvm_record_byte(v,'X')); CHECK(!dosvm_record_byte(v,10)); CHECK(strstr(last_record,"part=2 parts=2"));
    count=guest_records; for(unsigned i=0;i<81;i++) CHECK(!dosvm_record_byte(v,'X')); CHECK(!dosvm_record_byte(v,10)); CHECK(guest_records==count);
    CHECK(!dosvm_record_byte(v,1)); line(v,"invalid"); CHECK(guest_records==count);
    unsigned accepted=v->info.guest_records; for(unsigned i=0;i<20;i++) line(v,"bounded"); CHECK(v->info.guest_records==16 && v->info.dropped_records>=9 && accepted<16);
    g_ticks+=1000; line(v,"new-window"); CHECK(v->info.guest_records==17);
    struct v86_frame peek={.tf={.eax=0x100}};
    input_next=(struct input_event){.type=INPUT_TEXT,.code='q',.tick=v->input_since-1}; input_pending=true;
    CHECK(!dosvm_bios(v,&peek,0x16) && (peek.tf.eflags&V86_ZF) && !v->key_count && !input_pending);
    input_next.tick=g_ticks; input_pending=true; peek.tf.eax=0x100;
    CHECK(!dosvm_bios(v,&peek,0x16) && peek.tf.eax=='q' && v->key_count==1 && !(peek.tf.eflags&V86_ZF));
    peek.tf.eax=0; CHECK(!dosvm_bios(v,&peek,0x16) && peek.tf.eax=='q' && !v->key_count);
    uint32_t value=0; CHECK(v86_io(&v->monitor,0x1F0,4,false,&value)==0 && value==UINT32_MAX);
    CHECK(!dosvm_port_register(expired,0x300,0x300,port_handler,(void *)7)); CHECK(!v86_io(&v->monitor,0x300,4,false,&value) && value==0xBEEF);
    CHECK(dosvm_port_register(expired,0x300,0x301,port_handler,0)<0 && dosvm_port_register(expired,0x20,0x20,port_handler,0)<0); CHECK(!dosvm_port_unregister(expired,0x300));
    struct v86_frame f={0}; waiting=v; sleep_hook=enqueue_key; unsigned progress=native_progress;
    CHECK(!dosvm_bios(v,&f,0x16) && f.tf.eax==0x1E61 && native_progress>progress && v->info.state==DOSVM_RUNNABLE);
    CHECK(dosvm_keyboard(expired,0x3062)); f.tf.eax=0x100; CHECK(!dosvm_bios(v,&f,0x16) && f.tf.eax==0x3062 && v->key_count==1);
    lifecycle_stop[0]=lifecycle_cleanup[0]=0;
    unsigned pc_before=fault_pc_records, regs_before=fault_regs_records, stack_before=fault_stack_records;
    /* Hardware boots have no active probe, and a full verbose queue must
     * not consume the fault's protected register/first-stack publications. */
    bool was_active=evidence_active; uint32_t boot_flags=g_boot.flags;
    evidence_active=false; g_boot.flags=0;
    v->deferred_trace.count=ARRAY_SIZE(v->deferred_trace.line);
    v->frame.tf.eax=0x1234;
    v->frame.tf.user_ss=0x1000; v->frame.tf.user_esp=0x8000;
    const uint16_t stack_words[2]={0xCAFE,0xBEEF};
    CHECK(!dosvm_write(v,0x18000,stack_words,sizeof(stack_words)));
    run_worker(v); CHECK(v->info.state==DOSVM_STOPPING && v->info.reason==DOSVM_FAULT && v->info.fault_vector==13);
    CHECK(fault_pc_records==pc_before+1 && fault_regs_records==regs_before+1 && fault_stack_records==stack_before+1);
    CHECK(strstr(fault_pc_record,"depth=0 kind=0 flags=0") &&
          strstr(fault_regs_record,"group=vm_fault pm=0 ax=1234") &&
          strstr(fault_stack_record,"words=cafe,beef,"));
    evidence_active=was_active; g_boot.flags=boot_flags;
    CHECK(strstr(lifecycle_stop,"stage=stop vm=") && strstr(lifecycle_stop,"vector=13 eip="));
    destroy(v,true); empty();
    CHECK(strstr(lifecycle_cleanup,"stage=cleanup vm=") && strstr(lifecycle_cleanup,"result=0") && strstr(lifecycle_cleanup,"retained=0"));
    struct dosvm *next=create(); CHECK(dosvm_key(next).id==expired.id && dosvm_key(next).generation!=expired.generation && !dosvm_keyboard(expired,'X'));
    CHECK(!dosvm_boot(next)); value=1; CHECK(!v86_io(&next->monitor,0x92,1,true,&value) && next->info.reason==DOSVM_RESET); destroy(next,true); empty();
    /* OUT hands the handler the whole EAX: a dirty AH must not hide the command byte (QEMU 2026-10-11). */
    next=create(); CHECK(!dosvm_boot(next)); CHECK(!dosvm_set_a20(next,false)); value=0xFFD1; CHECK(!v86_io(&next->monitor,0x64,1,true,&value)); value=0xFF03; CHECK(!v86_io(&next->monitor,0x60,1,true,&value) && next->a20);
    value=0xFFD0; CHECK(!v86_io(&next->monitor,0x64,1,true,&value)); value=0; CHECK(!v86_io(&next->monitor,0x64,1,false,&value) && (value&1));
    value=0; CHECK(!v86_io(&next->monitor,0x60,1,false,&value) && (value&2)); value=0; CHECK(!v86_io(&next->monitor,0x64,1,false,&value) && !(value&1));
    value=0xFF00; CHECK(!v86_io(&next->monitor,DOSVM_CONTROL_PORT,1,true,&value) && next->info.state==DOSVM_STOPPING && next->info.reason==DOSVM_EXIT); destroy(next,true); empty();
    next=create(); CHECK(!dosvm_boot(next)); next->monitor.vif=false; next->boot_deadline=g_ticks+2;
    guest_halt=true; run_worker(next); guest_halt=false;
    CHECK(next->info.reason==DOSVM_TIMEOUT && next->info.state==DOSVM_STOPPING); destroy(next,true); empty();
}
static void test_cleanup_errors(void)
{
    struct dosvm *files=create(); simulated_file_cleanup=-VFS_ECANCELLED;
    CHECK(dosvm_destroy(dosvm_key(files),true)==-VFS_ECANCELLED);
    CHECK(files->info.state==DOSVM_DEAD && files->info.cleanup_error==-VFS_ECANCELLED);
    simulated_file_cleanup=0; empty();
    struct dosvm *retained=create(); uint8_t acknowledged[512]={9};
    CHECK(!dosvm_disk_write(retained,5,acknowledged));
    simulated_file_error=-VFS_ETIMEOUT;
    CHECK(dosvm_destroy(dosvm_key(retained),false)==-VFS_ETIMEOUT);
    CHECK(retained->info.state==DOSVM_STOPPING && !retained->info.data_loss &&
        retained->overlay_open && used_pages && handles && tables);
    simulated_file_error=0; destroy(retained,false); empty();
    struct dosvm *v=create(); uint8_t sector[512]={7}; CHECK(!dosvm_disk_write(v,5,sector)); unsigned committed=commits;
    fail_delete=true; CHECK(dosvm_destroy(dosvm_key(v),false)==-V86_EIO && v->info.state==DOSVM_STOPPING && used_pages==slot_storage_pages() && !handles && scratch==1 && tables==1 && commits==committed+1);
    fail_delete=false; destroy(v,false); empty();
    v=create(); CHECK(!dosvm_disk_write(v,5,sector)); fail_commit=true; CHECK(dosvm_destroy(dosvm_key(v),false)==-V86_EIO && v->info.data_loss && v->info.state==DOSVM_DEAD); fail_commit=false; empty();
    v=create(); fail_close=true; CHECK(dosvm_destroy(dosvm_key(v),true)==-V86_EIO && v->info.state==DOSVM_DEAD); fail_close=false; empty();
    v=create(); CHECK(!dosvm_disk_write(v,5,sector)); committed=commits; destroy(v,true); CHECK(commits==committed && v->info.data_loss); empty();
}
static struct v86_frame xf(unsigned ah, unsigned dx)
{ return (struct v86_frame){.tf={.eax=ah<<8,.edx=dx,.eflags=V86_VM|V86_IF|2}}; }
static struct v86_frame ef(unsigned ax, unsigned dx, unsigned bx)
{ return (struct v86_frame){.tf={.eax=ax,.edx=dx,.ebx=bx,.eflags=V86_VM|V86_IF|2}}; }
#define AX(f) ((f).tf.eax&0xFFFFu)
#define BX(f) ((f).tf.ebx&0xFFFFu)
#define DX(f) ((f).tf.edx&0xFFFFu)
#define XMS(v,f) (!dosvm_xms((v),&(f)))
#define EMS(v,f) (!dosvm_ems((v),&(f)))
#define EMSERR(f) (((f).tf.eax>>8)&255u)
/* f3-03 memory services (lead, 2026-10-11): XMS/EMS/UMB state machines and the
 * move/resize validators against the fake VM memory; windows are page aliases. */
/* f3-46: the same state machines over the locked (eager, resident) and the
 * default paged pool; only residency differs (aliases resolve on access). */
static void test_memory_services(bool locked)
{
    struct dosvm *v; struct dosvm_config c={.commitment=DOSVM_LOW_CAP+4u*1024*1024,.memory_locked=locked};
    CHECK(dosvm_create(&c,&v)==0 && v && v->memory.quota==4u*1024*1024 && v->info.pool_quota==v->memory.quota && !v->info.pool_used);
    for (uint32_t off=0;off<v->memory.quota;off+=PAGE_SIZE) CHECK(!!as_lookup(&v->as,VM_POOL_BASE+off,0)==locked);
    CHECK(v->memory.pool.resident==(locked ? v->memory.quota/PAGE_SIZE : 0) && v->info.pool_locked==locked);
    /* fx-biomquit: unaliased frame windows map the VM's own low pages (the
     * memory behind the window), never a not-present page. */
    for (unsigned i=0;i<16;i++) CHECK(as_lookup(&v->as,0xE0000+i*PAGE_SIZE,0)==v->frames[0xE0+i] && !v->memory.pool.window[i]);
    CHECK(as_lookup(&v->as,0xC8000,0)==v->frames[0xC8] && v->memory.frame_segment==0xE000 && v->memory.umb_enabled);
    struct v86_frame f;
    f=xf(0,0); CHECK(XMS(v,f) && AX(f)==0x300 && BX(f)==0x100 && DX(f)==1);
    /* XMS installation check at the V86 INT 2Fh trap, in front of the guest's
     * chain: a DOS handler that returns AH=43h unchained (FreeDOS int2f.asm)
     * must not hide XMS (DOSMEM, Wolfenstein 3-D). Other functions reflect. */
    uint32_t vector2f; CHECK(!dosvm_read(v,0x2F*4,&vector2f,4));
    CHECK(!dosvm_write(v,0x2F*4,&(uint32_t){0x12340000u},4));
    f=ef(0x4300,0,0); CHECK(!interrupt_dispatch(v,&f,0x2F) && (f.tf.eax&0xFFFFu)==0x4380);
    f=ef(0x4310,0,0x5555); f.es=0x1111; CHECK(!interrupt_dispatch(v,&f,0x2F) && f.es==VM_XMS_SEG && BX(f)==0);
    f=ef(0x4300,0,0); CHECK(!dosvm_xms_multiplex(v,&f) && (f.tf.eax&255)==0x80);
    f=ef(0x4301,0,0); CHECK(dosvm_xms_multiplex(v,&f)==-ENOSYS && AX(f)==0x4301);
    f=ef(0x1600,0,0); CHECK(dosvm_xms_multiplex(v,&f)==-ENOSYS);
    CHECK(!dosvm_write(v,0x2F*4,&vector2f,4));
    f=xf(1,0xFFFF); CHECK(XMS(v,f) && AX(f)==1 && v->memory.hma);
    f=xf(1,0xFFFF); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0x91);
    f=xf(2,0); CHECK(XMS(v,f) && AX(f)==1 && !v->memory.hma);
    f=xf(2,0); CHECK(XMS(v,f) && (f.tf.ebx&255)==0x93);
    f=xf(3,0); CHECK(XMS(v,f) && AX(f)==1 && v->a20 && v->memory.global_a20==1);
    f=xf(5,0); CHECK(XMS(v,f) && AX(f)==1 && v->memory.local_a20==1);
    f=xf(4,0); CHECK(XMS(v,f) && (f.tf.ebx&255)==0x94 && v->a20 && !v->memory.global_a20);
    f=xf(6,0); CHECK(XMS(v,f) && AX(f)==1 && !v->a20 && !v->memory.local_a20);
    f=xf(7,0); CHECK(XMS(v,f) && !AX(f));
    f=xf(8,0); CHECK(XMS(v,f) && AX(f)==4096 && DX(f)==4096 && !(f.tf.ebx&255));
    f=xf(0x88,0); CHECK(XMS(v,f) && f.tf.eax==4096 && f.tf.edx==4096 && f.tf.ecx==VM_POOL_BASE+v->memory.quota-1);
    f=xf(9,4097); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0xA0 && !DX(f));
    f=xf(9,64); CHECK(XMS(v,f) && AX(f)==1 && DX(f)==1); unsigned h1=1;
    CHECK(v->memory.xms[0].used && v->memory.xms[0].base==VM_POOL_BASE && v->memory.xms[0].bytes==65536 && v->memory.xms[0].pages==16 && v->info.pool_used==65536);
    f=xf(0xE,h1); CHECK(XMS(v,f) && AX(f)==1 && DX(f)==64 && BX(f)==63);
    f=xf(0xC,h1); CHECK(XMS(v,f) && AX(f)==1 && ((DX(f)<<16)|BX(f))==VM_POOL_BASE && v->memory.xms[0].locks==1);
    f=xf(0xA,h1); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0xAB);
    f=xf(0xF,h1); f.tf.ebx=128; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xAB);
    f=xf(0xD,h1); CHECK(XMS(v,f) && AX(f)==1 && !v->memory.xms[0].locks);
    f=xf(0xD,h1); CHECK(XMS(v,f) && (f.tf.ebx&255)==0xAA);
    f=xf(0xD,5); CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA2);
    f=xf(9,64); CHECK(XMS(v,f) && AX(f)==1 && DX(f)==2 && v->memory.xms[1].base==VM_POOL_BASE+65536);
    uint8_t pattern[512], back[512]; for (unsigned i=0;i<sizeof pattern;i++) pattern[i]=(uint8_t)(i*7+3);
    CHECK(!dosvm_write(v,VM_POOL_BASE,pattern,sizeof pattern));
    /* Growth past an occupied neighbour relocates the block and keeps its bytes. */
    f=xf(0xF,h1); f.tf.ebx=128; CHECK(XMS(v,f) && AX(f)==1 && v->memory.xms[0].base==VM_POOL_BASE+131072 && v->memory.xms[0].pages==32 && v->memory.xms[0].bytes==131072);
    CHECK(!dosvm_read(v,v->memory.xms[0].base,back,sizeof back) && !memcmp(back,pattern,sizeof back) && v->info.pool_used==48*PAGE_SIZE);
    CHECK(!dosvm_read(v,VM_POOL_BASE,back,sizeof back) && !memcmp(back,pattern,sizeof back)); /* freed pages keep bytes until reuse; reuse zeroes */
    f=xf(0xF,h1); f.tf.ebx=32; CHECK(XMS(v,f) && AX(f)==1 && v->memory.xms[0].pages==8 && v->memory.xms[0].bytes==32768 && v->info.pool_used==24*PAGE_SIZE);
    f=xf(0x8F,h1); f.tf.ebx=0xFFFFFFFFu; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA0 && v->memory.xms[0].pages==8);
    f=xf(9,16); CHECK(XMS(v,f) && AX(f)==1 && DX(f)==3 && v->memory.xms[2].base==VM_POOL_BASE); /* first fit reuses the hole, zeroed */
    CHECK(!dosvm_read(v,VM_POOL_BASE,back,sizeof back) && back[0]==0 && back[511]==0);
    f=xf(0xA,3); CHECK(XMS(v,f) && AX(f)==1 && !v->memory.xms[2].used);
    /* Move validator: conventional -> EMB -> conventional, then each error code. */
    uint8_t move[16]={0}; CHECK(!dosvm_write(v,0x10000,pattern,sizeof pattern));
    vm_w32(move,512); vm_w16(move+4,0); vm_w32(move+6,0x10000000u); vm_w16(move+10,h1); vm_w32(move+12,0);
    CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && AX(f)==1 && !v->a20);
    CHECK(!dosvm_read(v,v->memory.xms[0].base,back,sizeof back) && !memcmp(back,pattern,sizeof back));
    vm_w16(move+4,h1); vm_w32(move+6,0); vm_w16(move+10,0); vm_w32(move+12,0x30000000u);
    CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && AX(f)==1);
    CHECK(!dosvm_read(v,0x30000,back,sizeof back) && !memcmp(back,pattern,sizeof back));
    vm_w32(move,511); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA7);
    vm_w32(move,512); vm_w16(move+4,9); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA3);
    vm_w16(move+4,h1); vm_w32(move+6,40000); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA4);
    vm_w32(move+6,32512); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA7);
    vm_w32(move+6,0); vm_w16(move+10,9); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA5);
    vm_w16(move+10,2); vm_w32(move+12,65100); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA7);
    vm_w32(move+12,70000); CHECK(!dosvm_write(v,0x20000,move,sizeof move)); f=xf(0xB,0); f.ds=0x2000; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA6);
    /* UMB arena: C900h..DFFFh in whole pages, exclusive of the E000h frame. */
    f=xf(0x10,0xFFFF); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0xB0 && DX(f)==23*256);
    f=xf(0x10,17); CHECK(XMS(v,f) && AX(f)==1 && BX(f)==0xC900 && DX(f)==256 && v->memory.umb[0]==1);
    f=xf(0x12,0xC900); f.tf.ebx=512; CHECK(XMS(v,f) && AX(f)==1 && v->memory.umb[0]==2 && v->memory.umb[1]==0xFFFF);
    f=xf(0x10,23*256); CHECK(XMS(v,f) && (f.tf.ebx&255)==0xB0 && DX(f)==21*256);
    f=xf(0x11,0xC900); CHECK(XMS(v,f) && AX(f)==1 && !v->memory.umb[0] && !v->memory.umb[1]);
    f=xf(0x11,0xC900); CHECK(XMS(v,f) && (f.tf.ebx&255)==0xB2);
    f=xf(0x11,0xE000); CHECK(XMS(v,f) && (f.tf.ebx&255)==0xB2);
    /* The range the DFV2 adapter accepts processes in (DOS=UMB, LOADHIGH). */
    uint32_t umb_first=0,umb_end=0; dosvm_umb_range(v,&umb_first,&umb_end);
    CHECK(umb_first==0xC9000 && umb_end==0xE0000);
    v->memory.frame_segment=0xD000; dosvm_umb_range(v,&umb_first,&umb_end); CHECK(umb_first==0xC9000 && umb_end==0xD0000);
    v->memory.umb_enabled=false; dosvm_umb_range(v,&umb_first,&umb_end); CHECK(!umb_first && !umb_end);
    v->memory.frame_segment=0xE000; v->memory.umb_enabled=true;
    f=xf(0x8A,0); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0x80);
    CHECK(v->info.xms_calls==((1u<<0x13)-1u|1u<<19|1u<<22));
    /* EMS: handles, page-table windows, save/restore, realloc, release. */
    f=ef(0x4000,0,0); CHECK(EMS(v,f) && !EMSERR(f));
    f=ef(0x4100,0,0); CHECK(EMS(v,f) && !EMSERR(f) && BX(f)==0xE000);
    f=ef(0x4200,0,0); CHECK(EMS(v,f) && !EMSERR(f) && DX(f)==256 && BX(f)==250);
    f=ef(0x4300,0,0); CHECK(EMS(v,f) && EMSERR(f)==0x89);
    f=ef(0x4300,0,257); CHECK(EMS(v,f) && EMSERR(f)==0x87);
    f=ef(0x4300,0,251); CHECK(EMS(v,f) && EMSERR(f)==0x88);
    f=ef(0x4300,0,4); CHECK(EMS(v,f) && !EMSERR(f) && DX(f)==1 && v->memory.ems[0].block.used && v->memory.ems[0].block.base==VM_POOL_BASE && v->memory.ems_bytes==65536);
    uint32_t base=v->memory.ems[0].block.base;
    f=ef(0x4400,1,0); CHECK(EMS(v,f) && !EMSERR(f));
    for (unsigned j=0;j<4;j++) CHECK(as_lookup(&v->as,0xE0000+j*PAGE_SIZE,0)==as_lookup(&v->as,base+j*PAGE_SIZE,0));
    CHECK(as_lookup(&v->as,0xE4000,0)==v->frames[0xE4]);
    CHECK(!dosvm_write(v,0xE0100,pattern,sizeof pattern) && !dosvm_read(v,base+0x100,back,sizeof back) && !memcmp(back,pattern,sizeof back));
    f=ef(0x4401,1,3); CHECK(EMS(v,f) && !EMSERR(f) && as_lookup(&v->as,0xE4000,0)==as_lookup(&v->as,base+3*VM_EMS_PAGE,0));
    f=ef(0x4400,1,5); CHECK(EMS(v,f) && EMSERR(f)==0x8A);
    f=ef(0x4404,1,0); CHECK(EMS(v,f) && EMSERR(f)==0x8B);
    f=ef(0x4400,7,0); CHECK(EMS(v,f) && EMSERR(f)==0x83);
    f=ef(0x4600,0,0); CHECK(EMS(v,f) && (f.tf.eax&255)==0x40);
    f=ef(0x4B00,0,0); CHECK(EMS(v,f) && BX(f)==1);
    f=ef(0x4C00,1,0); CHECK(EMS(v,f) && BX(f)==4);
    f=ef(0x4D00,0,0); f.es=0x4000; CHECK(EMS(v,f) && !EMSERR(f) && BX(f)==1 && !dosvm_read(v,0x40000,back,4) && back[0]==1 && !back[1] && back[2]==4 && !back[3]);
    f=ef(0x4700,1,0); CHECK(EMS(v,f) && !EMSERR(f) && v->memory.ems[0].saved);
    f=ef(0x4700,1,0); CHECK(EMS(v,f) && EMSERR(f)==0x8D);
    f=ef(0x4400,1,0xFFFF); CHECK(EMS(v,f) && !EMSERR(f) && as_lookup(&v->as,0xE0000,0)==v->frames[0xE0] && !v->memory.pool.window[0]);
    CHECK(!dosvm_read(v,0xE0100,back,sizeof back)); /* readable while unmapped */
    f=ef(0x4800,1,0); CHECK(EMS(v,f) && !EMSERR(f) && !v->memory.ems[0].saved && as_lookup(&v->as,0xE0000,0)==as_lookup(&v->as,base,0));
    f=ef(0x4800,1,0); CHECK(EMS(v,f) && EMSERR(f)==0x8E);
    f=ef(0x5100,1,8); CHECK(EMS(v,f) && !EMSERR(f) && v->memory.ems[0].block.pages==32 && v->memory.ems[0].block.base==VM_POOL_BASE+40*PAGE_SIZE && v->memory.ems_bytes==131072);
    base=v->memory.ems[0].block.base;
    CHECK(as_lookup(&v->as,0xE0000,0)==as_lookup(&v->as,base,0) && as_lookup(&v->as,0xE4000,0)==as_lookup(&v->as,base+3*VM_EMS_PAGE,0));
    CHECK(!dosvm_read(v,base+0x100,back,sizeof back) && !memcmp(back,pattern,sizeof back));
    uint8_t kept[512]; for (unsigned i=0;i<sizeof kept;i++) kept[i]=(uint8_t)(i*13+5);
    CHECK(!dosvm_write(v,0xE4200,kept,sizeof kept)); /* window 1 = logical page 3 */
    f=ef(0x5100,1,2); CHECK(EMS(v,f) && !EMSERR(f) && v->memory.ems[0].block.pages==8 && v->memory.ems_bytes==32768);
    CHECK(as_lookup(&v->as,0xE0000,0)==as_lookup(&v->as,base,0) && as_lookup(&v->as,0xE4000,0)==v->frames[0xE4] && !v->memory.map[1].handle);
    /* fx-biomquit: a window on a page the shrink removed keeps its bytes. */
    CHECK(!dosvm_read(v,0xE4200,back,sizeof back) && !memcmp(back,kept,sizeof back));
    f=ef(0x5100,1,257); CHECK(EMS(v,f) && EMSERR(f)==0x87);
    f=ef(0x4500,1,0); CHECK(EMS(v,f) && !EMSERR(f) && !v->memory.ems[0].block.used && !v->memory.ems_bytes && v->info.pool_used==24*PAGE_SIZE);
    /* fx-biomquit: AH=45h leaves the released pages' bytes in the frame, as
     * MS EMM386/Jemm and DOSBox do (Bio Menace reads its order screen there
     * after MM_Shutdown), in the VM's own low page, not in the freed pool. */
    CHECK(as_lookup(&v->as,0xE0000,0)==v->frames[0xE0] && !v->memory.pool.window[0]);
    CHECK(!dosvm_read(v,0xE0100,back,sizeof back) && !memcmp(back,pattern,sizeof back));
    f=ef(0x4300,0,1); CHECK(EMS(v,f) && !EMSERR(f) && DX(f)==1); /* a new handle starts zeroed */
    CHECK(!dosvm_read(v,v->memory.ems[0].block.base+0x100,back,sizeof back) && !back[0] && !back[511]);
    CHECK(!dosvm_read(v,0xE0100,back,sizeof back) && !memcmp(back,pattern,sizeof back));
    f=ef(0x4500,1,0); CHECK(EMS(v,f) && !EMSERR(f) && !v->memory.ems_bytes);
    f=ef(0x4500,1,0); CHECK(EMS(v,f) && EMSERR(f)==0x83);
    f=ef(0x4900,0,0); CHECK(EMS(v,f) && EMSERR(f)==0x84);
    f=ef(0x5900,0,0); CHECK(EMS(v,f) && EMSERR(f)==0xA4);
    f=ef(0x5E00,0,0); CHECK(EMS(v,f) && EMSERR(f)==0x84);
    CHECK((v->info.ems_calls&(1u<<0|1u<<1|1u<<2|1u<<3|1u<<4|1u<<5|1u<<6|1u<<7|1u<<8|1u<<0x11))==(1u<<0|1u<<1|1u<<2|1u<<3|1u<<4|1u<<5|1u<<6|1u<<7|1u<<8|1u<<0x11));
    destroy(v,true); empty();
    /* Aliases still mapped at destruction: every page freed exactly once. */
    CHECK(dosvm_create(&c,&v)==0 && v);
    f=ef(0x4300,0,2); CHECK(EMS(v,f) && !EMSERR(f) && DX(f)==1);
    f=ef(0x4400,1,1); CHECK(EMS(v,f) && !EMSERR(f) && !dosvm_write(v,0xE0000,pattern,1) && as_lookup(&v->as,0xE0000,0));
    f=xf(9,32); CHECK(XMS(v,f) && AX(f)==1);
    destroy(v,true); empty();
    /* Pool backing failure during creation unwinds the whole VM. */
    allocation_calls=0; struct dosvm *t=create(); unsigned n=allocation_calls; destroy(t,true); empty();
    allocation_calls=0; fail_at=n+50; v=(void *)1; CHECK(dosvm_create(0,&v)==-ENOMEM && !v); fail_at=0; empty();
    printf("DOS memory services (%s pool): XMS/EMS/UMB state machines and move/resize validators PASS\n",locked ? "locked" : "paged");
}
#include "dosvm_devices_test.inc"
#include "dosvm_video_test.inc"
#include "dosvm_audio_test.inc"
#include "dosvm_dpmi_test.inc"
#include "dosvm_dpmi21_test.inc"
#include "dosvm_dpmi_lock_test.inc"
#include "dosvm_dpmi_memory_test.inc"
#include "dosvm_timer_test.inc"
#include "dosvm_vmaudio_test.inc"  /* f4-05: VM sources in the mixer (separate units) */
#include "dosvm_game_audio_test.inc" /* f4-13: physical cursor and game protocols */
#include "dosvm_workloads_test.inc"
#include "dosvm_menu_test.inc"
#include "dosvm_irq_stall_test.inc"
#include "dosvm_isr_test.inc"
#include "dosvm_speed_test.inc"
#include "dosvm_cost_test.inc"
#include "dosvm_exit_test.inc"
#include "dosvm_perfdos_test.inc"
#include "dosvm_dosarea_test.inc" /* fx-dosarea: client-hooked PM INT at trap entry */
#include "dosvm_idle_test.inc"
#include "dosvm_typeahead_test.inc" /* fx-b2acc: keys typed while DOS boots */
#include "dosvm_fullscreen_test.inc"
#include "dosvm_clipboard_test.inc"
#include "dosvm_quake_start_test.inc"
#include "dosvm_startup_test.inc"
#include "dosvm_creation_test.inc"
#include "dos/launch_test.inc"
#include "dosvm_disk_trace_test.inc"
#include "dosvm_disk_cache_test.inc"
#include "dosvm_persistent_test.inc"
#include "dosvm_zone_memory_test.inc"
#include "dosvm_conformance_test.inc"
#include "dosvm_paging_test.inc"
#include "dosvm_wait_present_test.inc"
#include "dosvm_floppy_test.inc"
#include "dosvm_identity_test.inc" /* sec-k05: VM identity, INT 13h private provider */
#include "dosvm_desktop_c_test.inc" /* fx-dosc: the desktop DOS Box C: persists */
#include "dosvm_uart_test.inc"
#include "dosvm_fx4_test.inc"
#include "dosvm_fx16_test.inc"     /* fx-16: T23 trial e831e685 replays */
#include "dosvm_dospic_test.inc"   /* fx-dospic: early EOI and handler completion */
#include "dosvm_irq0poll_test.inc"
#include "dosvm_duke_t23_test.inc"  /* fx-duke-t23: wall-time IRQ 0 under the T23 Duke3D shares */
#include "dosvm_fx22_test.inc"     /* fx-22: T23 trial f441c5bd full-screen return */
#include "dosvm_properties_test.inc"
#include "dosvm_pif_test.inc"         /* fx-pif: PIF memory limits and Windows shortcut keys */
#include "dosvm_fx27_test.inc"     /* fx-27: windowed DOS graphics budgets */
#include "dosvm_war2lag_test.inc"   /* fx-war2lag: palette work and bounded IF evidence */
#include "dosvm_acc27_test.inc"    /* fx-acc27: extender CR0 reads in V86 and DPMI PM */
#include "dosvm_opl_detection_test.inc"
#include "dosvm_opl_wait_test.inc"
#include "dosvm_gameport_test.inc"
#include "dosvm_doomfs2_test.inc" /* fx-doomfs2: full-screen sound load */
#ifndef T23_HEAD_BASELINE
#include "dosvm_t23dosperf_test.inc" /* t23-dosperf: trial c42f556e DOS window lag */
#else
static void test_t23dosperf(void) {}
#endif
#include "dosvm_101_video_test.inc"
#include "dosvm_vbe_window_test.inc"  /* war2vbe: windowed VBE without a native provider */
#include "dosvm_edid_test.inc"
#ifdef E500DOS_BASELINE /* fx-e500dos reproduction against the source before the fix */
static bool linear_palette_ports;
#endif
#include "dosvm_dosvesa_test.inc"
#include "dosvm_e500dos_test.inc"
#include "dosvm_dosvga_test.inc"
#include "dosvm_101_revoke_race_test.inc"
#include "dosvm_101_native_test.inc"
#include "dosvm_mouse_test.inc"
#include "dosvm_war2cur_test.inc"    /* fx-war2cur: pointer report rate, VBE copy transport cadence */
#ifndef FX_DOSWIN3_BASELINE
#include "dosvm_doswin3_r2_test.inc"
#include "dosvm_doswin3_test.inc"
#endif
#include "dosvm_doomwin_test.inc"   /* fx-doomwin: trial 6c3b7800 DOOM window */
#include "dosvm_exitcost_test.inc"  /* fx-exitcost: trial 93d20d3f per-exit cost */
#include "dosvm_oplpoll_test.inc"   /* fx-oplpoll: OPL status-read delays in one exit */
#include "dosvm_rottirq_test.inc"
#include "dosvm_hocusvga_test.inc"
#include "dosvm_egablank_test.inc"  /* fx-egablank: full-screen BIOS services keep the display */
#include "dosvm_egavideo_test.inc"  /* fx-egavideo: EGA 16-colour window/full-screen class against a reference */
#include "dosvm_modex_test.inc"     /* fx-modex: Mode X scrolling, QEMU transfers, PM INT 10h pointers */
#include "dosvm_dpmiconf_test.inc"
#include "dosvm_kbdloss_test.inc"
#include "dosvm_dukeirq_test.inc"   /* fx-dukeirq: device lines withdraw requests; DOS/4GW passup replay */
#include "dosvm_sbirq5_test.inc"    /* fx-sbirq5: the SB16 on IRQ 5, mixer 80h lines, a title configured for 7 */
#include "dosvm_irq5fix_test.inc"   /* fx-irq5fix: Apogee IRQ 5/7 sound test in PM, guest IN/OUT 21h, IR5 masked only by the guest */
#include "dosvm_keyhold_test.inc"
#include "dosvm_dukekeys_test.inc"
#include "dosvm_stuckfire_test.inc"  /* fx-stuckfire: releases reach the game in order */
#include "dosvm_livekey_test.inc"
#include "dosvm_keycollapse_test.inc"
#include "dosvm_acc19_test.inc"
#include "dosvm_wackyesc_test.inc"
#include "dosvm_irqcrash_test.inc"
#include "dosvm_irqstack_test.inc"   /* fx-irqstack: IRET to a 16-bit client stack (ESPFIX) */
#include "dosvm_tfleak_test.inc"     /* fx-tfleak: host single steps never reach the client */
#include "dosvm_war2ret_test.inc"    /* fx-war2ret: retrace timing and the window after a full-screen return */
#include "dosvm_fstext_test.inc"     /* fx-fstext: full-screen text cells on QEMU's and IBM's VGA memory layout */
#include "dosvm_raptorkbd_test.inc"  /* fx-raptorkbd: no IRQ inside a traced CLI region; IRQ after STI's shadow */
#include "dosvm_jazznp_test.inc"     /* fx-jazznp: RTM demand loads with IRQ 0 at every boundary */
#include "dosvm_q1track_test.inc"    /* fx-q1track: no seed demand for a client without PM CLI (DJGPP Quake) */
#include "dosvm_rte200_test.inc"
#include "dosvm_dosproof_test.inc"
#include "dosvm_adpcm_test.inc"
#include "dosvm_dossched_test.inc"
#include "dosvm_vme_test.inc"
#include "dosvm_acc28_test.inc"    /* fx-acc28: EXEC completion through a child's INT 22h handler */
#include "dosvm_dospipe_test.inc"  /* fx-bc-dospipe: the armed program's exit status */
#include "dosvm_exitcost2_test.inc" /* fx-claude-exitcost: route ledger, bitmap cache, per-tick services, owner map */
#include "dosvm_t26_test.inc"
#include "dosvm_dospm_test.inc"
#include "dosvm_dpmichain_test.inc"
#include "dosvm_ems_test.inc"     /* fx-wc2-ems: INT 67h in one exit, windowed remap, storm bound */
#include "dosvm_protect_test.inc" /* fx-bc-dos3: page-level PIF Protected */
#include "dosvm_war2b_test.inc"
#include "dosvm_duke3dsvga_test.inc"
#include "dosvm_duke3daudio_test.inc"
#include "dosvm_descent2_test.inc"  /* fx-descent2 r2: MPU lean reads, HMI SB16 exit, abnormal-end reset */
#include "dosvm_doswinlag_test.inc"
#include "dosvm_pmwvesa_test.inc" /* fx-pmwvesa: the shell's input wait is DOS's INT 28h, not the keyboard-peek count */
#include "dosvm_batchpause_test.inc" /* fx-batchpause: a launched command ends at the prompt the shell announces */
#include "dosvm_dosvideo_test.inc"
#include "dosvm_vbefull_test.inc" /* fx-vbefull: discovery answered from the firmware's boot capture */
#ifndef OPLPOLL_HEAD_BASELINE
#include "dosvm_dosvideo2_test.inc" /* fx-dosvideo r2: trap-entry PIT runs, stutter records */
#else
static void cad_capture(const char *wire) { (void)wire; }
static void test_dosvideo_r2(void) {}
#endif
int main(void)
{
    ram = aligned_alloc(PAGE_SIZE, HOST_PAGES * PAGE_SIZE); CHECK(ram);
    memset(ram, 0, HOST_PAGES * PAGE_SIZE);
    init_slot_storage();
    if (getenv("CIUKI_VM_DUKE3DAUDIO")) {
        test_duke_audio_startup();test_duke_audio_dpmi_irq();test_duke_audio_exec_chain();
        printf("fx-duke3daudio checks=%u PASS\n",checks);free(ram);fflush(stdout);return 0;
    }
    if (getenv("CIUKI_VM_PMWVESA")) { test_pmwvesa_batch(); printf("fx-pmwvesa checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_BATCHPAUSE")) { test_batchpause(); printf("fx-batchpause checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSWINLAG")) {
        test_doswinlag(); test_pmwvesa_batch(); test_batchpause(); test_idle(); test_video_presenter();
        free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_DOSVIDEO")) {
        test_dosvideo();test_vbefull();test_dosvideo_r2();test_dosarea_hooked();printf("fx-dosvideo checks=%u PASS\n",checks);free(ram);fflush(stdout);return 0;
    }
    if (getenv("CIUKI_VM_DUKE3DSVGA")) {
        test_duke_svga_mapping();test_duke_svga_lease();test_duke_audio_lifetime();
        printf("fx-duke3dsvga checks=%u PASS\n",checks);free(ram);fflush(stdout);return 0;
    }
    if (getenv("CIUKI_VM_WAR2B")) { test_war2b(); printf("fx-war2b checks=%u PASS\n",checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_WAR2LAG")) { test_war2lag(getenv("CIUKI_VM_WAR2LAG")); printf("fx-war2lag checks=%u PASS\n",checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_PROTECT")) { test_protect(); printf("fx-bc-dos3 checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_EMS")) { test_ems_wc2(); printf("fx-wc2-ems checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DPMICHAIN")) { test_dpmichain(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_ACC19")) { test_livekey(); test_acc19_idle_keyboard(); test_acc19_vga(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSAREA")) { test_perfdos(); test_dosarea_hooked(); printf("fx-dosarea checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_VME")) { test_perfdos(); test_dosarea_hooked(); test_vme(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSPM")) { test_dospm(); printf("DOS PM checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_ACC18_AUDIO")) { test_audio_adpcm(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSSCHED")) {
        test_dossched_pit(); test_dossched_sb();
        free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_STUCKFIRE")) { test_stuckfire(); printf("fx-stuckfire checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_KEYBOARD")) {
        test_dukekeys(); test_dukekeys_boundaries(); test_dukekeys_fullscreen(); test_dukekeys_overflow(); test_stuckfire();
        test_device_input(); test_italian_keyboard(); test_device_irq_delivery(); test_kbdloss(); test_typeahead();
        test_keyhold(); test_livekey(); test_keycollapse(); test_keycollapse_live(); test_keycollapse_worker(); test_keycollapse_returns(); test_key_exposure(); test_acc19_idle_keyboard(); test_wackyesc(); test_raptorkbd();
        printf("DOS VM keyboard checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_KEYRETURNS")) {
        test_keycollapse_returns(); test_key_exposure();
        printf("DOS VM keyboard return checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_VESA_BANKED")) { setvbuf(stdout,NULL,_IOLBF,0); test_vesa_banked_transport(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSFSMODE")) { setvbuf(stdout,NULL,_IOLBF,0); test_fullscreen_vbe(); test_fullscreen_dosfull(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_E500DOS")) { setvbuf(stdout,NULL,_IOLBF,0); test_e500dos(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSVESA")) { setvbuf(stdout,NULL,_IOLBF,0); test_dosvesa(); test_edid_vbe(); test_vbe_window(); test_fullscreen_vbe(); test_101_native(); test_e500dos(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_EDID")) { setvbuf(stdout,NULL,_IOLBF,0); test_edid_vbe(); test_vbe_window(); test_vbe_coverage(); test_fullscreen_vbe(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSVGA")) { test_dosvga_all(); test_acc19_vga(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_T30DOSVGA")) { test_t30dosvga(); printf("fx-t30-dosvga checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSPROOF")) { test_dosproof_output(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_RTE200") || getenv("CIUKI_VM_EXCEPTIONS")) {
        test_rte200();
        if (getenv("CIUKI_VM_EXCEPTIONS")) {
            test_dpmi_irq_exceptions();
            test_dpmi_nesting_chaining();
            test_dpmi_stale_frames();
            test_dpmi_32bit_nested();
            test_irqcrash();
        }
        printf("DOS VM exceptions checks=%u PASS\n", checks);
        free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_HOCUSVGA")) { test_hocusvga(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_EGABLANK")) { /* fx-egablank: 1, transport or sequence */
        const char *only = getenv("CIUKI_VM_EGABLANK");
        if (strcmp(only, "sequence")) test_fullscreen_transport();
        if (strcmp(only, "transport")) test_egablank();
        printf("fx-egablank checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_EGAVIDEO")) { /* fx-egavideo: 1/all, window, latch, service, dac, clock or firmware */
        setvbuf(stdout,NULL,_IOLBF,0); test_egavideo(getenv("CIUKI_VM_EGAVIDEO"));
        printf("fx-egavideo checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_MODEX")) { test_modex(getenv("CIUKI_VM_MODEX")); printf("fx-modex checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_IRQ0POLL")) { test_irq0poll(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DUKET23")) { test_duke_t23(); printf("fx-duke-t23 checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_IRQ0INT")) { test_irq0int(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_KBDLOSS")) { test_kbdloss(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_KEYHOLD")) { test_keyhold(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_IRQCRASH")) { test_irqcrash(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_IRQSTACK")) { test_irqstack(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_TFLEAK")) { test_tfleak(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_WAR2RET")) { test_war2ret(getenv("CIUKI_VM_WAR2RET")); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_FSTEXT")) { test_fstext(getenv("CIUKI_VM_FSTEXT")); printf("fx-fstext checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_RAPTORKBD")) { test_raptorkbd(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_JAZZNP")) { test_jazznp(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_Q1TRACK")) { test_q1track(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_RESIDENT")) { test_dpmi_resident(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DPMI21")) { test_dpmi21(getenv("CIUKI_VM_DPMI21")); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DPMI10")) { test_dpmi_msdos(); test_dpmi_page_probes(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DPMICONF")) { test_dpmiconf(); printf("fx-dpmiconf checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DPMI_MEMORY")) { test_dpmi_memory(); printf("DPMI memory checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_SBIRQ5")) { test_sbirq5(getenv("CIUKI_VM_SBIRQ5")); printf("fx-sbirq5 checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_IRQ5FIX")) { test_irq5fix(getenv("CIUKI_VM_IRQ5FIX")); printf("fx-irq5fix checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DUKEIRQ")) { test_dukeirq(getenv("CIUKI_VM_DUKEIRQ")); printf("fx-dukeirq checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_ROTTIRQ")) { test_rottirq(); printf("fx-rottirq checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_CP437")) { test_cp437(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_CP850")) { test_italian_keyboard(); test_cp850(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DPMI_LOCK")) { test_dpmi_lock(); printf("DPMI lock checks=%u PASS\n", checks); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSMOUSE")) { test_dos_mouse(); test_war2cur(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_WAR2CUR")) { test_war2cur(); free(ram); fflush(stdout); return 0; }
#ifndef FX_DOSWIN3_BASELINE
    if (getenv("CIUKI_VM_DOSWIN3")) { test_doswin3(); free(ram); fflush(stdout); return 0; }
#endif
    if (getenv("CIUKI_VM_101_REVOKE_RACE")) { test_101_revoke_races(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_101_BENCH")) { bench_101_video(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_101_VIDEO")) { test_101_video(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_VBE_WINDOW")) { test_vbe_coverage(); test_vbe_game_frames(); test_vbe_window(); test_vbe_native_war2_t23(); test_vbe_native_lease_fast_paths(); test_fullscreen_vbe(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_WAR2_FULLSCREEN")) { test_vbe_native_war2_t23(); test_vbe_native_lease_fast_paths(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_101_NATIVE")) { test_101_native(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_MPU")) {
        /* fx-descent2: the replays alone (CIUKI_VM_MPU=descent2). */
        if (!strcmp(getenv("CIUKI_VM_MPU"),"descent2")) {
            test_mpu_hmi_sos_replay(); test_mpu_exit_class();
            test_descent2_mpu_lean(); test_descent2_hmi_sb_exit(); test_descent2_abnormal_end();
            test_descent2_round3();
            free(ram); fflush(stdout); return 0;
        }
        test_mpu_uart_exit(); test_mpu_reset_log();
        test_mpu_hmi_sos_replay(); test_mpu_exit_class();
        test_descent2_mpu_lean(); test_descent2_hmi_sb_exit(); test_descent2_abnormal_end();
        test_descent2_round3();
        if (strcmp(getenv("CIUKI_VM_MPU"),"reset")) { test_mpu_uart(); test_sb_midi(); test_vm_midi(); }
        free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_AUDIO")) {
        test_audio(); test_vm_audio(); test_game_audio();
        free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_PROPERTIES")) { test_dos_properties(); test_pif_limits(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_DOSFULL")) { test_fullscreen_service(); test_fullscreen_dosfull(); test_fullscreen_snapshot(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_CLIPBOARD")) { test_programmatic_clipboard(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_SAVE_TEST")) {
        test_persistent_provider(); test_lazy_provider(); test_client_boundary();
        free(ram); fflush(stdout); return 0;
    }
    if(getenv("CIUKI_VM_FLOPPY")){
        test_floppy_vm();
#ifdef CIUKI_FDC_FIXTURE
        test_floppy_physical_vm();
#endif
        free(ram);fflush(stdout);return 0;
    }
    if (getenv("CIUKI_VM_FX16")) { test_fx16(); printf("fx-16 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_DOSPIC")) { test_dospic(); printf("fx-dospic checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_FX22")) { test_fx22(); printf("fx-22 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_ACC27")) { test_acc27_cr0(); printf("fx-acc27 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_DOSPIPE")) { test_dospipe_exit_status(); printf("fx-bc-dospipe checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_ACC28")) { test_acc28_exec_terminate_address(); printf("fx-acc28 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_FX27")) { test_fx27(); printf("fx-27 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_OPL_FIX")) { test_opl_timer_consistency(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_OPL_WAITS")) { test_opl_waits(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_GAMEPORT")) { test_gameport(); printf("fx-gameport checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_DOOMFS2")) { test_doomfs2(); printf("fx-doomfs2 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_T23DOSPERF")) { test_t23dosperf(); printf("t23-dosperf checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_DOOMWIN")) { test_doomwin(); printf("fx-doomwin checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_EXITCOST")) { test_exitcost(); printf("fx-exitcost checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_EXITCOST2")) { test_exitcost2(); printf("fx-claude-exitcost checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_T26")) { test_t26(getenv("CIUKI_VM_T26")); printf("fx-t26 checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
#ifndef OPLPOLL_HEAD_BASELINE
    if (getenv("CIUKI_VM_OPLPOLL")) { test_oplpoll(); printf("fx-oplpoll checks=%u\n", checks); fflush(stdout); free(ram); return 0; }
#endif
    if (getenv("CIUKI_VM_SERIAL")) { test_serial_uart(); free(ram); fflush(stdout); return 0; }
    if (getenv("CIUKI_VM_WAIT_PRESENT")) {
        test_wait_present(); test_client_boundary(); test_video_presenter(); test_fullscreen_vbe();
        free(ram); fflush(stdout); return 0;
    }
    if (getenv("CIUKI_VM_MEMORY_CHARGE")) { disk_memory_charge(); fflush(stdout); free(ram); return 0; }
    if (getenv("CIUKI_VM_AUDIO_COST")) { test_vm_source_budget(); free(ram); return 0; }
    if (getenv("CIUKI_VM_QUAKE_START")) { test_quake_start(); free(ram); return 0; }
    if (getenv("CIUKI_VM_BOOT_START")) { test_startup_boot(); free(ram); return 0; }
    if (getenv("CIUKI_VM_PERFDOS")) { test_perfdos(); test_dosarea_hooked(); free(ram); return 0; }
    if (getenv("CIUKI_VM_EXIT_TEST")) { test_exit_cost(); free(ram); return 0; }
    if (getenv("CIUKI_VM_DISK_TRACE")) { test_disk_trace(); free(ram); return 0; }
    if (getenv("CIUKI_VM_FX4")) { test_fx4_vm_create(); test_fx4b_launch_paths(); printf("fx-4 checks=%u\n",checks); fflush(stdout); free(ram); return 0; }
    if(getenv("CIUKI_VM_PROGRAMS")){test_client_boundary();fflush(stdout);free(ram);return 0;}
    if (getenv("CIUKI_VM_IDENTITY")) { test_vm_identity(); test_desktop_c(); test_lazy_provider(); test_client_boundary(); printf("H06 VM identity checks=%u\n",checks); fflush(stdout); free(ram); return 0; }
    if(getenv("CIUKI_VM_KERNEL_CHOICE")){
        test_kernel_choice();test_client_boundary();
        printf("H55-04 native selector/overlay tests: PASS (%u checks)\n",checks);
        fflush(stdout);free(ram);return 0;
    }
    test_serial_uart(); test_d48_bios_and_export();
    test_managed_geometry(); test_disk_cache(); test_disk_provider_deadline(); test_disk_cache_sizing(); test_default_disk_admission(); test_disk_latency(); test_zone_memory();
    test_persistent_provider(); test_lazy_provider();
    test_maximum_creation();
    test_maximum_teardown();
    test_vga_transaction_bound();
    test_admission(); test_creation_failures(); test_memory_disk(); test_bios_bounds(); test_vm_identity(); test_desktop_c(); test_lifecycle_records(); test_area_runtime_records(); test_cleanup_errors(); test_memory_services(true); test_memory_services(false); test_ems_wc2(); test_devices(); test_audio(); test_dpmi(); test_dpmichain(); test_dpmi21(""); test_dos_mouse(); test_war2cur();
#ifdef CIUKI_DOSVM_GUEST_CPU
    test_rte200();
#endif
    test_duke_svga_mapping();test_duke_svga_lease();test_duke_audio_lifetime();
    test_duke_audio_startup();test_duke_audio_dpmi_irq();test_duke_audio_exec_chain();
    test_descent2_mpu_lean();test_descent2_hmi_sb_exit();test_descent2_abnormal_end();
    test_descent2_round3();
    test_dpmi_lock();
    test_dpmiconf();
    test_dpmi_page_probes();
    test_dpmi_memory();
    test_video();
    test_hocusvga();
    test_egablank();
    test_egavideo("all");   /* fx-egavideo */
    test_modex("");
    test_programmatic_clipboard();
    test_wait_present();
    test_vm_audio();
    test_dosproof_output(); test_audio_adpcm(); test_wackyesc();
    test_game_audio();
    test_workloads();
    test_kernel_choice();
    test_game_window_base_hash();
    test_game_digest_cache();
    test_fx4_vm_create();
    test_fx4b_launch_paths();
    test_timer();
    test_fx16();
    test_dospic();
    test_rottirq();
    test_dukeirq("all");
    test_sbirq5("all");
    test_irq5fix("all");
    test_menu();
    test_irq_stall();
    test_isr_recovery_boundary(); test_isr_nested_hardware();
    test_isr_flat_private_stack();
    test_isr_return_evidence(); test_isr_expiry(); test_if_cli_epoch(); test_if_handler_scope();
    test_speed();
    test_cost_bursts();
    test_fx27();
    war2b_component_reference(); war2b_transport_reference();
    test_war2lag("all");
    test_acc27_cr0();
    test_acc28_exec_terminate_address();
    test_dospipe_exit_status();
    test_gameport();
    test_irq0poll();
    test_duke_t23();
    test_irq0int();
    test_kbdloss();
    test_typeahead();
    test_keyhold();
    test_dukekeys(); test_dukekeys_boundaries(); test_dukekeys_fullscreen(); test_dukekeys_overflow(); test_stuckfire();
    test_livekey();
    test_keycollapse();
    test_keycollapse_live();
    test_keycollapse_worker();
    test_keycollapse_returns();
    test_key_exposure();
    test_acc19_idle_keyboard();
    test_irqcrash();
    test_irqstack();
    test_tfleak();
    test_raptorkbd();
    test_jazznp();
    test_q1track();
    test_opl_waits();
    test_doomfs2();
    test_t23dosperf();
#ifndef FX_DOSWIN3_BASELINE
    test_doswin3();
#endif
    test_doomwin();
    test_exitcost();
#ifndef OPLPOLL_HEAD_BASELINE
    test_oplpoll();
    test_dosvideo_r2(); /* fx-dosvideo r2: trap-entry PIT runs, stutter records */
#endif
    test_101_video();
    test_exit_cost();
    test_perfdos();
    test_dosarea_hooked();
    test_vme();
    test_exitcost2();
    test_t26("all");
    test_dospm();
    test_idle();
    test_doswinlag();
    test_pmwvesa_batch();
    test_batchpause();
    test_fullscreen_transport();
    test_fullscreen_service();
    test_fullscreen_dpmi_refusal();
    test_fullscreen_more_modes();
    test_fullscreen_dosfull();
    test_fullscreen_snapshot();
    test_dosvesa();
    test_e500dos(); /* fx-e500dos */
    test_edid_vbe();
    test_fullscreen_vbe();
    test_vbe_window();
    test_vbe_coverage();
    test_vbe_game_frames();
    test_vbe_native_war2_t23();
    test_vbe_native_lease_fast_paths();
    test_war2ret("1");
    test_fstext("1");
    test_101_native();
    test_fx22();
    test_startup();
    test_quake_start();
    CHECK(guest_enters==6 + keycollapse_return_worker_enters && deletes>1); /* worker reentries checked locally too */
    test_startup_boot();
    test_dos_properties();
    test_pif_limits();
    test_protect();    /* fx-bc-dos3 */
    test_pool_paging(); /* f3-46: last, it attaches the production pager */
    free(ram);
    printf("dosvm host tests: PASS (%u checks, max record %u bytes)\n",checks,max_record);
    fflush(stdout); return 0;
}
