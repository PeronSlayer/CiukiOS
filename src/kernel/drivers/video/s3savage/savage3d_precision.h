/* Boot-only fixed-point sample envelope; no allocation or engine access.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SAVAGE3D_PRECISION_H
#define CIUKI_SAVAGE3D_PRECISION_H
#include "savage3d.h"
/* fx-t31 (T23 img31c BOOT.LOG 345, 475): the sample envelope ends with one
 * level of channel rounding, as savage-fullsize-admission.md round 2
 * declares. In phase 0 the red channel is the stage-0 bilinear sample of a
 * 256-texel ramp (one level per texel, white vertices, stage-1 red 255),
 * so ff0c0d00 at 1:0 of 640x480 (12 against 13..16) and ff040d00 at 0:0 of
 * 1024x768 (4 against 6..8) are texel POSITION deviations of 2.4 and 2.9
 * texels (0.4 and 0.7 pixel at that gradient), not colour deviations: a
 * wider allowance would absorb a real sampling fault on the ramp phases
 * (commit 4e554abb4 tried three levels; reverted on review). The gate keeps
 * refusing them; the cause is measured on hardware by the profile
 * diagnostics drawn after the gate (savage3d.c precision_profile). */
#define PRECISION_COLOR_ALLOWANCE 1u
/* fx-t31, lead decision: accepted sample-position deviation along one
 * screen axis, in pixels, and the bound on search steps per pixel side. */
#define PRECISION_POSITION_PX 1
#define PRECISION_POSITION_STEPS 1024u
#define PRECISION_POSITION_REACH 1024 /* Q16 base texels between moved points */
#ifndef PRECISION_NEAR_LEVELS
#define PRECISION_NEAR_LEVELS 3u
#endif
/* fx-t34 (T23 img34): the oracle's work is counted in precision_expired
 * steps. The T23 spent 6.0 us per step (compare_us - yield_us over 16
 * steps per compare slice: 640x480 20.01 s / 208196 slices, 1024x768
 * 20.30 s / 210847, 800x600 21.01 s / 218926, all three refusing at
 * phase 1). One pixel's witness search is otherwise bounded only by its
 * candidate count (two axes, up to 2x1024 moved points, twenty fits of up
 * to ~900 sources each, then the exhaustive centre search): minutes on a
 * 1 GHz Pentium III. A pixel not explained within PRECISION_PIXEL_STEPS
 * is refused (capped=1 in the precision record): a guard against a
 * runaway search, not a time budget. It lies above every explained pixel
 * measured: 1138464 steps with the scalar reference as the chip (1024x768,
 * phase 4); the fixture chip whose every sample sits 0.375 px left (fault
 * 35, accepted by the lead's fx-t31 position allowance) needs more than
 * 2^21 for one pixel of phase 11 at 1024x768 and 858 M steps for the
 * 640x480 gate. No bound per phase: that chip needs more than 2^24 steps
 * in phase 1 alone at 640x480. */
#define PRECISION_PIXEL_STEPS (1u<<24)
struct precision_arithmetic { unsigned bits; bool rounded,separable; };
/* fx-t34: box*width/full with a 32-bit division. Box offsets are at most
 * the sample delta (4096, Q16 base texels) or the LOD box, and texture
 * sides at most 2048, so |b*width| < 2^30 and the quotient (truncated
 * toward zero, as before) is unchanged. The i686 kernel otherwise calls
 * __divdi3 four times per sample_bounds, up to 96 times per oracle step. */
