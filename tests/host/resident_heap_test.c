/* Production resident-row planner and registry lifecycle over fake MMIO.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/drivers/video/resident_heap.h"
static struct resource resources[16];
static unsigned count, claims, quiesces, releases, quarantines, maps, revokes;
static bool wc, conflict, failed_activate, failed_release, truncated, cache_alias;
static uint8_t window[65536];
static uint32_t mapped_bytes, revoked_bytes;
const struct resource *registry_get(unsigned i) { return i<count?resources+i:NULL; }
bool registry_valid(int h,gen_t generation)
{
    return h>=0 && (unsigned)h<count && resources[h].generation==generation &&
        (resources[h].state==RS_ACTIVE || resources[h].state==RS_CLAIMED);
}
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out));out->resource_count=count;out->truncated=truncated;
    memcpy(out->resources,resources,count*sizeof(resources[0]));
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share)
{
    claims++;assert(!share && type==RES_MMIO && !(first&4095) && !(end&4095));
    if(conflict)return -EBUSY;
    for(unsigned i=0;i<count;i++)if(resources[i].state!=RS_RELEASED &&
        first<resources[i].end && resources[i].start<end)return -EBUSY;
    assert(count<16);unsigned h=count++;
    resources[h]=(struct resource){type,first,end,owner,h+100,RS_CLAIMED,false};return (int)h;
}
int registry_activate(int h,gen_t generation)
{
    assert(registry_valid(h,generation));if(failed_activate)return -EIO;
    resources[h].state=RS_ACTIVE;return 0;
}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(registry_valid(h,generation));quiesces++;
    resources[h].state=RS_QUIESCING;assert(proof(h,generation));return 0;
}
int registry_release(int h,gen_t generation)
{
    assert(resources[h].generation==generation && resources[h].state!=RS_ACTIVE);
    releases++;if(failed_release)return -EIO;resources[h].state=RS_RELEASED;return 0;
}
int registry_quarantine(int h,gen_t generation)
{
    assert(resources[h].generation==generation);resources[h].state=RS_QUARANTINED;quarantines++;return 0;
}
void *vmm_reserve_mmio(uint32_t capacity) { assert(capacity<=sizeof(window));return window; }
void vmm_release_mmio(void *at,uint32_t capacity) { assert(at==window && capacity<=sizeof(window)); }
void *vmm_alias_write_combined(void *at,uint32_t capacity,uint32_t physical,uint32_t bytes)
{
    assert(at==window && capacity>=bytes && !(physical&4095));maps++;mapped_bytes=bytes;
    return wc?window:NULL;
}
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t flags)
{ assert(!(physical&4095) && bytes && (!flags || flags==(PTE_PCD|PTE_PWT)));return !flags || cache_alias; }
void *vmm_replace_mmio(void *at,uint32_t capacity,uint32_t physical,uint32_t bytes)
{ assert(at==window && capacity>=bytes && !(physical&4095));mapped_bytes=bytes;return window; }
void framebuffer_write_drain(void) { }
void vmm_revoke_mmio(void *at,uint32_t capacity)
{ assert(at==window && capacity>=mapped_bytes);revokes++;revoked_bytes=capacity; }
static struct fb_device fb;
static void reset(struct resident_heap *h)
{
    memset(h,0,sizeof(*h));memset(resources,0,sizeof(resources));
    count=claims=quiesces=releases=quarantines=maps=revokes=0;
    wc=conflict=failed_activate=failed_release=truncated=cache_alias=false;
    fb=(struct fb_device){.phys=0x10000000,.pitch=256,.width=64,.height=16,.size=4096};
    const uint32_t bounds[][2]={{0,8192},{16384,24576},{49152,53248}};
    for(unsigned i=0;i<3;i++)resources[count++]=(struct resource){RES_MMIO,fb.phys+bounds[i][0],
        fb.phys+bounds[i][1],"reserved",i+1,RS_ACTIVE,false};
    resident_heap_init(h,&fb,65536,256,"test-resident");
}
int main(void)
{
    struct resident_heap h={0};uint32_t first,end,pitch;
    reset(&h);assert(!claims && !resident_heap_live(&h));
    end=resident_heap_rows(&h,&first);assert(first==96 && end==192 && claims==1 && resident_heap_live(&h));
    assert(h.bytes==24576 && resident_heap_band(&h,0,16,16));
    assert(resident_heap_band(&h,96,96,16) && !resident_heap_band(&h,16,1,16));
    assert(!resident_heap_band(&h,95,2,16) && !resident_heap_band(&h,191,2,16));
    assert(!resident_heap_band(&h,-1,1,16) && !resident_heap_band(&h,INT32_MAX,INT32_MAX,16));
    assert(!resident_heap_cpu(&h,&first,&end,&pitch) && maps==1 && pitch==256);
    wc=true;assert(resident_heap_cpu(&h,&first,&end,&pitch)==window && maps==2);
    assert(first==96 && end==192);unsigned oldclaims=claims;
    resident_heap_init(&h,&fb,32768,128,"bad-reinit");assert(h.end==192 && claims==oldclaims);
    assert(!resident_heap_release(&h,true) && revokes==1 && revoked_bytes==24576 && releases==1 && quiesces==1);
    assert(!resident_heap_live(&h) && h.claim<0 && !h.end);
    assert(!resident_heap_release(&h,true) && releases==1);resident_heap_destroy(&h);
    reset(&h);assert(resident_heap_rows(&h,&first));
    uint8_t rows[32];for(unsigned i=0;i<sizeof(rows);i++)rows[i]=(uint8_t)(i+11);
    struct fb_rect upload={2,(int32_t)first+2,4,2};
    assert(resident_heap_upload(&h,&upload,rows,16,2)==-EOPNOTSUPP && !revokes);
    cache_alias=true;memset(window,0,sizeof(window));
    assert(!resident_heap_upload(&h,&upload,rows,16,2) && revokes==1 && !h.mapping);
    assert(!memcmp(window+2*256+4,rows,8) && !memcmp(window+3*256+4,rows+16,8));
    assert(!window[2*256+3] && !window[2*256+12]);
    struct fb_rect whole={1,(int32_t)first+1,6,3}, clipped={2,(int32_t)first+2,3,1};
    uint8_t full[48];for(unsigned i=0;i<sizeof(full);i++)full[i]=(uint8_t)(i+101);
    memset(window,0,sizeof(window));unsigned before=revokes;
    assert(!resident_heap_write(&h,&whole,&clipped,full,16,2) && revokes==before+1 && !h.mapping);
    assert(!memcmp(window+2*256+4,full+16+2,6) && !window[2*256+3] && !window[2*256+10]);
    clipped.x=0;assert(resident_heap_write(&h,&whole,&clipped,full,16,2)==-EOPNOTSUPP && revokes==before+1);
    clipped.x=2;assert(resident_heap_write(&h,&whole,&clipped,full,8,2)==-EOPNOTSUPP && revokes==before+1);
    assert(resident_heap_write(&h,&whole,&clipped,(void *)(UINTPTR_MAX-4),16,2)==-EOPNOTSUPP);
    upload.y=(int32_t)first-1;assert(resident_heap_upload(&h,&upload,rows,16,2)==-EOPNOTSUPP);
    assert(!resident_heap_release(&h,true));
    reset(&h);truncated=true;assert(!resident_heap_rows(&h,&first) && !claims);
    reset(&h);conflict=true;assert(!resident_heap_rows(&h,&first) && h.claim<0);
    reset(&h);failed_activate=true;assert(!resident_heap_rows(&h,&first) && h.claim>=0 && quarantines==1);
    reset(&h);assert(resident_heap_rows(&h,&first));assert(resident_heap_release(&h,false)==-EIO);
    assert(h.claim>=0 && quarantines==1 && !quiesces && !releases && !resident_heap_live(&h));
    reset(&h);assert(resident_heap_rows(&h,&first));failed_release=true;
    assert(resident_heap_release(&h,true)==-EIO && h.claim>=0 && quarantines==1);
    reset(&h);resident_heap_init(&h,&fb,65536,64,"row-cap");
    assert(resident_heap_rows(&h,&first)==64 && first==32);
    assert(!resident_heap_release(&h,true));
    reset(&h);resident_heap_init(&h,&fb,UINT32_MAX,256,"overflow");
    assert(!resident_heap_rows(&h,&first) && !claims);
    assert(resident_heap_align(1280)==20480 && resident_heap_align(256)==4096);
    {
        /* fx-writeproof (class audit of fx-hlmenu4): the common rule every
         * resident-heap family relies on. A 3D owner takes the rows
         * (fbdev_render3d_prepare's resident_release), a query while its heap
         * is held answers only what is left, the 2D stop releases that
         * claim, and the next activation (another layout, the 3D heap gone)
         * plans its own rows on its own pitch: nothing from the earlier
         * answer survives. Within one activation the 3D owner's give-back
         * (prepare again, as mach64_3d_owner.c) re-plans the full extent. */
        reset(&h);
        assert(resident_heap_rows(&h,&first)==192 && first==96);
        assert(!resident_heap_release(&h,true));                     /* the 3D owner's turn */
        unsigned heap3d=count++;
        resources[heap3d]=(struct resource){RES_MMIO,fb.phys+24576,fb.phys+28672,"3d-heap",50,RS_ACTIVE,false};
        assert(resident_heap_rows(&h,&first)==192 && first==112);    /* the rest, beside the 3D heap */
        assert(!resident_heap_release(&h,true));                     /* the give-back's prepare */
        resources[heap3d].state=RS_RELEASED;
        assert(resident_heap_rows(&h,&first)==192 && first==96);     /* the whole run again */
        assert(!resident_heap_release(&h,true));                     /* a second 3D turn */
        heap3d=count++;
        resources[heap3d]=(struct resource){RES_MMIO,fb.phys+24576,fb.phys+28672,"3d-heap",51,RS_ACTIVE,false};
        assert(resident_heap_rows(&h,&first)==192 && first==112);
        assert(!resident_heap_release(&h,true));                     /* the 2D stop (a lease's mode set) */
        resources[heap3d].state=RS_RELEASED;                        /* the 3D heap gone */
        struct fb_device next=fb;next.pitch=512;next.width=128;next.height=16;next.size=8192;
        resident_heap_init(&h,&next,65536,256,"test-resident");     /* the next activation */
        assert(h.pitch==512 && h.floor==8192);
        end=resident_heap_rows(&h,&first);
        printf("TRACE fx-writeproof resident heap next activation: first=%u end=%u pitch=%u\n",first,end,h.pitch);
        assert(first==48 && end==96);                                /* [24576,49152) at 512 bytes a row */
        assert(!resident_heap_release(&h,true));
        /* A failed give-back keeps its retained claim and publishes nothing new. */
        reset(&h);assert(resident_heap_rows(&h,&first)==192);
        assert(resident_heap_release(&h,false)==-EIO && h.claim>=0);
        resident_heap_init(&h,&next,65536,256,"test-resident");
        assert(!resident_heap_rows(&h,&first) && !first && h.pitch==256);
        puts("PASS fx-writeproof resident heap: rows answered while a 3D heap was held never reach the next "
             "activation, which plans its own on its own pitch; a give-back re-plans; a failed release stays failed");
    }
    puts("resident heap: disjoint row planning, WC proof, revocation, conflicts and retained faults passed");return 0;
}
