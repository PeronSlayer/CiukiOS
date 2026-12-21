/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: the owner glue of the Linux v6.1.100 i810 DRM
 * module (docs/design/i810-drm-complete.md section 8). The legacy Intel
 * display transaction (intelddx/owner.c) holds the hardware: the register
 * BAR, the whole aperture lent to agpgart, the firmware exclusion. It
 * creates one owner here for its X DRI1 master; the owner builds the
 * module's ci810_platform from it and is the one live i810 DRM device the
 * i8103d low-ring borrow and the Mesa transport find. Private kernel
 * interface (INTEL.CKM). */
#ifndef CIUKI_I810_DRM_OWNER_H
#define CIUKI_I810_DRM_OWNER_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "i810_drm/ci810_drm.h"

struct i810_drm_owner_desc {
    void *ctx;                          /* the display transaction */
    uint16_t pci_device;
    uint8_t pci_bus, pci_slot, pci_function;
    /* The transaction's register mapping (BAR1, 512 KiB) and its whole
     * aperture mapping (BAR0, write-combined), valid until destroy. */
    volatile uint8_t *mmio;
    uint32_t mmio_bus, mmio_bytes;
    volatile uint8_t *aperture;
    uint32_t aperture_bus, aperture_bytes;
    /* Nonzero when the transaction lost its authority (lease revoked,
     * aperture no longer lent): every provider call is refused then. */
    int (*access)(void *ctx);
    int (*set_master)(void *ctx);
    /* The transaction's agpgart services (called with ctx). */
    const struct ci810_agp_ops *agp;
    int (*glx_request)(void *ctx, const void *identity, void *wire, uint32_t bytes);
};

/* What the X DRI1 master published for its direct-rendering clients
 * (xf86-video-intel 2.21.15 legacy/i810/i810_dri.h I810DRIRec, filled by
 * I810DRIScreenInit 300-760): the Mesa i810 screen records it. */
struct i810_drm_screen {
    uint32_t device_id, width, height, cpp, pitch, pitch_bits;
    uint32_t front_offset, back_offset, depth_offset;
    uint32_t texture_offset, texture_bytes, log_texture_granularity;
    uint32_t sarea_priv_offset;
    uint64_t sarea_token;               /* the lock SAREA's map handle */
};

struct i810_drm_owner;
struct i810_drm_orphan {
    struct i810_drm_orphan *next;
    int (*close)(struct i810_drm_orphan *); /* success consumes this record */
};
void i810_drm_owner_orphan(struct i810_drm_owner *, struct i810_drm_orphan *);
/* Closes the orphans parked when the call starts. Returns 0 when each of
 * them closed (an orphan parked during the call stays for the next reap;
 * its open file keeps clients_stopped and ci810_destroy refusing), else the
 * last close's error (that orphan is parked again); -EBUSY while another
 * reap runs (round 11: single-entry, an orphan's close yields). */
int i810_drm_owner_reap(struct i810_drm_owner *);
int i810_drm_owner_close_file(struct i810_drm_owner *, struct ci810_file *);
/* One owner at a time (-EBUSY); -ENODEV when the module does not drive the
 * device (i810_PCI_IDS); -ENOMEM. */
int i810_drm_owner_create(const struct i810_drm_owner_desc *, struct i810_drm_owner **);
/* -EBUSY while a file is open or a borrow holds the device; the owner is
 * unregistered before the module device is freed. */
int i810_drm_owner_destroy(struct i810_drm_owner *);
struct ci810_device *i810_drm_owner_device(struct i810_drm_owner *);
int i810_drm_owner_access(struct i810_drm_owner *);
/* The live owner (NULL when none); a caller holds no reference past its
 * own transaction: create/destroy run in the display transaction. */
struct i810_drm_owner *i810_drm_owner_live(void);
/* The device's PCI address (drm_pci_set_busid); -ENODEV without an owner. */
int i810_drm_owner_pci(struct i810_drm_owner *, unsigned *bus, unsigned *slot, unsigned *function);
/* The platform's yielding sleep (a provider's bounded retry). */
void i810_drm_owner_sleep(struct i810_drm_owner *, uint32_t us);
/* The platform's allocator (zeroed), for the owner's clients. */
void *i810_drm_owner_alloc(struct i810_drm_owner *, size_t bytes);
void i810_drm_owner_free(struct i810_drm_owner *, void *);
/* The X DRI1 master's screen record, after its I810_INIT (DRIFinishScreenInit). */
int i810_drm_owner_publish(struct i810_drm_owner *, const struct i810_drm_screen *);
void i810_drm_owner_withdraw(struct i810_drm_owner *);
bool i810_drm_owner_screen(struct i810_drm_owner *, struct i810_drm_screen *);
/* The aperture CPU view of [offset, offset + bytes) (the owner's own
 * mapping), NULL outside the aperture. */
volatile uint8_t *i810_drm_owner_aperture(struct i810_drm_owner *, uint32_t offset, uint32_t bytes);

int i810_drm_owner_glx(struct i810_drm_owner *, const void *identity, void *, uint32_t bytes);
/* The module part of the display owner's stop proof (ci810_engine_idle). */
int i810_drm_owner_engine_idle(struct i810_drm_owner *);
/* The i8103d low-ring borrow (i8103d_owner.c begin/finish): with a live
 * module, its DRM lock for the kernel context and dma_quiescent within
 * budget_us (ci810_idle_lock); 0 with nothing to exclude. Nested begins
 * are refused (-EBUSY). exclusive_ring says the module's LP ring is enabled
 * and idle under that lock: the borrow saves and restores it. */
int i810_drm_exclusive_begin(uint32_t budget_us);
bool i810_drm_exclusive_ring(void);
void i810_drm_exclusive_end(void);
#endif
