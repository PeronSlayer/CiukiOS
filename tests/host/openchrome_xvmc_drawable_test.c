/* Original drawable/hash lifetime, including first-use scatter allocation.
 * Include the actual private unit; no server or device algorithm is mocked.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "via_xvmc_drawable.c"
#undef malloc
#undef calloc
#undef free
RegDataRec miBrokenData,miEmptyData;
static unsigned allocated,live_allocations,allocation_cut,ready_calls,refuse_ready;
void *xddx_alloc(unsigned long bytes,int zero)
{
    if(++allocated==allocation_cut)return NULL;
    void *p=zero?calloc(1,bytes):malloc(bytes);
    if(p)live_allocations++;
    return p;
}
void *xddx_malloc(size_t bytes){return xddx_alloc(bytes,0);}
void *xddx_calloc(size_t count,size_t bytes){return xddx_alloc(count*bytes,1);}
void xddx_free(void *p){if(p){assert(live_allocations);live_allocations--;free(p);}}
void *drmMalloc(int bytes){return xddx_alloc(bytes,1);}
void drmFree(void *p){xddx_free(p);}
static bool ready(void *ctx){(void)ctx;return ++ready_calls!=refuse_ready;}
int main(int argc,char **argv)
{
    allocation_cut=argc>1?(unsigned)strtoul(argv[1],NULL,10):0;
    ScreenRec screen={.myNum=0};
    PixmapRec pixmap={.drawable={.pScreen=&screen,.width=100,.height=100}};
    BoxRec box={0,0,50,50};RegionRec region={.extents=box};
    struct chrome_xvmc_drawables *cache=NULL;
    Bool touched=0x1234;
    int error=chrome_xvmc_drawable(&cache,&pixmap,&region,ready,NULL,&touched);
    /* Review r1 finding 6: the recipe first measures the first snapshot's
     * allocations (cut 0, "count"), then cuts each of them, passing the
     * count; every cut must be hit inside that snapshot. A hit cut fails the
     * snapshot without touching anything, except the first-use scatter state
     * (drmRandomCreate in HashHash): its failure is a miss on the table that
     * cannot yet hold an entry, and the insert's HashHash allocates it again,
     * so that snapshot succeeds with exactly one more allocation. */
    unsigned first=allocated;
    if(argc>2 && !strcmp(argv[2],"count"))printf("allocations=%u\n",first);
    if(allocation_cut) {
        unsigned measured=argc>2?(unsigned)strtoul(argv[2],NULL,10):0;
        assert(measured && allocation_cut<=measured && allocation_cut<=first);
        if(error)assert(touched==0x1234);
        else assert(touched && first==measured+1);
        printf("cut=%u result=%s\n",allocation_cut,error?"refused":"retried");
    } else assert(!error && touched);
    allocation_cut=0;
    /* Each fresh snapshot replaces owned arrays; cache nodes survive. */
    for(unsigned i=0;i<12;i++){
        region.extents.x1=i;
        assert(!chrome_xvmc_drawable(&cache,&pixmap,&region,ready,NULL,&touched) && touched);
    }
    unsigned long key=0;void *value=NULL;
    assert(NXD_drmHashFirst(cache->hash,&key,&value)==1);
    NXD_drawableInfo *info=value;
    assert(info->index==0 && info->numClipFront==1 && info->clipFront[0].x1==11);
    unsigned held=live_allocations;
    touched=0x1234;refuse_ready=ready_calls+2;
    assert(chrome_xvmc_drawable(&cache,&pixmap,&region,ready,NULL,&touched) && touched==0x1234 && live_allocations==held);
    refuse_ready=0;
    info->index=SAREA_MAX_DRAWABLES;touched=0x1234;
    assert(chrome_xvmc_drawable(&cache,&pixmap,&region,ready,NULL,&touched) && touched==0x1234);
    info->index=0;
    assert(!chrome_xvmc_drawable(&cache,&pixmap,&region,ready,NULL,&touched));
    region.data=&miEmptyData;
    assert(!chrome_xvmc_drawable(&cache,&pixmap,&region,ready,NULL,&touched) && touched);
    assert(info->numClipFront==0 && info->clipFront);
    chrome_xvmc_drawables_destroy(cache);
    /* Check both bucket boundaries and a last-bucket collision. Payloads
     * must be visited once before their owning clip records can retire. */
    void *hash=NXD_drmHashCreate();int payload[3]={7,8,9};
    assert(hash && !NXD_drmHashInsert(hash,0,&payload[0]));
    unsigned long last=1;
    for(unsigned i=1;i<3;i++){
        while(last<1000000 && HashHash(last)!=HASH_SIZE-1)last++;
        assert(last<1000000 && !NXD_drmHashInsert(hash,last++,&payload[i]));
    }
    unsigned seen=0,visits=0;
    int found=NXD_drmHashFirst(hash,&key,&value);
    assert(found==1 && key==0 && value==&payload[0]);
    do{
        unsigned i=0;while(i<3 && value!=&payload[i])i++;
        assert(i<3 && !(seen&(1u<<i)));
        seen|=1u<<i;visits++;
        found=NXD_drmHashNext(hash,&key,&value);
    }while(found==1);
    assert(!found && visits==3 && seen==7);
    NXD_drmHashDestroy(hash);
    assert(!live_allocations);
    puts("Original drawable/hash: fresh stamp/clip replacement, first-use scatter/hash/clip allocation cuts, invalid index, late authority refusal, first/last bucket collisions and balanced owned arrays PASS");
}
