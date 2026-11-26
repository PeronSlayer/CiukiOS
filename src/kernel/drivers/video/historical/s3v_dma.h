/* SPDX-License-Identifier: MIT
 * Complete historical module's private kernel-copy interface. Runtime
 * registration still requires the full family verifier and display owner. */
#ifndef CIUKI_HISTORICAL_S3V_DMA_H
#define CIUKI_HISTORICAL_S3V_DMA_H
#include "../drm/dri1_dma.h"
#include "../../../../../third_party/historical-dri1-drm/s3v/upstream/linux/s3v_drm.h"
int gpuhist_s3v_dma_open(drm_device_t *, const struct dri1_dma_platform *,
                         const struct dri1_dma_config *, const drm_s3v_init_t *);
int gpuhist_s3v_dma_command(drm_device_t *, unsigned owner, unsigned op, void *client_record);
int gpuhist_s3v_dma_close(drm_device_t *);
int gpuhist_s3v_dma_reclaim(drm_device_t *, unsigned owner);
/* Native DDX INIT/CLEANUP handshake against this already initialized owner;
 * never a client ioctl, DMA reinitialization or buffer free. */
int gpuhist_s3v_dma_server_command(drm_device_t *, unsigned, const void *, size_t);
#endif
