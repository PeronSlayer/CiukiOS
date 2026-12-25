#define FAKESNUM 0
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

#include <stdlib.h>

/*
 * X includes.
 */
#include "X.h"
#include "Xproto.h"
#include "windowstr.h"
#include "xsmesaP.h" /* has hacks for GC */

#include "xf86.h"
#include "xf86Priv.h"
#include "xaa.h"

/*
 * Mesa includes.
 */
#include "context.h"
#include "depth.h"
#include "macros.h"
#include "texstate.h"
#include "triangle.h"
#include "vb.h"
#include "types.h"
#include "vbxform.h"
#include "dd.h"
/*
 * GLX includes.
 */
#include "glx_config.h"
#include "hwlog.h"
#include "glx_log.h"
#include "glx_symbols.h"
/*
 * Riva includes.
 */
#include "compiler.h" /* for mem_barrier define */
#include "riva_glx.h"
#include "riva_symbols.h"
#include "riva_tex.h"

/*
 * Riva 3D context.
 */
RIVA_3D_CTX rivaContext;
/*
 * Sync flag for put/get pix.
 */
int rivaSyncPix;
/*
 * Blend equation conversion table.
 */
#define RIVA_SRCNORM_SRCA_DESTC_SRCC        0x00000100
#define RIVA_SRCNORM_SRCA_ZERO_SRCC         0x40000100
#define RIVA_SRCNORM_SRCA_DESTC_ZERO        0x80000100
#define RIVA_SRCNORM_SRCA_ZERO_ZERO         0xC0000100
#define RIVA_SRCNORM_DESTC_DESTC_SRCC       0x20000100
#define RIVA_SRCNORM_DESTC_ZERO_SRCC        0x60000100
#define RIVA_SRCNORM_DESTC_DESTC_ZERO       0xA0000100
#define RIVA_SRCNORM_ADD_WITH_SATURATION    0x10000000
#define RIVA_COLORINV_SRCA_DESTC_ZERO       0x80000500
#define RIVA_COLORINV_DESTC_DESTC_SRCC      0x20000500
#define RIVA_COLORINV_DESTC_ZERO_SRCC       0x60000500
#define RIVA_COLORINV_ADD_WITH_SATURATION   0x10000500
#define RIVA_ALPHAINV_SRCA_DESTC_SRCC       0x00000900
#define RIVA_ALPHAINV_SRCA_ZERO_SRCC        0x40000900
#define RIVA_ALPHAINV_SRCA_DESTC_ZERO       0x80000900
#define RIVA_ALPHAINV_DESTC_DESTC_SRCC      0x20000900
#define RIVA_ALPHA1_SRCA_DESTC_SRCC         0x00000D00
#define RIVA_ALPHA1_SRCA_ZERO_SRCC          0x40000D00
#define RIVA_SRCALPHA_ONE_4444              0x00000100
#define RIVA_BLEND_DEFAULT                  RIVA_ALPHA1_SRCA_ZERO_SRCC
#define RIVA_NO_BLEND_DEFAULT               RIVA_ALPHA1_SRCA_ZERO_SRCC
#define RIVA_NO_SECOND_PASS                 0xFFFFFFFF
unsigned long rivaBlendXlate[11][11][2] =
{
    {
        {RIVA_SRCNORM_SRCA_ZERO_ZERO,             RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_ALPHAINV_SRCA_DESTC_ZERO,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_SRCA_DESTC_ZERO,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},  
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_NO_SECOND_PASS},  
        {RIVA_COLORINV_SRCA_DESTC_ZERO,           RIVA_SRCNORM_DESTC_DESTC_ZERO},
    },
    {
        {RIVA_ALPHA1_SRCA_ZERO_SRCC,              RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_ALPHAINV_SRCA_DESTC_ZERO,           RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_SRCNORM_SRCA_DESTC_ZERO,            RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_ALPHAINV_SRCA_DESTC_SRCC},
    },
    {
        {RIVA_ALPHA1_SRCA_DESTC_SRCC,             RIVA_SRCNORM_DESTC_ZERO_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_DESTC_ZERO_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_ALPHAINV_SRCA_DESTC_SRCC},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_DESTC_ZERO_SRCC},
    },
    {
        {RIVA_ALPHA1_SRCA_DESTC_SRCC,             RIVA_COLORINV_DESTC_ZERO_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_COLORINV_ADD_WITH_SATURATION,       RIVA_SRCNORM_DESTC_ZERO_SRCC},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_COLORINV_DESTC_ZERO_SRCC},  
        {RIVA_COLORINV_SRCA_DESTC_ZERO,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_SRCA_DESTC_ZERO,            RIVA_NO_SECOND_PASS},  
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_SRCNORM_DESTC_DESTC_SRCC},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
    },
    {
        {RIVA_SRCNORM_SRCA_ZERO_SRCC,             RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_SRCNORM_SRCA_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_COLORINV_SRCA_DESTC_ZERO},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_COLORINV_SRCA_DESTC_ZERO},
    },
    {
        {RIVA_ALPHAINV_SRCA_ZERO_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_ALPHAINV_SRCA_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_ALPHAINV_SRCA_DESTC_SRCC},  
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_SRCA_DESTC_ZERO},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_ALPHAINV_SRCA_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_ALPHAINV_SRCA_DESTC_SRCC},  
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_ALPHAINV_SRCA_DESTC_SRCC}, 
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_ALPHAINV_SRCA_DESTC_SRCC},
    },
    {
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_COLORINV_ADD_WITH_SATURATION,       RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_NO_SECOND_PASS},  
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},  
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_SRCNORM_DESTC_DESTC_SRCC},  
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_SRCNORM_SRCA_DESTC_SRCC},
    },
    {
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_NO_SECOND_PASS},  
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},  
        {RIVA_ALPHAINV_SRCA_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_SRCNORM_DESTC_DESTC_SRCC},  
        {RIVA_COLORINV_ADD_WITH_SATURATION,       RIVA_SRCNORM_DESTC_ZERO_SRCC},
    },
    {
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_ALPHAINV_DESTC_DESTC_SRCC,          RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_DESTC_SRCC,           RIVA_NO_SECOND_PASS},
    },
    {
        {RIVA_COLORINV_ADD_WITH_SATURATION,       RIVA_SRCNORM_DESTC_DESTC_ZERO},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},  
        {RIVA_ALPHA1_SRCA_ZERO_SRCC,              RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_COLORINV_DESTC_ZERO_SRCC},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_COLORINV_SRCA_DESTC_ZERO},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_SRCA_DESTC_ZERO},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_DESTC_DESTC_SRCC},
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_SRCNORM_DESTC_DESTC_SRCC},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_ADD_WITH_SATURATION},
        {RIVA_ALPHAINV_SRCA_ZERO_SRCC,            RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_SRCNORM_SRCA_DESTC_SRCC},
    },
    {
        {RIVA_SRCNORM_SRCA_ZERO_SRCC,             RIVA_SRCNORM_DESTC_DESTC_ZERO},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_DESTC_ZERO_SRCC,            RIVA_SRCNORM_SRCA_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_DESTC_SRCC,          RIVA_NO_SECOND_PASS},  
        {RIVA_SRCNORM_ADD_WITH_SATURATION,        RIVA_COLORINV_SRCA_DESTC_ZERO},
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},  
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},
        {RIVA_COLORINV_DESTC_ZERO_SRCC,           RIVA_SRCNORM_SRCA_DESTC_SRCC},  
        {RIVA_SRCNORM_SRCA_DESTC_SRCC,            RIVA_NO_SECOND_PASS},
        {RIVA_SRCNORM_DESTC_DESTC_ZERO,           RIVA_SRCNORM_SRCA_DESTC_SRCC}, 
        {RIVA_COLORINV_SRCA_DESTC_ZERO,           RIVA_SRCNORM_DESTC_DESTC_SRCC},
    }
};
/***************************************
 * Mesa's Driver Functions
 ***************************************/
