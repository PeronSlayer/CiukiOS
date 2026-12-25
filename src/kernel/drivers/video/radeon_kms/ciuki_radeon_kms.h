/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-4: seam between the Linux v6.1.100 radeon KMS units (on
 * the shared Linux DRM layer: src/kernel/drivers/video/linuxdrm, plus the
 * family overlay include/ciuki_radeon_kms_ldrm.h and port.c) and the
 * CiukiOS side (the radeon2d-hosted owner, owner.c, or a host test). Plain
 * C types only: this header is included both by translation units that use
 * the Linux fixed-width names and by units that use <stdint.h>.
 *
 * One device per boot (the baseline has one display owner); bind() installs
 * the services the port forwards every Linux call to. Nothing here probes
 * PCI. Round 2 added the device load (radeon_device_init with the BIOS
 * units, decision D4), the clients, the upstream ioctl dispatch, the
 * buffer-object CPU mappings of decision D3, the interrupt line of decision
 * D5, the GART size of decision D6 and the reset policy of decision D7.
 * Round 4 (docs/design/f7-family-radeon-r300.md section 12): every shared
 * service (allocation, time, wait steps, pages/DMA, TTM, IRQ, firmware, AGP,
 * the revoke of client mappings) is the layer's, served by the kernel's
 * struct linuxdrm_platform (services below); this platform keeps only what
 * is the radeon owner's: the lent register window, the configuration space,
 * the ROM, the aperture, the VRAM heap, the presentation hook and the fault
 * report. */
#ifndef CIUKI_RADEON_KMS_H
#define CIUKI_RADEON_KMS_H
#include <stddef.h>
#include <stdarg.h>

struct linuxdrm_platform;
struct radeon_kms_image;

