/* Existing synchronous i915 stack fixtures have no scheduler. The dedicated
 * admission fixture exercises the real worker separately.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/fbdev.h>
#include "../../src/kernel/drivers/video/render3d.h"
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
