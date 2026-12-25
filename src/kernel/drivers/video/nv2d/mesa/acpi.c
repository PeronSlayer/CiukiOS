/* SPDX-License-Identifier: GPL-2.0-only
 * The two ACPI services that the original NV04-NV2x LVDS detection calls
 * (nouveau_connector.c:336-371), with Linux v3.3 semantics:
 *   nouveau_acpi_edid (nouveau_acpi.c) asks the ACPI video device for its
 *   LCD output's _DDC (drivers/acpi/video.c acpi_video_get_edid) and keeps
 *   the first EDID_LENGTH bytes;
 *   acpi_lid_open (drivers/acpi/button.c) reports _LID: 1 open, 0 closed,
 *   -ENODEV without a lid device or on failure.
 * The kernel's ACPI provider owns every AML evaluation; the bound owner
 * supplies its cached copies (nv_mesa_io.acpi_panel_edid, environment). */
#include "acpi_video.h"
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_connector.h"
#include <acpi/button.h>

int nouveau_acpi_edid(struct drm_device *dev, struct drm_connector *connector)
{
    struct nouveau_connector *nv_connector = nouveau_connector(connector);
    struct ciuki_nv_port *p = ciuki_nv_current;
    u8 edid[EDID_LENGTH];
    int ret;

    switch (connector->connector_type) {
    case DRM_MODE_CONNECTOR_LVDS:
    case DRM_MODE_CONNECTOR_eDP:
        break;
    default:
        return -EINVAL;
    }
    /* DEVICE_ACPI_HANDLE: only the bound device has the owner's copy. */
    if (!p || p->dev != dev || !p->io->acpi_panel_edid)
        return -ENODEV;
    ret = p->io->acpi_panel_edid(p->io->ctx, edid, sizeof(edid));
    if (ret < 0)
        return ret;
    if (ret < EDID_LENGTH)
        return -ENODEV;
    nv_connector->edid = kmemdup(edid, EDID_LENGTH, GFP_KERNEL);
    return 0;
}

int acpi_lid_open(void)
{
    struct ciuki_nv_port *p = ciuki_nv_current;
    struct nv_mesa_environment environment;

    if (!p || !p->io->environment || p->io->environment(p->io->ctx, &environment) || environment.lid > 1)
        return -ENODEV;
    return (int)environment.lid;
}
