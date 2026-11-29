/* SPDX-License-Identifier: MIT
 * Shared private DRI1 DMA ownership services. Original record vocabulary is
 * from historical-dri1-drm/s3v/linux/drmP.h and drm_dma.h. No template core,
 * raw user DMA mappings, PCI discovery or second interrupt owner.
 * Thread context under the existing display owner's serialization. Owner
 * tokens come from the authenticated kernel caller, never a client record. Providers
 * borrow that owner's generation and must bound every callback. */
#ifndef CIUKI_DRI1_DMA_H
#define CIUKI_DRI1_DMA_H
#include <stdbool.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "dri1_irq.h"

#define DRI1_DMA_MAX_BUFFERS 256u
#define DRI1_DMA_MAX_BYTES 65536u
#define DRI1_DMA_MAX_SAREA 8192u
#define DRI1_DMA_WAIT_US 500000u
#define DRI1_DMA_MAX_POLLS 100000u

typedef struct { uint32_t lock; unsigned char padding[60]; } dri1_hw_lock;
typedef struct { uint16_t x1, y1, x2, y2; } drm_clip_rect_t;
struct list_head { struct list_head *next, *prev; };
typedef struct drm_map {
    unsigned long offset, size;
    int type, flags;
    void *handle;
} drm_map_t;
typedef struct drm_map_list {
    struct list_head head; /* first: the original module casts list to record */
    drm_map_t *map;
} drm_map_list_t;
typedef struct drm_buf {
    int idx, total, used, pending;
    unsigned owner;
    void *address; /* kernel DMA storage, never the client mapping */
    void *staging;
    void *resource_pin; /* opaque kernel render-resource reference, not a client handle */
    uint32_t bus_address;
} drm_buf_t;
typedef struct { unsigned sequence; } dri1_dma_wait;
typedef struct drm_device_dma {
    int buf_count;
    drm_buf_t **buflist;
    drm_buf_t *this_buffer, *next_buffer;
    dri1_dma_wait waiting;
} drm_device_dma_t;
typedef struct {
    int context, send_count;
    int *send_indices, *send_sizes;
    int flags, request_count, request_size;
    int *request_indices, *request_sizes;
    int granted_count;
} drm_dma_t;

struct dri1_dma_platform {
    void *ctx;
    int (*live)(void *, unsigned generation);
    /* Validate an original DRM hardware context for this authenticated file
     * owner. Process/file ownership and the HW context are distinct IDs. */
    int (*context)(void *, unsigned owner, int hardware_context);
    /* DMA: coherent, physically contiguous, aligned, 32-bit bus extent;
     * CPU access remains valid until free. Non-DMA: bus ignored. On failure
     * return NULL, with no retained allocation. */
    void *(*alloc)(void *, size_t bytes, unsigned alignment, bool dma, uint32_t *bus);
    void (*free)(void *, void *, size_t bytes, bool dma);
    /* Actual client addresses only. The core snapshots its own retained
     * staging/SHM with memcpy; no user-copy callback sees a kernel alias. */
    int (*copy_from)(void *, void *kernel, const void *client, size_t bytes);
    int (*copy_to)(void *, void *client, const void *kernel, size_t bytes);
    uint64_t (*now_us)(void *);
    int (*delay_us)(void *, unsigned);
    int (*read32)(void *, unsigned offset, uint32_t *);
    int (*write32)(void *, unsigned offset, uint32_t);
    int (*port_read8)(void *, uint16_t port, uint8_t *);
    int (*port_write8)(void *, uint16_t port, uint8_t);
    void (*log)(void *, const char *format, va_list);
    /* Only zero proves idle. Called during close even after generation
     * revocation; must use the retained display owner's cleanup authority. */
    int (*idle)(void *);
    /* Full family grammar/resource verifier. Both pointers are immutable
     * kernel snapshots; dirty/primitive and all contents are UNTRUSTED.
     * Required, no permissive default. Never retains either pointer. */
    int (*verify)(void *, unsigned owner, unsigned generation,
                  const uint32_t *, unsigned words, const void *sarea, unsigned bytes);
    /* Publish CPU stores to this exact retained DMA extent before any
     * device register write. Includes the platform's required ordering/
     * cache maintenance even for coherent allocations. No MMIO or submit;
     * bounded, no pointer retention, no success default. */
    int (*publish)(void *, const void *kernel, uint32_t bus, unsigned bytes);
    /* Revoke EVERY client alias belonging to this authenticated file owner;
     * zero means all clients (including SAREA/staging aliases). Idempotent,
     * bounded, works after generation loss using cleanup authority. A
     * failure may have revoked some aliases: it never permits reuse/free. */
    int (*revoke)(void *, unsigned owner);
    /* Pin the ACTUAL resources/clips/LRU used by the full verifier AND
     * execution, selected from these SAME immutable kernel snapshots.
     * Never retain either input pointer. A nonnull output is retained even
     * on failure (partial acquisition); NULL on success is an error.
     * fx-gpuhist round 23: a REFUSAL (-EINVAL, -EPERM, -ERANGE, -EOVERFLOW,
     * -ENOSPC, -EOPNOTSUPP) of the client's stream, here or from verify, fails
     * only that request: the core proves idle, unpins the buffer's token and
     * returns the refusal; the device is not quarantined. Any other failure
     * with a token attached (an unknown or positive code: a fault) still
     * quarantines with the token retained.
     * Tokens own independent references and outlive submission/completion.
     * Paired callbacks are optional only for independent core users; the
     * historical physical owner requires both. No callback grants authority
     * from a copied client layout, and neither may reenter the core. */
    int (*pin_resources)(void *, unsigned owner, unsigned generation,
                         const uint32_t *, unsigned words, const void *sarea,
                         unsigned bytes, void **pin);
    /* Only zero releases the entire token; failure may release some pins
     * but keeps this SAME token retryable. Bounded, allocation-free; works
     * after generation loss. Core proves full idle before reuse and full
     * idle + alias revocation before reclaim/close. */
    int (*unpin_resources)(void *, void *pin);
};

