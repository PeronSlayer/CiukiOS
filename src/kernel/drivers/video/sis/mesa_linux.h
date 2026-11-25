/* SPDX-License-Identifier: MIT
 * Private Linux platform types. The render3d service reservation (the
 * display worker's poll, or a CONTROL in the calling thread since fx-q3cpu
 * round 4) serializes this manager;
 * its range allocator covers only the authenticated client's texture pool. */
#ifndef CIUKI_SIS_LINUX_H
#define CIUKI_SIS_LINUX_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#if __STDC_HOSTED__
#include <string.h>
#include <errno.h>
#else
#include <ciuki/kernel.h>
#endif
#ifndef EIO
#define EIO 5
#endif
#define CIUKI_SIS_PORT 1
#define DRM_IOW(n,t) (n)
#define DRM_IOWR(n,t) (n)
#define DRM_COMMAND_BASE 0x40
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#endif
#define GFP_KERNEL 0
#define DRM_DEBUG(...) ((void)0)
#define DRM_DEBUG_DRIVER(...) ((void)0)
#define DRM_ERROR(...) ((void)0)
#define DRM_AUTH 0
#define DRM_MASTER 0
#define DRM_ROOT_ONLY 0
#define sis_idle ciuki_sis_linux_idle
#define sis_lastclose ciuki_sis_linux_lastclose
#define sis_reclaim_buffers_locked ciuki_sis_linux_reclaim
#define sis_ioctls ciuki_sis_linux_ioctls
#define sis_max_ioctl ciuki_sis_linux_max_ioctl
#define SIS_OBJECTS 1024
struct list_head { struct list_head *next,*prev; };
#define INIT_LIST_HEAD(h) ((h)->next=(h),(h)->prev=(h))
static inline void list_add(struct list_head *n,struct list_head *h) {
    n->next=h->next;n->prev=h;h->next->prev=n;h->next=n;
}
static inline void list_del(struct list_head *n) { n->next->prev=n->prev;n->prev->next=n->next; }
#define list_empty(h) ((h)->next==(h))
#define member(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define list_for_each_entry(e,h,m) \
    for(struct list_head *_p=(h)->next;_p!=(h) && ((e)=member(_p,__typeof__(*(e)),m),1);_p=_p->next)
#define list_for_each_entry_safe(e,n,h,m) \
    for(struct list_head *_p=(h)->next,*_next;_p!=(h) && (_next=_p->next,(e)=member(_p,__typeof__(*(e)),m),(n)=NULL,1);_p=_next)
struct drm_mm;
struct drm_mm_node { unsigned long start,size; struct drm_mm *mm; struct list_head link; };
struct drm_mm { unsigned long start,size; struct list_head nodes; };
static inline void drm_mm_init(struct drm_mm *m,unsigned long start,unsigned long size) {
    m->start=start;m->size=size;INIT_LIST_HEAD(&m->nodes);
}
static inline int drm_mm_insert_node(struct drm_mm *m,struct drm_mm_node *n,unsigned long size) {
    unsigned long at=m->start,best=m->size+1,chosen=0;
    struct list_head *place=NULL,*p=m->nodes.next;
    if(!size || size>m->size) return -ENOSPC;
    for(;;p=p->next) {
        struct drm_mm_node *x=p==&m->nodes?NULL:member(p,struct drm_mm_node,link);
        unsigned long end=x?x->start:m->start+m->size,hole=end-at;
        if(hole>=size && hole<best) { best=hole;chosen=at;place=p; }
        if(!x) break;
        at=x->start+x->size;
    }
    if(!place) return -ENOSPC;
    n->start=chosen;n->size=size;n->mm=m;
    list_add(&n->link,place->prev);return 0;
}
static inline void drm_mm_remove_node(struct drm_mm_node *n) { list_del(&n->link);n->mm=NULL; }
#define drm_mm_node_allocated(n) ((n)->mm!=NULL)
/* fx-legacydrm: Linux v6.1.100 drm_mm.c drm_mm_takedown is
 * WARN(!drm_mm_clean(mm), "Memory manager not clean during takedown.") plus
 * show_leaks; the port counts such takedowns (sis_mesa_unclean_takedowns). */
extern unsigned ciuki_sis_mm_unclean;
static inline void drm_mm_takedown(struct drm_mm *m) { if(!list_empty(&m->nodes)) ciuki_sis_mm_unclean++; }
struct idr { void *objects[SIS_OBJECTS]; unsigned keys[SIS_OBJECTS],next; };
static inline void idr_init_base(struct idr *i,int first) { memset(i,0,sizeof(*i));i->next=first; }
static inline int idr_alloc(struct idr *i,void *p,int first,int end,int flags) {
    (void)end;(void)flags;
    if(i->next<(unsigned)first) i->next=first;
    if(i->next>0x7fffffffu) return -ENOSPC;
    for(unsigned slot=0;slot<SIS_OBJECTS;slot++) if(!i->objects[slot]) {
        unsigned key=i->next++;i->objects[slot]=p;i->keys[slot]=key;return (int)key;
    }
    return -ENOSPC;
}
static inline void *idr_find(struct idr *i,unsigned long key) {
    for(unsigned slot=0;slot<SIS_OBJECTS;slot++) if(i->objects[slot] && i->keys[slot]==key) return i->objects[slot];
    return NULL;
}
static inline void idr_remove(struct idr *i,unsigned long key) { for(unsigned slot=0;slot<SIS_OBJECTS;slot++) if(i->keys[slot]==key) { i->objects[slot]=NULL;return; } }
/* lib/idr.c idr_destroy: releases the idr's own storage, never the objects. */
static inline void idr_destroy(struct idr *i) { memset(i,0,sizeof(*i)); }
struct sis_memreq { unsigned long offset,size; };
typedef struct { unsigned type; void *handle; } drm_local_map_t;
struct drm_map_list { struct list_head head; drm_local_map_t *map; };
struct drm_master { struct { void *hw_lock; } lock; };
struct drm_device { void *dev_private; struct sis_mesa *port; unsigned struct_mutex; struct list_head maplist; struct drm_master *master; };
struct drm_file { void *driver_priv; struct drm_master *master; };
struct drm_ioctl_desc { int (*func)(struct drm_device *,void *,struct drm_file *); };
#define DRM_IOCTL_DEF_DRV(n,f,flags) [DRM_##n]={f}
#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))
#define drm_legacy_idlelock_take(m) ((void)(m))
#define drm_legacy_idlelock_release(m) ((void)(m))
#define _DRM_REGISTERS 1
void *sis_port_alloc(struct drm_device *,size_t,bool);
void sis_port_free(struct drm_device *,void *);
int sis_port_idle(struct drm_device *);
#define kzalloc(n,f) sis_port_alloc(dev,(n),true)
#define kmalloc(n,f) sis_port_alloc(dev,(n),false)
#define kfree(p) sis_port_free(dev,(p))
#include "../../../../../third_party/linux-dri1-drm/sis/sis_drm.h"
#endif
