/* Private native adapter interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NV2D_PRIVATE_H
#define CIUKI_NV2D_PRIVATE_H
#include <ciuki/display_driver.h>
#define NV2D_MMIO_BYTES 0x810000u
#define NV2D_TAIL_BYTES 0x20000u
#define NV2D_NV40_TAIL_BYTES 0x100000u
#define NV2D_SCRATCH_BYTES 0x4000u
#define NV2D_RING_WORDS 8192u
#define NV2D_SKIPS 8u
#define NV2D_PUT (NV2D_FIFO + 0x40u)
#define NV2D_GET (NV2D_FIFO + 0x44u)
#define NV2D_FIFO 0x800000u
#define NV2D_FREE (NV2D_FIFO + 0x10u)
#define NV2D_GRAPH_BUSY 0x400700u
#define NV2D_GRAPH_INTR 0x400100u
#define NV2D_FIFO_INTR 0x2100u
#define NV2D_PCIO 0x601000u
#define NV2D_WAIT_US 20000u
#define NV2D_WAIT_POLLS 4000u
struct nv2d_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    uint8_t (*read8)(void *, uint32_t);
    void (*write8)(void *, uint32_t, uint8_t);
    uint64_t (*now)(void *);
    void (*delay)(void *, unsigned);
    void (*drain)(void *);
    bool (*valid)(void *);
};
struct nv2d {
    struct nv2d_io io;
    struct fb_device fb;
    struct accel_ops ops;
    uint16_t device;
    unsigned architecture, empty_bytes;
    uint32_t vram_bytes, scratch_offset, cursor_offset, head_offset, tail_bytes;
    uint32_t resident_first, resident_end, scanout_row;
    bool resident_scanout;
    uint32_t ring_offset, current, put;
    volatile uint32_t *ring;
    bool dma, ring_ready, wrap_pending;
    volatile uint8_t *tail;
    bool touched, active, quarantined, cpu_safe, cursor_hidden, cursor_set;
    bool alpha_cursor, cursor_saved;
    /* mesalock: stopped and lent to a nouveau port (mesa_platform.c or
     * nouveau61_platform.c begin..end). The port owns PFIFO and PGRAPH: sync
     * has no work of this owner to wait for, and stop never writes PFIFO
     * registers under it: it runs the port's owner stop first (below). */
    bool lent;
    /* fx-nv30 round 5 (DOS hand-off): the owner stop of the port the
     * engines are lent to (adapter.c nv2d_mesa_lend: nouveau61_platform.c
     * nv2d_nv61_owner_stop for the Linux 6.1.100 port and, since round 6,
     * mesa_platform.c nv2d_mesa_owner_stop for the Linux v3.3 port). stop
     * calls it first: 0 once the port has closed its clients, unloaded and
     * given the engines back (lent cleared); anything else keeps the
     * refusal. */
    int (*port_stop)(void *);
    void *port_ctx;
    uint8_t saved_cursor[3], saved_lock;
    uint32_t saved_cursor_config, saved_general;
    uint64_t operations, waits, slice;
    int (*pause)(void *);
    void *pause_ctx;
    const char *reason;
};
unsigned nv2d_architecture(uint16_t);
/* fx-nv30 decisions D1/D2 (gpuplat D7): the one 3D port of a board, chosen
 * by its PMC_BOOT_0 exactly as nvkm_device_ctor decodes the chipset
 * (Linux 6.1.100 nvkm/engine/device/base.c:2962-3005): NV04-NV2x the Linux
 * v3.3 port (nv2d/mesa), NV30-NV4x and the NV6x IGPs the Linux 6.1.100 port
 * (nv2d/nouveau61), anything else none. Never both on one device. */
enum { NV2D_3D_NONE, NV2D_3D_V33, NV2D_3D_NV61 };
int nv2d_3d_port(uint32_t boot0);
/* fx-nv30 round 8: the Linux 6.1.100 port's render3d backend and its record
 * (nouveau61_platform.c, linked with NOUVEAU61_LINK). */
