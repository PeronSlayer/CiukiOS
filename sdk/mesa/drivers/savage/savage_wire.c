/* SPDX-License-Identifier: MIT
 * Family-specific encoding of the Linux Savage UAPI.
 * fx-q3cpu round 3 (lead decision 2026-11-21 18:30 item 2): on CiukiOS (a
 * 32-bit address space) every Savage command is a CIUKI_DRM_CONTROL_REF.
 * A command buffer passes the ioctl's own argument, the addresses and
 * lengths of Mesa's command words, used client vertices and clip boxes
 * (drm_savage_cmdbuf_t), and the kernel copies each range once in the
 * calling thread, as Linux savage_bci_cmdbuf does (copy_from_user). A
 * 64-bit host model cannot name its buffers in the record's 32-bit
 * addresses and keeps the pointer-free CONTROL record (header, then the
 * copied ranges), which the kernel still accepts. */
#include "driver.h"
#include "savage_drm.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if UINTPTR_MAX<=0xffffffffu
#define CM_SAVAGE_KIND CIUKI_DRM_CONTROL_REF
#else
#define CM_SAVAGE_KIND CIUKI_DRM_CONTROL
#endif
/* Hardware tags always have a nonzero low word (mesa_drm.c EVENT_WAIT).
 * Discarded work is already complete: its reserved virtual tag survives a
 * resume between EMIT and WAIT and is never submitted to the kernel. All
 * such fences may share a tag because none has outstanding hardware work. */
#define CM_SAVAGE_COMPLETED_EVENT 0x10000u
/* fx-q3cpu2 round 2: vertex bytes the command buffers named and, of them,
 * the skipped prefixes (diagnostics and host tests; WGL serializes entry). */
unsigned long long cm_savage_vertex_named,cm_savage_vertex_skipped;
int cm_savage_wire_control(void *opaque,cm_exchange exchange,unsigned command,void *data,size_t bytes) {
    struct ciuki_w32_render3d_args a={.kind=CM_SAVAGE_KIND,.resource=command};
    if(command==DRM_SAVAGE_BCI_CMDBUF) {
        if(bytes!=sizeof(drm_savage_cmdbuf_t)) return -22;
        const drm_savage_cmdbuf_t *b=data;
        uint64_t size=sizeof(struct ciuki_drm_cmdbuf)+(uint64_t)b->size*8+b->vb_size+(uint64_t)b->nbox*8;
        /* fx-q3cpu2 round 2: this port has no DMA buffers; in the glue's own
         * copy of the argument (savage.c savage_command) dma_idx carries
         * the skipped vertex prefix in bytes, the CONTROL_REF's format
         * (abi.h). The inline record of a 64-bit host model carries the
         * whole range, with the skipped prefix replaced by quiet NaNs: the
         * kernel's vertex check refuses a non-finite position, so on the
         * host model every draw that named a skipped vertex would be
         * refused, and every host test that draws through Mesa proves the
         * prefix exact. */
        if(size>327680 || (b->dma_idx&3) || (unsigned)b->dma_idx>b->vb_size || b->discard) return -22;
#if UINTPTR_MAX<=0xffffffffu
        a.format=(unsigned)b->dma_idx;
#endif
        cm_savage_vertex_named+=b->vb_size; cm_savage_vertex_skipped+=(unsigned)b->dma_idx;
#if UINTPTR_MAX<=0xffffffffu
        struct ciuki_drm_cmdbuf_ref r={(uint32_t)(uintptr_t)b->cmd_addr,b->size*8,(uint32_t)(uintptr_t)b->vb_addr,
            b->vb_size,b->vb_stride,(uint32_t)(uintptr_t)b->box_addr,b->nbox};
        a.bytes=sizeof(r); return exchange(opaque,&a,&r);
#else
        unsigned char *buffer=cm_device_staging(opaque,(size_t)size); if(!buffer) return -12;
        struct ciuki_drm_cmdbuf header={b->size*8,b->vb_size,b->vb_stride,b->nbox};
        memcpy(buffer,&header,sizeof(header));
        unsigned at=sizeof(header);
        if(b->size) memcpy(buffer+at,b->cmd_addr,b->size*8); at+=b->size*8;
        if(b->vb_size) memcpy(buffer+at,b->vb_addr,b->vb_size);
        for(unsigned i=0;i+4u<=(unsigned)b->dma_idx;i+=4) memcpy(buffer+at+i,&(uint32_t){0x7fc00000u},4);
        at+=b->vb_size;
        if(b->nbox) memcpy(buffer+at,b->box_addr,b->nbox*8);
        a.bytes=(unsigned)size; return exchange(opaque,&a,buffer);
#endif
    }
    if(command==DRM_SAVAGE_BCI_EVENT_EMIT || command==DRM_SAVAGE_BCI_EVENT_WAIT) {
        if(bytes!=sizeof(drm_savage_event_emit_t)) return -22;
        drm_savage_event_emit_t *event=data;
        if(command==DRM_SAVAGE_BCI_EVENT_WAIT && event->count==CM_SAVAGE_COMPLETED_EVENT) return 0;
        a.sequence_lo=command==DRM_SAVAGE_BCI_EVENT_EMIT ? 0 : event->count; a.format=event->flags;
        int e=exchange(opaque,&a,NULL);
        if(!e) event->count=command==DRM_SAVAGE_BCI_EVENT_EMIT && !a.sequence_lo ?
            CM_SAVAGE_COMPLETED_EVENT : a.sequence_lo;
        return e;
    }
    if(command==DRM_SAVAGE_BCI_INIT) {
        if(bytes!=sizeof(drm_savage_init_t)) return -22;
        a.format=((drm_savage_init_t *)data)->func;
        return exchange(opaque,&a,NULL);
    }
    return -22;
}
