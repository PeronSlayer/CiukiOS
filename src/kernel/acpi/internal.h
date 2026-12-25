/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACPI_INTERNAL_H
#define CIUKI_ACPI_INTERNAL_H
#include "acpi.h"
#include <ciuki/firmware.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define FW_MAX 64u
#define FW_TABLE_MAX (256u * 1024u)
#define FW_ALLOC_MAX (1024u * 1024u)
/* This backend is private to the serialized firmware worker. All callbacks
 * are bounded; table_map validates firmware ownership and returns RO pages.
 * access revalidates the live registry lease immediately before device I/O. */
struct ciuki_power_status;
struct fw_ops {
    void *(*alloc)(size_t);
    void (*free)(void *);
    size_t (*charge)(size_t);
    const void *(*table_map)(uint32_t, uint32_t);
    void (*table_unmap)(const void *, uint32_t);
    uint64_t (*clock)(void); /* monotonic 100 ns */
    void (*pause)(uint32_t); /* ms; zero yields */
    int (*stall)(uint32_t); /* bounded microseconds, never sleeps */
    uint64_t (*thread)(void);
    uint32_t (*lock)(void);
    void (*unlock)(uint32_t);
    ACPI_STATUS (*access)(unsigned, uint64_t, unsigned, UINT64 *, const ACPI_PCI_ID *);
    ACPI_STATUS (*write)(unsigned, uint64_t, unsigned, UINT64, const ACPI_PCI_ID *);
    ACPI_STATUS (*claim)(uint32_t, uint32_t);
    ACPI_STATUS (*sci)(uint32_t, ACPI_OSD_HANDLER, void *);
    ACPI_STATUS (*unsci)(uint32_t, ACPI_OSD_HANDLER);
    void (*finish)(bool); /* false: retain uncertain claims in quarantine */
    /* Kernel-only exclusive ACPI/APM provider (ciuki/power_source.h). NULL in
     * read-only and host fixtures: no reservation and no publication. reserve
     * precedes any ownership write; retire(true) keeps APM excluded. */
    int (*reserve)(void);
    int (*activate)(void);
    void (*retire)(bool uncertain);
    void (*publish)(const struct ciuki_power_status *);
    /* fx-3: the calling task's own execution time (100 ns, monotonic, does
     * not advance while the task waits to run). NULL: wall clock. */
    uint64_t (*run_clock)(void);
    void (*sleep_request)(void);
    /* Private reset-wake backend. prepare reserves/validates low RAM and
     * writes only the FACS wake fields. finish restores their old values. */
    int (*wake_prepare)(uint32_t facs);
    void (*wake_finish)(void);
    int (*sleep_enter)(int (*)(void *),void *);
    /* fx-e500in: read one CMOS byte; bank 0 = 70h/71h, bank 1 = 72h/73h.
     * NULL: AML CMOS access is refused like any unleased port. */
    uint8_t (*cmos_read)(unsigned bank, uint8_t index);
    /* fx-intelops round 2: a writable, write-back kernel view of firmware
     * memory inside the granted IGD OpRegion (fw_igd_memory), for AML
     * SystemMemory regions there; unmapped with table_unmap. NULL: such
     * regions are refused like any other memory outside the tables. */
    void *(*igd_map)(uint32_t address, uint32_t bytes);
};
extern const struct fw_ops fw_kernel_ops;
extern const struct fw_ops *fw_os;
struct fw_table { uint32_t address, length; };
extern struct fw_table fw_tables[FW_MAX];
extern unsigned fw_table_count;
extern uint32_t fw_rsdp;
void fw_bind(const struct fw_ops *ops);
ACPI_STATUS fw_tables_discover(uint32_t rsdp);
/* fx-3: one budgeted firmware operation. `ms` is execution time of the
 * calling task (fw_ops.run_clock), not wall time; a hard wall cap of
 * max(ms, FW_WALL_CAP_MS) and the step count still bound it. Inside a scan
 * (fw_scan_begin..fw_scan_end) the whole scan also has FW_SCAN_WALL_MS. */
#define FW_WALL_CAP_MS 2000u   /* = ACPICA ACPI_MAX_SLEEP, the longest single AML wait upstream admits */
#define FW_SCAN_WALL_MS 10000u /* whole namespace scan, five operation caps */
/* fx-7: the one-shot "load" stage (AcpiInitializeSubsystem + tables +
 * AcpiLoadTables: the whole DSDT/SSDT set is parsed once, in the background
 * acpi task) has its own run-time budget. T23 trial of preview image
 * 423b803a: the load needed ~270 ms of run time (run_us=271905) and the
 * generic 250 ms budget expired it (reason=run stage=load run_us=250006,
 * steps=12322); slower baseline CPUs (hardware-baseline.md) need several
 * times that. 4000 ms of run time gives its wall cap max(4000, 2000) = 4000 ms,
 * still inside FW_SCAN_WALL_MS and the 100000-step bound. Every other stage
 * keeps 250 ms. */
