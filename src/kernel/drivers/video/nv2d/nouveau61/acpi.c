/* SPDX-License-Identifier: GPL-2.0-only
 * OS services for the original v6.1.100 LVDS detector. ACPI evaluation
 * belongs to the kernel; no Linux object or firmware pointer crosses the
 * typed display-owner boundary (nouveau_acpi.c:367-392). */
#include "port.h"
#include "nouveau_drv.h"
#include "ciuki_nv61_acpi.h"
#include <drm/drm_edid.h>

void *nouveau_acpi_edid(struct drm_device *dev, struct drm_connector *connector)
{
    struct ciuki_nv61_env *env=ciuki_nv61_env;
    uint8_t edid[EDID_LENGTH];
    if (!env || !dev || !connector || dev->dev!=env->pci_device ||
        connector->dev!=dev || !env->io.panel_edid) return NULL;
    if (connector->connector_type!=DRM_MODE_CONNECTOR_LVDS &&
        connector->connector_type!=DRM_MODE_CONNECTOR_eDP) return NULL;
    int n=env->io.panel_edid(env->io.ctx,edid,sizeof(edid));
    if (n<(int)sizeof(edid)) return NULL;
    return kmemdup(edid,sizeof(edid),GFP_KERNEL);
}
int ciuki_nv61_acpi_lid_open(void)
{
    struct ciuki_nv61_env *env=ciuki_nv61_env;
    if (!env || !env->io.lid_open) return -ENODEV;
    int lid=env->io.lid_open(env->io.ctx);
    return lid==0 || lid==1 || lid<0 ? lid : -ENODEV;
}
int ciuki_nv61_system_supplied(void)
{
    struct ciuki_nv61_env *env=ciuki_nv61_env;
    if (!env) return -ENODEV;
    if (!env->io.system_supplied) return 1;
    return env->io.system_supplied(env->io.ctx);
}
