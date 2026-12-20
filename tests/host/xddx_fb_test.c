/* Independent pixel/bit truth-table oracles for the shared pinned FB code.
 * SPDX-License-Identifier: MIT */
#include "xddx_gc.h"
#include "intel_ddx_model.h"
#include <limits.h>

enum { WORDS = 2048, WIDTH = 73, HEIGHT = 17 };
struct guarded { uint32_t before[8], bits[WORDS], after[8]; };
static struct guarded actual, expected, snapshot, pattern_bits;
static struct model chip;
static bool lease_valid = true;
static bool writes_allowed(void) { return lease_valid; }
static unsigned before_damage, after_damage, revoke_on_damage;
static void pre_damage(ScrnInfoPtr s, int n, BoxPtr boxes)
{
    assert(s && n==1 && boxes[0].x1==(int)(revoke_on_damage?before_damage:0) && boxes[0].y1==0);
    before_damage++;
    if (revoke_on_damage == before_damage) lease_valid=false;
}
static void post_damage(ScrnInfoPtr s, int n, BoxPtr boxes)
{
    assert(s && n==1 && boxes[0].x1==(int)(revoke_on_damage?after_damage:0) && boxes[0].y1==0);
    assert(before_damage == after_damage+1);
    after_damage++;
}
static int stopped(void *ctx)
{
    struct model *m=ctx;
    if (m->hang) return -16;
    run_ring(m);
    return 0;
}
static uint32_t rng = 0xc01df00d;
static uint32_t random_word(void) { return rng = rng * 1664525u + 1013904223u; }
static void seed_pixels(void)
{
    for (unsigned i = 0; i < sizeof(actual)/4; i++) ((uint32_t *)&actual)[i] = random_word();
    expected = snapshot = actual;
    for (unsigned i = 0; i < sizeof(pattern_bits)/4; i++) ((uint32_t *)&pattern_bits)[i] = random_word();
}
static PixmapRec pixmap(ScreenPtr s, struct guarded *g, int bpp, int depth, int w, int h)
{
    PixmapRec p = {.drawable = {.type = DRAWABLE_PIXMAP, .pScreen = s,
        .bitsPerPixel = bpp, .depth = depth, .width = w, .height = h},
        .devKind = ((w * bpp + 31) / 32 + 2) * 4, .devPrivate.ptr = g->bits};
    assert((size_t)p.devKind * h <= sizeof(g->bits));
    return p;
}
static uint32_t get(PixmapPtr p, const struct guarded *g, int x, int y)
{
    const unsigned char *row = (const void *)g->bits;
    row += y * p->devKind;
    uint32_t v = 0;
    for (unsigned i = 0; i < p->drawable.bitsPerPixel; i++) {
        unsigned bit = x * p->drawable.bitsPerPixel + i;
        if (row[bit / 8] & (1u << (bit % 8))) v |= 1u << i;
    }
    return v;
}
static void put(PixmapPtr p, struct guarded *g, int x, int y, uint32_t v)
{
    unsigned char *row = (void *)g->bits;
    row += y * p->devKind;
    for (unsigned i = 0; i < p->drawable.bitsPerPixel; i++) {
        unsigned bit = x * p->drawable.bitsPerPixel + i;
        row[bit / 8] = (row[bit / 8] & ~(1u << (bit % 8))) | (((v >> i) & 1) << (bit % 8));
    }
}
static uint32_t result(int alu, uint32_t s, uint32_t d, uint32_t pm)
{
    uint32_t out = 0;
    if (alu & 1) out |= s & d;
    if (alu & 2) out |= s & ~d;
    if (alu & 4) out |= ~s & d;
    if (alu & 8) out |= ~s & ~d;
    return (out & pm) | (d & ~pm);
}
static int positive(int v, int n) { int r = v % n; return r < 0 ? r + n : r; }
static bool in_clip(int x, int y)
{
    return (x >= 3 && x < 18 && y >= 1 && y < 5) ||
           (x >= 25 && x < 70 && y >= 1 && y < 5) ||
           (x >= 8 && x < 55 && y >= 9 && y < 17);
}
static RegionPtr clipping(void)
{
    xRectangle r[] = {{3,1,15,4}, {25,1,45,4}, {8,9,47,8}};
    RegionPtr clip = RECTS_TO_REGION(NULL, 3, r, CT_YXBANDED);
    assert(clip && !REGION_NAR(clip));
    return clip;
}
static void compare(const char *op, int bpp, int alu)
{
    if (memcmp(&actual, &expected, sizeof(actual))) {
        fprintf(stderr, "%s mismatch bpp=%d alu=%d\n", op, bpp, alu);
        abort();
    }
}
static void pixels(ScreenPtr screen)
{
    const int bpps[] = {1,8,8,16,16,24,32,32}, depths[] = {1,4,8,15,16,24,24,32};
    const uint32_t masks[] = {0,0xffffffff,0x13579bdf,0xaaaaaaaa};
    RegionPtr clip = clipping();
    for (unsigned b = 0; b < sizeof(bpps)/sizeof(*bpps); b++) for (int alu = 0; alu < 16; alu++)
    for (unsigned mask = 0; mask < 4; mask++) {
        int bpp = bpps[b], depth = depths[b];
        uint32_t pm = masks[mask] & (depth == 32 ? UINT32_MAX : (1u << depth) - 1), fg = 0x1abcdef3;
        seed_pixels();
        PixmapRec p = pixmap(screen, &actual, bpp, depth, WIDTH, HEIGHT);
        assert(!xddx_fb_fill(&p, clip, 1, 0, 71, 17, fg, alu, masks[mask]));
        for (int y = 0; y < HEIGHT; y++) for (int x = 1; x < 72; x++) if (in_clip(x,y))
            put(&p, &expected, x,y, result(alu,fg,get(&p,&expected,x,y),pm));
        compare("fill",bpp,alu);
        /* Every overlap direction, horizontal-only, vertical-only and
         * identical source/destination; oracle reads a complete snapshot. */
        const int moves[][4] = {{3,2,8,4},{8,2,3,4},{3,4,8,2},{8,4,3,2},
                                {3,2,8,2},{8,2,3,2},{3,2,3,4},{3,4,3,2},{3,2,3,2}};
        for (unsigned dir = 0; dir < sizeof(moves)/sizeof(*moves); dir++) {
            seed_pixels();
            int sx=moves[dir][0], sy=moves[dir][1], dx=moves[dir][2], dy=moves[dir][3];
            assert(!xddx_fb_copy(&p,&p,sx,sy,dx,dy,53,11,alu,masks[mask]));
            for (int y=0;y<11;y++) for (int x=0;x<53;x++)
                put(&p,&expected,dx+x,dy+y,result(alu,get(&p,&snapshot,sx+x,sy+y),get(&p,&snapshot,dx+x,dy+y),pm));
            compare("copy",bpp,alu);
        }
        seed_pixels();
        PixmapRec other = pixmap(screen,&pattern_bits,bpp,depth,WIDTH,HEIGHT);
        assert(!xddx_fb_copy(&other,&p,2,1,7,3,61,12,alu,masks[mask]));
        for (int y=0;y<12;y++) for (int x=0;x<61;x++)
            put(&p,&expected,7+x,3+y,result(alu,get(&other,&pattern_bits,2+x,1+y),get(&p,&expected,7+x,3+y),pm));
        compare("disjoint copy",bpp,alu);
        const int widths[] = {1,2,3,4,7,16,32,33};
        for (unsigned t=0;t<sizeof(widths)/sizeof(*widths);t++) {
            seed_pixels();
            PixmapRec tile = pixmap(screen,&pattern_bits,bpp,depth,widths[t],3);
            int ox=INT_MIN+t, oy=INT_MAX-t;
            assert(!xddx_fb_tile(&p,clip,1,0,71,17,&tile,ox,oy,alu,masks[mask]));
            for (int y=0;y<HEIGHT;y++) for (int x=1;x<72;x++) if (in_clip(x,y)) {
                int tx=positive(x-positive(ox,widths[t]),widths[t]), ty=positive(y-positive(oy,3),3);
                put(&p,&expected,x,y,result(alu,get(&tile,&pattern_bits,tx,ty),get(&p,&expected,x,y),pm));
            }
            compare("tile",bpp,alu);
            for (int opaque=0;opaque<2;opaque++) {
                seed_pixels();
                PixmapRec stip = pixmap(screen,&pattern_bits,1,1,widths[t],3);
                assert(!xddx_fb_stipple(&p,clip,1,0,71,17,&stip,ox,oy,fg,0x99abcdee,opaque,alu,masks[mask]));
                for (int y=0;y<HEIGHT;y++) for (int x=1;x<72;x++) if (in_clip(x,y)) {
                    int tx=positive(x-positive(ox,widths[t]),widths[t]), ty=positive(y-positive(oy,3),3);
                    bool one = get(&stip,&pattern_bits,tx,ty);
                    if (one || opaque) put(&p,&expected,x,y,result(alu,one?fg:0x99abcdee,get(&p,&expected,x,y),pm));
                }
                compare("stipple",bpp,alu);
            }
        }
    }
    REGION_DESTROY(NULL,clip);
}
/* Batch oracle deliberately iterates individual destination pixels in
 * request order; it shares no clipping loops with the pinned renderer. */
