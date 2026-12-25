/* Ciuki UP backend. Inventory writes are denied; power uses exact live leases.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/timing.h>
#include <ciuki/sync.h>
#include <ciuki/com.h>
#include <ciuki/registry.h>
#include <ciuki/thinkpad_ec.h>
#include <ciuki/power_source.h>
#include <ciuki/cpustat.h>
#include <ciuki/bootstat.h>
#include <ciuki/arch.h>
#include <ciuki/clock.h>
#include <ciuki/power_sleep.h>
#include <ciuki/storage.h>
#include <ciuki/display.h>
#include <ciuki/kpages.h>
#include <ciuki/input.h>
#pragma weak bootstat_begin
#pragma weak bootstat_end
extern void audio_ec_attach(void);

struct large { uint32_t pages, physical; uint64_t reserved; };
static size_t charge(size_t n)
{
    n += sizeof(struct large);
    if (n <= 2000) { size_t c = 32; while (c < n + 8) c *= 2; return c; }
    return PAGE_ALIGN_UP(n);
}
static void *allocate(size_t n)
{
    size_t total = n + sizeof(struct large); struct large *h;
    if (total <= 2000) {
        h = kmalloc(total); if (!h) return NULL; *h = (struct large){0};
    } else {
        uint32_t pages = PAGE_ALIGN_UP(total) / PAGE_SIZE, phys = pmm_alloc_contig(pages);
        if (!phys) return NULL;
        mm_claim(phys, pages, MM_HEAP); h = P2V(phys); *h = (struct large){pages, phys, 0};
    }
    return h + 1;
}
static void release(void *p)
{
    struct large *h = (struct large *)p - 1;
    if (!h->pages) kfree(h);
    else { uint32_t n = h->pages, phys = h->physical; for (uint32_t i = 0; i < n; i++) mm_free(phys + i * PAGE_SIZE, MM_HEAP); }
}
/* core/power.c: the firmware-extent rule shared with the power parsers. */
struct ciuki_e820;
bool acpi_firmware_extent(const struct ciuki_e820 *, unsigned, uint32_t, uint32_t, bool);
static const void *map_window(uint32_t a, uint32_t n, bool reserved_tail)
{
    /* Reject kernel-owned RAM and reserved device BARs. Firmware tables
     * must be in the BIOS/EBDA window or E820 ACPI reclaim/NVS regions
     * (plus, for the power parsers, the SeaBIOS reserved RAM tail). */
    if (!acpi_firmware_extent(g_boot.e820, g_boot.e820_count < CIUKI_E820_MAX ? g_boot.e820_count : CIUKI_E820_MAX,
                              a, n, reserved_tail)) return NULL;
    for (uint64_t p = PAGE_ALIGN_DOWN(a); p < (uint64_t)a + n; p += PAGE_SIZE)
        if (!pmm_is_reserved(p)) return NULL;
    return vmm_map_physical_ro(a, n);
}
static const void *map(uint32_t a, uint32_t n) { return map_window(a, n, false); }
static void unmap(const void *p, uint32_t n) { vmm_revoke_mmio((void *)p, n); }
/* fx-intelops round 2: the granted IGD OpRegion (regions.c), firmware
 * memory (E820 reserved or NVS, never kernel RAM), mapped write-back and
 * writable as Linux's acpi_os_ioremap (ioremap_cache) maps it. */
