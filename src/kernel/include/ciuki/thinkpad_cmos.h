/* fx-brightset: the IBM ThinkPad "\CMOS" firmware command (brightness
 * up/down) without an AML interpreter. Kernel-only header.
 *
 * Linux v6.12 drivers/platform/x86/thinkpad_acpi.c sets the backlight of an
 * IBM ThinkPad without the EC quirk (T23: BIOS 1A, no brightness_quirk_table
 * row) in TPACPI_BRGHT_MODE_UCMS_STEP: tpacpi_brightness_set_ucmsstep reads
 * the level from CMOS NVRAM 5Eh and issues TP_CMOS_BRIGHTNESS_UP (4) or
 * _DOWN (5) once per step through issue_thinkpad_cmos_command, i.e. the AML
 * method "\CMOS" (TPACPI_HANDLE(cmos): "A3x, G4x, R32, T23, T30, X22-24,
 * X30"). fx-bright: v6.12 never registers that interface on the T23
 * (brightness_init needs _BCL, which the T23 DSDT lacks), and on the T23
 * \CMOS moves only the NVRAM copy: see TP_EC_BACKLIGHT below.
 * In the T23 DSDT (OEM IBM, table id TP-1A; Red Hat bug 80602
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

/* fx-bright: the panel level itself. On the trial T23 (BIOS 1AET52WW) the
 * \CMOS command proved to step only the firmware's NVRAM copy (boot log
 * upd12p boot 68: "thinkpad-cmos set from=7 to=5 steps=2 final=5 err=0",
 * the panel unchanged until the next POST copied NVRAM back). The live
 * level is the EC's HBRV byte, register 31h (Linux v6.12 thinkpad_acpi.c
 * TP_EC_BACKLIGHT: bits 0-3 level, bit 4 must be zero, bit 5 "ignore scale
 * changes", bits 5-7 kept on a write: TP_EC_BACKLIGHT_CMDMSK). The IBM
 * driver that supported the T23 (ibm-acpi, Linux v2.6.16 ibm_acpi.c
 * brightness_write) and thinkpad-acpi's IBM default until 2009
 * (brightness_mode 3, commit 24d3b77467b6) step with \CMOS AND write
 * register 31h after each step; commit 0e501834f8c2 (2009) moved IBM models
 * whose DSDT lacks the HBRV name, the T23 included, to UCMS only without a
 * T23 report. CiukiOS keeps \CMOS (the firmware's own NVRAM record: the
 * level survives reboot and the hotkeys continue from it) and adds the
 * register 31h write once the register is qualified at boot. */
#define TP_EC_BACKLIGHT 0x31u
#define TP_EC_BACKLIGHT_LVLMSK 0x1fu
#define TP_EC_BACKLIGHT_CMDMSK 0xe0u
#define TP_EC_BACKLIGHT_MBZ 0x10u   /* "must be set to zero to avoid problems" */
/* Brightness modes (thinkpad_acpi TPACPI_BRGHT_MODE_*): UCMS step only, or
 * UCMS step plus the HBRV write (the pre-2009 IBM default, mode 3). */
enum tp_bright_mode { TP_BRIGHT_UCMS, TP_BRIGHT_UCMS_EC };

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
    /* fx-bright: one EC register read/write (RD_EC/WR_EC through the
     * kernel's EC broker), 0 or a negative errno; NULL without an EC. */
    int (*ec_read)(void *ctx, uint8_t reg, uint8_t *value);
    int (*ec_write)(void *ctx, uint8_t reg, uint8_t value);
    enum tp_bright_mode mode;                  /* TP_BRIGHT_UCMS unless selected */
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
/* fx-bright: the whole set path. One \CMOS command per step (the UCMS
 * loop above); in TP_BRIGHT_UCMS_EC mode register 31h is read once and,
 * after each completed command, written with the level of that step
 * (bits 5-7 kept, bit 4 cleared), so the panel follows every step. After
 * the loop the NVRAM level is read back; register 31h is then brought to
 * that level if it differs (also when no step was needed: an equal NVRAM
 * level with a different panel level is repaired) and read back. The NVRAM
 * level stays the truth: a command that fails stops the loop before its
 * register write, so the panel never runs ahead of the firmware's record. */
struct tp_bright_set {
    unsigned from, target, final, steps;   /* NVRAM levels, commands issued */
    struct tp_cmos_result last;            /* the last command's mailbox */
    enum tp_bright_mode mode;
    bool ec_valid;                         /* ec_before read */
    uint8_t ec_before, ec_after;           /* register 31h (ec_after: read back) */
    unsigned ec_writes;
    int ec_error;                          /* 0, an EC errno, or -EIO (read back differs) */
    int error;                             /* the result */
};
/* 0, -EINVAL, -EBUSY, -EIO (NVRAM or, in EC mode, register 31h does not
 * show the level) or an EC errno. */
int tp_bright_set_level(const struct tp_cmos_io *, unsigned target, struct tp_bright_set *out);
/* The HBRV value written for `level` over the current byte `raw`. */
uint8_t tp_hbrv_value(uint8_t raw, unsigned level);
/* The level bits of an HBRV byte (thinkpad_acpi masks with bright_maxlvl). */
unsigned tp_hbrv_level(uint8_t raw);

/* fx-bright: boot qualification of register 31h, after the \CMOS proof.
 * The BIOS loads the panel level from NVRAM at POST, so on a machine whose
 * HBRV is register 31h its level bits equal the NVRAM level and bit 4 is
 * clear. One RD_EC, no write. */
enum tp_hbrv_verdict { TP_HBRV_MATCH, TP_HBRV_MISMATCH, TP_HBRV_RESERVED_BIT, TP_HBRV_READ_ERROR, TP_HBRV_NO_EC };
enum tp_hbrv_verdict tp_hbrv_qualify(const struct tp_cmos_io *, unsigned nvram_level, uint8_t *raw, int *error);
const char *tp_hbrv_verdict_name(enum tp_hbrv_verdict);

/* BOOT.CFG `tpbright=`: 0 turns the \CMOS method off (the level stays read
 * only, as before fx-brightset); `ucms` keeps \CMOS only (fx-brightset's
 * behaviour); `ec` writes register 31h even when the boot qualification
 * disagreed (the read itself must succeed); absent = auto. Same token rules
 * as ecpoll=; `0` wins, then `ucms`, then `ec`. */
enum tp_bright_option { TP_BRIGHT_OPT_AUTO, TP_BRIGHT_OPT_OFF, TP_BRIGHT_OPT_UCMS, TP_BRIGHT_OPT_EC };
enum tp_bright_option tp_bright_option(const char *options, unsigned size);
bool tp_cmos_option_off(const char *options, unsigned size);
/* The mode choice (Linux brightness_init's selection, with the qualified
 * register standing in for the HBRV DSDT name the T23 lacks): UCMS_EC for
 * a qualified register (auto) or a readable one (`tpbright=ec`), UCMS
 * otherwise. *reason names the deciding input. */
enum tp_bright_mode tp_bright_select(enum tp_bright_option, enum tp_hbrv_verdict, const char **reason);
const char *tp_bright_mode_name(enum tp_bright_mode);
#endif
