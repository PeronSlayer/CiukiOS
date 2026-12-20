/* Original source: glide3x/sst1/init/initvg/sst1init.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
*/

/*
** Initialization code for SST-1 board.
**
** NOTE: This code must compiled with optimizations DISABLED!!
**
** The following environment variables can optionally be used to alter
** functionality (A value of X is a "don't care"):
**
** Variable                    Value   Description
** --------                    -----   -----------
** SST_ARCADE                  X       Allow special configs for arcade use
** SST_BACKPORCH               hex     Specify value of backPorch video register
** SST_BOARDS                  val     Specify number of SST-1 boards in system
** SST_DEBUGDAC                X       Print out debug information for DAC
**                                     reads and writes
** SST_DIMENSIONS              hex     Specify value of videoDimensions register
** SST_FASTMEM                 1       Default. Enable fast memory timing
** SST_FASTMEM                 0       Disable fast memory timing
** SST_FASTPCIRD               X       Enable fast PCI reads
** SST_FBICFG                  hex     Specify FBI configuration strapping bits
** SST_FBIMEM_SIZE             val     Specify amount of frame buffer memory
** SST_FT_CLK_DEL              hex     Fbi-to-Trex clock delay value
** SST_GAMMA                   float   Floating point value for gamma correction
** SST_GRXCLK                  val     16 <= Frequency < 80 (50 is default)
** SST_HSYNC                   hex     Specify value of hSync video register
** SST_IGNORE_INIT_GAMMA       X       Bypass sst1InitGamma call and return
** SST_IGNORE_INIT_REGISTERS   X       Bypass sst1InitRegisters call and return
** SST_IGNORE_INIT_VIDEO       X       Bypass sst1InitVideo call and return
** SST_IGNORE_SLI_CHECK        X       Ignore checking for proper SLI install
** SST_INITDEBUG               X       Enable debug output
** SST_INITDEBUG_FILE          file    File to direct all debug output
** SST_MEMFIFO                 0       Disable FBI Memory FIFO
** SST_MEMFIFO                 1       Enable FBI Memory FIFO
** SST_MEMFIFO_ENTRIES         hex     Set number of entries in memory fifo
** SST_MEMFIFO_HWM             hex     Set memory fifo high water mark
** SST_MEMFIFO_LFB             0 or 1  Specify LFB writes through Memory FIFO
** SST_MEMFIFO_LWM             hex     Set memory fifo low water mark
** SST_MEMFIFO_TEX             0 or 1  Specify Texture writes through Mem FIFO
** SST_MEMOFFSET               hex     Specify value of memoffset video register
** SST_NOCHECKHANG             X       Do not Check for FBI Hangs for texturing
** SST_NODEVICEINFO            X       Ignore calls to sst1InitFillDeviceInfo()
** SST_NOSHUTDOWN              X       Do not turn off monitor refresh on call
**                                     to sst1InitShutdown()
** SST_PCIFIFO_LWM             hex     Set pci fifo low water mark
** SST_PFT_CLK_DEL             hex     Preliminary Fbi-to-Trex clock delay value
** SST_PTF0_CLK_DEL            hex     Prelim TMU2Fbi clock delay value (TMU #0)
** SST_PTF1_CLK_DEL            hex     Prelim TMU2Fbi clock delay value (TMU #1)
** SST_PTF2_CLK_DEL            hex     Prelim TMU2Fbi clock delay value (TMU #2)
** SST_SLIDETECT               0 or 1  Specify Scanline Interleaving detection
** SST_SLIM_VIN_CLKDEL         hex     Specify FBI internal video clock delay
**                                     (SLI Master)
** SST_SLIM_VOUT_CLKDEL        hex     Specify FBI external video clock delay
**                                     (SLI Master)
** SST_SLIS_VIN_CLKDEL         hex     Specify FBI internal video clock delay
**                                     (SLI Slave)
** SST_SLIS_VOUT_CLKDEL        hex     Specify FBI external video clock delay
**                                     (SLI Slave)
** SST_SCREENREFRESH           60      Select 60Hz monitor refresh rate
**                                     (overrides argument to sst1InitVideo)
** SST_SCREENREFRESH           75      Select 75Hz monitor refresh rate
** SST_SCREENREZ               512     Select 512x384 video resolution
**                                     (overrides argument to sst1InitVideo)
** SST_SCREENREZ               640     Select 640x480 video resolution
** SST_SCREENREZ               800     Select 800x600 video resolution
** SST_SLOWPCIWR               X       Enable 1 wait-state PCI writes
** SST_TEXMAP_DISABLE          X       Disable texture mapping
** SST_TF0_CLK_DEL             hex     Trex-to-Fbi clock delay value (TMU #0)
** SST_TF1_CLK_DEL             hex     Trex-to-Fbi clock delay value (TMU #1)
** SST_TF2_CLK_DEL             hex     Trex-to-Fbi clock delay value (TMU #2)
** SST_TF_FIFO_THRESH          hex     Set TREX-to-FBI FIFO threshold
** SST_TILESINX                hex     Specify value of tilesInX video register
** SST_TMUCFG                  hex     Specify TMU configuration strapping bits
** SST_TMUMEM                  X       Enable accurate determination of TMU mem
** SST_TMUMEM_SIZE             val     Specify amount of texture memory
** SST_TREX0INIT0              hex     Set trexInit0 register value - TMU #0
** SST_TREX0INIT1              hex     Set trexInit1 register value - TMU #0
** SST_TREX1INIT0              hex     Set trexInit0 register value - TMU #1
** SST_TREX1INIT1              hex     Set trexInit1 register value - TMU #1
** SST_TREX2INIT0              hex     Set trexInit0 register value - TMU #2
** SST_TREX2INIT1              hex     Set trexInit1 register value - TMU #2
** SST_TRIPLE_BUFFER           X       Enable Triple Buffering
** SST_VIN_CLKDEL              hex     Specify FBI internal video clock delay
** SST_VOUT_CLKDEL             hex     Specify FBI external video clock delay
** SST_VGA_PASS                0,1     Force VGA_PASS output to {0,1}
** SST_VIDCLK2X                val     Video clock frequency (2x dot clock)
** SST_VIDEO_24BPP             0       Select 16-bit video output
** SST_VIDEO_24BPP             1       Select 24-bit video output
** SST_VIDEO_DISABLE           X       Turn off Video/Monitor refresh in FBI
** SST_VIDEO_FILTER_DISABLE    X       Disable video filtering
** SST_VIDEO_FILTER_THRESHOLD  hex     Set video filtering threshold
** SST_VIDEO_NOCLEAR           X       Do not clear buffers in sst1InitVideo()
** SST_VIDEO_CLEARCOLOR        hex     Clear screen color
** SST_VFIFO_THRESH            0-31    Select video fifo threshold
** SST_VSYNC                   hex     Specify value of vSync video register
**
** VOODOO_FILE                 name    Filename used in place of "voodoo.ini"
** VOODOO_PATH                 path    Path used to locate "voodoo.ini" file
**
*/

/* Original source: glide3x/sst1/init/initvg/dac.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Initialization code for initializing supported SST-1 DACs
*/


/* Original source: glide3x/sst1/init/initvg/info.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Routines to detect memory size, strapping pin, and other initialization
** configuration information.
**
*/

/* Original source: glide3x/sst1/init/initvg/util.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Utility routines for SST-1 Initialization code
**
*/


/* Original source: glide3x/sst1/init/initvg/video.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Initialization code for initializing SST-1 video unit
**
*/

/* Original source: glide3x/sst1/init/initvg/gamma.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Initialization code for loading SST-1 gamma tables
**
*/

/* Original source: glide3x/sst1/init/initvg/sli.c */
/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Initialization code for initializing scanline interleaving
**
*/

/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):
 * complete original initialization bodies and register declarations;
 * checked owned accesses, explicit board state and bounded waits.
 * See ciuki/PATCHES.md; original vendored bytes are unchanged. */