static void *igd_map(uint32_t a, uint32_t n)
{
    if (!acpi_firmware_extent(g_boot.e820, g_boot.e820_count < CIUKI_E820_MAX ? g_boot.e820_count : CIUKI_E820_MAX,
                              a, n, false)) return NULL;
    for (uint64_t p = PAGE_ALIGN_DOWN(a); p < (uint64_t)a + n; p += PAGE_SIZE)
        if (!pmm_is_reserved(p)) return NULL;
    return vmm_map_mmio(a, n, false);
}
/* fx-acpioff: the same read-only firmware windows for core/power_acpi_s5.c
 * (its once-per-boot table parse); no ACPICA state is involved. sec-wire
 * (QEMU run of image ae977fbe: "[power] acpi s5 fallback unavailable
 * step=rsdt", RSDP in the F segment, RSDT/FADT/DSDT in SeaBIOS's ZoneHigh,
 * an E820 reserved range): the power parsers also accept that firmware RAM
 * tail (core/power.c acpi_firmware_extent). The ACPICA inventory keeps the
 * narrower rule, so QEMU's ACPI ownership is unchanged (firmware-owned, as
 * on the T23 its twin models). */
const void *acpi_firmware_table_map(uint32_t a, uint32_t n) { return map_window(a, n, true); }
void acpi_firmware_table_unmap(const void *p, uint32_t n) { unmap(p, n); }
static uint64_t clock100ns(void)
{
    static uint64_t last;
    uint32_t f = irq_save();
    uint64_t now = g_ticks * 10000;
    if (g_cpu_tsc && g_tsc_per_ms) {
        uint64_t cycles = read_tsc_unserialized();
        now = (cycles / g_tsc_per_ms) * 10000 + ((cycles % g_tsc_per_ms) * 10000) / g_tsc_per_ms;
    }
    if (now < last) now = last; else last = now;
    irq_restore(f); return now;
}
/* fx-3: the scan task's own execution time (cpustat run_cycles, IRQ time
 * excluded, SMM time included), 100 ns units; without a calibrated TSC or
 * cpustat it is the wall clock, the pre-fx-3 behaviour. */
static uint64_t run_clock100ns(void)
{
    if (!cpu_path_clock || !g_cpu_tsc || !g_tsc_per_ms) return clock100ns();
    uint64_t cycles = cpu_path_clock();
    return (cycles / g_tsc_per_ms) * 10000 + ((cycles % g_tsc_per_ms) * 10000) / g_tsc_per_ms;
}
static void pause_ms(uint32_t n) { if (n) task_sleep_ms(n); else task_yield(); }
static uint64_t thread(void) { return g_current ? g_current->id : 1; }
static uint32_t lock(void) { return irq_save(); }
static void unlock(uint32_t f) { irq_restore(f); }
/* fx-e500in combined round (review IN-2): the inputs of Windows 98's power
 * rule (internal.h fw_power_rule). The BIOS date is the SMBIOS type 0
 * release date when the SMBIOS identity is already retained, else the ROM
 * date string at F000:FFF5 (8 bytes, mm/dd/yy, IBM PC/AT BIOS convention);
 * the APM BIOS version is the loader's INT 15h 5300h installation check
 * (boot_info apm, 0 = none). */
