 /***************************************************************************\
|*                                                                           *|
|*       Copyright 1993-1999 NVIDIA, Corporation.  All rights reserved.      *|
|*                                                                           *|
|*     NOTICE TO USER:   The source code  is copyrighted under  U.S. and     *|
|*     international laws.  Users and possessors of this source code are     *|
|*     hereby granted a nonexclusive,  royalty-free copyright license to     *|
|*     use this code in individual and commercial software.                  *|
|*                                                                           *|
|*     Any use of this source code must include,  in the user documenta-     *|
|*     tion and  internal comments to the code,  notices to the end user     *|
|*     as follows:                                                           *|
|*                                                                           *|
|*       Copyright 1993-1999 NVIDIA, Corporation.  All rights reserved.      *|
|*                                                                           *|
|*     NVIDIA, CORPORATION MAKES NO REPRESENTATION ABOUT THE SUITABILITY     *|
|*     OF  THIS SOURCE  CODE  FOR ANY PURPOSE.  IT IS  PROVIDED  "AS IS"     *|
|*     WITHOUT EXPRESS OR IMPLIED WARRANTY OF ANY KIND.  NVIDIA, CORPOR-     *|
|*     ATION DISCLAIMS ALL WARRANTIES  WITH REGARD  TO THIS SOURCE CODE,     *|
|*     INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY, NONINFRINGE-     *|
|*     MENT,  AND FITNESS  FOR A PARTICULAR PURPOSE.   IN NO EVENT SHALL     *|
|*     NVIDIA, CORPORATION  BE LIABLE FOR ANY SPECIAL,  INDIRECT,  INCI-     *|
|*     DENTAL, OR CONSEQUENTIAL DAMAGES,  OR ANY DAMAGES  WHATSOEVER RE-     *|
|*     SULTING FROM LOSS OF USE,  DATA OR PROFITS,  WHETHER IN AN ACTION     *|
|*     OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,  ARISING OUT OF     *|
|*     OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOURCE CODE.     *|
|*                                                                           *|
|*     U.S. Government  End  Users.   This source code  is a "commercial     *|
|*     item,"  as that  term is  defined at  48 C.F.R. 2.101 (OCT 1995),     *|
|*     consisting  of "commercial  computer  software"  and  "commercial     *|
|*     computer  software  documentation,"  as such  terms  are  used in     *|
|*     48 C.F.R. 12.212 (SEPT 1995)  and is provided to the U.S. Govern-     *|
|*     ment only as  a commercial end item.   Consistent with  48 C.F.R.     *|
|*     12.212 and  48 C.F.R. 227.7202-1 through  227.7202-4 (JUNE 1995),     *|
|*     all U.S. Government End Users  acquire the source code  with only     *|
|*     those rights set forth herein.                                        *|
|*                                                                           *|
 \***************************************************************************/

#ifndef MESA31
#error "The nv driver now requires Mesa 3.1 or higher"
#endif

/*
 * RIVA includes from X server.
 */
/* temp hack to maybe make things cleaner, and avoid including nv_local.h,
 * which then needs a WHOLE LOT MORE includes added
 */
#define U032 CARD32
#define U016 CARD16
#define U008 CARD8

#include "riva_hw.h"
/*
 * Buffer types for rivaBufferOffset[]
 */
#define RIVA_FRONT_BUFFER       0
#define RIVA_BACK_BUFFER        1
#define RIVA_DEPTH_BUFFER       2
#define RIVA_TEXTURE_BUFFER     3
#define RIVA_CACHE_BUFFER       4
/*
 * !!! This is the same variable !!!
 */
#define rivaReload3D    rivaRendered2D
/*
 * Sync get/put pixel with HW.
 */
extern int rivaSyncPix;
/*
 * Current 3D state context.
 */
typedef struct riva_tri03_ctx
{
    unsigned                  texFormat;
    unsigned                  texFilter;
    unsigned                  triControl;
    unsigned                  triControlPass2;
    unsigned                  triFogColor;
    unsigned                  triAlphaTest;
} RIVA_TRI03_CTX;
typedef struct riva_tri05_ctx
{
    unsigned                  texColorKey;
    unsigned                  texFormat;
    unsigned                  texFilter;
    unsigned                  triBlend;
    unsigned                  triControl;
    unsigned                  triFogColor;
} RIVA_TRI05_CTX;
typedef struct riva_3d_ctx
{
    struct gl_texture_object *texObj;
    unsigned                  texOffset;
    union
    {
        RIVA_TRI03_CTX        tri03;
        RIVA_TRI05_CTX        tri05;
    } triContext;
    unsigned                  modeMask;
    float                     sAdjust;
    float                     tAdjust;
    int                       bufRender;
    unsigned short            VCache[16];
    int                       NumCtxs;
    int                       SimpleClip;
    float                     xyAdjust;
    unsigned                  BugFix;
    float                     InvWScale;
} RIVA_3D_CTX;
extern RIVA_3D_CTX rivaContext;