#define BIT(n) (1u << (n))
#define FXBIT(n) (1u << (n))
typedef struct vinit_sst1_vertex_tag {
    FxU32 x;            // 12.4 format
    FxU32 y;            // 12.4
} vinit_sst1_vertex;
typedef struct vinit_sst1_registers {        // THE CHIP
#ifndef SST96
                                // EXTERNAL registers
    FxU32 status;       // chip status, Read Only
    FxU32 reserved0;
    vinit_sst1_vertex vA;          // Vertex A,B,C
    vinit_sst1_vertex vB;
    vinit_sst1_vertex vC;

    FxI32 r;             // 12.12        Parameters
    FxI32 g;             // 12.12
    FxI32 b;             // 12.12
    FxI32 z;             // 20.12
    FxI32 a;             // 12.12
    FxI32 s;             // 14.18
    FxI32 t;             // 14.18
    FxI32 w;             //  2.30

    FxI32 drdx;                  // X Gradients
    FxI32 dgdx;
    FxI32 dbdx;
    FxI32 dzdx;
    FxI32 dadx;
    FxI32 dsdx;
    FxI32 dtdx;
    FxI32 dwdx;

    FxI32 drdy;                  // Y Gradients
    FxI32 dgdy;
    FxI32 dbdy;
    FxI32 dzdy;
    FxI32 dady;
    FxI32 dsdy;
    FxI32 dtdy;
    FxI32 dwdy;

    FxU32 triangleCMD;  // execute a triangle command (float)
    FxU32 reserved1;
    vinit_sst1_vertex FvA;                 // floating point version
    vinit_sst1_vertex FvB;
    vinit_sst1_vertex FvC;

    FxI32 Fr;                    // floating point version
    FxI32 Fg;
    FxI32 Fb;
    FxI32 Fz;
    FxI32 Fa;
    FxI32 Fs;
    FxI32 Ft;
    FxI32 Fw;

    FxI32 Fdrdx;
    FxI32 Fdgdx;
    FxI32 Fdbdx;
    FxI32 Fdzdx;
    FxI32 Fdadx;
    FxI32 Fdsdx;
    FxI32 Fdtdx;
    FxI32 Fdwdx;

    FxI32 Fdrdy;
    FxI32 Fdgdy;
    FxI32 Fdbdy;
    FxI32 Fdzdy;
    FxI32 Fdady;
    FxI32 Fdsdy;
    FxI32 Fdtdy;
    FxI32 Fdwdy;

    FxU32 FtriangleCMD;         // execute a triangle command
    FxU32 fbzColorPath;         // color select and combine
    FxU32 fogMode;              // fog Mode
    FxU32 alphaMode;            // alpha Mode
    FxU32 fbzMode;              // framebuffer and Z mode
    FxU32 lfbMode;              // linear framebuffer Mode
    FxU32 clipLeftRight;        // (6)10(6)10
    FxU32 clipBottomTop;        // (6)10(6)10

    FxU32 nopCMD;       // execute a nop command
    FxU32 fastfillCMD;  // execute a fast fill command
    FxU32 swapbufferCMD;// execute a swapbuffer command
    FxU32 fogColor;             // (8)888
    FxU32 zaColor;              // 8(8)16
    FxU32 chromaKey;            // (8)888
    FxU32 reserved2;
    FxU32 reserved3;

    FxU32 stipple;              // 32 bits, MSB masks pixels
    FxU32 c0;                   // 8.8.8.8 (ARGB)
    FxU32 c1;                   // 8.8.8.8 (ARGB)
    struct {                            // statistic gathering variables
        unsigned int fbiPixelsIn;
        unsigned int fbiChromaFail;
        unsigned int fbiZfuncFail;
        unsigned int fbiAfuncFail;
        unsigned int fbiPixelsOut;
    } stats;

    FxU32 fogTable[32];         // 64 entries, 2 per word, 2 bytes each

    FxU32 reserved8[8];

    FxU32 fbiInit4;
    FxU32 vRetrace;
    FxU32 backPorch;
    FxU32 videoDimensions;
    FxU32 fbiInit0;
    FxU32 fbiInit1;
    FxU32 fbiInit2;
    FxU32 fbiInit3;

    FxU32 hSync;
    FxU32 vSync;
    FxU32 clutData;
    FxU32 dacData;
    FxU32 videoFilterRgbThreshold;
    FxU32 reserved35[35];       // reserved51 became reserved35,
                                        // Grabbed remaining 16 for sst-96


//========================================================================
// Please treat as the SST-96 area.
// These belong in the SST_CHROMARANGE register
#define SST_CHROMARANGE_BLUE_EX         BIT(24) // Blue value in exclusive mode
#define SST_CHROMARANGE_GREEN_EX        BIT(25) // Green value in exclusive mode
#define SST_CHROMARANGE_RED_EX          BIT(26) // Red  value in exclusive mode
#define SST_CHROMARANGE_BLOCK_OR        BIT(27) // Union of all colors.
#define SST_ENCHROMARANGE               BIT(28)

// These belong in the clipLeftRight and clipTopBottom Registers.
#define SST_ENRECTCLIP01                BIT(31) //
#define SST_RECTCLIP_EX                 BIT(31) //

// Just to unconfuse myself:
//
//      CHIP            FBI-REV TMU-REV DEV-ID
//      SST1-0.6u       1       0       1
//      SST1-0.5u       2       1       1
//      SST-96          1       (1)     2
//
//      SST96h2 == H2
//      SST97   == H3
#define SST_DEVICE_ID_SST1      1
#define SST_DEVICE_ID_SST96     2
#define SST_DEVICE_ID_SST96h2   3
#define SST_DEVICE_ID_SST97     4


    FxU32 chromaRange;          // SST-96 specific
    FxU32 clipLeftRight1;       // SST-96 specific
    FxU32 clipBottomTop1;       // SST-96 specific
    FxU32 colBufferSetup;       // SST-96 specific
    FxU32 auxBufferSetup;       // SST-96 specific
    FxU32 texChipSel;           // SST-96 specific
    FxU32 swapPendCmd;          // SST-96 specific
    FxU32 reservedSST96[9];     // SST-96 specific

// End SST-96 area
//========================================================================

    FxU32 textureMode;          // texture Mode
    FxU32 tLOD;                 // texture LOD settings
    FxU32 tDetail;              // texture detail settings
    FxU32 texBaseAddr;          // current texture base address
    FxU32 texBaseAddr1;
    FxU32 texBaseAddr2;
    FxU32 texBaseAddr38;
    FxU32 trexInit0;            // hardware init bits
    FxU32 trexInit1;            // hardware init bits

    FxU32 nccTable0[12];        // NCC decode tables, bits are packed
    FxU32 nccTable1[12];        // 4 words Y, 4 words I, 4 words Q

#else
                                /* EXTERNAL registers */
    FxU32 status;       /* chip status, Read Only */
    FxU32 reserved001;  /* reserved001 */

    /* Fixed point version */
    vinit_sst1_vertex vA;                 /* Vertex A,B,C */
    vinit_sst1_vertex vB;
    vinit_sst1_vertex vC;

    /* Parameters, X gradients, Y gradients */
    FxI32 r;                     /* 12.12 */
    FxI32 drdx;                  /* 12.12 */
    FxI32 drdy;
    FxI32 g;
    FxI32 dgdx;
    FxI32 dgdy;
    FxI32 b;
    FxI32 dbdx;

    FxI32 dbdy;
    FxI32 z;                     /* 20.12 */
    FxI32 dzdx;                  /* 20.12 */
    FxI32 dzdy;                  /* ??? 12.12 */
    FxI32 a;                     /* 12.12 */
    FxI32 dadx;                  /* 12.12 */
    FxI32 dady;
    FxI32 s;                     /* 14.18 */

    FxI32 dsdx;                  /* 14.18 */
    FxI32 dsdy;
    FxI32 t;
    FxI32 dtdx;
    FxI32 dtdy;
    FxI32 w;                     /* 2.30 */
    FxI32 dwdx;                  /* 2.30 */
    FxI32 dwdy;

    FxU32 triangleCMD;  /* execute a triangle command (fixed) */
    FxU32 reserved021;

    /* Floating point version */
    vinit_sst1_vertex FvA;
    vinit_sst1_vertex FvB;
    vinit_sst1_vertex FvC;

    /* Parameters, X gradients, Y gradients */
    float Fr;
    float Fdrdx;
    float Fdrdy;
    float Fg;
    float Fdgdx;
    float Fdgdy;
    float Fb;
    float Fdbdx;

    float Fdbdy;
    float Fz;
    float Fdzdx;
    float Fdzdy;
    float Fa;
    float Fdadx;
    float Fdady;
    float Fs;

    float Fdsdx;
    float Fdsdy;
    float Ft;
    float Fdtdx;
    float Fdtdy;
    float Fw;
    float Fdwdx;
    float Fdwdy;

    /* commands except for triangleCMD */
    FxU32 FtriangleCMD; /* execute a triangle command (float) */
    FxU32 reserved041;  /* required cmd spacer for SST-96 */
    FxU32 nopCMD;       /* execute a nop command */
    FxU32 reserved043;  /* required cmd spacer for SST-96 */
    FxU32 fastfillCMD;  /* execute a fast fill command */
    FxU32 reserved045;  /* required cmd spacer for SST-96 */
    FxU32 swapbufferCMD; /* execute a swapbuffer command */
    FxU32 reserved047;  /* required cmd spacer for SST-96 */

    FxU32 swappendCMD;  /* increment swap pending count */
    FxU32 reserved049;  /* required cmd spacer for SST-96 */
    FxU32 reserved04A[6]; /* 0x04A to 0x04F */

                                /* state registers */
    FxU32 fbzColorPath; /* color select and combine */
    FxU32 fogMode;      /* fog Mode */
    FxU32 alphaMode;    /* alpha Mode */
                                FxU32 reserved053;
    FxU32 fbzMode;      /* color and auxiliary buffer control */
    FxU32 stipple;      /* 32 bits, MSB masks pixels */
    FxU32 c0;           /* 8.8.8.8 (ARGB) */
    FxU32 c1;           /* 8.8.8.8 (ARGB) */

    FxU32 fogColor;     /* (8)888 */
    FxU32 zaColor;      /* 8(8)16 */
    FxU32 chromaKey;    /* (8)888 */
    FxU32 chromaRange;  /* Chroma Range compare Values, Modes & Enable */
    FxU32 reserved05C[4]; /* 0x05C to 0x05F */

    FxU32 colBufferSetup; /* color buffer base address, stride, and mode */
    FxU32 auxBufferSetup; /* auxiliary buffer base address, stride */
    FxU32 clipLeftRight; /* (6)10(6)10 */
    FxU32 clipBottomTop; /* (6)10(6)10 */
    FxU32 clipLeftRight1; /* (6)10(6)10 */
    FxU32 clipBottomTop1; /* (6)10(6)10 */
    FxU32 reserved066[10]; /* 0x066 to 0x06F */

    FxU32 fogTable[32]; /* 64 entries, 2 per word, 2 bytes each */

    FxU32 fbijrInit0;   /* FBIjr Hardware Init 0 - General */
    FxU32 fbijrInit1;   /* FBIjr Hardware Init 1 - PUMA */
    FxU32 fbijrInit2;   /* FBIjr Hardware Init 2 - MEM FIFO Setup */
    FxU32 fbijrInit3;   /* FBIjr Hardware Init 3 - CMD FIFO Setup */
    FxU32 fbijrInit4;   /* FBIjr Hardware Init 4 - CMD FIFO Entry Count */
    FxU32 fbijrInit5;   /* FBIjr Hardware Init 5 - CMD FIFO Read Pointer */
    FxU32 reserved096[10]; /* 0x096 to 0x09F */

    FxU32 fbijrVersion; /* FBIjr Version (company, device, & board */
    struct {                    /* statistic gathering variables */
      unsigned int fbiPixelsIn; /* Pixel counter (number pixels processed) */
      unsigned int fbiChromaFail; /* Pixel counter (number pixels failed Chroma test) */
      unsigned int fbiZfuncFail; /* Pixel counter (number pixels failed Z test) */
      unsigned int fbiAfuncFail; /* Pixel counter (number pixels failed Alpha test) */
      unsigned int fbiPixelsOut; /* Pixel counter (number pixels drawn) */
    } stats;
    FxU32 reserved0A6[10]; /* 0x0A6 to 0x0AF */

    FxU32 reserved0B0[15];  /* 0x0B0 to 0x0BE */
    FxU32 texChipSel;       /* Texture Write Chip select */

    /* TMU registers */
    FxU32 textureMode;      /* texture Mode */
    FxU32 tLOD;             /* texture LOD settings */
    FxU32 tDetail;          /* texture detail settings */
    FxU32 texBaseAddr;      /* current texture base address */
    FxU32 texBaseAddr1;
    FxU32 texBaseAddr2;
    FxU32 texBaseAddr38;
    FxU32 trexInit0;        /* hardware init bits */
    FxU32 trexInit1;        /* hardware init bits */
    FxU32 nccTable0[12];    /* NCC decode tables, bits are packed */
    FxU32 nccTable1[12];    /* 4 words Y, 4 words I, 4 words Q */

    FxU32 reserved0E1[31];  /* 0x0E1 to 0x0FF */
#endif
} vinit_sst1_registers;
#define VINIT_OFFSET(field) ((uint32_t)offsetof(vinit_sst1_registers, field))
#define VINIT_TMU(n, field) ((0x800u << (n)) + VINIT_OFFSET(field))
#define SENSE0 0xBADBEEF1
#define SENSE1 0xF2A916B5
#define SENSE2 0x92F56EB0
#define SST1_PCI_BUS_SNOOP0 0x44u
#define SST1_PCI_BUS_SNOOP1 0x48u
#define SST1_PCI_BUS_SNOOP_0 0x44u
#define SST1_PCI_BUS_SNOOP_1 0x48u
#define SST1_PCI_INIT_ENABLE 0x40u
#define SST1_PCI_VCLK_DISABLE 0xe0u
#define SST1_PCI_VCLK_ENABLE 0xc0u
#define SST_AI88                 (13u<<SST_TFORMAT_SHIFT)
#define SST_TFORMAT_SHIFT       8
#define SST_ALT_REGMAPPING              BIT(0)
#define SST_BUSY                BIT(9)
#define SST_CC_MONE              (0u<<SST_CC_MSELECT_SHIFT)
#define SST_CC_MSELECT_SHIFT    10
#define SST_CC_PASS       (SST_CC_MONE)
#define SST_CLUTDATA_BLUE_SHIFT            0
#define SST_CLUTDATA_GREEN_SHIFT           8
#define SST_CLUTDATA_INDEX_SHIFT           24
#define SST_CLUTDATA_RED_SHIFT             16
#define SST_DISEN_RD_AHEAD_WR_RD        BIT(31)
#define SST_DISPLAYED_BUFFER    (0x3u<<SST_DISPLAYED_BUFFER_SHIFT)
#define SST_DISPLAYED_BUFFER_SHIFT 10
#define SST_DRAM_BANKING_CONFIG         BIT(1)
#define SST_DRAM_REFRESH_16MS              (0x30u << SST_DRAM_REFRESH_CNTR_SHIFT)
#define SST_DRAM_REFRESH_CNTR_SHIFT     23
#define SST_DRAM_REFRESH_CNTR            (0x1FFu<<SST_DRAM_REFRESH_CNTR_SHIFT)
#define SST_DRAWBUFFER_FRONT            (0u<<SST_DRAWBUFFER_SHIFT)
#define SST_DRAWBUFFER_SHIFT    14
#define SST_ENDITHER            BIT(8)
#define SST_ENTEXTUREMAP        BIT(27)
#define SST_EN_DRAM_BANKED              BIT(20)
#define SST_EN_DRAM_RD_AHEAD_FIFO       BIT(21)
#define SST_EN_DRAM_REFRESH             BIT(22)
#define SST_EN_ENDIAN_SWAPPING             BIT(3)
#define SST_EN_FAST_RAS_READ            BIT(5)
#define SST_EN_FAST_RD_AHEAD_WR         BIT(7)
#define SST_EN_LFB_MEMFIFO      BIT(11)
#define SST_EN_LFB_RDAHEAD                 BIT(1)
#define SST_EN_TEX_MEMFIFO      BIT(12)
#define SST_EN_VGA_PASSTHRU     BIT(0)
#define SST_FBIINIT0_DEFAULT               0x00000410
#define SST_FBIINIT1_DEFAULT               0x00201102
#define SST_FBIINIT2_DEFAULT               0x80000040
#define SST_FBIINIT3_DEFAULT               0x001E4000
#define SST_FBIINIT4_DEFAULT               0x00000001
#define SST_FBI_BUSY            BIT(7)
#define SST_FBI_DACTYPE_ATT                0
#define SST_FBI_DACTYPE_ICS                1
#define SST_FBI_DACTYPE_TI                 2
#define SST_FBI_MEM_TYPE                   (0x7u<<SST_FBI_MEM_TYPE_SHIFT)
#define SST_FBI_MEM_TYPE_SHIFT             8
#define SST_FT_CLK_DEL_ADJ                 (0xFu<<SST_FT_CLK_DEL_ADJ_SHIFT)
#define SST_FT_CLK_DEL_ADJ_SHIFT           13
#define SST_GRX_RESET                      BIT(1)
#define SST_INITWR_EN                   BIT(0)
#define SST_LFB_565              (0u<<SST_LFB_FORMAT_SHIFT)
#define SST_LFB_FORMAT_SHIFT    0
#define SST_LFB_ADDR            BIT(22)
#define SST_LFB_READBACKBUFFER   (1u<<SST_LFB_READBUFSELECT_SHIFT)
#define SST_LFB_READBUFSELECT_SHIFT     6
#define SST_LFB_READDEPTHABUFFER (2u<<SST_LFB_READBUFSELECT_SHIFT)
#define SST_LFB_READFRONTBUFFER  (0u<<SST_LFB_READBUFSELECT_SHIFT)
#define SST_LFB_READ_EN                 BIT(3)
#define SST_LFB_RGBALANES_ARGB (0u<<SST_LFB_RGBALANES_SHIFT)
#define SST_LFB_RGBALANES_SHIFT         9
#define SST_LFB_WRITEBACKBUFFER  (1u<<SST_LFB_WRITEBUFSELECT_SHIFT)
#define SST_LFB_WRITEBUFSELECT_SHIFT    4
#define SST_LFB_WRITEFRONTBUFFER (0u<<SST_LFB_WRITEBUFSELECT_SHIFT)
#define SST_LFB_ZZ               (15u<<SST_LFB_FORMAT_SHIFT)
#define SST_MEM_FIFO_EN         BIT(13)
#define SST_PCI_BUS_SNOOP_DEFAULT          0x0
#define SST_PCI_FIFOWR_EN               BIT(1)
#define SST_PCI_FIFO_RESET                 BIT(2)
#define SST_PCI_RDWS_2                     BIT(0)
#define SST_PCI_WRWS_1                  BIT(1)
#define SST_RGB565               (10u<<SST_TFORMAT_SHIFT)
#define SST_RGBSEL_C1            (2u<<SST_RGBSELECT_SHIFT)
#define SST_RGBSELECT_SHIFT     0
#define SST_RGBSEL_TREXOUT       SST_RGBSEL_TMUOUT
#define SST_RGBSEL_TMUOUT        (1u<<SST_RGBSELECT_SHIFT)
#define SST_RGBWRMASK           BIT(9)
#define SST_SCANLINE_SLV_OWNPCI         BIT(10)
#define SST_SLI_DETECT                     BIT(2)
#define SST_ST_FRACBITS 18
#define SST_SWAP_ALGORITHM              (0x3u<<SST_SWAP_ALGORITHM_SHIFT)
#define SST_SWAP_ALGORITHM_SHIFT        9
#define SST_SWAP_VSYNC                   (0u<<SST_SWAP_ALGORITHM_SHIFT)
#define SST_TCA_PASS      (SST_TCA_MONE)
#define SST_TCA_MONE             (0u<<SST_TCA_MSELECT_SHIFT)
#define SST_TCA_MSELECT_SHIFT   23
#define SST_TCA_REPLACE   (SST_TCA_ZERO_OTHER | SST_TCA_ADD_CLOCAL)
#define SST_TCA_ZERO_OTHER      BIT(21)
#define SST_TCA_ADD_CLOCAL      BIT(27)
#define SST_TC_PASS       (SST_TC_MONE)
#define SST_TC_MONE              (0u<<SST_TC_MSELECT_SHIFT)
#define SST_TC_MSELECT_SHIFT    14
#define SST_TC_REPLACE    (SST_TC_ZERO_OTHER | SST_TC_ADD_CLOCAL)
#define SST_TC_ZERO_OTHER       BIT(12)
#define SST_TC_ADD_CLOCAL       BIT(18)
#define SST_TEXMAP_DISABLE                 BIT(6)
#define SST_TEX_RG_TTCII_INH               BIT(16)
#define SST_TEX_TF_CLK_DEL_ADJ             (0xFu<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT)
#define SST_TEX_TF_CLK_DEL_ADJ_SHIFT       12
#define SST_TEX_TT_FIFO_SIL                (0xFu<<SST_TEX_TT_FIFO_SIL_SHIFT)
#define SST_TEX_TT_FIFO_SIL_SHIFT          7
#define SST_TEX_USE_RG_TTCII_INH           BIT(17)
#define SST_TF_FIFO_THRESH                 (0x1Fu<<SST_TF_FIFO_THRESH_SHIFT)
#define SST_TF_FIFO_THRESH_SHIFT           17
#define SST_TREX0INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#define SST_TREXINIT0_DEFAULT    ( (SST_EN_TEX_MEM_REFRESH)     | (0x020u << SST_TEX_MEM_REFRESH_SHIFT)    | (SST_TEX_MEM_PAGE_SIZE_9BITS)    | (SST_TEX_MEM_SECOND_RAS_BIT_BIT18)    | (SST_EN_TEX_MEM_SECOND_RAS)    | (SST_TEX_MEM_TYPE_EDO)    | (SST_TEX_MEM_DATA_SIZE_16BIT)    | (0 & SST_TEX_MEM_DO_EXTRA_CAS)    | (0 & SST_TEX_MEM2)  )
#define SST_EN_TEX_MEM_REFRESH             BIT(0)
#define SST_TEX_MEM_REFRESH_SHIFT          1
#define SST_TEX_MEM_PAGE_SIZE_9BITS        (0x1u<<SST_TEX_MEM_PAGE_SIZE_SHIFT)
#define SST_TEX_MEM_PAGE_SIZE_SHIFT        10
#define SST_TEX_MEM_SECOND_RAS_BIT_BIT18   (0x1u<<SST_TEX_MEM_SECOND_RAS_BIT_SHIFT)
#define SST_TEX_MEM_SECOND_RAS_BIT_SHIFT   12
#define SST_EN_TEX_MEM_SECOND_RAS          BIT(14)
#define SST_TEX_MEM_TYPE_EDO               (0x0u<<SST_TEX_MEM_TYPE_SHIFT)
#define SST_TEX_MEM_TYPE_SHIFT             15
#define SST_TEX_MEM_DATA_SIZE_16BIT        0x0
#define SST_TEX_MEM_DO_EXTRA_CAS           BIT(19)
#define SST_TEX_MEM2                       BIT(20)
#define SST_TREX0INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#define SST_TREXINIT1_DEFAULT    ( (SST_TEX_SCANLINE_INTERLEAVE_MASTER)    | (0 & SST_EN_TEX_SCANLINE_INTERLEAVE)    | (0x8u << SST_TEX_FT_FIFO_SIL_SHIFT)    | (0x8u << SST_TEX_TT_FIFO_SIL_SHIFT)    | (0xfu << SST_TEX_TF_CLK_DEL_ADJ_SHIFT)    | (0 & SST_TEX_RG_TTCII_INH)    | (0 & SST_TEX_USE_RG_TTCII_INH)    | (0 & SST_TEX_SEND_CONFIG)    | (0 & SST_TEX_RESET_FIFO)    | (0 & SST_TEX_RESET_GRX)    | (0u << SST_TEX_PALETTE_DEL_SHIFT)    | (0u << SST_TEX_SEND_CONFIG_SEL_SHIFT) )
#define SST_TEX_SCANLINE_INTERLEAVE_MASTER 0x0
#define SST_EN_TEX_SCANLINE_INTERLEAVE     BIT(1)
#define SST_TEX_FT_FIFO_SIL_SHIFT          2
#define SST_TEX_SEND_CONFIG                BIT(18)
#define SST_TEX_RESET_FIFO                 BIT(19)
#define SST_TEX_RESET_GRX                  BIT(20)
#define SST_TEX_PALETTE_DEL_SHIFT          21
#define SST_TEX_SEND_CONFIG_SEL_SHIFT      23
#define SST_TREX1INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#define SST_TREX1INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#define SST_TREX2INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#define SST_TREX2INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#define SST_TREX_BUSY           SST_TMU_BUSY
#define SST_TMU_BUSY            BIT(8)
#define SST_VIDEO_BLANK_EN              BIT(12)
#define SST_VIDEO_BUFFER_OFFSET         (0x1FFu<<SST_VIDEO_BUFFER_OFFSET_SHIFT)
#define SST_VIDEO_BUFFER_OFFSET_SHIFT   11
#define SST_VIDEO_RESET                 BIT(8)
#define SST_VIDEO_TILES_IN_X            (0xFu<<SST_VIDEO_TILES_IN_X_SHIFT)
#define SST_VIDEO_TILES_IN_X_SHIFT      4
#define SST_VRETRACE            BIT(6)
#define SST_XY_FRACBITS  4
#define SST_ZAWRMASK            BIT(10)
#define XY_ONE (1u<<SST_XY_FRACBITS)
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitRegisters(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_sst1_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitShutdown(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitCalcGrxClk(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGrxClk(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_sst1_readAndSum4x4(struct voodoo_init *u, void *sstbase, FxU32 x, FxU32 y,
		FxU32 *r_sum, FxU32 *g_sum, FxU32 *b_sum);
static __attribute__((unused, noinline)) void
vinit_sst1_drawTriangle(struct voodoo_init *u, void *sstbase, int x, int y, int tSize);
static __attribute__((unused, noinline)) FxBool
vinit_sst1_initSumTables(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_sst1_unDither(struct voodoo_init *u, FxU32 r_sum, FxU32 g_sum, FxU32 b_sum, FxU32 *result);
static __attribute__((unused, noinline)) FxBool
vinit_sst1_getTmuConfigData(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxU32 vinit_sst1_sense(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
		   FxU32 mem, FxU32 init);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetTmuMemory(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
	FxU32 *TmuMemorySize);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetTmuInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) int vinit_sst1_fbiMemSize(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetFbiInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitFillDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitIdle(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_sst1_sst1InitIdleLoop(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitIdleFBI(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitIdleFBINoNOP(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxU32 vinit_sst1_sst1InitReturnStatus(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitClearSwapPending(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitVgaPassCtrl(struct voodoo_init *u, void *sstbase, FxU32 enable);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitResetTmus(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_sst1_sst1InitSetResolution(struct voodoo_init *u, void *sstbase,
    struct voodoo_init_timing *sstVideoRez, FxU32 Banked);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitSetVidMode(struct voodoo_init *u, void *sstbase, FxU32 video16BPP);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitSetVidClk(struct voodoo_init *u, void *sstbase, uint32_t vidClkFreq);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitSetGrxClk(struct voodoo_init *u, void *sstbase,
  struct voodoo_init_clock *sstGrxClk);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries,
FxU32 *r, FxU32 *g, FxU32 *b);
static __attribute__((unused, noinline)) FxU32 vinit_sst1_sst1InitSliDetect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitRegisters(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 n, tf_fifo_thresh;
    FxU32 ft_clk_del, tf0_clk_del, tf1_clk_del, tf2_clk_del;
    struct voodoo_init_clock sstGrxClk;

    const char *envp;
    int i;

    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(vinit_getenv(u, ("SST_IGNORE_INIT_REGISTERS"))) {
        INIT_PRINTF(("WARNING: Ignoring sst1InitRegisters()...\n"));
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
        return(FXTRUE);
    }

    /* Disable video clock */
    vinit_config_write(u, SST1_PCI_VCLK_DISABLE, 0x0);

    /* Enable writes to the FBIINIT registers */
    /* Do not allow writes into the pci fifo until everything is reset */
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, SST_INITWR_EN);

    /* Reset Snoop registers to default values */
#if 0
    vinit_config_write(u, SST1_PCI_BUS_SNOOP0, SST_PCI_BUS_SNOOP_DEFAULT);
    vinit_config_write(u, SST1_PCI_BUS_SNOOP1, SST_PCI_BUS_SNOOP_DEFAULT);
#else
    vinit_config_write(u, SST1_PCI_BUS_SNOOP_0, SST_PCI_BUS_SNOOP_DEFAULT);
    vinit_config_write(u, SST1_PCI_BUS_SNOOP_1, SST_PCI_BUS_SNOOP_DEFAULT);
#endif
    vinit_sst1_sst1InitReturnStatus(u, sstbase); /* Stall - can't call IdleFbi because */
                                   /* FBI could be hung at this stage */
    vinit_sst1_sst1InitReturnStatus(u, sstbase);
    vinit_sst1_sst1InitReturnStatus(u, sstbase);

    /* Adjust Fbi-to-Trex clock delay value */
    /* Adjust Trex-to-Fbi FIFO */
    envp = vinit_getenv(u, ("SST_TF_FIFO_THRESH"));
    if(!envp || (ini_scan(envp, "%i", &tf_fifo_thresh) != 1))
        tf_fifo_thresh = 0x8;
    INIT_PRINTF(("sst1InitRegisters(): Setting TREX-to-FBI FIFO THRESHOLD to 0x%x...\n",
        tf_fifo_thresh));
    /* Set ft_clk_del for 16 MHz bringup */
    if(u->b->revision == 2)
        /* .5 micron */
        ft_clk_del = 0x8; /* Okay for 16 MHz startup... */
    else
        /* .6 micron */
        ft_clk_del = 0xa; /* Okay for 16 MHz startup... */
    envp = vinit_getenv(u, ("SST_PFT_CLK_DEL"));
    if(envp && (ini_scan(envp, "%i", &i) == 1))
      ft_clk_del = i;
    INIT_PRINTF(("sst1InitRegisters(): Setting PRELIM FT-CLK delay to 0x%x...\n", ft_clk_del));
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3),
        (SST_FBIINIT3_DEFAULT & ~(SST_FT_CLK_DEL_ADJ | SST_TF_FIFO_THRESH)) |
        (ft_clk_del << SST_FT_CLK_DEL_ADJ_SHIFT) |
        (tf_fifo_thresh << SST_TF_FIFO_THRESH_SHIFT));

    /* Wait for Fbi-to-Trex clock delay value to propogate */
    vinit_sst1_sst1InitReturnStatus(u, sstbase); /* Stall - can't call IdleFbi because */
                                   /* FBI could be hung at this stage */

    vinit_sst1_sst1InitReturnStatus(u, sstbase);
    vinit_sst1_sst1InitReturnStatus(u, sstbase);

    /* Reset graphics and video units */
    /* Must reset video unit before graphics unit, otherwise video unit could */
    /* potentially hang waiting for the graphics unit to respond */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);

    /* don't wait for idle b/c grx could be hung */
    vinit_sst1_sst1InitReturnStatus(u, sstbase);
    vinit_sst1_sst1InitReturnStatus(u, sstbase);
    vinit_sst1_sst1InitReturnStatus(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0),
      vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | (SST_GRX_RESET | SST_PCI_FIFO_RESET));

    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Unreset PCI FIFO... */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_RESET);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Unreset graphics subsystem */
    /* THIS MUST BE PRESENT OTHERWISE THE PCI FIFO WILL NEVER DRAIN! */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Reset all FBI and TREX Init registers */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), SST_FBIINIT0_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), SST_FBIINIT1_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), SST_FBIINIT2_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3),
        (SST_FBIINIT3_DEFAULT & ~(SST_FT_CLK_DEL_ADJ | SST_TF_FIFO_THRESH)) |
        (ft_clk_del << SST_FT_CLK_DEL_ADJ_SHIFT) |
        (tf_fifo_thresh << SST_TF_FIFO_THRESH_SHIFT));
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), SST_FBIINIT4_DEFAULT);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);  /* Wait until init regs are reset */

    /* Enable writes to the FBIINIT registers and allow pushes onto PCI FIFO */
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, (SST_INITWR_EN | SST_PCI_FIFOWR_EN));

    /* Determine DAC Type */
    if((!dac_detect(u->b)) == FXFALSE) {
        INIT_PRINTF(("sst1InitRegisters(): Could not detect DAC...\n"));
        return(FXFALSE);
    }

    /* set TREX0 init values */
    envp = vinit_getenv(u, ("SST_TREX0INIT0"));
    if(envp && (ini_scan(envp, "%i", &u->b->tmu_init0[0]) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX0INIT0 environment variable\n"));
    } else
        u->b->tmu_init0[0] = SST_TREX0INIT0_DEFAULT;

    INIT_PRINTF(("sst1InitRegisters(): Storing TREX0INIT0=0x%x\n",
        u->b->tmu_init0[0]));
    envp = vinit_getenv(u, ("SST_TREX0INIT1"));
    if(envp && (ini_scan(envp, "%i", &u->b->tmu_init1[0]) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX0INIT1 environment variable\n"));
    } else
        u->b->tmu_init1[0] = SST_TREX0INIT1_DEFAULT;
    envp = vinit_getenv(u, ("SST_PTF0_CLK_DEL"));
    if(envp && (ini_scan(envp, "%i", &tf0_clk_del) == 1) ) {
        u->b->tmu_init1[0] = (u->b->tmu_init1[0] &
            ~SST_TEX_TF_CLK_DEL_ADJ) |
            (tf0_clk_del<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    }
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX0INIT1=0x%x\n",
        u->b->tmu_init1[0]));

    vinit_write(u, sstbase, VINIT_TMU(0, trexInit0), u->b->tmu_init0[0]);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0]);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* set TREX1 init values */
    envp = vinit_getenv(u, ("SST_TREX1INIT0"));
    if(envp && (ini_scan(envp, "%i", &u->b->tmu_init0[1]) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX1INIT0 environment variable\n"));
    } else
        u->b->tmu_init0[1] = SST_TREX1INIT0_DEFAULT;
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX1INIT0=0x%x\n",
        u->b->tmu_init0[1]));
    envp = vinit_getenv(u, ("SST_TREX1INIT1"));
    if(envp && (ini_scan(envp, "%i", &u->b->tmu_init1[1]) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX1INIT1 environment variable\n"));
    } else
        u->b->tmu_init1[1] = SST_TREX1INIT1_DEFAULT;
    envp = vinit_getenv(u, ("SST_PTF1_CLK_DEL"));
    if(envp && (ini_scan(envp, "%i", &tf1_clk_del) == 1) ) {
        u->b->tmu_init1[1] = (u->b->tmu_init1[1] &
            ~SST_TEX_TF_CLK_DEL_ADJ) |
            (tf1_clk_del<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    }
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX1INIT1=0x%x\n",
        u->b->tmu_init1[1]));

    vinit_write(u, sstbase, VINIT_TMU(1, trexInit0), u->b->tmu_init0[1]);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), u->b->tmu_init1[1]);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* set TREX2 init values */
    envp = vinit_getenv(u, ("SST_TREX2INIT0"));
    if(envp && (ini_scan(envp, "%i", &u->b->tmu_init0[2]) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX2INIT0 environment variable\n"));
    } else
        u->b->tmu_init0[2] = SST_TREX2INIT0_DEFAULT;
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX2INIT0=0x%x\n",
        u->b->tmu_init0[2]));
    envp = vinit_getenv(u, ("SST_TREX2INIT1"));
    if(envp && (ini_scan(envp, "%i", &u->b->tmu_init1[2]) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX2INIT1 environment variable\n"));
    } else
        u->b->tmu_init1[2] = SST_TREX2INIT1_DEFAULT;
    envp = vinit_getenv(u, ("SST_PTF2_CLK_DEL"));
    if(envp && (ini_scan(envp, "%i", &tf2_clk_del) == 1) ) {
        u->b->tmu_init1[2] = (u->b->tmu_init1[2] &
            ~SST_TEX_TF_CLK_DEL_ADJ) |
            (tf2_clk_del<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    }
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX2INIT1=0x%x\n",
        u->b->tmu_init1[2]));

    vinit_write(u, sstbase, VINIT_TMU(2, trexInit0), u->b->tmu_init0[2]);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(2, trexInit1), u->b->tmu_init1[2]);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Set clock at 16 MHz to sense TREX configuration... */
    if(vinit_clock(u, 16000u, &sstGrxClk) == FXFALSE)
        return(FXFALSE);
    if(vinit_sst1_sst1InitSetGrxClk(u, sstbase, &sstGrxClk) == FXFALSE)
        return(FXFALSE);

    /* Set PCI wait-states */
    if(vinit_getenv(u, ("SST_SLOWPCIWR"))) {
        INIT_PRINTF(("sst1InitRegisters(): Setting up SLOW PCI Writes...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_PCI_WRWS_1);
    } else
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_PCI_WRWS_1);

    if(vinit_getenv(u, ("SST_FASTPCIRD"))) {
        INIT_PRINTF(("sst1InitRegisters(): Setting up FAST PCI Reads...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) & ~SST_PCI_RDWS_2);
    }
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Enable Linear frame buffer reads */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_LFB_READ_EN);

    /* Swapbuffer algorithm is based on VSync initially */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_SWAP_ALGORITHM) |
      SST_SWAP_VSYNC);

    /* Enable LFB read-aheads */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) | SST_EN_LFB_RDAHEAD);

    /* Enable triangle alternate register mapping */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) | SST_ALT_REGMAPPING);