static void RivaRenderStart( GLcontext *ctx)
{
	riva_sinfo[FAKESNUM].rivaReload3D = 1; 
	return;
}
         
static void RivaRenderFinish( GLcontext *ctx)
{
	riva_sinfo[FAKESNUM].rivaReload3D = 1; 
	return;
}

static void RivaNearFar( GLcontext *ctx, GLfloat nearVal, GLfloat farVal )
{  
#define INVWMAX 128.0F

    rivaContext.InvWScale = 1.0;
    if (nearVal > 0) { 
        int exp2;   
        if (frexp(INVWMAX * nearVal,&exp2) != 0) {
            if (exp2 >= 2) {
                rivaContext.InvWScale = 1 << (exp2-1);
            } else if (exp2 <= 0) {
                rivaContext.InvWScale = 1.0 / (1 << (-exp2+1));
            }          
        }               
    }
}


/*
 * String identifier.
 */
static const char *RivaString(void)
{
    static char string[20];
    sprintf(string, "NVIDIA RIVA %ld.%ld\n",riva_sinfo[FAKESNUM].riva->Version >> 16,riva_sinfo[FAKESNUM].riva->Version & 0xFFFF);
    return (string);
}
/*
 * Parameters 
 */
static GLint RivaGetParameteri(const GLcontext *ctx, GLint param)
{
    switch (param) {  

    case DD_HAVE_HARDWARE_FOG:
        return 1;
    default:
        return -1; /* Should I really return 0? */
    }
}
static GLboolean RivaSetBuffer ( GLcontext *ctx, GLenum mode )
{
    XSMesaContext xsmesa = (XSMesaContext) ctx->DriverCtx;

    hwMsg(1,"RivaSetBuffer called\n");

    if (mode == GL_FRONT || !xsmesa->xsm_buffer->db_state)
    {
        /*
         * Set front buffer rendering.
         */
        xsmesa->xsm_buffer->buffer = xsmesa->xsm_buffer->frontbuffer;
        xsmesa_setup_DD_pointers(ctx);
        if (riva_sinfo[FAKESNUM].riva->Architecture == NV_ARCH_03)
            RivaUpdateState03(ctx);
        else
            RivaUpdateState05(ctx);
        return ((mode == GL_FRONT) ? GL_TRUE : GL_FALSE);
    }
    else
    {
        /*
         * Set back buffer rendering.
         */
        if (xsmesa->xsm_buffer->backpixmap)
        {
            xsmesa->xsm_buffer->buffer = (DrawablePtr)xsmesa->xsm_buffer->backpixmap;
        }
        else if (xsmesa->xsm_buffer->backimage)
        {
            xsmesa->xsm_buffer->buffer = None;
        }
        xsmesa_setup_DD_pointers(ctx);
        if (riva_sinfo[FAKESNUM].riva->Architecture == NV_ARCH_03)
            RivaUpdateState03(ctx);
        else
            RivaUpdateState05(ctx);
        return (GL_TRUE);
    }
}
/*
 * Pipeline flush stuff.
 */
static void RivaFinish ( GLcontext *ctx )
{
    RivaSync(FAKESNUM);
}
static void RivaFlush ( GLcontext *ctx )
{
    RivaSync(FAKESNUM);
}

/*
 * Buffer operations.
 */
