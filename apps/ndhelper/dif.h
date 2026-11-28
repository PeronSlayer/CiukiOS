/* fx-ndis round 13: SetupAPI's sequence of one device-installation request
 * (DIF code) over the device co-installers, as SetupDiCallClassInstaller
 * runs it (Microsoft "Co-installer Operation" and "Co-installer
 * Interface"). Freestanding: used by ndhelper.exe (Win32) and host tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDHELPER_DIF_H
#define CIUKI_NDHELPER_DIF_H
#include <stdint.h>
/* setupapi.h (Wine 10.0 include/setupapi.h): DIF codes and DI errors. */
#define DIF_INSTALLDEVICE 0x02u
#define DIF_REMOVE 0x05u
#define DIF_DESTROYPRIVATEDATA 0x0cu
#define DIF_PROPERTYCHANGE 0x12u
#define DIF_INSTALLDEVICEFILES 0x15u
#define DIF_SELECTBESTCOMPATDRV 0x17u
#define DIF_ALLOW_INSTALL 0x18u
#define DIF_NEWDEVICEWIZARD_FINISHINSTALL 0x1eu
#define DIF_INSTALLINTERFACES 0x20u
#define DIF_REGISTER_COINSTALLERS 0x22u
#define DIF_NO_ERROR 0u
#define ERROR_DI_DO_DEFAULT 0xe000020eu
#define ERROR_DI_POSTPROCESSING_REQUIRED 0xe0000226u
#define ERROR_INVALID_COINSTALLER 0xe0000227u
/* COINSTALLER_CONTEXT_DATA (setupapi.h): BOOL PostProcessing; DWORD
 * InstallResult; PVOID PrivateData. A 32-bit layout on the target. */
struct dif_context { int32_t post; uint32_t result; uint32_t private_data; };
#define DIF_HELPERS 8u
struct dif_ops {
    void *ctx;
    unsigned count;                 /* device co-installers, CoInstallers32 order */
    /* fx-ndis round 14 (lead decision 8): each co-installer's DIF_HELPER_*
     * bits (NULL: every co-installer in every request), see dif_run. */
    const uint32_t *phases;
    /* Call co-installer i for request dif with its context. */
    uint32_t (*call)(void *ctx, unsigned i, uint32_t dif, struct dif_context *);
    /* The class installer and default handler (CiukiOS has no Net class
     * installer; the default handler is the SYSTEM transaction's part for
     * this request). NO_ERROR or a Win32/DI error. NULL: none ("Default
     * DIF Code Handler: None"). */
    uint32_t (*handler)(void *ctx, uint32_t dif);
};
/* What happened, for the report and the tests. */
struct dif_trace {
    uint32_t result;                /* the request's final status */
    unsigned calls, post_calls;     /* co-installer calls made */
    int handled;                    /* the default handler ran */
    int failed_at;                  /* -1, or the co-installer whose pre-processing failed */
    uint32_t pre[DIF_HELPERS];      /* each co-installer's pre-processing return (0 when not called) */
};
/* Device co-installers take part in a request unless SetupAPI sends it
 * before they are registered or only to class installers (Microsoft
 * "Co-installer Operation": not DIF_ALLOW_INSTALL, DIF_INSTALLDEVICEFILES,
 * DIF_SELECTBESTCOMPATDRV; DIF_REGISTER_COINSTALLERS: "Does not handle"). */
int dif_device_coinstallers(uint32_t dif);
/* Where CoInstallers32 got an entry (package.h NDP_HELPER_*): the
 * DDInstall.CoInstallers section (registered by DIF_REGISTER_COINSTALLERS)
 * and/or DDInstall's own AddReg (written by DIF_INSTALLDEVICE). */
#define DIF_HELPER_REGISTERED 1u
#define DIF_HELPER_INSTALLED 2u
/* Run one request over the co-installers whose phases include mask
 * (SetupDiCallClassInstaller reads the driver key's CoInstallers32 at each
 * request; dif_run_one with every helper is dif_run): each in order (pre-processing,
 * PostProcessing FALSE) while they return NO_ERROR or
 * ERROR_DI_POSTPROCESSING_REQUIRED; the first other status (a Win32 error,
 * or ERROR_DI_DO_DEFAULT, which "can be used only by a Class Installer")
 * fails the request: no further co-installer and no default handler run.
 * Otherwise the default handler runs. Then every co-installer that asked
 * for it is called again "in reverse order" with PostProcessing TRUE,
 * InstallResult the current status and its own PrivateData, "even if a
 * previous co-installer failed"; each return becomes the current status.
 * Returns the final status. */
uint32_t dif_run_mask(const struct dif_ops *, uint32_t dif, uint32_t mask, struct dif_trace *);
uint32_t dif_run(const struct dif_ops *, uint32_t dif, struct dif_trace *);
/* The requests of a device installation from co-installer registration on
 * ("When Sent": DIF_REGISTER_COINSTALLERS, then DIF_INSTALLINTERFACES, then
 * DIF_INSTALLDEVICE, then DIF_NEWDEVICEWIZARD_FINISHINSTALL "on successful
 * completion of DIF_INSTALLDEVICE"), or of a removal (DIF_REMOVE), each
 * followed by DIF_DESTROYPRIVATEDATA as the device information set is
 * destroyed. At most DIF_SEQUENCE codes. */
#define DIF_SEQUENCE 5u
unsigned dif_sequence(int removal, const uint32_t **codes);
/* Run the sequence; the first failed registration/interfaces/install/remove
 * request ends it (only DIF_DESTROYPRIVATEDATA still runs, without device
 * co-installers when their registration failed). Before DIF_INSTALLDEVICE
 * succeeded the registered co-installers take part, from the next request
 * on the installed ones; a removal reaches the installed ones. FINISHINSTALL
 * and DESTROYPRIVATEDATA results are recorded, never the outcome: the
 * device is installed once DIF_INSTALLDEVICE succeeded. traces holds
 * DIF_SEQUENCE records; *ran the number used. Returns the outcome. */
uint32_t dif_run_sequence(const struct dif_ops *, int removal, struct dif_trace *traces, unsigned *ran);
#endif
