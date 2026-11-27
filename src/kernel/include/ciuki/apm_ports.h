/* fx-18: the bounded chipset I/O window the real-mode APM BIOS may use
 * while the BIOS VM runs an APM call (docs/design/acpi-events-power.md,
 * "APM when the OS does not own ACPI"). Kernel-only; no ABI record.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_APM_PORTS_H
#define CIUKI_APM_PORTS_H
#include <stdint.h>
#include <stdbool.h>

/* FADT fixed-hardware SystemIO blocks; 0 = absent or not SystemIO. */
struct apm_pm_blocks {
    uint16_t pm1a_evt, pm1b_evt, pm1a_cnt, pm1b_cnt, pm2_cnt, pm_tmr, gpe0, gpe1, smi_cmd;
    uint8_t pm1_evt_len, pm1_cnt_len, pm2_cnt_len, pm_tmr_len, gpe0_len, gpe1_len;
};
enum apm_port_kind {
    APM_PORT_NONE, APM_PORT_APMC, APM_PORT_PM1_EVT, APM_PORT_PM1_CNT, APM_PORT_PM2_CNT,
    APM_PORT_PM_TMR, APM_PORT_GPE, APM_PORT_CHIPSET, APM_PORT_DELAY,
    APM_PORT_SMI_EN /* fx-powerdisp: ICH SMI_EN (PMBASE+30h), bounded write-back */
};
struct apm_port_range { uint16_t first, last; uint8_t kind; };
#define APM_PORT_RANGES 16u
#define APM_PORT_SOURCE_FADT 1u
#define APM_PORT_SOURCE_CHIPSET 2u
struct apm_port_window {
    uint8_t count, source;
    struct apm_port_range ranges[APM_PORT_RANGES];
    /* fx-powerdisp: SMI_EN bits the BIOS may write as 1 (the enables it
     * found set, plus EOS) and the bits it may not clear (GBL_SMI_EN and
     * APMC_EN when set): apm_port_window_smi_en. */
    uint32_t smi_en_allowed, smi_en_keep;
};
enum apm_port_verdict { APM_PORT_DENY, APM_PORT_ALLOW, APM_PORT_ABSORB };

/* B2h/B3h, the FADT blocks when given, the chipset PMBASE block (read
 * only) when chipset_len is nonzero, and port 80h. Specific blocks precede
 * the chipset window so the first containing range decides. */
void apm_port_window_build(struct apm_port_window *, const struct apm_pm_blocks *fadt,
                           uint16_t chipset_base, uint16_t chipset_len);
/* Pure decision for one CPU access [port, port+width-1] during APM
 * function `function` (AX). *reason names a denial; *kind the range. */
/* fx-powerdisp: the T23 APM BIOS's Connect (5301h) writes SMI_EN's low byte
 * (OUT DX,AL, DX=1030h, AL=23h: GBL_SMI_EN|EOS|APMC_EN, the enables already
 * set) on every trial since fx-18; the read-only chipset rule denied it and
 * APM never connected. On the qualified chipset window the 4-byte SMI_EN
 * register admits writes that set no enable which is not already set
 * (`current`, read after the f1-94 mitigation, so a cleared LEGACY_USB_EN
 * stays cleared; BIOS_RLS never) and clear neither GBL_SMI_EN nor APMC_EN.
 * Intel 290716-001 9.8.3.14. No-op without the chipset range. */
void apm_port_window_smi_en(struct apm_port_window *, uint16_t chipset_base, uint32_t current);
enum apm_port_verdict apm_port_check(const struct apm_port_window *, uint16_t port, unsigned width,
                                     bool write, uint32_t value, uint16_t function,
                                     uint8_t *kind, const char **reason);
const char *apm_port_kind_name(uint8_t kind);
/* fx-apm2: the APM BIOS's software-SMI command ports (APM_CNT B2h, the
 * FADT SMI_CMD when it differs) execute natively in the BIOS VM: the TSS
 * I/O bitmap admits one byte each while an APM call runs. The SMI that a
 * write raises saves the state of the context that executed the OUT, and
 * the SMI handler reads the APM request from that saved state and writes
 * the result (registers and FLAGS) back into it (coreboot
 * southbridge/intel/common/smihandler.c smi_apmc_find_state_save; Intel
 * SDM vol. 3C ch. 32 SMRAM state save map). Emulated from ring 0, the
 * SMI saved the monitor's registers: the T23 BIOS's Connect then spun on
 * JP $ (7A FE at f000:677b, PF set) until the 2 s deadline (fx-apm2).
 * Only isolated bytes are listed (no granted neighbour), so every word or
 * dword access still traps into apm_port_check (apmc_width), as does
 * APM_STS (B3h). Returns the count (<= max) in `ports`. */
#define APM_NATIVE_PORTS 2u
unsigned apm_port_window_native(const struct apm_port_window *, uint16_t *ports, unsigned max);
/* True for the SMI-raising byte of an APMC range (its first port; APM_STS
 * at +1 is a plain data register the monitor may emulate). */
bool apm_port_smi_command(const struct apm_port_window *, uint16_t port);
/* ACPI layer: the FADT blocks captured by the inventory (0, or -ENOENT
 * without tables), and the legacy-EC hold around one APM BIOS call
 * (acpi/ec.c: 0 held or nothing to exclude, -EAGAIN busy at the deadline). */
int acpi_pm_blocks(struct apm_pm_blocks *);
int acpi_ec_firmware_hold(unsigned ms);
void acpi_ec_firmware_release(void);
#endif