#define FW_LOAD_RUN_MS 4000u
void fw_budget_begin(uint32_t steps, uint32_t ms);
void fw_budget_stage(const char *stage, ACPI_HANDLE node);
void fw_scan_begin(void);
void fw_scan_end(void);
struct fw_budget_report {
    const char *reason;        /* "none", "run", "wall", "scan_wall", "steps", "cancel" */
    const char *stage, *first_stage;
    char node[5], first_node[5];
    uint32_t run_us, wall_us, steps, run_limit_ms, wall_cap_ms;
    uint32_t scan_run_us, scan_wall_us, first_error, semaphore_timeouts;
    bool expired, run_clock;
    /* fx-e500in: accesses the region policy refused (map = AcpiOsMapMemory
     * outside a validated table, io/mem/pci = an OSL read or write), the
     * first one's place, and the runtime errors the load stage tolerated. */
    uint32_t denied, denied_address, denied_width, load_tolerated, cmos_reads, rom_maps;
    const char *denied_kind, *denied_stage;
    char denied_node[5];
    bool denied_write;
};
/* fx-e500in: ACPICA ignores a runtime error in module-level code during the
 * table load ("One runtime error during the table load should not cause the
 * entire table to not be loaded", psobject.c AcpiPsCompleteOp) and in object
 * initialization (nsinit.c); a failing method called from a region operand
 * still aborts and unloads its table (psparse.c, nsload.c), which the
 * inventory then reports as incomplete. Around AcpiLoadTables only, a policy refusal
 * (AE_ACCESS) and the AE_NO_MEMORY/AE_NOT_EXIST ACPICA derives from it are
 * recorded, not made sticky; malformed AML, budget expiry and allocation
 * failures stay fatal. fw_load_tolerated() > 0 marks the namespace partial. */
void fw_load_tolerance(bool on);
/* fx-e500in combined round (review IN-2): Windows 98's rule for who owns
 * power. Windows 98 (Resource Kit, chapter 30 "ACPI and APM": "ACPI is
 * installed only on systems that are listed on the retail compact disc as
 * good ACPI systems", ACPIOption 0 = good list only) and Windows 98 SE/Me
 * (BIOS dated 12/01/1999 or later, bad list excepted) run APM on an older
 * BIOS that has one. fw_bios_date_value parses "mm/dd/yy" or "mm/dd/yyyy"
 * (two-digit years 80-99 are 19xx) into yyyymmdd, 0 when unparseable.
 * fw_power_rule: FW_RULE_ACPI (dated at or after FW_RULE_ACPI_DATE, or no
 * APM BIOS to fall back on, or no usable date: unchanged behaviour) or
 * FW_RULE_APM (older BIOS with an APM BIOS: the firmware keeps power, the
 * namespace still describes the devices). The platform supplies the inputs
 * through fw_power_rule_inputs (weak: absent = ACPI rule, unchanged). */
#define FW_RULE_ACPI_DATE 19991201u
enum { FW_RULE_ACPI, FW_RULE_APM };
uint32_t fw_bios_date_value(const char *date);
int fw_power_rule(const char *date, unsigned apm_version, uint32_t *value);
int fw_power_rule_inputs(char date[16], unsigned *apm_version) __attribute__((weak));
uint32_t fw_load_tolerated(void);
void fw_deny(const char *kind, uint64_t address, unsigned width, bool write);
void fw_budget_snapshot(struct fw_budget_report *);
void fw_budget_cancel(void);
void fw_budget_end(void);
ACPI_STATUS fw_error(void);
ACPI_STATUS fw_run_error(void);
void fw_fail(ACPI_STATUS status);
void fw_alloc_stats(uint32_t *live, uint32_t *peak);
void fw_os_cleanup(void);
ACPI_STATUS fw_inventory_run(const struct fw_ops *ops, uint32_t rsdp);
void fw_inventory_unavailable(ACPI_STATUS status);
void fw_pnp_discover(void);
/* Explicit lease token. Read-only inventory issues no boot grant; the power
 * owner admits only checked PM/EC SystemIO ranges. PCI grants name one BDF. */
int fw_region_grant(unsigned space, int handle, uint32_t generation, const ACPI_PCI_ID *pci);
bool fw_region_check(unsigned space, uint64_t address, unsigned width, const ACPI_PCI_ID *pci);
void fw_regions_reset(void);
/* fx-intelops round 2 (regions.c): inside the granted IGD OpRegion / its
 * ASLE and SWSCI configuration dwords (ciuki/acpi_nodes.h acpi_igd_grant). */
bool fw_igd_memory(uint64_t address, uint64_t bytes);
bool fw_igd_config(const ACPI_PCI_ID *pci, uint64_t address, unsigned width);
#endif