#if 0
    /* Enable Endian Byte Swapping */
    /* Do not enable byte swapping due to potential bug in FBI... */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_EN_ENDIAN_SWAPPING);
#endif

    /* Setup DRAM Refresh */
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_DRAM_REFRESH_CNTR) |
        SST_DRAM_REFRESH_16MS);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) | SST_EN_DRAM_REFRESH);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    envp = vinit_getenv(u, ("SST_FASTMEM"));
    if(envp)
        n = vinit_atoi(u, envp);
    else
        n = 1;

    if(n) {
        INIT_PRINTF(("sst1InitRegisters(): Setting up FAST DRAM Configuration\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) | (SST_EN_FAST_RAS_READ |
          SST_EN_DRAM_RD_AHEAD_FIFO | SST_EN_FAST_RD_AHEAD_WR));
    } else
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_DISEN_RD_AHEAD_WR_RD);

    /* Return all other registers to their power-on state */
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_sst1_sst1InitSetResolution(u, sstbase, &u->timing640, 0);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Get DRAMs up and running (refresh is already enabled)... */
    vinit_write(u, sstbase, VINIT_OFFSET(c1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(zaColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(clipLeftRight), 100); /* draw into 50x50 area */
    vinit_write(u, sstbase, VINIT_OFFSET(clipBottomTop), 100);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_RGBWRMASK | SST_ZAWRMASK);
    vinit_write(u, sstbase, VINIT_OFFSET(fastfillCMD), 0x0);   /* Frontbuffer & Z/A */
    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x1); /* Clear fbistat registers after clearing screen */
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    vinit_sst1_sst1InitRenderingRegisters(u, sstbase);
    if(vinit_sst1_sst1InitFillDeviceInfo(u, sstbase, u->b) == FXFALSE) {
        INIT_PRINTF(("sst1InitRegisters(): ERROR filling DeviceInfo...\n"));
        return(FXFALSE);
    }

    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_sst1_sst1InitRenderingRegisters(u, sstbase);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* LFB writes stored in memory FIFO? */
    envp = vinit_getenv(u, ("SST_MEMFIFO_LFB"));
    if(envp)
        n = vinit_atoi(u, envp);
    else
        n = 1;
    if(n) {
        INIT_PRINTF(("sst1InitRegisters(): LFB Writes go through memory FIFO...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_EN_LFB_MEMFIFO);
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    }

    /* Texture memory writes stored in memory FIFO? */
    envp = vinit_getenv(u, ("SST_MEMFIFO_TEX"));
    if(envp)
        n = vinit_atoi(u, envp);
    else
        n = 1;
    if(n) {
        INIT_PRINTF(("sst1InitRegisters(): TEXTURE Writes go through memory FIFO...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_EN_TEX_MEMFIFO);
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    }

    vinit_write(u, sstbase, VINIT_OFFSET(vRetrace), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(backPorch), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(videoDimensions), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(hSync), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(vSync), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(videoFilterRgbThreshold), 0x0);

    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);  /* Wait until init regs are reset */

    if(vinit_getenv(u, ("SST_TEXMAP_DISABLE"))) {
        INIT_PRINTF(("sst1InitRegisters() WARNING: Disabling texture mapping\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) | SST_TEXMAP_DISABLE);
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    }
    INIT_PRINTF(("sst1InitRegisters(): exiting with status %d...\n", FXTRUE));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_sst1_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 i;


    vinit_write(u, sstbase, VINIT_OFFSET(vA.x), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(vA.y), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(vB.x), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(vB.y), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(vC.x), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(vC.y), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(r), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(g), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(b), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(z), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(a), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(s), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(t), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(w), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(drdx), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dgdx), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dbdx), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dzdx), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dadx), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dsdx), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dtdx), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dwdx), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(drdy), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dgdy), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dbdy), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dzdy), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dady), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dsdy), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dtdy), 0x0); vinit_write(u, sstbase, VINIT_OFFSET(dwdy), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(fogMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(alphaMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(clipLeftRight), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(clipBottomTop), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(fogColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(zaColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(chromaKey), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(stipple), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c1), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x1);   /* Clear fbistat registers */

    for(i=0;!u->b->fault && ( i<32); i++)
        vinit_write(u, sstbase, VINIT_OFFSET(fogTable) + sizeof(FxU32)*(i), 0x0);

    /* clear TMU registers */
    vinit_write(u, sstbase, VINIT_OFFSET(textureMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tDetail), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr2), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr38), 0x0);

    for(i=0;!u->b->fault && ( i<12); i++) {
        vinit_write(u, sstbase, VINIT_OFFSET(nccTable0) + sizeof(FxU32)*(i), 0x0);
        vinit_write(u, sstbase, VINIT_OFFSET(nccTable1) + sizeof(FxU32)*(i), 0x0);
    }
    vinit_sst1_sst1InitIdle(u, sstbase);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitShutdown(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    void *sstMaster = sstbase;
    void *sstSlave = u->slave;
    void *sstPtr;
    FxU32 n;
    FxU32 SliEnable = u->sli;
    struct voodoo_init_clock sstGrxClk;

    if(!sstbase)
        return(FXFALSE);

    /* Wait for the SST-1 to finish rendering... */
    vinit_sst1_sst1InitIdle(u, sstbase);

    if(u->sli) {
        if(vinit_shutdown_sli(u, sstbase) == FXFALSE)
            return(FXFALSE);
    }

#ifdef __DOS32__
    /*
     * HACK alert. -MS
     *
     * There's a pciClose(), but nobody calls it. This is needed by the
     * DOS DPMI services to close fxmemmap.vxd.
     *
     * We need to move this to the "appropriate" place, wherever that may be.
     */
    /*/* PCI authority is released by the owner after shutdown. */ [dBorca] not just yet! We still need PCI to shutdown */
#endif

    if(vinit_getenv(u, ("SST_NOSHUTDOWN"))) {
        INIT_PRINTF(("sst1InitShutdown(): Bypassing shutdown with SST_NOSHUTDOWN\n"));
        goto noshutdown;
    }

    n = 0;
    for ( ;; ) {
        if(!n)
            sstPtr = sstMaster;
        else
            sstPtr = sstSlave;

        if(vinit_check(u, sstPtr) == FXFALSE)
            return(FXFALSE);

        INIT_PRINTF(("sst1InitShutdown(): Shutting down SST-1 #%d...\n", n));

        /* Reset video unit to guarantee no contentions on the memory bus */
        /* Blank DAC so VGA Passthru works properly */
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit1),
          vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit1)) | (SST_VIDEO_RESET | SST_VIDEO_BLANK_EN));
        /* Turn off dram refresh to guarantee no contentions on the
           memory bus */
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit2), vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit2)) & ~SST_EN_DRAM_REFRESH);

        /* Reset graphics subsystem */
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit0),
          vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit0)) | (SST_GRX_RESET | SST_PCI_FIFO_RESET));
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstPtr);
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit0), vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_RESET);
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstPtr);
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit0), vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstPtr);

        /* Turnaround VGA_PASS to allow VGA monitor */
        vinit_sst1_sst1InitVgaPassCtrl(u, sstPtr, 1);

        vinit_sst1_sst1InitIdleFBINoNOP(u, sstPtr);

        /* Set clock at 30 MHz to reduce power consumption... */
        vinit_clock(u, 30000u, &sstGrxClk);
        if(vinit_sst1_sst1InitSetGrxClk(u, sstPtr, &sstGrxClk) == FXFALSE)
            return(FXFALSE);
        u->b->grx_done = 0;

        if((++n > 1) || !SliEnable)
            break;
    }

    noshutdown: ;

    vinit_sst1_sst1InitIdle(u, sstbase);
    INIT_PRINTF(("sst1InitShutdown(): Returning with status %d...\n", FXTRUE));
