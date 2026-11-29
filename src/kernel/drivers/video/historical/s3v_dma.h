/* SPDX-License-Identifier: MIT
 * Complete historical module's private kernel-copy interface. Runtime
 * registration still requires the full family verifier and display owner. */
#ifndef CIUKI_HISTORICAL_S3V_DMA_H
#define CIUKI_HISTORICAL_S3V_DMA_H
#include "../drm/dri1_dma.h"
#include "../../../../../third_party/historical-dri1-drm/s3v/upstream/linux/s3v_drm.h"
struct gpuhist_dri_family;
extern const struct gpuhist_dri_family gpuhist_s3v_owner_family;
/* Private copy of the ORIGINAL client/DDX record, checked field by field
 * against both pinned headers by the host/target layout oracle. Explicit
 * padding is discarded by conversion; no client padding reaches hardware.
 * Never cast this record to the incompatible 616-byte module SAREA. */
struct gpuhist_s3v_client_tex_region {
    uint8_t next;
    uint8_t prev;
    uint8_t in_use;
    uint8_t padding;
    int32_t age;
};
struct gpuhist_s3v_client_sarea {
    uint32_t nbox;
    drm_clip_rect_t boxes[S3V_NR_SAREA_CLIPRECTS];
    struct gpuhist_s3v_client_tex_region texList[S3V_NR_TEX_REGIONS + 1];
    int32_t texAge;
    int32_t last_enqueue;
    int32_t last_dispatch;
    int32_t last_quiescent;
    int32_t ctxOwner;
};
/* Kernel-private transport record, NOT a public/native/PE client ABI. The
 * authenticated transport supplies owner separately. Every field below,
 * including dirty/primitive/ctxOwner, is untrusted and copied exactly once. */
struct gpuhist_s3v_submission {
    int32_t context;
    uint32_t index;
    uint32_t bytes;
    uint32_t dirty;
    int32_t vertex_prim;
    struct gpuhist_s3v_client_sarea sarea;
};
/* The copied native transport supplies only scalars. The SAREA snapshot
 * comes from this SAME server's retained original client/DDX mapping. */
struct gpuhist_s3v_shared_submission {
    int32_t context;
    uint32_t index;
    uint32_t bytes;
    uint32_t dirty;
    int32_t vertex_prim;
};
int gpuhist_s3v_dma_open(drm_device_t *, const struct dri1_dma_platform *,
                         const struct dri1_dma_config *, const drm_s3v_init_t *);
int gpuhist_s3v_dma_command(drm_device_t *, unsigned owner, unsigned op, void *client_record);
/* Reservation held from authenticated context lookup through dispatch;
 * copies the complete record and staging commands, never writes or reads
 * shared SAREA. Both snapshots pass the owner's full verifier. No new map,
 * opcode, PCI owner or runtime admission is installed by this entry point. */
int gpuhist_s3v_dma_submit(drm_device_t *, unsigned owner,
                          const struct gpuhist_s3v_submission *client_record);
/* Requires a bound shared server and its current, kernel-tracked DRM lock.
 * No module layout is written to the native 608-byte SAREA. */
int gpuhist_s3v_dma_submit_shared(drm_device_t *, unsigned owner,
                                 const struct gpuhist_s3v_shared_submission *client_record);
int gpuhist_s3v_dma_close(drm_device_t *);
int gpuhist_s3v_dma_reclaim(drm_device_t *, unsigned owner);
/* Round 22: full idle proof, then the completion the module's deferred task would have recorded (s3v_dma.c). */
int gpuhist_s3v_dma_settle(drm_device_t *);
/* Native DDX INIT/CLEANUP handshake against this already initialized owner;
 * never a client ioctl, DMA reinitialization or buffer free. */
int gpuhist_s3v_dma_server_command(drm_device_t *, unsigned, const void *, size_t);
#endif
