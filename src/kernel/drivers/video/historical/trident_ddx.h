/* SPDX-License-Identifier: MIT
 * Private record adapter for the complete 2003 Trident DRI DDX unit.
 * Separate from every newer TridentRec; never cast driverPrivate here. */
#ifndef CIUKI_HISTORICAL_TRIDENT_DDX_H
#define CIUKI_HISTORICAL_TRIDENT_DDX_H
#include "dri_backend.h"
#include "../trident/dri.h"
#include "dri.h"
#include "sarea.h"
#include "trident_dri.h"
#include "trident_dripriv.h"
struct gpuhist_trident_pci_config { int busnum, devnum, funcnum; };
typedef struct gpuhist_trident_pci_config *pciConfigPtr;
struct gpuhist_trident_pci { void *thisCard; int chipType; };
struct gpuhist_trident_ddx {
    struct gpuhist_dri_backend *backend;
    ScrnInfoPtr scrn;
    struct gpuhist_trident_pci pci;
    struct gpuhist_trident_pci_config address;
    struct gpuhist_trident_pci *PciInfo;
    unsigned long FbAddress;
    unsigned FbMapSize, IOAddress;
    int drmSubFD, numVisualConfigs;
    gpuhist_DRIInfoPtr pDRIInfo;
    __GLXvisualConfig *pVisualConfigs;
    TRIDENTConfigPrivPtr pVisualConfigsPriv;
    void **visual_ptrs;
    Bool finished;
};
typedef struct gpuhist_trident_ddx *TRIDENTPtr;
#define TRIDENTPTR(scrn) gpuhist_trident_ddx_record(scrn)
#include "GL/glxtokens.h"
#define GLX_SLOW_VISUAL_EXT GLX_SLOW_CONFIG
#define GLX_NONE_EXT GLX_NONE
#define TRIDENT_MAJOR_VERSION 1
#define TRIDENT_MINOR_VERSION 0
#define TRIDENT_PATCHLEVEL 0
TRIDENTPtr gpuhist_trident_ddx_record(ScrnInfoPtr);
Bool gpuhist_trident_ddx_bind(TRIDENTPtr, struct gpuhist_dri_backend *, ScrnInfoPtr,
                            unsigned device, unsigned bus, unsigned slot, unsigned function);
Bool gpuhist_trident_ddx_unbind(TRIDENTPtr);
Bool gpuhist_trident_ddx_symbol(const char *);
Bool gpuhist_trident_ddx_ready(ScreenPtr);
void gpuhist_trident_ddx_visuals_release(TRIDENTPtr);
Bool gpuhist_trident_ddx_visuals_valid(TRIDENTPtr);
Bool gpuhist_TRIDENTDRIScreenInit(ScreenPtr);
Bool gpuhist_TRIDENTDRIFinishScreenInit(ScreenPtr);
void gpuhist_TRIDENTDRICloseScreen(ScreenPtr);
/* Immovable native half of gpuhist_dri_owner. Set config before attach;
 * keep the borrowed screen/module
 * alive until detach succeeds. No physical admission or 2D restore here. */
struct gpuhist_trident_native {
    struct gpuhist_dri_screen_config config;
    struct gpuhist_dri_backend backend;
    struct gpuhist_trident_ddx ddx;
    struct xddx *port;
    ScrnInfoPtr scrn;
    unsigned long generation;
    Bool operating;
};
int gpuhist_trident_native_attach(void *, struct dri1_server *, struct gpuhist_dri_transport *);
int gpuhist_trident_native_detach(void *);
#endif