#ifdef INIT_OUTPUT
    if ( sst1InitMsgFile != stdout && sst1InitMsgFile )
        fclose(sst1InitMsgFile);
#endif
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitCalcGrxClk(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 clkFreq;
    const char *e;

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    e = vinit_getenv(u, ("SST_GRXCLK"));
    if(e) {
        INIT_PRINTF(("sst1InitCalcGrxClk(): Overriding default clk frequency with SST_GRXCLK\n"));
        clkFreq = vinit_atoi(u, e);
        if(clkFreq < 16)
            clkFreq = 16;
    } else {
        /* Setup memory clock frequency based on board strapping bits... */
        if(u->b->board_id == 0x0) {
            /* Obsidian GE Fab */
            clkFreq = 40 + (((u->b->tmu_config >> 3) & 0x7) << 2) +
                (u->b->fbi_config & 0x3);
        } else {
            /* Obsidian Pro Fab */
            clkFreq = 40 + (((u->b->tmu_config >> 3) & 0x7) << 2) +
                (u->b->fbi_config & 0x3);
            /* Fix for legacy/existing boards */
            if(clkFreq == 54)
                clkFreq = 50;
        }
    }
    u->b->grx_mhz = clkFreq;
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGrxClk(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    struct voodoo_init_clock sstGrxClk;

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);
    if(u->b->grx_done)
        return(FXTRUE);
    u->b->grx_done = 1;

    INIT_PRINTF(("sst1InitGrxClk(): Setting up %d MHz Graphics Clock...\n",
        u->b->grx_mhz));
    if(vinit_clock(u, vinit_mhz(u, u->b->grx_mhz),
      &sstGrxClk) == FXFALSE)
        return(FXFALSE);

    return(vinit_sst1_sst1InitSetGrxClk(u, sstbase, &sstGrxClk));
}

