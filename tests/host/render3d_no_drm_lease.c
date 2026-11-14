/* SPDX-License-Identifier: MIT
 * Legacy worker/scheduler fixtures have no delegated display lease. The
 * production Mesa lease route has separate framework and WGL fixtures. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
bool display_present_drm_live(uint32_t pid,uint32_t token,uint32_t generation)
{ (void)pid;(void)token;(void)generation;return false; }
int display_present_drm_control(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
    void *data,uint32_t bytes,int (*dispatch)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *))
{
    (void)s;(void)pid;(void)a;(void)data;(void)bytes;(void)dispatch;return -EACCES;
}