#pragma weak thinkpad_ec_smbios_snapshot
int fw_power_rule_inputs(char date[16], unsigned *apm)
{
    const char *source = "none";
    date[0] = 0;
    *apm = g_boot.apm & 0xffffu;
    struct thinkpad_ec_smbios id;
    memset(&id, 0, sizeof(id));
    if (thinkpad_ec_smbios_snapshot) thinkpad_ec_smbios_snapshot(&id);
    if (id.valid && fw_bios_date_value(id.bios_date)) {
        for (unsigned i = 0; i < 15 && id.bios_date[i]; i++) { date[i] = id.bios_date[i]; date[i + 1] = 0; }
        source = "smbios";
    } else {
        const uint8_t *rom = map(0xffff0, 16);
        if (rom) {
            for (unsigned i = 0; i < 8; i++) date[i] = rom[5 + i] >= 0x20 && rom[5 + i] < 0x7f ? (char)rom[5 + i] : '?';
            date[8] = 0;
            unmap(rom, 16);
            source = "rom";
        }
    }
    uint32_t value = 0;
    int rule = fw_power_rule(date, *apm, &value);
    klog("[acpi] power_rule bios_date=%s source=%s value=%u apm=%04x threshold=%u verdict=%s",
         date[0] ? date : "-", source, value, *apm, FW_RULE_ACPI_DATE, rule == FW_RULE_APM ? "apm" : "acpi");
    return 0;
}
/* fx-e500in: AML CMOS reads through the sole native accessor (fs_cmos.inc). */
extern uint8_t fs_cmos_read_bank(unsigned bank, uint8_t index);
static uint8_t cmos_read(unsigned bank, uint8_t index) { return fs_cmos_read_bank(bank, index); }
static ACPI_STATUS access(unsigned space, uint64_t a, unsigned width, UINT64 *value, const ACPI_PCI_ID *pci)
{
    if (!fw_region_check(space, a, width, pci)) return AE_ACCESS;
    if (space == 0) {
        uint32_t f = irq_save();
        if (!fw_region_check(space, a, width, pci)) { irq_restore(f); return AE_ACCESS; }
        *value = width == 8 ? inb(a) : width == 16 ? cpu_inw(a) : inl(a);
        irq_restore(f); return AE_OK;
    }
    if (space == 1) {
        const volatile uint8_t *p = vmm_map_mmio(a, width / 8, true);
        if (!p) return AE_NO_MEMORY;
        uint32_t f = irq_save();
        if (!fw_region_check(space, a, width, pci)) { irq_restore(f); vmm_revoke_mmio((void *)p, width / 8); return AE_ACCESS; }
        *value = width == 8 ? *p : width == 16 ? *(const volatile uint16_t *)p :
                 width == 32 ? *(const volatile uint32_t *)p : *(const volatile uint64_t *)p;
        irq_restore(f);
        vmm_revoke_mmio((void *)p, width / 8); return AE_OK;
    }
    uint32_t f = irq_save();
    /* CF8 selection is the sole PCI mechanism write; preserve the selector. */
    if (!fw_region_check(space, a, width, pci)) { irq_restore(f); return AE_ACCESS; }
    uint32_t old = inl(0xcf8);
    outl(0xcf8, 0x80000000u | pci->Bus << 16 | pci->Device << 11 | pci->Function << 8 | ((uint32_t)a & ~3u));
    uint32_t data = inl(0xcfc); outl(0xcf8, old); irq_restore(f);
    *value = (data >> ((a & 3) * 8)) & (width == 8 ? 255u : width == 16 ? 65535u : UINT32_MAX);
    return AE_OK;
}
static ACPI_STATUS write_access(unsigned space, uint64_t a, unsigned width, UINT64 value, const ACPI_PCI_ID *pci)
{
    /* No generic MMIO/PCI write grants: firmware AML cannot seize another
     * native driver's registers. PM and EC access is exact SystemIO only,
     * and (fx-intelops round 2, lead decision 4b) the bound IGD's OpRegion
     * and its ASLE/SWSCI configuration dwords (regions.c). */
    if (space == 2 && fw_igd_config(pci, a, width)) {
        uint32_t f = irq_save();
        if (!fw_igd_config(pci, a, width)) { irq_restore(f); return AE_ACCESS; }
        uint32_t old = inl(0xcf8);
        outl(0xcf8, 0x80000000u | pci->Bus << 16 | pci->Device << 11 | pci->Function << 8 | ((uint32_t)a & ~3u));
        uint16_t port = (uint16_t)(0xcfc + (a & 3));
        if (width == 8) outb(port, value); else if (width == 16) cpu_outw(port, value); else outl(port, value);
        outl(0xcf8, old); irq_restore(f);
        return AE_OK;
    }
    if (space == 1 && fw_igd_memory(a, width / 8)) {
        volatile uint8_t *p = vmm_map_mmio(a, width / 8, false);
        if (!p) return AE_NO_MEMORY;
        if (width == 8) *p = (uint8_t)value; else if (width == 16) *(volatile uint16_t *)p = (uint16_t)value;
        else if (width == 32) *(volatile uint32_t *)p = (uint32_t)value; else *(volatile uint64_t *)p = value;
        vmm_revoke_mmio((void *)p, width / 8);
        return AE_OK;
    }
    if (space || !fw_region_check(space, a, width, pci)) return AE_ACCESS;
    uint32_t f = irq_save();
    if (!fw_region_check(space, a, width, pci)) { irq_restore(f); return AE_ACCESS; }
    if (width == 8) outb(a, value); else if (width == 16) cpu_outw(a, value);
    else if (width == 32) outl(a, value); else { irq_restore(f); return AE_BAD_PARAMETER; }
    irq_restore(f); return AE_OK;
}
static struct owned_claim { int handle; uint32_t generation; } claims[16];
static unsigned claim_count;
static int sci_claim = -1;
static unsigned sci_number;
static ACPI_OSD_HANDLER sci_handler;
static void *sci_context;
static bool sci_attached;
static ACPI_STATUS claim_port(uint32_t a, uint32_t n)
{
    if (!n || a > 65535 || n > 65536 - a || claim_count == 16) return AE_BAD_ADDRESS;
    for (unsigned i = 0; i < claim_count; i++) {
        const struct resource *r = registry_get(claims[i].handle);
        if (registry_valid(claims[i].handle, claims[i].generation) && r->type == RES_PORT && r->start <= a && r->end >= a + n) return AE_OK;
    }
    int h = registry_claim(RES_PORT, a, a + n, "acpi-power", false);
    if (h < 0) return AE_ACCESS;
    uint32_t gen = registry_get(h)->generation;
    claims[claim_count++] = (struct owned_claim){h, gen};
    if (registry_activate(h, gen) || fw_region_grant(0, h, gen, NULL)) return AE_ACCESS;
    return AE_OK;
}
static bool sci_irq(unsigned irq, const char *owner)
{
    (void)owner;
    if (!sci_handler || irq != sci_number || !fw_writes) return false;
    fw_interrupt = true;
    UINT32 handled = sci_handler(sci_context);
    fw_interrupt = false;
    return handled == ACPI_INTERRUPT_HANDLED;
}
static ACPI_STATUS sci(UINT32 n, ACPI_OSD_HANDLER handler, void *context)
{
    /* ACPI's SCI_INT is a PIC input on this supported legacy model. Require
     * firmware-programmed level polarity in ELCR; never change routing. */
    if (n < 3 || n >= 16 || n == 8 || n == 13 || !g_cpu_tsc || !g_tsc_per_ms ||
        !(inb(0x4d0 + n / 8) & (1u << (n & 7)))) return AE_SUPPORT;
    if (sci_claim < 0) {
        if (claim_count == 16) return AE_LIMIT;
        int h = registry_claim(RES_IRQ, n, n + 1, "acpi-power", true);
        if (h < 0) return AE_ACCESS;
        uint32_t gen = registry_get(h)->generation;
        claims[claim_count++] = (struct owned_claim){h, gen}; sci_claim = h; sci_number = n;
        if (registry_activate(h, gen)) return AE_ACCESS;
    }
    if (n != sci_number) return AE_SUPPORT;
    const struct resource *route = registry_get(sci_claim);
    if (!route || route->state != RS_ACTIVE) return AE_ACCESS;
    if (!handler) return AE_OK; /* qualification before the ACPI_ENABLE write */
    if (sci_attached) return AE_ALREADY_EXISTS;
    sci_handler = handler; sci_context = context;
    if (irq_chain_add(n, sci_irq, "acpi-power")) { sci_handler = NULL; return AE_ACCESS; }
    sci_attached = true; return AE_OK;
}
static ACPI_STATUS unsci(UINT32 n, ACPI_OSD_HANDLER handler)
{
    if (!sci_attached) return AE_OK;
    if (n != sci_number || (handler && handler != sci_handler) || irq_chain_remove(n, sci_irq, "acpi-power")) return AE_ERROR;
    sci_attached = false; sci_handler = NULL; sci_context = NULL; return AE_OK;
}
static bool idle(int handle, uint32_t generation)
{ (void)handle; (void)generation; return !sci_attached; }
static void finish(bool safe)
{
    for (unsigned i = 0; i < claim_count; i++) {
        struct owned_claim *c = &claims[i];
        if (!safe || registry_quiesce(c->handle, c->generation, idle) || registry_release(c->handle, c->generation))
            (void)registry_quarantine(c->handle, c->generation);
    }
    fw_regions_reset(); claim_count = 0; sci_claim = -1;
}
/* ACPI as one provider of ciuki/power_source.h. Soft-off reaches the S5
 * worker only through power_source_soft_off, after the call-73 latch. */