/* clear buffer for old old type card only. */
static GLbitfield RivaClearBuffers03
(
    GLcontext *ctx,
    GLbitfield mask,
    GLboolean all,
    GLint x,
    GLint y,
    GLint width,
    GLint height
) 
{
    int           nclipRects, red, green, blue, color24, color16, control, clearmask;
    float         depth;
    BoxPtr        pclipRect;
    BoxRec        clearRect, intersectRect;
    XSMesaContext xsmesa = (XSMesaContext)ctx->DriverCtx;
    WindowPtr     pwin   = (WindowPtr)(xsmesa->xsm_buffer->frontbuffer);

    RivaFloatToUInt(red,   ctx->Color.ClearColor[0] * 255.0F);
    RivaFloatToUInt(green, ctx->Color.ClearColor[1] * 255.0F);
    RivaFloatToUInt(blue,  ctx->Color.ClearColor[2] * 255.0F);
    if (red   > 0xFF) red   = 0xFF;
    if (green > 0xFF) green = 0xFF;
    if (blue  > 0xFF) blue  = 0xFF;
    color24   = 0xFF000000 | (red << 16) | (green << 8) | blue;
    color16   = ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3);
    depth     = ctx->Depth.Clear * DEPTH_SCALE;
    control   = 0x00081160;
    clearmask = 0;
    if (mask & GL_COLOR_BUFFER_BIT)
    {
        control   |= 0x04000000;
        clearmask |= GL_COLOR_BUFFER_BIT;
    }
    if (mask & GL_DEPTH_BUFFER_BIT)
    {
        control   |= 0x00400000;
        clearmask |= GL_DEPTH_BUFFER_BIT;
    }
    control   |= 0x00400000;
    if (riva_sinfo[FAKESNUM].rivaGLXEnabled)
    {
        /*
         * Get window clip rects.
         */
        if (pwin->clipList.data)
        {
            if (pwin->clipList.data->numRects == 0)
                return (mask ^ clearmask);
            else
            {
                nclipRects = pwin->clipList.data->numRects;
                pclipRect  = (BoxPtr)(pwin->clipList.data + 1);
            }
        }
        else
        {
            nclipRects = 1;
            pclipRect  = &pwin->clipList.extents;
        }
        if (all)
        {
            clearRect.x1 = pwin->drawable.x;
            clearRect.y1 = pwin->drawable.y;
            clearRect.x2 = clearRect.x1 + pwin->drawable.width;
            clearRect.y2 = clearRect.y1 + pwin->drawable.height;
        }
        else
        {
            clearRect.x1 = pwin->drawable.x                         + x;
            clearRect.y2 = pwin->drawable.y + pwin->drawable.height - y;
            clearRect.x2 = clearRect.x1 + width;
            clearRect.y1 = clearRect.y2 - height;
        }
        /*
         * Intersect with scissor clip if enabled.
         */
        if (ctx->Scissor.Enabled)
        {
            BoxRec scissor;
    
            scissor.x1 = pwin->drawable.x + ctx->Scissor.X;
            scissor.y2 = pwin->drawable.y + pwin->drawable.height - ctx->Scissor.Y;
            scissor.x2 = scissor.x1       + ctx->Scissor.Width;
            scissor.y1 = scissor.y2       - ctx->Scissor.Height;
            clearRect.x1 = max(scissor.x1, clearRect.x1);
            clearRect.y1 = max(scissor.y1, clearRect.y1);
            clearRect.x2 = min(scissor.x2, clearRect.x2);
            clearRect.y2 = min(scissor.y2, clearRect.y2);
        }
        /*
         * Set 3D state reload flag (but only for the first time).
         */
        riva_sinfo[FAKESNUM].rivaReload3D = 1;
        while (nclipRects--)
        {
            /*
             * Clear through clip rect.
             */
            intersectRect.x1 = max(pclipRect->x1, clearRect.x1);
            intersectRect.y1 = max(pclipRect->y1, clearRect.y1);
            intersectRect.x2 = min(pclipRect->x2, clearRect.x2);
            intersectRect.y2 = min(pclipRect->y2, clearRect.y2);
            if ((intersectRect.x1 < intersectRect.x2) && (intersectRect.y1 < intersectRect.y2))
            {
                /*
                 * Send quad to clear buffers.
                 */
                if (riva_sinfo[FAKESNUM].rivaReload3D)
                {
                    riva_sinfo[FAKESNUM].rivaReload3D = 0;
                    RIVA_STATE3D_03(FAKESNUM,
				    riva_sinfo[FAKESNUM].textureoffset,
				    0x22300000, 0x00000000, 0x00000000, control, 0x00000800);
                }
                RIVA_VERTEX3D_03(FAKESNUM,0x00000000, color24, intersectRect.x1, intersectRect.y1, depth, 1.0, 0.0, 0.0);
                RIVA_VERTEX3D_03(FAKESNUM,0x00000001, color24, intersectRect.x2, intersectRect.y1, depth, 1.0, 0.0, 0.0);
                RIVA_VERTEX3D_03(FAKESNUM,0x00000102, color24, intersectRect.x2, intersectRect.y2, depth, 1.0, 0.0, 0.0);
                RIVA_VERTEX3D_03(FAKESNUM,0x00000203, color24, intersectRect.x1, intersectRect.y2, depth, 1.0, 0.0, 0.0);
            }
            pclipRect++;
        }
        /*
         * Set 3D state reload flag.
         */
        riva_sinfo[FAKESNUM].rivaReload3D = rivaSyncPix = 1;
    }
    /*
     * This should return the original mask, minus the cleared buffer bits.
     */
    return (mask ^ clearmask);
}

