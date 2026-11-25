/* SPDX-License-Identifier: MIT
 * fx-nv30: seam of the Linux stable v6.1.100 nouveau port for NV30/NV40
 * (docs/design/f7-family-nvidia-nv30.md). The whole port (the nvkm and nvif
 * units of build.py, lib/rbtree.c and the CiukiOS glue) is linked into one
 * object that exports only nv61_*.
 *
 * Ownership (decision D2 of the design document): the display owner (nv2d)
 * keeps the PCI function, the scanout and the VBE fallback. For a board
 * whose PMC_BOOT_0 chipset is 0x30-0x4f or 0x63/0x67/0x68 it hands PFIFO,
 * PGRAPH, PRAMIN/RAMIN and the RAMIN tail of VRAM to this port and to no
 * other; NV04-NV2x boards go to the Linux v3.3 port (nv2d/mesa) and never
 * reach nv61_create (it refuses them with -ENODEV before touching a
 * register beyond PMC_BOOT_0).
 *
 * Lifecycle: nv61_create builds the PCI function record, runs the original
 * nvkm_device_pci_new(pdev, cfg, dbg, true, true, ~0ULL) of
 * nouveau_drm_probe, then the nvif client and NV_DEVICE object of
 * nouveau_drm_device_init/nouveau_cli_init (which runs nvkm_device_init).
 * nv61_destroy releases them in reverse and leaves the engines idle. */
#ifndef CIUKI_NV61_H
#define CIUKI_NV61_H
#include <stdint.h>
#include <stddef.h>

/* Owner services. read/write reach PCI BAR bar at byte offset off (BAR0 the
 * registers, BAR1 the VRAM aperture, BAR2/BAR3 the NV40 RAMIN aperture);
 * the 8/16-bit forms serve the VBIOS/VGA paths. config_* are PCI
 * configuration cycles of the owner's function. dma_alloc returns one
 * pinned, coherent 4 KiB page below 4 GiB and its bus address. vmap may be
 * NULL (host-memory object mapping then fails with -EFAULT, as Linux when
 * vmap fails). step is one wait step of the owner (on the host: the GPU
 * model advances); it may be NULL. */
struct nv61_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t (*read)(void *, int bar, uint32_t off);
    void (*write)(void *, int bar, uint32_t off, uint32_t value);
    uint16_t (*read16)(void *, int bar, uint32_t off);
    void (*write16)(void *, int bar, uint32_t off, uint16_t value);
    uint8_t (*read8)(void *, int bar, uint32_t off);
    void (*write8)(void *, int bar, uint32_t off, uint8_t value);
    int (*config_read)(void *, int where, uint32_t *value, int bytes);
    int (*config_write)(void *, int where, uint32_t value, int bytes);
    uint8_t (*port_in)(void *, uint16_t port);
    void (*port_out)(void *, uint16_t port, uint8_t value);
    uint64_t (*now_ns)(void *);
    void (*delay_us)(void *, unsigned);
    void *(*dma_alloc)(void *, uint32_t *bus);
    void (*dma_free)(void *, void *, uint32_t bus);
    void *(*vmap)(void *, void **pages, uint32_t count);
    void (*vunmap)(void *, void *);
    int (*bus_master)(void *, int);
    void (*step)(void *);
    void (*log)(void *, const char *);
};

/* The adapter as the owner found it. bar_bus/bar_bytes are the PCI BARs
 * (bus addresses and lengths; 0 when absent). cookie_base is the start of
 * a reserved, never dereferenced virtual range of cookie_bytes used for the
 * ioremap cookies (an upstream dereference of an __iomem pointer then
 * faults instead of touching memory). cfg/dbg are the nouveau "config" and
 * "debug" module options (may be NULL). */
struct nv61_config {
    uint16_t vendor, device, subsystem_vendor, subsystem_device;
    uint8_t revision, bus, devfn, pcie, agp;
    uint32_t bar_bus[6], bar_bytes[6];
    uint32_t irq;
    uintptr_t cookie_base;
    uint32_t cookie_bytes;
    const char *cfg, *dbg;
};

struct nv61_stats {
    uint64_t reads, writes, irqs, works, warnings, lock_faults, bugs;
    uint32_t excluded_calls;          /* constructors/functions of excluded.c reached */
    uint32_t chipset, chiprev, card_type, family;
    uint64_t ram_size, ram_user;
    uint32_t channels_max;
};

struct nv61;
/* -ENODEV for a chipset outside NV30-NV4x/NV6x (left to its own owner). */
int nv61_create(const struct nv61_io *, const struct nv61_config *, struct nv61 **);
int nv61_destroy(struct nv61 *);
/* Deliver pending interrupts (the handler request_irq recorded) and due
 * work items; nonzero once a BUG() quarantined the port. */
int nv61_poll(struct nv61 *);
void nv61_get_stats(const struct nv61 *, struct nv61_stats *);
/* Name of the n-th excluded entry point reached (NULL past the end). */
const char *nv61_excluded_name(const struct nv61 *, unsigned n);

/* Round-1 submission harness (replaced in round 3 by the unmodified
 * nouveau_chan.c, nouveau_dma.c and nouveau_abi16.c on the shared GPU
 * platform's TTM/GEM): the channel and object sequence of
 * nouveau_channel_prep/nouveau_channel_dma/nouveau_channel_init for a VRAM
 * push buffer and of nouveau_abi16_ioctl_grobj_alloc, issued through the
 * unmodified nvif library to the unmodified nvkm units, and the ring
 * writes of nouveau_dma.h (OUT_RING, WRITE_PUT). */
struct nv61_chan;
struct nv61_chan_info {
    int chid;
    uint32_t oclass;                  /* channel class nvkm accepted (NV40_CHANNEL_DMA ...) */
    uint64_t push_addr;               /* VRAM offset of the push buffer */
    uint32_t push_bytes;
    uint32_t user_put, user_get;      /* USER register offsets */
};
int nv61_chan_new(struct nv61 *, uint32_t vram_handle, uint32_t gart_handle, struct nv61_chan **);
int nv61_chan_info(const struct nv61_chan *, struct nv61_chan_info *);
/* nvif_object_ctor(&chan->user, "abi16EngObj", handle, oclass, NULL, 0). */
int nv61_chan_object(struct nv61_chan *, uint32_t handle, uint32_t oclass);
/* OUT_RING of count words at the current position (RING_SPACE first). */
int nv61_chan_emit(struct nv61_chan *, const uint32_t *words, uint32_t count);
/* FIRE_RING: WRITE_PUT of the current position. */
int nv61_chan_kick(struct nv61_chan *);
/* The USER GET register (bytes, push-buffer relative). */
uint32_t nv61_chan_get(struct nv61_chan *);
void nv61_chan_del(struct nv61_chan **);
#endif
