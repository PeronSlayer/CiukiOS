/* Actual MI/pixman algorithms against an independent point-set oracle.
 * SPDX-License-Identifier: MIT */
#include "xddx_regions.h"
#include "intel_ddx_model.h"
#include <limits.h>
_Static_assert(CT_UNSORTED==6 && CT_YXBANDED==18, "pinned internal GC clip ordering");
static struct model chip;
static struct xddx_services saved;
static struct xddx *open_port(void)
{
    init(&chip); saved = services(&chip);
    struct xddx_pci pci = {.vendor=0x8086, .device=0x7121,
        .bar0=FB_PHYS, .bar={FB_PHYS,REG_PHYS}, .bar_bytes={APERTURE,REGS}};
    struct xddx *p = NULL;
    assert(!intel_ddx_open(&pci, &saved, NULL, 0, &p));
    return p;
}
static void close_port(struct xddx *p)
{
    assert(!intel_ddx_destroy(p)); fini(&chip);
}
static unsigned seed = 0xc1a0;
static unsigned random_word(void) { seed = seed * 1664525u + 1013904223u; return seed; }
static void random_rects(xRectangle *rects, unsigned n)
{
    for (unsigned i=0; i<n; i++) rects[i] = (xRectangle){
        (short)((random_word() >> 16) % 32 - 16),
        (short)((random_word() >> 16) % 32 - 16),
        (unsigned short)((random_word() >> 16) % 17),
        (unsigned short)((random_word() >> 16) % 17)};
}
static bool covered(const xRectangle *rects, unsigned n, int x, int y)
{
    for (unsigned i=0; i<n; i++)
        if (x >= rects[i].x && y >= rects[i].y &&
            x < rects[i].x + rects[i].width && y < rects[i].y + rects[i].height) return true;
    return false;
}
static void compare(RegionPtr r, const xRectangle *a, unsigned na,
                    const xRectangle *b, unsigned nb, unsigned op)
{
    assert(!REGION_NAR(r) && xddx_region16_selfcheck(r));
    for (int y=-18; y<=34; y++) for (int x=-18; x<=34; x++) {
        bool aa = covered(a,na,x,y), bb = covered(b,nb,x,y);
        bool expected = op==0 ? aa : op==1 ? aa||bb : op==2 ? aa&&bb :
            op==3 ? aa&&!bb : x>=-17 && x<33 && y>=-17 && y<33 && !aa;
        assert(!!miPointInRegion(r,x,y,NULL) == expected);
    }
}
static void boolean_regions(void)
{
    struct xddx *p = open_port(); unsigned live=chip.live;
    for (unsigned i=0; i<180; i++) {
        xRectangle a[24], b[24]; random_rects(a,24); random_rects(b,24);
        RegionPtr ra=miRectsToRegion(24,a,0), rb=miRectsToRegion(24,b,0);
        RegionRec dest; REGION_NULL(NULL,&dest);
        compare(ra,a,24,b,24,0);
        assert(miUnion(&dest,ra,rb)); compare(&dest,a,24,b,24,1);
        assert(miIntersect(&dest,ra,rb)); compare(&dest,a,24,b,24,2);
        assert(miSubtract(&dest,ra,rb)); compare(&dest,a,24,b,24,3);
        BoxRec bound={-17,-17,33,33};
        assert(miInverse(&dest,ra,&bound)); compare(&dest,a,24,b,24,4);
        assert(miRegionCopy(&dest,ra));
        assert(miRegionEqual(&dest,ra) && dest.data != ra->data);
        assert(miUnion(&dest,&dest,rb)); compare(&dest,a,24,b,24,1);
        assert(miRegionCopy(&dest,rb));
        assert(miSubtract(&dest,ra,&dest)); compare(&dest,a,24,b,24,3);
        assert(miIntersect(ra,ra,rb)); compare(ra,a,24,b,24,2);
        miRegionUninit(&dest); miRegionDestroy(ra); miRegionDestroy(rb);
        assert(chip.live==live);
    }
    close_port(p);
}
static void basics(void)
{
    struct xddx *p=open_port(); unsigned live=chip.live;
    RegionRec empty, one, two; BoxRec box={0,0,4,6}, hit={1,1,3,3};
    REGION_NULL(NULL,&empty); REGION_INIT(NULL,&one,&box,0);
    assert(!REGION_SZOF(-1) && !REGION_SZOF(INT_MAX));
    REGION_INIT(NULL,&two,NullBox,INT_MAX); assert(REGION_NIL(&two));
    REGION_UNINIT(NULL,&two);
    assert(REGION_NIL(&empty) && !REGION_NAR(&empty) && !REGION_NUM_RECTS(&empty));
    assert(!miRegionNotEmpty(&empty) && miRegionNotEmpty(&one));
    assert(miRectIn(&one,&hit)==rgnIN);
    hit=(BoxRec){3,3,5,5}; assert(miRectIn(&one,&hit)==rgnPART);
    hit=(BoxRec){4,6,8,8}; assert(miRectIn(&one,&hit)==rgnOUT);
    assert(miPointInRegion(&one,0,0,&hit) && !memcmp(&hit,&box,sizeof(box)));
    assert(!miPointInRegion(&one,4,0,NULL));
    REGION_INIT(NULL,&two,NullBox,8); assert(two.data->size==8);
    REGION_COPY(NULL,&two,&one); assert(REGION_EQUAL(NULL,&one,&two));
    REGION_EMPTY(NULL,&two); assert(REGION_NIL(&two));
    assert(miRegionAppend(&two,&one));
    box=(BoxRec){2,2,8,8}; miRegionReset(&one,&box);
    assert(miRegionAppend(&two,&one));
    Bool overlap=FALSE; assert(miRegionValidate(&two,&overlap) && overlap);
    assert(xddx_region16_selfcheck(&two));
    RegionRec copy; REGION_NULL(NULL,&copy); assert(REGION_COPY(NULL,&copy,&two));
    assert(copy.data && copy.data!=two.data && REGION_EQUAL(NULL,&copy,&two));
    miRegionEmpty(&two); assert(miRegionNotEmpty(&copy));
    miRegionReset(&copy,&(BoxRec){1,1,1,2}); assert(REGION_NIL(&copy));
    REGION_UNINIT(NULL,&one); REGION_UNINIT(NULL,&two); REGION_UNINIT(NULL,&copy);
    miRegionDestroy(miRectsToRegion(-1,NULL,0));
    RegionPtr bad=miRectsToRegion(1,NULL,0); assert(REGION_NAR(bad)); miRegionDestroy(bad);
    xRectangle dummy={0,0,1,1}; bad=miRectsToRegion(INT_MAX,&dummy,0);
    assert(REGION_NAR(bad)); miRegionDestroy(bad);
    xRectangle degenerate[]={{1,2,0,3},{1,2,3,0}};
    bad=miRectsToRegion(2,degenerate,0); assert(REGION_NIL(bad)); miRegionDestroy(bad);
    degenerate[0]=(xRectangle){1,2,3,4};
    bad=miRectsToRegion(2,degenerate,CT_YXBANDED);
    assert(xddx_region16_selfcheck(bad) && REGION_NUM_RECTS(bad)==1 && !bad->data);
    assert(miRegionAppend(bad,bad));
    overlap=FALSE; assert(miRegionValidate(bad,&overlap) && overlap);
    assert(xddx_region16_selfcheck(bad)); miRegionDestroy(bad);
    assert(chip.live==live); close_port(p);
}
static void translation_and_spans(void)
{
    struct xddx *p=open_port(); unsigned live=chip.live;
    RegionRec r; REGION_INIT(NULL,&r,(&(BoxRec){32760,-32768,32767,-32760}),0);
    miTranslateRegion(&r,4,-4);
    assert(r.extents.x1==32764 && r.extents.x2==32767);
    assert(r.extents.y1==-32768 && r.extents.y2==-32764);
    assert(xddx_region16_selfcheck(&r));
    miTranslateRegion(&r,INT_MAX,INT_MIN); assert(REGION_NIL(&r));
    xRectangle boxes[]={{-10,0,5,5},{0,0,4,5},{10,0,5,5},{-10,10,25,5}};
    RegionPtr clip=miRectsToRegion(4,boxes,CT_YXBANDED);
    assert(xddx_region16_selfcheck(clip));
    DDXPointRec origins[]={{-20,12},{-20,2},{-20,-2},{-20,20}};
    int widths[]={40,40,40,40}; DDXPointRec out[16]; int sizes[16];
    int n=miClipSpans(clip,origins,widths,4,out,sizes,0);
    assert(n==4);
    for (int y=-3;y<21;y++) for (int x=-20;x<20;x++) {
        bool actual=false;
        for (int i=0;i<n;i++) if(y==out[i].y && x>=out[i].x && x<out[i].x+sizes[i]) actual=true;
        assert(actual==((y==2 || y==12) && covered(boxes,4,x,y)));
    }
    int sorted=miClipSpans(clip,origins,widths,4,out,sizes,1); assert(sorted==n);
    int huge=INT_MAX, negative=-1; DDXPointRec start={20,12};
    assert(!miClipSpans(clip,&start,&huge,1,out,sizes,1));
    start=(DDXPointRec){-20,12};
    assert(miClipSpans(clip,&start,&huge,1,out,sizes,1)==1 && sizes[0]==25);
    assert(!miClipSpans(clip,&start,&negative,1,out,sizes,1));
    assert(!miClipSpans(clip,NULL,NULL,-1,NULL,NULL,0));
    miRegionDestroy(clip); REGION_UNINIT(NULL,&r);
    assert(chip.live==live); close_port(p);
}
static void video_clip(void)
{
    struct xddx *p=open_port(); unsigned live=chip.live;
    RegionRec reg; BoxRec dst; INT32 xa,xb,ya,yb;
    REGION_INIT(NULL,&reg,(&(BoxRec){10,20,90,80}),0);
    dst=(BoxRec){0,0,100,100}; xa=ya=0; xb=yb=200;
    assert(xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,&reg,200,200));
    assert(!memcmp(&dst,&reg.extents,sizeof(dst)));
    assert(xa==20*65536 && xb==180*65536 && ya==40*65536 && yb==160*65536);
    REGION_UNINIT(NULL,&reg);
    REGION_INIT(NULL,&reg,(&(BoxRec){-100,-100,100,100}),0);
    dst=(BoxRec){0,0,100,100}; xa=ya=-20; xb=yb=180;
    assert(xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,&reg,100,100));
    assert(dst.x1==10 && dst.y1==10 && dst.x2==60 && dst.y2==60);
    assert(xa==0 && ya==0 && xb==100*65536 && yb==100*65536);
    assert(!memcmp(&dst,&reg.extents,sizeof(dst)));
    REGION_UNINIT(NULL,&reg);
    xRectangle boxes[]={{0,0,20,100},{80,0,20,100}};
    RegionPtr holes=miRectsToRegion(2,boxes,CT_YXBANDED);
    dst=(BoxRec){10,10,90,90}; xa=ya=0; xb=yb=80;
    assert(xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,holes,80,80));
    assert(miPointInRegion(holes,15,15,NULL) && !miPointInRegion(holes,50,50,NULL));
    assert(REGION_NUM_RECTS(holes)==2);
    miRegionDestroy(holes);
    /* Intersecting a complex clip may allocate. Failure must be reported. */
    holes=miRectsToRegion(2,boxes,CT_YXBANDED);
    dst=(BoxRec){10,10,90,90}; xa=ya=0; xb=yb=80;
    chip.fail_alloc=(int)chip.allocations+1;
    assert(!xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,holes,80,80));
    assert(REGION_NAR(holes)); chip.fail_alloc=0; miRegionDestroy(holes);
    REGION_NULL(NULL,&reg); dst=(BoxRec){0,0,10,10}; xa=ya=0; xb=yb=10;
    assert(!xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,&reg,10,10));
    miRegionReset(&reg,&(BoxRec){0,0,10,10});
    const INT32 limits[]={INT_MIN,-32768,-1,0,32768,INT_MAX};
    for(unsigned i=0;i<sizeof(limits)/sizeof(limits[0]);i++) {
        dst=(BoxRec){0,0,10,10}; xa=ya=0; xb=yb=10;
        assert(!xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,&reg,limits[i],10));
    }
    dst=(BoxRec){10,0,20,10}; xa=ya=0; xb=yb=10;
    assert(!xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,&reg,10,10));
    dst=(BoxRec){0,0,10,10}; xa=INT_MIN;
    assert(!xf86XVClipVideoHelper(&dst,&xa,&xb,&ya,&yb,&reg,10,10));
    REGION_UNINIT(NULL,&reg);
    assert(chip.live==live); close_port(p);
}
static unsigned failure_workload(void)
{
    unsigned before=chip.allocations;
    xRectangle a[48],b[48]; random_rects(a,48); random_rects(b,48);
    RegionPtr ra=miRectsToRegion(48,a,0),rb=miRectsToRegion(48,b,0);
    RegionRec d,copy; REGION_NULL(NULL,&d); REGION_NULL(NULL,&copy);
    if (!REGION_NAR(ra) && !REGION_NAR(rb)) {
        unsigned saved_fail=(unsigned)chip.fail_alloc;
        if (miUnion(&d,ra,rb)) assert(xddx_region16_selfcheck(&d));
        if (miRegionCopy(&copy,ra)) {
            assert(REGION_EQUAL(NULL,&copy,ra));
            if (miRegionAppend(&copy,rb)) {
                Bool overlap; if(miRegionValidate(&copy,&overlap)) assert(xddx_region16_selfcheck(&copy));
            }
        }
        assert(!REGION_NAR(ra) && !REGION_NAR(rb));
        /* Failure leaves valid sources and a recoverable broken destination. */
        chip.fail_alloc=0;
        assert(miUnion(&d,ra,rb) && xddx_region16_selfcheck(&d));
        chip.fail_alloc=(int)saved_fail;
    }
    REGION_UNINIT(NULL,&d); REGION_UNINIT(NULL,&copy);
    miRegionDestroy(ra); miRegionDestroy(rb);
    return chip.allocations-before;
}
static void allocations(void)
{
    struct xddx *p=open_port(); seed=1;
    unsigned n=failure_workload(); close_port(p); assert(n>5);
    for(unsigned i=1;i<=n;i++) {
        p=open_port(); unsigned live=chip.live; seed=1;
        chip.fail_alloc=(int)(chip.allocations+i);
        failure_workload(); chip.fail_alloc=0;
        if(chip.live!=live) fprintf(stderr,"ordinal %u/%u live %u expected %u\n",i,n,chip.live,live);
        assert(chip.live==live); close_port(p);
    }
    printf("xddx regions: %u allocation ordinals, broken destinations and retry PASS\n",n);
}
static void generations(void)
{
    struct xddx *p=open_port();
    for(unsigned i=0;i<10;i++) {
        assert(!intel_ddx_enter(p,&(struct xddx_layout){16,16,640+64*i},&(struct xddx_mode){640,480,60}));
        xRectangle boxes[]={{0,0,4,4},{8,8,4,4}};
        RegionPtr r=miRectsToRegion(2,boxes,0);
        assert(xddx_region16_selfcheck(r));
        /* Abandoned driver-private regions are in the real screen ledger. */
        assert(!intel_ddx_leave(p));
    }
    close_port(p);
}
int main(void)
{
    basics(); boolean_regions(); translation_and_spans(); video_clip(); allocations(); generations();
    puts("xddx pinned MI/pixman integer clipping PASS"); return 0;
}
