/* Independent geometry oracle for pinned RandR composition and ownership.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ONE 65536
static struct xddx instance;
static unsigned allocations, refuse, live, points, matrices;
static void *allocate(void *ctx, unsigned long size)
{
    (void)ctx;
    if (++allocations == refuse) return NULL;
    void *p = calloc(1, size);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, unsigned long size)
{ (void)ctx; (void)size; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc=allocate, .free=release};
static const PictTransform identity = {.matrix={{ONE,0,0},{0,ONE,0},{0,0,ONE}}};
static const PictTransform clients[] = {
    {.matrix={{ONE,0,0},{0,ONE,0},{0,0,ONE}}},
    {.matrix={{2*ONE,ONE/4,3*ONE},{ONE/2,ONE,-2*ONE},{0,0,ONE}}},
    {.matrix={{-ONE,0,ONE/2},{0,2*ONE,-ONE/2},{0,0,ONE}}},
    {.matrix={{ONE,ONE/2,ONE/4},{-ONE/4,ONE,ONE/2},{ONE/16,-ONE/32,ONE}}},
    {.matrix={{ONE,0,-ONE},{0,ONE,ONE},{0,0,-2*ONE}}},
};
static void point(const struct pict_f_transform *t, long double x, long double y,
                   long double *out_x, long double *out_y)
{
    long double d=t->m[2][0]*x+t->m[2][1]*y+t->m[2][2];
    assert(d != 0);
    *out_x=(t->m[0][0]*x+t->m[0][1]*y+t->m[0][2])/d;
    *out_y=(t->m[1][0]*x+t->m[1][1]*y+t->m[1][2])/d;
}
static void close_to(long double a, long double b)
{ assert(fabsl(a-b) <= 1e-8L * (1+fabsl(b))); }
/* A geometric scatter, then the client's rational homography, then the
 * viewport. No multiplication/inversion routine from production is used. */