/* clear buffer for most types of card we support. */
static GLbitfield RivaClearBuffers05
(
    GLcontext *ctx,
    GLbitfield mask,
    GLboolean all,
    GLint x,
    GLint y,
    GLint width,
    GLint height
) 
{
    int           nclipRects, red, green, blue, color24, color16, control, blend, clearmask;
    float         depth, m, uv;
    BoxPtr        pclipRect;
    BoxRec        clearRect, intersectRect;
    XSMesaContext xsmesa = (XSMesaContext)ctx->DriverCtx;
    WindowPtr     pwin   = (WindowPtr)(xsmesa->xsm_buffer->frontbuffer);

    RivaFloatToUInt(red,   ctx->Color.ClearColor[0] * 255.0F);
    RivaFloatToUInt(green, ctx->Color.ClearColor[1] * 255.0F);
    RivaFloatToUInt(blue,  ctx->Color.ClearColor[2] * 255.0F);
    if (red   > 0xFF) red   = 0xFF;
    if (green > 0xFF) green = 0xFF;
    if (blue  > 0xFF) blue  = 0xFF;
    color24   = 0xFF000000 | (red << 16) | (green << 8) | blue;
    color16   = ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3);
    depth     = ctx->Depth.Clear * DEPTH_SCALE;
    blend     = 0x21100162;
    control   = 0x40186800;
    clearmask = 0;
    m = 1.0f;
    uv = 0.0f;
    if (mask & GL_COLOR_BUFFER_BIT)
    {
        blend &= 0x00FFFFFF;
        blend |= 0x12000000;
        clearmask |= GL_COLOR_BUFFER_BIT;
    }
    if (mask & GL_DEPTH_BUFFER_BIT)
    {
        control   |= 0x01000000;
        clearmask |= GL_DEPTH_BUFFER_BIT;
    }
    if (riva_sinfo[FAKESNUM].rivaGLXEnabled)
    {
        /*
         * Get window clip rects.
         */
        if (pwin->clipList.data)
        {
            if (pwin->clipList.data->numRects == 0)
                return (mask ^ clearmask);
            else
            {
                nclipRects = pwin->clipList.data->numRects;
                pclipRect  = (BoxPtr)(pwin->clipList.data + 1);
            }
        }
        else
        {
            nclipRects = 1;
            pclipRect  = &pwin->clipList.extents;
        }
        if (all)
        {
            clearRect.x1 = pwin->drawable.x;
            clearRect.y1 = pwin->drawable.y;
            clearRect.x2 = clearRect.x1 + pwin->drawable.width;
            clearRect.y2 = clearRect.y1 + pwin->drawable.height;
        }
        else
        {
            clearRect.x1 = pwin->drawable.x                         + x;
            clearRect.y2 = pwin->drawable.y + pwin->drawable.height - y;
            clearRect.x2 = clearRect.x1 + width;
            clearRect.y1 = clearRect.y2 - height;
        }
        /*
         * Intersect with scissor clip if enabled.
         */
        if (ctx->Scissor.Enabled)
        {
            BoxRec scissor;
    
            scissor.x1 = pwin->drawable.x + ctx->Scissor.X;
            scissor.y2 = pwin->drawable.y + pwin->drawable.height - ctx->Scissor.Y;
            scissor.x2 = scissor.x1       + ctx->Scissor.Width;
            scissor.y1 = scissor.y2       - ctx->Scissor.Height;
            clearRect.x1 = max(scissor.x1, clearRect.x1);
            clearRect.y1 = max(scissor.y1, clearRect.y1);
            clearRect.x2 = min(scissor.x2, clearRect.x2);
            clearRect.y2 = min(scissor.y2, clearRect.y2);
        }
        /*
         * Set 3D state reload flag (but only for the first time).
         */
        riva_sinfo[FAKESNUM].rivaReload3D = 1;
        while (nclipRects--)
        {
            /*
             * Clear through clip rect.
             */
            intersectRect.x1 = max(pclipRect->x1, clearRect.x1);
            intersectRect.y1 = max(pclipRect->y1, clearRect.y1);
            intersectRect.x2 = min(pclipRect->x2, clearRect.x2);
            intersectRect.y2 = min(pclipRect->y2, clearRect.y2);
            if ((intersectRect.x1 < intersectRect.x2) && (intersectRect.y1 < intersectRect.y2))
            {
                /*
                 * Send quad to clear buffers.
                 */
                if (riva_sinfo[FAKESNUM].rivaReload3D)
                {
                    riva_sinfo[FAKESNUM].rivaReload3D = 0;
                    RIVA_STATE3D_05(FAKESNUM,0x00000000,
                                    riva_sinfo[FAKESNUM].textureoffset,
                                    0x11221551,
                                    0x11000000,
                                    blend,
                                    control,
                                    0x00000000);
                }
                RIVA_VERTEX3D_05(FAKESNUM,0, intersectRect.x1, intersectRect.y1, depth, m, color24, 0x00000000, uv, uv);
                RIVA_VERTEX3D_05(FAKESNUM,1, intersectRect.x2, intersectRect.y1, depth, m, color24, 0x00000000, uv, uv);
                RIVA_VERTEX3D_05(FAKESNUM,2, intersectRect.x2, intersectRect.y2, depth, m, color24, 0x00000000, uv, uv);
                RIVA_VERTEX3D_05(FAKESNUM,3, intersectRect.x1, intersectRect.y2, depth, m, color24, 0x00000000, uv, uv);
                RIVA_DRAWTRI3D_05(FAKESNUM,0, 1, 2);
                RIVA_DRAWTRI3D_05(FAKESNUM,0, 2, 3);
            }
            pclipRect++;
        }
        /*
         * Set 3D state reload flag.
         */
        riva_sinfo[FAKESNUM].rivaReload3D = rivaSyncPix = 1;
    }
    /*
     * This should return the original mask, minus the cleared buffer bits.
     */
    return (mask ^ clearmask);
}

/* dumb method of clearing area, without hardware accel.
 * For testing purposes.
 * only ZEROS area, since thats what I'm having difficulty with right now.
 * We ASSUME that backbuffering is done via a shared single huge videomem
 * chunk equal to the size of the normal screen.
 * So the "data" pointer, should points to the start of the shared
 * backbuffer memory.
 */
static GLbitfield RivaClear(
    GLcontext *ctx,
    GLbitfield mask,
    GLboolean all,
    GLint x,
    GLint y,
    GLint width,
    GLint height
)
{
	XSMesaContext xsmesa= (XSMesaContext) ctx->DriverCtx;
	int bytesperline, bytesperpixel;
	register CARD8* firstpixel;
	int clearlinebytes;
	GLXImage *backbuffer=xsmesa->xsm_buffer->backimage;
	int xstart, ystart;

	if(backbuffer==NULL){
		fprintf(stderr,"RivaClear: backimage==NULL. quitting\n");
		return(mask ^ GL_COLOR_BUFFER_BIT);
	}

	bytesperline=backbuffer->bytes_per_line;
	bytesperpixel=backbuffer->bits_per_pixel;
	clearlinebytes=bytesperpixel*width;
	xstart=backbuffer->pwin->drawable.x;
	ystart=backbuffer->pwin->drawable.y;

	firstpixel=backbuffer->data;
	firstpixel+=ystart*bytesperline;
	firstpixel+=xstart;

	hwMsg(1,"RivaClear clearning mem starting at %p\n",
		firstpixel);

	while(height-->0){
		MEMSET(firstpixel,0,clearlinebytes);
		firstpixel+=bytesperline;
	}
	
	return(mask ^ GL_COLOR_BUFFER_BIT);
}


/*
 * Unlike the name, we actually COPY the back buffer to the front buffer.
 * (Some day, would be nice to use true hardware back/front support if there.)
 * Note that we use the "XAA" framework, to cleanly call
 * the NV hardware bitblt routines.
 * The sole purpose for XAA as far as we are concerned,
 * is to be a middleman for devices to register
 *  "Here is how I do a bulk-copy"
 *  "Here is how I handle offscreen pixmaps."
 * So we just dereference the function pointeres ino the XAAInfoRec,
 * and use them that way.
 * AFTER >>we<< safely turn off various 3d stuff in the hardware, that is.
 * By, ironically, calling routines in the xfree4 'nv' driver that are not
 * called by anything in that driver itself: SetSurfaces{2,3}D()
 * 
 */