static int acpi_soft_off(void *ctx) { (void)ctx; return acpi_power_off_owned(); }
static bool acpi_can_off(void *ctx) { (void)ctx; return acpi_power_can_off(); }
static bool acpi_can_standby(void *ctx) { (void)ctx; return acpi_power_can_standby(); }
static bool acpi_can_hibernate(void *ctx) { (void)ctx; return acpi_power_can_hibernate(); }
static int acpi_sleep(bool hibernate)
{
    uint64_t end=deadline_after_ms(60000);
    int e;
    while ((e=storage_sync_bounded(end))==-EAGAIN && !deadline_passed(end)) task_sleep_ms(1);
    if (e) return e==-EAGAIN ? -ETIMEDOUT : e;
    e=power_devices_display_prepare();if(e)return e;
    e=display_power_suspend();if(e){power_devices_display_finish();return e;}
    e=input_power_suspend();if(e){int r=display_power_resume();if(r)power_devices_resume_failed();power_devices_display_finish();return r ? r : e;}
    e=power_devices_suspend();
    if (e) {int input=input_power_resume(),video=display_power_resume();
        if(input || video)power_devices_resume_failed();power_devices_display_finish();return input ? input : video ? video : e;}
    bool deep=hibernate || acpi_power_standby_deep();
    e=hibernate ? acpi_power_hibernate_owned() : acpi_power_standby_owned();
    if(deep)ata_power_context_lost();
    pic_pit_resume();
    /* fx-pirq: the firmware's resume code left the PIRQ router with its own
     * values; the links steering programmed get their IRQ back before any
     * device resumes (arch/sleep.c restored the ELCR and the headers). */
    pci_irq_resume();
    (void)file_clock_resync();
    int resumed=power_devices_resume();
    int input=input_power_resume();if(!resumed)resumed=input;
    int video=display_power_resume();if(!resumed)resumed=video;
    if(resumed)power_devices_resume_failed();
    power_devices_display_finish();
    if (!e && !resumed) power_source_event(POWER_SOURCE_ACPI,11,0);
    return resumed ? resumed : e;
}
static int acpi_standby(void *ctx) { (void)ctx;return acpi_sleep(false); }
static int acpi_hibernate(void *ctx) { (void)ctx;return acpi_sleep(true); }
/* fx-18: a healthy APM connection yields to ACPI ownership (EAGAIN until
 * the APM worker disconnected and released); bounded at 3 s. */
