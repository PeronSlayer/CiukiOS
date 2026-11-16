/* SPDX-License-Identifier: MIT
 * Chip-independent, copied device-control framework for /dev/dri/card0.
 * Registered by the bound display owner's render3d backend, never probed here. */
#ifndef CIUKI_DRM_DEVICE_H
#define CIUKI_DRM_DEVICE_H
#include <ciuki/abi.h>
#include <stdint.h>
#include <stdbool.h>
struct render3d_service;
struct fb_device;
struct drm_driver {
    uint32_t id;
    /* QUERY fills info without creating a hardware client. On error, open
     * releases its partial private allocation. A failed close retains it. */
    int (*open)(struct render3d_service *,const struct ciuki_w32_render3d_args *,struct ciuki_drm_info *,void **);
    int (*close)(void *);
    int (*control)(void *,struct ciuki_w32_render3d_args *,void *,uint32_t);
    int (*transfer)(void *,uint32_t,uint32_t,void *,uint32_t,bool);
    int (*present)(void *,const struct fb_device *);
    int (*present_plane)(void *,const struct fb_device *,uint32_t);
    int (*poll)(void *);
};
int drm_dispatch(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *,bool);
void drm_reap(struct render3d_service *,bool (*)(uint32_t,uint32_t,uint32_t));
int drm_close_service(struct render3d_service *);
bool drm_client_owned(const struct render3d_service *,uint32_t);
uint32_t drm_client_pid(const struct render3d_service *);
#endif
