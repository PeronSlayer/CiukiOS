/* The DRI1 module's XFree86-DRI protocol extension and module record:
 * xorg-server 1.7.7 hw/xfree86/dri/xf86dri.c and drimodule.c compiled
 * whole (gen/xf86dri.c.inc, gen/drimodule.c.inc; generate.py, PATCHES.md
 * L6), with the two platform answers they need from os/ and the loader.
 * fx-intelops round 5.
 * SPDX-License-Identifier: MIT */
#define __CIUKIOS__ 1
#include "xddx_dri.h"
/* xorg-server 1.7.7 xf86dri.c compares CARD32 request fields with ints
 * (-Wsign-compare); the fixtures' -Werror stays on for the code below. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "gen/xf86dri.c.inc"
#include "gen/drimodule.c.inc"
#pragma GCC diagnostic pop

/* os/access.c 1.7.7 lines 1120-1150: TRUE for a client whose connection's
 * peer address is of the local family or one of the server's own
 * addresses. The native server has no network transport: its clients are
 * the processes of this machine that the kernel frontend authenticated and
 * registered (dix_resources.c xddx_client_active), the FamilyLocal answer.
 * Every other ClientPtr (an unregistered one, a closed one, NULL) has no
 * connection and is refused, as a failed _XSERVTransGetPeerAddr is. */
Bool LocalClient(ClientPtr client)
{
    return client && xddx_client_active(client);
}

/* hw/xfree86/loader/loadmod.c 1.7.7 doLoadModule 944-1007: every load of
 * a module runs its <name>ModuleData setup with the load's options; a
 * NULL result fails the load (LoadModule_fail). The dri module is built
 * into the server, so "loading" it is that setup: driSetup registers the
 * XFree86-DRI ExtensionModule once (LoadExtension, xserver.c) and hands
 * libdrm the server's information (drmSetServerInfo). A server without a
 * DRM provider has no device for DRIScreenInit to open and the load fails
 * (the module's drmAvailable() would refuse every screen later). */
void *xddx_dri_module_load(int *errmaj, int *errmin)
{
    if (!xddx_drm_available() || !driModuleData.setup) {
        if (errmaj) *errmaj = LDR_NOENT;
        if (errmin) *errmin = 0;
        return NULL;
    }
    void *loaded = driModuleData.setup(NULL, NULL, errmaj, errmin);
    if (loaded && xddx_current) xddx_current->dri_module_loaded = true;
    return loaded;
}