struct radeon_kms_platform {
    void *ctx;
    /* The shared layer's services (gpu-platform-complete.md 4.1, 12.1): the
     * kernel's one platform per boot. The first bind initialises the layer
     * with it (linuxdrm_init copies it); a later bind must name the same
     * record (-EBUSY otherwise). Its step is the owner's wait step (on the
     * host: the device model advances), its irq_attach the PCI line of
     * decision D5 (-ENODEV: polled delivery), its firmware hook the image's
     * checked R100/R200/R300/R420 microcode, its agp the
     * agpgart bridge (NULL: no AGP), its unmap the revoke of client mappings
     * of decision D3. */
    const struct linuxdrm_platform *services;
    /* The owner's lent register mapping (BAR2), byte offsets < register_bytes. */
    unsigned int (*read)(void *ctx, unsigned int reg);
    void (*write)(void *ctx, unsigned int reg, unsigned int value);
    unsigned char (*read8)(void *ctx, unsigned int reg);
    void (*write8)(void *ctx, unsigned int reg, unsigned char value);
    /* PCI configuration space of the owner's function (no other device). */
    int (*config)(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value);
    /* The current ioctl caller's memory (the transport's drm_user_copy);
     * both return the bytes not copied, as Linux. Addresses are the layer's
     * 64-bit user addresses (struct linuxdrm_user, fx-svga N-S1): a CiukiOS
     * client's 32-bit address zero-extended. */
    unsigned long (*copy_from_user)(void *ctx, void *to, unsigned long long from, unsigned long n);
    unsigned long (*copy_to_user)(void *ctx, unsigned long long to, const void *from, unsigned long n);
    /* An upstream BUG/WARN, an excluded path that ran, or an MMIO access
     * outside the lent BAR: the owner quarantines the 3D service. */
    void (*fault)(void *ctx, const char *what, const char *file, int line);
    /* The layer's ioremap of BAR2 returns register_window, the owner's CPU
     * mapping of it (owner.bar_map[2]); every access inside it goes through
     * read/write above. Accesses elsewhere are kernel mappings of the
     * aperture (TTM copies and kmaps of VRAM objects, the PCIE GART table)
     * and are plain, as on Linux. */
    unsigned long long register_base;
    void *register_window;
    unsigned int register_bytes;
    /* The owner's CPU mapping of the VRAM aperture (BAR0, owner.bar_map[0]):
     * the layer's ioremap inside [aperture_base, aperture_base +
     * aperture_bytes) returns aperture_window + offset. NULL: the mappings
     * are made on demand through io_map below (round 7), else no VRAM CPU
     * access. */
    unsigned long long aperture_base, aperture_bytes;
    void *aperture_window;
    /* The VRAM the TTM VRAM manager may hand out, byte offsets of VRAM
     * [vram_heap_first, vram_heap_end) (gpu-platform-complete.md 4.4, 12.2:
     * the owner's 3D heap; the scanout, 2D cache rows and cursor page stay
     * outside, reserved by pinned kernel objects at load). Both 0: refused
     * (-EINVAL at load, round 5, review finding 4); only the host tests'
     * module tier, built with CIUKI_RADEON_KMS_TEST_WHOLE_VRAM, takes it as
     * the whole VRAM. */
    unsigned long long vram_heap_first, vram_heap_end;
    /* The expansion ROM image of the function (pci_map_rom: the legacy
     * shadow at 0xC0000 for the boot VGA device, or a copy of the ROM BAR);
     * 0 or -errno. Optional: without it radeon_get_bios finds no BIOS. */
    int (*rom)(void *ctx, const unsigned char **data, size_t *bytes);
    void (*rom_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* Round 4, PRESENT (gpu-platform-complete.md 4.8): copy a client's
     * linear colour buffer into the owner's scanout (rows read through the
     * image, row 0 the top, clipped by the owner). 0 or -errno. Optional:
     * without it CG_DRM_IOCTL_PRESENT answers -EOPNOTSUPP. */
    int (*present)(void *ctx, void *client, const struct radeon_kms_image *image);
    /* Round 5 (review finding 1): the engine section of a request that needs
     * the CP (DRM_IOCTL_RADEON_CS, the only ioctl that submits to the ring):
     * begin = 1 before it, 0 after it. The owner opens its 3D session (2D
     * idle and saved, the CP restarted with the upstream r100_cp_init) and
     * closes it again (fences drained, the CP stopped with the upstream
     * r100_cp_disable, 2D restored and proved idle), so radeon2d's engine
     * never sees a running CP. 0 or -errno; a refused begin leaves the
     * request unrun. Optional: without it the CP stays as the module left it
     * (the module-level host tests). */
    int (*engine)(void *ctx, int begin);
    /* Round 7 (design 15.3; D21/D22 replaced): the module's CPU mappings of
     * its VRAM aperture on demand. When aperture_window is NULL and io_map
     * is set, the layer's ioremap of [aperture_base + offset, + bytes) is
     * io_map(ctx, offset, bytes, caching) (LINUXDRM_CACHING_*), its iounmap
     * io_unmap: only what a caller asks for is mapped, as Linux ioremap
     * maps it (linuxdrm.h struct linuxdrm_owner io_map). aperture_bytes is
     * then the whole VRAM the owner lends (the module's BAR0 length). */
    void *(*io_map)(void *ctx, unsigned int offset, unsigned int bytes, int caching);
    void (*io_unmap)(void *ctx, void *address, unsigned int bytes);
    /* Round 7 (design 15.5; D18 replaced): the owner's current scanout at
     * VRAM offset 0 (pitch * height bytes of `cpp`-byte pixels, inside the
     * VRAM below the 3D heap). The module holds it as one pinned GEM
     * object that whole-mode clients import by name and blit into with the
     * GPU, as Mesa r300 presents into the DRI2 front buffer the X server
     * names. scanout_pitch 0: none (PRESENT stays the CPU fallback). */
    unsigned int scanout_width, scanout_height, scanout_pitch, scanout_cpp;
    /* Authoritative retained-map metadata; optional for old owners. */
    int (*io_query)(void *ctx, const void *address, unsigned int bytes,
                     unsigned long long *physical, int *applied);
};

