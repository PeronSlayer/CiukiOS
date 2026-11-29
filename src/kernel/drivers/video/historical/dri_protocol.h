/* Private native vocabulary for the COMPLETE retained protocol/loader units.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_HISTORICAL_DRI_PROTOCOL_H
#define CIUKI_HISTORICAL_DRI_PROTOCOL_H
#include "dri_loader.h"
#include "xddx_protocol.h"
#include "xf86Module.h"
#define B16
#define B32
#define SIZEOF(x) sizeof(x)
#define DISPATCH_PROC(name) int name(ClientPtr client)
#define BadIDChoice 14
#define SecurityReadAccess DixGetAttrAccess
#define LocalClient(client) xddx_client_active(client)
#include "xf86dri.h"
#include "xf86dristr.h"
static inline DrawablePtr SecurityLookupDrawable(Drawable id, ClientPtr client, Mask access)
{
    WindowPtr window = NULL;
    return dixLookupWindow(&window, id, client, access) == Success ? &window->drawable : NULL;
}
/* This bridge is private to the pinned loader. It accepts a DRM provider
 * only after the display owner has installed and resolved every import.
 * No generic native loader reports the DRM module present by name alone. */
extern XF86ModuleData gpuhist_driModuleData;
#define LoadSubModule gpuhist_dri_load_submodule
#define XF86_VERSION_CURRENT XORG_VERSION_CURRENT
#endif
