/* fx-brightset: the IBM ThinkPad "\CMOS" firmware command (brightness
 * up/down) without an AML interpreter. Kernel-only header.
 *
 * Linux v6.12 drivers/platform/x86/thinkpad_acpi.c sets the backlight of an
 * IBM ThinkPad without the EC quirk (T23: BIOS 1A, no brightness_quirk_table
 * row) in TPACPI_BRGHT_MODE_UCMS_STEP: tpacpi_brightness_set_ucmsstep reads
 * the level from CMOS NVRAM 5Eh and issues TP_CMOS_BRIGHTNESS_UP (4) or
 * _DOWN (5) once per step through issue_thinkpad_cmos_command, i.e. the AML
 * method "\CMOS" (TPACPI_HANDLE(cmos): "A3x, G4x, R32, T23, T30, X22-24,
 * X30"). In the T23 DSDT (OEM IBM, table id TP-1A; Red Hat bug 80602
 * attachment 89047) and the T30 DSDT (TP-1I, attachment 88962) that method
 * is, byte for byte identical in both:
 *
 *   Method (CMOS, 1) { Return (SMI (0x02, Arg0, 0, 0, 0)) }
 *   Method (SMI, 5) { Acquire (MSMI, 0xFFFF)
 *       CMD = Arg0; PAR0 = Arg1; PAR1 = Arg2; PAR2 = Arg3; PAR3 = Arg4
 *       APMC = 0xF5
 *       While (ERR == 1) { Sleep (100); APMC = 0xF5 }
 *       Local0 = PAR0; Release (MSMI); Return (Local0) }
 *   OperationRegion (SMI0, SystemIO, 0xB2, 1)  Field { APMC, 8 }
 *   OperationRegion (MNVS, SystemMemory, <base>, 0x1000)
 *   Field (MNVS, AnyAcc, NoLock, Preserve) { Offset (0xFC0), CMD, 8,
 *       ERR, 32, PAR0, 32, PAR1, 32, PAR2, 32, PAR3, 32 }
 *   EC queries _Q14 / _Q15 (Fn+Home / Fn+End): \CMOS (4) / \CMOS (5)
 *
 * This module copies that sequence. It runs only when the machine's own
 * DSDT carries those exact AML bytes (tp_cmos_dsdt_match), which also
 * yields the MNVS base, and the brightness command is trusted only after a
 * read-back of NVRAM 5Eh proved one step and its reversal
 * (tp_cmos_probe). The pure functions are host-tested
 * (tests/host/thinkpad_cmos_test.c) against a twin of the SMI handler.
 * Decisions: docs/design/power-display.md "ThinkPad \CMOS brightness".
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_THINKPAD_CMOS_H
#define CIUKI_THINKPAD_CMOS_H
#include <stdbool.h>
#include <stdint.h>

/* thinkpad_acpi.c TP_CMOS_* */
#define TP_CMOS_BRIGHTNESS_UP 4u
#define TP_CMOS_BRIGHTNESS_DOWN 5u
/* The DSDT's SMI0/APMC and the SMI() call of \CMOS. */
#define TP_CMOS_APMC_PORT 0xb2u
#define TP_CMOS_APMC_VALUE 0xf5u
#define TP_CMOS_SMI_FUNCTION 0x02u
#define TP_CMOS_MNVS_LENGTH 0x1000u
/* The MNVS field: CMD at 0xFC0, then ERR, PAR0-PAR3 (32 bits, unpadded). */
#define TP_CMOS_MAILBOX 0xfc0u
#define TP_CMOS_OFF_CMD 0u
#define TP_CMOS_OFF_ERR 1u
#define TP_CMOS_OFF_PAR0 5u
#define TP_CMOS_OFF_PAR1 9u
#define TP_CMOS_OFF_PAR2 13u
#define TP_CMOS_OFF_PAR3 17u
#define TP_CMOS_MAILBOX_LENGTH 21u
/* SMI(): While (ERR == 1) { Sleep (100); APMC = 0xF5 }. The AML waits
 * without a bound; here at most TP_CMOS_BUSY_RETRIES re-triggers (2 s). */
#define TP_CMOS_BUSY_ERR 1u
#define TP_CMOS_BUSY_SLEEP_MS 100u
#define TP_CMOS_BUSY_RETRIES 20u
/* NVRAM read-back: a level is accepted within this many 10 ms re-reads. */
#define TP_CMOS_SETTLE_READS 5u
#define TP_CMOS_SETTLE_MS 10u