/* A client's linear colour buffer for the owner's present (valid during
 * the call only). cpp 4 is XRGB8888, cpp 2 RGB565 (CIUKI_PRESENT_*). */
struct radeon_kms_image {
    unsigned int width, height, cpp, pitch;
    /* Copies row y (width * cpp bytes) into dst; 0 or -errno. */
    int (*read_row)(const struct radeon_kms_image *image, unsigned int y, void *dst);
    const void *priv;
    /* fx-gpuhist round 24 (appended): the scanout pixel of the image's
     * first pixel; 0,0 for a lease's present (radeon_kms_present). */
    unsigned int dst_x, dst_y;
};

struct radeon_kms_counters {
    unsigned long long reads, writes, faults;
};

/* 0, or -16 (EBUSY) while another platform is bound or when services is
 * not the record the layer was initialised with. The first bind also
 * initialises the shared Linux DRM layer (linuxdrm_init) with services. */
int radeon_kms_bind(const struct radeon_kms_platform *platform);
/* Refused (-16) while the device is loaded. */
int radeon_kms_unbind(void);
/* The owner's poll (linuxdrm_poll): one wait step (in polled mode the
 * handler request_irq registered runs, as if its line fired) and the
 * layer's due timers and work items. */
void radeon_kms_poll(void);
/* radeon_fence_wait_empty on the GFX ring (the owner's leave): 0 once every
 * emitted fence signalled; a lockup (-EDEADLK) takes the decision D7 path
 * (upstream radeon_gpu_reset, counted against the reset limit, quarantine
 * when it fails or the limit is passed); -errno (quarantine) otherwise. */
int radeon_kms_idle(void);
/* Round 5 (review finding 1; design section 13.2): the CP between 3D
 * sessions, as upstream r100 stops and restarts it around suspend/resume.
 * park: every emitted fence signalled (radeon_kms_idle), then the upstream
 * r100_cp_disable (ring not ready, CP_CSQ_MODE/CP_CSQ_CNTL/SCRATCH_UMSK 0,
 * GUI idle). unpark: the upstream r100_cp_init again with r300_startup's
 * ring size (microcode, ring registers, CP_CSQ_CNTL = PRIBM_INDBM, ring
 * test). Both are 0 without acceleration or when already in that state;
 * -errno otherwise (a failed unpark leaves the ring not ready). While parked
 * the upstream buffer moves fall back to the CPU copy (radeon_bo_move with
 * the ring not ready) and a CS is refused by radeon_ib_schedule. */
int radeon_kms_cp_park(void);
int radeon_kms_cp_unpark(void);
int radeon_kms_cp_parked(void);
/* Round 5 (review finding 3): the LOST teardown's stop: the upstream
 * r100_cp_disable whatever the module's state (no fence wait first; the
 * owner proves the stop by reading CP_CSQ_CNTL back through the lent
 * mapping). */
void radeon_kms_cp_halt(void);
/* Round 5 (review finding 3): after bus mastering was proved off, the
 * outstanding fences completed (upstream radeon_fence_driver_force_completion
 * and radeon_fence_process), so the unload frees what clients released. */
void radeon_kms_fences_complete(void);
/* Round 5 (review findings 2 and 3): the owner lost the device. The
 * module's interrupt action is disabled (disable_irq_nosync: the layer never
 * dispatches it again) and the register reads of a handler still running
 * see no interrupt (owner.c). Idempotent; nothing else is touched. */
