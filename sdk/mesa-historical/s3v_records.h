/* SPDX-License-Identifier: MIT
 * Private original-record conversion; never alias the two SAREA revisions.
 * Inputs must already be copied and validated by the eventual kernel owner.
 * Conversion supplies no command/resource admission or synchronization. */
#ifndef GPUHIST_S3V_RECORDS_H
#define GPUHIST_S3V_RECORDS_H
#include <xf86drm.h>
#include "s3v_dri.h"
#define S3V_INIT_DMA GPUHIST_KERNEL_INIT_DMA
#define S3V_CLEANUP_DMA GPUHIST_KERNEL_CLEANUP_DMA
#include "../../third_party/historical-dri1-drm/s3v/upstream/linux/s3v_drm.h"
#undef S3V_INIT_DMA
#undef S3V_CLEANUP_DMA
void gpuhist_s3v_client_to_module(const S3VSAREARec *, drm_s3v_sarea_t *,
                                  unsigned dirty, int vertex_prim);
void gpuhist_s3v_module_to_client(const drm_s3v_sarea_t *, S3VSAREARec *);
#endif