static __attribute__((unused, noinline)) FxBool
vinit_sst1_readAndSum4x4(struct voodoo_init *u, void *sstbase, FxU32 x, FxU32 y,
		FxU32 *r_sum, FxU32 *g_sum, FxU32 *b_sum)
{
    (void)sstbase;
    FxU32 rd_x, rd_y;
    FxU32 rd_col = 0;
    FxU32 rd_r, rd_g, rd_b;


    /* wait for idle board */
    vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_RGBALANES_ARGB | SST_LFB_READFRONTBUFFER);
    vinit_sst1_sst1InitIdle(u, sstbase);
    if (x & 1) {
	INIT_PRINTF(("ERROR: readAndSum4x4 must have an even X (%d)\n", x));
	return(FXFALSE);
    }

    /* get 16 pixels (4 x 4 array) from frame buffer and sum the colors */
    *r_sum = 0;
    *g_sum = 0;
    *b_sum = 0;

    for (rd_y = 0; rd_y < 4; rd_y++) {		/* read 4 scanlines */
	for (rd_x = 0; rd_x < 4; rd_x ++) {
	    if ((rd_x & 1)==0) {		/* read 2 pixels at a time */
		rd_col =
		  vinit_read(u, sstbase, ((SST_LFB_ADDR + (y+rd_y)*2048 + (x+rd_x)*2) >> 2) * 4u);
	    }
	    else rd_col >>= 16;
	    rd_r = ((rd_col >> 11) & 0x1f) << 3;
	    rd_g = ((rd_col >>  5) & 0x3f) << 2;
	    rd_b = ((rd_col >>  0) & 0x1f) << 3;
	    *r_sum += rd_r;
	    *g_sum += rd_g;
	    *b_sum += rd_b;
	    INIT_INFO((4,"%d,%d = rd_col: 0x%04x   rgb: %02x %02x %02x\n",
		    rd_x, rd_y, (rd_col & 0xffff), rd_r, rd_g, rd_b));
	}
    }
    INIT_INFO((3,"sums:  r_sum=0x%03x  g_sum=0x%03x  b_sum=0x%03x\n",
		    *r_sum, *g_sum, *b_sum));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) void
vinit_sst1_drawTriangle(struct voodoo_init *u, void *sstbase, int x, int y, int tSize)
{
    (void)sstbase;
    vinit_write(u, sstbase, VINIT_OFFSET(vA.x),x);
    vinit_write(u, sstbase, VINIT_OFFSET(vA.y),y);
    vinit_write(u, sstbase, VINIT_OFFSET(vB.x),x+XY_ONE*tSize);
    vinit_write(u, sstbase, VINIT_OFFSET(vB.y),y);
    vinit_write(u, sstbase, VINIT_OFFSET(vC.x),x);
    vinit_write(u, sstbase, VINIT_OFFSET(vC.y),y+XY_ONE*tSize);
    vinit_write(u, sstbase, VINIT_OFFSET(s),0);
    vinit_write(u, sstbase, VINIT_OFFSET(t),0);
    vinit_write(u, sstbase, VINIT_OFFSET(w),0);
    vinit_write(u, sstbase, VINIT_OFFSET(dsdx),1<<SST_ST_FRACBITS);
    vinit_write(u, sstbase, VINIT_OFFSET(dtdx),0);
    vinit_write(u, sstbase, VINIT_OFFSET(dwdx),0);
    vinit_write(u, sstbase, VINIT_OFFSET(dsdy),0);
    vinit_write(u, sstbase, VINIT_OFFSET(dtdy),1<<SST_ST_FRACBITS);
    vinit_write(u, sstbase, VINIT_OFFSET(dwdy),0);
    vinit_write(u, sstbase, VINIT_OFFSET(triangleCMD),0);
}

