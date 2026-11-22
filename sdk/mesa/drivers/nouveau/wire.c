/* SPDX-License-Identifier: MIT
 * fx-mesanv: one copied control record per libdrm request (wire.h).
 * fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): in a 32-bit
 * address space every request is a CIUKI_DRM_CONTROL_REF naming Mesa's own
 * memory (ciuki_drm_ioctl_ref): the record as the argument (Linux
 * drm_ioctl copies it once and copies an _IOWR record back), the BO bytes
 * as the data range; GEM_PUSHBUF keeps libdrm's user pointers, which the
 * kernel's original nouveau_gem_ioctl_pushbuf copies itself (u_memcpya) and
 * writes the presumed offsets back to (DRM_COPY_TO_USER). A 64-bit host
 * model cannot name its memory in 32-bit fields and sends the flattened
 * CONTROL record (wire.h), as before. */
#include "driver.h"
#include "wire.h"
#include <string.h>
#if UINTPTR_MAX<=0xffffffffu
#define CM_NOUVEAU_REF 1
#else
#define CM_NOUVEAU_REF 0
#endif
#if !CM_NOUVEAU_REF
/* The flattened GEM_PUSHBUF record: header, buffers, push, relocs. */
static int flat_pushbuf(void *opaque,cm_exchange exchange,struct ciuki_w32_render3d_args *a,struct cm_nouveau_wire *w)
{
    struct drm_nouveau_gem_pushbuf *req=(void *)(w+1);
    if(w->bytes!=sizeof(*req)) return -22;
    struct drm_nouveau_gem_pushbuf_bo *buffers=(void *)(uintptr_t)req->buffers;
    const void *push=(const void *)(uintptr_t)req->push,*relocs=(const void *)(uintptr_t)req->relocs;
    size_t nb=req->nr_buffers*sizeof(*buffers),np=req->nr_push*sizeof(struct drm_nouveau_gem_pushbuf_push),
        nr=req->nr_relocs*sizeof(struct drm_nouveau_gem_pushbuf_reloc);
    size_t total=sizeof(*w)+sizeof(*req)+nb+np+nr;
    if(total>CM_NOUVEAU_WIRE_LIMIT) return -22;
    unsigned char *flat=cm_device_staging(opaque,total); if(!flat) return -12;
    struct cm_nouveau_wire *h=(void *)flat; struct drm_nouveau_gem_pushbuf *copy=(void *)(h+1);
    *h=*w; h->bytes=(uint32_t)(total-sizeof(*w)); *copy=*req; copy->buffers=copy->relocs=copy->push=0;
    unsigned char *at=(unsigned char *)(copy+1);
    if(nb) memcpy(at,buffers,nb);
    if(np) memcpy(at+nb,push,np);
    if(nr) memcpy(at+nb+np,relocs,nr);
    a->bytes=(uint32_t)total;
    int e=exchange(opaque,a,flat);
    if(!e) {
        req->suffix0=copy->suffix0;req->suffix1=copy->suffix1;
        req->vram_available=copy->vram_available;req->gart_available=copy->gart_available;
        if(nb) memcpy(buffers,at,nb);
    }
    return e;
}
#endif
int cm_nouveau_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes)
{
    if(!data || bytes!=sizeof(struct cm_nouveau_request)) return -22;
    const struct cm_nouveau_request *r=data;
    struct cm_nouveau_wire *w=r->record;
    if(!w || w->version!=CM_NOUVEAU_WIRE_VERSION || w->command!=command || sizeof(*w)+(size_t)w->bytes>CM_NOUVEAU_WIRE_LIMIT ||
       (r->data_bytes && !r->data) || r->data_bytes>CM_NOUVEAU_RANGE_BYTES ||
       (r->data_bytes && command!=CM_NOUVEAU_BO_WRITE && command!=CM_NOUVEAU_BO_READ)) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=command};
#if CM_NOUVEAU_REF
    struct ciuki_drm_ioctl_ref ref={(uint32_t)(uintptr_t)w,(uint32_t)(sizeof(*w)+w->bytes),(uint32_t)(uintptr_t)r->data,r->data_bytes};
    a.kind=CIUKI_DRM_CONTROL_REF;a.bytes=sizeof(ref);
    return exchange(opaque,&a,&ref);
#else
    if(command==DRM_NOUVEAU_GEM_PUSHBUF) return flat_pushbuf(opaque,exchange,&a,w);
    if(!r->data_bytes) { a.bytes=(uint32_t)(sizeof(*w)+w->bytes);return exchange(opaque,&a,w); }
    /* BO_WRITE/BO_READ: the range, then the bytes, in one record. */
    size_t total=sizeof(*w)+w->bytes+r->data_bytes;
    unsigned char *flat=cm_device_staging(opaque,total); if(!flat) return -12;
    struct cm_nouveau_wire *h=(void *)flat;
    *h=*w; h->bytes=(uint32_t)(total-sizeof(*w)); memcpy(h+1,w+1,w->bytes);
    unsigned char *payload=flat+sizeof(*w)+w->bytes;
    if(command==CM_NOUVEAU_BO_WRITE) memcpy(payload,r->data,r->data_bytes); else memset(payload,0,r->data_bytes);
    a.bytes=(uint32_t)total;
    int e=exchange(opaque,&a,flat);
    if(!e && command==CM_NOUVEAU_BO_READ) memcpy(r->data,payload,r->data_bytes);
    return e;
#endif
}
