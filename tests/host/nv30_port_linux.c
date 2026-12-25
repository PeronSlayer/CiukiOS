/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: Linux-side helpers of the host test of the whole nouveau
 * module (tests/host/nv30_port_test.c), compiled with the module's flags
 * and service header and linked into the test's copy of the module object
 * (tests/host/test_nv30_port.py), exporting nv30t_*.
 *
 * Round 7: the stand-in of client mappings (nv30t_map_op, nv30t_mmap_op:
 * the upstream mmap path run before the layer published MAP) is gone; the
 * test maps through the layer's own linuxdrm_map/linuxdrm_map_pages
 * (linuxdrm/map.c, fx-gpuplat round 4) with the D2 amendment. What remains
 * is the kernel's read-only view the test checks against the model.
 * Nothing here changes the module. */
#include "nouveau_drv.h"
#include "nouveau_bo.h"
#include "nouveau_gem.h"
#include "nouveau_chan.h"
#include "nouveau_hwmon.h"
#include "../../linuxdrm/port.h"    /* the layer's struct linuxdrm_file and fault collector */
#include "nv30_port_linux.h"

/* The kernel's view the test checks against the model (read-only). */
int nv30t_info_op(void *arg)
{
    struct nv30t_info *info = arg;
    struct drm_device *dev = linuxdrm_drm_device(info->device);
    struct nouveau_drm *drm = dev ? nouveau_drm(dev) : NULL;
    if (!drm)
        return -ENODEV;
    info->ram_user = drm->client.device.info.ram_user;
    info->vram_available = drm->gem.vram_available;
    info->gart_available = drm->gem.gart_available;
    info->kernel_chid = drm->channel ? drm->channel->chid : -1;
    info->kernel_push_addr = drm->channel ? drm->channel->push.addr : 0;
    info->kernel_push_vram = drm->channel && drm->channel->push.buffer->bo.resource->mem_type == TTM_PL_VRAM;
    info->fence_class = drm->fence ? 1 : 0;
    return 0;
}

/* fx-nvops final round: the hwmon registration's failure paths. */
int nv30t_hwmon_cycle_op(void *arg)
{
    struct nv30t_hwmon_cycle *c = arg;
    struct drm_device *dev = linuxdrm_drm_device(c->device);
    struct nouveau_drm *drm = dev ? nouveau_drm(dev) : NULL;
    int ret;
    if (!drm)
        return -ENODEV;
    nouveau_hwmon_fini(dev);
    if (c->point)
        c->fail_after(c->point);
    ret = nouveau_hwmon_init(dev);
    c->fail_after(0);
    c->registered = drm->hwmon && drm->hwmon->hwmon;
    return ret;
}
