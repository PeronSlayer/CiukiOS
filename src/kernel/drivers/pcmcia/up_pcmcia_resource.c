/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the complete, unmodified Linux v6.12 drivers/pcmcia/pcmcia_resource.c
 * (third_party/linux-pcmcia-6.12, git blob e9e31c638a67), compiled under the
 * port's private Linux API (pcmcia_linux.h). No upstream line is changed;
 * the warnings below are those Linux's own build does not enable
 * (scripts/Makefile.extrawarn, Makefile: -Wno-pointer-sign,
 * -Wno-sign-compare, -Wno-unused-*). */
#define PCL_UNIT pcmcia_resource
#include "pcmcia_linux.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wgnu-variable-sized-type-not-at-end"
#include "../../../../third_party/linux-pcmcia-6.12/drivers/pcmcia/pcmcia_resource.c"
#pragma clang diagnostic pop
/* Private adapter for the standard's independently released IO reservation.
 * The upstream implementation remains static and unchanged above. */
void pcl_client_release_io(struct pcmcia_device *device)
{ pcmcia_release_io(device); }
/* Card Services must not return a reservation to the allocator unless the
 * controller accepted its disabled map. The donor release routine ignores
 * that result; keep the resource on an error, for the exact owner's retry. */
int pcl_client_release_window(struct pcmcia_device *device,struct resource *resource)
{
    struct pcmcia_socket *s=device->socket;
    unsigned w=((resource->flags&WIN_FLAGS_REQ)>>2)-1;
    if(w>=MAX_WIN) return -EINVAL;
    mutex_lock(&s->ops_mutex);
    if(!(device->_win&CLIENT_WIN_REQ(w))) { mutex_unlock(&s->ops_mutex);return -EINVAL; }
    pccard_mem_map off=s->win[w];off.flags&=~MAP_ACTIVE;
    int e=s->ops->set_mem_map(s,&off);
    if(!e) s->win[w]=off;
    mutex_unlock(&s->ops_mutex);
    return e?e:pcmcia_release_window(device,resource);
}
int pcl_client_request_window(struct pcmcia_device *device,struct resource *resource,unsigned speed)
{
    unsigned previous=device->_win;
    int e=pcmcia_request_window(device,resource,speed);
    if(e) {
        /* On set_mem_map failure upstream has already reserved _win and
         * win->res, but has not yet published the resource's window bits.
         * Recover that exact slot so release can either undo it or retain
         * a visible, retryable ownership record. No donor byte is changed. */
        unsigned added=device->_win&~previous;
        for(unsigned w=0;w<MAX_WIN;w++) if(added&CLIENT_WIN_REQ(w)) {
            resource->flags=IORESOURCE_MEM|((w+1)<<2);
            if(!pcl_client_release_window(device,resource)) resource->flags=IORESOURCE_MEM;
        }
    }
    return e;
}