static int32_t precision_scale(int32_t b,unsigned width,unsigned full)
{
    if (b>-(1<<19) && b<(1<<19) && width<=2048 && full<=2048) return b*(int32_t)width/(int32_t)full;
    return (int32_t)((int64_t)b*width/full);
}
static int32_t sample_floor(int32_t a)
{ return a>=0 ? a/65536 : -1-(-1-a)/65536; }
static unsigned sample_address(int a,unsigned n,bool repeat)
{ return repeat ? (unsigned)a&(n-1) : a<0 ? 0 : (unsigned)a>=n ? n-1 : (unsigned)a; }
static unsigned sample_value(const struct render3d_resource *r,const struct render3d_sampler *s,
                              int32_t x,int32_t y,unsigned shift,unsigned level,const struct precision_arithmetic *arithmetic)
{
    unsigned width=r->width>>level,height=r->height>>level;
    if (!width) width=1;
    if (!height) height=1;
    int ix=sample_floor(x),iy=sample_floor(y);
    unsigned fx=x-ix*65536,fy=y-iy*65536;
    if (arithmetic->bits) {
        unsigned step=65536>>arithmetic->bits,bias=arithmetic->rounded ? step/2 : 0;
        fx=((fx+bias)/step)*step; fy=((fy+bias)/step)*step;
    }
    const uint32_t *p=(const void *)((const uint8_t *)r->shadow+r->level_offset[level]);
    uint64_t sum=0; unsigned row[2]={0};
    for (unsigned j=0;j<2;j++) for (unsigned i=0;i<2;i++) {
        unsigned at=sample_address(iy+(int)j,height,s->repeat_v)*width+
                    sample_address(ix+(int)i,width,s->repeat_u);
        unsigned c=p[at]>>shift&255;
        row[j]+=c*(i ? fx : 65536-fx);
        sum+=(uint64_t)c*(i ? fx : 65536-fx)*(j ? fy : 65536-fy);
    }
    /* Q16 colour keeps bilinear accumulation until after trilinear mixing.
     * The separable scalar rule rounds horizontal rows and each mip first. */
    if (arithmetic->separable) return ((((row[0]+32768)/65536)*(65536-fy)+((row[1]+32768)/65536)*fy+32768)/65536)*65536;
    return (unsigned)((sum+32768)>>16);
}
/* Bilinear extrema occur at the corners of each intersected texel cell.
 * Weight rounding/truncation by N bits is covered by one weight quantum. */
