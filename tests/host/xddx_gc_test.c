/* Independent clipping/lifetime/fault oracles for native scratch GCs.
 * SPDX-License-Identifier: MIT */
#include "xddx_gc.h"
#include "intel_ddx_model.h"
#include <limits.h>

static struct model chip;
static int key;
static unsigned initialized, deleted;
static void private_init(CallbackListPtr *list, pointer ctx, pointer data)
{
    (void)list; (void)ctx;
    PrivateCallbackRec *r = data;
    assert(r->key == &key && r->value && *r->value);
    *(unsigned *)*r->value = 0x12345678;
    initialized++;
}
static void private_delete(CallbackListPtr *list, pointer ctx, pointer data)
{
    (void)list; (void)ctx;
    PrivateCallbackRec *r = data;
    assert(r->key == &key && *(unsigned *)*r->value == 0x12345678);
    deleted++;
}
static int stopped(void *ctx)
{
    struct model *m=ctx;
    if (m->hang) return -16;
    run_ring(m);
    return 0;
}
static struct xddx *open_port(void)
{
    init(&chip);
    static struct xddx_services sv;
    sv = services(&chip); sv.gpu_quiesce = stopped;
    struct xddx_pci pci = {.vendor=0x8086,.device=0x7121,.bar0=FB_PHYS,
        .bar={FB_PHYS,REG_PHYS},.bar_bytes={APERTURE,REGS}};
    struct xddx *p = NULL;
    assert(!intel_ddx_open(&pci,&sv,NULL,0,&p));
    assert(!intel_ddx_enter(p,&(struct xddx_layout){16,16,640},
                           &(struct xddx_mode){640,480,60}));
    return p;
}
static void finish(struct xddx *p)
{
    assert(!intel_ddx_destroy(p));
    assert(!key && initialized == deleted);
    fini(&chip);
}
static bool in_rects(const xRectangle *r, int count, int x, int y)
{
    for (int i=0; i<count; i++)
        if (x>=r[i].x && x<(int)r[i].x+r[i].width &&
            y>=r[i].y && y<(int)r[i].y+r[i].height) return true;
    return false;
}
static void pixels(void)
{
    struct xddx *p = open_port();
    ScreenPtr s = &p->current->screen;
    GCPtr gc = xddx_gc_create(s,16), copy = xddx_gc_create(s,16);
    assert(gc && copy && !gc->ops && !gc->funcs);
    _Alignas(4) uint16_t bytes[24*12];
    PixmapRec dst = {.drawable={.type=DRAWABLE_PIXMAP,.pScreen=s,
        .depth=16,.bitsPerPixel=16,.width=21,.height=12},
        .devKind=48,.devPrivate.ptr=bytes};
    const xRectangle rs[]={{-8,-4,12,9},{7,1,5,4},{1,8,10,3}};
    RegionPtr original = RECTS_TO_REGION(s,3,(xRectangle *)rs,CT_UNSORTED);
    assert(original && !REGION_NAR(original));
    RegionRec saved; REGION_NULL(s,&saved); assert(REGION_COPY(s,&saved,original));
    assert(!xddx_gc_set_clip(gc,original));
    assert(gc->clientClip != original);
    const int origins[][2]={{0,0},{3,-2},{-4,7},{32767,-32768},{-32768,32767}};
    const xRectangle all={0,0,21,12};
    gc->fgPixel=0x47a3;
    for (unsigned n=0;n<sizeof(origins)/sizeof(origins[0]);n++) {
        gc->clipOrg=(DDXPointRec){origins[n][0],origins[n][1]};
        memset(bytes,0x65,sizeof(bytes));
        assert(!xddx_gc_fill_rects(&dst,gc,1,&all));
        for (int y=0;y<12;y++) for (int x=0;x<24;x++) {
            bool inside=x<21 && in_rects(rs,3,x-origins[n][0],y-origins[n][1]);
            assert(bytes[y*24+x] == (inside?0x47a3:0x6565));
        }
        assert(REGION_EQUAL(s,original,&saved));
        assert(REGION_EQUAL(s,(RegionPtr)gc->clientClip,&saved));
    }
    gc->clipOrg=(DDXPointRec){0,0};
    assert(!xddx_gc_copy_clip(copy,gc));
    assert(copy->clientClip != gc->clientClip && REGION_EQUAL(s,copy->clientClip,gc->clientClip));
    assert(!xddx_gc_copy_clip(gc,gc));
    assert(!xddx_gc_set_clip(gc,NULL) && gc->clientClipType==CT_NONE);
    assert(copy->clientClipType==CT_REGION && REGION_EQUAL(s,copy->clientClip,&saved));
    memset(bytes,0x65,sizeof(bytes));
    assert(!xddx_gc_fill_rects(&dst,gc,1,&all));
    for(int y=0;y<12;y++) for(int x=0;x<24;x++) assert(bytes[y*24+x]==(x<21?0x47a3:0x6565));
    /* Empty client region is not equivalent to CT_NONE. */
    assert(!xddx_gc_set_clip_rects(gc,0,NULL,CT_UNSORTED));
    memset(bytes,0x65,sizeof(bytes));
    assert(!xddx_gc_fill_rects(&dst,gc,1,&all));
    for(unsigned i=0;i<sizeof(bytes)/sizeof(bytes[0]);i++) assert(bytes[i]==0x6565);
    assert(xddx_gc_set_clip_rects(gc,-1,rs,CT_UNSORTED)==-22);
    assert(xddx_gc_set_clip_rects(gc,XDDX_GC_MAX_BATCH+1,rs,CT_UNSORTED)==-22);
    assert(xddx_gc_set_clip_rects(gc,1,NULL,CT_UNSORTED)==-22);
    assert(xddx_gc_set_clip_rects(gc,1,rs,CT_PIXMAP)==-22);
    assert(xddx_gc_set_clip_rects(gc,1,rs,CT_UNSORTED+1)==-22);
    /* Native callers can supply an incorrect protocol ordering promise.
     * Canonicalize it rather than trusting an absent VerifyRectOrder pass. */
    const xRectangle overlap[]={{5,3,9,4},{1,1,9,6},{0,0,0,0}};
    assert(!xddx_gc_set_clip_rects(gc,3,overlap,CT_YXBANDED));
    gc->alu=GXxor;
    memset(bytes,0x65,sizeof(bytes));
    assert(!xddx_gc_fill_rects(&dst,gc,1,&all));
    for(int y=0;y<12;y++) for(int x=0;x<24;x++)
        assert(bytes[y*24+x]==((x<21 && in_rects(overlap,3,x,y))?(0x6565^0x47a3):0x6565));
    assert(!xddx_gc_create(s,2) && !xddx_gc_create(NULL,16));
    GC borrowed={0}; assert(xddx_gc_set_clip(&borrowed,NULL)==-22);
    assert(xddx_gc_destroy(&borrowed)==-22);
    RegionRec broken; REGION_NULL(s,&broken); miRegionBreak(&broken);
    assert(xddx_gc_set_clip(gc,&broken)==-22);
    /* Recompute even when dimensions change without a serial update. */
    dst.drawable.width=10;
    memset(bytes,0x65,sizeof(bytes));
    assert(!xddx_gc_fill_rects(&dst,gc,1,&all));
    for(int y=0;y<12;y++) for(int x=0;x<24;x++)
        assert(bytes[y*24+x]==((x<10 && in_rects(overlap,3,x,y))?(0x6565^0x47a3):0x6565));
    dst.drawable.width=21;
    /* Changing depth/screen is checked on each preparation. */
    dst.drawable.depth=15; assert(xddx_gc_prepare(&dst,gc)==-22); dst.drawable.depth=16;
    dst.drawable.pScreen=NULL; assert(xddx_gc_prepare(&dst,gc)==-22); dst.drawable.pScreen=s;
    assert(!xddx_gc_destroy(gc));
    assert(!xddx_gc_destroy(copy));
    assert(!p->current->gcs);
    REGION_UNINIT(s,&saved); REGION_DESTROY(s,original);
    finish(p);
}
/* Every allocated path, including client/deep-copy/composite/private
 * storage, is retried with one failing allocation at a time. */
