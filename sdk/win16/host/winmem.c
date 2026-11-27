/* Authored from Microsoft Windows SDK Reference vol. 2 Appendix E.
 * Selectors stay stable; reserve maximum, commit current; aliases follow
 * resizes transactionally. API errors 2/3/4/5 preserve the SDK convention.
 * SPDX-License-Identifier: MIT */
#include "winmem.h"
#include <w32/base.h>
typedef void *(W32API *virtual_alloc)(void *,uint32_t,uint32_t,uint32_t);
typedef int (W32API *virtual_free)(void *,uint32_t,uint32_t);
static uint32_t descriptor(struct w16_winmem *w,uint16_t selector,uint32_t base,uint32_t bytes,int code,int big) {
    uint32_t low,high;w16_desc_build(base,bytes?bytes:1,code?11:3,bytes!=0,&low,&high);
    if(big)high|=0x400000u;
    return w16_sel_descriptor_set(w->selectors,selector,low,high);
}
static int object(struct w16_winmem *w,uint16_t selector) {
    for(unsigned i=0;i<W16_LDT_CAPACITY;i++)if(w->objects[i].selector==selector && selector)return (int)i;
    return -1;
}
static uint32_t aliases(struct w16_winmem *w,unsigned index,uint32_t size) {
    uint16_t selector=w->objects[index].selector;uint32_t base=w->objects[index].base;
    uint32_t error=descriptor(w,selector,base,size,0,1);if(error)return error;
    for(unsigned i=0;i<W16_LDT_CAPACITY;i++)if(w->aliases[i].selector && w->aliases[i].owner==selector) {
        uint32_t offset=w->aliases[i].offset,bytes=offset<size?size-offset:0;
        if(!w->aliases[i].code && bytes>w->aliases[i].bytes)bytes=w->aliases[i].bytes;
        error=descriptor(w,w->aliases[i].selector,base+offset,bytes,w->aliases[i].code,w->aliases[i].code);
        if(error)return error;
    }
    return 0;
}
uint32_t w16_winmem_call(struct w16_winmem *w,unsigned op,const uint32_t *a,uint32_t *result) {
    *result=0;if(op==W16_MEM_VERSION){*result=0x100;return 0;}
    unsigned flag_index=op==W16_MEM_ALLOC?2:op==W16_MEM_REALLOC?2:op==W16_MEM_POINTER?3:
        op==W16_MEM_POINTER_FREE || op==W16_MEM_CODE_FREE?2:op==W16_MEM_CODE?1:1;
    if(a[flag_index])return 2;
    virtual_alloc allocate=(virtual_alloc)w->resolve(w->cookie,"kernel32.dll","VirtualAlloc");
    virtual_free release=(virtual_free)w->resolve(w->cookie,"kernel32.dll","VirtualFree");
    if(!allocate || !release)return 1;
    if(op==W16_MEM_ALLOC) {
        uint32_t size=a[0],maximum=a[1];
        if(!size || size>maximum || maximum>0x4000000u)return 3;
        unsigned slot;for(slot=0;slot<W16_LDT_CAPACITY;slot++)if(!w->objects[slot].selector)break;
        if(slot==W16_LDT_CAPACITY)return 4;
        uint16_t selector;uint32_t error=w16_sel_alloc_array(w->selectors,1,0,&selector);if(error)return 4;
        void *base=allocate(0,w16_pages(maximum),0x2000,0x40);
        if(!base){w16_sel_free(w->selectors,selector);return 5;}
        if(!allocate(base,w16_pages(size),0x1000,0x40)) {release(base,0,0x8000);w16_sel_free(w->selectors,selector);return 5;}
        error=descriptor(w,selector,(uint32_t)(uintptr_t)base,size,0,1);
        if(error){release(base,0,0x8000);w16_sel_free(w->selectors,selector);return 4;}
        w->objects[slot].base=(uint32_t)(uintptr_t)base;w->objects[slot].size=size;
        w->objects[slot].maximum=maximum;w->objects[slot].selector=selector;*result=selector;return 0;
    }
    int index=object(w,(uint16_t)a[0]);if(index<0)return 3;
    uint16_t owner=w->objects[index].selector;
    if(op==W16_MEM_FREE) {
        /* Hold indices across the fallible VM release. If it fails, all
         * descriptors are restored over the still-live reservation. */
        if(aliases(w,(unsigned)index,0)) {
            (void)aliases(w,(unsigned)index,w->objects[index].size);return 4;
        }
        if(!release((void *)(uintptr_t)w->objects[index].base,0,0x8000)) {
            (void)aliases(w,(unsigned)index,w->objects[index].size);return 5;
        }
        for(unsigned i=0;i<W16_LDT_CAPACITY;i++)if(w->aliases[i].selector && w->aliases[i].owner==owner) {
            if(w16_sel_free(w->selectors,w->aliases[i].selector))return 3;
            w16_zero(&w->aliases[i],sizeof(w->aliases[i]));
        }
        if(w16_sel_free(w->selectors,owner))return 3;
        w16_zero(&w->objects[index],sizeof(w->objects[index]));return 0;
    }
    if(op==W16_MEM_REALLOC) {
        uint32_t before=w->objects[index].size,size=a[1],base=w->objects[index].base;
        if(!size || size>w->objects[index].maximum)return 3;
        uint32_t old_pages=w16_pages(before),new_pages=w16_pages(size);
        if(new_pages>old_pages && !allocate((void *)(uintptr_t)(base+old_pages),new_pages-old_pages,0x1000,0x40))return 5;
        uint32_t error=aliases(w,(unsigned)index,size);
        if(error) {
            (void)aliases(w,(unsigned)index,before);
            if(new_pages>old_pages)release((void *)(uintptr_t)(base+old_pages),new_pages-old_pages,0x4000);
            return 4;
        }
        if(new_pages<old_pages && !release((void *)(uintptr_t)(base+new_pages),old_pages-new_pages,0x4000)) {
            (void)aliases(w,(unsigned)index,before);return 5;
        }
        w->objects[index].size=size;return 0;
    }
    if(op==W16_MEM_POINTER || op==W16_MEM_CODE) {
        uint32_t offset=op==W16_MEM_CODE?0:a[1],bytes=op==W16_MEM_CODE?w->objects[index].size:a[2];
        if(!bytes || (op==W16_MEM_POINTER && bytes>65536) || offset>w->objects[index].size || bytes>w->objects[index].size-offset)return 3;
        unsigned slot;for(slot=0;slot<W16_LDT_CAPACITY;slot++)if(!w->aliases[slot].selector)break;
        if(slot==W16_LDT_CAPACITY)return 4;
        uint16_t selector;uint32_t error=w16_sel_alloc_array(w->selectors,1,0,&selector);if(error)return 4;
        error=descriptor(w,selector,w->objects[index].base+offset,bytes,op==W16_MEM_CODE,op==W16_MEM_CODE);
        if(error){w16_sel_free(w->selectors,selector);return 4;}
        w->aliases[slot].selector=selector;w->aliases[slot].owner=owner;
        w->aliases[slot].offset=offset;w->aliases[slot].bytes=bytes;w->aliases[slot].code=op==W16_MEM_CODE;
        *result=op==W16_MEM_CODE?selector:w16_far(selector,0);return 0;
    }
    if(op==W16_MEM_POINTER_FREE || op==W16_MEM_CODE_FREE) {
        uint16_t selector=op==W16_MEM_POINTER_FREE?(uint16_t)(a[1]>>16):(uint16_t)a[1];
        if(op==W16_MEM_POINTER_FREE && (a[1]&65535))return 3;
        for(unsigned i=0;i<W16_LDT_CAPACITY;i++)if(w->aliases[i].selector==selector && w->aliases[i].owner==owner &&
            w->aliases[i].code==(op==W16_MEM_CODE_FREE)) {
            if(w16_sel_free(w->selectors,selector))return 3;w16_zero(&w->aliases[i],sizeof(w->aliases[i]));return 0;
        }
    }
    return 3;
}
void w16_winmem_destroy(struct w16_winmem *w) {
    for(unsigned i=0;i<W16_LDT_CAPACITY;i++)if(w->objects[i].selector) {
        uint32_t a[]={w->objects[i].selector,0},result;
        (void)w16_winmem_call(w,W16_MEM_FREE,a,&result);
    }
}
