/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-3: seam between the Linux v6.1.100 radeon KMS units (on
 * the shared Linux DRM layer since round 3: src/kernel/drivers/video/
 * linuxdrm, plus the family overlay include/ciuki_radeon_kms_ldrm.h and
 * port.c) and the CiukiOS side (the radeon2d-hosted owner, owner.c, or a
 * host test). Plain C types only: this header is included both by
 * translation units that use the Linux fixed-width names and by units that
 * use <stdint.h>.
 *
 * One device per boot (the baseline has one display owner); bind() installs
 * the services the port forwards every Linux call to. Nothing here probes
 * PCI. Round 2 adds the device load (radeon_device_init with the BIOS units,
 * decision D4), the clients, the upstream ioctl dispatch, the buffer-object
 * CPU mappings of decision D3, the interrupt line of decision D5, the GART
 * size of decision D6 and the reset policy of decision D7
 * (docs/design/f7-family-radeon-r300.md section 10). */
#ifndef CIUKI_RADEON_KMS_H
#define CIUKI_RADEON_KMS_H
#include <stddef.h>
#include <stdarg.h>

struct radeon_kms_platform {
    void *ctx;
    /* Kernel heap; zeroed by the port when Linux asks for it. */
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *pointer);
    /* The owner's lent register mapping (BAR2), byte offsets < register_bytes. */
    unsigned int (*read)(void *ctx, unsigned int reg);
    void (*write)(void *ctx, unsigned int reg, unsigned int value);
    unsigned char (*read8)(void *ctx, unsigned int reg);
    void (*write8)(void *ctx, unsigned int reg, unsigned char value);
    unsigned long long (*now_us)(void *ctx);
    void (*delay_us)(void *ctx, unsigned long us);
    /* One scheduler tick of a wait whose condition Linux re-evaluates;
     * non-zero ends the wait (teardown, signal). The port runs the polled
     * interrupt handler and due work after each tick. */
    int (*tick)(void *ctx);
    /* Pinned, coherent, contiguous, below 1 GiB; *bus is the bus address. */
    void *(*dma_alloc)(void *ctx, size_t bytes, unsigned long long *bus);
    void (*dma_free)(void *ctx, void *cpu, size_t bytes, unsigned long long bus);
    /* The FIRMWARE folder: name is the Linux name ("radeon/R300_cp.bin"). */
    int (*firmware)(void *ctx, const char *name, const unsigned char **data, size_t *bytes);
    void (*firmware_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* PCI configuration space of the owner's function (no other device). */
    int (*config)(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value);
    /* The current ioctl caller's memory (the transport's drm_user_copy);
     * both return the bytes not copied, as Linux. Addresses are the 32-bit
     * user addresses of CiukiOS (the layer's struct linuxdrm_user). */
    unsigned long (*copy_from_user)(void *ctx, void *to, unsigned long long from, unsigned long n);
    unsigned long (*copy_to_user)(void *ctx, unsigned long long to, const void *from, unsigned long n);
    /* One bounded record line of the module or the layer (round 3: the
     * layer's printk/dev_* records, struct linuxdrm_platform.log). */
    void (*log)(void *ctx, const char *line);
    /* An upstream BUG/WARN, an excluded path that ran, or an MMIO access
     * outside the lent BAR: the owner quarantines the 3D service. */
    void (*fault)(void *ctx, const char *what, const char *file, int line);
    /* ioremap(register_base) returns register_window, the owner's CPU
     * mapping of BAR2 (only its range is checked; every access inside it
     * goes through read/write above). Other readl/writel addresses are
     * kernel mappings Linux made itself (kmapped VRAM, e.g. the PCIE GART
     * table) and are accessed directly, as Linux does. */
    unsigned long long register_base;
    void *register_window;
    unsigned int register_bytes;
    /* ---- round 2 ---- */
    /* The owner's CPU mapping of the VRAM aperture (BAR0): ioremap inside
     * [aperture_base, aperture_base + aperture_bytes) returns aperture_window
     * + offset (TTM CPU copies and kmaps of VRAM objects, the PCIE GART
     * table, upstream's BIOS-in-VRAM probe). NULL: no VRAM CPU access. */
    unsigned long long aperture_base, aperture_bytes;
    void *aperture_window;
    /* The VRAM the TTM VRAM manager may hand out, byte offsets of VRAM
     * [vram_heap_first, vram_heap_end) (gpu-platform-complete.md 4.4: the
     * owner's 3D heap; the scanout, 2D cache rows and cursor page stay
     * outside). Both 0: the whole VRAM (host tests only). */
    unsigned long long vram_heap_first, vram_heap_end;
    /* The expansion ROM image of the function (pci_map_rom: the legacy
     * shadow at 0xC0000 for the boot VGA device, or a copy of the ROM BAR);
     * 0 or -errno. Optional: without it radeon_get_bios finds no BIOS. */
    int (*rom)(void *ctx, const unsigned char **data, size_t *bytes);
    void (*rom_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* Decision D5: the PCI interrupt line through the shared IRQ service
     * (gpu-platform-complete.md 4.7). claim returns 0 when the line is
     * claimed; the service then calls handler(arg) for every interrupt and
     * the handler returns 1 when the device raised it (IRQ_HANDLED). Absent
     * or failing: polled delivery from the owner's poll and every wait tick. */
    int (*irq_claim)(void *ctx, unsigned int line, int (*handler)(void *arg), void *arg);
    void (*irq_release)(void *ctx, unsigned int line);
    /* Decision D3: the module revokes a client mapping it granted
     * (radeon_kms_map) when the object moves, its handle closes or the
     * client closes; the platform removes the pages from the client. */
    void (*unmap_client)(void *ctx, void *client, unsigned long long offset, unsigned int pages);
};

struct radeon_kms_counters {
    unsigned long long reads, writes, faults, excluded_calls, irq_polls, work_runs, firmware_loads, irq_lines;
};

/* 0, or -16 (EBUSY) while another platform is bound. The first bind also
 * initialises the shared Linux DRM layer (linuxdrm_init) with a platform
 * that forwards to the bound radeon platform (one display owner per boot). */
int radeon_kms_bind(const struct radeon_kms_platform *platform);
/* Refused (-16) while work items or the interrupt handler are registered. */
int radeon_kms_unbind(void);
/* The owner's poll (linuxdrm_poll): one wait step (the polled interrupt:
 * the handler request_irq registered, as if its line fired) and the
 * layer's due timers and work items. */
void radeon_kms_poll(void);
/* The polled interrupt alone, for the layer's wait steps (port.c). */
void radeon_kms_irq_poll(void);
/* The bound device of the shared layer (NULL: not loaded), for the owner's
 * linuxdrm_ciuki_register (gpu-platform-complete.md 4.1). */
struct linuxdrm_device;
struct linuxdrm_device *radeon_kms_layer_device(void);
void radeon_kms_counters(struct radeon_kms_counters *out);
/* Linux v6.1.100 drm_pciids.h identity of an admitted device: family is a
 * radeon_family value, flags the RADEON_* flags of the table entry.
 * -95 (EOPNOTSUPP) for every device outside the frozen list of
 * docs/design/f7-family-radeon-r300.md section 2. */
int radeon_kms_identify(unsigned int vendor, unsigned int device, unsigned int *family, unsigned int *flags);

/* ---- round 2: the device ---------------------------------------------------- */
/* The owner's PCI function: BAR0 VRAM aperture, BAR1 I/O, BAR2 registers
 * (R300/R4xx layout), the interrupt line (0: none). */
struct radeon_kms_identity {
    unsigned int device, irq;
    unsigned long long bar[3], bar_bytes[3];
};
/* Module parameters, as radeon.<name>= on Linux (radeon_drv.c 146-176). */
struct radeon_kms_params {
    int gartsize_mib;            /* radeon.gartsize; decision D6: 64 (Linux "auto" gives 512) */
    int lockup_timeout_ms;       /* radeon.lockup_timeout, upstream 10000 */
    unsigned int reset_limit;    /* decision D7: GPU resets admitted per load before quarantine */
    unsigned long long tt_pool_bytes; /* system pages the TT pool may hold (gpu-platform 4.4: 32 MiB) */
};
#define RADEON_KMS_GARTSIZE_DEFAULT 64
#define RADEON_KMS_RESET_LIMIT_DEFAULT 3
#define RADEON_KMS_TT_POOL_DEFAULT (32ull << 20)
void radeon_kms_default_params(struct radeon_kms_params *out);
struct radeon_kms_status {
    int loaded, accel_working, quarantined, irq_line_claimed, is_atom_bios, have_bios;
    unsigned int family, flags, resets, clients;
    unsigned long long vram_bytes, gtt_bytes, heap_first, heap_end, tt_pool_pages;
    unsigned long long bo_live, bo_delayed, maps_live, faults;
    unsigned int sclk_khz10, mclk_khz10;   /* rdev->clock.default_sclk/mclk (10 kHz units) */
    const char *quarantine_reason;
};
/* radeon_driver_load_kms without the display path (decision D4): identity,
 * bus flags from the capability list, module parameters, then the upstream
 * radeon_device_init (radeon_get_bios, combios/atombios init, clock info,
 * TTM/GEM, GART, CP, IB tests). 0 with status.accel_working telling whether
 * 3D is offered; -errno when the device could not be initialised at all
 * (everything released). */
int radeon_kms_load(const struct radeon_kms_identity *identity, const struct radeon_kms_params *params);
/* radeon_device_fini after an idle proof; -EBUSY while a client is open. */
int radeon_kms_unload(void);
void radeon_kms_status(struct radeon_kms_status *out);
/* Clients (one drm_file each; client is the platform's cookie). */
struct radeon_kms_file;
int radeon_kms_open(void *client, struct radeon_kms_file **out);
void radeon_kms_close(struct radeon_kms_file *file);
/* The upstream ioctl path (radeon_drm_ioctl -> drm_ioctl -> radeon_ioctls_kms
 * or the core subset); arg is the caller's argument address, read and
 * written through copy_from_user/copy_to_user. Return as Linux (0/-errno). */
long radeon_kms_ioctl(struct radeon_kms_file *file, unsigned int cmd, unsigned long arg);
/* Decision D3: a CPU mapping of the object whose GEM_MMAP offset is offset.
 * GTT pages are handed out as they are; a VRAM object is moved to GTT first
 * (pinned VRAM is refused). kernel/first_bus describe the pages (one
 * contiguous block in the thin TTM adapter); the mapping lasts until
 * radeon_kms_unmap or a revoke (platform.unmap_client). */
struct radeon_kms_mapping { void *kernel; unsigned long long first_bus; unsigned int pages; int writable; };
int radeon_kms_map(struct radeon_kms_file *file, unsigned long long offset, unsigned long long bytes,
                   struct radeon_kms_mapping *out);
int radeon_kms_unmap(struct radeon_kms_file *file, unsigned long long offset);
#endif