#define RIVA_VCACHE_MASK        0x07
#define NV4_Z_ENABLE_BUG        0x00000001
#define NV4_ALPHATEST_BUG       0x00000002

/*
 * Some cool macros for use during texture swizzling.
 */
#define RIVA_U_INC(uu)          (((uu) + 0xAAAAAAAB) & 0x55555555)
#define RIVA_U_INC2(uu)         (((uu) + 0xAAAAAAAC) & 0x55555555)
#define RIVA_V_INC(vv)          (((vv) + 0x55555556) & 0xAAAAAAAA)
#define RIVA_UV_OFFSET(vv,uu)   ((vv)|(uu))
/*
 * More cool texture swizzling macros for non-square texture support.
 */
#define RIVA_U_INC_MASK(i, m, lh)                           \
{                                                           \
    m = ((1 << (2 * lh)) - 1);                              \
    i = (0xAAAAAAAA & m) + 1;                               \
    m = (0x55555555 & m) | (~m);                            \
}
#define RIVA_U_INC2_MASK(i1, i2, m, lh)                     \
{                                                           \
    m = ((1 << (2 * lh)) - 1);                              \
    i1 = (0xAAAAAAAA & m) + 1;                              \
    i2 = (0xAAAAAAAA & m) + 2;                              \
    m = (0x55555555 & m) | (~m);                            \
}
#define RIVA_V_INC_MASK(i, m, lw)                           \
{                                                           \
    m = ((1 << (2 * lw)) - 1);                              \
    i = (0x55555555 & m) + 1;                               \
    m = (0xAAAAAAAA & m) | (~m);                            \
}
#define RIVA_UV_INC(uv,i,m)     (((uv) + i) & m)
/*
 * HW macros.
 */
#define RIVA_CLIP3D(scrnnum,xx1, yy1, xx2, yy2)                                             \
{                                                                                   \
riva_sinfo[scrnnum].rivaReload3D=1;                                                                     \
RIVA_FIFO_FREE(*riva_sinfo[scrnnum].riva,Clip,2);                                                        \
riva_sinfo[scrnnum].riva->Clip->TopLeft     = ((yy1)     << 16) | (xx1);                                 \
riva_sinfo[scrnnum].riva->Clip->WidthHeight = ((yy2-yy1) << 16) | (xx2-xx1);                            \
}
#define RIVA_STATE3D_03(scrnnum, t0, t1, t2, fc, cc, at)                                     \
{                                                                                   \
RIVA_FIFO_FREE(*riva_sinfo[scrnnum].riva,Tri03,6);                                                       \
riva_sinfo[scrnnum].riva->Tri03->TextureOffset = t0;                                                     \
riva_sinfo[scrnnum].riva->Tri03->TextureFormat = t1;                                                     \
riva_sinfo[scrnnum].riva->Tri03->TextureFilter = t2;                                                     \
riva_sinfo[scrnnum].riva->Tri03->FogColor      = fc;                                                     \
riva_sinfo[scrnnum].riva->Tri03->Control       = cc;                                                     \
riva_sinfo[scrnnum].riva->Tri03->AlphaTest     = at;                                                     \
if (rivaContext.BugFix & NV4_Z_ENABLE_BUG)                                          \
{                                                                                   \
    RivaSync(scrnnum);                                                                         \
    riva_sinfo[scrnnum].riva->PGRAPH[0x00000818/4] |= 0x00004000;                                        \
}                                                                                   \
}
#define DEPTH_UNSCALE   (1.0F/(float)DEPTH_SCALE)
#define RIVA_VERTEX3D_03(scrnnum,fi, argb, xx, yy, zz, mm, ss, tt)                          \
{                                                                                   \
RIVA_FIFO_FREE(*riva_sinfo[scrnnum].riva,Tri03,8);                                                       \
riva_sinfo[scrnnum].riva->Tri03->FogAndIndex = fi;                                                       \
riva_sinfo[scrnnum].riva->Tri03->Color       = argb;                                                     \
riva_sinfo[scrnnum].riva->Tri03->ScreenX     = xx;                                                       \
riva_sinfo[scrnnum].riva->Tri03->ScreenY     = yy;                                                       \
riva_sinfo[scrnnum].riva->Tri03->ScreenZ     = (zz)*DEPTH_UNSCALE;                                       \
riva_sinfo[scrnnum].riva->Tri03->EyeM        = mm;                                                       \
riva_sinfo[scrnnum].riva->Tri03->TextureS    = (ss) - rivaContext.sAdjust;                               \
riva_sinfo[scrnnum].riva->Tri03->TextureT    = (tt) - rivaContext.tAdjust;                               \
}
#define RIVA_STATE3D_05(scrnnum, ck, t0, t1, t2, bb, cc, fc)                                 \
{                                                                                   \
RIVA_FIFO_FREE(*riva_sinfo[scrnnum].riva,Tri05,7);                                                       \
/*ErrorF("cc = %d, t0 = %d, t1 = %d, t2 = %d\n", cc, t0, t1, t2);*/ \
riva_sinfo[scrnnum].riva->Tri05->ColorKey      = ck;                                                     \
riva_sinfo[scrnnum].riva->Tri05->TextureOffset = t0;                                                     \
riva_sinfo[scrnnum].riva->Tri05->TextureFormat = t1;                                                     \
riva_sinfo[scrnnum].riva->Tri05->TextureFilter = t2;                                                     \
riva_sinfo[scrnnum].riva->Tri05->Blend         = bb;                                                     \
riva_sinfo[scrnnum].riva->Tri05->Control       = cc;                                                     \
riva_sinfo[scrnnum].riva->Tri05->FogColor      = fc;                                                     \
}
#define RIVA_VERTEX3D_05(scrnnum,ii, xx, yy, zz, mm, argb, spec, ss, tt)                    \
{                                                                                   \
RIVA_FIFO_FREE(*riva_sinfo[scrnnum].riva,Tri05,8);                                                       \
/*ErrorF("vertex3d, ii = %d, xx = %g, yy = %g, zz = %g\n", ii, xx, yy, (zz)*DEPTH_UNSCALE);*/ \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].ScreenX  = xx;                                               \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].ScreenY  = yy;                                               \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].ScreenZ  = (zz)*DEPTH_UNSCALE;                               \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].EyeM     = mm;                                               \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].Color    = argb;                                             \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].Specular = spec;                                             \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].TextureS = ss;                                               \
riva_sinfo[scrnnum].riva->Tri05->Vertex[ii].TextureT = tt;                                               \
}
#define RIVA_DRAWTRI3D_05(scrnnum,v0, v1, v2)                                               \
{                                                                                   \
RIVA_FIFO_FREE(*riva_sinfo[scrnnum].riva,Tri05,1);                                                       \
/*ErrorF("drawtri3d, v2 = %d, v1 = %d, v0 = %d\n", v2, v1, v0);*/ \
riva_sinfo[scrnnum].riva->Tri05->DrawTriangle3D = (((v2)<<8)|((v1)<<4)|(v0));                            \
}
/*
 * Get 1.0/W out of win coordinatea.
 */
