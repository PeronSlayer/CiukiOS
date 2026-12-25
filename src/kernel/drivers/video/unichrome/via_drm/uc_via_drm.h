/* SPDX-License-Identifier: MIT
 * fx-viadrm: the whole Linux v6.1.100 VIA DRM module (AGP command ring,
 * IRQ/vblank/events, PCI DMA blit engines, XvMC futex, lifecycle) on a
 * CiukiOS owner platform. Contract: docs/design/via-drm-complete.md. No
 * public ABI; includable from kernel code (no Linux types here). */
#ifndef CIUKI_UC_VIA_DRM_H
#define CIUKI_UC_VIA_DRM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

struct uc_via_device;
struct uc_via_file;
struct uc_mesa_drm;   /* the client's PIO port (../mesa_drm.h) */
struct uc_mesa_user;

/* The owner's services. All callbacks are called with ctx. */
struct uc_via_platform {
    void *ctx;
    /* MMIO aperture (BAR1): mapping valid while the device exists. The ring
     * reads its pause register through the mapping (upstream hw_addr_ptr);
     * every other access goes through read/write (lease checks, models). */
    volatile uint8_t *mmio;
    uint32_t mmio_bus, mmio_bytes;
    uint32_t (*read32)(void *, uint32_t reg);
    void (*write32)(void *, uint32_t reg, uint32_t value);
    uint8_t (*read8)(void *, uint32_t reg);
    void (*write8)(void *, uint32_t reg, uint8_t value);
    uint32_t fb_bus, fb_bytes;          /* framebuffer aperture (BAR0) */
    /* Zeroed memory of any size; free accepts NULL. */
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* One 4 KiB page of DMA-addressable memory, page aligned (descriptor
     * chains, client staging); NULL when none. */
    void *(*page_alloc)(void *);
    void (*page_free)(void *, void *);
    /* Bus address of a kernel virtual address (0 = not DMA-addressable). */
    uint32_t (*virt_to_bus)(void *, const void *);
    /* Pin/unpin kernel pages for device access (page descriptor pins). */
    int (*pin)(void *, const void *page);
    void (*unpin)(void *, const void *page);
    /* drm_legacy_ioremap of a bus range (the AGP ring); NULL on failure. */
    void *(*ioremap)(void *, uint32_t bus, uint32_t bytes);
    void (*iounmap)(void *, void *, uint32_t bytes);
    uint64_t (*now_us)(void *);
    /* Sleep about us microseconds, yielding the CPU. */
    void (*sleep_us)(void *, uint32_t us);
    /* request_irq/free_irq of the owner's PCI line through irq_chain_add;
     * request returns 0 when the line is attached and calls
     * uc_via_irq_handler from then on, -ENODEV when only polling is
     * available (polled mode is a full mode; NULL: always polled). */
    int (*request_irq)(void *, struct uc_via_device *, int irq);
    void (*free_irq)(void *, int irq);
    unsigned long (*irq_save)(void *);
    void (*irq_restore)(void *, unsigned long);
    int (*set_master)(void *);          /* pci_set_master of the device */
    int (*vformat)(char *, size_t, const char *, va_list);
    void (*log)(void *, const char *line);
    /* Optional: true once the caller of the running request is being ended
     * (process exit); waits then end with -EINTR as under a Linux signal. */
    bool (*caller_ending)(void *);
    /* A VT handback needs positive callback-detach evidence after free_irq.
     * The void Linux callback alone cannot report a refused native detach.
     * NULL is sufficient only when no physical interrupt was attached. */
    int (*irq_detached)(void *);
    /* fx-chromerec Part 7 (review r4 finding 2), optional: false when the
     * caller cannot sleep (interrupts off, no running task: the panic path,
     * src/kernel/core/sync.c thread_context). A DRI lock that would have to
     * wait is then refused -EAGAIN without publishing _DRM_LOCK_CONT or
     * sleeping. NULL: every caller may sleep (host models). */
    bool (*may_sleep)(void *);
};

