/* Existing synchronous i915 stack fixtures have no scheduler. The dedicated
 * admission fixture exercises the real worker separately.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/fbdev.h>
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "../../src/kernel/drivers/video/linuxdrm/native_vm_kernel.h"
/* Render-only fixtures provide no supervisor VM. The native VM and owner
 * fixtures link the real implementation, overriding these weak refusals. */
int linuxdrm_native_kernel_mapper(struct linuxdrm_native *n, struct linuxdrm_file_mapper *out) __attribute__((weak));
int linuxdrm_native_kernel_mapper(struct linuxdrm_native *n, struct linuxdrm_file_mapper *out)
{ (void)n; (void)out; return -ENODEV; }
int linuxdrm_native_kernel_call(struct linuxdrm_native *n, int (*fn)(void *), void *arg) __attribute__((weak));
int linuxdrm_native_kernel_call(struct linuxdrm_native *n, int (*fn)(void *), void *arg)
{ (void)n; (void)fn; (void)arg; return -ENODEV; }
/* Most render-only fixtures lend no native DDX VM platform. The dedicated
 * production-owner fixture supplies the complete model platform. */
const struct linuxdrm_platform *linuxdrm_kernel_platform(void) __attribute__((weak));
const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return NULL; }
bool fbdev_render3d_mode_refused(uint32_t generation)
{
    return !generation; /* synchronous fixtures validate the live owner at module begin */
}
int fbdev_render3d_prepare(uint32_t generation)
{ return fbdev_render3d_mode_refused(generation) ? -ENODEV : 0; }
void fbdev_render3d_prepared(void) { }
struct task *task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{ (void)name;(void)fn;(void)arg;(void)prio;return NULL; }
void task_start(struct task *t) { (void)t; }
void task_reap(struct task *t) { (void)t; }
/* fx-intelops round 2 addendum: the i915 owner stop's render3d and DRM
 * closes (render3d.c, drm.c). Fixtures that link neither never stop the
 * owner with a client; the owner fixture and drm.c define the real ones. */
int render3d_close(struct render3d_service *s) __attribute__((weak));
int render3d_close(struct render3d_service *s) { (void)s; return -ENODEV; }
bool render3d_close_retained(const struct render3d_service *s, int error) __attribute__((weak));
bool render3d_close_retained(const struct render3d_service *s, int error) { (void)s; (void)error; return false; }
int drm_close_excluded(struct render3d_service *s) __attribute__((weak));
int drm_close_excluded(struct render3d_service *s) { (void)s; return -ENODEV; }