static void sample_bounds(const struct render3d_resource *r,const struct render3d_sampler *s,
                          int32_t u,int32_t v,unsigned shift,const int32_t box[6][2],unsigned stage,
                          const struct precision_arithmetic *arithmetic,unsigned level,unsigned *lo,unsigned *hi)
{
    unsigned width=r->width>>level,height=r->height>>level;
    if (!width) width=1;
    if (!height) height=1;
    /* Coordinates retain Q24 until conversion into texel Q16. */
    int32_t x=(int32_t)((int64_t)u*width/256)-32768;
    int32_t y=(int32_t)((int64_t)v*height/256)-32768;
    /* A common normalized UV feeds all mip levels; only its per-level
     * filter fractions are quantized. Offsets are base-level texels. */
    int32_t xs[4]={x+precision_scale(box[stage*3][0],width,r->width),x+precision_scale(box[stage*3][1],width,r->width)};
    int32_t ys[4]={y+precision_scale(box[stage*3+1][0],height,r->height),y+precision_scale(box[stage*3+1][1],height,r->height)};
    unsigned nx=xs[0]==xs[1] ? 1 : 2,ny=ys[0]==ys[1] ? 1 : 2;
    int32_t boundary=(sample_floor(xs[0])+1)*65536;
    if (boundary<xs[1]) xs[nx++]=boundary;
    boundary=(sample_floor(ys[0])+1)*65536;
    if (boundary<ys[1]) ys[ny++]=boundary;
    *lo=255*65536; *hi=0;
    for (unsigned j=0;j<ny;j++) for (unsigned i=0;i<nx;i++) {
        unsigned c=sample_value(r,s,xs[i],ys[j],shift,level,arithmetic);
        if (c<*lo) *lo=c;
        if (c>*hi) *hi=c;
    }
    if (arithmetic->separable && (xs[0]!=xs[1] || ys[0]!=ys[1])) {
        *lo=*lo<2*65536 ? 0 : *lo-2*65536;
        *hi=*hi>253*65536 ? 255*65536 : *hi+2*65536;
    }
}
static int32_t precision_coordinate(const struct render3d_request *q,unsigned first,
    const int64_t w[3],unsigned stage,unsigned axis)
{
    int64_t numer=0,tail=0,denom=0;
    for (unsigned i=0;i<3;i++) {
        const struct render3d_vertex *v=&q->vertices[first+i];
        int32_t a=stage ? q->uv1[first+i][axis] : axis ? v->v : v->u;
        int64_t product=(int64_t)a*v->rhw;
        numer+=(product/65536)*w[i]; tail+=(product%65536)*w[i];
        denom+=(int64_t)v->rhw*w[i];
    }
    int64_t part=(numer%denom)*65536+tail;
    int64_t whole=(numer/denom)*65536+part/denom;
    return (int32_t)(whole*256+(part%denom)*256/denom);
}
static unsigned precision_lod(uint32_t rho,unsigned levels)
{
    if (rho<=65536 || levels<=1) return 0;
    unsigned whole=0,frac=0;
    while (rho>=131072) { rho>>=1; whole++; }
    for (unsigned i=0;i<8;i++) {
        rho=(uint32_t)(((uint64_t)rho*rho)>>16); frac*=2;
        if (rho>=131072) { rho>>=1; frac++; }
    }
    unsigned l=whole*256+frac,max=(levels-1)*256;
    return l>max ? max : l;
}
static void precision_mip_bounds(const struct render3d_resource *r,const struct render3d_sampler *s,
    int32_t u,int32_t v,unsigned shift,const int32_t box[6][2],unsigned stage,const struct precision_arithmetic *arithmetic,unsigned lod,unsigned *lo,unsigned *hi)
{
    if (s->filter==R3D_BILINEAR) {
        sample_bounds(r,s,u,v,shift,box,stage,arithmetic,0,lo,hi);
        *lo=(*lo+32768)/65536; *hi=(*hi+32768)/65536; return;
    }
    int begin=(int)lod+box[stage*3+2][0],end=(int)lod+box[stage*3+2][1];
    unsigned max=(r->levels-1)*256;
    if (begin<0) begin=0;
    if (begin>(int)max) begin=(int)max;
    if (end<0) end=0;
    if (end>(int)max) end=(int)max;
    *lo=255; *hi=0;
    unsigned points[3]={begin,end,((begin/128)+1)*128};
    for (unsigned i=0;i<3;i++) {
        unsigned l=points[i];
        if (l>(unsigned)end) continue;
        unsigned level=s->filter==R3D_TRILINEAR ? l/256 : (l+128)/256;
        unsigned a,b; sample_bounds(r,s,u,v,shift,box,stage,arithmetic,level,&a,&b);
        if (s->filter==R3D_TRILINEAR && level+1<r->levels) {
            unsigned c,d; sample_bounds(r,s,u,v,shift,box,stage,arithmetic,level+1,&c,&d);
            a=(a*(256-l%256)+c*(l%256)+128)/256;
            b=(b*(256-l%256)+d*(l%256)+128)/256;
        }
        a=(a+32768)/65536; b=(b+32768)/65536;
        if (a<*lo) *lo=a;
        if (b>*hi) *hi=b;
    }
}
static bool precision_compare(unsigned a,unsigned b,unsigned f)
{
    switch (f) {
    case R3D_NEVER: return false; case R3D_ALWAYS: return true;
    case R3D_LESS: return a<b; case R3D_LEQUAL: return a<=b;
    case R3D_EQUAL: return a==b; case R3D_NOTEQUAL: return a!=b;
    case R3D_GREATER: return a>b; default: return a>=b;
    }
}
static unsigned precision_factor(unsigned f,unsigned c,unsigned a,unsigned d,unsigned da)
{
    switch (f) {
    case R3D_ONE: return 255; case R3D_ZERO: return 0;
    case R3D_SRC_ALPHA: return a; case R3D_INV_SRC_ALPHA: return 255-a;
    case R3D_DST_COLOR: return d; case R3D_INV_DST_COLOR: return 255-d;
    case R3D_SRC_COLOR: return c; case R3D_INV_SRC_COLOR: return 255-c;
    case R3D_DST_ALPHA: return da; default: return 255-da;
    }
}
static void precision_blend(const struct render3d_state *s,unsigned lo,unsigned hi,unsigned al,unsigned ah,
                             unsigned d,unsigned da,unsigned *low,unsigned *high)
{
    /* Interval arithmetic is conservative even for alpha*alpha and inverse
     * factors: every possible sampled source remains represented. */
    unsigned sl=255,sh=0,dl=255,dh=0;
    for (unsigned i=0;i<4;i++) {
        unsigned c=i&1 ? hi : lo,a=i&2 ? ah : al;
        unsigned sf=precision_factor(s->source,c,a,d,da),df=precision_factor(s->destination,c,a,d,da);
        if (sf<sl) sl=sf;
        if (sf>sh) sh=sf;
        if (df<dl) dl=df;
        if (df>dh) dh=df;
    }
    *low=(lo*sl+d*dl+127)/255; *high=(hi*sh+d*dh+127)/255;
    if (*low>255) *low=255;
    if (*high>255) *high=255;
}
struct precision_work {
    void *ctx; int (*checkpoint)(void *); int error; unsigned steps;
    /* fx-t34: the step count when the current pixel started, its bound
     * (0 = none) and whether a bound ended a search. */
    unsigned pixel_start, pixel_cap; bool capped;
    /* fx-t31 position allowance: the displacement (axis, step/steps) that
     * explained the previous pixel of this phase is tried first; a chip's
     * sample-position deviation changes slowly along a triangle. */
    bool hint_valid; unsigned hint_axis, hint_steps; int hint_s;
};
struct precision_position {
    int32_t uv[2][2]; unsigned lod[2]; struct precision_arithmetic arithmetic;
    struct precision_work *work;
};
static bool precision_expired(const struct precision_position *p)
{
    struct precision_work *w=p->work;
    if (!w || !w->checkpoint) return false;
    if (!w->error && !(w->steps++%16)) w->error=w->checkpoint(w->ctx);
    if (w->pixel_cap && w->steps-w->pixel_start>w->pixel_cap) w->capped=true;
    return w->error!=0 || (w->pixel_cap && w->capped);
}
static void precision_source(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
    const struct precision_position *p,const int32_t box[6][2],unsigned lower[4],unsigned upper[4])
{
    for (unsigned shift=0;shift<32;shift+=8) {
        unsigned lo=255,hi=255;
        for (unsigned stage=0;stage<2;stage++) {
            unsigned a,b;
            precision_mip_bounds(r[stage ? 4 : 2],&q->state.sampler[stage],p->uv[stage][0],p->uv[stage][1],
                                  shift,box,stage,&p->arithmetic,p->lod[stage],&a,&b);
            lo=(lo*a+127)/255; hi=(hi*b+127)/255;
        }
        lower[shift/8]=lo; upper[shift/8]=hi;
    }
}
static bool precision_outcome(const struct render3d_request *q,const unsigned lower[4],const unsigned upper[4],
                              uint32_t actual,bool rejected)
{
    bool possible=!q->state.alpha_test;
    if (q->state.alpha_test) for (unsigned a=lower[3];a<=upper[3];a++)
        possible|=precision_compare(a,q->state.alpha_ref,q->state.alpha_func)!=rejected;
    if (!possible) return false;
    if (rejected) return q->state.alpha_test;
    for (unsigned shift=0;shift<32;shift+=8) {
        unsigned lo=lower[shift/8],hi=upper[shift/8];
        if (q->state.blend) precision_blend(&q->state,lo,hi,lower[3],upper[3],
            q->clear_color>>shift&255,q->clear_color>>24,&lo,&hi);
        unsigned c=actual>>shift&255;
        if (c+PRECISION_COLOR_ALLOWANCE<lo || c>hi+PRECISION_COLOR_ALLOWANCE) return false;
    }
    return true;
}
/* Try exact filter-grid witnesses before subdivision. Half-channel rounding
 * planes can have zero measure and must not depend on hitting a random point. */
