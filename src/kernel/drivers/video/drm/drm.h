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
struct render3d_window;
/* fx-q3cpu round 3: CIUKI_DRM_CONTROL_REF runs in the calling thread (Linux
 * v6.1.100 drm_ioctl runs a driver ioctl in the caller's process context).
 * read copies `bytes` of the calling process's memory at `address` into
 * dst, as Linux copy_from_user: 0 or -EFAULT. The transport builds this
 * record per call; `ref` is valid only when the call's bytes are its size. */
struct drm_user_copy {
    void *ctx;
    int (*read)(void *ctx,void *dst,uint32_t address,uint32_t bytes);
};
struct drm_control_ref {
    struct ciuki_drm_cmdbuf_ref ref;
    const struct drm_user_copy *user;
};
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
    /* fx-glwindow, optional: the plane's copy into a window's boxes (the
     * DRI1 swap of Linux v6.1 savage_dispatch_swap, per clip box). */
    int (*present_window)(void *,const struct fb_device *,uint32_t,const struct render3d_window *);
    /* fx-q3cpu round 3, optional: CONTROL_REF (absent: EOPNOTSUPP). */
    int (*control_ref)(void *,struct ciuki_w32_render3d_args *,const struct drm_control_ref *);
};
/* fx-glwindow: PRESENT_WINDOW of the caller's client, boxes already placed
 * and clipped to the screen by the caller (core/display_drawable.c). */
int drm_present_window(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,
                       const struct fb_device *,const struct render3d_window *);
int drm_dispatch(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *,bool);
void drm_reap(struct render3d_service *,bool (*)(uint32_t,uint32_t,uint32_t));
int drm_close_service(struct render3d_service *);
bool drm_client_owned(const struct render3d_service *,uint32_t);
uint32_t drm_client_pid(const struct render3d_service *);
#endif