struct uc_via_stats {
    uint64_t ring_submissions, ring_bytes, ring_prologue_words, ring_fallbacks, ring_refused;
    uint64_t irqs, irqs_unclaimed, polls, vblanks, waits_expired, blits, blit_bytes;
    uint64_t sleeps_us, log_dropped;
    uint32_t pinned_pages, staging_buffers, open_files;
    uint32_t contexts;                  /* dev->ctxlist entries */
    bool lost, ring_up, irq_installed, irq_line, maps_ready;
    bool clients_paused, parked;
    bool recovering;
};
struct uc_via_version {
    int major, minor, patchlevel;
    const char *name, *date, *description;
};
/* Metadata from the compiled upstream drm_driver, not another version pin. */
void uc_via_version_get(struct uc_via_version *);

/* Module init (via_init: verifier tables, num_ioctls) once, then
 * driver.load with the viadrv_PCI_IDS family of pci_device. NULL when the
 * device is not in the module's PCI table or memory is short. */
struct uc_via_device *uc_via_create(const struct uc_via_platform *, uint16_t pci_device);
/* Reverse master teardown, lastclose and driver.unload. -EBUSY while client
 * files are open or a blit still owns pages (the device is kept). */
int uc_via_destroy(struct uc_via_device *);
int uc_via_chipset(const struct uc_via_device *);   /* enum via_family */

/* The DRM master file (the owner/in-kernel DDX: authenticated, master,
 * CAP_SYS_ADMIN) and client files. A client file binds its PIO port. */
struct uc_via_file *uc_via_open_master(struct uc_via_device *);
struct uc_via_file *uc_via_open(struct uc_via_device *, struct uc_mesa_drm *pio);
/* preclose (reclaim), postclose; context_dtor of its context; lastclose
 * after the last file. -EBUSY when a wait cannot finish; kept then. */
int uc_via_close(struct uc_via_file *);
/* Kernel-only DRI screen borrowing of the file's existing context/lock. */
uint32_t uc_via_native_context(struct uc_via_file *);
int uc_via_native_lock(struct uc_via_file *, uint32_t context, unsigned flags);
int uc_via_native_unlock(struct uc_via_file *, uint32_t context);
/* libdrm 2.4.110 drm.h DRM_IOCTL_UNLOCK, DRM_IOW(0x2b, struct drm_lock):
 * the client wire's command (sdk/mesa/drivers/unichrome/unichrome_wire.c). */
#define UC_VIA_CORE_UNLOCK 0x4008642bu

/* Kernel map registration (drm_legacy_addmap for the master): returns the
 * token the master passes in drm_via_init_t. */
enum uc_via_map { UC_VIA_MAP_FB = 0, UC_VIA_MAP_REGISTERS = 1, UC_VIA_MAP_SHM = 2, UC_VIA_MAP_AGP = 3 };
int uc_via_add_map(struct uc_via_device *, enum uc_via_map, uint32_t offset, uint32_t bytes, void *handle,
                   uint32_t *token);
/* The SAREA (_DRM_SHM | _DRM_CONTAINS_LOCK), allocated by the glue. */
int uc_via_add_sarea(struct uc_via_device *, uint32_t bytes, uint32_t *token);
void *uc_via_sarea(struct uc_via_device *);
/* drm_agp_head for the master's AGP binding (dev->agp->base). */
void uc_via_set_agp(struct uc_via_device *, uint32_t aperture_base);

/* Native ioctl of the upstream table (master or in-kernel caller): data is
 * the native drm_via_* record. Linux drm_ioctl_permit rules apply. */
int uc_via_ioctl(struct uc_via_file *, unsigned command, void *data);
/* Kernel-only libdrm personality: validate the encoded ioctl against the
 * actual upstream descriptor before passing native records/pointers. This
 * is never an untrusted client ioctl entry point. */
int uc_via_native_ioctl(struct uc_via_file *, uint32_t encoded, void *, uint32_t bytes);
/* drm_ioctl_permit for the upstream table entry of an encoded driver ioctl,
 * for a borrowing transport file that keeps its own authenticated/master
 * state (Linux drm_auth.c). -EINVAL for an ioctl absent from the table. */
int uc_via_ioctl_permit(uint32_t encoded, bool authenticated, bool master);
/* drm_legacy_addctx / drm_legacy_rmctx (Linux v6.1.100 drm_context.c) for a
 * further context the master file adds beyond its own: an X server
 * DRICreateContext on behalf of an XF86DRI client. Removal runs
 * context_dtor (via_final_context) before the entry leaves dev->ctxlist.
 * uc_via_close flushes the ones still tagged to the file. */