void RivaSwapBuffers(XSMesaBuffer b)
{
    int       nclipRects;
    BoxPtr    pclipRect;
    WindowPtr pwin = (WindowPtr)(b->frontbuffer);
    XAAInfoRecPtr XAAinfoRec =riva_sinfo[FAKESNUM].xfree_nvrec->AccelInfoRec;


    if (riva_sinfo[FAKESNUM].rivaGLXEnabled)
    {
        /*
         * Get window clip rects.
         */
        if (pwin->clipList.data)
        {
            if (pwin->clipList.data->numRects == 0)
                return;
            else
            {
                nclipRects = pwin->clipList.data->numRects;
                pclipRect  = (BoxPtr)(pwin->clipList.data + 1);
            }
        }
        else
        {
            nclipRects = 1;
            pclipRect  = &pwin->clipList.extents;
        }
        /*
         * Switch to buffer surfaces.
         */
        if (riva_sinfo[FAKESNUM].riva->Architecture == NV_ARCH_03) {
          RIVA_FIFO_FREE(*riva_sinfo[FAKESNUM].riva,Tri03,5);            
        } else {
          RIVA_FIFO_FREE(*riva_sinfo[FAKESNUM].riva,Tri05,5);            
        }
        riva_sinfo[FAKESNUM].SetSurfaces2D(riva_sinfo[FAKESNUM].riva,
			riva_sinfo[FAKESNUM].frontbufferoffset,
			riva_sinfo[FAKESNUM].backbufferoffset);
        /*
         * Use XAA to BLT surface.
         */
        (*XAAinfoRec->SetupForScreenToScreenCopy)(XAAinfoRec->pScrn,
						  0, 0, GXcopy, 0xFF, 0);
        while (nclipRects--)
        {
            /*
             * BLT through clip rect.
             */
            (*XAAinfoRec->SubsequentScreenToScreenCopy)(
		XAAinfoRec->pScrn,
                pclipRect->x1,
                pclipRect->y1,
                pclipRect->x1,
                pclipRect->y1,
                pclipRect->x2 - pclipRect->x1,
                pclipRect->y2 - pclipRect->y1);
            pclipRect++;
        }
        /*
         * Sync get/put pixel with HW.
         */
        rivaSyncPix = 1;
        /*
         * Restore surfaces and triangle object.
         */
        if (riva_sinfo[FAKESNUM].riva->Architecture == NV_ARCH_03) {
          RIVA_FIFO_FREE(*riva_sinfo[FAKESNUM].riva,Tri03,5);            
        } else {
          RIVA_FIFO_FREE(*riva_sinfo[FAKESNUM].riva,Tri05,5);            
        } 
        riva_sinfo[FAKESNUM].SetSurfaces2D(riva_sinfo[FAKESNUM].riva,
			riva_sinfo[FAKESNUM].frontbufferoffset,
			riva_sinfo[FAKESNUM].frontbufferoffset);
    }
}
/*
 * Hook into Mesa GL context.
 */