typedef struct drm_device {
    void *dev_private;
    drm_device_dma_t *dma;
    drm_map_list_t *maplist;
    const struct dri1_dma_platform *platform;
    void *server; /* shared native DRI server binding; pins this device */
    int (*owner_live)(void *server, unsigned owner); /* file-close admission */
    /* Pure retained-state check, no callback into dri1_dma_live. */
    int (*context_locked)(void *server, unsigned owner, int hardware_context);
    struct dri1_device *irq; /* existing core; NULL for no-IRQ modules */
    unsigned generation, owner, buffer_count, buffer_bytes;
    unsigned sarea_offset, sarea_bytes, polls;
    int error;
    bool quarantined, touched, closing, drained;
    bool resource_guard; /* native DIX deletion owns a scoped idle proof */
    bool submitting; /* one copied submission; no provider lifetime reentry */
    bool resource_callback; /* idle/revoke/pin/unpin provider owns the core */
    bool preparing; /* immutable-copy/pin/verify/publish transaction cannot nest */
    int submission_context;
    uint64_t start_us;
    drm_device_dma_t dma_store;
    drm_buf_t buffers[DRI1_DMA_MAX_BUFFERS + 1];
    drm_buf_t *buffer_ptrs[DRI1_DMA_MAX_BUFFERS + 1];
    drm_map_t maps[2]; /* kernel-created SHM/lock, borrowed register token */
    drm_map_list_t map_nodes[3]; /* sentinel, SHM, registers */
    struct { void (*routine)(void *); void *data; } task;
} drm_device_t;

struct dri1_dma_config {
    unsigned generation, buffers, bytes;
    unsigned sarea_offset, sarea_bytes;
    void *register_token; /* borrowed mapping, never dereferenced by core */
    unsigned register_bytes, register_handle;
};
int dri1_dma_open(drm_device_t *, const struct dri1_dma_platform *, const struct dri1_dma_config *);
/* Close refuses to free ANY allocation until idle is proved. Retry after
 * quarantine with the same record/provider; success clears the record. */
int dri1_dma_close(drm_device_t *);
/* Stop admission, prove idle, revoke all client aliases. Failure retains
 * every allocation for retry; success is stable because admission is shut.
 * Families call this BEFORE destroying original dev_private. */
int dri1_dma_quiesce(drm_device_t *);
/* Retained cleanup authority, also used by native/family idle proofs.
 * Excludes provider reentry into core lifetime/preparation operations;
 * works after generation loss. Failure quarantines without releasing. */
int dri1_dma_idle(drm_device_t *);
int dri1_dma_revoke(drm_device_t *, unsigned owner);
int dri1_dma_reclaim(drm_device_t *, unsigned owner);
/* Round 22: full idle proof, then the resource pins of the owner's buffers are released (the grants stay). */
int dri1_dma_unpin(drm_device_t *, unsigned owner);
int dri1_dma_begin(drm_device_t *, unsigned owner);
/* Family wrappers pair these on EVERY exit after successful begin. The
 * shared server's lock is required while copying/verifying/executing, not
 * for buffer grants/uploads. Without a server, the platform context check
 * remains mandatory (host/family owner). No scope survives the call. */
int dri1_dma_submission_begin(drm_device_t *, unsigned owner, int hardware_context);
int dri1_dma_submission_end(drm_device_t *, int result);
int dri1_dma_fault(drm_device_t *, int);
int dri1_dma_live(drm_device_t *);
void *dri1_dma_sarea(drm_device_t *);
void *dri1_dma_staging(drm_device_t *, unsigned owner, unsigned index);
int dri1_dma_grant(drm_device_t *, drm_dma_t *); /* kernel-copied request/arrays */
int dri1_dma_prepare(drm_device_t *, unsigned index, unsigned bytes);
/* Same copied-command/verifier/publication transaction, with a family-
 * converted immutable KERNEL SAREA instead of reading the shared map.
 * The caller holds the display reservation through original dispatch.
 * The verifier still treats every SAREA field as untrusted. */
int dri1_dma_prepare_sarea(drm_device_t *, unsigned index, unsigned bytes,
                          const void *kernel_sarea, unsigned sarea_bytes);
void dri1_dma_complete(drm_device_t *);
void dri1_dma_delay(drm_device_t *, unsigned us);
uint32_t dri1_dma_read(drm_device_t *, uintptr_t token);
void dri1_dma_write(drm_device_t *, uintptr_t token, uint32_t);
int dri1_dma_fifo(drm_device_t *, unsigned status, unsigned needed);
void dri1_dma_sleep(drm_device_t *);
#endif