static void oracle(int w, int h, unsigned flags, int ox, int oy, const PictTransform *client,
                    int x, int y, long double *out_x, long double *out_y)
{
    int a=x, b=y, rw=w, rh=h;
    switch (flags & 15) {
    case RR_Rotate_0: break;
    case RR_Rotate_90: a=h-y; b=x; rw=h; rh=w; break;
    case RR_Rotate_180: a=w-x; b=h-y; break;
    case RR_Rotate_270: a=y; b=w-x; rw=h; rh=w; break;
    default: assert(0);
    }
    if (flags & RR_Reflect_X) a=rw-a;
    if (flags & RR_Reflect_Y) b=rh-b;
    int64_t d=(int64_t)client->matrix[2][0]*a+(int64_t)client->matrix[2][1]*b+client->matrix[2][2];
    assert(d);
    *out_x=(long double)((int64_t)client->matrix[0][0]*a+(int64_t)client->matrix[0][1]*b+client->matrix[0][2])/d+ox;
    *out_y=(long double)((int64_t)client->matrix[1][0]*a+(int64_t)client->matrix[1][1]*b+client->matrix[1][2])/d+oy;
}
static void composition(void)
{
    const int sizes[][2]={{1,1},{3,2},{7,11},{31,17},{800,600}};
    const int origins[][2]={{0,0},{-7,13},{271,-31},{32767,32767},{-32767,-32767}};
    for (unsigned size=0; size<sizeof(sizes)/sizeof(sizes[0]); size++)
    for (unsigned origin=0; origin<sizeof(origins)/sizeof(origins[0]); origin++)
    for (unsigned reflect=0; reflect<4; reflect++) for (unsigned turn=0; turn<4; turn++)
    for (unsigned kind=0; kind<=sizeof(clients)/sizeof(clients[0]); kind++) {
        RRTransformRec rr; RRTransformInit(&rr);
        const PictTransform *client=kind ? &clients[kind-1] : &identity;
        rr.transform=*client;
        /* Cached fields deliberately inconsistent: the checked boundary
         * must derive them from the fixed matrix, like SetCrtcTransform. */
        rr.f_transform.m[0][0]=NAN; rr.f_inverse.m[1][1]=INFINITY;
        unsigned flags=(1u<<turn)|(reflect<<4);
        PictTransform tf;
        struct pict_f_transform ff, fi;
        Bool needed;
        int w=sizes[size][0],h=sizes[size][1], ox=origins[origin][0],oy=origins[origin][1];
        Bool ok=xddx_transform_compute(ox,oy,w,h,flags,kind ? &rr : NULL,&tf,&ff,&fi,&needed);
        /* Projective compositions can lose rank in the fixed 16.16
         * overflow rescale at extreme viewport offsets. */
        if (!ok) { assert(origin>=3 && kind==4); RRTransformFini(&rr); continue; }
        matrices++;
        if (!kind || kind==1) {
            Bool expected=FALSE;
            for(int k=0;k<3;k++) {
                long double ax,ay;int sx=k==1,sy=k==2;
                oracle(w,h,flags,0,0,&identity,sx,sy,&ax,&ay);
                expected|=ax!=sx||ay!=sy;
            }
            assert(needed==expected);
        }
        for (int y=0; y<h; y+=(h>32 ? 53 : 1)) for (int x=0; x<w; x+=(w>32 ? 71 : 1)) {
            /* This homography's horizon is intentionally excluded only
             * when the exact denominator is zero; no float epsilon. */
            long double ex,ey,ax,ay,rx,ry;
            int a=x,b=y,rw=w,rh=h;
            switch (flags&15) {
            case RR_Rotate_90:a=h-y;b=x;rw=h;rh=w;break;
            case RR_Rotate_180:a=w-x;b=h-y;break;
            case RR_Rotate_270:a=y;b=w-x;rw=h;rh=w;break;
            }
            if(flags&RR_Reflect_X)a=rw-a;
            if(flags&RR_Reflect_Y)b=rh-b;
            if((int64_t)client->matrix[2][0]*a+(int64_t)client->matrix[2][1]*b+client->matrix[2][2]==0)continue;
            oracle(w,h,flags,ox,oy,client,x,y,&ex,&ey);
            point(&ff,x,y,&ax,&ay);close_to(ax,ex);close_to(ay,ey);
            point(&fi,ex,ey,&rx,&ry);close_to(rx,x);close_to(ry,y);
            /* Without viewport overflow, fixed composition is exact for
             * these binary-rational coefficients. */
            if(origin<3) {
                struct pict_f_transform fixed_float;
                for(int j=0;j<3;j++)for(int i=0;i<3;i++)fixed_float.m[j][i]=(double)tf.matrix[j][i]/ONE;
                point(&fixed_float,x,y,&rx,&ry);close_to(rx,ex);close_to(ry,ey);
            }
            points++;
        }
        RRTransformFini(&rr);
    }
    /* A client transform cancels rotation before the viewport: classify
     * the result, rather than the requested flags, as upstream does. */
    RRTransformRec rr; RRTransformInit(&rr);
    rr.transform=(PictTransform){.matrix={{0,ONE,0},{-ONE,0,7*ONE},{0,0,ONE}}}; /* R5: 90 degrees is h - y */
    PictTransform tf;struct pict_f_transform ff,fi;Bool active=TRUE;
    assert(xddx_transform_compute(9,11,3,7,RR_Rotate_90,&rr,&tf,&ff,&fi,&active));
    assert(!active&&tf.matrix[0][2]==9*ONE&&tf.matrix[1][2]==11*ONE);
    RRTransformFini(&rr);
}
static void unchanged(int x,int y,int w,int h,Rotation flags,RRTransformPtr rr)
{
    PictTransform tf,before;memset(&tf,0x5a,sizeof(tf));before=tf;
    struct pict_f_transform ff,fi,bf,bi;memset(&ff,0xa5,sizeof(ff));memset(&fi,0x5a,sizeof(fi));bf=ff;bi=fi;
    Bool active=7;
    assert(!xddx_transform_compute(x,y,w,h,flags,rr,&tf,&ff,&fi,&active));
    assert(!memcmp(&tf,&before,sizeof(tf))&&!memcmp(&ff,&bf,sizeof(ff))&&!memcmp(&fi,&bi,sizeof(fi))&&active==7);
}
static void invalid_and_overflow(void)
{
    for(unsigned flags=0;flags<256;flags++) {
        unsigned turn=flags&15;
        if(!turn||(turn&(turn-1))||(flags&~63u))unchanged(0,0,3,2,flags,NULL);
    }
    unchanged(INT_MIN,0,3,2,1,NULL);unchanged(0,INT_MAX,3,2,1,NULL);
    unchanged(-32768,0,3,2,1,NULL);unchanged(32768,0,3,2,1,NULL);
    unchanged(0,0,0,2,1,NULL);unchanged(0,0,3,-1,1,NULL);unchanged(0,0,32768,1,1,NULL);
    RRTransformRec rr;RRTransformInit(&rr);
    rr.transform.matrix[2][2]=0;unchanged(0,0,3,2,1,&rr);
    rr.transform=(PictTransform){.matrix={{INT_MIN,0,0},{0,INT_MAX,0},{0,0,ONE}}};
    /* Full-range identity comparisons may not overflow signed subtraction. */
    assert(!RRTransformEqual(&rr,NULL));
    PictTransform tf;struct pict_f_transform ff,fi;Bool active;
    assert(xddx_transform_compute(0,0,3,2,1,&rr,&tf,&ff,&fi,&active)&&active);
    rr.transform=(PictTransform){.matrix={{32767*ONE,0,0},{0,ONE/2,0},{ONE/2,0,ONE/2}}};
    /* Fixed multiplication overflows after a large viewport translation.
     * The maximum coefficient is 49150.5: integer abs would truncate it
     * and change the homogeneous normalization. */
    assert(xddx_transform_compute(32767,0,3,2,1,&rr,&tf,&ff,&fi,&active)&&active);
    assert(tf.matrix[0][0]==16384*ONE);
    long double normalized=(32767.0L/2)*16384/49150.5L;
    assert(tf.matrix[0][2]==(int32_t)floorl(normalized*ONE+0.5L));
    rr.transform=(PictTransform){.matrix={{ONE,0,0},{0,ONE,0},{INT_MAX,0,1}}};
    unchanged(32767,32767,3,2,1,&rr); /* homogeneous row lost in 16.16 rescale */
    rr.nparams=-1;unchanged(0,0,3,2,1,&rr);rr.nparams=0;
    assert(!RRTransformSetFilter(&rr,NULL,NULL,1,1,1));
    assert(!RRTransformSetFilter(&rr,NULL,NULL,-1,1,1));
    assert(!RRTransformSetFilter(&rr,NULL,NULL,INT_MAX,1,1));
    assert(!RRTransformSetFilter(&rr,NULL,NULL,0,-1,1));
    RRTransformFini(&rr);
    assert(!RRTransformCompute(2,3,7,11,RR_Rotate_0,NULL,NULL,NULL,NULL));
    assert(RRTransformCompute(2,3,7,11,RR_Rotate_90,NULL,NULL,NULL,NULL));
    assert(!instance.fault);
    memset(&tf,0x3c,sizeof(tf));PictTransform before=tf;
    assert(RRTransformCompute(0,0,0,0,0,NULL,&tf,NULL,NULL));
    assert(instance.fault&&!memcmp(&tf,&before,sizeof(tf)));
    instance.fault=NULL;
}
static void ownership(void)
{
    RRTransformInit(NULL);RRTransformFini(NULL);
    RRTransformRec a,b;RRTransformInit(&a);RRTransformInit(&b);
    assert(!memcmp(&a.transform,&identity,sizeof(identity))&&RRTransformEqual(&a,NULL)&&RRTransformEqual(NULL,NULL));
    xFixed params[]={ONE,2*ONE,ONE/4};
    a.transform=clients[1];
    assert(RRTransformSetFilter(&a,(void*)1,params,3,4,5));
    assert(a.params!=params&&a.width==4&&a.height==5);
    params[0]=0;assert(a.params[0]==ONE);
    unsigned held=live;
    refuse=allocations+1;assert(!RRTransformCopy(&b,&a));refuse=0;
    assert(RRTransformEqual(&b,NULL)&&live==held);
    assert(RRTransformCopy(&b,&a)&&RRTransformEqual(&a,&b)&&a.params!=b.params);
    RRTransformRec before=a;
    refuse=allocations+1;assert(!RRTransformSetFilter(&a,NULL,a.params,3,2,2));refuse=0;
    assert(!memcmp(&a,&before,sizeof(a)));
    assert(RRTransformCopy(&a,&a)&&RRTransformEqual(&a,&b));
    assert(RRTransformSetFilter(&a,(void*)2,a.params+1,2,1,2)&&a.params[0]==2*ONE);
    assert(!RRTransformEqual(&a,&b));
    b.params[0]++;assert(!RRTransformEqual(&a,&b));
    assert(RRTransformCopy(&a,NULL)&&RRTransformEqual(&a,NULL)&&!a.params&&!a.nparams);
    RRTransformFini(&a);RRTransformFini(&b);RRTransformFini(&a);RRTransformFini(&b);
    assert(!live);
    RRTransformInit(&a); RRTransformInit(&b);
    assert(RRTransformSetFilter(&a,(void*)1,params,3,4,5));
    assert(RRTransformCopy(&b,&a)&&!b.params&&!b.filter); /* identity canonicalization */
    a.transform=clients[1]; b.transform=clients[1];
    assert(RRTransformSetFilter(&a,NULL,NULL,0,0,0));
    assert(RRTransformEqual(&a,&b)); /* NULL zero-length parameters */
    RRTransformFini(&a); RRTransformFini(&b);
    /* CRTC records own both current and desired filter arrays; a callback
     * cannot leak either during normal CRTC destruction. */
    DevUnion privates[XDDX_SCRN_PRIVATES]={0};
    ScrnInfoRec scrn={.privates=privates};
    static const xf86CrtcConfigFuncsRec config_ops={0};
    static const xf86CrtcFuncsRec crtc_ops={0};
    xf86CrtcConfigInit(&scrn,&config_ops);
    xf86CrtcPtr crtc=xf86CrtcCreate(&scrn,&crtc_ops);assert(crtc);
    assert(RRTransformEqual(&crtc->transform,NULL)&&RRTransformEqual(&crtc->desiredTransform,NULL));
    assert(RRTransformSetFilter(&crtc->transform,(void*)1,params,3,1,1));
    assert(RRTransformSetFilter(&crtc->desiredTransform,(void*)1,params,3,1,1));
    xf86CrtcDestroy(crtc);
    xf86CrtcConfigPtr cfg=XF86_CRTC_CONFIG_PTR(&scrn);
    xfree(cfg->crtc);xfree(cfg);
    assert(!live);
}
int main(void)
{
    instance.sv=&services;xddx_current=&instance;
    ownership();composition();invalid_and_overflow();
    assert(!live);
    printf("xddx RandR transform: %u compositions, %u independent geometry/forward/inverse checks; ownership/OOM/overflow PASS\n",matrices,points);
    return 0;
}
