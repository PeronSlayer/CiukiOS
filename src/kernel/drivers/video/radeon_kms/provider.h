/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 continuation 18 (docs/design/f7-family-radeon-r300.md 21.29): the
 * R100–R4xx module as the display's KMS provider, the owner the ATI 6.14.6
 * KMS DDX runs on (lead decision 2026-11-28 16:55: the ATI KMS driver is the
 * 2D owner whenever this path is selected). Unlike the guest owner of
 * owner.h (radeon2d keeps the scanout, the module borrows a 3D heap and the
 * engine per session), the provider owns the whole VRAM aperture
 * (radeon_kms_load refuses a provider whose heap is not [0, VRAM size),
 * device.c), the CRTCs (the display path of radeon_driver_load_kms:
 * radeon_modeset_init) and the CP for as long as it is loaded: there is no
 * 2D context to save or restore and no presenter section per CS, as in
 * Linux, where radeon.ko owns the chip from probe to remove.
 *
 * Lifecycle (one at a time with the guest owner: radeon_kms_bind refuses a
 * second binding):
 *   IDLE -load-> LOADED: identity of the frozen list, the family's CP
 *     microcode through the firmware service, the port bound
 *     to the caller's register window and on-demand aperture maps, upstream
 *     radeon_driver_load_kms with kms_provider (radeon_device_init and
 *     radeon_modeset_init); a board that loads without acceleration is
 *     unloaded again (-19).
 *   LOADED -unload-> IDLE: refused (-16) while a DRM file or a front lease
 *     is live; radeon_driver_unload_kms (radeon_modeset_fini,
 *     radeon_device_fini: CP and interrupts stopped; the module writes the
 *     eight BIOS scratch words it recorded back, device.c D9), the port
 *     unbound, bus mastering off and proved.
 *   any -fault-> LOST: the caller's quarantine hook; the module's interrupt
 *     action off; unload then proves bus mastering off before releasing. */
#ifndef CIUKI_RADEON_KMS_PROVIDER_H
#define CIUKI_RADEON_KMS_PROVIDER_H
#include "ciuki_radeon_kms.h"

enum radeon_kms_provider_state { RADEON_KMS_PROVIDER_IDLE, RADEON_KMS_PROVIDER_LOADED, RADEON_KMS_PROVIDER_LOST,
                                  RADEON_KMS_PROVIDER_FROZEN };

struct radeon_kms_provider_host {
    void *ctx;
    const struct linuxdrm_platform *services;
    unsigned int vendor, device, irq, subsystem_vendor, subsystem_device;
    /* BAR0 bus address and the whole VRAM the module owns (its BAR0
     * length); BAR2 and the caller's mapping of it. */
    unsigned long long aperture_base, aperture_bytes, register_base;
    void *register_window;
    unsigned int register_bytes;
    unsigned int (*read)(void *ctx, unsigned int reg);
    void (*write)(void *ctx, unsigned int reg, unsigned int value);
    unsigned char (*read8)(void *ctx, unsigned int reg);
    int (*write8)(void *ctx, unsigned int reg, unsigned char value);
    int (*config)(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value);
    int (*rom)(void *ctx, const unsigned char **data, size_t *bytes);
    void (*rom_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* On-demand aperture maps (the layer's ioremap) and their applied
     * cache query (design 21.19). */
    void *(*io_map)(void *ctx, unsigned int offset, unsigned int bytes, int caching);
    void (*io_unmap)(void *ctx, void *address, unsigned int bytes);
    int (*io_query)(void *ctx, const void *address, unsigned int bytes,
                     unsigned long long *physical, int *applied);
    /* The caller's register claim and mapping are still this generation's. */
    int (*valid)(void *ctx);
    /* The device is lost for the boot (the display falls back to VESA). */
    void (*quarantine)(void *ctx, const char *reason);
    /* Module parameters; NULL: radeon_kms_default_params. kms_provider is
     * always set by the owner. */
    const struct radeon_kms_params *params;
};

int radeon_kms_provider_load(const struct radeon_kms_provider_host *host);
int radeon_kms_provider_unload(void);
/* fx-r300 c22 (docs/design/f7-family-radeon-r300.md 21.35): the firmware
 * hand-back with the module kept loaded.
 *   LOADED -suspend-> FROZEN: radeon_kms_freeze (radeon_pmops_freeze, the
 *     VGA BIOS's scratch words back), then bus mastering off and read back
 *     (pci_save_state + pci_disable_device of Linux's suspend path, the
 *     device left powered). Refused (-16) while an aperture mapping of the
 *     module is live: the firmware gets an aperture nothing maps. A refusal
 *     before the bus-master step thaws again and stays LOADED.
 *   FROZEN -resume-> LOADED: the saved command register back and read back
 *     (pci_restore_state), then radeon_kms_thaw (radeon_pmops_thaw: re-post
 *     from the BIOS tables, startup, ring tests, every CRTC's mode forced).
 *     A device that comes back without acceleration is LOST (-5): the
 *     caller unloads it.
 *   FROZEN -unload-> IDLE: radeon_driver_unload_kms on the stopped device
 *     (its fini writes only the off values the freeze already wrote). */
int radeon_kms_provider_suspend(void);
int radeon_kms_provider_resume(void);
/* c22: while FROZEN the caller may give the register window back (the
 * module touches no register: interrupts off, every request gated) and
 * claim it again before the resume or the unload: rehost takes the new
 * claim's host record, which must name the same function, register range
 * and window (-22 otherwise); the resume and the unload of a FROZEN
 * module refuse (-16) while the window is not valid. */
int radeon_kms_provider_rehost(const struct radeon_kms_provider_host *host);
/* Aperture mappings of the module now live (io_map minus io_unmap). */
unsigned int radeon_kms_provider_maps(void);
enum radeon_kms_provider_state radeon_kms_provider_state(void);
const char *radeon_kms_provider_reason(void);
#endif