void RivaUpdateState03
(
    GLcontext *ctx
)
{
    int src, dst;

    if (riva_sinfo[FAKESNUM].rivaGLXEnabled)
    {
        /*
         * Reset basic driver hooks.
         */
        ctx->Driver.PointsFunc        = RivaPoints3D03;
        ctx->Driver.LineFunc          = RivaLine3D03;
        ctx->Driver.TriangleFunc      = RivaTriangle3D03;
        xsmesa_setup_DD_pointers(ctx);
        ctx->Driver.UpdateState       = RivaUpdateState03;
        ctx->Driver.RendererString    = RivaString;
        ctx->Driver.Flush             = RivaFlush;
        ctx->Driver.NearFar           = RivaNearFar;
        ctx->Driver.Finish            = RivaFinish;
        ctx->Driver.SetBuffer         = RivaSetBuffer;
        ctx->Driver.Clear             = RivaClearBuffers03;
        ctx->Driver.TexImage          = RivaTexImage;
        ctx->Driver.TexSubImage       = RivaTexSubImage;
        ctx->Driver.DeleteTexture     = RivaDeleteTexture;
        ctx->Driver.BindTexture       = RivaBindTexture;
        ctx->Driver.IsTextureResident = RivaIsTextureResident;
        ctx->Driver.GetParameteri     = RivaGetParameteri;
        ctx->Driver.RenderStart	      = RivaRenderStart;
        ctx->Driver.RenderFinish      = RivaRenderFinish;
        /*                  
         * Unsupported render modes.  Bail to software rendering.
         */
        if (ctx->Stencil.Enabled || ctx->Line.StippleFlag || ctx->Polygon.StippleFlag)
        {
            /*
             * Bail to SW rendering.
             * Mesa will fill in generic Funcs.
             */
            ctx->Driver.PointsFunc        = NULL;
            ctx->Driver.LineFunc          = NULL;
            ctx->Driver.TriangleFunc      = NULL;
            ctx->Driver.QuadFunc          = NULL;
            ctx->Driver.RectFunc          = NULL;
            ctx->Driver.RenderStart       = NULL;
            ctx->Driver.RenderFinish      = NULL;
            ctx->Driver.RenderVBRawTab    = NULL;
	    ctx->Driver.RenderVBCulledTab = NULL;
            xsmesa_setup_DD_pointers(ctx);
            ctx->Driver.UpdateState       = RivaUpdateState03;
            return;
        }

        /*
         * Blending state.
         */
        rivaContext.triContext.tri03.triControl = 0x00001000;
        if (ctx->Color.BlendEnabled)
        {
            src = (ctx->Color.BlendSrcRGB & 0x0F) +
	          ((ctx->Color.BlendSrcRGB >> 8) & 0x02);
            dst = (ctx->Color.BlendDstRGB & 0x0F) +
	          ((ctx->Color.BlendDstRGB >> 8) & 0x02);
            rivaContext.triContext.tri03.triControl |= 
	          rivaBlendXlate[src][dst][0];
            rivaContext.triContext.tri03.triControlPass2  =
	          rivaBlendXlate[src][dst][1];
            /*
             * Set render functiona based on blend mode.
             */
            if (rivaContext.triContext.tri03.triControlPass2 !=
		RIVA_NO_SECOND_PASS)
            {
                ctx->Driver.PointsFunc   = Riva2PassPoints3D03;
                ctx->Driver.LineFunc     = Riva2PassLine3D03;
                ctx->Driver.TriangleFunc = Riva2PassTriangle3D03;
            }
        }
        else
        {
            rivaContext.triContext.tri03.triControl      |= RIVA_NO_BLEND_DEFAULT;
            rivaContext.triContext.tri03.triControlPass2  = RIVA_NO_SECOND_PASS;
        }
        /*
         * Alpha test.
         */
        if (ctx->Color.AlphaEnabled)
        {
            rivaContext.triContext.tri03.triAlphaTest = ctx->Color.AlphaRef | (((ctx->Color.AlphaFunc & 0x07) + 1) << 8);
        }
        else 
        {
            rivaContext.triContext.tri03.triAlphaTest = 0x0800;
        }
        /*
         * Depth test.
         */
        if (ctx->Depth.Test)
        {
            rivaContext.triContext.tri03.triControl      |= (((ctx->Depth.Func & 0x07) + 1) << 16)
                                                         |   ((ctx->Depth.Mask) ? 0x03300000 : 0x03000000);
            rivaContext.triContext.tri03.triControlPass2 |= 0x00030000; /* Z EQ */
        }
        else
        {
            rivaContext.triContext.tri03.triControl      |= 0x04080000;
            rivaContext.triContext.tri03.triControlPass2 |= 0x00080000; /* Z TRUE */
        }
        /*
         * Texturing.
         */
        if (ctx->Texture.Enabled && ctx->Texture.Unit[0].CurrentD[2])
        {
            struct gl_texture_object *tObj = ctx->Texture.Unit[0].CurrentD[2];
            if (rivaContext.texObj != tObj)
            {
                RivaBindTexture(ctx, 0, tObj);
            }
            else
            {
                RIVA_TEX_BINFO *pblk = (RIVA_TEX_BINFO *)tObj->DriverData;
                /*
                 * Wrap/clamp.
                 */
                rivaContext.triContext.tri03.triControl |= (tObj->WrapS == GL_CLAMP) ? 0x30 : 0x10;
                rivaContext.triContext.tri03.triControl |= (tObj->WrapT == GL_CLAMP) ? 0xC0 : 0x40;
                /*
                 * Filtering. Make sure we adhere to OGL texture sampling with each filter mode.
                 */
                if (tObj->MagFilter == GL_LINEAR)
                {
                    rivaContext.triContext.tri03.triControl |= 0x0002;
                    rivaContext.sAdjust                      = pblk->sAdjust;
                    rivaContext.tAdjust                      = pblk->tAdjust;
                }
                else
                {
                    rivaContext.sAdjust = 0.0F;
                    rivaContext.tAdjust = 0.0F;
                }
                /*
                 * Mipmapping.
                 */
                if ((tObj->MinFilter == GL_NEAREST) || (tObj->MinFilter == GL_LINEAR))
                    rivaContext.triContext.tri03.texFormat =  (pblk->Format & 0xF0FFFFFF)
                                                           | ((pblk->Format & 0xF0000000) >> 4);
                else
                    rivaContext.triContext.tri03.texFormat =   pblk->Format;
            }
            rivaContext.modeMask = ctx->Texture.Unit[0].EnvMode == GL_MODULATE ? 0x00000000 : 0x00FFFFFF;
        }
        else
        {
            /*
             * Load default texture.
             */
            rivaContext.texObj                     = NULL;
            rivaContext.texOffset                  = riva_sinfo[FAKESNUM].DefaultTexture->voffset;
            rivaContext.triContext.tri03.texFormat = 0x22300000;
            rivaContext.modeMask                   = 0x00000000;
            rivaContext.sAdjust                    = 0.0F;
            rivaContext.tAdjust                    = 0.0F;
            /*
             * Check for antialiased lines and points.
             */
            if (ctx->Point.SmoothFlag)
            {
                ctx->Driver.PointsFunc                   = RivaAAPoints3D03;
                rivaContext.texOffset                    = riva_sinfo[FAKESNUM].DefaultAATexture->voffset;
                rivaContext.triContext.tri03.texFormat   = 0x44200000;
                rivaContext.triContext.tri03.triControl |= 0xF2;
            }
            if (ctx->Line.SmoothFlag)
            {
                ctx->Driver.LineFunc                     = RivaAALine3D03;
                rivaContext.texOffset                    = riva_sinfo[FAKESNUM].DefaultAATexture->voffset;
                rivaContext.triContext.tri03.texFormat   = 0x44200000;
                rivaContext.triContext.tri03.triControl |= 0xF2;
            }
            rivaContext.triContext.tri03.triFogColor = 0;
        }
        /*
         * Fog Color.
         */
        if (ctx->Fog.Enabled)
        {
            int r, g, b;

            RivaFloatToUInt(r, ctx->Fog.Color[0] * 255.0F);
            RivaFloatToUInt(g, ctx->Fog.Color[1] * 255.0F);
            RivaFloatToUInt(b, ctx->Fog.Color[2] * 255.0F);
            rivaContext.triContext.tri03.triFogColor =
	      (r << 16) | (b << 8) | b;
        }
        /*
         * Render buffer.
         */
        if (ctx->Color.DrawBuffer != rivaContext.bufRender)
        {
            rivaContext.bufRender = ctx->Color.DrawBuffer;
            RIVA_FIFO_FREE(*riva_sinfo[FAKESNUM].riva,Tri03,5);            
            riva_sinfo[FAKESNUM].SetSurfaces3D(
			riva_sinfo[FAKESNUM].riva,
			((rivaContext.bufRender == GL_FRONT) ?
				riva_sinfo[FAKESNUM].frontbufferoffset :
				riva_sinfo[FAKESNUM].backbufferoffset),
			riva_sinfo[FAKESNUM].depthbufferoffset);
        }
        /*
         * Check for simple clip case.
         */
        rivaContext.SimpleClip = (rivaContext.bufRender != GL_FRONT) && (rivaContext.NumCtxs == 1);
        /*
         * Update HW context flag.
         */
        riva_sinfo[FAKESNUM].rivaReload3D = 1;
    }
    else
    {
        /*
         * Reset basic driver hooks to use NOP routines.
         */
        ctx->Driver.PointsFunc        = RivaPointsNOP;
        ctx->Driver.LineFunc          = RivaLineNOP;
        ctx->Driver.TriangleFunc      = RivaTriangleNOP;
        /*xsmesa_setup_DD_pointers(ctx);*/
        ctx->Driver.UpdateState       = RivaUpdateState03;
        ctx->Driver.RendererString    = RivaString;
        ctx->Driver.Flush             = NULL;
        ctx->Driver.Finish            = NULL;
        ctx->Driver.NearFar           = NULL;
        ctx->Driver.SetBuffer         = RivaSetBuffer;
        ctx->Driver.Clear             = RivaClearBuffers03;
        ctx->Driver.TexImage          = NULL;
        ctx->Driver.TexSubImage       = NULL;
        ctx->Driver.DeleteTexture     = NULL;
        ctx->Driver.BindTexture       = NULL;
        ctx->Driver.RenderStart       = NULL;
        ctx->Driver.RenderFinish      = NULL;
        ctx->Driver.RenderVBRawTab    = NULL;
        ctx->Driver.RenderVBCulledTab = NULL;
    }
}
#define RIVA_GET_BLEND_FUNC(hf, bf)                 \
{                                                   \
    if ((bf == GL_ONE) || (bf == GL_ZERO))          \
        hf = bf + 1;                                \
    else                                            \
        hf = bf - GL_SRC_COLOR + 3;                 \
}