static bool scenario(struct xddx *p)
{
    ScreenPtr s=&p->current->screen;
    GCPtr gc=xddx_gc_create(s,16), other=xddx_gc_create(s,16);
    if (!gc || !other) return false;
    if (!dixRequestPrivate(&key,sizeof(unsigned)) ||
        !dixRegisterPrivateInitFunc(&key,private_init,NULL) ||
        !dixRegisterPrivateDeleteFunc(&key,private_delete,NULL) ||
        !dixLookupPrivate(&gc->devPrivates,&key)) return false;
    const xRectangle rects[]={{0,0,2,2},{6,0,2,2},{1,5,4,2}};
    if (xddx_gc_set_clip_rects(gc,3,rects,CT_UNSORTED)) return false;
    if (xddx_gc_copy_clip(other,gc)) return false;
    _Alignas(4) uint16_t bytes[8*8]; memset(bytes,0x27,sizeof(bytes));
    PixmapRec dst={.drawable={.type=DRAWABLE_PIXMAP,.pScreen=s,
        .depth=16,.bitsPerPixel=16,.width=8,.height=8},.devKind=16,.devPrivate.ptr=bytes};
    const xRectangle all={0,0,8,8};
    if (xddx_gc_fill_rects(&dst,gc,1,&all)) {
        for(unsigned i=0;i<64;i++) assert(bytes[i]==0x2727);
        return false;
    }
    for(int y=0;y<8;y++) for(int x=0;x<8;x++)
        assert(bytes[y*8+x] == (in_rects(rects,3,x,y)?0:0x2727));
    /* Replacement failure must leave the old region and composite alive. */
    pointer old=gc->clientClip; RegionPtr comp=gc->pCompositeClip;
    int error=xddx_gc_set_clip(gc,other->clientClip);
    if(error) { assert(gc->clientClip==old && gc->pCompositeClip==comp); return false; }
    comp=gc->pCompositeClip;
    error=xddx_gc_prepare(&dst,gc);
    if(error) { assert(gc->pCompositeClip==comp); return false; }
    return true; /* generation cleanup owns both GCs and all their regions */
}
static void failures(void)
{
    struct xddx *p=open_port();
    unsigned base=chip.allocations;
    assert(scenario(p));
    unsigned count=chip.allocations-base;
    finish(p);
    unsigned optional=0;
    for(unsigned ordinal=1;ordinal<=count;ordinal++) {
        p=open_port(); chip.fail_alloc=chip.allocations+ordinal;
        /* Upstream region validation can recover a failed optional shrink
         * allocation. A successful scenario still checks the exact pixels. */
        if (scenario(p)) optional++;
        assert(chip.allocations >= (unsigned)chip.fail_alloc);
        chip.fail_alloc=0;
        GCPtr retry=xddx_gc_create(&p->current->screen,16); assert(retry);
        assert(!xddx_gc_set_clip(retry,NULL));
        assert(!xddx_gc_destroy(retry));
        finish(p);
    }
    printf("xddx scratch GC: %u allocation ordinals (%u recovered), atomic failure/retry/teardown PASS\n",count,optional);
}
/* The oracle reads individual protocol bits; it does not use FB bit/region
 * helpers. Padding/guards start set so accidentally scanning them is visible. */