struct render3d_backend;
struct nv2d_nv61_backend_stats {
    const char *reason;
    int last_error;
    uint32_t attaches, loads, load_failures, unloads, layouts, presents, present_failures;
    uint32_t io_live, io_total, io_wc, io_uc, io_refusals, io_leaked, io_peak_pages, cookie_bytes;
    bool qualified, loaded, lost;
    /* fx-nv30 round 10: the module bound once per mode (loads = binds);
     * opens/closes: DRM files of GL clients on the bound device; detected:
     * the mode generation whose 2D start found the board; retained: 3D off
     * for this boot by the bind's session marker. */
    uint32_t opens, closes, detected;
    bool retained;
};
/* fx-nv30 round 10 (nouveau61_platform.c): the 2D start's device binding,
 * the desktop's first frame and the marker store (adapter.c hooks). */
void nv2d_nv61_detected(uint32_t generation, uint64_t (*now)(void *), void *ctx);
void nv2d_nv61_desktop_presented(uint32_t generation);
struct vfs;
void nv2d_nv61_bind_vfs(struct vfs *);
const struct render3d_backend *nv2d_nv61_backend(void);
void nv2d_nv61_get_backend_stats(struct nv2d_nv61_backend_stats *);
/* fx-kmod K2 (docs/design/kernel-modules.md KM2, KM14 step 4, section 5
 * K2): the Linux 6.1.100 port (nouveau61_platform.c) is an optional part of
 * NVIDIA.CKM, linked with scripts/build_kernel.py NOUVEAU61_LINK. adapter.c
 * used to name its entry points as weak symbols, NULL without the port; a
 * module may not carry a weak undefined reference (every undefined symbol
 * of a .CKM is an import the kernel must export, KM2). The 2D owner now
 * reaches the port through one pointer to its operation table:
 *   - with the port linked, nouveau61_platform.c defines nv2d_nv61_port as
 *     the address of its table;
 *   - without it, nv61_absent.c defines nv2d_nv61_port as NULL, and those
 *     boards keep the software provider and report -ENOSYS, as before.
 * Exactly one of the two files is in the module (the build names
 * nv61_absent.c when the switch is off). Either way the reference is an
 * ordinary one inside the module, as a Linux driver reaches an optional
 * part through an ops pointer that is NULL when the part is not built
 * (include/drm/drm_drv.h v6.12, the optional hooks of struct drm_driver). */
struct nv2d_nv61_operations {
    const struct render3d_backend *(*backend)(void);
    void (*detected)(uint32_t generation, uint64_t (*now)(void *), void *ctx);
    void (*desktop_presented)(uint32_t generation);
    void (*bind_vfs)(struct vfs *);
    int (*probe)(uint32_t generation);
    void (*module_release)(void);
    const struct accel_ops *(*start)(const struct fb_device *);
    const struct accel_ops *(*fallback)(void);
    /* fx-nvops round A6: Stand by of the NV30/NV40 KMS display, outside
     * the presenter (nv2d_driver.power): 0 or -errno for the port's
     * retained cycle; 1 when the port's accelerator did not leave its DDX
     * (not its cycle: the firmware's state save/restore applies). */
    int (*power)(bool resume);
};
extern const struct nv2d_nv61_operations *const nv2d_nv61_port;
uint16_t nv2d_chipset(const struct nv2d_io *, uint16_t);
bool nv2d_uma(uint16_t device);
bool nv2d_uma_sized(uint16_t device);
uint32_t nv2d_uma_bytes(uint16_t device, uint32_t bridge, uint32_t pfb);
struct ciuki_e820;
/* fx-gpunv review r1: the IGP memory's derived base only (top of memory);
 * ownership is display_stolen_memory's answer (adapter.c uma_owned). */
int nv2d_uma_base(uint32_t bytes, const struct ciuki_e820 *map, unsigned count, uint32_t *base,
                  const char **reason);
uint32_t nv2d_tail_bytes(unsigned architecture);
bool nv2d_format(const struct fb_device *);
uint32_t nv2d_vram(const struct nv2d_io *, unsigned architecture);
int nv2d_engine_init(struct nv2d *, const struct nv2d_io *, const struct fb_device *,
                     uint16_t device, uint32_t vram_bytes, volatile uint8_t *tail);
int nv2d_setup(struct nv2d *);
int nv2d_resident_rows(struct nv2d *,uint32_t first,uint32_t end);
int nv2d_dma_setup(struct nv2d *);
int nv2d_compare(struct nv2d *);
int nv2d_idle(struct nv2d *);
int nv2d_emit(struct nv2d *, uint32_t method, unsigned count, const uint32_t *);
void nv2d_quarantine(struct nv2d *, const char *);
int nv2d_cursor_hide(struct nv2d *);
extern const struct display_driver nv2d_driver;
#endif
