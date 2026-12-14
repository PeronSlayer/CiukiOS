/*****************************************************************************
 * VLD Nonstandard XvMC extension.
 *
 * Copyright (c) 2004 The Unichrome Project. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHOR(S) OR COPYRIGHT HOLDER(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Author: Thomas Hellström, 2004.
 */

/* Generated from OpenChrome 0.6.0 vldXvMC.h. */

#ifndef CHROME_XVMC_VLD_TYPES_H

#define CHROME_XVMC_VLD_TYPES_H

#include <X11/extensions/XvMC.h>

#define XVMC_VLD 0x0020000

#define XVMC_PROGRESSIVE_SEQUENCE 0x00000010

#define XVMC_ZIG_ZAG_SCAN         0x00000000

#define XVMC_ALTERNATE_SCAN       0x00000100

#define XVMC_PRED_DCT_FRAME       0x00000040

#define XVMC_PRED_DCT_FIELD       0x00000000

#define XVMC_TOP_FIELD_FIRST      0x00000080

#define XVMC_BOTTOM_FIELD_FIRST   0x00000000

#define XVMC_CONCEALMENT_MOTION_VECTORS 0x00000200

#define XVMC_Q_SCALE_TYPE         0x00000400

#define XVMC_INTRA_VLC_FORMAT     0x00000800

#define XVMC_I_PICTURE 1

#define XVMC_P_PICTURE 2

#define XVMC_B_PICTURE 3

typedef struct _XvMCMpegControl
{
    unsigned BVMV_range,               /* Backward vertical motion vector range */
        BHMV_range,                    /* Backward horizontal motion vector range */
        FVMV_range,                    /* Forward vertical motion vector range */
        FHMV_range,                    /* Forward horizontal motion vector range */
        picture_structure,             /* XVMC_TOP_FIELD, XVMC_BOTTOM_FIELD, 
                                        *  XVMC_FRAME_PICTURE
                                        */
        intra_dc_precision,            /* 0x00 - 0x03 corresponds to 8 to 11 bits prec. */
        picture_coding_type,           /* XVMC_X_PICTURE */
        mpeg_coding,                   /* XVMC_MPEG_2 */
        flags;                         /* See above */
} XvMCMpegControl;

typedef struct _XvMCQMatrix
{
    int load_intra_quantiser_matrix;
    int load_non_intra_quantiser_matrix;
    int load_chroma_intra_quantiser_matrix;
    int load_chroma_non_intra_quantiser_matrix;
    unsigned char intra_quantiser_matrix[64];
    unsigned char non_intra_quantiser_matrix[64];
    unsigned char chroma_intra_quantiser_matrix[64];
    unsigned char chroma_non_intra_quantiser_matrix[64];
} XvMCQMatrix;

#endif