static bool precision_fit(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
    const struct precision_position *p,const int32_t box[6][2],uint32_t actual,bool rejected,unsigned phase)
{
    if (precision_expired(p)) return false;
    int32_t point[6][2]={{0}}; unsigned lower[4],upper[4];
    precision_source(q,r,p,point,lower,upper);
    if (precision_outcome(q,lower,upper,actual,rejected)) return true;
    if (!phase && (box[2][1] || box[5][1])) {
        for (int step=1;step<=14;step++) for (unsigned mask=1;mask<4;mask++)
        for (int sign=-1;sign<=1;sign+=2) {
            if (precision_expired(p)) return false;
            for (unsigned stage=0;stage<2;stage++) {
                int a=(mask&(1u<<stage)) ? sign*step : 0;
                if (a<box[stage*3+2][0]) a=box[stage*3+2][0];
                if (a>box[stage*3+2][1]) a=box[stage*3+2][1];
                point[stage*3+2][0]=point[stage*3+2][1]=a;
            }
            precision_source(q,r,p,point,lower,upper);
            if (precision_outcome(q,lower,upper,actual,rejected)) return true;
        }
    }
    precision_source(q,r,p,box,lower,upper);
    if (!precision_outcome(q,lower,upper,actual,rejected)) return false;
    if (!phase) return false;
    for (unsigned scale=0;scale<4;scale++) for (unsigned code=1;code<81;code++) {
        if (precision_expired(p)) return false;
        unsigned c=code;
        for (unsigned stage=0;stage<2;stage++) for (unsigned axis=0;axis<2;axis++) {
            unsigned digit=c%3; c/=3;
            int32_t offset=digit==1 ? -(128<<scale) : digit==2 ? 128<<scale : 0;
            point[stage*3+axis][0]=point[stage*3+axis][1]=offset;
        }
        precision_source(q,r,p,point,lower,upper);
        if (precision_outcome(q,lower,upper,actual,rejected)) return true;
    }
    if (phase==1) return false;
    uint32_t seed=0x12345678;
    for (unsigned trial=0;trial<512;trial++) {
        if (precision_expired(p)) return false;
        for (unsigned i=0;i<6;i++) {
            seed=seed*1664525u+1013904223u;
            int32_t radius=box[i][1];
            if (trial<256 && radius>(i%3==2 ? 4 : 512)) radius=i%3==2 ? 4 : 512;
            int32_t offset=(int32_t)((int64_t)(seed>>8)*(2*radius)/16777215)-radius;
            point[i][0]=point[i][1]=offset;
        }
        precision_source(q,r,p,point,lower,upper);
        if (precision_outcome(q,lower,upper,actual,rejected)) return true;
    }
    return false;
}
/* Bounds only prune. A positive result requires one common (u,v,LOD) per
 * stage for all RGBA channels, the alpha decision and the blended colour. */
