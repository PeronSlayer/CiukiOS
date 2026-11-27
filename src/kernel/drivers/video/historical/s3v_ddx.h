/* SPDX-License-Identifier: MIT
 * Private adapter for the complete retained 2002 ViRGE DRI DDX unit.
 * Never cast a modern driver's driverPrivate to this record. */
#ifndef CIUKI_HISTORICAL_S3V_DDX_H
#define CIUKI_HISTORICAL_S3V_DDX_H
#include "dri_backend.h"
#include "../s3virge/dri.h"
#include "dri.h"
#include "sarea.h"
#include "s3v_common.h"
#include "s3v_dri.h"
#include "GL/glxtokens.h"
#define GLX_SLOW_VISUAL_EXT GLX_SLOW_CONFIG
#define GLX_NONE_EXT GLX_NONE
struct gpuhist_s3v_pci_config { int busnum, devnum, funcnum; };
struct gpuhist_s3v_pci { void *thisCard; int chipType; unsigned long memBase[1]; };
struct gpuhist_s3v_layout { unsigned back, depth, texture, texture_bytes; };
struct gpuhist_s3v_ddx {
    struct gpuhist_dri_backend *backend;
    ScrnInfoPtr scrn;
    struct gpuhist_s3v_pci pci, *PciInfo;
    struct gpuhist_s3v_pci_config address;
    int drmFD, LockHeld, cpp, videoRambytes, Stride, FBOffset;
    int frontPitch, numVisualConfigs;
    unsigned backOffset, depthOffset, bufferSize, texOffset, texSize;
    unsigned frontMapStart, backMapStart, depthMapStart, texMapStart, bufMapStart, dmaBufSize;
    drmHandle dmaBufHandle;
    drmBufMapPtr buffers;
    gpuhist_DRIInfoPtr pDRIInfo;
    __GLXvisualConfig *pVisualConfigs;
    S3VConfigPrivPtr pVisualConfigsPriv;
    void **visual_ptrs;
    Bool finished, dma_initialized;
};
typedef struct gpuhist_s3v_ddx *S3VPtr;
#define S3VPTR(scrn) gpuhist_s3v_ddx_record(scrn)
#define S3_NEWMMIO_REGBASE 0x1000000u
#define S3_NEWMMIO_REGSIZE 0x10000u
#define S3VIRGE_VERSION_MAJOR 2
#define S3VIRGE_VERSION_MINOR 0
#define S3VIRGE_PATCHLEVEL 0
#define DEBUG_VERBOSE_DRI 0
S3VPtr gpuhist_s3v_ddx_record(ScrnInfoPtr);
Bool gpuhist_s3v_ddx_bind(S3VPtr, struct gpuhist_dri_backend *, ScrnInfoPtr,
                        unsigned device, unsigned bus, unsigned slot, unsigned function,
                        const struct gpuhist_s3v_layout *);
Bool gpuhist_s3v_ddx_unbind(S3VPtr);
Bool gpuhist_s3v_ddx_ready(ScreenPtr);
Bool gpuhist_s3v_ddx_symbol(const char *);
Bool gpuhist_s3v_ddx_visuals_valid(S3VPtr);
void gpuhist_s3v_ddx_visuals_release(S3VPtr);
Bool gpuhist_s3v_ddx_bus_master(S3VPtr);
int gpuhist_S3VDRIScreenInit(ScreenPtr);
int gpuhist_S3VDRIFinishScreenInit(ScreenPtr);
void gpuhist_S3VDRICloseScreen(ScreenPtr);
int gpuhist_S3VInitDma(ScrnInfoPtr);
int gpuhist_S3VCleanupDma(ScrnInfoPtr);
/* Immovable native half of gpuhist_dri_owner. Set config (and the
 * trusted ViRGE layout) before attach; keep the borrowed screen/module
 * alive until detach succeeds. No physical admission or 2D restore here. */
struct gpuhist_s3v_native {
    struct gpuhist_dri_screen_config config;
    struct gpuhist_s3v_layout layout;
    struct gpuhist_dri_backend backend;
    struct gpuhist_s3v_ddx ddx;
    struct xddx *port;
    ScrnInfoPtr scrn;
    unsigned long generation;
    Bool operating;
};
int gpuhist_s3v_native_attach(void *, struct dri1_server *, struct gpuhist_dri_transport *);
int gpuhist_s3v_native_detach(void *);
#endif
