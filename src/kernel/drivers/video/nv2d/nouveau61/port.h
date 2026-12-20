/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30: the module environment shared by port.c (the nouveau-specific
 * Linux services), excluded.c and device.c (the seam). Not seen by
 * upstream units. Round 4: the module is a whole module of the shared Linux
 * DRM layer; one instance exists (one bound device per boot, as the layer). */
#ifndef CIUKI_NV61_PORT_H
#define CIUKI_NV61_PORT_H
#include "nv61.h"

#define CIUKI_NV61_WINDOWS 32
#define CIUKI_NV61_EXCLUDED_MAX 48

struct ciuki_nv61_window {
    uintptr_t cookie;
    u32 size, offset;
    int bar;          /* -1: a read-only RAM window (a VBIOS image) */
    const u8 *ram;
    u32 shares;       /* round 9: further ioremaps of the identical BAR range (port.c) */
};
/* The PLATFORM VBIOS source's bus address (x86 legacy shadow) and the
 * read-only RAM window for one image (port.c). */
#define CIUKI_NV61_PLATFORM_ROM 0x000c0000u
void __iomem *ciuki_nv61_map_ram(const void *data, u32 size);

struct ciuki_nv61_env {
    struct nv61_io io;
    struct nv61_config cfg;
    struct ciuki_nv61_window windows[CIUKI_NV61_WINDOWS];
    u32 cookie_next;
    const char *excluded[CIUKI_NV61_EXCLUDED_MAX];
    unsigned excluded_count;
    struct nv61_stats stats;
    const void *platform_rom;   /* io.rom(ctx, 1) at bind */
    size_t platform_rom_bytes;
    struct device *pci_device;  /* &pdev->dev of the owner's function */
    struct pci_driver *pci_driver; /* nouveau_drm_init's pci_register_driver */
    struct list_head pci_peers;
    u32 saved_config[16];
    struct { u16 offset, value; } saved_controls[8];
    unsigned saved_control_count;
    bool state_saved, pci_d3, pci_failed;
};

void ciuki_nv61_pci_cleanup(void);

/* The bound module's environment (device.c sets it at bind). */
extern struct ciuki_nv61_env *ciuki_nv61_env;
/* device.c (D3): the owner's VRAM outside its 3D heap, reserved from
 * nouveau's TTM VRAM manager before nouveau allocates (the
 * nouveau_bios_init slot of nouveau_drm_device_init) and released in the
 * nouveau_bios_takedown slot. */
struct nouveau_drm;
int ciuki_nv61_reserve_vram(struct nouveau_drm *);
void ciuki_nv61_release_vram(struct nouveau_drm *);
/* excluded.c: records a call of an entry point outside the module. */
int ciuki_nv61_excluded(const char *name);
/* The layer's bounded record line (linuxdrm/port.h; a layer name, renamed
 * into its namespace by combine_module). */
void ldrm_record(const char *fmt, ...) __printf(1, 2);
#endif
