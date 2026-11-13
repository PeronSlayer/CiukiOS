/* Internal hardware sweep/reset seams; no process or boot-info ABI changes.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_REBOOT_H
#define CIUKI_REBOOT_H
#include <stdint.h>
#include <stdbool.h>

struct reboot_ops {
    void (*disable)(void *);
    uint8_t (*status)(void *);
    void (*pulse)(void *);
    void (*delay)(void *);
    void (*triple)(void *);
    /* Optional (T23 c42f556e, review 3 finding 3): a qualified hard PCI
     * reset (ICH/PIIX reset control register 0CF9h, SYS_RST=1 with RST_CPU
     * rising in one write, reboot_cf9_writes; PCIRST# asserted for 1 ms; not
     * FULL_RST), on Intel ISA/LPC bridges only. The ordinary path tries it
     * after the keyboard controller (fx-t34-reboot round 2). Returns whether
     * it was written (unqualified: false, nothing written). */
    bool (*hard)(void *);
    /* Optional (fx-t34-reboot): the firmware handoff before any reset: the
     * CMOS shutdown status byte (0Fh) set to 0, "normal POST", as Linux's
     * machine_real_restart does, so the POST never resumes through a stale
     * 40:67h vector a firmware call (APM BIOS in the BIOS VM) left armed. */
    void (*firmware)(void *);
    /* Optional: pre-discovered FADT reset byte, true when written. */
    bool (*acpi)(void *);
    /* Optional: lock-free attempt records; never disk I/O after the fence. */
    void (*record)(void *, const char *method, const char *result);
};
/* One bounded pass: firmware preparation, ACPI, keyboard, ACPI, keyboard,
 * qualified CF9, triple fault. A returned pass must be retried by the caller.
 * delay() stalls about one microsecond without relying on IRQs. */
void reboot_sequence(const struct reboot_ops *, void *);
#define REBOOT_KBD_POLLS 65536u
#define REBOOT_KBD_PULSES 10u
#define REBOOT_ACPI_SETTLE 15000u
/* fx-t34-reboot: the RST_CNT (0CF9h) writes of a hard reset without power
 * cycling from the register's current value: reserved bits kept, FULL_RST
 * clear. An ICH (two_step false) gets one write of SYS_RST|RST_CPU, the
 * ICH3-M datasheet's "hard reset without cycling" equivalent and the single
 * byte an ACPI FADT RESET_REG writes; never SYS_RST rising alone while
 * RST_CPU is 0, which ICH3-M Table 5-30 lists as an INIT# (soft reset)
 * source. A set RST_CPU is first written back to 0 with SYS_RST 0 (no
 * reset event). A PIIX/PIIX3/PIIX4 (two_step true) keeps the Linux
 * BOOT_CF9 order, SYS_RST then SYS_RST|RST_CPU, which PIIX requires.
 * Returns the number of writes (1 to 3) stored in out. */
unsigned reboot_cf9_writes(uint8_t current, bool two_step, uint8_t out[3]);
#define REBOOT_HARD_SETTLE 1000u   /* 1 us stalls after 0CF9h: PCIRST# lasts 1 ms */
/* The qualified hard PCI reset alone (review 5, finding 1): for a forced
 * restart whose device fence left DMA unresolved, PCIRST# is the only safe
 * reset; the CPU-only steps are never taken. Returns false when unqualified
 * (nothing written) and true when written but the machine is still running. */
bool reboot_pci_reset(const struct reboot_ops *, void *);
__attribute__((noreturn)) void kernel_reboot(void);
void reboot_discover(void);       /* read-only boot discovery, before devices stop */
void reboot_plan_report(void);    /* selected order, checkpointed before ATA fence */
/* -ENOTSUP without a qualified bridge, -EIO when the written reset did not
 * take; both leave every resource as it is (the user resets the machine). */
int kernel_reboot_pci_only(void);

struct storage;
/* Only the existing boot-volume SYSTEM/BOOT.CFG is writable through this seam.
 * NULL removes its probe line. Other options are preserved, total <=127 bytes. */
int storage_boot_cfg(struct storage *, const char *request);

struct probe_selection;
struct probe_tables;
struct probe_hooks;
struct sweep_cursor { unsigned phase, step; uint32_t state; char run[9]; };
struct sweep_step { unsigned phase, index, boot; const char *name; bool panic; };
#define SWEEP_PENDING (1u << 18)
#define SWEEP_ALL_PHASE 4u /* phase 3 is DOS; cursor metadata is internal */
bool sweep_parse(const char *, unsigned, struct sweep_cursor *);
unsigned sweep_count(unsigned, const struct probe_tables *);
bool sweep_at(unsigned, unsigned, const struct probe_tables *, struct sweep_step *);
int sweep_dispatch(const struct sweep_step *, const struct sweep_cursor *,
                   const struct probe_tables *, const struct probe_hooks *);
#endif