static bool precision_search(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
    const struct precision_position *p,int32_t box[6][2],uint32_t actual,bool rejected,unsigned *budget,unsigned depth)
{
    if (!*budget || precision_expired(p)) return false;
    --*budget;
    int32_t point[6][2]; unsigned lower[4],upper[4];
    for (unsigned i=0;i<6;i++) point[i][0]=point[i][1]=box[i][0]+(box[i][1]-box[i][0])/2;
    precision_source(q,r,p,point,lower,upper);
    if (precision_outcome(q,lower,upper,actual,rejected)) return true;
    precision_source(q,r,p,box,lower,upper);
    if (!precision_outcome(q,lower,upper,actual,rejected) || depth==42) return false;
    unsigned axis=depth%6;
    for (unsigned i=0;i<6 && box[axis][0]==box[axis][1];i++) axis=(axis+1)%6;
    int32_t a=box[axis][0],b=box[axis][1],mid=a+(b-a)/2;
    if (a==b) return false;
    box[axis][1]=mid;
    bool found=precision_search(q,r,p,box,actual,rejected,budget,depth+1);
    box[axis][0]=mid+1; box[axis][1]=b;
    if (!found) found=precision_search(q,r,p,box,actual,rejected,budget,depth+1);
    box[axis][0]=a;
    return found;
}
static bool precision_pixel_controlled(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
                             unsigned x,unsigned y,uint32_t actual,unsigned z,unsigned delta,unsigned bits,
                             struct precision_work *work)
{
    if (bits<8 || bits>16 || delta<2) return false;
    /* Calibration geometry has integer-pixel corners and shared W. Products
     * are split before weighting at 1024x1024, |UV|<=16, W<=256. */
    unsigned width=r[0]->width,height=r[0]->height,first=0;
    int64_t w[3],xx=2*x+1,yy=2*y+1,area=(int64_t)4*width*height;
    if (xx*height+yy*width<=2*(int64_t)width*height) {
        w[1]=xx*2*height; w[2]=yy*2*width; w[0]=area-w[1]-w[2];
    } else {
        first=3; w[0]=(2*(int64_t)height-yy)*2*width;
        w[2]=(2*(int64_t)width-xx)*2*height; w[1]=area-w[0]-w[2];
    }
    struct precision_position p={.work=work};
    /* slope[stage][k][screen axis]: the coordinate's change over one pixel
     * step along screen x (0) or y (1), in Q16 base-level texels; the LOD
     * footprint and the position search below both read it. */
    int64_t slope[2][2][2]={{{0}}};
    int32_t step_uv[2][2][2]={{{0}}}; /* the same change in the Q24 normalized coordinate */
    for (unsigned stage=0;stage<2;stage++) {
        for (unsigned axis=0;axis<2;axis++) p.uv[stage][axis]=precision_coordinate(q,first,w,stage,axis);
        const struct render3d_resource *tex=r[stage ? 4 : 2];
        uint32_t rho=0;
        for (unsigned axis=0;axis<2;axis++) {
            int64_t neighbour[3];
            for (unsigned i=0;i<3;i++) {
                const struct render3d_vertex *a=&q->vertices[first+(i+1)%3],*b=&q->vertices[first+(i+2)%3];
                int64_t grad=axis ? (b->x-a->x)/65536 : (a->y-b->y)/65536;
                neighbour[i]=w[i]+4*grad;
            }
            for (unsigned k=0;k<2;k++) {
                int32_t diff=precision_coordinate(q,first,neighbour,stage,k)-p.uv[stage][k];
                step_uv[stage][k][axis]=diff;
                slope[stage][k][axis]=(int64_t)diff*(k ? tex->height : tex->width)/256;
                uint32_t footprint=(uint32_t)(((uint64_t)(diff<0 ? -diff : diff)*
                    (k ? tex->height : tex->width)+255)/256);
                if (footprint>rho) rho=footprint;
            }
        }
        if (q->state.sampler[stage].filter!=R3D_BILINEAR) p.lod[stage]=precision_lod(rho,tex->levels);
    }
    int32_t box[6][2];
    for (unsigned stage=0;stage<2;stage++) for (unsigned axis=0;axis<3;axis++) {
        /* Reserve two Q16/Q8 steps for rational recovery and log error. */
        int32_t radius=axis==2 ? CIUKI_R3D_LOD_DELTA_Q8-2 : delta-2;
        if (axis==2 && q->state.sampler[stage].filter==R3D_BILINEAR) radius=0;
        box[stage*3+axis][0]=-radius; box[stage*3+axis][1]=radius;
    }
    /* A rejected fragment (alpha test) keeps both attachments: the clear
     * colour with the clear depth is explained by a sample whose alpha
     * fails the test. That alpha is sampled like the colour, so the
     * position allowance below applies to the rejection as much as to a
     * drawn colour (fx-t31: 8bd6c88be searched drawn fragments only and
     * refused the fixture's -0.375 px chip at phase 10, 5:0, where the
     * moved sample's alpha fails GEQUAL 64 and the centre's passes). */
    bool rejected_candidate=actual==q->clear_color && z==q->clear_depth && q->state.alpha_test;
    bool drawn=!(z+1<q->vertices[0].z || z>q->vertices[0].z+1);
#define PRECISION_MODE(m) (struct precision_arithmetic){.bits=(m)<4 ? bits : (m)<8 ? (bits<=12 ? bits+4 : 16) : 0,\
        .rounded=((m)&2)!=0,.separable=((m)&1)!=0}
    /* 1. The cheap exact check at the pixel centre (the common case). */
    if (drawn || rejected_candidate) for (unsigned mode=0;mode<10;mode++) {
        if (precision_expired(&p)) return false;
        p.arithmetic=PRECISION_MODE(mode);
        if ((drawn && precision_fit(q,r,&p,box,actual,false,0)) ||
            (rejected_candidate && precision_fit(q,r,&p,box,actual,true,0))) return true;
    }
    /* 2. fx-t31, lead decision (T23 img31c BOOT.LOG 345/475: the chip's
     * phase-0 sample sat 0.4 and 0.7 pixel left of the reference's along
     * the interpolated axis, everything else exact; OpenGL 1.1 sections 3.5
     * and 3.8 leave rasterization and texture-coordinate interpolation
     * precision implementation-dependent and require no exact per-pixel
     * perspective division): a sample-position deviation of up to
     * PRECISION_POSITION_PX along one screen axis is accepted. Every
     * stage's coordinates move together by slope*delta (the allowed texel
     * error is the phase's local texels per pixel), the UV box keeps its
     * 1/16-texel width around the moved point, the LOD box, the alpha
     * decision (for a drawn and for a rejected fragment alike) and the
     * one-level colour allowance are unchanged. Filter
     * mode (phase 6 level count), mip selection and LOD bias (the
     * level-coded phase 23) and the texel centre (phase 6 at 640 pixels
     * per texel) are position-independent and stay strict. Moved points
     * lie at most PRECISION_POSITION_REACH apart, the reach of the fit's
     * grid witnesses, so a true position is always within a grid witness
     * of some candidate; the previous pixel's displacement is tried first,
     * the base arithmetic prunes the scan, and no bisection is needed. */
    if (drawn || rejected_candidate) {
        unsigned steps_of[2]={0,0};
        for (unsigned axis=0;axis<2;axis++) {
            int64_t steepest=0;
            for (unsigned stage=0;stage<2;stage++) for (unsigned k=0;k<2;k++) {
                int64_t g=slope[stage][k][axis]; if (g<0) g=-g;
                if (g>steepest) steepest=g;
            }
            if (!steepest) continue;
            unsigned steps=(unsigned)((steepest*PRECISION_POSITION_PX+PRECISION_POSITION_REACH-1)/PRECISION_POSITION_REACH);
            if (steps<4) steps=4;
            if (steps>PRECISION_POSITION_STEPS) steps=PRECISION_POSITION_STEPS;
            steps_of[axis]=steps;
        }
        for (unsigned pass=0;pass<2;pass++) for (unsigned axis=0;axis<2;axis++) {
            unsigned steps=steps_of[axis];
            if (!steps) continue;
            if (pass==0 && (!work || !work->hint_valid || work->hint_axis!=axis)) continue;
            int from=-(int)steps,to=(int)steps,centre=0;
            if (pass==0) { /* the hint, rescaled to this pixel's steps, and its neighbours */
                centre=(int)((int64_t)work->hint_s*(int64_t)steps/(int64_t)work->hint_steps);
                from=centre-1; to=centre+1;
                if (from<-(int)steps) from=-(int)steps;
                if (to>(int)steps) to=(int)steps;
            }
            /* fx-t34: the same candidates, nearest the centre (or the hint)
             * first. Acceptance is existential over this set, so only the
             * work changes: 54.8M -> 6.4M steps for phases 0-6 at 640x480
             * with the scalar reference as the chip (its witnesses lie a
             * few steps from the centre, which the old -steps..+steps scan
             * reached last). */
            int reach=to-centre>centre-from ? to-centre : centre-from;
            for (int n=0;n<=2*reach;n++) {
                int s=centre+((n&1) ? (n+1)/2 : -(n/2));
                if (s<from || s>to || !s) continue;
                if (precision_expired(&p)) return false;
                struct precision_position moved=p;
                for (unsigned stage=0;stage<2;stage++) for (unsigned k=0;k<2;k++)
                    moved.uv[stage][k]=p.uv[stage][k]+(int32_t)((int64_t)step_uv[stage][k][axis]*PRECISION_POSITION_PX*s/(int64_t)steps);
                moved.arithmetic=PRECISION_MODE(0);
                unsigned lower[4],upper[4]; precision_source(q,r,&moved,box,lower,upper);
                bool near=drawn;
                for (unsigned shift=0;shift<32 && near;shift+=8) {
                    unsigned lo=lower[shift/8],hi=upper[shift/8];
                    if (q->state.blend) precision_blend(&q->state,lo,hi,lower[3],upper[3],
                        q->clear_color>>shift&255,q->clear_color>>24,&lo,&hi);
                    unsigned c=actual>>shift&255;
                    if (c+PRECISION_NEAR_LEVELS<lo || c>hi+PRECISION_NEAR_LEVELS) near=false;
                }
                /* A rejected candidate prunes on its alpha alone: some alpha
                 * within the same three-level margin must fail the test. */
                bool near_rejected=false;
                if (rejected_candidate) {
                    unsigned lo=lower[3]>PRECISION_NEAR_LEVELS ? lower[3]-PRECISION_NEAR_LEVELS : 0;
                    unsigned hi=upper[3]+PRECISION_NEAR_LEVELS>255 ? 255 : upper[3]+PRECISION_NEAR_LEVELS;
                    for (unsigned a=lo;a<=hi && !near_rejected;a++)
                        near_rejected=!precision_compare(a,q->state.alpha_ref,q->state.alpha_func);
                }
#ifdef PRECISION_DEBUG
                fprintf(stderr,"axis %u s=%d/%u lower=%u,%u,%u,%u upper=%u,%u,%u,%u near=%d rejected=%d\n",axis,s,steps,
                    lower[3],lower[2],lower[1],lower[0],upper[3],upper[2],upper[1],upper[0],near,near_rejected);
#endif
                if (!near && !near_rejected) continue;
                for (unsigned fitphase=0;fitphase<2;fitphase++) for (unsigned mode=0;mode<10;mode++) {
                    moved.arithmetic=PRECISION_MODE(mode);
                    if ((near && precision_fit(q,r,&moved,box,actual,false,fitphase)) ||
                        (near_rejected && precision_fit(q,r,&moved,box,actual,true,fitphase))) {
                        if (work) { work->hint_valid=true; work->hint_axis=axis; work->hint_steps=steps; work->hint_s=s; }
                        return true;
                    }
                }
            }
        }
    }
    /* 3. The exhaustive exact check at the pixel centre (as before). */
    for (unsigned phase=0;phase<3;phase++) for (unsigned mode=0;mode<10;mode++) {
        if (precision_expired(&p)) return false;
        p.arithmetic=PRECISION_MODE(mode);
        unsigned budget=1024;
        if (rejected_candidate &&
            (precision_fit(q,r,&p,box,actual,true,phase) || (phase==2 && precision_search(q,r,&p,box,actual,true,&budget,0)))) return true;
        if (!drawn) continue;
        budget=1024;
        if (precision_fit(q,r,&p,box,actual,false,phase) || (phase==2 && precision_search(q,r,&p,box,actual,false,&budget,0))) return true;
    }
#undef PRECISION_MODE
    return false;
}
static inline bool precision_pixel(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
                             unsigned x,unsigned y,uint32_t actual,unsigned z,unsigned delta,unsigned bits)
{ return precision_pixel_controlled(q,r,x,y,actual,z,delta,bits,0); }
#endif