/*
 * This routine is primarily called by the Mesa back-end, through
 * ctx->Driver.UpdateState()
 *  Called by gl_update_state(), which if you believe the comments in
 * Mesa, gets called if ctx->NewState !=0, before drawing a primitive.
 *
 * I dont understand why we reset the damn ctx->Driver.func()
 * hooks here. but apparently, we do.
 *
 * Additionally, we do a LOT of stuff....
 * - Set our rivaContext.texObj based on ctx->Texture.Unit[0]
 *   (or set card to use DefaultTexture, if need be)
 *   - May call RivaBindTexture if ctx->Texture.Unit[].xxx does not
 *     match rivaContext.texObj !!
 * - Compare ctx.Color.DrawBuffer to rivaContext.bufRender, and switch
 *   our bufRender if needed.
 * - do a fog thing if needed
 * - set rivaContext.SimpleClip, if not doublebuffered or something.
 *
 * Set riva_sinfo[].rivaReload3D=1 for some reason.
 *
 * We should really only do this stuff if it NEEDS updating,
 * IMO. But since the original author wrote it that way,
 * I'm not gutsy enough to stop doing it for now. -- Phil
 *
 */
void RivaUpdateState05
(
    GLcontext *ctx
)
{
    int src, dst;

    if (!riva_sinfo[FAKESNUM].rivaGLXEnabled)
    {
        /*
         * Reset basic driver hooks to use NOP routines.
         */
        ctx->Driver.PointsFunc        = RivaPointsNOP;
        ctx->Driver.LineFunc          = RivaLineNOP;
        ctx->Driver.TriangleFunc      = RivaTriangleNOP;
/*        xsmesa_setup_DD_pointers(ctx); */
        ctx->Driver.UpdateState       = RivaUpdateState05;
        ctx->Driver.RendererString    = RivaString;
        ctx->Driver.Flush             = NULL;
        ctx->Driver.Finish            = NULL;
        ctx->Driver.NearFar           = NULL;
        ctx->Driver.SetBuffer         = RivaSetBuffer;
        ctx->Driver.Clear             = RivaClearBuffers05;
        ctx->Driver.TexImage          = NULL;
        ctx->Driver.TexSubImage       = NULL;
        ctx->Driver.DeleteTexture     = NULL;
        ctx->Driver.BindTexture       = NULL;
        ctx->Driver.RenderStart       = NULL;
        ctx->Driver.RenderFinish      = NULL;
        ctx->Driver.RenderVBRawTab    = NULL;
        ctx->Driver.RenderVBCulledTab = NULL;
	ctx->Driver.Bitmap            = NULL;
	return;
    }


/*	if(ctx->Driver.PointsFunc == NULL){*/
        /*
         * Reset basic driver hooks.
         */
        ctx->Driver.PointsFunc        = RivaPoints3D05;
        ctx->Driver.LineFunc          = RivaLine3D05;
        ctx->Driver.TriangleFunc      = RivaTriangle3D05;
/*        xsmesa_setup_DD_pointers(ctx); */
        ctx->Driver.UpdateState       = RivaUpdateState05;
        ctx->Driver.RendererString    = RivaString;
        ctx->Driver.Flush             = RivaFlush;
        ctx->Driver.NearFar           = RivaNearFar;
        ctx->Driver.Finish            = RivaFinish;
        ctx->Driver.SetBuffer         = RivaSetBuffer;
        ctx->Driver.Clear             = RivaClearBuffers05;
        ctx->Driver.TexImage          = RivaTexImage;
        ctx->Driver.TexSubImage       = RivaTexSubImage;
        ctx->Driver.DeleteTexture     = RivaDeleteTexture;
        ctx->Driver.BindTexture       = RivaBindTexture;
        ctx->Driver.GetParameteri     = RivaGetParameteri;
        ctx->Driver.RenderStart	      = RivaRenderStart;
        ctx->Driver.RenderFinish      = RivaRenderFinish;
        /*                  
         * Unsupported render modes.  Bail to software rendering.
         */
        if (ctx->Stencil.Enabled || ctx->Line.StippleFlag || ctx->Polygon.StippleFlag)
        {
            /*
             * Bail to SW rendering.
             * Mesa will fill in generic Funcs.
             */
            ctx->Driver.PointsFunc        = NULL;
            ctx->Driver.LineFunc          = NULL;
            ctx->Driver.TriangleFunc      = NULL;
            ctx->Driver.QuadFunc          = NULL;
            ctx->Driver.RectFunc          = NULL;
            ctx->Driver.RenderStart       = NULL;
            ctx->Driver.RenderFinish      = NULL;
            ctx->Driver.RenderVBRawTab    = NULL;
	    ctx->Driver.RenderVBCulledTab = NULL;
/*            xsmesa_setup_DD_pointers(ctx); */
            ctx->Driver.UpdateState       = RivaUpdateState05;
            return;
        }
/*	}*/


	/* Now for hardware register updating. we do this a lot */

        rivaContext.triContext.tri05.triBlend   = 0x00000120;
        rivaContext.triContext.tri05.triControl = 0x40100000;
        /*
         * Blending state.
         */
        if (ctx->Color.BlendEnabled)
        {
            RIVA_GET_BLEND_FUNC(src, ctx->Color.BlendSrcRGB);
            RIVA_GET_BLEND_FUNC(dst, ctx->Color.BlendDstRGB);
            rivaContext.triContext.tri05.triBlend |= (dst << 28) | (src << 24) | 0x00100000;
        }
        else
            rivaContext.triContext.tri05.triBlend |= 0x12000000;
        /*
         * Shading.
         */
        if (ctx->Light.ShadeModel == GL_FLAT)
            rivaContext.triContext.tri05.triBlend |= 0x00000040;
        else
            rivaContext.triContext.tri05.triBlend |= 0x00000080;
        /*
         * Alpha test.
         */
        if (ctx->Color.AlphaEnabled)
            rivaContext.triContext.tri05.triControl |= ctx->Color.AlphaRef | (((ctx->Color.AlphaFunc & 0x07) + 1) << 8) | 0x00001000;
        else
            rivaContext.triContext.tri05.triControl |= 0x00000800;
        /*
         * Depth test.
         */
        if (ctx->Depth.Test)
        {
            rivaContext.triContext.tri05.triControl |= (((ctx->Depth.Func & 0x07) + 1) << 16)
                                                    |   ((ctx->Depth.Mask) ? 0x01000000 : 0x00000000)
                                                    |  0x00004000;
        }
        else
            rivaContext.triContext.tri05.triControl |= 0x00080000;
        /*
         * Dithering.
         */
        rivaContext.triContext.tri05.triControl |= (ctx->Color.DitherFlag) ? 0x00400000 : 0x00000000;
        /*
         * Texturing.
         */
        if (ctx->Texture.Enabled && ctx->Texture.Unit[0].CurrentD[2])
        {
            struct gl_texture_object *tObj = ctx->Texture.Unit[0].CurrentD[2];
            if (rivaContext.texObj != tObj)
            {
                RivaBindTexture(ctx, 0, tObj);
            }
            else
            {
                RIVA_TEX_BINFO *pblk = (RIVA_TEX_BINFO *)tObj->DriverData;
                rivaContext.triContext.tri05.texFormat  = pblk->Format & 0x00FFFFFF;
                rivaContext.triContext.tri05.texFilter &= 0x00FFFFFF;
                /*
                 * Wrap/clamp.
                 */
                rivaContext.triContext.tri05.texFormat |= (tObj->WrapS == GL_CLAMP) ? 0x03000000 : 0x01000000;
                rivaContext.triContext.tri05.texFormat |= (tObj->WrapT == GL_CLAMP) ? 0x30000000 : 0x10000000;
                /*
                 * Filtering. Make sure we adhere to OGL texture sampling with each filter mode.
                 */
                if (tObj->MagFilter == GL_LINEAR)
                    rivaContext.triContext.tri05.texFilter |= 0x20000000;
                else
                    rivaContext.triContext.tri05.texFilter |= 0x10000000;
                switch (tObj->MinFilter)
                {
                    case GL_NEAREST:
                        rivaContext.triContext.tri05.texFilter |= 0x01000000;
                        rivaContext.triContext.tri05.texFormat &= 0xFFFF0FFF;
                        rivaContext.triContext.tri05.texFormat |= 0x00001000;
                        break;
                    case GL_LINEAR:
                        rivaContext.triContext.tri05.texFilter |= 0x02000000;
                        rivaContext.triContext.tri05.texFormat &= 0xFFFF0FFF;
                        rivaContext.triContext.tri05.texFormat |= 0x00001000;
                        break;
                    case GL_NEAREST_MIPMAP_NEAREST:
                        rivaContext.triContext.tri05.texFilter |= 0x03000000;
                        rivaContext.triContext.tri05.texFormat |= pblk->maxLevel << 12;
                        break;
                    case GL_NEAREST_MIPMAP_LINEAR:
                        rivaContext.triContext.tri05.texFilter |= 0x04000000;
                        rivaContext.triContext.tri05.texFormat |= pblk->maxLevel << 12;
                        break;
                    case GL_LINEAR_MIPMAP_NEAREST:
                        rivaContext.triContext.tri05.texFilter |= 0x05000000;
                        rivaContext.triContext.tri05.texFormat |= pblk->maxLevel << 12;
                        break;
                    case GL_LINEAR_MIPMAP_LINEAR:
                        rivaContext.triContext.tri05.texFilter |= 0x06000000;
                        rivaContext.triContext.tri05.texFormat |= pblk->maxLevel << 12;
                        break;
                    default:
                        rivaContext.triContext.tri05.texFilter |= 0x01000000;
                        rivaContext.triContext.tri05.texFormat &= 0xFFFF0FFF;
                        rivaContext.triContext.tri05.texFormat |= 0x00001000;
                        break;
                }
            }
            /*
             *
             */
            rivaContext.triContext.tri05.triBlend |= (ctx->Texture.Unit[0].EnvMode == GL_MODULATE) ? 0x00000004 : 0x00000001;
        }
        else
        {
            /*
             * Load default texture.
             */
            rivaContext.texObj                      = NULL;
            rivaContext.texOffset                   = riva_sinfo[FAKESNUM].DefaultTexture->voffset;
            rivaContext.triContext.tri05.texFormat  = 0x112215A1;
            rivaContext.triContext.tri05.triBlend  |= 0x00000004;
            rivaContext.triContext.tri05.texFilter |= 0x11000000;

            /*
             * Check for antialiased lines and points.
             */
            if (ctx->Point.SmoothFlag)
            {
                ctx->Driver.PointsFunc                 = RivaAAPoints3D05;
                rivaContext.texOffset                  = riva_sinfo[FAKESNUM].DefaultAATexture->voffset;
                rivaContext.triContext.tri05.texFormat = 0x33441461;
            }
            if (ctx->Line.SmoothFlag)
            {
                ctx->Driver.LineFunc                     = RivaAALine3D05;
                rivaContext.texOffset                    = riva_sinfo[FAKESNUM].DefaultAATexture->voffset;
                rivaContext.triContext.tri05.texFormat   = 0x33441461;
            }
            rivaContext.triContext.tri05.triFogColor = 0;
        }
        /*
         * Fog Color.
         */
        if (ctx->Fog.Enabled)
        {
            int r, g, b;

            RivaFloatToUInt(r, ctx->Fog.Color[0] * 255.0F);
            RivaFloatToUInt(g, ctx->Fog.Color[1] * 255.0F);
            RivaFloatToUInt(b, ctx->Fog.Color[2] * 255.0F);
            rivaContext.triContext.tri05.triFogColor  = (r << 16) | (b << 8) | b | 0xFF000000;
            rivaContext.triContext.tri05.triBlend    |= 0x00010000;
        }
        if (ctx->Color.DrawBuffer != rivaContext.bufRender)
        {
            rivaContext.bufRender = ctx->Color.DrawBuffer;
            RIVA_FIFO_FREE(*riva_sinfo[FAKESNUM].riva,Tri05,5);            
            riva_sinfo[FAKESNUM].SetSurfaces3D(
			riva_sinfo[FAKESNUM].riva,
			((rivaContext.bufRender == GL_FRONT) ?
				riva_sinfo[FAKESNUM].frontbufferoffset :
				riva_sinfo[FAKESNUM].backbufferoffset),
                        riva_sinfo[FAKESNUM].depthbufferoffset);
        }
        /*
         * Check for simple clip case.
         */
        rivaContext.SimpleClip = (rivaContext.bufRender != GL_FRONT) && (rivaContext.NumCtxs == 1);
        /*
         * Update HW context flag.
         */
        riva_sinfo[FAKESNUM].rivaReload3D = 1;


}