void radeon_kms_lost(void);
/* fx-r300 c22 (docs/design/f7-family-radeon-r300.md 21.35): the firmware
 * hand-back with the module kept loaded, as Linux keeps radeon.ko bound and
 * brackets the device's other use with its own PM pair; the device stays
 * powered, so the pair is the hibernation one: radeon_pmops_freeze
 * (radeon_suspend_kms(dev, false, true, true): displays off, fronts and
 * cursors unpinned, VRAM evicted, fences waited or forced, BIOS scratch
 * saved, the asic's suspend: CP, write-back, IRQ and GART off) and
 * radeon_pmops_thaw (radeon_resume_kms(dev, false, true): asic reset and
 * re-post, startup, IB ring tests, scratch restored, cursors pinned, every
 * CRTC's mode forced, displays on). Provider loads only.
 * freeze: 0 (also when already frozen), -16 while the front lease is live,
 * -19 not a provider or quarantined; after it the VGA BIOS's scratch words
 * are written back (D9) and every client request except GEM_CLOSE answers
 * -11 (EAGAIN: libdrm's drmIoctl repeats it, xf86drm.c 624-632) until thaw.
 * thaw: 0, or -5 with the module quarantined when the re-posted device has
 * no acceleration (radeon_ib_ring_tests cleared accel_working). */
int radeon_kms_freeze(void);
int radeon_kms_thaw(void);
int radeon_kms_frozen(void);
/* The CP microcode file r100_cp_init_microcode requests for a family of
 * the admitted ASIC groups (radeon/R100_cp.bin, R200_cp.bin, R300_cp.bin
 * and R420_cp.bin); NULL else. Identity admission is checked separately. */
const char *radeon_kms_firmware_name(unsigned int family);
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
/* fx-radeonops row 4: radeon_family.h RADEON_IS_IGP, for CiukiOS files that
 * include no Linux header (the RS100/RS200/RS300 IGPs radeon_kms_identify
 * admits; RS400/RS480 stay refused). */
#define RADEON_KMS_FLAG_IGP 0x00020000u
/* Private process renderer identities: classic GEM/DRI2 and Gallium. */
#define RADEON_KMS_CLASSIC_FAMILY 23u
#define RADEON_KMS_R300_FAMILY 11u
unsigned int radeon_kms_renderer(unsigned int vendor, unsigned int device);

/* ---- round 2: the device ---------------------------------------------------- */
/* The owner's PCI function: BAR0 VRAM aperture, BAR1 I/O, BAR2 registers
 * (R300/R4xx layout), the interrupt line (0: none). */
