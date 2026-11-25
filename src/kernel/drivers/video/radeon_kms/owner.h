/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the R300/R4xx KMS 3D owner as a guest of the native
 * radeon2d display owner (docs/design/f7-family-radeon-r300.md section 6).
 * radeon2d keeps the PCI function, BAR2 mapping, framebuffer, cursor and
 * quarantine; this owner borrows the register mapping for a 3D session and
 * gives the engine back with radeon2d's 2D context restored. No PCI claim,
 * no second mapping, no interrupt line, no client mapping.
 *
 * States: IDLE (nothing prepared) -> PREPARED (identity, firmware and memory
 * layout proved; the port is not bound) -> ACTIVE (2D engine idle and saved,
 * port bound to the lent mapping, upstream CP code may run) -> PREPARED
 * (leave: 2D restored and re-proved idle) ... LOST (a fault: radeon2d
 * quarantined, every later request refused for the boot). */
#ifndef CIUKI_RADEON_KMS_OWNER_H
#define CIUKI_RADEON_KMS_OWNER_H
#include "ciuki_radeon_kms.h"

enum radeon_kms_owner_state { RADEON_KMS_IDLE, RADEON_KMS_PREPARED, RADEON_KMS_ACTIVE, RADEON_KMS_LOST };

/* What radeon2d lends. services carries the kernel services the port needs
 * (alloc/free, time, tick, DMA pages, PCI config of the owner's function,
 * user copies, log); the owner fills in the register, firmware, fault and
 * mapping members itself. */
struct radeon_kms_owner_host {
    struct radeon_kms_platform services;
    unsigned int vendor, device;
    unsigned long long aperture_base, register_base;  /* BAR0, BAR2 bus addresses */
    void *register_window;                             /* radeon2d's BAR2 mapping */
    unsigned int register_bytes;
    unsigned int (*read)(void *ctx, unsigned int reg);
    void (*write)(void *ctx, unsigned int reg, unsigned int value);
    unsigned char (*read8)(void *ctx, unsigned int reg);
    int (*write8)(void *ctx, unsigned int reg, unsigned char value);
    /* radeon2d's mapping is still this generation's, the engine active and
     * not quarantined. */
    int (*valid)(void *ctx);
    /* radeon_engine_idle: 0 once the 2D engine proved idle. */
    int (*idle)(void *ctx);
    /* Reads file (a FIRMWARE folder leaf, e.g. "R300_cp.bin") into buffer;
     * *got is the file size even when it exceeds bytes. */
    int (*read_firmware)(void *ctx, const char *file, unsigned char *buffer, unsigned int bytes, unsigned int *got);
    /* radeon_engine_quarantine. */
    void (*quarantine)(void *ctx, const char *reason);
};

/* Identity of the frozen list, MC_FB_LOCATION starting at BAR0 (the upstream
 * r300_mc_program then rewrites the same start: no display relocation,
 * decision D8), and the CP microcode files present in the FIRMWARE folder,
 * each a non-zero multiple of 8 bytes. -95 for devices outside the list
 * (R100/R200 stay with the DRI1 port), -19 for a refused layout, -2 when no
 * microcode file loads. The host is copied. */
int radeon_kms_owner_prepare(const struct radeon_kms_owner_host *host);
/* PREPARED -> ACTIVE: the 2D engine idle, its context saved, the port bound. */
int radeon_kms_owner_enter(void);
/* ACTIVE -> PREPARED: 2D context restored and re-proved idle, port unbound.
 * The caller has stopped the CP (upstream r100_cp_disable) first. */
int radeon_kms_owner_leave(void);
/* radeon2d's runtime_stop: -16 (EBUSY) while ACTIVE; else forgets the lent
 * mapping (IDLE). LOST stays LOST and answers 0 (nothing is held). */
int radeon_kms_owner_stop(void);
enum radeon_kms_owner_state radeon_kms_owner_state(void);
const char *radeon_kms_owner_reason(void);
#endif