static __attribute__((unused, noinline)) FxBool
vinit_sst1_initSumTables(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    int x=0,y=0;
    FxU32 tst_color;
    FxU32 r_sum, g_sum, b_sum;


    /* init sum array */
    for (r_sum = 0; r_sum <= 0xfff; r_sum++) {
	u->b->rb_tbl[r_sum] = -1;
	u->b->g_tbl[r_sum] = -1;
    }

    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), SST_RGBSEL_C1 | SST_CC_PASS);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_DRAWBUFFER_FRONT | SST_RGBWRMASK | SST_ENDITHER);

    /* fill sum array */
    for (tst_color = 0; tst_color <= 255; tst_color++) {
	INIT_INFO((2,"tst_color=0x%02x\n", tst_color));
	vinit_write(u, sstbase, VINIT_OFFSET(c1), (tst_color << 16) | (tst_color << 8) | tst_color);

	vinit_sst1_drawTriangle(u, sstbase, x,y,36);
	if(vinit_sst1_readAndSum4x4(u, sstbase, x,y, &r_sum,&g_sum,&b_sum) == FXFALSE)
		return(FXFALSE);

	/* check sums for uniqueness and then store away */
	if (r_sum != b_sum) {
	    INIT_PRINTF(("ERROR:  b_sum=0x%03x  r_sum=0x%03x\n", r_sum, b_sum));
		return(FXFALSE);
	}
	if (u->b->rb_tbl[r_sum] != -1) {
	    INIT_PRINTF(("ERROR:  non-unique r/b_sum=0x%03x\n", r_sum));
		return(FXFALSE);
	}
	u->b->rb_tbl[r_sum] = tst_color;
	if (u->b->g_tbl[g_sum] != -1) {
	    INIT_PRINTF(("ERROR:  non-unique g_sum=0x%03x\n", g_sum));
		return(FXFALSE);
	}
	u->b->g_tbl[g_sum] = tst_color;
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool
vinit_sst1_unDither(struct voodoo_init *u, FxU32 r_sum, FxU32 g_sum, FxU32 b_sum, FxU32 *result)
{
    if (u->b->rb_tbl[r_sum] == -1 || u->b->g_tbl[g_sum] == -1 || u->b->rb_tbl[b_sum] == -1)
    {
	INIT_PRINTF(("ERROR: unDither: invalid color sum\n"));
	return(FXFALSE);
    }
    *result = (u->b->rb_tbl[r_sum] << 16) | (u->b->g_tbl[g_sum] << 8) | u->b->rb_tbl[b_sum];
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool
vinit_sst1_getTmuConfigData(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    int i, x=0, y=0;
    FxU32 r_sum, g_sum, b_sum;

    const char *envp;

    /* set trex's (all 3) to output configuration bits */
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), info->tmu_init1[0] | (1 << 18));
    vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), info->tmu_init1[1] | (1 << 18));
    vinit_write(u, sstbase, VINIT_TMU(2, trexInit1), info->tmu_init1[2] | (1 << 18));

    /* render into the frame buffer */
    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath),
	  SST_RGBSEL_TREXOUT | SST_CC_PASS | SST_ENTEXTUREMAP);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0);
    vinit_write(u, sstbase, VINIT_OFFSET(textureMode), SST_AI88 | SST_TC_PASS | SST_TCA_PASS);
    vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0);
    vinit_sst1_drawTriangle(u, sstbase,x,y,36);

    vinit_sst1_readAndSum4x4(u, sstbase, x,y, &r_sum,&g_sum,&b_sum);
    if(vinit_sst1_unDither(u, r_sum,g_sum,b_sum,&info->tmu_config) == FXFALSE)
	return(FXFALSE);

    envp = vinit_getenv(u, ("SST_TMUCFG"));
    if(envp && (ini_scan(envp, "%i", &i) == 1))
	info->tmu_config = i;

    /* reset trex's init registers */
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), info->tmu_init1[0]);
    vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), info->tmu_init1[1]);
    vinit_write(u, sstbase, VINIT_TMU(2, trexInit1), info->tmu_init1[2]);

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_sst1_sense(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
		   FxU32 mem, FxU32 init)
{
    (void)sstbase;

    uint32_t texAddr = 0x800000u + (tmu << 21);

    /* set the Init0 register to enable ? MBytes of memory */
    vinit_sst1_sst1InitIdle(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(tmu, trexInit0), init | (info->tmu_init0[tmu] & ~0x7000));
    vinit_sst1_sst1InitIdle(u, sstbase);

    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x200000>>3);	/* set to 2 MB */
    vinit_write(u, sstbase, texAddr, SENSE2);		/* write a random value */
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x100000>>3);	/* set to 1 MB */
    vinit_write(u, sstbase, texAddr, SENSE1);		/* write a random value */
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x000000>>3);	/* set to 0 MB */
    vinit_write(u, sstbase, texAddr, SENSE0);		/* write a random value */

    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), mem>>3);		/* reset to 2 MB */
    vinit_sst1_drawTriangle(u, sstbase,0,0,4);		/* draw a 4x4 right triangle */
    vinit_sst1_sst1InitIdle(u, sstbase);

    mem = vinit_read(u, sstbase, (SST_LFB_ADDR>>2) * 4u);
    INIT_INFO((2,"data=0x%08x\n", mem));

    /* reset the Init0 register back to its previous value */
    vinit_sst1_sst1InitIdle(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(tmu, trexInit0), info->tmu_init0[tmu]);
    vinit_sst1_sst1InitIdle(u, sstbase);
    return mem;
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetTmuMemory(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
	FxU32 *TmuMemorySize)
{
    (void)sstbase;
    FxU32 i,data;

    const char *envp;

    INIT_INFO((1,"sst1InitGetTmuMemory(0x%x, , %d)\n", sstbase,tmu));

    envp = vinit_getenv(u, ("SST_TMUMEM_SIZE"));
    if(envp) {
	*TmuMemorySize = vinit_atoi(u, envp);
	return(FXTRUE);
    }

    vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_RGBALANES_ARGB | SST_LFB_READFRONTBUFFER);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_DRAWBUFFER_FRONT | SST_RGBWRMASK);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath),
	  SST_RGBSEL_TREXOUT | SST_CC_PASS | SST_ENTEXTUREMAP);
    vinit_write(u, sstbase, VINIT_OFFSET(textureMode), SST_RGB565 | SST_TC_REPLACE | SST_TCA_REPLACE);
    vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0);

    /* setup all downstream TMUs to be in pass-thru mode */
    for (i=0; i<tmu; i++)
	vinit_write(u, sstbase, VINIT_TMU(i, textureMode), SST_TC_PASS | SST_TCA_PASS);

    /* first see if we have 4 Mbytes by writing a texel at 2MB followed by
       a texel at 1MB and 0MB and then rendering using the texel at 2MB
       if we have less memory it should not render correctly since we trash
       the memory locations it would wrap to
    */

    data = vinit_sst1_sense(u, sstbase,info,tmu,0x200000, 0x5000);
    if (data == SENSE2) {*TmuMemorySize = 4; return(FXTRUE);}

    /* set the Init0 register to enable 2 MBytes of memory and repeat test */
    data = vinit_sst1_sense(u, sstbase,info,tmu,0x100000, 0x2000);
    if (data == SENSE1) {*TmuMemorySize = 2; return(FXTRUE);}

    /* set the Init0 register to enable 1 MBytes of memory and repeat test */
    data = vinit_sst1_sense(u, sstbase,info,tmu,0x000000, 0x2000);
    if (data == SENSE0) {*TmuMemorySize = 1; return(FXTRUE);}

    INIT_PRINTF(("sst1InitGetTmuMemory() ERROR: Could not detect memory size.\n"));
    return(FXFALSE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetTmuInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    FxU32 trev __attribute__((unused));

    if(vinit_sst1_initSumTables(u, sstbase) == FXFALSE)
	return(FXFALSE);
    if(vinit_sst1_getTmuConfigData(u, sstbase,info) == FXFALSE)
	return(FXFALSE);

    /* TMU memory speed */
    /* tmuClkFixed is no longer used... */
    info->tmu_clock_fixed = 0x0;
    /* tmuMemSpeed is legacy, and is not used by either Obsidian GE or Pro Fab */
    info->tmu_mem_speed = 0;

    /* count the TMUs and verify that all TMUs are the same revision */
    info->tmu_revision = info->tmu_config & 0x7;
    info->tmus = 1;
    if(vinit_sst1_sst1InitGetTmuMemory(u, sstbase, info, 0, &info->tmu_mem_mb[0]) == FXFALSE)
	return(FXFALSE);
    INIT_INFO((1,"TMU0 memory = %d MB\n", info->tmu_mem_mb[0]));
    if (info->tmu_config & FXBIT(6)) {		/* if TMU 1 exists */
	info->tmus++;			/* increment TMU count */
	trev = (info->tmu_config>>7) & 0x7;	/* get its revision */
	if (info->tmu_revision != trev) {
	    INIT_PRINTF(("sst1InitGetDeviceInfo: ERROR, multiple different TMU revision IDs detected\n"));
	    return(FXFALSE);
	}
	if(vinit_sst1_sst1InitGetTmuMemory(u, sstbase, info, 1, &info->tmu_mem_mb[1]) == FXFALSE)
		return(FXFALSE);
    }
    if (info->tmu_config & FXBIT(13)) {		/* if TMU 2 exists */
	info->tmus++;			/* increment TMU count */
	trev = (info->tmu_config>>14) & 0x7;	/* get its revision */
	if (info->tmu_revision != trev) {
	    INIT_PRINTF(("sst1InitGetDeviceInfo: ERROR, multiple different TMU revision IDs detected\n"));
	    return(FXFALSE);
	}
	if(vinit_sst1_sst1InitGetTmuMemory(u, sstbase, info, 2, &info->tmu_mem_mb[2]) == FXFALSE)
		return(FXFALSE);
    }
    INIT_INFO((1,"numberTMus = %d\n", info->tmus));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) int vinit_sst1_fbiMemSize(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

	FxU32 init0Save = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0));
	FxU32 init1Save = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1));
	FxU32 init2Save = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2));
	int retval = 0;
	const char *envp = vinit_getenv(u, ("SST_FBIMEM_SIZE"));

	if(envp)
		return vinit_atoi(u, envp);

	/* Enable dram refresh, disable memory fifo, and setup memory */
	/* for rendering */
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_MEM_FIFO_EN);
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) | SST_EN_DRAM_REFRESH);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);

	/* Setup Basic rendering datapath */
	vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), SST_CC_MONE);
	vinit_write(u, sstbase, VINIT_OFFSET(fogMode), 0x0);
	vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_RGBWRMASK | SST_ZAWRMASK | SST_DRAWBUFFER_FRONT);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);

	if(vinit_sst1_sst1InitSliDetect(u, sstbase))
		/* SLI cannot support 4 MBytes... */
		goto check2MByte;
	vinit_sst1_sst1InitSetResolution(u, sstbase, &u->timing800, 1);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);

	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_ZZ | SST_LFB_WRITEFRONTBUFFER |
		SST_LFB_READDEPTHABUFFER);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);

	/* Check for 4 MBytes... */
	/* Write to Zbuffer in 800x600 resolution in upper 2 MBytes of memory */
	vinit_lfb_put(u, 128, 100, 0xdead);	/* maps to row:0x216, col:0x80, bank:0x1 */
	vinit_lfb_put(u, 0, 0, 0x0);
	vinit_lfb_put(u, 798, 599, 0xffff);
	vinit_lfb_put(u, 200, 200, 0x55aa);	/* maps to row:0x23d, col:0x104, bank:0x0 */
	vinit_lfb_put(u, 20, 20, 0xffff);
	vinit_lfb_put(u, 400, 400, 0x0);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	if((vinit_lfb_get(u, 128, 100) == 0xdead) &&
	   (vinit_lfb_get(u, 200, 200) == 0x55aa)) {
		retval = 4;
		vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), (SST_LFB_565 | SST_LFB_READBACKBUFFER));
		vinit_sst1_sst1InitIdleFBI(u, sstbase);
		goto fbiMemSizeDone;
	}

check2MByte:
	/* Check for 2 MBytes... */
	/* Write to color buffer in 640x480 resolution */
	vinit_sst1_sst1InitSetResolution(u, sstbase, &u->timing640, 0);
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_565 | SST_LFB_WRITEFRONTBUFFER |
		SST_LFB_READFRONTBUFFER);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	vinit_lfb_put(u, 50, 100, 0xdead);	/* maps to row:0x1e, col:0x99, bank:0x0 */
	vinit_lfb_put(u, 0, 0, 0x0);
	vinit_lfb_put(u, 638, 479, 0xffff);
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_565 | SST_LFB_WRITEBACKBUFFER |
		SST_LFB_READFRONTBUFFER);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	vinit_lfb_put(u, 178, 436, 0xaa55);	/* maps to row:0x11e, col:0x99, bank:0x0 */
	vinit_lfb_put(u, 20, 20, 0x0);
	vinit_lfb_put(u, 400, 400, 0xffff);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	if(vinit_lfb_get(u, 50, 100) != 0xdead)
		goto check1MByte;
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), (SST_LFB_565 | SST_LFB_READBACKBUFFER));
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	if(vinit_lfb_get(u, 178, 436) == 0xaa55) {
		retval = 2;
		goto fbiMemSizeDone;
	}

check1MByte:
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_565 | SST_LFB_WRITEFRONTBUFFER |
		SST_LFB_READFRONTBUFFER);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	vinit_lfb_put(u, 10, 10, 0xdead);	/* maps to row:0x0, col:0x145, bank:0x0 */
	vinit_lfb_put(u, 8, 8, 0x0);
	vinit_lfb_put(u, 340, 340, 0xffff);
	vinit_lfb_put(u, 100, 200, 0x5a5a);	/* maps to row:0x3c, col:0x112, bank:0x1 */
	vinit_lfb_put(u, 66, 0, 0x0);
	vinit_lfb_put(u, 360, 360, 0xffff);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);
	if((vinit_lfb_get(u, 10, 10) == 0xdead) &&
	   (vinit_lfb_get(u, 100, 200) == 0x5a5a))
		retval = 1;