struct radeon_kms_identity {
    unsigned int device, irq;
    unsigned long long bar[3], bar_bytes[3];
    /* Round 8 (appended): the function's subsystem IDs (PCI 2Ch/2Eh), the
     * pdev->subsystem_vendor/device radeon_agp_init matches against its
     * AGP-mode quirk list (radeon_agp.c 46-134, 275-286). 0: no quirk. */
    unsigned int subsystem_vendor, subsystem_device;
};
/* Module parameters, as radeon.<name>= on Linux (radeon_drv.c 146-200). */
struct radeon_kms_params {
    int gartsize_mib;            /* radeon.gartsize; decision D6: 64 (Linux "auto" gives 512) */
    int lockup_timeout_ms;       /* radeon.lockup_timeout, upstream 10000; round 5: CiukiOS default 5000,
                                  * 1..LINUXDRM_UNBOUNDED_WAIT_MS-2000 (else -EINVAL at load): the
                                  * layer bounds an unbounded wait at 10 s, and radeon_ring_test_lockup
                                  * must flag a hang first for D7 to run (design section 13.5) */
    unsigned int reset_limit;    /* decision D7: GPU resets admitted per load before quarantine */
    unsigned long long tt_pool_bytes; /* the layer's page budget (owner.ram_budget; gpu-platform 4.4: 32 MiB) */
    int agpmode;                 /* radeon.agpmode. Round 8 (owner decision 2026-11-25 15:32): CiukiOS
                                  * default 0, AGP at the highest mode the bridge and the chip report
                                  * (radeon_agp.c 253-301, the quirk list applied), a deliberate
                                  * difference from Linux v6.1.100's -1 (radeon_drv.c 150: AGP boards on
                                  * the PCI GART); a failing AGP falls back to the PCI (or PCIE) GART
                                  * through upstream's own paths (r300_init/r420_init radeon_agp_disable
                                  * after a failed radeon_agp_init; radeon_device_init's retry when
                                  * acceleration fails on AGP, radeon_device.c 1443-1453). Every value as
                                  * Linux (-1 the PCI GART, 1/2/4/8 a rate, others 0 by
                                  * radeon_check_arguments); the layer re-binds AGP memory after an
                                  * eviction (fx-gpuplat N8, patch 0001) */
    /* Whole VRAM/display ownership was transferred before load. Zero keeps
     * the transitional render-only owner; a nonzero request requires the
     * complete [0, real_vram_size) heap, never the live UMS subheap. */
    int kms_provider;
    /* Original radeon.test bitmask (1: moves, 2: syncing) and
     * radeon.benchmark selector. Zero retains upstream defaults. */
    int testing;
    int benchmarking;
};
#define RADEON_KMS_AGPMODE_DEFAULT 0
#define RADEON_KMS_GARTSIZE_DEFAULT 64
#define RADEON_KMS_RESET_LIMIT_DEFAULT 3
#define RADEON_KMS_LOCKUP_TIMEOUT_DEFAULT 5000
#define RADEON_KMS_TT_POOL_DEFAULT (32ull << 20)
void radeon_kms_default_params(struct radeon_kms_params *out);
struct radeon_kms_status {
    int loaded, accel_working, quarantined, irq_line_claimed, is_atom_bios, have_bios, agp;
    unsigned int family, flags, resets, clients, irq_mode;   /* irq_mode: LINUXDRM_IRQ_* */
    unsigned long long vram_bytes, gtt_bytes, heap_first, heap_end, tt_pool_pages;
    unsigned long long bo_live, bo_delayed, maps_live, faults, presents;
    unsigned long long interrupts, interrupts_handled, interrupts_polled;
    unsigned int sclk_khz10, mclk_khz10;   /* rdev->clock.default_sclk/mclk (10 kHz units) */
    const char *quarantine_reason;
    /* Round 8 (appended): the GART the load ended on (RADEON_KMS_GART_*),
     * and on AGP the rate radeon_agp_init chose (1, 2, 4 or 8; radeon_agpmode
     * after it) and the AGP mode word it wrote to the bridge (rdev->agp->mode). */
    unsigned int gart, agp_rate, agp_command;
    /* c22 (appended): frozen for the firmware (radeon_kms_freeze) and the
     * freeze/thaw pairs completed since the load. */
    int frozen;
    unsigned int freezes, thaws;
    /* fx-radeonops final round (appended): radeon_pm.c's state (radeon.h).
     * pm_method PM_METHOD_* (0 profile, 1 dynpm, 2 dpm); pm_profile
     * PM_PROFILE_* (0 default, 1 auto, 2 low, 3 mid, 4 high) and
     * pm_profile_index the PM_PROFILE_*_IDX entry it chose (0 default,
     * 1-3 low/mid/high single head, 4-6 multi head); power_states the BIOS
     * table's states (COMBIOS: 2 on a Mobility board with a PowerPlay
     * table, else 1); current_sclk/current_mclk what radeon_pm last
     * programmed (10 kHz units). */
    int pm_method, pm_profile, pm_profile_index, power_states;
    unsigned int current_sclk, current_mclk;
    /* Round after the final round (appended): freezes that returned the
     * chip to the default power state before the firmware hand-back (lead
     * decision 2 of 2026-12-19; multi-state boards only), and on an
     * RS100/RS200/RS300 IGP the stolen system RAM NB_TOM names
     * (r100_vram_init_sizes; 0 on a discrete board). */
    unsigned int freeze_default_clocks;
    unsigned long long stolen_base, stolen_bytes;
};
#define RADEON_KMS_GART_NONE 0
#define RADEON_KMS_GART_AGP 1
#define RADEON_KMS_GART_PCI 2
#define RADEON_KMS_GART_PCIE 3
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
/* fx-radeonops final round: a device file the module created, Linux's
 * /sys/class/drm/card0/device/<name> (radeon_pm.c: power_profile and
 * power_method when the BIOS gives more than one power state). store NULL
 * reads: the show text, NUL-terminated, into out; the answer is its length,
 * -ENOSPC when out cannot hold it whole. store non-NULL writes that text
 * (one kernfs write of at most PAGE_SIZE - 1 bytes, else -E2BIG) and
 * answers 0 or the store callback's error. -ENOENT: no such file;
 * -EACCES: the file's mode or callbacks refuse the access; -ENODEV: not
 * loaded, quarantined or lost; -EAGAIN: frozen (the firmware has the
 * device). The caller serializes it with the module's other requests as
 * for radeon_kms_freeze and the ioctls (the KMS owner's worker); the
 * callbacks then take radeon_pm.c's own locks inside linuxdrm_call. */