static int provider_reserve(void)
{
    /* The forced Off is the same S5 write: ACPI consults no orderly proof of ours. */
    const struct power_source_ops ops = {.soft_off = acpi_soft_off, .soft_off_forced = acpi_soft_off, .can_off = acpi_can_off,
        .can_standby=acpi_can_standby,.standby=acpi_standby,.can_hibernate=acpi_can_hibernate,.hibernate=acpi_hibernate};
    uint64_t end = deadline_after_ms(3000);
    int e;
    while ((e = power_source_reserve(POWER_SOURCE_ACPI, &ops)) == -EAGAIN && !deadline_passed(end)) task_sleep_ms(10);
    if (e == -EAGAIN) { power_source_handoff_cancel(); e = -EBUSY; }
    return e;
}
static int provider_activate(void) { return power_source_activate(POWER_SOURCE_ACPI); }
static void provider_retire(bool uncertain) { power_source_release(POWER_SOURCE_ACPI, uncertain, uncertain ? -EIO : 0); }
static void provider_publish(const struct ciuki_power_status *p) { power_source_publish_record(POWER_SOURCE_ACPI, p); }
static void provider_sleep_request(void) { power_source_event(POWER_SOURCE_ACPI, 1, 0); }
static uint8_t *wake_facs;
static uint8_t saved_vector[4],saved_xvector[8],saved_ospm[4];
static int wake_prepare(uint32_t phys)
{
    if(wake_facs || !phys || !acpi_firmware_extent(g_boot.e820,g_boot.e820_count,phys,64,false)) return -ENOTSUP;
    for(uint64_t p=PAGE_ALIGN_DOWN(phys);p<(uint64_t)phys+64;p+=PAGE_SIZE)
        if(!pmm_is_reserved((uint32_t)p)) return -EPERM;
    uint32_t vector=acpi_arch_wake_prepare(); if(!vector) return -ENOMEM;
    wake_facs=vmm_map_mmio(phys,64,false); if(!wake_facs) return -ENOMEM;
    if(memcmp(wake_facs,"FACS",4)) { vmm_revoke_mmio(wake_facs,64);wake_facs=NULL;return -EINVAL; }
    memcpy(saved_vector,wake_facs+12,4);memcpy(saved_xvector,wake_facs+24,8);memcpy(saved_ospm,wake_facs+36,4);
    memcpy(wake_facs+12,&vector,4);memset(wake_facs+24,0,8);
    uint32_t flags;memcpy(&flags,wake_facs+36,4);flags&=~1u;memcpy(wake_facs+36,&flags,4);
    return 0;
}
static void wake_finish(void)
{
    if(!wake_facs)return;
    memcpy(wake_facs+12,saved_vector,4);memcpy(wake_facs+24,saved_xvector,8);memcpy(wake_facs+36,saved_ospm,4);
    vmm_revoke_mmio(wake_facs,64);wake_facs=NULL;
}
const struct fw_ops fw_kernel_ops = {allocate, release, charge, map, unmap, clock100ns, pause_ms, udelay, thread, lock, unlock, access,
    write_access, claim_port, sci, unsci, finish, provider_reserve, provider_activate, provider_retire, provider_publish,
    run_clock100ns, provider_sleep_request,wake_prepare,wake_finish,acpi_arch_sleep_enter, cmos_read, igd_map};