static void gc_pixel(PixmapPtr p, GCPtr gc, PixmapPtr tile, PixmapPtr stip, int x, int y)
{
    uint32_t source = gc->fgPixel;
    if (gc->fillStyle == FillTiled) {
        if (gc->tileIsPixel) source = gc->tile.pixel;
        else source = get(tile, &pattern_bits, positive(x-gc->patOrg.x,tile->drawable.width),
                           positive(y-gc->patOrg.y,tile->drawable.height));
    } else if (gc->fillStyle == FillStippled || gc->fillStyle == FillOpaqueStippled) {
        bool one = get(stip, &pattern_bits, positive(x-gc->patOrg.x,stip->drawable.width),
                       positive(y-gc->patOrg.y,stip->drawable.height));
        if (!one && gc->fillStyle == FillStippled) return;
        source = one ? gc->fgPixel : gc->bgPixel;
    }
    uint32_t depth = p->drawable.depth == 32 ? UINT32_MAX : (1u << p->drawable.depth)-1;
    put(p, &expected, x,y, result(gc->alu, source, get(p,&expected,x,y), gc->planemask & depth));
}
static void gc_batches(ScreenPtr screen)
{
    const int bpps[] = {1,8,8,16,16,24,32,32}, depths[] = {1,4,8,15,16,24,24,32};
    const uint32_t masks[] = {0,~0u,0x13579bdf,0xaaaaaaaa};
    const xRectangle rects[] = {{-5,-2,45,17},{12,3,61,14},{-32768,-32768,65535,65535},
                               {32767,32767,65535,65535},{0,0,0,16},{30,10,5,0}};
    const DDXPointRec spans[] = {{-32768,1},{-5,4},{10,10},{-4,9},{32767,12},{2,-32768},{2,32767},{0,14}};
    const int widths[] = {65535,INT_MAX,30,80,3,INT_MAX-2,0,0};
    RegionPtr region = clipping();
    for (unsigned b=0;b<sizeof(bpps)/sizeof(*bpps);b++) for (int alu=0;alu<16;alu++)
    for (int mask=0;mask<4;mask++) for (int style=0;style<5;style++) {
        seed_pixels();
        PixmapRec dst = pixmap(screen,&actual,bpps[b],depths[b],WIDTH,HEIGHT);
        PixmapRec tile = pixmap(screen,&pattern_bits,bpps[b],depths[b],7,3);
        PixmapRec stip = pixmap(screen,&pattern_bits,1,1,7,3);
        GC gc = {.pScreen=screen,.depth=depths[b],.alu=alu,.planemask=masks[mask],
            .fgPixel=0x123bcdef,.bgPixel=0xeabcd119,.fillStyle=style==4?FillTiled:style,
            .tileIsPixel=style==4,.stipple=&stip,.patOrg={-32768,32767},.pCompositeClip=region};
        if (gc.tileIsPixel) gc.tile.pixel=0x759bdfac; else gc.tile.pixmap=&tile;
        GC saved=gc;
        for (unsigned i=0;i<sizeof(rects)/sizeof(*rects);i++)
            for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++)
                if (in_clip(x,y) && x>=rects[i].x && y>=rects[i].y &&
                    x<rects[i].x+(int)rects[i].width && y<rects[i].y+(int)rects[i].height)
                    gc_pixel(&dst,&gc,&tile,&stip,x,y);
        assert(!xddx_gc_fill_rects(&dst,&gc,sizeof(rects)/sizeof(*rects),rects));
        assert(!memcmp(&gc,&saved,sizeof(gc)));
        compare("GC rects",bpps[b],alu);
        seed_pixels();
        for (unsigned i=0;i<sizeof(spans)/sizeof(*spans);i++)
            for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++)
                if (in_clip(x,y) && y==spans[i].y && x>=spans[i].x &&
                    (int64_t)x<(int64_t)spans[i].x+widths[i]) gc_pixel(&dst,&gc,&tile,&stip,x,y);
        assert(!xddx_gc_fill_spans(&dst,&gc,sizeof(spans)/sizeof(*spans),spans,widths,mask&1));
        compare("GC spans",bpps[b],alu);
        assert(!memcmp(&gc,&saved,sizeof(gc)));
    }
    /* Bounds are intersected before clipping, even for out-of-storage
     * composite boxes; NULL clip means full bounds, empty means no pixels. */
    seed_pixels();
    PixmapRec dst=pixmap(screen,&actual,16,16,WIDTH,HEIGHT);
    GC gc={.pScreen=screen,.depth=16,.alu=GXcopy,.fgPixel=0x5abc,.planemask=~0u};
    xRectangle all={-100,-100,65535,65535};
    fbPolyFillRect(&dst.drawable,&gc,1,&all);
    for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++) put(&dst,&expected,x,y,0x5abc);
    compare("GC full clip",16,3);
    seed_pixels();
    RegionRec outside; BoxRec bounds={-50,-50,300,300}; REGION_INIT(NULL,&outside,&bounds,1);
    gc.pCompositeClip=&outside;
    assert(!xddx_gc_fill_rects(&dst,&gc,1,&all));
    for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++) put(&dst,&expected,x,y,0x5abc);
    compare("GC bounded clip",16,3);
    REGION_NULL(NULL,&outside); seed_pixels();
    assert(!xddx_gc_fill_rects(&dst,&gc,1,&all));
    assert(!xddx_gc_fill_spans(&dst,&gc,0,NULL,NULL,0));
    assert(!xddx_gc_fill_rects(&dst,&gc,0,NULL));
    compare("GC empty",16,3);
    gc.pCompositeClip=region;
    unsigned live=chip.live;
    chip.fail_alloc=chip.allocations+1;
    assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-12);
    chip.fail_alloc=0; assert(chip.live==live);
    compare("GC clip OOM",16,3);
    assert(REGION_NUM_RECTS(region)==3);
    const DDXPointRec points[]={{0,0},{32767,2}};
    const int overflow[]={8,INT_MAX}, negative[]={8,-1};
    assert(xddx_gc_fill_spans(&dst,&gc,2,points,overflow,0)==-22);
    assert(xddx_gc_fill_spans(&dst,&gc,2,points,negative,0)==-22);
    assert(xddx_gc_fill_rects(&dst,&gc,-1,&all)==-22);
    assert(xddx_gc_fill_rects(&dst,&gc,XDDX_GC_MAX_BATCH+1,&all)==-22);
    assert(xddx_gc_fill_rects(&dst,&gc,1,NULL)==-22);
    assert(xddx_gc_fill_rects(&dst,NULL,1,&all)==-22);
    gc.alu=16; assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-22); gc.alu=3;
    gc.depth=8; assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-22); gc.depth=16;
    gc.fillStyle=FillTiled; gc.tile.pixmap=&dst;
    assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-22);
    gc.fillStyle=FillStippled; gc.stipple=NULL;
    assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-22);
    gc.fillStyle=FillSolid;
    gc.pScreen=NULL; assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-22); gc.pScreen=screen;
    miRegionBreak(&outside); gc.pCompositeClip=&outside;
    assert(xddx_gc_fill_rects(&dst,&gc,1,&all)==-22);
    compare("GC invalid",16,3);
    /* Void upstream entry reports failure through the existing fault latch. */
    fbFillSpans(&dst.drawable,&gc,1,(DDXPointPtr)points,(int *)overflow,0);
    assert(xddx_current->fault); xddx_current->fault=NULL;
    REGION_DESTROY(NULL,region);
    puts("xddx GC: rectangle/span ROP, pattern, order, clip, overflow and OOM oracles PASS");
}
static void invalid(ScreenPtr screen)
{
    seed_pixels();
    PixmapRec p = pixmap(screen,&actual,16,16,WIDTH,HEIGHT), bad=p;
    assert(xddx_fb_fill(NULL,NULL,0,0,1,1,0,3,~0u)==-22);
    assert(xddx_fb_fill(&p,NULL,INT_MAX,0,1,1,0,3,~0u)==-22);
    assert(xddx_fb_fill(&p,NULL,0,0,INT_MAX,1,0,3,~0u)==-22);
    assert(xddx_fb_fill(&p,NULL,0,0,1,-1,0,3,~0u)==-22);
    assert(xddx_fb_fill(&p,NULL,0,0,1,1,0,16,~0u)==-22);
    bad.devKind=1;
    assert(xddx_fb_fill(&bad,NULL,0,0,1,1,0,3,~0u)==-22);
    bad=p; bad.devPrivate.ptr=(char *)p.devPrivate.ptr+1;
    assert(xddx_fb_fill(&bad,NULL,0,0,1,1,0,3,~0u)==-22);
    bad=p; bad.devPrivate.ptr=(char *)p.devPrivate.ptr+4;
    assert(xddx_fb_copy(&bad,&p,0,0,0,0,1,1,3,~0u)==-22);
    assert(xddx_fb_tile(&p,NULL,0,0,1,1,&p,0,0,3,~0u)==-22);
    assert(xddx_fb_stipple(&p,NULL,0,0,1,1,&p,0,0,0,0,0,3,~0u)==-22);
    RegionRec broken; REGION_NULL(NULL,&broken); miRegionBreak(&broken);
    assert(xddx_fb_fill(&p,&broken,0,0,1,1,0,3,~0u)==-22);
    RegionRec empty; REGION_NULL(NULL,&empty);
    assert(!xddx_fb_fill(&p,&empty,0,0,1,1,0,3,~0u));
    bad=p; bad.drawable.depth=33;
    assert(xddx_fb_fill(&bad,NULL,0,0,1,1,0,3,~0u)==-22);
    bad=p; bad.drawable.type=0;
    assert(xddx_fb_fill(&bad,NULL,0,0,1,1,0,3,~0u)==-22);
    compare("invalid",16,3);
}
static void screen_key(struct xddx *p)
{
    assert(!intel_ddx_enter(p,&(struct xddx_layout){16,16,640},&(struct xddx_mode){640,480,60}));
    ScreenPtr s=&p->current->screen;
    PixmapPtr f=s->GetScreenPixmap(s);
    RegionPtr clip=clipping();
    memset(f->devPrivate.ptr,0x37,(size_t)f->devKind*f->drawable.height);
    p->current->shadow_pre=pre_damage;
    p->current->shadow_post=post_damage;
    xf86XVFillKeyHelper(s,0x58ef,clip);
    assert(before_damage==1 && after_damage==1);
    const uint16_t *bits=f->devPrivate.ptr;
    /* fx-intelops round 6 (R5-3): with HAVE_DRI1 the i810 pitch is 1024
     * pixels for a 640-wide screen (i810_pitches, xf86Mode.c 1366-1372). */
    const int stride=f->devKind/2;
    assert(stride==1024 && (unsigned)stride==intel_ddx_display_width(p));
    for (int y=0;y<480;y++) for (int x=0;x<640;x++)
        assert(bits[y*stride+x]==(in_clip(x,y)?0x58ef:0x3737));
    /* A scratch header may name the same frame. Differently based or
     * formatted aliases cannot use the screen's access/damage coordinates. */
    PixmapRec alias=*f;
    alias.devPrivate.ptr=(char *)f->devPrivate.ptr+4;
    assert(xddx_fb_fill(&alias,NULL,0,0,1,1,0,3,~0u)==-22);
    alias=*f; alias.drawable.bitsPerPixel=8; alias.drawable.depth=8;
    assert(xddx_fb_fill(&alias,NULL,0,0,1,1,0,3,~0u)==-22);
    struct xddx_driver descriptor=*p->driver;
    struct xddx_hooks hooks=*p->driver->hooks;
    const struct xddx_driver *original=p->driver;
    hooks.writes_allowed=writes_allowed; descriptor.hooks=&hooks; p->driver=&descriptor;
    GC gc={.pScreen=s,.depth=16,.alu=GXcopy,.planemask=~0u,.fgPixel=0x1234};
    xRectangle rect={0,0,1,1};
    lease_valid=false;
    assert(xddx_gc_fill_rects(f,&gc,1,&rect)==-5);
    assert(xddx_fb_fill(f,NULL,0,0,1,1,0,3,~0u)==-5);
    xf86XVFillKeyHelper(s,0,clip);
    assert(before_damage==1 && after_damage==1 && bits[3+stride]==0x58ef);
    lease_valid=true;
    p->driver=original;
    assert(!intel_ddx_handoff_3d(p));
    assert(xddx_gc_fill_rects(f,&gc,1,&rect)==-16);
    assert(xddx_fb_fill(f,NULL,0,0,1,1,0,GXcopy,~0u)==-16);
    xf86XVFillKeyHelper(s,0,clip);
    assert(bits[3+stride]==0x58ef);
    assert(!intel_ddx_handback_2d(p));
    assert(!intel_ddx_leave(p));
    assert(xddx_gc_fill_rects(f,&gc,1,&rect)==-16);
    assert(xddx_fb_fill(f,NULL,0,0,1,1,0,GXcopy,~0u)==-16);
    assert(!intel_ddx_enter(p,&(struct xddx_layout){16,16,640},&(struct xddx_mode){640,480,60}));
    /* Cached layouts share the aperture. A stale header must not veto
     * the current owner's correct view after a bpp/geometry switch. */
    chip.cpp=1;
    assert(!intel_ddx_enter(p,&(struct xddx_layout){8,8,640},&(struct xddx_mode){640,480,60}));
    assert(!xddx_fb_fill(p->current->screen.GetScreenPixmap(&p->current->screen),NULL,0,0,1,1,0x46,3,~0u));
    chip.cpp=2;
    assert(!intel_ddx_enter(p,&(struct xddx_layout){16,16,640},&(struct xddx_mode){640,480,60}));
    p->fault="host fault";
    assert(xddx_gc_fill_rects(f,&gc,1,&rect)==-5);
    assert(xddx_fb_fill(f,NULL,0,0,1,1,0,GXcopy,~0u)==-5);
    p->fault=NULL;
    REGION_DESTROY(NULL,clip);
    /* Revoking during the second box's damage callback must abort that
     * box and the third one, even after the first box already succeeded. */
    PixmapPtr current=p->current->screen.GetScreenPixmap(&p->current->screen);
    gc.pScreen=current->drawable.pScreen;
    uint16_t *row=current->devPrivate.ptr;
    row[0]=0x1111; row[1]=0x2222; row[2]=0x3333;
    const xRectangle batch[]={{0,0,1,1},{1,0,1,1},{2,0,1,1}};
    p->current->shadow_pre=pre_damage; p->current->shadow_post=post_damage;
    before_damage=after_damage=0; revoke_on_damage=2;
    hooks.writes_allowed=writes_allowed; descriptor.hooks=&hooks; p->driver=&descriptor;
    assert(xddx_gc_fill_rects(current,&gc,3,batch)==-5);
    assert(row[0]==0x1234 && row[1]==0x2222 && row[2]==0x3333);
    assert(before_damage==2 && after_damage==1);
    lease_valid=true; revoke_on_damage=0; p->driver=original;
    before_damage=after_damage=1;
    uint16_t first=bits[0];
    chip.hang=true;
    assert(xddx_fb_fill(f,NULL,0,0,1,1,0,GXcopy,~0u)==-110);
    assert(bits[0]==first && before_damage==1 && after_damage==1);
    assert(xddx_gc_fill_rects(f,&gc,1,&rect)==-5);
    chip.hang=false;
    run_ring(&chip); /* The provider can now prove safe teardown. */
}
int main(void)
{
    init(&chip);
    static struct xddx_services sv; sv=services(&chip); sv.gpu_quiesce=stopped;
    struct xddx_pci pci={.vendor=0x8086,.device=0x7121,.bar0=FB_PHYS,
        .bar={FB_PHYS,REG_PHYS},.bar_bytes={APERTURE,REGS}};
    struct xddx *p=NULL;
    assert(!intel_ddx_open(&pci,&sv,NULL,0,&p));
    p->alloc_owner=1;
    ScreenPtr s=&p->screens[0].screen; s->myNum=0;
    pixels(s); gc_batches(s); invalid(s); screen_key(p);
    assert(!intel_ddx_destroy(p));
    fini(&chip);
    puts("xddx FB: independent ROP/pixel/overlap/tile/stipple/clip/guard and ownership oracles PASS");
    return 0;
}