int radeon_kms_device_file(const char *name, const char *store, char *out, size_t out_bytes);
/* Clients (one drm_file each; client is the platform's cookie). */
struct radeon_kms_file;
int radeon_kms_open(void *client, struct radeon_kms_file **out);          /* the render minor */
int radeon_kms_open_primary(void *client, struct radeon_kms_file **out);  /* round 7: the primary minor */
void radeon_kms_close(struct radeon_kms_file *file);
/* The upstream ioctl path (radeon_drm_ioctl -> drm_ioctl -> radeon_ioctls_kms
 * or the core subset); arg is the caller's argument address, read and
 * written through copy_from_user/copy_to_user. Return as Linux (0/-errno). */
long radeon_kms_ioctl(struct radeon_kms_file *file, unsigned int cmd, unsigned long arg);
/* Decision D3: a CPU mapping of the object whose GEM_MMAP offset is offset
 * (the layer side of CG_DRM_IOCTL_MAP, gpu-platform-complete.md 12.7). A
 * VRAM object moves to GTT first (pinned VRAM is refused); then the
 * object's own mmap path runs (drm_gem_mmap_obj -> radeon_gem_object_mmap
 * -> drm_gem_ttm_mmap -> ttm_bo_mmap_obj) and its fault handler
 * (radeon_gem_fault -> ttm_bo_vm_fault_reserved) reports every page frame
 * to the layer's collector: pfn[0..pages) are the frames the kernel maps
 * into the client (system/TT pages only: a BAR frame is refused, D3).
 * The mapping holds the object (the vma's reference) until
 * radeon_kms_unmap, the object's GEM_CLOSE by the client or the client's
 * close. When TTM moves or frees the object the layer revokes the frames
 * (services->unmap, drm_vma_node_unmap); radeon_kms_fault then gives a
 * page's frame again (D3: a VRAM object migrates to GTT at fault time). */
struct radeon_kms_mapping { unsigned int pages; int writable; int caching; /* LINUXDRM_CACHING_* */ };

/* ---- round 7: presentation (design 15.5) -------------------------------------
 * The GPU path (D18 replaced): radeon_kms_scanout_name gives the flink name
 * of the pinned scanout object (DRM_IOCTL_GEM_OPEN by the client, as Mesa's
 * DRI2 loader opens the front buffer the X server names) and its pitch;
 * -ENODEV without one. The name is created again after the last client
 * handle closed (drm_gem_object_handle_free drops it). Scanout submissions
 * are pipelined; the owner parks with CPU access refused until all readers
 * and writers in the object's reservation are complete. Only the file opened right
 * after the layout that called radeon_kms_scanout_name may GEM_OPEN the
 * name (linuxdrm_module.name_open; GEM_FLINK stays refused). */
int radeon_kms_scanout_name(unsigned int *name, unsigned int *pitch);
/* The next opened file gets no grant (a layout that offered no name). The
 * one after radeon_kms_scanout_name is granted the name (name_open). */
void radeon_kms_scanout_withdraw(void);
/* fx-r300 c21 (design 21.34): the magic of a client's primary file
 * (drm_getmagic) for the display server's DRI2Authenticate, and the global
 * name of the object a client's GEM handle refers to (0: none; -ENOENT for
 * an unknown handle). */