fbiMemSizeDone:
	/* Restore init registers to original state */
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), init0Save);
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), init1Save);
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), init2Save);
	vinit_sst1_sst1InitIdleFBI(u, sstbase);

	return(retval);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetFbiInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;

	const char *envp;

	info->fbi_mem_mb = vinit_sst1_fbiMemSize(u, sstbase);

	/* Detect board identification and memory speed */
	envp = vinit_getenv(u, ("SST_FBICFG"));
	if(!envp || (ini_scan(envp, "%i", &info->fbi_config) != 1))
	  info->fbi_config = (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & SST_FBI_MEM_TYPE) >>
			SST_FBI_MEM_TYPE_SHIFT;

	info->board_id = (info->fbi_config >> 2) & 0x1;
	/* fbiMemSpeed is legacy, and is not used by either Obsidian GE or Pro Fab */
	info->fbi_mem_speed = 0;

	/* Detect scanline interleaving */
	info->sli_detected = vinit_sst1_sst1InitSliDetect(u, sstbase);

	return FXTRUE;
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGetDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    FxBool retval;

    if((retval = vinit_check(u, sstbase)) == FXTRUE)
        *info = *u->b;
    return(retval);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitFillDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    if(!sstbase)
        return(FXFALSE);

    if(info->tmu_revision != 0xdead)
        return FXTRUE;  /* if already got it, return */

    if(vinit_getenv(u, ("SST_NODEVICEINFO"))) {
        /* fill device info struct with sane values... */
	const char *envp;
	INIT_PRINTF(("sst1DeviceInfo: Filling info Struct with default values...\n"));

	envp = vinit_getenv(u, ("SST_FBICFG"));
	if(!envp || (ini_scan(envp, "%i", &info->fbi_config) != 1))
	  info->fbi_config = 0x0;

	envp = vinit_getenv(u, ("SST_TMUCFG"));
	if(!envp || (ini_scan(envp, "%i", &info->tmu_config) != 1))
	  info->tmu_config = 0x0;

	info->tmus = 1;
	if (info->tmu_config & FXBIT(6)) /* if TMU 1 exists */
	  info->tmus++;
	if (info->tmu_config & FXBIT(13)) /* if TMU 2 exists */
	  info->tmus++;

	info->tmu_revision = info->tmu_config & 0x7;

	envp = vinit_getenv(u, ("SST_FBIMEM_SIZE"));
	if(envp)
	  info->fbi_mem_mb = vinit_atoi(u, envp);
	else
	  info->fbi_mem_mb = 2;

	envp = vinit_getenv(u, ("SST_TMUMEM_SIZE"));
	if(envp)
	  info->tmu_mem_mb[0] = vinit_atoi(u, envp);
	else
	  info->tmu_mem_mb[0] = 2;
	info->tmu_mem_mb[1] = info->tmu_mem_mb[0];
	info->tmu_mem_mb[2] = info->tmu_mem_mb[0];
    }
    else {
	int i;

	for (i=0; i<5; i++) {
	  if (i)
	    INIT_PRINTF(("sst1InitFillDeviceInfo(): Retry #%d for chip GetInfo()...\n", i));
	  /* GetFbiInfo() must be called before GetTmuInfo() */
	  if(vinit_sst1_sst1InitGetFbiInfo(u, sstbase, info) == FXFALSE)
	    continue;
	  /* get the revision ID of each TMU and verify that they are all the
	     same */
	  if(vinit_sst1_sst1InitGetTmuInfo(u, sstbase, info) == FXFALSE)
	    continue;
	  break;
	}
	if (i == 5)
	  return(FXFALSE);
    }

    INIT_PRINTF(("sst1DeviceInfo: Board ID: Obsidian %s\n",
	        (info->board_id) ? "PRO" : "GE"));
    INIT_PRINTF(("sst1DeviceInfo: FbiConfig:0x%x, TmuConfig:0x%x\n",
	        info->fbi_config, info->tmu_config));
    INIT_PRINTF(("sst1DeviceInfo: FBI Revision:%d, TMU Revison:%d, Num TMUs:%d\n",
	        info->revision, info->tmu_revision, info->tmus));
    INIT_PRINTF(("sst1DeviceInfo: FBI Memory:%d, TMU[0] Memory:%d",
	        info->fbi_mem_mb, info->tmu_mem_mb[0]));
    if (info->tmus > 1)
        INIT_PRINTF((", TMU[1] Memory:%d", info->tmu_mem_mb[1]));
    if (info->tmus > 2)
        INIT_PRINTF((", TMU[2] Memory:%d", info->tmu_mem_mb[2]));
    INIT_PRINTF(("\n"));

    if ((u->b->ini != NULL) == FXTRUE) {
	if((u->b->ini ? u->b->ini->iniDac : NULL) == NULL)
	  INIT_PRINTF(("sst1DeviceInfo: Dac Type: Unknown"));
	else
	  INIT_PRINTF(("sst1DeviceInfo: Dac Type: %s %s\n",
		      (u->b->ini ? u->b->ini->iniDac : NULL)->dacManufacturer, (u->b->ini ? u->b->ini->iniDac : NULL)->dacDevice));
    }
    else {
      INIT_PRINTF(("sst1DeviceInfo: Dac Type: "));
      if(info->original_dac == SST_FBI_DACTYPE_ATT)
	INIT_PRINTF(("AT&T ATT20C409\n"));
      else if(info->original_dac == SST_FBI_DACTYPE_ICS)
	INIT_PRINTF(("ICS ICS5342\n"));
      else if(info->original_dac == SST_FBI_DACTYPE_TI)
	INIT_PRINTF(("TI TVP3409\n"));
      else
	INIT_PRINTF(("Unknown\n"));
    }
    INIT_PRINTF(("sst1DeviceInfo: SliDetect:%d\n", info->sli_detected));

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitIdle(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    if(!sstbase)
        return(FXFALSE);

    if(!u->sli)
        vinit_sst1_sst1InitIdleLoop(u, sstbase);
    else {
        FxU32 j;

        if(vinit_check(u, sstbase) == FXFALSE)
            return(FXFALSE);
        /* Check idle for Master... */
        vinit_sst1_sst1InitIdleLoop(u, sstbase);

        /* Cause slave to drive PCI bus */
        j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
        vinit_config_write(u, SST1_PCI_INIT_ENABLE, j | SST_SCANLINE_SLV_OWNPCI);
        if(vinit_check(u, u->slave) == FXFALSE)
            return(FXFALSE);
        j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
        vinit_config_write(u, SST1_PCI_INIT_ENABLE, j | SST_SCANLINE_SLV_OWNPCI);

        /* Check idle for Slave... */
        vinit_sst1_sst1InitIdleLoop(u, sstbase);

        /* Restore normal SLI conditions */
        j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
        vinit_config_write(u, SST1_PCI_INIT_ENABLE, j & ~SST_SCANLINE_SLV_OWNPCI);
        if(vinit_check(u, sstbase) == FXFALSE)
            return(FXFALSE);
        j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
        vinit_config_write(u, SST1_PCI_INIT_ENABLE, j & ~SST_SCANLINE_SLV_OWNPCI);
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_sst1_sst1InitIdleLoop(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 cntr;


    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    cntr = 0;
    while(vinit_poll(u)) {
        if(!(vinit_sst1_sst1InitReturnStatus(u, sstbase) & SST_BUSY)) {
            if(++cntr >= 3)
                break;
        } else
            cntr = 0;
    }
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitIdleFBI(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 cntr;


    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    cntr = 0;
    while(vinit_poll(u)) {
        if(!(vinit_sst1_sst1InitReturnStatus(u, sstbase) & SST_FBI_BUSY)) {
            if(++cntr >= 3)
                break;
        } else
            cntr = 0;
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitIdleFBINoNOP(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 cntr;


    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    /* vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0); */
    cntr = 0;
    while(vinit_poll(u)) {
        if(!(vinit_sst1_sst1InitReturnStatus(u, sstbase) & SST_FBI_BUSY)) {
            if(++cntr > 5)
                break;
        } else
            cntr = 0;
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_sst1_sst1InitReturnStatus(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;


    return(vinit_read(u, sstbase, VINIT_OFFSET(status)));
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitClearSwapPending(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

    FxU32 displayedBuffer, i;

    INIT_PRINTF(("sst1InitClearSwapPending() WARNING: Clearing pending swapbufferCMDs...\n"));

    vinit_sst1_sst1InitIdle(u, sstbase);
    displayedBuffer =
        (vinit_read(u, sstbase, VINIT_OFFSET(status)) & SST_DISPLAYED_BUFFER) >>
          SST_DISPLAYED_BUFFER_SHIFT;

    /* Wait until vsync is inactive to guarantee that swaps queue in the */
    /* PCI fifo properly */
    while(vinit_poll(u) && (!(vinit_read(u, sstbase, VINIT_OFFSET(status)) & SST_VRETRACE) ||
      ((vinit_read(u, sstbase, VINIT_OFFSET(vRetrace)) & 0xfff) > 100) || ((vinit_read(u, sstbase, VINIT_OFFSET(vRetrace)) & 0xfff)
        < 10)))
        ;

    /* First swap syncs to Vsync...Subsequent ones do not... */
    vinit_write(u, sstbase, VINIT_OFFSET(swapbufferCMD), 0x1);
    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    for(i=0;!u->b->fault && ( i<17); i++) {
        vinit_write(u, sstbase, VINIT_OFFSET(swapbufferCMD), 0x0);
        vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    }
    if(displayedBuffer) {
        vinit_write(u, sstbase, VINIT_OFFSET(swapbufferCMD), 0x0);
        vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    }
    vinit_sst1_sst1InitIdle(u, sstbase);

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitVgaPassCtrl(struct voodoo_init *u, void *sstbase, FxU32 enable)
{
    (void)sstbase;


    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(enable) {
        /* VGA controls monitor */
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_EN_VGA_PASSTHRU) |
            u->b->pass_enable);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_BLANK_EN);
    } else {
        /* SST-1 controls monitor */
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_EN_VGA_PASSTHRU) |
            u->b->pass_disable);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_BLANK_EN);
    }

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitResetTmus(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

    FxU32 n;

    /* Clear FBI registers */
    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(fogMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(alphaMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(fogColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(zaColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(chromaKey), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(stipple), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c1), 0x0);

    /* clear TMU registers */
    vinit_write(u, sstbase, VINIT_OFFSET(textureMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tDetail), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr2), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr38), 0x0);

    /* Set downstream TMU to intentionally overflow TT Fifo... */
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0] &
        ~SST_TEX_TT_FIFO_SIL);
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);

    /* Draw 256-pixel textured triangle to overflow TT fifo in downstream */
    /* TMU.  Create numerous page misses in downstream TMU so upstream TMU */
    /* is always running faster */
    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), SST_ENTEXTUREMAP);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_DRAWBUFFER_FRONT);
    vinit_write(u, sstbase, VINIT_OFFSET(vA.x), 0);
    vinit_write(u, sstbase, VINIT_OFFSET(vA.y), 0);
    vinit_write(u, sstbase, VINIT_OFFSET(vB.x), (25<<SST_XY_FRACBITS));
    vinit_write(u, sstbase, VINIT_OFFSET(vB.y), 0);
    vinit_write(u, sstbase, VINIT_OFFSET(vC.x), 0);
    vinit_write(u, sstbase, VINIT_OFFSET(vC.y), (25<<SST_XY_FRACBITS));
    vinit_write(u, sstbase, VINIT_OFFSET(s), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(t), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(w), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dwdx), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(dwdy), 0x0);
    vinit_write(u, sstbase, VINIT_TMU(0, dsdx), (69<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(0, dsdy), (69<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(0, dsdx), (69<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(0, dsdy), (69<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(1, dsdx), (0<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(1, dsdy), (0<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(1, dsdx), (0<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_TMU(1, dsdy), (0<<SST_ST_FRACBITS));
    vinit_write(u, sstbase, VINIT_OFFSET(triangleCMD), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x1);  /* This will reset pixel counter registers... */

    /* Wait for command to execute... */
    for(n=0;!u->b->fault && ( n<25000); n++)
        vinit_sst1_sst1InitReturnStatus(u, sstbase);

    /* Upstream TMU is now idle */
    /* Set downstream TMU to always accept upstream data */
    /* This will flush pending pixels in the downstream TMU */
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0] |
        SST_TEX_RG_TTCII_INH | SST_TEX_USE_RG_TTCII_INH);
    for(n=0;!u->b->fault && ( n<100); n++)
        vinit_sst1_sst1InitReturnStatus(u, sstbase);

    /* Wait for command to execute... */
    for(n=0;!u->b->fault && ( n<25000); n++)
        vinit_sst1_sst1InitReturnStatus(u, sstbase);

    /* Restore registers */
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0]);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), 0x0);
    for(n=0;!u->b->fault && ( n<100); n++)
        vinit_sst1_sst1InitReturnStatus(u, sstbase);

    if(vinit_sst1_sst1InitReturnStatus(u, sstbase) & SST_TREX_BUSY) {
        INIT_PRINTF(("sst1InitResetTmus(): Could not reset TMUs...\n"));
        return(FXFALSE);
    } else
        return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_sst1_sst1InitSetResolution(struct voodoo_init *u, void *sstbase,
    struct voodoo_init_timing *sstVideoRez, FxU32 Banked)
{
    (void)sstbase;


    if(Banked)
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_VIDEO_BUFFER_OFFSET) |
            (sstVideoRez->memOffset << SST_VIDEO_BUFFER_OFFSET_SHIFT) |
            SST_DRAM_BANKING_CONFIG | SST_EN_DRAM_BANKED);
    else
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_VIDEO_BUFFER_OFFSET) |
            (sstVideoRez->memOffset << SST_VIDEO_BUFFER_OFFSET_SHIFT));

    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_TILES_IN_X) |
        (sstVideoRez->tilesInX_Over2 << SST_VIDEO_TILES_IN_X_SHIFT));
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitSetVidMode(struct voodoo_init *u, void *sstbase, FxU32 video16BPP)
{
    (void)sstbase;
    int helper = (vinit_getenv(u, ("SST_DEBUGDAC"))) ? 1 : 0;

    if(helper)
        INIT_PRINTF(("sst1InitSetVidMode(): Entered...\n"));

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if((u->b->ini != NULL) == FXTRUE) {
        return(vinit_mode(u, video16BPP));
    } else {
        if((u->b->original_dac == SST_FBI_DACTYPE_ATT) ||
           (u->b->original_dac == SST_FBI_DACTYPE_TI))
           return(vinit_mode(u, video16BPP));
        else if(u->b->original_dac == SST_FBI_DACTYPE_ICS)
           return(vinit_mode(u, video16BPP));
        else
            return(FXFALSE);
    }
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitSetVidClk(struct voodoo_init *u, void *sstbase, uint32_t vidClkFreq)
{
    (void)sstbase;
    struct voodoo_init_clock vidClkTiming;
    int helper = (vinit_getenv(u, ("SST_DEBUGDAC"))) ? 1 : 0;

    if(helper)

        INIT_PRINTF(("sst1InitSetVidClk(): Entered...\n"));

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(vinit_clock(u, vidClkFreq, &vidClkTiming) == FXFALSE)
        return(FXFALSE);

    INIT_PRINTF(("sst1InitSetVidClk(): Setting up %.2f MHz Video Clock...\n",
        vidClkFreq));

    if((u->b->original_dac == SST_FBI_DACTYPE_ATT) ||
       (u->b->original_dac == SST_FBI_DACTYPE_TI))
       return(vinit_program(u, CG_INI_VIDEO, &vidClkTiming));
    else if(u->b->original_dac == SST_FBI_DACTYPE_ICS)
       return(vinit_program(u, CG_INI_VIDEO, &vidClkTiming));
    else
        return(FXFALSE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitSetGrxClk(struct voodoo_init *u, void *sstbase,
  struct voodoo_init_clock *sstGrxClk)
{
    (void)sstbase;
    FxBool retVal = FXFALSE;
    int helper = (vinit_getenv(u, ("SST_DEBUGDAC"))) ? 1 : 0;

    if(helper)
        INIT_PRINTF(("sst1InitSetGrxClk(): Entered...\n"));

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if((u->b->ini != NULL) == FXTRUE) {
        retVal = vinit_program(u, CG_INI_MEMCLOCK, sstGrxClk);
    } else {
        if((u->b->original_dac == SST_FBI_DACTYPE_ATT) ||
           (u->b->original_dac == SST_FBI_DACTYPE_TI))
           retVal = vinit_program(u, CG_INI_MEMCLOCK, sstGrxClk);
        else if(u->b->original_dac == SST_FBI_DACTYPE_ICS)
           retVal = vinit_program(u, CG_INI_MEMCLOCK, sstGrxClk);
    }
    if(retVal == FXFALSE)
        return(FXFALSE);

    /* Fix problem where first Texture downloads to TMU weren't being
       received properly */
    vinit_write(u, sstbase, 0xf00000u, 0xdeadbeef);

    if(vinit_sst1_sst1InitReturnStatus(u, sstbase) & SST_TREX_BUSY) {
        INIT_PRINTF(("sst1InitSetGrxClk(): Resetting TMUs after clock change...\n"));
        return(vinit_sst1_sst1InitResetTmus(u, sstbase));
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries,
FxU32 *r, FxU32 *g, FxU32 *b)
{
    (void)sstbase;
    FxU32 x;
    FxU32 gammaTableR[256];
    FxU32 gammaTableG[256];
    FxU32 gammaTableB[256];
    FxBool sstVideoIsReset = FXFALSE;



    if(!sstbase)
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    /* Enable video clock */
    if(u->b->init_gamma_called == FXFALSE && !u->sli) {
        if((!u->sli)) {
            INIT_PRINTF(("sst1InitGammaRGB(): Enabling Video Clock...\n"));
            vinit_config_write(u, SST1_PCI_VCLK_ENABLE, 0x0);
        }
    }

    /* Initialize the gamma table */
    for(x=0;!u->b->fault && ( x<nentries); x++) {
        gammaTableR[x] = *r;
        gammaTableG[x] = *g;
        gammaTableB[x] = *b;
        r++; g++; b++;
    }

    /* SST-1 video reset must be inactive to load gamma tables */
    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    if(!u->sli) {
        if(vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & SST_VIDEO_RESET)
            sstVideoIsReset = FXTRUE;
        else
            sstVideoIsReset = FXFALSE;

        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
        /* wait for video reset to be deasserted */
        vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase);
    }

    /* SST-1 requires every eighth entry of the gamma table to be loaded, */
    /* so only 32 basic writes are required.  A 33rd write is used to load  */
    /* the top entry of the gamma table.  The 33rd entry is necessary because */
    /* SST-1 performs linear interpolation between each gamma table entry to */
    /* generate 256 unique gamma-corrected values. */
    for(x=0;!u->b->fault && ( x<32); x++) {
        FxU32 gcR = gammaTableR[(x<<3)];
        FxU32 gcG = gammaTableG[(x<<3)];
        FxU32 gcB = gammaTableB[(x<<3)];
        vinit_write(u, sstbase, VINIT_OFFSET(clutData), ((x<<SST_CLUTDATA_INDEX_SHIFT) |
                         (gcR<<SST_CLUTDATA_RED_SHIFT) |
                         (gcG<<SST_CLUTDATA_GREEN_SHIFT) |
                         (gcB<<SST_CLUTDATA_BLUE_SHIFT)));
    }
    /* Last entry in the gamma table is stored as 0x0 to perform proper
       linear interpolation of the last 8 entries */
    /* BUG Fix: Last entry in table needs to be 0xffffff for proper linear
       interpolation */
    vinit_write(u, sstbase, VINIT_OFFSET(clutData), (32<<SST_CLUTDATA_INDEX_SHIFT) | 0xffffff);

    vinit_sst1_sst1InitIdleFBINoNOP(u, sstbase); /* wait for gamma table writes to complete */

    if(!u->sli) {
        /* Return state of video reset to original value */
        if(sstVideoIsReset == FXTRUE)
            vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
    }

    if(u->b->init_gamma_called == FXFALSE) {
        u->b->init_gamma_called = FXTRUE;
        INIT_PRINTF(("sst1InitGammaRGB() exiting with status %d...\n", FXTRUE));
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_sst1_sst1InitSliDetect(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;


    FxU32 fbiRev;


    if(!u->b->sli_checked) {
        const char *envp;
        u->b->sli_checked = true;
        envp = vinit_getenv(u, ("SST_SLIDETECT"));
        if(envp)
            u->b->sli_detected = vinit_atoi(u, envp);
        else {
            fbiRev = vinit_config_read(u, VINIT_PCI_REVISION);

            if((vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & SST_SLI_DETECT) && (fbiRev > 1) &&
               (u->board_count) > 1 &&
               ((vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & SST_FBI_MEM_TYPE) >>
                (SST_FBI_MEM_TYPE_SHIFT + 2)))
               u->b->sli_detected = 1;
        }
    }
    return(u->b->sli_detected);
}

#undef SENSE0
#undef SENSE1
#undef SENSE2
#undef SST1_PCI_BUS_SNOOP0
#undef SST1_PCI_BUS_SNOOP1
#undef SST1_PCI_BUS_SNOOP_0
#undef SST1_PCI_BUS_SNOOP_1
#undef SST1_PCI_INIT_ENABLE
#undef SST1_PCI_VCLK_DISABLE
#undef SST1_PCI_VCLK_ENABLE
#undef SST_AI88
#undef SST_TFORMAT_SHIFT
#undef SST_ALT_REGMAPPING
#undef SST_BUSY
#undef SST_CC_MONE
#undef SST_CC_MSELECT_SHIFT
#undef SST_CC_PASS
#undef SST_CLUTDATA_BLUE_SHIFT
#undef SST_CLUTDATA_GREEN_SHIFT
#undef SST_CLUTDATA_INDEX_SHIFT
#undef SST_CLUTDATA_RED_SHIFT
#undef SST_DISEN_RD_AHEAD_WR_RD
#undef SST_DISPLAYED_BUFFER
#undef SST_DISPLAYED_BUFFER_SHIFT
#undef SST_DRAM_BANKING_CONFIG
#undef SST_DRAM_REFRESH_16MS
#undef SST_DRAM_REFRESH_CNTR_SHIFT
#undef SST_DRAM_REFRESH_CNTR
#undef SST_DRAWBUFFER_FRONT
#undef SST_DRAWBUFFER_SHIFT
#undef SST_ENDITHER
#undef SST_ENTEXTUREMAP
#undef SST_EN_DRAM_BANKED
#undef SST_EN_DRAM_RD_AHEAD_FIFO
#undef SST_EN_DRAM_REFRESH
#undef SST_EN_ENDIAN_SWAPPING
#undef SST_EN_FAST_RAS_READ
#undef SST_EN_FAST_RD_AHEAD_WR
#undef SST_EN_LFB_MEMFIFO
#undef SST_EN_LFB_RDAHEAD
#undef SST_EN_TEX_MEMFIFO
#undef SST_EN_VGA_PASSTHRU
#undef SST_FBIINIT0_DEFAULT
#undef SST_FBIINIT1_DEFAULT
#undef SST_FBIINIT2_DEFAULT
#undef SST_FBIINIT3_DEFAULT
#undef SST_FBIINIT4_DEFAULT
#undef SST_FBI_BUSY
#undef SST_FBI_DACTYPE_ATT
#undef SST_FBI_DACTYPE_ICS
#undef SST_FBI_DACTYPE_TI
#undef SST_FBI_MEM_TYPE
#undef SST_FBI_MEM_TYPE_SHIFT
#undef SST_FT_CLK_DEL_ADJ
#undef SST_FT_CLK_DEL_ADJ_SHIFT
#undef SST_GRX_RESET
#undef SST_INITWR_EN
#undef SST_LFB_565
#undef SST_LFB_FORMAT_SHIFT
#undef SST_LFB_ADDR
#undef SST_LFB_READBACKBUFFER
#undef SST_LFB_READBUFSELECT_SHIFT
#undef SST_LFB_READDEPTHABUFFER
#undef SST_LFB_READFRONTBUFFER
#undef SST_LFB_READ_EN
#undef SST_LFB_RGBALANES_ARGB
#undef SST_LFB_RGBALANES_SHIFT
#undef SST_LFB_WRITEBACKBUFFER
#undef SST_LFB_WRITEBUFSELECT_SHIFT
#undef SST_LFB_WRITEFRONTBUFFER
#undef SST_LFB_ZZ
#undef SST_MEM_FIFO_EN
#undef SST_PCI_BUS_SNOOP_DEFAULT
#undef SST_PCI_FIFOWR_EN
#undef SST_PCI_FIFO_RESET
#undef SST_PCI_RDWS_2
#undef SST_PCI_WRWS_1
#undef SST_RGB565
#undef SST_RGBSEL_C1
#undef SST_RGBSELECT_SHIFT
#undef SST_RGBSEL_TREXOUT
#undef SST_RGBSEL_TMUOUT
#undef SST_RGBWRMASK
#undef SST_SCANLINE_SLV_OWNPCI
#undef SST_SLI_DETECT
#undef SST_ST_FRACBITS
#undef SST_SWAP_ALGORITHM
#undef SST_SWAP_ALGORITHM_SHIFT
#undef SST_SWAP_VSYNC
#undef SST_TCA_PASS
#undef SST_TCA_MONE
#undef SST_TCA_MSELECT_SHIFT
#undef SST_TCA_REPLACE
#undef SST_TCA_ZERO_OTHER
#undef SST_TCA_ADD_CLOCAL
#undef SST_TC_PASS
#undef SST_TC_MONE
#undef SST_TC_MSELECT_SHIFT
#undef SST_TC_REPLACE
#undef SST_TC_ZERO_OTHER
#undef SST_TC_ADD_CLOCAL
#undef SST_TEXMAP_DISABLE
#undef SST_TEX_RG_TTCII_INH
#undef SST_TEX_TF_CLK_DEL_ADJ
#undef SST_TEX_TF_CLK_DEL_ADJ_SHIFT
#undef SST_TEX_TT_FIFO_SIL
#undef SST_TEX_TT_FIFO_SIL_SHIFT
#undef SST_TEX_USE_RG_TTCII_INH
#undef SST_TF_FIFO_THRESH
#undef SST_TF_FIFO_THRESH_SHIFT
#undef SST_TREX0INIT0_DEFAULT
#undef SST_TREXINIT0_DEFAULT
#undef SST_EN_TEX_MEM_REFRESH
#undef SST_TEX_MEM_REFRESH_SHIFT
#undef SST_TEX_MEM_PAGE_SIZE_9BITS
#undef SST_TEX_MEM_PAGE_SIZE_SHIFT
#undef SST_TEX_MEM_SECOND_RAS_BIT_BIT18
#undef SST_TEX_MEM_SECOND_RAS_BIT_SHIFT
#undef SST_EN_TEX_MEM_SECOND_RAS
#undef SST_TEX_MEM_TYPE_EDO
#undef SST_TEX_MEM_TYPE_SHIFT
#undef SST_TEX_MEM_DATA_SIZE_16BIT
#undef SST_TEX_MEM_DO_EXTRA_CAS
#undef SST_TEX_MEM2
#undef SST_TREX0INIT1_DEFAULT
#undef SST_TREXINIT1_DEFAULT
#undef SST_TEX_SCANLINE_INTERLEAVE_MASTER
#undef SST_EN_TEX_SCANLINE_INTERLEAVE
#undef SST_TEX_FT_FIFO_SIL_SHIFT
#undef SST_TEX_SEND_CONFIG
#undef SST_TEX_RESET_FIFO
#undef SST_TEX_RESET_GRX
#undef SST_TEX_PALETTE_DEL_SHIFT
#undef SST_TEX_SEND_CONFIG_SEL_SHIFT
#undef SST_TREX1INIT0_DEFAULT
#undef SST_TREX1INIT1_DEFAULT
#undef SST_TREX2INIT0_DEFAULT
#undef SST_TREX2INIT1_DEFAULT
#undef SST_TREX_BUSY
#undef SST_TMU_BUSY
#undef SST_VIDEO_BLANK_EN
#undef SST_VIDEO_BUFFER_OFFSET
#undef SST_VIDEO_BUFFER_OFFSET_SHIFT
#undef SST_VIDEO_RESET
#undef SST_VIDEO_TILES_IN_X
#undef SST_VIDEO_TILES_IN_X_SHIFT
#undef SST_VRETRACE
#undef SST_XY_FRACBITS
#undef SST_ZAWRMASK
#undef XY_ONE
#undef BIT
#undef FXBIT
#undef VINIT_OFFSET
#undef VINIT_TMU