void *fw_inventory_storage(size_t bytes) { return kpages_alloc(bytes); }
static void com_pnp_thread(void *unused)
{
    (void)unused;
    com_peripherals_start();
}
static void inventory_thread(void *unused)
{
    (void)unused;
    /* G14: a skipped power class (bootstat.h class 5, boot flag bit 29)
     * keeps the read-only inventory of safe mode; the power run is an
     * activation the ASD agent can blame. */
    bool power = !(g_boot.flags & (CBI_F_SAFE_MODE | CBI_F_HW_CHECK)) &&
        !(g_boot.flags & (1u << (CBI_F_SKIP_SHIFT + BOOTSTAT_POWER)));
    if (power && bootstat_begin) bootstat_begin(BOOTSTAT_POWER);
    ACPI_STATUS s = !power ?
        fw_inventory_run(&fw_kernel_ops, g_boot.acpi_rsdp_phys) :
        fw_inventory_power_run(&fw_kernel_ops, g_boot.acpi_rsdp_phys);
    if (power && bootstat_end) bootstat_end(BOOTSTAT_POWER);
    struct ciuki_firmware_page p = {.version = CIUKI_FIRMWARE_VERSION, .size = sizeof(p)};
    (void)firmware_inventory_page(&p);
    klog("[acpi] inventory status=%u devices=%u tables=%u peak=%u flags=%u power_owner=%u", s, p.total, p.table_count, p.peak_bytes, p.flags, fw_power.ownership);
    /* fx-18: APM's admission waits for this decision (firmware-owned ACPI
     * leaves battery/AC/soft-off to the APM BIOS, as Windows 98 does). */
    power_source_acpi_settled(fw_power.ownership);
    /* fx-3: one honest scan record: execution vs wall time, the first
     * failure and where it happened, and the budget expiry if any. */
    struct fw_budget_report b; fw_budget_snapshot(&b);
    klog("[acpi] scan run_us=%u wall_us=%u run_clock=%s first_error=%u first_stage=%s first_node=%s semaphore_timeouts=%u",
         b.scan_run_us, b.scan_wall_us, b.run_clock ? "task" : "wall", b.first_error, b.first_stage,
         b.first_node[0] ? b.first_node : "-", b.semaphore_timeouts);
    /* fx-e500in: the first refused access (kind:address/width) and the
     * load-stage runtime errors tolerated as ACPICA tolerates them. */
    if (b.denied || b.load_tolerated)
        klog("[acpi] denied count=%u first=%s:%x/%u write=%u stage=%s node=%s load_tolerated=%u partial=%u",
             b.denied, b.denied_kind, b.denied_address, b.denied_width, b.denied_write ? 1u : 0u, b.denied_stage,
             b.denied_node[0] ? b.denied_node : "-", b.load_tolerated, b.load_tolerated && !s ? 1u : 0u);
    if (b.cmos_reads || b.rom_maps)
        klog("[acpi] aml cmos_reads=%u rom_maps=%u", b.cmos_reads, b.rom_maps);
    if (b.expired)
        klog("[acpi] budget expired reason=%s stage=%s node=%s run_us=%u wall_us=%u steps=%u run_limit_ms=%u wall_cap_ms=%u scan_cap_ms=%u",
             b.reason, b.stage, b.node[0] ? b.node : "-", b.run_us, b.wall_us, b.steps, b.run_limit_ms, b.wall_cap_ms, FW_SCAN_WALL_MS);
    /* Discovery stays read-only for devices. Import assigned routes from the
     * completed inventory records (the interpreter is terminated, or retained
     * only by the power owner); the COM owner claims before probing. */
    if (!(p.flags&(CIUKI_FIRMWARE_PENDING|CIUKI_FIRMWARE_INCOMPLETE|CIUKI_FIRMWARE_TRUNCATED))) {
        do {
            for (unsigned i=0;i<p.count;i++) (void)com_firmware_assigned(&p.records[i]);
            p.cursor=p.next;
            if (!p.cursor) break;
        } while (!firmware_inventory_page(&p));
    }
    /* fx-3: the EC quirk attaches once ownership is decided, owned or not
     * (on a firmware-owned platform through the legacy EC binding), before
     * serial PnP can spend seconds here. */
    audio_ec_attach();
    /* Serial PnP enumeration waits seconds per port; once ACPI owns SCI,
     * thermal and button events, it must not delay this thread's poll. */
    struct task *com = fw_owned ? task_create_kernel("com-pnp", com_pnp_thread, NULL, P_DEVICE) : NULL;
    if (com) task_start(com);
    else com_peripherals_start();
    while (fw_owned) { fw_power_poll(); task_sleep_ms(20); }
}
void firmware_inventory_start(void)
{
    static bool attempted;
    if (attempted) return;
    attempted = true;
    struct task *t = task_create_kernel("acpi-power", inventory_thread, NULL, P_DEVICE);
    /* Bound so the unavailable record also reaches the power_source cache. */
    if (!t) { fw_bind(&fw_kernel_ops); fw_inventory_unavailable(AE_NO_MEMORY); power_source_acpi_settled(fw_power.ownership); audio_ec_attach(); }
    else task_start(t);
}