static bool bitmap_bit(int pattern, int x, int y)
{
    switch (pattern) {
    case 0: return false;
    case 1: return true;
    case 2: return (x % 13 < 5) != ((y / 3) % 2 != 0);
    default: return ((x + y) & 1) != 0;
    }
}
static void make_bitmap(uint32_t *bits, unsigned words, int width, int height, int pattern)
{
    memset(bits,0xff,words*(unsigned)height*4);
    for(int y=0;y<height;y++) for(int x=0;x<width;x++) {
        uint32_t bit=1u<<(x%32);
        if (!bitmap_bit(pattern,x,y)) bits[y*words+x/32] &= ~bit;
    }
}
static bool region_bit(RegionPtr r, int x, int y)
{
    BoxPtr boxes=REGION_RECTS(r);
    bool found=false;
    for(long i=0;i<REGION_NUM_RECTS(r);i++) {
        assert(boxes[i].x1 < boxes[i].x2 && boxes[i].y1 < boxes[i].y2);
        if (x>=boxes[i].x1 && x<boxes[i].x2 && y>=boxes[i].y1 && y<boxes[i].y2) {
            assert(!found); /* canonical region cannot overlap itself */
            found=true;
        }
    }
    return found;
}
static void bitmap_pixels(void)
{
    struct xddx *p=open_port(); ScreenPtr s=&p->current->screen;
    assert(s->BitmapToRegion==fbPixmapToRegion);
    GCPtr gc=xddx_gc_create(s,16); assert(gc);
    const int widths[]={1,7,31,32,33,63,64,65,129};
    const DDXPointRec origins[]={{0,0},{3,-2},{-5,4},{32767,-32768},{-32768,32767}};
    for(unsigned n=0;n<sizeof(widths)/sizeof(widths[0]);n++) {
        int w=widths[n], h=9; unsigned words=(w+31)/32+2;
        _Alignas(4) uint32_t storage[65], saved[65];
        assert(words*(unsigned)h+2<=65);
        PixmapRec mask={.drawable={.type=DRAWABLE_PIXMAP,.pScreen=s,
            .depth=1,.bitsPerPixel=1,.width=w,.height=h},.devKind=words*4,
            .devPrivate.ptr=storage+1,.refcnt=7};
        for(int pattern=0;pattern<4;pattern++) {
            memset(storage,0xa7,sizeof(storage));
            make_bitmap(storage+1,words,w,h,pattern);
            memcpy(saved,storage,sizeof(storage));
            RegionPtr r=s->BitmapToRegion(&mask); assert(r && !REGION_NAR(r));
            for(int y=-1;y<=h;y++) for(int x=-1;x<=w;x++)
                assert(region_bit(r,x,y)==(x>=0 && x<w && y>=0 && y<h && bitmap_bit(pattern,x,y)));
            if(pattern==0) assert(REGION_NIL(r));
            if(pattern==1) assert(REGION_NUM_RECTS(r)==1 && !r->data &&
                                  r->extents.x1==0 && r->extents.x2==w && r->extents.y1==0 && r->extents.y2==h);
            if(pattern==2) {
                /* Every identical run must coalesce all three equal rows. */
                BoxPtr boxes=REGION_RECTS(r);
                for(long i=0;i<REGION_NUM_RECTS(r);i++) assert(boxes[i].y2-boxes[i].y1==3);
            }
            assert(!xddx_gc_set_clip_bitmap(gc,&mask));
            assert(REGION_EQUAL(s,r,gc->clientClip));
            REGION_DESTROY(s,r);
            assert(mask.refcnt==7 && !memcmp(storage,saved,sizeof(storage)));
            /* Mutating the borrowed bitmap cannot alter the installed clip. */
            memset(storage+1,0,words*h*4);
            gc->fgPixel=0x18b3; gc->alu=GXxor;
            _Alignas(4) uint16_t pixels[140*12];
            PixmapRec dst={.drawable={.type=DRAWABLE_PIXMAP,.pScreen=s,
                .depth=16,.bitsPerPixel=16,.width=137,.height=12},
                .devKind=280,.devPrivate.ptr=pixels};
            const xRectangle all={0,0,137,12};
            for(unsigned o=0;o<sizeof(origins)/sizeof(origins[0]);o++) {
                gc->clipOrg=origins[o]; memset(pixels,0x53,sizeof(pixels));
                assert(!xddx_gc_fill_rects(&dst,gc,1,&all));
                for(int y=0;y<12;y++) for(int x=0;x<140;x++) {
                    int bx=x-origins[o].x, by=y-origins[o].y;
                    bool set=x<137 && bx>=0 && bx<w && by>=0 && by<h && bitmap_bit(pattern,bx,by);
                    assert(pixels[y*140+x]==(set?(0x5353^0x18b3):0x5353));
                }
            }
        }
        assert(!xddx_gc_set_clip_bitmap(gc,NULL) && gc->clientClipType==CT_NONE);
    }
    /* Error outputs and old GC state are preserved; no source ref consumed. */
    _Alignas(4) uint32_t bits[2]={0x5a5a5a5a,~0u};
    PixmapRec mask={.drawable={.type=DRAWABLE_PIXMAP,.pScreen=s,.depth=1,
        .bitsPerPixel=1,.width=32,.height=1},.devKind=8,.devPrivate.ptr=bits,.refcnt=3};
    assert(!xddx_gc_set_clip_bitmap(gc,&mask));
    pointer old=gc->clientClip;
    RegionPtr output=old;
    assert(xddx_fb_bitmap_region(&mask,NULL)==-22);
    PixmapRec bad=mask; bad.drawable.depth=8; bad.drawable.bitsPerPixel=8;
    assert(xddx_fb_bitmap_region(&bad,&output)==-22 && output==old);
    bad=mask; bad.devKind=3; assert(xddx_gc_set_clip_bitmap(gc,&bad)==-22);
    bad=mask; bad.drawable.width=0; assert(!fbPixmapToRegion(&bad));
    bad=mask; bad.devPrivate.ptr=(char *)bits+1; assert(xddx_gc_set_clip_bitmap(gc,&bad)==-22);
    bad=mask; bad.drawable.pScreen=NULL; assert(xddx_gc_set_clip_bitmap(gc,&bad)==-22);
    bad=mask; bad.drawable.x=1; assert(xddx_gc_set_clip_bitmap(gc,&bad)==-22);
    bad=mask; bad.devPrivate.ptr=s->GetScreenPixmap(s)->devPrivate.ptr;
    assert(xddx_gc_set_clip_bitmap(gc,&bad)==-22); /* mismatched framebuffer alias */
    GC borrowed={0}; assert(xddx_gc_set_clip_bitmap(&borrowed,&mask)==-22);
    p->fault="test fault";
    assert(xddx_gc_set_clip_bitmap(gc,&mask)==-5 && gc->clientClip==old);
    p->fault=NULL;
    chip.fail_alloc=chip.allocations+1;
    assert(xddx_fb_bitmap_region(&mask,&output)==-12 && output==old);
    chip.fail_alloc=0;
    assert(mask.refcnt==3 && bits[0]==0x5a5a5a5a && bits[1]==~0u);
    assert(gc->clientClip==old);
    finish(p);
}
static void bitmap_failures(void)
{
    /* >500 boxes exercises the converter's large-region growth policy. */
    enum { W=129,H=37,WORDS=7 };
    _Alignas(4) uint32_t bits[WORDS*H], saved[WORDS*H];
    make_bitmap(bits,WORDS,W,H,3); memcpy(saved,bits,sizeof(bits));
    unsigned count=0;
    for(unsigned ordinal=0; !ordinal || ordinal<=count; ordinal++) {
        struct xddx *p=open_port(); ScreenPtr s=&p->current->screen;
        GCPtr gc=xddx_gc_create(s,16); assert(gc);
        const xRectangle before={1,2,3,4};
        assert(!xddx_gc_set_clip_rects(gc,1,&before,CT_UNSORTED));
        assert(!xddx_gc_prepare(s->GetScreenPixmap(s),gc));
        RegionPtr old=gc->clientClip, composite=gc->pCompositeClip;
        RegionRec old_bytes=*old, comp_bytes=*composite;
        unsigned live=chip.live, base=chip.allocations;
        unsigned long changes=gc->stateChanges;
        PixmapRec mask={.drawable={.type=DRAWABLE_PIXMAP,.pScreen=s,
            .depth=1,.bitsPerPixel=1,.width=W,.height=H},.devKind=WORDS*4,
            .devPrivate.ptr=bits,.refcnt=2};
        if(ordinal) chip.fail_alloc=base+ordinal;
        int error=xddx_gc_set_clip_bitmap(gc,&mask);
        if(!ordinal) { assert(!error); count=chip.allocations-base; }
        else {
            assert(error==-12 && chip.allocations>=base+ordinal);
            assert(chip.live==live && gc->clientClip==old && gc->pCompositeClip==composite);
            assert(!memcmp(old,&old_bytes,sizeof(old_bytes)) && !memcmp(composite,&comp_bytes,sizeof(comp_bytes)));
            assert(gc->stateChanges==changes);
            chip.fail_alloc=0;
            assert(!xddx_gc_set_clip_bitmap(gc,&mask));
        }
        assert(!memcmp(bits,saved,sizeof(bits)) && mask.refcnt==2);
        for(int y=0;y<H;y++) for(int x=0;x<W;x++)
            assert(region_bit(gc->clientClip,x,y)==bitmap_bit(3,x,y));
        finish(p);
    }
    printf("xddx bitmap clips: %u allocation ordinals, atomic failure/retry/teardown PASS\n",count);
}
static void generations(void)
{
    struct xddx *p=open_port();
    for(unsigned i=0;i<3;i++) {
        ScreenPtr s=&p->current->screen;
        assert(xddx_gc_create(s,16));
        assert(!intel_ddx_close(p));
        assert(!p->screens[s->myNum].gcs);
        if(i<2) assert(!intel_ddx_enter(p,&(struct xddx_layout){16,16,640},
                                      &(struct xddx_mode){640,480,60}));
    }
    finish(p);
}
static void refused_stop(void)
{
    struct xddx *p=open_port();
    ScreenPtr s=&p->current->screen;
    GCPtr gc=xddx_gc_create(s,16); assert(gc);
    const xRectangle rects[]={{0,0,2,2},{6,0,2,2}};
    assert(!xddx_gc_set_clip_rects(gc,2,rects,CT_UNSORTED));
    assert(!xddx_gc_prepare(s->GetScreenPixmap(s),gc));
    pointer clip=gc->clientClip; RegionPtr composite=gc->pCompositeClip;
    unsigned live=chip.live;
    chip.hang=true;
    assert(intel_ddx_close(p)==-16 && intel_ddx_destroy(p)==-16);
    assert(p->current && p->current->gcs && chip.live==live);
    assert(gc->clientClip==clip && gc->pCompositeClip==composite);
    chip.hang=false;
    finish(p);
}
int main(void)
{
    pixels(); failures(); bitmap_pixels(); bitmap_failures(); generations(); refused_stop();
    puts("xddx scratch GC: clip origin/pixel/deep-copy/empty/private/generation oracles PASS");
    return 0;
}
