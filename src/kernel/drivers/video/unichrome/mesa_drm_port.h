/* SPDX-License-Identifier: MIT; Linux types for the private VIA port. */
#ifndef CIUKI_UC_MESA_PORT_H
#define CIUKI_UC_MESA_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
#define __user
#define DRM_IO(n) (n)
#define DRM_IOW(n,t) (n)
#define DRM_IOWR(n,t) (n)
#define DRM_COMMAND_BASE 0x40
#define EINVAL 22
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define ENOSPC 28
#define EOPNOTSUPP 95
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#endif
#define DRM_DEBUG(...) ((void)0)
#define DRM_ERROR(...) ((void)0)
#define GFP_KERNEL 0
#define mutex_lock(p) ((void)(p))
#define mutex_unlock(p) ((void)(p))
typedef uint32_t __u32;
struct drm_wait_vblank_reply { unsigned type,sequence; long tval_sec,tval_usec; };
struct drm_clip_rect { uint16_t x1,y1,x2,y2; };
typedef struct { unsigned long offset,size; void *handle; } drm_local_map_t;
struct list_head { struct list_head *next,*prev; };
static inline void uc_list_init(struct list_head *p) { p->next=p->prev=p; }
static inline void list_add(struct list_head *p,struct list_head *h) {
    p->next=h->next;p->prev=h;h->next->prev=p;h->next=p;
}
static inline void list_del(struct list_head *p) { p->prev->next=p->next;p->next->prev=p->prev; }
struct drm_mm;
struct drm_mm_node { uint32_t start,size; struct drm_mm_node *next; struct drm_mm *mm; };
struct drm_mm { uint32_t size; struct drm_mm_node *first; };
struct uc_idr_entry { struct uc_idr_entry *next; uint32_t key; void *value; };
struct idr { struct uc_idr_entry *first; };
struct drm_device { void *dev_private; struct uc_mesa_drm *port; int struct_mutex; };
struct drm_file { void *driver_priv; };
void *uc_port_alloc(struct drm_device *,size_t);
void uc_port_free(struct drm_device *,void *);
/* fx-q3cpu round 5: copy_from_user. Inside uc_mesa_wire_ref (CONTROL_REF
 * in the calling thread) the source is the caller's memory and is read
 * through the transport's copy_from_user, once, into upstream's pci_buf
 * (via_dispatch_pci_cmdbuffer); otherwise the copied record. Nonzero: the
 * bytes not copied, as arch/x86 usercopy. */
unsigned long uc_port_copy_from_user(struct drm_device *,void *,const void *,unsigned long);
#define copy_from_user(d,s,n) uc_port_copy_from_user(dev,(d),(s),(n))
#define kzalloc(n,f) uc_port_alloc(dev,n)
#define kfree(p) uc_port_free(dev,p)
static inline void drm_mm_init(struct drm_mm *m,unsigned start,unsigned size) { (void)start;m->size=size;m->first=NULL; }
static inline int drm_mm_insert_node(struct drm_mm *m,struct drm_mm_node *n,unsigned size) {
    if(!size) return -EINVAL;
    /* drm_mm_insert_node's best-fit policy; the small private heap needs
     * only this uncoloured, 16-byte-unit interface, not Linux's trees. */
    uint32_t at=0,best_size=UINT32_MAX,first=0;
    struct drm_mm_node **p=&m->first,**best=NULL;
    for(;;) {
        uint32_t end=*p?(*p)->start:m->size,hole=end-at;
        if(hole>=size && hole<best_size) { best=p;first=at;best_size=hole; }
        if(!*p) break;
        at=(*p)->start+(*p)->size;p=&(*p)->next;
    }
    if(!best) return -ENOSPC;
    n->start=first;n->size=size;n->next=*best;n->mm=m;*best=n;return 0;
}
static inline void drm_mm_remove_node(struct drm_mm_node *n) {
    struct drm_mm_node **p=&n->mm->first;while(*p && *p!=n) p=&(*p)->next;
    if(*p) *p=n->next;
}
/* Linux IDR semantics for this serialized client: sorted, reusable positive
 * keys. Metadata is charged to the existing service allocator, with no new
 * texture-count ceiling or uncharged fixed-size kernel table. */
static inline int uc_idr_alloc(struct drm_device *dev,struct idr *i,void *v,unsigned first) {
    unsigned key=first;struct uc_idr_entry **p=&i->first;
    while(*p) {
        if(key<(*p)->key) break;
        if(key==(*p)->key) key++;
        p=&(*p)->next;
    }
    if(!key || key>0x7fffffffu) return -ENOSPC;
    struct uc_idr_entry *n=uc_port_alloc(dev,sizeof(*n));if(!n) return -ENOMEM;
    *n=(struct uc_idr_entry){*p,key,v};*p=n;return (int)key;
}
static inline void *idr_find(struct idr *i,unsigned long key) {
    for(struct uc_idr_entry *p=i->first;p;p=p->next) if(p->key==key) return p->value;
    return NULL;
}
static inline void uc_idr_remove(struct drm_device *dev,struct idr *i,unsigned long key) {
    struct uc_idr_entry **p=&i->first;while(*p && (*p)->key!=key) p=&(*p)->next;
    if(*p) { struct uc_idr_entry *n=*p;*p=n->next;uc_port_free(dev,n); }
}
#define idr_alloc(i,v,first,end,flags) uc_idr_alloc(dev,i,v,first)
#define idr_remove(i,key) uc_idr_remove(dev,i,key)
#include "../../../../../third_party/linux-dri1-drm/via/via_drm.h"
#endif