struct linuxdrm_file;
int radeon_kms_file_magic(struct linuxdrm_file *, unsigned int *magic);
int radeon_kms_handle_name(struct linuxdrm_file *, unsigned int handle, unsigned int *name);
/* c24 (design 21.41): the flink name of an object the caller holds (the
 * adapter's window frame, fx-gpuhist round 25), read under the device's
 * object_name_lock as handle_name does; 0 when never flinked. -EINVAL
 * without an object, -ENODEV without the device or quarantined, -EACCES for
 * an object of another device. */
struct drm_gem_object;
int radeon_kms_object_name(struct linuxdrm_file *, struct drm_gem_object *obj, unsigned int *name);
/* Nonblocking reservation snapshot under the DRM service serialization.
 * Called with the presenter held before parking a retained claim. 1 only
 * when CPU writes cannot race a scanout GPU reader/writer, 0 if busy,
 * lost or unavailable. Upstream fence status polling, no completion wait. */
int radeon_kms_scanout_clear(void);
/* The CPU fallback (Mesa's when the GPU path is not offered): the client's
 * linear colour object (handle of the layer file lf) waited for its
 * writers (bounded, D7 on expiry) and its rows handed to the platform's
 * present hook (the owner's copy into the scanout). 0 or -errno. */
struct radeon_kms_present { unsigned int handle, offset, pitch, width, height, cpp; };
struct linuxdrm_file;
int radeon_kms_present(struct linuxdrm_file *lf, const struct radeon_kms_present *request);
/* fx-gpuhist round 24 (lead decision 4): a window's present, the same CPU
 * fallback for several rectangles of the object's plane (request: offset of
 * pixel (0,0), pitch, width x height of the plane, cpp; round 25, lead
 * decision 2: the object is `frame`, which the caller holds (linuxdrm_bo_hold:
 * the adapter's window frame), never request->handle; NULL: -EINVAL):
 * rect[i] = {source x, y, destination x, y, width, height}, each inside the
 * plane, one platform present per rectangle (radeon_kms_image dst_x/dst_y)
 * after the one writers' wait. 1..RADEON_KMS_PRESENT_RECTS rectangles. */
#define RADEON_KMS_PRESENT_RECTS 32u
/* fx-gpuhist round 26 (lead decision 2): the CPU access of the frame the owner converts instead of copying
 * (radeon_kms_present's admission: rows inside the object, linear, not the scanout, CPU-visible; the bounded
 * writers' wait with the lockup reset). `frame` held by the caller, or NULL for plane->handle. 0 or -errno; the
 * caller then reads the object through linuxdrm_ciuki_convert_frame. */
struct drm_gem_object;
int radeon_kms_frame_prep(struct linuxdrm_file *lf, struct drm_gem_object *frame, const struct radeon_kms_present *plane);
struct drm_gem_object;
int radeon_kms_present_rects(struct linuxdrm_file *lf, struct drm_gem_object *frame, const struct radeon_kms_present *plane,
                             const unsigned int (*rect)[6], unsigned int count);
struct linuxdrm_file *radeon_kms_file_layer(struct radeon_kms_file *f);
/* gpu counts completed observed pending scanout batches, not DDX copies
 * or displayed frames. gpu_waits is the retired per-CS wait count (zero).
 * round 26: prepared = frames the owner made idle for a CPU read
 * (radeon_kms_frame_prep: the writers' wait passed). */
struct radeon_kms_present_stats { unsigned long long cpu, gpu, gpu_waits, prepared; };
void radeon_kms_present_stats(struct radeon_kms_present_stats *out);
int radeon_kms_map(struct radeon_kms_file *file, unsigned long long offset, unsigned long long bytes,
                   unsigned long *pfn, unsigned int capacity, struct radeon_kms_mapping *out);
int radeon_kms_fault(struct radeon_kms_file *file, unsigned long long offset, unsigned int page, unsigned long *pfn);
int radeon_kms_unmap(struct radeon_kms_file *file, unsigned long long offset);
#endif
