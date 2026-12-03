/* SPDX-License-Identifier: MIT
 * Shared static Mesa context boundary. Family adaptation is registered in
 * drivers.c; WGL and the kernel control protocol do not name chips. */
#include "driver.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "drivers/common/meta.h"
#include <stdlib.h>
#include <string.h>
struct cm_context { const struct cm_driver *driver; void *private; struct gl_context *gl; int meta_owned; };
struct cm_context *cm_create(const struct cm_display *d,struct cm_context *share) {
    if(!d) return NULL;
    cm_platform_initialize();
    const struct cm_driver *driver=NULL;
    for(unsigned i=0;cm_drivers[i];i++) if(cm_drivers[i]->id==d->driver) driver=cm_drivers[i];
    if(!driver || (share && share->driver!=driver)) return NULL;
    struct cm_context *c=calloc(1,sizeof(*c)); if(!c) return NULL;
    c->driver=driver; c->private=driver->create(d,share?share->private:NULL);
    if(!c->private) { free(c); return NULL; }
    c->gl=_mesa_get_current_context();
    if(c->gl && !c->gl->Meta) { _mesa_meta_init(c->gl);c->meta_owned=1; }
    return c;
}
void cm_destroy(struct cm_context *c) { if(c) { if(c->meta_owned) _mesa_meta_free(c->gl); c->driver->destroy(c->private); free(c); } }
int cm_make_current(struct cm_context *c) { return c?c->driver->make_current(c->private):_mesa_make_current(NULL,NULL,NULL); }
int cm_resize(struct cm_context *c,unsigned w,unsigned h) {
    return c && c->driver->resize ? c->driver->resize(c->private,w,h) : -95;
}
int cm_finish(struct cm_context *c) { return c?c->driver->finish(c->private):-22; }
int cm_swap_control(struct cm_context *c) {
    return c && c->driver->wait_swap && c->driver->swap_interval && !c->driver->swap_interval(c->private,-1);
}
int cm_set_swap_interval(struct cm_context *c,int interval) {
    if(interval<0) return -22;
    return cm_swap_control(c)?c->driver->swap_interval(c->private,interval):-95;
}
int cm_wait_swap(struct cm_context *c) {
    return cm_swap_control(c)?c->driver->wait_swap(c->private):-95;
}
int cm_swap(struct cm_context *c) { return c?c->driver->swap(c->private):-22; }
int cm_flipped(struct cm_context *c) { return c && c->driver->flipped && c->driver->flipped(c->private); }
void *cm_get_proc(const char *name) {
    /* Upstream's mangled glapi lookup expects the same prefix as its C
     * symbols, even though public WGL procedure names retain "gl". */
    if(!name || name[0]!='g' || name[1]!='l' || strlen(name)>250) return NULL;
    char mangled[256]; mangled[0]='m'; strcpy(mangled+1,name);
    return (void *)_glapi_get_proc_address(mangled);
}
void cm_get_cost(struct cm_context *c,struct cm_cost *out) { if(c) c->driver->cost(c->private,out); }

int cm_share(struct cm_context *d,struct cm_context *s) { return d && s && d->driver==s->driver && d->driver->share(d->private,s->private); }
void cm_error(unsigned error) { struct gl_context *c=_mesa_get_current_context(); if(c) _mesa_error(c,error,"CiukiOS device control"); }

#ifndef CIUKI_MESA_PE
void cm_platform_initialize(void) {} /* Native CRT already ran .init_array. */
void cm_platform_shutdown(void) {} /* Native CRT owns atexit. */
#endif
