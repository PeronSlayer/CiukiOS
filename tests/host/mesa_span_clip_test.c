/* SPDX-License-Identifier: MIT
 * Complete pinned Mesa span unit, standalone: no Mesa library is linked.
 * Poison inactive interpolants; check independently known clipped samples.
 */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include CIUKI_MESA_SPAN_SOURCE

/* No invalid format/problem path is expected in these standalone cases. */
void _mesa_problem(const struct gl_context *context,const char *format,...)
{
    (void)context; (void)format;
    abort();
}

static struct gl_context ctx;
static struct gl_framebuffer fb;
static SWcontext sw;
static SWspan span;
static SWspanarrays *arrays;

static void setup(unsigned end)
{
    memset(&ctx,0,sizeof(ctx)); memset(&fb,0,sizeof(fb));
    memset(&sw,0,sizeof(sw)); memset(&span,0,sizeof(span));
    memset(arrays,0,sizeof(*arrays));
    ctx.DrawBuffer=&fb; ctx.swrast_context=&sw;
    fb._Xmin=2; fb._Xmax=8; fb._Ymin=0; fb._Ymax=1;
    span.x=0; span.y=0; span.end=end; span.array=arrays;
    arrays->ChanType=GL_UNSIGNED_BYTE;
}
static void inactive(void)
{
    setup(8); span.arrayMask=SPAN_RGBA;
    span.red=span.redStep=span.green=span.greenStep=INT_MIN;
    span.blue=span.blueStep=span.alpha=span.alphaStep=INT_MIN;
    span.index=span.indexStep=span.z=span.zStep=INT_MIN;
    span.intTex[0]=span.intTex[1]=span.intTexStep[0]=span.intTexStep[1]=INT_MIN;
    assert(clip_span(&ctx,&span));
    assert(span.x==2 && span.end==6 && span.leftClip==2);
    assert(span.red==INT_MIN && span.green==INT_MIN && span.blue==INT_MIN && span.alpha==INT_MIN);
    assert(span.z==INT_MIN && span.index==INT_MIN && span.intTex[0]==INT_MIN && span.intTex[1]==INT_MIN);
}
static void overlapping(void)
{
    setup(8); span.arrayMask=SPAN_RGBA|SPAN_Z|SPAN_MASK;
    span.arrayAttribs=FRAG_BIT_COL0;
    for(unsigned i=0;i<8;i++) {
        arrays->mask[i]=i&1; arrays->z[i]=i*3;
        arrays->rgba8[i][0]=(GLubyte)(i*11);
        arrays->attribs[FRAG_ATTRIB_COL0][i][0]=(float)i;
    }
    assert(clip_span(&ctx,&span));
    for(unsigned i=0;i<6;i++) {
        assert(arrays->mask[i]==((i+2)&1) && arrays->z[i]==(i+2)*3);
        assert(arrays->rgba8[i][0]==(i+2)*11);
        assert(arrays->attribs[FRAG_ATTRIB_COL0][i][0]==(float)(i+2));
    }
}
static void fixed(void)
{
    setup(8); span.interpMask=SPAN_RGBA|SPAN_Z;
    fb.Visual.depthBits=16;
    span.red=10*2048; span.green=20*2048; span.blue=30*2048; span.alpha=40*2048;
    span.redStep=span.greenStep=span.blueStep=span.alphaStep=2*2048;
    span.z=100*2048; span.zStep=3*2048;
    span.attrStart[FRAG_ATTRIB_COL0][0]=.25f;
    span.attrStepX[FRAG_ATTRIB_COL0][0]=.5f;
    assert(clip_span(&ctx,&span));
    assert(span.attrStart[FRAG_ATTRIB_COL0][0]==.25f); /* flags are not attribute bits */
    interpolate_int_colors(&ctx,&span); _swrast_span_interpolate_z(&ctx,&span);
    for(unsigned i=0;i<6;i++) {
        assert(arrays->rgba8[i][0]==14+i*2 && arrays->rgba8[i][1]==24+i*2);
        assert(arrays->rgba8[i][2]==34+i*2 && arrays->rgba8[i][3]==44+i*2);
        assert(arrays->z[i]==106+i*3);
    }
}
static void floating(void)
{
    setup(3); span.interpMask=SPAN_RGBA; arrays->ChanType=GL_FLOAT;
    sw._NumActiveAttribs=1; sw._ActiveAttribs[0]=FRAG_ATTRIB_COL0;
    span.attrStart[FRAG_ATTRIB_WPOS][3]=1;
    span.attrStepX[FRAG_ATTRIB_WPOS][3]=.5f;
    span.attrStart[FRAG_ATTRIB_COL0][0]=.25f;
    span.attrStart[FRAG_ATTRIB_COL0][1]=.5f;
    span.attrStart[FRAG_ATTRIB_COL0][2]=.75f;
    span.attrStart[FRAG_ATTRIB_COL0][3]=1;
    span.attrStepX[FRAG_ATTRIB_COL0][0]=.25f;
    assert(clip_span(&ctx,&span));
    assert(span.attrStart[FRAG_ATTRIB_WPOS][3]==1 && span.attrStart[FRAG_ATTRIB_COL0][0]==.25f);
    interpolate_active_attribs(&ctx,&span,FRAG_BIT_COL0);
    const GLfloat *v=arrays->attribs[FRAG_ATTRIB_COL0][0];
    assert(v[0]==.375f && v[1]==.25f && v[2]==.375f && v[3]==.5f);
}
static void wide(void)
{
    setup(3); span.interpMask=SPAN_RGBA|SPAN_Z;
    span.red=span.green=span.blue=span.alpha=span.z=INT_MIN;
    span.redStep=span.greenStep=span.blueStep=span.alphaStep=span.zStep=1073750016;
    /* The product exceeds INT_MAX, but the visible result is exactly
     * eight in 21.11. An initialized extrapolant also needs wide math. */
    assert(clip_span(&ctx,&span));
    assert(span.red==8*2048 && span.green==8*2048 && span.blue==8*2048);
    assert(span.alpha==8*2048 && span.z==8*2048);
}
static void edges(void)
{
    setup(2); assert(!clip_span(&ctx,&span) && !span.end);
    setup(8); span.x=8; assert(!clip_span(&ctx,&span) && !span.end);
    setup(8); span.y=1; assert(!clip_span(&ctx,&span) && !span.end);
    setup(10); span.x=2; assert(clip_span(&ctx,&span) && span.end==6 && !span.leftClip);
}
int main(int argc,char **argv)
{
    arrays=calloc(1,sizeof(*arrays)); assert(arrays);
    if(argc==2 && !strcmp(argv[1],"inactive")) inactive();
    else if(argc==2 && !strcmp(argv[1],"overlap")) overlapping();
    else { inactive(); overlapping(); fixed(); floating(); wide(); edges(); }
    free(arrays);
    puts("Mesa span clipping: inactive fields, overlap, fixed RGBA/Z, float/reciprocal W once and edges PASS");
    return 0;
}
