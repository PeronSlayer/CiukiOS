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

/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):
 * complete original initialization bodies and register declarations;
 * checked owned accesses, explicit board state and bounded waits.
 * See ciuki/PATCHES.md; original vendored bytes are unchanged. */
#define BIT(n) (1u << (n))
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
#define SST1_PCI_INIT_ENABLE 0x40u
#define SST1_PCI_VCLK_ENABLE 0xc0u
#define SST_BUSY                BIT(9)
#define SST_CLUTDATA_BLUE_SHIFT            0
#define SST_CLUTDATA_GREEN_SHIFT           8
#define SST_CLUTDATA_INDEX_SHIFT           24
#define SST_CLUTDATA_RED_SHIFT             16
#define SST_DISPLAYED_BUFFER    (0x3<<SST_DISPLAYED_BUFFER_SHIFT)
#define SST_DISPLAYED_BUFFER_SHIFT 10
#define SST_DRAM_BANKING_CONFIG         BIT(1)
#define SST_DRAWBUFFER_FRONT            (0<<SST_DRAWBUFFER_SHIFT)
#define SST_DRAWBUFFER_SHIFT    14
#define SST_ENTEXTUREMAP        BIT(27)
#define SST_EN_DRAM_BANKED              BIT(20)
#define SST_EN_VGA_PASSTHRU     BIT(0)
#define SST_FBI_BUSY            BIT(7)
#define SST_SCANLINE_SLV_OWNPCI         BIT(10)
#define SST_ST_FRACBITS 18
#define SST_TEX_RG_TTCII_INH               BIT(16)
#define SST_TEX_TT_FIFO_SIL                (0xF<<SST_TEX_TT_FIFO_SIL_SHIFT)
#define SST_TEX_TT_FIFO_SIL_SHIFT          7
#define SST_TEX_USE_RG_TTCII_INH           BIT(17)
#define SST_TREX_BUSY           SST_TMU_BUSY
#define SST_TMU_BUSY            BIT(8)
#define SST_VIDEO_BLANK_EN              BIT(12)
#define SST_VIDEO_BUFFER_OFFSET         (0x1FF<<SST_VIDEO_BUFFER_OFFSET_SHIFT)
#define SST_VIDEO_BUFFER_OFFSET_SHIFT   11
#define SST_VIDEO_RESET                 BIT(8)
#define SST_VIDEO_TILES_IN_X            (0xF<<SST_VIDEO_TILES_IN_X_SHIFT)
#define SST_VIDEO_TILES_IN_X_SHIFT      4
#define SST_VRETRACE            BIT(6)
#define SST_XY_FRACBITS  4
static __attribute__((unused, noinline)) void vinit_sst1_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase);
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
static __attribute__((unused, noinline)) FxBool vinit_sst1_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries,
FxU32 *r, FxU32 *g, FxU32 *b);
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


    if(!sstbase)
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


    if(!sstbase)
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

#undef SST1_PCI_INIT_ENABLE
#undef SST1_PCI_VCLK_ENABLE
#undef SST_BUSY
#undef SST_CLUTDATA_BLUE_SHIFT
#undef SST_CLUTDATA_GREEN_SHIFT
#undef SST_CLUTDATA_INDEX_SHIFT
#undef SST_CLUTDATA_RED_SHIFT
#undef SST_DISPLAYED_BUFFER
#undef SST_DISPLAYED_BUFFER_SHIFT
#undef SST_DRAM_BANKING_CONFIG
#undef SST_DRAWBUFFER_FRONT
#undef SST_DRAWBUFFER_SHIFT
#undef SST_ENTEXTUREMAP
#undef SST_EN_DRAM_BANKED
#undef SST_EN_VGA_PASSTHRU
#undef SST_FBI_BUSY
#undef SST_SCANLINE_SLV_OWNPCI
#undef SST_ST_FRACBITS
#undef SST_TEX_RG_TTCII_INH
#undef SST_TEX_TT_FIFO_SIL
#undef SST_TEX_TT_FIFO_SIL_SHIFT
#undef SST_TEX_USE_RG_TTCII_INH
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
#undef BIT
#undef VINIT_OFFSET
#undef VINIT_TMU
