/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 3): the cm_* boundary (sdk/mesa/ciuki_mesa.h, device.h) of
 * ciukigl-sis315.dll, the GL module opengl32 loads by name for the kernel's DRM family 17
 * (sdk/win32/opengl32/module.c gl_module_dll), as the Windows OpenGL runtime loads the ICD a
 * display driver names. The same boundary as ciukigl-i740.dll (fx-i740 round 3): one registered
 * family (sis315_cm_driver, sis315_dri.c), the device half from sdk/mesa/device.c compiled
 * unchanged.
 *
 * struct cm_context starts with the cm_driver pointer as the classic one does: opengl32's mesa.c
 * reaches cm_flipped without the module renames (sdk/win32/opengl32/module.h lists no
 * gl_module_flipped), and the classic cm_flipped reads context->driver->flipped. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "glheader.h"
#include "context.h"
#include "imports.h"
#include "glapi/glapi.h"
#include "driver.h"
#include "sis315_render.h"

extern const struct cm_driver sis315_cm_driver;
const struct cm_driver *const cm_drivers[] = {&sis315_cm_driver, 0};

struct cm_context { const struct cm_driver *driver; void *private; };

void cm_platform_initialize(void) {}
void cm_platform_shutdown(void) {}

struct cm_context *cm_create(const struct cm_display *d, struct cm_context *share)
{
    const struct cm_driver *driver = NULL;
    struct cm_context *c;
    if (!d) return NULL;
    for (unsigned i = 0; cm_drivers[i]; ++i) if (cm_drivers[i]->id == d->driver) driver = cm_drivers[i];
    if (!driver || (share && share->driver != driver)) return NULL;
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->driver = driver;
    c->private = driver->create(d, share ? share->private : NULL);
    if (!c->private) { free(c); return NULL; }
    return c;
}
void cm_destroy(struct cm_context *c) { if (c) { c->driver->destroy(c->private); free(c); } }
int cm_make_current(struct cm_context *c)
{
    if (!c) { _mesa_make_current(NULL, NULL, NULL); return 1; }
    return c->driver->make_current(c->private);
}
int cm_finish(struct cm_context *c) { return c ? c->driver->finish(c->private) : -EINVAL; }
int cm_swap(struct cm_context *c) { return c ? c->driver->swap(c->private) : -EINVAL; }
/* The swap is the kernel's PRESENT copy (sis315_3d_gl.c present_back; a window's, fx-sis315win, its
 * PRESENT_WINDOW copy, present_window): no swap interval. */
int cm_swap_control(struct cm_context *c) { (void)c; return 0; }
int cm_set_swap_interval(struct cm_context *c, int interval) { (void)c; return interval < 0 ? -EINVAL : -EOPNOTSUPP; }
int cm_wait_swap(struct cm_context *c) { (void)c; return -EOPNOTSUPP; }
int cm_flipped(struct cm_context *c) { (void)c; return 0; }
void *cm_get_proc(const char *name)
{
    void *ext;
    if (!name || name[0] != 'g' || name[1] != 'l' || strlen(name) > 250) return NULL;
    ext = sis315_render_proc(name);   /* round 12: the vendor's extensions Mesa 6.5.3 lacks */
    return ext ? ext : (void *)_glapi_get_proc_address(name);
}
int cm_share(struct cm_context *d, struct cm_context *s)
{ return d && s && d->driver == s->driver && d->driver->share(d->private, s->private); }
void cm_error(unsigned error)
{
    GET_CURRENT_CONTEXT(ctx);
    if (ctx) _mesa_error(ctx, error, "CiukiOS device control");
}
void cm_get_cost(struct cm_context *c, struct cm_cost *out) { if (c && out) c->driver->cost(c->private, out); }