int uc_via_context_add(struct uc_via_file *, uint32_t *handle);
int uc_via_context_remove(struct uc_via_file *, uint32_t handle);
/* drm_legacy_irq_control DRM_INST_HANDLER / DRM_UNINST_HANDLER (master). */
int uc_via_irq_install(struct uc_via_file *, int irq);
int uc_via_irq_uninstall(struct uc_via_file *);
/* DRM_IOCTL_WAIT_VBLANK (legacy, drm_wait_vblank_ioctl, DRM_UNLOCKED):
 * waits hold a file reference, never the device/engine exclusion. A close
 * while a wait runs returns -EBUSY. wire[4] is
 * {type, sequence, signal, 0} in, {type, sequence, tval_sec, tval_usec} out. */
int uc_via_wait_vblank(struct uc_via_file *, uint32_t wire[4]);

/* Client commands in the i686 UAPI layout over the CiukiOS transport:
 * record/bytes are the copied argument (written back for _IOWR as Linux
 * drm_ioctl does), data_address/data_bytes the caller's range that the
 * upstream copy_from_user reads (CMDBUFFER/PCICMD words, DMA_BLIT memory)
 * through user. Commands the client PIO port owns go to it. */
int uc_via_wire(struct uc_via_file *, unsigned command, void *record, uint32_t bytes,
                uint32_t data_address, uint32_t data_bytes, const struct uc_mesa_user *user);
/* Linux drm_ioctl out_size of command (bytes of the record written back). */
uint32_t uc_via_reply_bytes(unsigned command, uint32_t bytes);

/* Interrupt entry (the platform's chained handler): IRQ_HANDLED (1) when the
 * device had a pending source, IRQ_NONE (0) otherwise. Hard-IRQ safe. */
int uc_via_irq_handler(struct uc_via_device *);
/* Owner poll (display worker): polled handler, expired timers and work. */
void uc_via_poll(struct uc_via_device *);
/* Engine handover: claim takes the device lock and quiesces the ring
 * (bounded); on 0 the owner runs its PIO/2D work, restores its HC/2D
 * baseline and calls release. -EBUSY: the lock was not obtained within the
 * budget, or the ring did not reach idle (device lost); nothing is held and
 * release must not be called. */
int uc_via_engine_claim(struct uc_via_device *);
/* Bounded idle observation, never clears loss/admission or retires backing. */
bool uc_via_cpu_idle(struct uc_via_device *);
/* End a permanently failed, stopped lifetime after all client files close.
 * Does not clear lost or certify acceleration. */
int uc_via_abandon(struct uc_via_file *);
/* Mark an idle parked lifetime permanently lost, retaining client backing
 * until CPU-only close and ordinary master teardown can collect it. */
int uc_via_session_lost(struct uc_via_device *);
/* Kernel master only. begin closes client admission without changing their
 * files/BOs. park follows the original DDX ring/offscreen save and detaches
 * hardware progress; return restores IRQ service before EnterVT. commit is
 * permitted only after the actual DDX restoration; abort is pre-LeaveVT only.
 * These functions never clear loss/quarantine or reset a hung device. */
int uc_via_session_begin(struct uc_via_file *);
int uc_via_session_park(struct uc_via_file *);
int uc_via_session_return(struct uc_via_file *);
int uc_via_session_commit(struct uc_via_file *);
int uc_via_session_abort(struct uc_via_file *);
void uc_via_engine_release(struct uc_via_device *);
/* Kernel master only, caller owns display/DRI exclusion. The original ring
 * functions retain AGP backing and the original DMA work owns all pins.
 * COMMIT is allowed only after VERIFY and the outer pixel/marker/decoder
 * certificate; failure leaves the device lost and its clients paused. */
enum uc_via_recovery_event {
    UC_VIA_RECOVERY_BEGIN, UC_VIA_RECOVERY_STOP, UC_VIA_RECOVERY_START,
    UC_VIA_RECOVERY_VERIFY, UC_VIA_RECOVERY_COMMIT, UC_VIA_RECOVERY_ABORT
};
int uc_via_recovery(struct uc_via_file *, enum uc_via_recovery_event);
/* True while the AGP ring is initialized and the device is not lost. */
bool uc_via_ring_ready(const struct uc_via_device *);
void uc_via_stats_get(const struct uc_via_device *, struct uc_via_stats *);
#endif