#define INV_W(vv)   VB->Win.data[vv][3] * rivaContext.InvWScale
/*
 * Fast float->int conversions.
 */
#define RivaFloatToInt(intbits, fp)                                                 \
{                                                                                   \
    GLfloat fpbits  = fp + 8388608.0F;                                              \
    intbits = (*(GLint *)&fpbits & 0x80000000)                                      \
            ? -(*(GLint *)&fpbits & 0x007FFFFF) : *(GLint *)&fpbits & 0x007FFFFF;   \
}
#define RivaFloatToUInt(intbits, fp)                                                \
{                                                                                   \
    GLfloat fpbits  = fp + 8388608.0F;                                              \
    intbits = *(GLint *)&fpbits & 0x007FFFFF;                                       \
}
/*
 * Link for hooking accelerated funcitons.
 */
void      RivaPointsNOP(GLcontext *, GLuint, GLuint);
void      RivaPoints3D03(GLcontext *, GLuint, GLuint);
void      RivaAAPoints3D03(GLcontext *, GLuint, GLuint);
void      Riva2PassPoints3D03(GLcontext *, GLuint, GLuint);
void      RivaPoints3D05(GLcontext *, GLuint, GLuint);
void      RivaAAPoints3D05(GLcontext *, GLuint, GLuint);
void      RivaLineNOP(GLcontext *, GLuint, GLuint, GLuint);
void      RivaLine3D03(GLcontext *, GLuint, GLuint, GLuint);
void      RivaAALine3D03(GLcontext *, GLuint, GLuint, GLuint);
void      Riva2PassLine3D03(GLcontext *, GLuint, GLuint, GLuint);
void      RivaLine3D05(GLcontext *, GLuint, GLuint, GLuint);
void      RivaAALine3D05(GLcontext *, GLuint, GLuint, GLuint);
void      RivaTriangleNOP(GLcontext *, GLuint, GLuint, GLuint, GLuint);
void      RivaTriangle3D03(GLcontext *, GLuint, GLuint, GLuint, GLuint);
void      Riva2PassTriangle3D03(GLcontext *, GLuint, GLuint, GLuint, GLuint);
void      RivaTriangle3D05(GLcontext *, GLuint, GLuint, GLuint, GLuint);
GLboolean RivaRenderVB(GLcontext *, GLboolean);
void      RivaUpdateState03(GLcontext *ctx);
void      RivaUpdateState05(GLcontext *ctx);
void      RivaSwapBuffers(XSMesaBuffer);
void      RivaSync(int snum);
void      RivaPutPixel(GLXImage *,int x, int y, unsigned long pixel);

GLboolean nvInitGLX(int);
GLboolean nvInitVisuals(VisualPtr *, DepthPtr *, int *, int *, int *, VisualID *, unsigned long, int);