struct tp_cmos_mailbox {
    uint32_t mnvs;        /* OperationRegion (MNVS) base, physical */
    uint32_t phys;        /* mnvs + TP_CMOS_MAILBOX */
};
/* Searches a whole DSDT (header included) for the exact T23/T30 AML of
 * SMI0/APMC, the MNVS mailbox field, SMI, CMOS and _Q14/_Q15; each must
 * occur exactly once and the MNVS region be SystemMemory, 0x1000 bytes, a
 * 32-bit base. 0 with *out filled, or -ENOENT with *why naming the
 * missing or ambiguous piece. */
int tp_cmos_dsdt_match(const uint8_t *table, uint32_t len, struct tp_cmos_mailbox *out, const char **why);

struct tp_cmos_io {
    void *ctx;
    volatile uint8_t *mailbox;                 /* TP_CMOS_MAILBOX_LENGTH bytes at mnvs + 0xFC0 */
    void (*apmc)(void *ctx, uint8_t value);    /* OUT 0B2h; the SMI completes before it returns */
    void (*sleep_ms)(void *ctx, uint32_t ms);
    uint8_t (*nvram)(void *ctx);               /* CMOS NVRAM 5Eh */
    /* Runs one trigger (mailbox stores, OUT 0B2h, ERR/PAR0 loads) with no
     * other firmware caller of port 0B2h in flight: the kernel holds the
     * BIOS VM request lock (the APM BIOS issues its own SMIs through 0B2h,
     * biosvm.h biosvm_firmware_exclusive). Its result, or the step's when
     * NULL. A refusal (-EAGAIN) means nothing was written or triggered. */
    int (*exclusive)(void *ctx, int (*step)(void *arg), void *arg);
};
struct tp_cmos_result {
    uint32_t err, par0;   /* the mailbox after the SMI (SMI() returns PAR0) */
    unsigned retries;     /* busy re-triggers */
};
/* \CMOS (cmd): SMI (0x02, cmd, 0, 0, 0). 0, -EBUSY when ERR still reads
 * 1 after TP_CMOS_BUSY_RETRIES (the AML ignores every other ERR value, and
 * so does this copy: the NVRAM read-back is the proof), or the exclusive
 * hook's refusal (-EAGAIN: the first trigger did not run; on a busy
 * re-trigger the command may have run, -EBUSY). */
int tp_cmos_command(const struct tp_cmos_io *, uint8_t cmd, struct tp_cmos_result *);
/* The current level (thinkpad_acpi tpacpi_brightness_nvram_get, 0..7). */
unsigned tp_cmos_level(const struct tp_cmos_io *);

enum tp_cmos_verdict { TP_CMOS_PROVEN, TP_CMOS_BUSY, TP_CMOS_NO_CHANGE, TP_CMOS_WRONG_STEP, TP_CMOS_NOT_RESTORED };
struct tp_cmos_probe {
    unsigned before, stepped, restored;   /* NVRAM levels */
    uint8_t first, second;                /* commands issued (0 when not issued) */
    struct tp_cmos_result r1, r2;
    enum tp_cmos_verdict verdict;
};
/* The boot proof: one step away from the current level (up from 0..6, down
 * from 7), NVRAM must show exactly that step; then the reverse command,
 * issued whenever the first one completed, must bring NVRAM back. Returns
 * 0 only for TP_CMOS_PROVEN; -EAGAIN (verdict busy, first = 0) when the
 * exclusive hook refused the first trigger: nothing ran, retry later. */
int tp_cmos_probe(const struct tp_cmos_io *, struct tp_cmos_probe *);
const char *tp_cmos_verdict_name(enum tp_cmos_verdict);

/* thinkpad_acpi tpacpi_brightness_set_ucmsstep: one command per step from
 * the NVRAM level to `target` (0..7), then the read-back. 0, -EINVAL,
 * -EBUSY (a command stayed busy) or -EIO (NVRAM does not show target).
 * *final is the level read back, *steps the commands issued. */
int tp_cmos_set_level(const struct tp_cmos_io *, unsigned target, unsigned *final, unsigned *steps,
                      struct tp_cmos_result *last);
/* BOOT.CFG `tpbright=0` turns the \CMOS method off (the level stays read
 * only, as before fx-brightset); same token rules as ecpoll=. */
bool tp_cmos_option_off(const char *options, unsigned size);
#endif
