/* Original source: glide3x/cvg/init/sst1init.c */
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
** SSTV2_ARCADE                  X       Allow special configs for arcade use
** SSTV2_ALLOC_AUX               {0,1}   Number of aux. buffers to allocate
** SSTV2_ALLOC_COLOR             {2,3}   Number of color buffers to allocate
** SSTV2_BACKPORCH               hex     Specify value of backPorch video register
** SSTV2_BOARDS                  val     Specify number of SST-1 boards in system
** SSTV2_CMDFIFO_DIRECT          X       Enable Direct Execution of CMDFIFO
** SSTV2_CMDFIFO_NOHOLES         X       Disable hole counting feature in CMDFIFO
** SSTV2_DEBUGDAC                X       Print out debug information for DAC
**                                       reads and writes
** SSTV2_DEVICEID                X       Specify the device ID value passed to
**                                       the PCI library
** SSTV2_DIMENSIONS              hex     Specify value of videoDimensions register
** SSTV2_FASTMEM_RAS_READS       X       Allow fast ras reads
** SSTV2_FASTPCIRD               X       Enable fast PCI reads
** SSTV2_FBICFG                  hex     Specify FBI configuration strapping bits
** SSTV2_FBI_MEMSIZE             val     Specify amount of frame buffer memory
** SSTV2_FT_CLKDEL               hex     Fbi-to-Trex clock delay value
** SSTV2_GAMMA                   float   Floating point value for gamma correction
** SSTV2_GRXCLK                  val     16 <= Frequency < 80 (50 is default)
** SSTV2_HSYNC                   hex     Specify value of hSync video register
** SSTV2_IGNORE_CLKDELAYS        X       Ignore calls to sst1InitSetClkDelays()
** SSTV2_IGNORE_IDLE             X       Ignore calls to sst1InitIdle*()
** SSTV2_IGNORE_INIT_GAMMA       X       Bypass sst1InitGamma call and return
** SSTV2_IGNORE_INIT_REGISTERS   X       Bypass sst1InitRegisters call and return
** SSTV2_IGNORE_INIT_VIDEO       X       Bypass sst1InitVideo call and return
** SSTV2_INITDEBUG               X       Enable debug output
** SSTV2_INITDEBUG_FILE          file    File to direct all debug output
** SSTV2_MEMFIFO                 0       Disable FBI Memory FIFO
** SSTV2_MEMFIFO                 1       Enable FBI Memory FIFO
** SSTV2_MEMFIFO_ENTRIES         hex     Set number of entries in memory fifo
** SSTV2_MEMFIFO_HWM             hex     Set memory fifo high water mark
** SSTV2_MEMFIFO_LFB             {0,1}   Specify LFB writes through Memory FIFO
** SSTV2_MEMFIFO_LWM             hex     Set memory fifo low water mark
** SSTV2_MEMFIFO_TEX             {0,1}   Specify Texture writes through Mem FIFO
** SSTV2_MEMOFFSET               hex     Specify value of memoffset video register
** SSTV2_NOCHECKHANG             X       Do not Check for FBI Hangs for texturing
** SSTV2_NODEVICEINFO            X       Ignore calls to sst1InitFillDeviceInfo()
** SSTV2_NOSHUTDOWN              X       Do not turn off monitor refresh on call
**                                       to sst1InitShutdown()
** SSTV2_NUM_TMUS                {1,2,3} Specify number of TMUs detected
** SSTV2_PCIFIFO_LWM             hex     Set pci fifo low water mark
** SSTV2_PFT_CLKDEL              hex     Preliminary Fbi-to-Trex clock delay value
** SSTV2_PTF0_CLKDEL             hex     Prelim TMU2Fbi clock delay value (TMU #0)
** SSTV2_PTF1_CLKDEL             hex     Prelim TMU2Fbi clock delay value (TMU #1)
** SSTV2_PTF2_CLKDEL             hex     Prelim TMU2Fbi clock delay value (TMU #2)
** SSTV2_SIPROCESS_CNTR          hex     Silicon process monitor PCI counter load
** SSTV2_SLIDETECT               {0,1}   Specify Scanline Interleaving detection
** SSTV2_SLIM_VIN_CLKDEL         hex     Specify FBI internal video clock delay
**                                       (SLI Master)
** SSTV2_SLIM_VOUT_CLKDEL        hex     Specify FBI external video clock delay
**                                       (SLI Master)
** SSTV2_SLIS_VIN_CLKDEL         hex     Specify FBI internal video clock delay
**                                       (SLI Slave)
** SSTV2_SLIS_VOUT_CLKDEL        hex     Specify FBI external video clock delay
**                                       (SLI Slave)
** SSTV2_SCREENREFRESH           {60,75, Select monitor refresh rate
**                               85,120}
** SSTV2_SCREENREZ               {512,   Select monitor resolution (512x384)
**                               512256, (512x256)
**                               640400, (640x400)
**                               640,    (640x480)
**                               800,    (800x600)
**                               856,    (856x600)
**                               960,    (960x720)
**                               1024}   (1024x768)
** SSTV2_SLOWMEM_RTW             X       Insert wait state for read-to-write
**                                       transitions
** SSTV2_SLOWMEM_WTR             X       Insert wait state for write-to-read
**                                       transitions
** SSTV2_SLOWPCIWR               X       Enable 1 wait-state PCI writes
** SSTV2_SLISWAP                 1       Use dac_data[0] for SLI swapping
** SSTV2_SWAPBOARDS              X       Swap order of mapping boards
** SSTV2_TEXMAP_DISABLE          X       Disable texture mapping
** SSTV2_TF0_CLKDEL              hex     Trex-to-Fbi clock delay value (TMU #0)
** SSTV2_TF1_CLKDEL              hex     Trex-to-Fbi clock delay value (TMU #1)
** SSTV2_TF2_CLKDEL              hex     Trex-to-Fbi clock delay value (TMU #2)
** SSTV2_TF_FIFO_THRESH          hex     Set TREX-to-FBI FIFO threshold
** SSTV2_TILESINX                hex     Specify value of tilesInX video register
** SSTV2_TMUCFG                  hex     Specify TMU configuration strapping bits
** SSTV2_TMUMEM                  X       Enable accurate determination of TMU mem
** SSTV2_TMU_MEMSIZE             val     Specify amount of texture memory
** SSTV2_TREX0INIT0              hex     Set trexInit0 register value - TMU #0
** SSTV2_TREX0INIT1              hex     Set trexInit1 register value - TMU #0
** SSTV2_TREX1INIT0              hex     Set trexInit0 register value - TMU #1
** SSTV2_TREX1INIT1              hex     Set trexInit1 register value - TMU #1
** SSTV2_TREX2INIT0              hex     Set trexInit0 register value - TMU #2
** SSTV2_TREX2INIT1              hex     Set trexInit1 register value - TMU #2
** SSTV2_VIN_CLKDEL              hex     Specify FBI internal video clock delay
** SSTV2_VOUT_CLKDEL             hex     Specify FBI external video clock delay
** SSTV2_VGA_PASS                {0,1}   Force VGA_PASS output to {0,1}
** SSTV2_VIDCLK2X                val     Video clock frequency (2x dot clock)
** SSTV2_VIDEO_24BPP             0       Select 16-bit video output
** SSTV2_VIDEO_24BPP             1       Select 24-bit video output
** SSTV2_VIDEO_DISABLE           X       Turn off Video/Monitor refresh in FBI
** SSTV2_VIDEO_FILTER_DISABLE    X       Disable video filtering
** SSTV2_VIDEO_FILTER_THRESHOLD  hex     Set video filtering threshold
** SSTV2_VIDEO_NOCLEAR           X       Do not clear buffers in sst1InitVideo()
** SSTV2_VIDEO_CLEARCOLOR        hex     Clear screen color
** SSTV2_VFIFO_THRESH            {0-31}  Select video fifo threshold
** SSTV2_VSYNC                   hex     Specify value of vSync video register
** SSTV2_NOREMAP                 0       Don't try to remap single board sli.
** SSTV2_MISMATCHED_SLI          X       Allow mismatched SLI
**
** VOODOO2_FILE                  name    Filename used in place of "voodoo2.ini"
** VOODOO2_PATH                  path    Path used to locate "voodoo2.ini" file
**
*/


/* Original source: glide3x/cvg/init/dac.c */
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
**
*/


/* Original source: glide3x/cvg/init/info.c */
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

/* Original source: glide3x/cvg/init/util.c */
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


/* Original source: glide3x/cvg/init/video.c */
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

/* Original source: glide3x/cvg/init/gamma.c */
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

/* Original source: glide3x/cvg/init/sli.c */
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

/* Original source: glide3x/cvg/init/canopus.c */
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
** Initialization code for initializing canpus cards w/ assymetric
** inter-chip buses.
**
*/

#ifdef _MSC_VER
#pragma optimize ("",off)
#endif

/* MODIFIED by CiukiOS on 2026-12-21, GLIDE license 3.2(d):
 * complete original initialization bodies and register declarations;
 * checked owned accesses, explicit board state and bounded waits.
 * See ciuki/PATCHES.md; original vendored bytes are unchanged. */
#define BIT(n) (1u << (n))
#define FXBIT(n) (1u << (n))
typedef struct vinit_cvg_vertex_tag {
    FxU32 x;            // 12.4 format
    FxU32 y;            // 12.4
} vinit_cvg_vertex;
typedef volatile struct vinit_cvg_registers {       // THE 3D CHIP
                                        // EXTERNAL registers
    FxU32 status;               // chip status, Read Only
    FxU32 intrCtrl;             // interrupt control
    vinit_cvg_vertex vA;                  // Vertex A,B,C
    vinit_cvg_vertex vB;
    vinit_cvg_vertex vC;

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
    FxU32 reservedA;
    vinit_cvg_vertex FvA;                 // floating point version
    vinit_cvg_vertex FvB;
    vinit_cvg_vertex FvC;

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
    FxU32 chromaRange;
    FxU32 reservedB;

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

    FxU32 cmdFifoBase;                  // beginning of CMDFIFO area
    FxU32 cmdFifoBump;                  // number of words to bump (write only)
    FxU32 cmdFifoReadPtr;               // the read (execute) pointer
    FxU32 cmdFifoAmin;                  // points to first hole
    FxU32 cmdFifoAmax;                  // highest address written (not visible)
    FxU32 cmdFifoDepth;                 // number of valid sequential words
    FxU32 cmdFifoHoles;                 // number of current holes
    FxU32 reservedC;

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
    FxU32 hBorder;
    FxU32 vBorder;
    FxU32 borderColor;

    FxU32 hvRetrace;
    FxU32 fbiInit5;
    FxU32 fbiInit6;
    FxU32 fbiInit7;
    FxU32 reservedD[2];
    FxU32 fbiSwapHistory;
    FxU32 fbiTrianglesOut;              // triangles out counter

    FxU32 sSetupMode;
    FxU32 sVx;
    FxU32 sVy;
    FxU32 sARGB;
    FxU32 sRed;
    FxU32 sGreen;
    FxU32 sBlue;
    FxU32 sAlpha;

    FxU32 sVz;
    FxU32 sOowfbi;
    FxU32 sOow0;
    FxU32 sSow0;
    FxU32 sTow0;
    FxU32 sOow1;
    FxU32 sSow1;
    FxU32 sTow1;

    FxU32 sDrawTriCMD;
    FxU32 sBeginTriCMD;
    FxU32 reservedE[6];

    FxU32 bltSrcBaseAddr;
    FxU32 bltDstBaseAddr;
    FxU32 bltXYstrides;
    FxU32 bltSrcChromaRange;
    FxU32 bltDstChromaRange;
    FxU32 bltClipX;
    FxU32 bltClipY;
    FxU32 reservedF;

    FxU32 bltSrcXY;
    FxU32 bltDstXY;
    FxU32 bltSize;
    FxU32 bltRop;
    FxU32 bltColor;
    FxU32 reservedG;
    FxU32 bltCommand;
    FxU32 bltData;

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
    FxU32 tchromaKey;                   // texture chromakey
    FxU32 tchromaRange;                 // texture chromarange
    FxU32 reservedH[5];
    FxU32 reservedI[8];
    FxU32 reservedJ[8];
    FxU32 reservedK[8];
} vinit_cvg_registers;
#define VINIT_OFFSET(field) ((uint32_t)offsetof(vinit_cvg_registers, field))
#define VINIT_TMU(n, field) ((0x800u << (n)) + VINIT_OFFSET(field))
#pragma push_macro("CANOPUS_ID")
#undef CANOPUS_ID
#define CANOPUS_ID 0x10UL
#pragma push_macro("CLOCK_MULTIPLIER")
#undef CLOCK_MULTIPLIER
#define CLOCK_MULTIPLIER        1000000L
#pragma push_macro("COLOR24_6666TOCOLOR32")
#undef COLOR24_6666TOCOLOR32
#define COLOR24_6666TOCOLOR32(X)                                         (((((X >> 0) & 0x3F) << 2) | (((X >> 4) & 0x3) << 0)) |             ((((X >> 6) & 0x3F) << 10) | (((X >> 10) & 0x3) << 8)) |           ((((X >> 12) & 0x3F) << 18) | (((X >> 16) & 0x3) << 16)) |         ((((X >> 18) & 0x3F) << 26) | (((X >> 22) & 0x3) << 24)))
#pragma push_macro("COLOR32TOCOLOR24_6666")
#undef COLOR32TOCOLOR24_6666
#define COLOR32TOCOLOR24_6666(X)              ((((X >> 2) & 0x3F) << 0) |              (((X >> 10) & 0x3F) << 6) |             (((X >> 18) & 0x3F) << 12) |            (((X >> 26) & 0x3F) << 18))
#pragma push_macro("GR_REFRESH_120Hz")
#undef GR_REFRESH_120Hz
#define GR_REFRESH_120Hz  0x8
#pragma push_macro("GR_REFRESH_60Hz")
#undef GR_REFRESH_60Hz
#define GR_REFRESH_60Hz   0x0
#pragma push_macro("GR_REFRESH_75Hz")
#undef GR_REFRESH_75Hz
#define GR_REFRESH_75Hz   0x3
#pragma push_macro("GR_REFRESH_85Hz")
#undef GR_REFRESH_85Hz
#define GR_REFRESH_85Hz   0x7
#pragma push_macro("GR_RESOLUTION_1024x768")
#undef GR_RESOLUTION_1024x768
#define GR_RESOLUTION_1024x768  0xC
#pragma push_macro("GR_RESOLUTION_512x256")
#undef GR_RESOLUTION_512x256
#define GR_RESOLUTION_512x256   0xb
#pragma push_macro("GR_RESOLUTION_512x384")
#undef GR_RESOLUTION_512x384
#define GR_RESOLUTION_512x384   0x3
#pragma push_macro("GR_RESOLUTION_640x400")
#undef GR_RESOLUTION_640x400
#define GR_RESOLUTION_640x400   0x6
#pragma push_macro("GR_RESOLUTION_640x480")
#undef GR_RESOLUTION_640x480
#define GR_RESOLUTION_640x480   0x7
#pragma push_macro("GR_RESOLUTION_800x600")
#undef GR_RESOLUTION_800x600
#define GR_RESOLUTION_800x600   0x8
#pragma push_macro("GR_RESOLUTION_856x480")
#undef GR_RESOLUTION_856x480
#define GR_RESOLUTION_856x480   0xa
#pragma push_macro("GR_RESOLUTION_960x720")
#undef GR_RESOLUTION_960x720
#define GR_RESOLUTION_960x720   0x9
#pragma push_macro("SENSE0")
#undef SENSE0
#define SENSE0 0xBADBEEF1
#pragma push_macro("SENSE1")
#undef SENSE1
#define SENSE1 0xF2A916B5
#pragma push_macro("SENSE2")
#undef SENSE2
#define SENSE2 0x92F56EB0
#pragma push_macro("SST1_PCI_BUS_SNOOP0")
#undef SST1_PCI_BUS_SNOOP0
#define SST1_PCI_BUS_SNOOP0 0x44u
#pragma push_macro("SST1_PCI_BUS_SNOOP1")
#undef SST1_PCI_BUS_SNOOP1
#define SST1_PCI_BUS_SNOOP1 0x48u
#pragma push_macro("SST1_PCI_INIT_ENABLE")
#undef SST1_PCI_INIT_ENABLE
#define SST1_PCI_INIT_ENABLE 0x40u
#pragma push_macro("SST1_PCI_SIPROCESS")
#undef SST1_PCI_SIPROCESS
#define SST1_PCI_SIPROCESS 0x54u
#pragma push_macro("SSTG_FRECTFILL")
#undef SSTG_FRECTFILL
#define SSTG_FRECTFILL           (3u<<SSTG_COMMAND_SHIFT)
#pragma push_macro("SSTG_COMMAND_SHIFT")
#undef SSTG_COMMAND_SHIFT
#define SSTG_COMMAND_SHIFT      0
#pragma push_macro("SSTG_GO")
#undef SSTG_GO
#define SSTG_GO		        BIT(31)
#pragma push_macro("SST_AI88")
#undef SST_AI88
#define SST_AI88                 (13u<<SST_TFORMAT_SHIFT)
#pragma push_macro("SST_TFORMAT_SHIFT")
#undef SST_TFORMAT_SHIFT
#define SST_TFORMAT_SHIFT       8
#pragma push_macro("SST_ALT_REGMAPPING")
#undef SST_ALT_REGMAPPING
#define SST_ALT_REGMAPPING              BIT(0)
#pragma push_macro("SST_BUFFER_ALLOC")
#undef SST_BUFFER_ALLOC
#define SST_BUFFER_ALLOC                   (0x3u << SST_BUFFER_ALLOC_SHIFT)
#pragma push_macro("SST_BUFFER_ALLOC_SHIFT")
#undef SST_BUFFER_ALLOC_SHIFT
#define SST_BUFFER_ALLOC_SHIFT             9
#pragma push_macro("SST_BUFFER_ALLOC_2C0Z")
#undef SST_BUFFER_ALLOC_2C0Z
#define SST_BUFFER_ALLOC_2C0Z       (0x0u << SST_BUFFER_ALLOC_SHIFT)
#pragma push_macro("SST_BUFFER_ALLOC_2C1Z")
#undef SST_BUFFER_ALLOC_2C1Z
#define SST_BUFFER_ALLOC_2C1Z       (0x0u << SST_BUFFER_ALLOC_SHIFT)
#pragma push_macro("SST_BUFFER_ALLOC_3C0Z")
#undef SST_BUFFER_ALLOC_3C0Z
#define SST_BUFFER_ALLOC_3C0Z       (0x1u << SST_BUFFER_ALLOC_SHIFT)
#pragma push_macro("SST_BUFFER_ALLOC_3C1Z")
#undef SST_BUFFER_ALLOC_3C1Z
#define SST_BUFFER_ALLOC_3C1Z       (0x2u << SST_BUFFER_ALLOC_SHIFT)
#pragma push_macro("SST_BUSY")
#undef SST_BUSY
#define SST_BUSY                BIT(9)
#pragma push_macro("SST_CC_MONE")
#undef SST_CC_MONE
#define SST_CC_MONE              (0u<<SST_CC_MSELECT_SHIFT)
#pragma push_macro("SST_CC_MSELECT_SHIFT")
#undef SST_CC_MSELECT_SHIFT
#define SST_CC_MSELECT_SHIFT    10
#pragma push_macro("SST_CC_PASS")
#undef SST_CC_PASS
#define SST_CC_PASS       (SST_CC_MONE)
#pragma push_macro("SST_CHROMARANGE_BLOCK_OR")
#undef SST_CHROMARANGE_BLOCK_OR
#define SST_CHROMARANGE_BLOCK_OR BIT(27)// Union of all colors.
#pragma push_macro("SST_CHROMARANGE_BLUE_EX")
#undef SST_CHROMARANGE_BLUE_EX
#define SST_CHROMARANGE_BLUE_EX	 BIT(24)// Blue value in exclusive mode
#pragma push_macro("SST_CHROMARANGE_GREEN_EX")
#undef SST_CHROMARANGE_GREEN_EX
#define SST_CHROMARANGE_GREEN_EX BIT(25)// Green value in exclusive mode
#pragma push_macro("SST_CHROMARANGE_RED_EX")
#undef SST_CHROMARANGE_RED_EX
#define SST_CHROMARANGE_RED_EX   BIT(26)// Red  value in exclusive mode
#pragma push_macro("SST_CLUTDATA_BLUE_SHIFT")
#undef SST_CLUTDATA_BLUE_SHIFT
#define SST_CLUTDATA_BLUE_SHIFT            0
#pragma push_macro("SST_CLUTDATA_GREEN_SHIFT")
#undef SST_CLUTDATA_GREEN_SHIFT
#define SST_CLUTDATA_GREEN_SHIFT           8
#pragma push_macro("SST_CLUTDATA_INDEX_SHIFT")
#undef SST_CLUTDATA_INDEX_SHIFT
#define SST_CLUTDATA_INDEX_SHIFT           24
#pragma push_macro("SST_CLUTDATA_RED_SHIFT")
#undef SST_CLUTDATA_RED_SHIFT
#define SST_CLUTDATA_RED_SHIFT             16
#pragma push_macro("SST_CMDFIFO_ADDR")
#undef SST_CMDFIFO_ADDR
#define SST_CMDFIFO_ADDR                   BIT(21)
#pragma push_macro("SST_CMDFIFO_DISABLE_HOLES")
#undef SST_CMDFIFO_DISABLE_HOLES
#define SST_CMDFIFO_DISABLE_HOLES          BIT(10)
#pragma push_macro("SST_CMDFIFO_END_SHIFT")
#undef SST_CMDFIFO_END_SHIFT
#define SST_CMDFIFO_END_SHIFT	16
#pragma push_macro("SST_CMDFIFO_PCI_TIMEOUT")
#undef SST_CMDFIFO_PCI_TIMEOUT
#define SST_CMDFIFO_PCI_TIMEOUT          (0x7FUL<<SST_CMDFIFO_PCI_TIMEOUT_SHIFT)
#pragma push_macro("SST_CMDFIFO_PCI_TIMEOUT_SHIFT")
#undef SST_CMDFIFO_PCI_TIMEOUT_SHIFT
#define SST_CMDFIFO_PCI_TIMEOUT_SHIFT      20
#pragma push_macro("SST_CMDFIFO_RDFETCH_THRESH")
#undef SST_CMDFIFO_RDFETCH_THRESH
#define SST_CMDFIFO_RDFETCH_THRESH    (0x1FUL<<SST_CMDFIFO_RDFETCH_THRESH_SHIFT)
#pragma push_macro("SST_CMDFIFO_RDFETCH_THRESH_SHIFT")
#undef SST_CMDFIFO_RDFETCH_THRESH_SHIFT
#define SST_CMDFIFO_RDFETCH_THRESH_SHIFT   11
#pragma push_macro("SST_CMDFIFO_REGS_SYNC_READS")
#undef SST_CMDFIFO_REGS_SYNC_READS
#define SST_CMDFIFO_REGS_SYNC_READS	BIT(17)
#pragma push_macro("SST_CMDFIFO_REGS_SYNC_WRITES")
#undef SST_CMDFIFO_REGS_SYNC_WRITES
#define SST_CMDFIFO_REGS_SYNC_WRITES	BIT(16)
#pragma push_macro("SST_COLOR_BORDER_BOTTOM_EN")
#undef SST_COLOR_BORDER_BOTTOM_EN
#define SST_COLOR_BORDER_BOTTOM_EN         BIT(18)
#pragma push_macro("SST_COLOR_BORDER_LEFT_EN")
#undef SST_COLOR_BORDER_LEFT_EN
#define SST_COLOR_BORDER_LEFT_EN           BIT(17)
#pragma push_macro("SST_COLOR_BORDER_RIGHT_EN")
#undef SST_COLOR_BORDER_RIGHT_EN
#define SST_COLOR_BORDER_RIGHT_EN          BIT(16)
#pragma push_macro("SST_COLOR_BORDER_TOP_EN")
#undef SST_COLOR_BORDER_TOP_EN
#define SST_COLOR_BORDER_TOP_EN            BIT(19)
#pragma push_macro("SST_DISEN_RD_AHEAD_WR_RD")
#undef SST_DISEN_RD_AHEAD_WR_RD
#define SST_DISEN_RD_AHEAD_WR_RD        BIT(31)
#pragma push_macro("SST_DISPLAYED_BUFFER")
#undef SST_DISPLAYED_BUFFER
#define SST_DISPLAYED_BUFFER    (0x3u<<SST_DISPLAYED_BUFFER_SHIFT)
#pragma push_macro("SST_DISPLAYED_BUFFER_SHIFT")
#undef SST_DISPLAYED_BUFFER_SHIFT
#define SST_DISPLAYED_BUFFER_SHIFT 10
#pragma push_macro("SST_DRAM_BANKING_CONFIG")
#undef SST_DRAM_BANKING_CONFIG
#define SST_DRAM_BANKING_CONFIG         BIT(1)
#pragma push_macro("SST_DRAM_REFRESH_16MS")
#undef SST_DRAM_REFRESH_16MS
#define SST_DRAM_REFRESH_16MS              (0x30u << SST_DRAM_REFRESH_CNTR_SHIFT)
#pragma push_macro("SST_DRAM_REFRESH_CNTR_SHIFT")
#undef SST_DRAM_REFRESH_CNTR_SHIFT
#define SST_DRAM_REFRESH_CNTR_SHIFT     23
#pragma push_macro("SST_DRAM_REFRESH_CNTR")
#undef SST_DRAM_REFRESH_CNTR
#define SST_DRAM_REFRESH_CNTR            (0x1FFu<<SST_DRAM_REFRESH_CNTR_SHIFT)
#pragma push_macro("SST_DRAWBUFFER_FRONT")
#undef SST_DRAWBUFFER_FRONT
#define SST_DRAWBUFFER_FRONT            (0u<<SST_DRAWBUFFER_SHIFT)
#pragma push_macro("SST_DRAWBUFFER_SHIFT")
#undef SST_DRAWBUFFER_SHIFT
#define SST_DRAWBUFFER_SHIFT    14
#pragma push_macro("SST_ENCHROMAKEY")
#undef SST_ENCHROMAKEY
#define SST_ENCHROMAKEY         BIT(1)
#pragma push_macro("SST_ENCHROMARANGE")
#undef SST_ENCHROMARANGE
#define SST_ENCHROMARANGE        BIT(28)
#pragma push_macro("SST_ENDITHER")
#undef SST_ENDITHER
#define SST_ENDITHER            BIT(8)
#pragma push_macro("SST_ENTEXTUREMAP")
#undef SST_ENTEXTUREMAP
#define SST_ENTEXTUREMAP        BIT(27)
#pragma push_macro("SST_EN_CMDFIFO")
#undef SST_EN_CMDFIFO
#define SST_EN_CMDFIFO			BIT(8)
#pragma push_macro("SST_EN_CMDFIFO_OFFSCREEN")
#undef SST_EN_CMDFIFO_OFFSCREEN
#define SST_EN_CMDFIFO_OFFSCREEN	BIT(9)
#pragma push_macro("SST_EN_DRAM_BANKED")
#undef SST_EN_DRAM_BANKED
#define SST_EN_DRAM_BANKED              BIT(20)
#pragma push_macro("SST_EN_DRAM_RD_AHEAD_FIFO")
#undef SST_EN_DRAM_RD_AHEAD_FIFO
#define SST_EN_DRAM_RD_AHEAD_FIFO       BIT(21)
#pragma push_macro("SST_EN_DRAM_REFRESH")
#undef SST_EN_DRAM_REFRESH
#define SST_EN_DRAM_REFRESH             BIT(22)
#pragma push_macro("SST_EN_ENDIAN_SWAPPING")
#undef SST_EN_ENDIAN_SWAPPING
#define SST_EN_ENDIAN_SWAPPING             BIT(3)
#pragma push_macro("SST_EN_FAST_RAS_READ")
#undef SST_EN_FAST_RAS_READ
#define SST_EN_FAST_RAS_READ            BIT(5)
#pragma push_macro("SST_EN_FAST_RD_AHEAD_WR")
#undef SST_EN_FAST_RD_AHEAD_WR
#define SST_EN_FAST_RD_AHEAD_WR         BIT(7)
#pragma push_macro("SST_EN_LFB_MEMFIFO")
#undef SST_EN_LFB_MEMFIFO
#define SST_EN_LFB_MEMFIFO      BIT(11)
#pragma push_macro("SST_EN_LFB_RDAHEAD")
#undef SST_EN_LFB_RDAHEAD
#define SST_EN_LFB_RDAHEAD                 BIT(1)
#pragma push_macro("SST_EN_SCANLINE_INTERLEAVE")
#undef SST_EN_SCANLINE_INTERLEAVE
#define SST_EN_SCANLINE_INTERLEAVE      BIT(23)
#pragma push_macro("SST_EN_TEX_MEMFIFO")
#undef SST_EN_TEX_MEMFIFO
#define SST_EN_TEX_MEMFIFO      BIT(12)
#pragma push_macro("SST_EN_TEX_MEM_SECOND_RAS")
#undef SST_EN_TEX_MEM_SECOND_RAS
#define SST_EN_TEX_MEM_SECOND_RAS          BIT(14)
#pragma push_macro("SST_EN_TEX_SCANLINE_INTERLEAVE")
#undef SST_EN_TEX_SCANLINE_INTERLEAVE
#define SST_EN_TEX_SCANLINE_INTERLEAVE     BIT(1)
#pragma push_macro("SST_EN_VGA_PASSTHRU")
#undef SST_EN_VGA_PASSTHRU
#define SST_EN_VGA_PASSTHRU     BIT(0)
#pragma push_macro("SST_FBIINIT0_DEFAULT")
#undef SST_FBIINIT0_DEFAULT
#define SST_FBIINIT0_DEFAULT               (0x00000410 | SST_EN_TEX_MEMFIFO |                                              SST_EN_LFB_MEMFIFO)
#pragma push_macro("SST_FBIINIT1_DEFAULT")
#undef SST_FBIINIT1_DEFAULT
#define SST_FBIINIT1_DEFAULT               0x00201102
#pragma push_macro("SST_FBIINIT2_DEFAULT")
#undef SST_FBIINIT2_DEFAULT
#define SST_FBIINIT2_DEFAULT               0x80000040
#pragma push_macro("SST_FBIINIT3_DEFAULT")
#undef SST_FBIINIT3_DEFAULT
#define SST_FBIINIT3_DEFAULT               (0x001E4000|SST_TEXMAP_DISABLE)
#pragma push_macro("SST_TEXMAP_DISABLE")
#undef SST_TEXMAP_DISABLE
#define SST_TEXMAP_DISABLE                 BIT(6)
#pragma push_macro("SST_FBIINIT4_DEFAULT")
#undef SST_FBIINIT4_DEFAULT
#define SST_FBIINIT4_DEFAULT               0x00000001
#pragma push_macro("SST_FBIINIT5_DEFAULT")
#undef SST_FBIINIT5_DEFAULT
#define SST_FBIINIT5_DEFAULT    (SST_HVRETRACE_SYNC_READS |     SST_GAMMA_CORRECT_16BPP_EN |     SST_GPIO_1_SEL)
#pragma push_macro("SST_HVRETRACE_SYNC_READS")
#undef SST_HVRETRACE_SYNC_READS
#define SST_HVRETRACE_SYNC_READS           BIT(15)
#pragma push_macro("SST_GAMMA_CORRECT_16BPP_EN")
#undef SST_GAMMA_CORRECT_16BPP_EN
#define SST_GAMMA_CORRECT_16BPP_EN         BIT(22)
#pragma push_macro("SST_GPIO_1_SEL")
#undef SST_GPIO_1_SEL
#define SST_GPIO_1_SEL                     BIT(27)
#pragma push_macro("SST_FBIINIT6_DEFAULT")
#undef SST_FBIINIT6_DEFAULT
#define SST_FBIINIT6_DEFAULT               0x0
#pragma push_macro("SST_FBIINIT7_DEFAULT")
#undef SST_FBIINIT7_DEFAULT
#define SST_FBIINIT7_DEFAULT    (SST_TEXMEMWR_BURST_EN | SST_TMU_CHROMA_REG_WR_EN)
#pragma push_macro("SST_TEXMEMWR_BURST_EN")
#undef SST_TEXMEMWR_BURST_EN
#define SST_TEXMEMWR_BURST_EN              BIT(27)
#pragma push_macro("SST_TMU_CHROMA_REG_WR_EN")
#undef SST_TMU_CHROMA_REG_WR_EN
#define SST_TMU_CHROMA_REG_WR_EN           BIT(19)
#pragma push_macro("SST_FBI_BUSY")
#undef SST_FBI_BUSY
#define SST_FBI_BUSY            BIT(7)
#pragma push_macro("SST_FBI_DACTYPE_ATT")
#undef SST_FBI_DACTYPE_ATT
#define SST_FBI_DACTYPE_ATT                0
#pragma push_macro("SST_FBI_DACTYPE_ICS")
#undef SST_FBI_DACTYPE_ICS
#define SST_FBI_DACTYPE_ICS                1
#pragma push_macro("SST_FBI_DACTYPE_PROXY")
#undef SST_FBI_DACTYPE_PROXY
#define SST_FBI_DACTYPE_PROXY              3  /* for single-dac SLI */
#pragma push_macro("SST_FBI_DACTYPE_TI")
#undef SST_FBI_DACTYPE_TI
#define SST_FBI_DACTYPE_TI                 2
#pragma push_macro("SST_FBI_MEM_TYPE")
#undef SST_FBI_MEM_TYPE
#define SST_FBI_MEM_TYPE                   (0x7u<<SST_FBI_MEM_TYPE_SHIFT)
#pragma push_macro("SST_FBI_MEM_TYPE_SHIFT")
#undef SST_FBI_MEM_TYPE_SHIFT
#define SST_FBI_MEM_TYPE_SHIFT             8
#pragma push_macro("SST_FIFOLEVEL")
#undef SST_FIFOLEVEL
#define SST_FIFOLEVEL           0x3F
#pragma push_macro("SST_FT_CLK_DEL_ADJ")
#undef SST_FT_CLK_DEL_ADJ
#define SST_FT_CLK_DEL_ADJ                 (0xFu<<SST_FT_CLK_DEL_ADJ_SHIFT)
#pragma push_macro("SST_FT_CLK_DEL_ADJ_SHIFT")
#undef SST_FT_CLK_DEL_ADJ_SHIFT
#define SST_FT_CLK_DEL_ADJ_SHIFT           13
#pragma push_macro("SST_GPIO_3")
#undef SST_GPIO_3
#define SST_GPIO_3                         (0x3u<<11)
#pragma push_macro("SST_GRX_RESET")
#undef SST_GRX_RESET
#define SST_GRX_RESET                      BIT(1)
#pragma push_macro("SST_INITWR_EN")
#undef SST_INITWR_EN
#define SST_INITWR_EN                   BIT(0)
#pragma push_macro("SST_INVERT_HSYNC")
#undef SST_INVERT_HSYNC
#define SST_INVERT_HSYNC                   BIT(23)
#pragma push_macro("SST_INVERT_VSYNC")
#undef SST_INVERT_VSYNC
#define SST_INVERT_VSYNC                   BIT(24)
#pragma push_macro("SST_LFB_565")
#undef SST_LFB_565
#define SST_LFB_565              (0u<<SST_LFB_FORMAT_SHIFT)
#pragma push_macro("SST_LFB_FORMAT_SHIFT")
#undef SST_LFB_FORMAT_SHIFT
#define SST_LFB_FORMAT_SHIFT    0
#pragma push_macro("SST_LFB_ADDR")
#undef SST_LFB_ADDR
#define SST_LFB_ADDR            SST_LFB_BIT
#pragma push_macro("SST_LFB_BIT")
#undef SST_LFB_BIT
#define SST_LFB_BIT             BIT(22)
#pragma push_macro("SST_LFB_READBACKBUFFER")
#undef SST_LFB_READBACKBUFFER
#define SST_LFB_READBACKBUFFER   (1u<<SST_LFB_READBUFSELECT_SHIFT)
#pragma push_macro("SST_LFB_READBUFSELECT_SHIFT")
#undef SST_LFB_READBUFSELECT_SHIFT
#define SST_LFB_READBUFSELECT_SHIFT     6
#pragma push_macro("SST_LFB_READDEPTHABUFFER")
#undef SST_LFB_READDEPTHABUFFER
#define SST_LFB_READDEPTHABUFFER (2u<<SST_LFB_READBUFSELECT_SHIFT)
#pragma push_macro("SST_LFB_READFRONTBUFFER")
#undef SST_LFB_READFRONTBUFFER
#define SST_LFB_READFRONTBUFFER  (0u<<SST_LFB_READBUFSELECT_SHIFT)
#pragma push_macro("SST_LFB_READ_EN")
#undef SST_LFB_READ_EN
#define SST_LFB_READ_EN                 BIT(3)
#pragma push_macro("SST_LFB_RGBALANES_ARGB")
#undef SST_LFB_RGBALANES_ARGB
#define SST_LFB_RGBALANES_ARGB (0u<<SST_LFB_RGBALANES_SHIFT)
#pragma push_macro("SST_LFB_RGBALANES_SHIFT")
#undef SST_LFB_RGBALANES_SHIFT
#define SST_LFB_RGBALANES_SHIFT         9
#pragma push_macro("SST_LFB_WRITEBACKBUFFER")
#undef SST_LFB_WRITEBACKBUFFER
#define SST_LFB_WRITEBACKBUFFER  (1u<<SST_LFB_WRITEBUFSELECT_SHIFT)
#pragma push_macro("SST_LFB_WRITEBUFSELECT_SHIFT")
#undef SST_LFB_WRITEBUFSELECT_SHIFT
#define SST_LFB_WRITEBUFSELECT_SHIFT    4
#pragma push_macro("SST_LFB_WRITEFRONTBUFFER")
#undef SST_LFB_WRITEFRONTBUFFER
#define SST_LFB_WRITEFRONTBUFFER (0u<<SST_LFB_WRITEBUFSELECT_SHIFT)
#pragma push_macro("SST_LFB_ZZ")
#undef SST_LFB_ZZ
#define SST_LFB_ZZ               (15u<<SST_LFB_FORMAT_SHIFT)
#pragma push_macro("SST_MEM_FIFO_BURST_HWM")
#undef SST_MEM_FIFO_BURST_HWM
#define SST_MEM_FIFO_BURST_HWM  (0x3Fu<<SST_MEM_FIFO_BURST_HWM_SHIFT)
#pragma push_macro("SST_MEM_FIFO_BURST_HWM_SHIFT")
#undef SST_MEM_FIFO_BURST_HWM_SHIFT
#define SST_MEM_FIFO_BURST_HWM_SHIFT    25
#pragma push_macro("SST_MEM_FIFO_EN")
#undef SST_MEM_FIFO_EN
#define SST_MEM_FIFO_EN         BIT(13)
#pragma push_macro("SST_MEM_FIFO_HWM")
#undef SST_MEM_FIFO_HWM
#define SST_MEM_FIFO_HWM        (0x7FFu<<SST_MEM_FIFO_HWM_SHIFT)
#pragma push_macro("SST_MEM_FIFO_HWM_SHIFT")
#undef SST_MEM_FIFO_HWM_SHIFT
#define SST_MEM_FIFO_HWM_SHIFT  14
#pragma push_macro("SST_MEM_FIFO_LWM")
#undef SST_MEM_FIFO_LWM
#define SST_MEM_FIFO_LWM                   (0x3Fu<<SST_MEM_FIFO_LWM_SHIFT)
#pragma push_macro("SST_MEM_FIFO_LWM_SHIFT")
#undef SST_MEM_FIFO_LWM_SHIFT
#define SST_MEM_FIFO_LWM_SHIFT             2
#pragma push_macro("SST_MEM_FIFO_ROW_BASE")
#undef SST_MEM_FIFO_ROW_BASE
#define SST_MEM_FIFO_ROW_BASE              (0x3FFu<<SST_MEM_FIFO_ROW_BASE_SHIFT)
#pragma push_macro("SST_MEM_FIFO_ROW_BASE_SHIFT")
#undef SST_MEM_FIFO_ROW_BASE_SHIFT
#define SST_MEM_FIFO_ROW_BASE_SHIFT        8
#pragma push_macro("SST_MEM_FIFO_ROW_ROLL")
#undef SST_MEM_FIFO_ROW_ROLL
#define SST_MEM_FIFO_ROW_ROLL              (0x3FFu<<SST_MEM_FIFO_ROW_ROLL_SHIFT)
#pragma push_macro("SST_MEM_FIFO_ROW_ROLL_SHIFT")
#undef SST_MEM_FIFO_ROW_ROLL_SHIFT
#define SST_MEM_FIFO_ROW_ROLL_SHIFT        18
#pragma push_macro("SST_P8_ARGB6666")
#undef SST_P8_ARGB6666
#define SST_P8_ARGB6666          (6u<<SST_TFORMAT_SHIFT)
#pragma push_macro("SST_PCI_BUS_SNOOP_DEFAULT")
#undef SST_PCI_BUS_SNOOP_DEFAULT
#define SST_PCI_BUS_SNOOP_DEFAULT          0x0
#pragma push_macro("SST_PCI_FIFOWR_EN")
#undef SST_PCI_FIFOWR_EN
#define SST_PCI_FIFOWR_EN               BIT(1)
#pragma push_macro("SST_PCI_FIFO_LWM")
#undef SST_PCI_FIFO_LWM
#define SST_PCI_FIFO_LWM        (0x1Fu<<SST_PCI_FIFO_LWM_SHIFT)
#pragma push_macro("SST_PCI_FIFO_LWM_SHIFT")
#undef SST_PCI_FIFO_LWM_SHIFT
#define SST_PCI_FIFO_LWM_SHIFT  6
#pragma push_macro("SST_PCI_FIFO_RESET")
#undef SST_PCI_FIFO_RESET
#define SST_PCI_FIFO_RESET                 BIT(2)
#pragma push_macro("SST_PCI_RDWS_2")
#undef SST_PCI_RDWS_2
#define SST_PCI_RDWS_2                     BIT(0)
#pragma push_macro("SST_PCI_WRWS_1")
#undef SST_PCI_WRWS_1
#define SST_PCI_WRWS_1                  BIT(1)
#pragma push_macro("SST_RGB565")
#undef SST_RGB565
#define SST_RGB565               (10u<<SST_TFORMAT_SHIFT)
#pragma push_macro("SST_RGBSEL_C1")
#undef SST_RGBSEL_C1
#define SST_RGBSEL_C1            (2u<<SST_RGBSELECT_SHIFT)
#pragma push_macro("SST_RGBSELECT_SHIFT")
#undef SST_RGBSELECT_SHIFT
#define SST_RGBSELECT_SHIFT     0
#pragma push_macro("SST_RGBSEL_TREXOUT")
#undef SST_RGBSEL_TREXOUT
#define SST_RGBSEL_TREXOUT       SST_RGBSEL_TMUOUT
#pragma push_macro("SST_RGBSEL_TMUOUT")
#undef SST_RGBSEL_TMUOUT
#define SST_RGBSEL_TMUOUT        (1u<<SST_RGBSELECT_SHIFT)
#pragma push_macro("SST_RGBWRMASK")
#undef SST_RGBWRMASK
#define SST_RGBWRMASK           BIT(9)
#pragma push_macro("SST_SCANLINE_SLI_SLV")
#undef SST_SCANLINE_SLI_SLV
#define SST_SCANLINE_SLI_SLV            BIT(11)
#pragma push_macro("SST_SCANLINE_SLV_OWNPCI")
#undef SST_SCANLINE_SLV_OWNPCI
#define SST_SCANLINE_SLV_OWNPCI         BIT(10)
#pragma push_macro("SST_SCAN_DOUBLE_HORIZ")
#undef SST_SCAN_DOUBLE_HORIZ
#define SST_SCAN_DOUBLE_HORIZ              BIT(20)
#pragma push_macro("SST_SCAN_DOUBLE_VERT")
#undef SST_SCAN_DOUBLE_VERT
#define SST_SCAN_DOUBLE_VERT               BIT(21)
#pragma push_macro("SST_SIPROCESS_OSC_CNTR")
#undef SST_SIPROCESS_OSC_CNTR
#define SST_SIPROCESS_OSC_CNTR             0xFFFF
#pragma push_macro("SST_SIPROCESS_OSC_CNTR_RESET_N")
#undef SST_SIPROCESS_OSC_CNTR_RESET_N
#define SST_SIPROCESS_OSC_CNTR_RESET_N     0
#pragma push_macro("SST_SIPROCESS_OSC_CNTR_RUN")
#undef SST_SIPROCESS_OSC_CNTR_RUN
#define SST_SIPROCESS_OSC_CNTR_RUN         BIT(28)
#pragma push_macro("SST_SIPROCESS_OSC_NAND_SEL")
#undef SST_SIPROCESS_OSC_NAND_SEL
#define SST_SIPROCESS_OSC_NAND_SEL         0
#pragma push_macro("SST_SIPROCESS_OSC_NOR_SEL")
#undef SST_SIPROCESS_OSC_NOR_SEL
#define SST_SIPROCESS_OSC_NOR_SEL          BIT(29)
#pragma push_macro("SST_SIPROCESS_PCI_CNTR")
#undef SST_SIPROCESS_PCI_CNTR
#define SST_SIPROCESS_PCI_CNTR             (0xFFFu<<SST_SIPROCESS_PCI_CNTR_SHIFT)
#pragma push_macro("SST_SIPROCESS_PCI_CNTR_SHIFT")
#undef SST_SIPROCESS_PCI_CNTR_SHIFT
#define SST_SIPROCESS_PCI_CNTR_SHIFT       16
#pragma push_macro("SST_SLI_DETECT")
#undef SST_SLI_DETECT
#define SST_SLI_DETECT                     BIT(14)
#pragma push_macro("SST_SLI_SNOOP_EN")
#undef SST_SLI_SNOOP_EN
#define SST_SLI_SNOOP_EN                   BIT(23)
#pragma push_macro("SST_SLI_SNOOP_MEMBASE")
#undef SST_SLI_SNOOP_MEMBASE
#define SST_SLI_SNOOP_MEMBASE              (0xFFu<<SST_SLI_SNOOP_MEMBASE_SHIFT)
#pragma push_macro("SST_SLI_SNOOP_MEMBASE_SHIFT")
#undef SST_SLI_SNOOP_MEMBASE_SHIFT
#define SST_SLI_SNOOP_MEMBASE_SHIFT        24
#pragma push_macro("SST_SLI_SWAP_VACTIVE")
#undef SST_SLI_SWAP_VACTIVE
#define SST_SLI_SWAP_VACTIVE               (0x7u<<SST_SLI_SWAP_VACTIVE_SHIFT)
#pragma push_macro("SST_SLI_SWAP_VACTIVE_SHIFT")
#undef SST_SLI_SWAP_VACTIVE_SHIFT
#define SST_SLI_SWAP_VACTIVE_SHIFT         0
#pragma push_macro("SST_SLI_SWAP_VACTIVE_DRAG")
#undef SST_SLI_SWAP_VACTIVE_DRAG
#define SST_SLI_SWAP_VACTIVE_DRAG        (0x1Fu<<SST_SLI_SWAP_VACTIVE_DRAG_SHIFT)
#pragma push_macro("SST_SLI_SWAP_VACTIVE_DRAG_SHIFT")
#undef SST_SLI_SWAP_VACTIVE_DRAG_SHIFT
#define SST_SLI_SWAP_VACTIVE_DRAG_SHIFT    3
#pragma push_macro("SST_SLI_SYNC_MASTER")
#undef SST_SLI_SYNC_MASTER
#define SST_SLI_SYNC_MASTER                BIT(8)
#pragma push_macro("SST_ST_FRACBITS")
#undef SST_ST_FRACBITS
#define SST_ST_FRACBITS 18
#pragma push_macro("SST_SWAPBUFPENDING")
#undef SST_SWAPBUFPENDING
#define SST_SWAPBUFPENDING      (0x7u<<SST_SWAPBUFPENDING_SHIFT)
#pragma push_macro("SST_SWAPBUFPENDING_SHIFT")
#undef SST_SWAPBUFPENDING_SHIFT
#define SST_SWAPBUFPENDING_SHIFT 28
#pragma push_macro("SST_SWAP_ALGORITHM")
#undef SST_SWAP_ALGORITHM
#define SST_SWAP_ALGORITHM                 (0x3u<<SST_SWAP_ALGORITHM_SHIFT)
#pragma push_macro("SST_SWAP_ALGORITHM_SHIFT")
#undef SST_SWAP_ALGORITHM_SHIFT
#define SST_SWAP_ALGORITHM_SHIFT           9
#pragma push_macro("SST_SWAP_DACDATA0")
#undef SST_SWAP_DACDATA0
#define SST_SWAP_DACDATA0           (1u<<SST_SWAP_ALGORITHM_SHIFT)
#pragma push_macro("SST_SWAP_SLISYNC")
#undef SST_SWAP_SLISYNC
#define SST_SWAP_SLISYNC            (3u<<SST_SWAP_ALGORITHM_SHIFT)
#pragma push_macro("SST_SWAP_VSYNC")
#undef SST_SWAP_VSYNC
#define SST_SWAP_VSYNC              (0u<<SST_SWAP_ALGORITHM_SHIFT)
#pragma push_macro("SST_TCA_PASS")
#undef SST_TCA_PASS
#define SST_TCA_PASS      (SST_TCA_MONE)
#pragma push_macro("SST_TCA_MONE")
#undef SST_TCA_MONE
#define SST_TCA_MONE             (0u<<SST_TCA_MSELECT_SHIFT)
#pragma push_macro("SST_TCA_MSELECT_SHIFT")
#undef SST_TCA_MSELECT_SHIFT
#define SST_TCA_MSELECT_SHIFT   23
#pragma push_macro("SST_TCA_REPLACE")
#undef SST_TCA_REPLACE
#define SST_TCA_REPLACE   (SST_TCA_ZERO_OTHER | SST_TCA_ADD_CLOCAL)
#pragma push_macro("SST_TCA_ZERO_OTHER")
#undef SST_TCA_ZERO_OTHER
#define SST_TCA_ZERO_OTHER      BIT(21)
#pragma push_macro("SST_TCA_ADD_CLOCAL")
#undef SST_TCA_ADD_CLOCAL
#define SST_TCA_ADD_CLOCAL      BIT(27)
#pragma push_macro("SST_TCA_ZERO")
#undef SST_TCA_ZERO
#define SST_TCA_ZERO      (SST_TCA_MZERO)
#pragma push_macro("SST_TCA_MZERO")
#undef SST_TCA_MZERO
#define SST_TCA_MZERO (SST_TCA_MONE | SST_TCA_REVERSE_BLEND)
#pragma push_macro("SST_TCA_REVERSE_BLEND")
#undef SST_TCA_REVERSE_BLEND
#define SST_TCA_REVERSE_BLEND   BIT(26)
#pragma push_macro("SST_TC_PASS")
#undef SST_TC_PASS
#define SST_TC_PASS       (SST_TC_MONE)
#pragma push_macro("SST_TC_MONE")
#undef SST_TC_MONE
#define SST_TC_MONE              (0u<<SST_TC_MSELECT_SHIFT)
#pragma push_macro("SST_TC_MSELECT_SHIFT")
#undef SST_TC_MSELECT_SHIFT
#define SST_TC_MSELECT_SHIFT    14
#pragma push_macro("SST_TC_REPLACE")
#undef SST_TC_REPLACE
#define SST_TC_REPLACE    (SST_TC_ZERO_OTHER | SST_TC_ADD_CLOCAL)
#pragma push_macro("SST_TC_ZERO_OTHER")
#undef SST_TC_ZERO_OTHER
#define SST_TC_ZERO_OTHER       BIT(12)
#pragma push_macro("SST_TC_ADD_CLOCAL")
#undef SST_TC_ADD_CLOCAL
#define SST_TC_ADD_CLOCAL       BIT(18)
#pragma push_macro("SST_TEX_RESET_FIFO")
#undef SST_TEX_RESET_FIFO
#define SST_TEX_RESET_FIFO                 BIT(19)
#pragma push_macro("SST_TEX_RESET_GRX")
#undef SST_TEX_RESET_GRX
#define SST_TEX_RESET_GRX                  BIT(20)
#pragma push_macro("SST_TEX_SCANLINE_INTERLEAVE_SLAVE")
#undef SST_TEX_SCANLINE_INTERLEAVE_SLAVE
#define SST_TEX_SCANLINE_INTERLEAVE_SLAVE  BIT(0)
#pragma push_macro("SST_TEX_SEND_CONFIG_SEL_SHIFT")
#undef SST_TEX_SEND_CONFIG_SEL_SHIFT
#define SST_TEX_SEND_CONFIG_SEL_SHIFT      23
#pragma push_macro("SST_TEX_TF_CLK_DEL_ADJ")
#undef SST_TEX_TF_CLK_DEL_ADJ
#define SST_TEX_TF_CLK_DEL_ADJ             (0xFu<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT)
#pragma push_macro("SST_TEX_TF_CLK_DEL_ADJ_SHIFT")
#undef SST_TEX_TF_CLK_DEL_ADJ_SHIFT
#define SST_TEX_TF_CLK_DEL_ADJ_SHIFT       12
#pragma push_macro("SST_TF_FIFO_THRESH")
#undef SST_TF_FIFO_THRESH
#define SST_TF_FIFO_THRESH                 (0x1Fu<<SST_TF_FIFO_THRESH_SHIFT)
#pragma push_macro("SST_TF_FIFO_THRESH_SHIFT")
#undef SST_TF_FIFO_THRESH_SHIFT
#define SST_TF_FIFO_THRESH_SHIFT           17
#pragma push_macro("SST_TMU_BUSY")
#undef SST_TMU_BUSY
#define SST_TMU_BUSY            BIT(8)
#pragma push_macro("SST_TREX0INIT0_DEFAULT")
#undef SST_TREX0INIT0_DEFAULT
#define SST_TREX0INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#pragma push_macro("SST_TREXINIT0_DEFAULT")
#undef SST_TREXINIT0_DEFAULT
#define SST_TREXINIT0_DEFAULT    ( (SST_EN_TEX_MEM_REFRESH)     | (0x020u << SST_TEX_MEM_REFRESH_SHIFT)    | (SST_TEX_MEM_PAGE_SIZE_9BITS)    | (SST_TEX_MEM_SECOND_RAS_BIT_BIT18)    | (SST_EN_TEX_MEM_SECOND_RAS)    | (SST_TEX_MEM_TYPE_EDO)    | (SST_TEX_MEM_DATA_SIZE_16BIT)    | (0 & SST_TEX_MEM_DO_EXTRA_CAS)    | (0 & SST_TEX_MEM2)  )
#pragma push_macro("SST_EN_TEX_MEM_REFRESH")
#undef SST_EN_TEX_MEM_REFRESH
#define SST_EN_TEX_MEM_REFRESH             BIT(0)
#pragma push_macro("SST_TEX_MEM_REFRESH_SHIFT")
#undef SST_TEX_MEM_REFRESH_SHIFT
#define SST_TEX_MEM_REFRESH_SHIFT          1
#pragma push_macro("SST_TEX_MEM_PAGE_SIZE_9BITS")
#undef SST_TEX_MEM_PAGE_SIZE_9BITS
#define SST_TEX_MEM_PAGE_SIZE_9BITS        (0x1u<<SST_TEX_MEM_PAGE_SIZE_SHIFT)
#pragma push_macro("SST_TEX_MEM_PAGE_SIZE_SHIFT")
#undef SST_TEX_MEM_PAGE_SIZE_SHIFT
#define SST_TEX_MEM_PAGE_SIZE_SHIFT        10
#pragma push_macro("SST_TEX_MEM_SECOND_RAS_BIT_BIT18")
#undef SST_TEX_MEM_SECOND_RAS_BIT_BIT18
#define SST_TEX_MEM_SECOND_RAS_BIT_BIT18   (0x1u<<SST_TEX_MEM_SECOND_RAS_BIT_SHIFT)
#pragma push_macro("SST_TEX_MEM_SECOND_RAS_BIT_SHIFT")
#undef SST_TEX_MEM_SECOND_RAS_BIT_SHIFT
#define SST_TEX_MEM_SECOND_RAS_BIT_SHIFT   12
#pragma push_macro("SST_TEX_MEM_TYPE_EDO")
#undef SST_TEX_MEM_TYPE_EDO
#define SST_TEX_MEM_TYPE_EDO               (0x0u<<SST_TEX_MEM_TYPE_SHIFT)
#pragma push_macro("SST_TEX_MEM_TYPE_SHIFT")
#undef SST_TEX_MEM_TYPE_SHIFT
#define SST_TEX_MEM_TYPE_SHIFT             15
#pragma push_macro("SST_TEX_MEM_DATA_SIZE_16BIT")
#undef SST_TEX_MEM_DATA_SIZE_16BIT
#define SST_TEX_MEM_DATA_SIZE_16BIT        0x0
#pragma push_macro("SST_TEX_MEM_DO_EXTRA_CAS")
#undef SST_TEX_MEM_DO_EXTRA_CAS
#define SST_TEX_MEM_DO_EXTRA_CAS           BIT(19)
#pragma push_macro("SST_TEX_MEM2")
#undef SST_TEX_MEM2
#define SST_TEX_MEM2                       BIT(20)
#pragma push_macro("SST_TREX0INIT1_DEFAULT")
#undef SST_TREX0INIT1_DEFAULT
#define SST_TREX0INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#pragma push_macro("SST_TREXINIT1_DEFAULT")
#undef SST_TREXINIT1_DEFAULT
#define SST_TREXINIT1_DEFAULT    ( (SST_TEX_SCANLINE_INTERLEAVE_MASTER)    | (0 & SST_EN_TEX_SCANLINE_INTERLEAVE)    | (0x8u << SST_TEX_FT_FIFO_SIL_SHIFT)    | (0x8u << SST_TEX_TT_FIFO_SIL_SHIFT)    | (0xfu << SST_TEX_TF_CLK_DEL_ADJ_SHIFT)    | (0 & SST_TEX_RG_TTCII_INH)    | (0 & SST_TEX_USE_RG_TTCII_INH)    | (0 & SST_TEX_SEND_CONFIG)    | (0 & SST_TEX_RESET_FIFO)    | (0 & SST_TEX_RESET_GRX)    | (0u << SST_TEX_PALETTE_DEL_SHIFT)    | (0u << SST_TEX_SEND_CONFIG_SEL_SHIFT) )
#pragma push_macro("SST_TEX_SCANLINE_INTERLEAVE_MASTER")
#undef SST_TEX_SCANLINE_INTERLEAVE_MASTER
#define SST_TEX_SCANLINE_INTERLEAVE_MASTER 0x0
#pragma push_macro("SST_TEX_FT_FIFO_SIL_SHIFT")
#undef SST_TEX_FT_FIFO_SIL_SHIFT
#define SST_TEX_FT_FIFO_SIL_SHIFT          2
#pragma push_macro("SST_TEX_TT_FIFO_SIL_SHIFT")
#undef SST_TEX_TT_FIFO_SIL_SHIFT
#define SST_TEX_TT_FIFO_SIL_SHIFT          7
#pragma push_macro("SST_TEX_RG_TTCII_INH")
#undef SST_TEX_RG_TTCII_INH
#define SST_TEX_RG_TTCII_INH               BIT(16)
#pragma push_macro("SST_TEX_USE_RG_TTCII_INH")
#undef SST_TEX_USE_RG_TTCII_INH
#define SST_TEX_USE_RG_TTCII_INH           BIT(17)
#pragma push_macro("SST_TEX_SEND_CONFIG")
#undef SST_TEX_SEND_CONFIG
#define SST_TEX_SEND_CONFIG                BIT(18)
#pragma push_macro("SST_TEX_PALETTE_DEL_SHIFT")
#undef SST_TEX_PALETTE_DEL_SHIFT
#define SST_TEX_PALETTE_DEL_SHIFT          21
#pragma push_macro("SST_TREX1INIT0_DEFAULT")
#undef SST_TREX1INIT0_DEFAULT
#define SST_TREX1INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#pragma push_macro("SST_TREX1INIT1_DEFAULT")
#undef SST_TREX1INIT1_DEFAULT
#define SST_TREX1INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#pragma push_macro("SST_TREX2INIT0_DEFAULT")
#undef SST_TREX2INIT0_DEFAULT
#define SST_TREX2INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#pragma push_macro("SST_TREX2INIT1_DEFAULT")
#undef SST_TREX2INIT1_DEFAULT
#define SST_TREX2INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#pragma push_macro("SST_VIDEO_24BPP_EN")
#undef SST_VIDEO_24BPP_EN
#define SST_VIDEO_24BPP_EN              BIT(22)
#pragma push_macro("SST_VIDEO_BLANK_EN")
#undef SST_VIDEO_BLANK_EN
#define SST_VIDEO_BLANK_EN              BIT(12)
#pragma push_macro("SST_VIDEO_BLANK_OE_EN")
#undef SST_VIDEO_BLANK_OE_EN
#define SST_VIDEO_BLANK_OE_EN           BIT(14)
#pragma push_macro("SST_VIDEO_BUFFER_OFFSET")
#undef SST_VIDEO_BUFFER_OFFSET
#define SST_VIDEO_BUFFER_OFFSET         (0x1FFu<<SST_VIDEO_BUFFER_OFFSET_SHIFT)
#pragma push_macro("SST_VIDEO_BUFFER_OFFSET_SHIFT")
#undef SST_VIDEO_BUFFER_OFFSET_SHIFT
#define SST_VIDEO_BUFFER_OFFSET_SHIFT   11
#pragma push_macro("SST_VIDEO_CLK_SLAVE_OE_EN")
#undef SST_VIDEO_CLK_SLAVE_OE_EN
#define SST_VIDEO_CLK_SLAVE_OE_EN          BIT(11)
#pragma push_macro("SST_VIDEO_DATA_OE_EN")
#undef SST_VIDEO_DATA_OE_EN
#define SST_VIDEO_DATA_OE_EN            BIT(13)
#pragma push_macro("SST_VIDEO_DCLK_OE_EN")
#undef SST_VIDEO_DCLK_OE_EN
#define SST_VIDEO_DCLK_OE_EN            BIT(16)
#pragma push_macro("SST_VIDEO_FIFO_THRESH")
#undef SST_VIDEO_FIFO_THRESH
#define SST_VIDEO_FIFO_THRESH            (0x1Fu<<SST_VIDEO_FIFO_THRESH_SHIFT)
#pragma push_macro("SST_VIDEO_FIFO_THRESH_SHIFT")
#undef SST_VIDEO_FIFO_THRESH_SHIFT
#define SST_VIDEO_FIFO_THRESH_SHIFT     1
#pragma push_macro("SST_VIDEO_FILTER_EN")
#undef SST_VIDEO_FILTER_EN
#define SST_VIDEO_FILTER_EN             BIT(25)
#pragma push_macro("SST_VIDEO_HBACKPORCH_SHIFT")
#undef SST_VIDEO_HBACKPORCH_SHIFT
#define SST_VIDEO_HBACKPORCH_SHIFT         0
#pragma push_macro("SST_VIDEO_HSYNC_OFF_SHIFT")
#undef SST_VIDEO_HSYNC_OFF_SHIFT
#define SST_VIDEO_HSYNC_OFF_SHIFT          16
#pragma push_macro("SST_VIDEO_HSYNC_ON_SHIFT")
#undef SST_VIDEO_HSYNC_ON_SHIFT
#define SST_VIDEO_HSYNC_ON_SHIFT           0
#pragma push_macro("SST_VIDEO_HVSYNC_OE_EN")
#undef SST_VIDEO_HVSYNC_OE_EN
#define SST_VIDEO_HVSYNC_OE_EN          BIT(15)
#pragma push_macro("SST_VIDEO_MASK")
#undef SST_VIDEO_MASK
#define SST_VIDEO_MASK                  0x7e7ffe00
#pragma push_macro("SST_VIDEO_RESET")
#undef SST_VIDEO_RESET
#define SST_VIDEO_RESET                 BIT(8)
#pragma push_macro("SST_VIDEO_TILES_IN_X")
#undef SST_VIDEO_TILES_IN_X
#define SST_VIDEO_TILES_IN_X            (0xFu<<SST_VIDEO_TILES_IN_X_SHIFT)
#pragma push_macro("SST_VIDEO_TILES_IN_X_SHIFT")
#undef SST_VIDEO_TILES_IN_X_SHIFT
#define SST_VIDEO_TILES_IN_X_SHIFT      4
#pragma push_macro("SST_VIDEO_TILES_IN_X_LSB")
#undef SST_VIDEO_TILES_IN_X_LSB
#define SST_VIDEO_TILES_IN_X_LSB           (1u<<SST_VIDEO_TILES_IN_X_LSB_SHIFT)
#pragma push_macro("SST_VIDEO_TILES_IN_X_LSB_SHIFT")
#undef SST_VIDEO_TILES_IN_X_LSB_SHIFT
#define SST_VIDEO_TILES_IN_X_LSB_SHIFT     30
#pragma push_macro("SST_VIDEO_TILES_IN_X_MSB")
#undef SST_VIDEO_TILES_IN_X_MSB
#define SST_VIDEO_TILES_IN_X_MSB           (1u<<SST_VIDEO_TILES_IN_X_MSB_SHIFT)
#pragma push_macro("SST_VIDEO_TILES_IN_X_MSB_SHIFT")
#undef SST_VIDEO_TILES_IN_X_MSB_SHIFT
#define SST_VIDEO_TILES_IN_X_MSB_SHIFT     24
#pragma push_macro("SST_VIDEO_TILES_MASK")
#undef SST_VIDEO_TILES_MASK
#define SST_VIDEO_TILES_MASK               0x010000F0
#pragma push_macro("SST_VIDEO_VBACKPORCH_SHIFT")
#undef SST_VIDEO_VBACKPORCH_SHIFT
#define SST_VIDEO_VBACKPORCH_SHIFT         16
#pragma push_macro("SST_VIDEO_VCLK_2X_INPUT_DEL")
#undef SST_VIDEO_VCLK_2X_INPUT_DEL
#define SST_VIDEO_VCLK_2X_INPUT_DEL     (0x3u<<SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT)
#pragma push_macro("SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT")
#undef SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT
#define SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT 18
#pragma push_macro("SST_VIDEO_VCLK_2X_OUTPUT_DEL")
#undef SST_VIDEO_VCLK_2X_OUTPUT_DEL
#define SST_VIDEO_VCLK_2X_OUTPUT_DEL     (0x3u<<SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT)
#pragma push_macro("SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT")
#undef SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT
#define SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT 27
#pragma push_macro("SST_VIDEO_VCLK_DEL")
#undef SST_VIDEO_VCLK_DEL
#define SST_VIDEO_VCLK_DEL               (0x3u<<SST_VIDEO_VCLK_DEL_SHIFT)
#pragma push_macro("SST_VIDEO_VCLK_DEL_SHIFT")
#undef SST_VIDEO_VCLK_DEL_SHIFT
#define SST_VIDEO_VCLK_DEL_SHIFT        29
#pragma push_macro("SST_VIDEO_VCLK_DIV2")
#undef SST_VIDEO_VCLK_DIV2
#define SST_VIDEO_VCLK_DIV2              (0x1u<<SST_VIDEO_VCLK_SEL_SHIFT)
#pragma push_macro("SST_VIDEO_VCLK_SEL_SHIFT")
#undef SST_VIDEO_VCLK_SEL_SHIFT
#define SST_VIDEO_VCLK_SEL_SHIFT        20
#pragma push_macro("SST_VIDEO_VCLK_SEL")
#undef SST_VIDEO_VCLK_SEL
#define SST_VIDEO_VCLK_SEL               (0x3u<<SST_VIDEO_VCLK_SEL_SHIFT)
#pragma push_macro("SST_VIDEO_VID_CLK_2X")
#undef SST_VIDEO_VID_CLK_2X
#define SST_VIDEO_VID_CLK_2X            0x0
#pragma push_macro("SST_VIDEO_VID_CLK_SLAVE")
#undef SST_VIDEO_VID_CLK_SLAVE
#define SST_VIDEO_VID_CLK_SLAVE         BIT(17)
#pragma push_macro("SST_VIDEO_VSYNC_OFF_SHIFT")
#undef SST_VIDEO_VSYNC_OFF_SHIFT
#define SST_VIDEO_VSYNC_OFF_SHIFT          16
#pragma push_macro("SST_VIDEO_VSYNC_ON_SHIFT")
#undef SST_VIDEO_VSYNC_ON_SHIFT
#define SST_VIDEO_VSYNC_ON_SHIFT           0
#pragma push_macro("SST_VIDEO_XDIM_SHIFT")
#undef SST_VIDEO_XDIM_SHIFT
#define SST_VIDEO_XDIM_SHIFT               0
#pragma push_macro("SST_VIDEO_YDIM_SHIFT")
#undef SST_VIDEO_YDIM_SHIFT
#define SST_VIDEO_YDIM_SHIFT               16
#pragma push_macro("SST_VID_CLK_2X_OUT_OE_EN")
#undef SST_VID_CLK_2X_OUT_OE_EN
#define SST_VID_CLK_2X_OUT_OE_EN           BIT(12)
#pragma push_macro("SST_VID_CLK_DAC_DATA16_SEL")
#undef SST_VID_CLK_DAC_DATA16_SEL
#define SST_VID_CLK_DAC_DATA16_SEL         BIT(13)
#pragma push_macro("SST_VRETRACE")
#undef SST_VRETRACE
#define SST_VRETRACE            BIT(6)
#pragma push_macro("SST_XY_FRACBITS")
#undef SST_XY_FRACBITS
#define SST_XY_FRACBITS  4
#pragma push_macro("SST_XY_INTBITS")
#undef SST_XY_INTBITS
#define SST_XY_INTBITS  12
#pragma push_macro("SST_YORIGIN_TOP")
#undef SST_YORIGIN_TOP
#define SST_YORIGIN_TOP                  (0x3FFu<<SST_YORIGIN_TOP_SHIFT)
#pragma push_macro("SST_YORIGIN_TOP_SHIFT")
#undef SST_YORIGIN_TOP_SHIFT
#define SST_YORIGIN_TOP_SHIFT           22
#pragma push_macro("SST_ZAWRMASK")
#undef SST_ZAWRMASK
#define SST_ZAWRMASK            BIT(10)
#pragma push_macro("XY_ONE")
#undef XY_ONE
#define XY_ONE (1u<<SST_XY_FRACBITS)
#pragma push_macro("kDefaultVoodoo2Gamma")
#undef kDefaultVoodoo2Gamma
#define kDefaultVoodoo2Gamma 1.3
static const struct voodoo_init_timing vinit_cvg_timing_1024X768_60 = {
    .hSyncOn = 136,
    .hSyncOff = 1208,
    .vSyncOn = 6,
    .vSyncOff = 800,
    .hBackPorch = 160,
    .vBackPorch = 29,
    .xDimension = 1024,
    .yDimension = 768,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 384,
    .tilesInX = 32,
    .vFifoThreshold = 16,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXFALSE,
    .clkFreq16bpp = 65.0F,
    .clkFreq24bpp = 130.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_1024X768_75 = {
    .hSyncOn = 96,
    .hSyncOff = 1216,
    .vSyncOn = 3,
    .vSyncOff = 797,
    .hBackPorch = 176,
    .vBackPorch = 28,
    .xDimension = 1024,
    .yDimension = 768,
    .refreshRate = 75,
    .miscCtrl = 0,
    .memOffset = 384,
    .tilesInX = 32,
    .vFifoThreshold = 16,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXFALSE,
    .clkFreq16bpp = 78.75F,
    .clkFreq24bpp = 78.75F,
};
static const struct voodoo_init_timing vinit_cvg_timing_1024X768_85 = {
    .hSyncOn = 96,
    .hSyncOff = 1280,
    .vSyncOn = 3,
    .vSyncOff = 805,
    .hBackPorch = 208,
    .vBackPorch = 36,
    .xDimension = 1024,
    .yDimension = 768,
    .refreshRate = 85,
    .miscCtrl = 0,
    .memOffset = 384,
    .tilesInX = 32,
    .vFifoThreshold = 16,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXFALSE,
    .clkFreq16bpp = 94.5F,
    .clkFreq24bpp = 94.5F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X256_60 = {
    .hSyncOn = 41,
    .hSyncOff = 626,
    .vSyncOn = 4,
    .vSyncOff = 286,
    .hBackPorch = 65,
    .vBackPorch = 24,
    .xDimension = 512,
    .yDimension = 256,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 64,
    .tilesInX = 16,
    .vFifoThreshold = 25,
    .video16BPPIsOK = FXFALSE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 23.334F,
    .clkFreq24bpp = 23.334F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_120 = {
    .hSyncOn = 25,
    .hSyncOff = 650,
    .vSyncOn = 3,
    .vSyncOff = 409,
    .hBackPorch = 110,
    .vBackPorch = 25,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 120,
    .miscCtrl = 0,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 25,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 33.5F,
    .clkFreq24bpp = 67.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_60 = {
    .hSyncOn = 55,
    .hSyncOff = 615,
    .vSyncOn = 3,
    .vSyncOff = 792,
    .hBackPorch = 78,
    .vBackPorch = 23,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 60,
    .miscCtrl = 0x2,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 32.054F,
    .clkFreq24bpp = 64.108F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_72 = {
    .hSyncOn = 51,
    .hSyncOff = 591,
    .vSyncOn = 3,
    .vSyncOff = 430,
    .hBackPorch = 55,
    .vBackPorch = 25,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 72,
    .miscCtrl = 0,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 20.093F,
    .clkFreq24bpp = 40.186F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_75 = {
    .hSyncOn = 55,
    .hSyncOff = 631,
    .vSyncOn = 3,
    .vSyncOff = 799,
    .hBackPorch = 86,
    .vBackPorch = 30,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 75,
    .miscCtrl = 0x2,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 41.383F,
    .clkFreq24bpp = 82.766F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_75_NOSCANDOUBLE = {
    .hSyncOn = 47,
    .hSyncOff = 591,
    .vSyncOn = 3,
    .vSyncOff = 399,
    .hBackPorch = 62,
    .vBackPorch = 14,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 75,
    .miscCtrl = 0,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 19.296F,
    .clkFreq24bpp = 38.592F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_85 = {
    .hSyncOn = 55,
    .hSyncOff = 631,
    .vSyncOn = 3,
    .vSyncOff = 804,
    .hBackPorch = 86,
    .vBackPorch = 35,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 85,
    .miscCtrl = 0x2,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 47.193F,
    .clkFreq24bpp = 94.386F,
};
static const struct voodoo_init_timing vinit_cvg_timing_512X384_85_NOSCANDOUBLE = {
    .hSyncOn = 55,
    .hSyncOff = 599,
    .vSyncOn = 3,
    .vSyncOff = 401,
    .hBackPorch = 70,
    .vBackPorch = 16,
    .xDimension = 512,
    .yDimension = 384,
    .refreshRate = 85,
    .miscCtrl = 0,
    .memOffset = 96,
    .tilesInX = 16,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 22.527F,
    .clkFreq24bpp = 45.054F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X400_120 = {
    .hSyncOn = 67,
    .hSyncOff = 798,
    .vSyncOn = 3,
    .vSyncOff = 424,
    .hBackPorch = 94,
    .vBackPorch = 16,
    .xDimension = 640,
    .yDimension = 400,
    .refreshRate = 120,
    .miscCtrl = 0,
    .memOffset = 130,
    .tilesInX = 20,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 44.47F,
    .clkFreq24bpp = 88.94F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X400_70 = {
    .hSyncOn = 96,
    .hSyncOff = 704,
    .vSyncOn = 2,
    .vSyncOff = 447,
    .hBackPorch = 48,
    .vBackPorch = 35,
    .xDimension = 640,
    .yDimension = 400,
    .refreshRate = 70,
    .miscCtrl = 0,
    .memOffset = 130,
    .tilesInX = 20,
    .vFifoThreshold = 25,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 25.175F,
    .clkFreq24bpp = 50.350F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X400_75 = {
    .hSyncOn = 99,
    .hSyncOff = 733,
    .vSyncOn = 3,
    .vSyncOff = 429,
    .hBackPorch = 52,
    .vBackPorch = 25,
    .xDimension = 640,
    .yDimension = 400,
    .refreshRate = 75,
    .miscCtrl = 0,
    .memOffset = 130,
    .tilesInX = 20,
    .vFifoThreshold = 25,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 27.0F,
    .clkFreq24bpp = 54.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X400_85 = {
    .hSyncOn = 63,
    .hSyncOff = 767,
    .vSyncOn = 3,
    .vSyncOff = 442,
    .hBackPorch = 94,
    .vBackPorch = 41,
    .xDimension = 640,
    .yDimension = 400,
    .refreshRate = 85,
    .miscCtrl = 0,
    .memOffset = 130,
    .tilesInX = 20,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 31.5F,
    .clkFreq24bpp = 63.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X480_120 = {
    .hSyncOn = 45,
    .hSyncOff = 785,
    .vSyncOn = 3,
    .vSyncOff = 506,
    .hBackPorch = 100,
    .vBackPorch = 18,
    .xDimension = 640,
    .yDimension = 480,
    .refreshRate = 120,
    .miscCtrl = 0,
    .memOffset = 150,
    .tilesInX = 20,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 50.82F,
    .clkFreq24bpp = 101.64F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X480_60 = {
    .hSyncOn = 96,
    .hSyncOff = 704,
    .vSyncOn = 2,
    .vSyncOff = 523,
    .hBackPorch = 38,
    .vBackPorch = 25,
    .xDimension = 640,
    .yDimension = 480,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 150,
    .tilesInX = 20,
    .vFifoThreshold = 25,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 25.175F,
    .clkFreq24bpp = 50.350F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X480_75 = {
    .hSyncOn = 63,
    .hSyncOff = 775,
    .vSyncOn = 3,
    .vSyncOff = 497,
    .hBackPorch = 118,
    .vBackPorch = 16,
    .xDimension = 640,
    .yDimension = 480,
    .refreshRate = 75,
    .miscCtrl = 0,
    .memOffset = 150,
    .tilesInX = 20,
    .vFifoThreshold = 25,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 31.5F,
    .clkFreq24bpp = 63.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X480_85 = {
    .hSyncOn = 55,
    .hSyncOff = 776,
    .vSyncOn = 3,
    .vSyncOff = 506,
    .hBackPorch = 78,
    .vBackPorch = 25,
    .xDimension = 640,
    .yDimension = 480,
    .refreshRate = 85,
    .miscCtrl = 0,
    .memOffset = 150,
    .tilesInX = 20,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 36.0F,
    .clkFreq24bpp = 72.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X960LD_60 = {
    .hSyncOn = 45,
    .hSyncOff = 785,
    .vSyncOn = 3,
    .vSyncOff = 1044,
    .hBackPorch = 100,
    .vBackPorch = 18,
    .xDimension = 640,
    .yDimension = 502,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 160,
    .tilesInX = 20,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 50.82F,
    .clkFreq24bpp = 101.64F,
};
static const struct voodoo_init_timing vinit_cvg_timing_640X960_60 = {
    .hSyncOn = 45,
    .hSyncOff = 785,
    .vSyncOn = 3,
    .vSyncOff = 1044,
    .hBackPorch = 100,
    .vBackPorch = 18,
    .xDimension = 640,
    .yDimension = 1004,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 320,
    .tilesInX = 20,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 50.82F,
    .clkFreq24bpp = 101.64F,
};
static const struct voodoo_init_timing vinit_cvg_timing_800X1200LD_45 = {
    .hSyncOn = 63,
    .hSyncOff = 983,
    .vSyncOn = 3,
    .vSyncOff = 1242,
    .hBackPorch = 150,
    .vBackPorch = 27,
    .xDimension = 800,
    .yDimension = 608,
    .refreshRate = 42,
    .miscCtrl = 0,
    .memOffset = 247,
    .tilesInX = 26,
    .vFifoThreshold = 19,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 56.25F,
    .clkFreq24bpp = 112.5F,
};
static const struct voodoo_init_timing vinit_cvg_timing_800X600_120 = {
    .hSyncOn = 87,
    .hSyncOff = 999,
    .vSyncOn = 3,
    .vSyncOff = 640,
    .hBackPorch = 142,
    .vBackPorch = 39,
    .xDimension = 800,
    .yDimension = 600,
    .refreshRate = 120,
    .miscCtrl = 0,
    .memOffset = 247,
    .tilesInX = 26,
    .vFifoThreshold = 17,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXFALSE,
    .clkFreq16bpp = 83.950F,
    .clkFreq24bpp = 83.950F,
};
static const struct voodoo_init_timing vinit_cvg_timing_800X600_60 = {
    .hSyncOn = 127,
    .hSyncOff = 927,
    .vSyncOn = 4,
    .vSyncOff = 624,
    .hBackPorch = 86,
    .vBackPorch = 23,
    .xDimension = 800,
    .yDimension = 600,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 247,
    .tilesInX = 26,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 40.0F,
    .clkFreq24bpp = 80.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_800X600_75 = {
    .hSyncOn = 79,
    .hSyncOff = 975,
    .vSyncOn = 3,
    .vSyncOff = 622,
    .hBackPorch = 158,
    .vBackPorch = 21,
    .xDimension = 800,
    .yDimension = 600,
    .refreshRate = 75,
    .miscCtrl = 0,
    .memOffset = 247,
    .tilesInX = 26,
    .vFifoThreshold = 21,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 49.5F,
    .clkFreq24bpp = 99.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_800X600_85 = {
    .hSyncOn = 63,
    .hSyncOff = 983,
    .vSyncOn = 3,
    .vSyncOff = 628,
    .hBackPorch = 150,
    .vBackPorch = 27,
    .xDimension = 800,
    .yDimension = 600,
    .refreshRate = 85,
    .miscCtrl = 0,
    .memOffset = 247,
    .tilesInX = 26,
    .vFifoThreshold = 19,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 56.25F,
    .clkFreq24bpp = 112.5F,
};
static const struct voodoo_init_timing vinit_cvg_timing_800X630_60 = {
    .hSyncOn = 127,
    .hSyncOff = 927,
    .vSyncOn = 4,
    .vSyncOff = 656,
    .hBackPorch = 86,
    .vBackPorch = 23,
    .xDimension = 800,
    .yDimension = 630,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 260,
    .tilesInX = 26,
    .vFifoThreshold = 23,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 40.0F,
    .clkFreq24bpp = 80.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_856X480_60 = {
    .hSyncOn = 136,
    .hSyncOff = 1008,
    .vSyncOn = 2,
    .vSyncOff = 523,
    .hBackPorch = 100,
    .vBackPorch = 23,
    .xDimension = 856,
    .yDimension = 480,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 210,
    .tilesInX = 28,
    .vFifoThreshold = 16,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 36.0F,
    .clkFreq24bpp = 72.0F,
};
static const struct voodoo_init_timing vinit_cvg_timing_960X720_60 = {
    .hSyncOn = 103,
    .hSyncOff = 1151,
    .vSyncOn = 3,
    .vSyncOff = 743,
    .hBackPorch = 142,
    .vBackPorch = 22,
    .xDimension = 960,
    .yDimension = 720,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 345,
    .tilesInX = 30,
    .vFifoThreshold = 19,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 56.219F,
    .clkFreq24bpp = 112.437F,
};
static const struct voodoo_init_timing vinit_cvg_timing_960X720_75 = {
    .hSyncOn = 103,
    .hSyncOff = 1183,
    .vSyncOn = 3,
    .vSyncOff = 749,
    .hBackPorch = 158,
    .vBackPorch = 28,
    .xDimension = 960,
    .yDimension = 720,
    .refreshRate = 75,
    .miscCtrl = 0,
    .memOffset = 345,
    .tilesInX = 30,
    .vFifoThreshold = 19,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXFALSE,
    .clkFreq16bpp = 72.643F,
    .clkFreq24bpp = 72.643F,
};
static const struct voodoo_init_timing vinit_cvg_timing_960X720_85 = {
    .hSyncOn = 103,
    .hSyncOff = 1199,
    .vSyncOn = 3,
    .vSyncOff = 753,
    .hBackPorch = 166,
    .vBackPorch = 32,
    .xDimension = 960,
    .yDimension = 720,
    .refreshRate = 85,
    .miscCtrl = 0,
    .memOffset = 345,
    .tilesInX = 30,
    .vFifoThreshold = 19,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXFALSE,
    .clkFreq16bpp = 83.795F,
    .clkFreq24bpp = 83.795F,
};
static const struct voodoo_init_timing vinit_cvg_timing_960X742_60 = {
    .hSyncOn = 103,
    .hSyncOff = 1151,
    .vSyncOn = 3,
    .vSyncOff = 765,
    .hBackPorch = 142,
    .vBackPorch = 22,
    .xDimension = 960,
    .yDimension = 742,
    .refreshRate = 60,
    .miscCtrl = 0,
    .memOffset = 360,
    .tilesInX = 30,
    .vFifoThreshold = 19,
    .video16BPPIsOK = FXTRUE,
    .video24BPPIsOK = FXTRUE,
    .clkFreq16bpp = 56.219F,
    .clkFreq24bpp = 112.437F,
};
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitRegisters(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitShutdown(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCalcGrxClk(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGrxClk(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitComputeClkParams(struct voodoo_init *u, float freq, struct voodoo_init_clock* clkTiming);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitComputeClkParamsATT(struct voodoo_init *u, float freq, struct voodoo_init_clock
    *clkTiming);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitComputeClkParamsTI(struct voodoo_init *u, float freq, struct voodoo_init_clock
    *clkTiming);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_readAndSum4x4(struct voodoo_init *u, void *sstbase, FxU32 x, FxU32 y,
		FxU32 *r_sum, FxU32 *g_sum, FxU32 *b_sum);
static __attribute__((unused, noinline)) void
vinit_cvg_drawTriangle(struct voodoo_init *u, void *sstbase, int x, int y, int tSize);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_initSumTables(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_unDither(struct voodoo_init *u, FxU32 r_sum, FxU32 g_sum, FxU32 b_sum, FxU32 *result);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_getTmuConfigData(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sense(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
		   FxU32 mem, FxU32 init);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetTmuMemory(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
	FxU32 *TmuMemorySize);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetTmuInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) int vinit_cvg_fbiMemSize(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetFbiInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitFillDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdle(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitIdleLoop(struct voodoo_init *u, void *sstbase, FxBool issueNOP);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdleFBI(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdleFBINoNOP(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitReturnStatus(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitClearSwapPending(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVgaPassCtrl(struct voodoo_init *u, void *sstbase, FxU32 enable);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitResetTmus(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdleNoNOP(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitPciFifoIdleLoop(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitResetFbi(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitIdleWithTimeoutLoop(struct voodoo_init *u, void *sstbase, FxBool issueNOP, FxU32 timeout);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitIdleFBIWithTimeout(struct voodoo_init *u, void *sstbase, FxBool issueNop, FxU32 timeout);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCmdFifo(struct voodoo_init *u, void *sstbase, FxBool enable,
  unsigned long *virtAddrStart, FxU32 *memAddrStart, FxU32 *size, FxSet32Proc set32Proc);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCmdFifoDirect(struct voodoo_init *u, void *sstbase, FxU32 which,
  FxU32 start, FxU32 size, FxBool directExec, FxBool disableHoles,
  FxSet32Proc set32Proc);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbLock(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbLockDirect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbUnlock(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbUnlockDirect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitMeasureSiProcess(struct voodoo_init *u, void *sstbase, FxU32 which);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCalcTClkDelay(struct voodoo_init *u, void *sstbase,
   FxU32 tmuNumber, FxU32 tClkDelay);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitCheckTmuMemConst(struct voodoo_init *u, void *sstbase, FxU32 tmuNumber,
   FxU32 dataExpect32);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitDrawRectUsingTris(struct voodoo_init *u, void *sstbase, FxU32 x, FxU32 y, FxU32 tSize);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitSetResolution(struct voodoo_init *u, void *sstbase,
                                               struct voodoo_init_timing *sstVideoRez,
                                               FxU32 Banked);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetVidMode(struct voodoo_init *u, void *sstbase, FxU32 video16BPP);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetVidClk(struct voodoo_init *u, void *sstbase, float vidClkFreq);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetGrxClk(struct voodoo_init *u, void *sstbase,
                                             struct voodoo_init_clock *sstGrxClk);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideo(struct voodoo_init *u, void *sstbase,
  int32_t screenResolution, int32_t screenRefresh,
  void *placeHolder);
static __attribute__((unused, noinline)) struct voodoo_init_timing* vinit_cvg_sst1InitFindVideoTimingStruct(struct voodoo_init *u, int32_t screenResolution,
                              int32_t screenRefresh);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoShutdown(struct voodoo_init *u, void *sstbase,
                                                 FxBool switchPassThruToVGA);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetClkDelays(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitMonitorDetect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitAllocBuffersDirect(struct voodoo_init *u, void *sstbase, FxU32 nColorBuffs, FxU32 nAuxBuffs);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitAllocBuffers(struct voodoo_init *u, void *sstbase, FxU32 nColorBuffs, FxU32 nAuxBuffs);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoBuffers(struct voodoo_init *u, void *sstbase,
  int32_t screenResolution, int32_t screenRefresh,
  FxU32 nColorBuffs, FxU32 nAuxBuffs, struct voodoo_init_timing *altVideoTiming,
  FxBool switchPassThru);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoBorder(struct voodoo_init *u, void *sstbase,
                                               FxU32 mask,
                                               FxU32 color);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitConvertRefreshRate(struct voodoo_init *u,  FxU32 refreshRate );
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries, FxU32 *r, FxU32 *g, FxU32 *b);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGamma(struct voodoo_init *u, void *sstbase, double gamma);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGammaRGB(struct voodoo_init *u, void *sstbase,
                                            double gammaR,
                                            double gammaG,
                                            double gammaB);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitSliDetect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSli(struct voodoo_init *u, void *sstbase0, void *sstbase1);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitShutdownSli(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitSliPaired(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitComputeClkParamsATT_Int(struct voodoo_init *u, FFLOAT dwFreq, struct voodoo_init_clock *clkTiming);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1SetGrxClk_Canopus(struct voodoo_init *u, void *sstbase, FFLOAT grxclk);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitRegisters(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 n, tf_fifo_thresh;
    FxU32 ft_clkdel, tf0_clkdel, tf1_clkdel, tf2_clkdel;
    struct voodoo_init_clock sstGrxClk = {0};

    const char *envp;
    int i;

    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(vinit_getenv(u, ("SSTV2_IGNORE_INIT_REGISTERS"))) {
        INIT_PRINTF(("WARNING: Ignoring sst1InitRegisters()...\n"));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        return(FXTRUE);
    }

    if(vinit_getenv(u, ("SSTV2_TEXMAP_DISABLE")))
       INIT_PRINTF(("sst1InitRegisters() WARNING: Disabling texture mapping\n"));

#if !DIRECTX
    // Open PCI library (necessary for multiple calls to init routines, after
    // PCI library is closed by pciClose() call in sst1InitShutdown()
    /* PCI authority is already held by the owner. */
#endif

    // Enable writes to the FBIINIT registers
    // Do not allow writes into the pci fifo until everything is reset
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, SST_INITWR_EN);

    // Reset Snoop registers to default values
    vinit_config_write(u, SST1_PCI_BUS_SNOOP0, SST_PCI_BUS_SNOOP_DEFAULT);
    vinit_config_write(u, SST1_PCI_BUS_SNOOP1, SST_PCI_BUS_SNOOP_DEFAULT);
    vinit_cvg_sst1InitReturnStatus(u, sstbase); // Stall - can't call IdleFbi because
    vinit_cvg_sst1InitReturnStatus(u, sstbase); // FBI could be hung at this stage
    vinit_cvg_sst1InitReturnStatus(u, sstbase);

    // Adjust Trex-to-Fbi FIFO
    envp = vinit_getenv(u, ("SSTV2_TF_FIFO_THRESH"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) )
        tf_fifo_thresh = i;
    else
        tf_fifo_thresh = 0x8;
    INIT_PRINTF(("sst1InitRegisters(): Setting TREX-to-FBI FIFO THRESHOLD to 0x%x...\n",
        tf_fifo_thresh));

    envp = vinit_getenv(u, ("SSTV2_PFT_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) )
        ft_clkdel = i;
    else
        ft_clkdel = 0x8; // Okay for 16 MHz startup...
    INIT_PRINTF(("sst1InitRegisters(): Setting PRELIM FT-CLK delay to 0x%x...\n", ft_clkdel));

    // SST_FBIINIT3_DEFAULT is set to disable texture mapping, so if
    // TMUs are hung, it will not affect FBI
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3),
       (SST_FBIINIT3_DEFAULT & ~(SST_FT_CLK_DEL_ADJ | SST_TF_FIFO_THRESH)) |
       (ft_clkdel << SST_FT_CLK_DEL_ADJ_SHIFT) |
       (tf_fifo_thresh << SST_TF_FIFO_THRESH_SHIFT));

    // Wait for Fbi-to-Trex clock delay value to propogate
    vinit_cvg_sst1InitReturnStatus(u, sstbase); // Stall - can't call IdleFbi because
    vinit_cvg_sst1InitReturnStatus(u, sstbase); // FBI could be hung at this stage
    vinit_cvg_sst1InitReturnStatus(u, sstbase);

    // Reset graphics and video units
    // Must reset video unit before graphics unit, otherwise video unit could
    // potentially hang waiting for the graphics unit to respond
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);

    // Don't wait for idle because graphics could be hung...
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0),
      vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | (SST_GRX_RESET | SST_PCI_FIFO_RESET));

    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Unreset PCI FIFO...
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_RESET);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Unreset graphics subsystem
    // THIS MUST BE PRESENT OTHERWISE THE PCI FIFO WILL NEVER DRAIN!
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Reset all FBI and TREX Init registers
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), SST_FBIINIT0_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), SST_FBIINIT1_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), SST_FBIINIT2_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3),
       (SST_FBIINIT3_DEFAULT & ~(SST_FT_CLK_DEL_ADJ | SST_TF_FIFO_THRESH)) |
       (ft_clkdel << SST_FT_CLK_DEL_ADJ_SHIFT) |
       (tf_fifo_thresh << SST_TF_FIFO_THRESH_SHIFT));
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), SST_FBIINIT4_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), SST_FBIINIT5_DEFAULT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit6), SST_FBIINIT6_DEFAULT);
    u->b->fbi_init6 = SST_FBIINIT6_DEFAULT;
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit7), SST_FBIINIT7_DEFAULT);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);  // Wait until init regs are reset

    // Enable writes to the FBIINIT registers and allow pushes onto PCI FIFO
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, (SST_INITWR_EN | SST_PCI_FIFOWR_EN));

    // Determine DAC Type
    if((!dac_detect(u->b)) == FXFALSE) {
        INIT_PRINTF(("sst1InitRegisters(): Could not detect DAC...\n"));
        return(FXFALSE);
    }

    // set TREX0 init values
    envp = vinit_getenv(u, ("SSTV2_TREX0INIT0"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX0INIT0 environment variable\n"));
        u->b->tmu_init0[0] = i;
    } else
        u->b->tmu_init0[0] = SST_TREX0INIT0_DEFAULT;

    INIT_PRINTF(("sst1InitRegisters(): Storing TREX0INIT0=0x%x\n",
        u->b->tmu_init0[0]));
    envp = vinit_getenv(u, ("SSTV2_TREX0INIT1"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX0INIT1 environment variable\n"));
        u->b->tmu_init1[0] = i;
    } else
        u->b->tmu_init1[0] = SST_TREX0INIT1_DEFAULT;

    envp = vinit_getenv(u, ("SSTV2_PTF0_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &tf0_clkdel) == 1)) {
        u->b->tmu_init1[0] = (u->b->tmu_init1[0] &
            ~SST_TEX_TF_CLK_DEL_ADJ) |
            (tf0_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    }
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX0INIT1=0x%x\n",
        u->b->tmu_init1[0]));

    // set TREX1 init values
    envp = vinit_getenv(u, ("SSTV2_TREX1INIT0"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX1INIT0 environment variable\n"));
        u->b->tmu_init0[1] = i;
    } else
        u->b->tmu_init0[1] = SST_TREX1INIT0_DEFAULT;
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX1INIT0=0x%x\n",
        u->b->tmu_init0[1]));
    envp = vinit_getenv(u, ("SSTV2_TREX1INIT1"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX1INIT1 environment variable\n"));
        u->b->tmu_init1[1] = i;
    } else
        u->b->tmu_init1[1] = SST_TREX1INIT1_DEFAULT;
    envp = vinit_getenv(u, ("SSTV2_PTF1_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &tf1_clkdel) == 1) ) {
        u->b->tmu_init1[1] = (u->b->tmu_init1[1] &
            ~SST_TEX_TF_CLK_DEL_ADJ) |
            (tf1_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    }
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX1INIT1=0x%x\n",
        u->b->tmu_init1[1]));

    // set TREX2 init values
    envp = vinit_getenv(u, ("SSTV2_TREX2INIT0"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX2INIT0 environment variable\n"));
        u->b->tmu_init0[2] = i;
    } else
        u->b->tmu_init0[2] = SST_TREX2INIT0_DEFAULT;
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX2INIT0=0x%x\n",
        u->b->tmu_init0[2]));
    envp = vinit_getenv(u, ("SSTV2_TREX2INIT1"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        INIT_PRINTF(("sst1InitRegisters(): Using SST_TREX2INIT1 environment variable\n"));
        u->b->tmu_init1[2] = i;
    } else
        u->b->tmu_init1[2] = SST_TREX2INIT1_DEFAULT;
    envp = vinit_getenv(u, ("SSTV2_PTF2_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &tf2_clkdel) == 1) ) {
        u->b->tmu_init1[2] = (u->b->tmu_init1[2] &
            ~SST_TEX_TF_CLK_DEL_ADJ) |
            (tf2_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    }
    INIT_PRINTF(("sst1InitRegisters(): Storing TREX2INIT1=0x%x\n",
        u->b->tmu_init1[2]));

    // Set clock at 16 MHz to properly transmit TREX configuration registers
    // Note that setting the clock will automatically reset the TMUs...
    // sst1InitResetTmus() also will de-assert TEXMAP_DISABLE in fbiInit3
    // unless SSTV2_TEXMAP_DISABLE is set
    if(!vinit_cvg_sst1InitComputeClkParams(u, 16.0f, &sstGrxClk))
      return(FXFALSE);
    if(!vinit_cvg_sst1InitSetGrxClk(u, sstbase, &sstGrxClk))
      return(FXFALSE);
    u->b->grx_done = 0;

    // Set PCI wait-states
    if(vinit_getenv(u, ("SSTV2_SLOWPCIWR"))) {
        INIT_PRINTF(("sst1InitRegisters(): Setting up SLOW PCI Writes...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_PCI_WRWS_1);
    } else
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_PCI_WRWS_1);

    if(vinit_getenv(u, ("SSTV2_FASTPCIRD"))) {
        INIT_PRINTF(("sst1InitRegisters(): Setting up FAST PCI Reads...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) & ~SST_PCI_RDWS_2);
    }
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Enable Linear frame buffer reads
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_LFB_READ_EN);

    // Swapbuffer algorithm is based on VSync initially
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_SWAP_ALGORITHM) |
      SST_SWAP_VSYNC);

    // Enable LFB read-aheads
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) | SST_EN_LFB_RDAHEAD);

    // Enable triangle alternate register mapping
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) | SST_ALT_REGMAPPING);

    // Enable Endian Byte Swapping
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_EN_ENDIAN_SWAPPING);

    // Setup DRAM Refresh
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_DRAM_REFRESH_CNTR) |
        SST_DRAM_REFRESH_16MS);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) | SST_EN_DRAM_REFRESH);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    {
       // Setup memory timings...
       FxU32 fbiInit1 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1));
       FxU32 fbiInit2 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) |
          SST_EN_DRAM_RD_AHEAD_FIFO | SST_EN_FAST_RD_AHEAD_WR;

       if(vinit_getenv(u, ("SSTV2_SLOWMEM_WTR"))) {
          INIT_PRINTF(("sst1InitRegisters(): Running slow write-to-read memory timing...\n"));
          fbiInit1 |= SST_DISEN_RD_AHEAD_WR_RD;
       }
       if(vinit_getenv(u, ("SSTV2_SLOWMEM_RTW"))) {
          INIT_PRINTF(("sst1InitRegisters(): Running slow read-to-write memory timing...\n"));
          fbiInit2 &= ~SST_EN_FAST_RD_AHEAD_WR;
       }
       if(vinit_getenv(u, ("SSTV2_FASTMEM_RAS_READS"))) {
          INIT_PRINTF(("sst1InitRegisters(): Enabling fast RAS read memory timing...\n"));
          fbiInit2 |= SST_EN_FAST_RAS_READ;
       }
       vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), fbiInit1);
       vinit_cvg_sst1InitReturnStatus(u, sstbase);
       vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), fbiInit2);
       vinit_cvg_sst1InitReturnStatus(u, sstbase);
    }

    // Return all other registers to their power-on state
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_cvg_sst1InitSetResolution(u, sstbase, vinit_timing(u, &vinit_cvg_timing_640X480_60), 0);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Get DRAMs up and running (refresh is already enabled)...
    vinit_write(u, sstbase, VINIT_OFFSET(c1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(zaColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(clipLeftRight), 100); // draw into 50x50 area
    vinit_write(u, sstbase, VINIT_OFFSET(clipBottomTop), 100);
    vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_RGBWRMASK | SST_ZAWRMASK);
    vinit_write(u, sstbase, VINIT_OFFSET(fastfillCMD), 0x0);   // Frontbuffer & Z/A
    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x1); // Clear fbistat registers after clearing screen
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    vinit_cvg_sst1InitRenderingRegisters(u, sstbase);
    u->b->tmu_revision = 0xdead; // Force sst1InitFillDeviceInfo()
    if(vinit_cvg_sst1InitFillDeviceInfo(u, sstbase, u->b) == FXFALSE) {
        INIT_PRINTF(("sst1InitRegisters(): ERROR filling DeviceInfo...\n"));

        return(FXFALSE);
    }

    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_cvg_sst1InitRenderingRegisters(u, sstbase);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // LFB writes stored in memory FIFO?
    envp = vinit_getenv(u, ("SSTV2_MEMFIFO_LFB"));
    if(envp)
        n = vinit_atoi(u, envp);
    else
        n = 1;
    if(n) {
        INIT_PRINTF(("sst1InitRegisters(): LFB Writes go through memory FIFO...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_EN_LFB_MEMFIFO);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    }

    // Texture memory writes stored in memory FIFO?
    envp = vinit_getenv(u, ("SSTV2_MEMFIFO_TEX"));
    if(envp)
        n = vinit_atoi(u, envp);
    else
        n = 1;
    if(n) {
        INIT_PRINTF(("sst1InitRegisters(): TEXTURE Writes go through memory FIFO...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_EN_TEX_MEMFIFO);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    }

    vinit_write(u, sstbase, VINIT_OFFSET(vRetrace), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(backPorch), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(videoDimensions), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(hSync), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(vSync), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(videoFilterRgbThreshold), 0x0);

    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);  // Wait until init regs are reset

    // Update info structure for initEnable
    u->b->init_enable = vinit_config_read(u, SST1_PCI_INIT_ENABLE);

    INIT_PRINTF(("sst1InitRegisters(): exiting with status %d...\n", FXTRUE));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_cvg_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase)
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
    vinit_write(u, sstbase, VINIT_OFFSET(chromaRange), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(stipple), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(c1), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(sSetupMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sVx), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sVy), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sARGB), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sRed), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sGreen), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sBlue), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sAlpha), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sVz), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sOowfbi), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sOow0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sSow0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sTow0), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sOow1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sSow1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(sTow1), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x3);   // Clear fbistat and trianglesOut registers

    for(i=0;!u->b->fault && ( i<32); i++)
        vinit_write(u, sstbase, VINIT_OFFSET(fogTable) + sizeof(FxU32)*(i), 0x0);

    vinit_write(u, sstbase, VINIT_OFFSET(bltSrcBaseAddr), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltDstBaseAddr), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltXYstrides), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltSrcChromaRange), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltDstChromaRange), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltClipX), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltClipY), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltSrcXY), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltDstXY), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltSize), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltRop), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltColor), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(bltCommand), 0x0);

    // clear TMU registers
    vinit_write(u, sstbase, VINIT_OFFSET(textureMode), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tDetail), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr1), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr2), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr38), 0x0);

    for(i=0;!u->b->fault && ( i<12); i++)
        vinit_write(u, sstbase, VINIT_OFFSET(nccTable0) + sizeof(FxU32)*(i), 0x0);
    for(i=0;!u->b->fault && ( i<12); i++)
        vinit_write(u, sstbase, VINIT_OFFSET(nccTable1) + sizeof(FxU32)*(i), 0x0);
    vinit_cvg_sst1InitIdle(u, sstbase);

    vinit_write(u, sstbase, VINIT_OFFSET(tchromaKey), 0x0);
    vinit_write(u, sstbase, VINIT_OFFSET(tchromaRange), 0x0);

}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitShutdown(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    void *sstMaster = sstbase;
    void *sstSlave = u->slave;
    void *sstPtr;
    FxU32 n;
    FxU32 sliEnabled;
    struct voodoo_init_clock sstGrxClk = {0};

    if(!sstbase)
        return(FXFALSE);

    if(vinit_check(u, (FxU32 *) sstbase) == FXFALSE)
        return(FXFALSE);

    // sst1Initidle() routines must be properly executed...
    u->idle_enabled = 1;

    sliEnabled = (u->slave != (FxU32 *) NULL) ? 1 : 0;
    sstSlave = u->slave;

#if 0
    // If the command fifo is enabled, we can't issue a NOP first, so wait
    // until the PCI fifo is empty...
    vinit_cvg_sst1InitPciFifoIdleLoop(u, sstbase);
    if(u->slave)
       vinit_cvg_sst1InitPciFifoIdleLoop(u, u->slave);
#else
    vinit_cvg_sst1InitIdle(u, sstbase);
#endif

    // Disable the command fifo if enabled...
    if(u->b->cmdfifo ||
       (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit7)) & SST_EN_CMDFIFO))
       vinit_cvg_sst1InitCmdFifo(u, sstbase, FXFALSE, (void *) NULL, (void *) NULL,
        (void *) NULL, NULL);

    vinit_cvg_sst1InitIdle(u, sstbase);

    if(sliEnabled && !vinit_getenv(u, ("SSTV2_NOSHUTDOWN"))) {
        if(vinit_cvg_sst1InitShutdownSli(u, sstbase) == FXFALSE)
            return(FXFALSE);
    }

    if(vinit_getenv(u, ("SSTV2_NOSHUTDOWN"))) {
        INIT_PRINTF(("sst1InitShutdown(): Bypassing shutdown with SSTV2_NOSHUTDOWN\n"));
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

        // Reset video unit to guarantee no contentions on the memory bus
        // Blank DAC so VGA Passthru works properly
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit1),
          vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit1)) | (SST_VIDEO_RESET | SST_VIDEO_BLANK_EN));
        // Turn off dram refresh to guarantee no contentions on the
        // memory bus
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit2), vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit2)) & ~SST_EN_DRAM_REFRESH);

        // Reset graphics subsystem
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit0),
          vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit0)) | (SST_GRX_RESET | SST_PCI_FIFO_RESET));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstPtr);
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit0), vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_RESET);

        vinit_cvg_sst1InitIdleFBINoNOP(u, sstPtr);
        vinit_write(u, sstPtr, VINIT_OFFSET(fbiInit0), vinit_read(u, sstPtr, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstPtr);

        // Turnaround VGA_PASS to allow VGA monitor
        vinit_cvg_sst1InitVgaPassCtrl(u, sstPtr, 1);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstPtr);

        // Set clock at 30 MHz to reduce power consumption...
        vinit_cvg_sst1InitComputeClkParams(u, (float) 30.0, &sstGrxClk);
        if(vinit_cvg_sst1InitSetGrxClk(u, sstPtr, &sstGrxClk) == FXFALSE)
          INIT_PRINTF(("sst1InitShutdown() WARNING: sst1InitSetGrxClk failed...Continuing...\n"));
        u->b->grx_done = 0;

#ifndef __linux__
        /* BAR authority is released by the owner after shutdown. */
#endif
        if((++n > 1) || !sliEnabled)
            break;
    }

    noshutdown: ;

    /* sst1InitIdle(sstbase);  */

#if !DIRECTX
    //
    // HACK alert.
    //
    // There's a pciClose(), but nobody calls it. This is needed by the
    // DOS DPMI services to close fxmemmap.vxd.
    //
    // Note that the call to pciClose must be after the shutdown sequence,
    // as the shutdown sequence uses PCI configuration reads/writes...
    //
    /* PCI authority is released by the owner after shutdown. */
#endif /* !DIRECTX */

    INIT_PRINTF(("sst1InitShutdown(): Returning with status %d...\n", FXTRUE));
#ifdef INIT_OUTPUT
    if ( sst1InitMsgFile != stdout )
        fclose(sst1InitMsgFile);
#endif

    // Make sure that the board info structures are
    // cleared next time sst1InitMapBoard() is called.
    u->b->sli_checked = false;

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCalcGrxClk(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 clkFreq;

    const char *e;

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    e = vinit_getenv(u, ("SSTV2_GRXCLK"));
    if(e) {
        INIT_PRINTF(("sst1InitCalcGrxClk(): Overriding default clk frequency with SST_GRXCLK\n"));
        clkFreq = vinit_atoi(u, e);
        if(clkFreq < 16)
            clkFreq = 16;
    } else {
        if(u->b->tmus == 1 &&
           u->b->fbi_mem_mb == 2 &&
           u->b->tmu_mem_mb[0] == 2)
              clkFreq = 83;
        else
           // clkFreq = 50 + (value of fb_data[63:58] latched during reset)
           clkFreq = 50 + ((vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) >> 2) & 0x3f);
    }
    u->b->grx_mhz = clkFreq;
    u->b->tmu_grx_mhz = clkFreq;
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGrxClk(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    struct voodoo_init_clock sstGrxClk = {0};

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);
    if(u->b->grx_done)
        return(FXTRUE);
    u->b->grx_done = 1;

    INIT_PRINTF(("sst1InitGrxClk(): Setting up %d MHz Graphics Clock...\n",
        u->b->grx_mhz));
    if(u->b->sli_detected) {
        u->b->grx_mhz -= 5;
        u->b->tmu_grx_mhz -= 5;
    }
    if(vinit_cvg_sst1InitComputeClkParams(u, (float) u->b->grx_mhz,
      &sstGrxClk) == FXFALSE)
        return(FXFALSE);

    return(vinit_cvg_sst1InitSetGrxClk(u, sstbase, &sstGrxClk));
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitComputeClkParams(struct voodoo_init *u, float freq, struct voodoo_init_clock* clkTiming)
{
  /* If we're using a canopus board then we need to use the
   * integer-ized version of the clock parameter computation. This
   * only supports the att dac.
   *
   * NB: The bits in fbiInit5 are only moderatly documented as being
   * the value of the power-on strapping bits. fbiInit5[8:5] is what
   * sst1GetFbiInfo uses to set the internal fbiBoardID, but the
   * canopus board currently does not seem to have these set to
   * anything while other boards (including the reference design)
   * return non-zero values.
   *
   * NB: There is also a possible race condition here in reading these
   * bits before the hw is actually reset. I don't think it could
   * happen, but the value could be whacky if the hw was in some
   * really horrible state when this is called to set the initial
   * clock to 16mhz before doing the rest of the reset.
   */
  u->b->board_id = ((vinit_read(u, vinit_current_token(u), VINIT_OFFSET(fbiInit5)) >> 0x05UL) & 0x0FUL);
  if (vinit_read(u, vinit_current_token(u), VINIT_OFFSET(fbiInit7)) & 1u)
    u->b->board_id |= 0x10u;
  if (u->b->board_id == CANOPUS_ID) {
    return vinit_cvg_sst1InitComputeClkParamsATT_Int(u, (FFLOAT)(freq * CLOCK_MULTIPLIER), clkTiming);
  } else if(u->b->original_dac == SST_FBI_DACTYPE_TI) {
    return vinit_cvg_sst1InitComputeClkParamsTI(u, freq, clkTiming);
  } else if (u->b->original_dac == SST_FBI_DACTYPE_PROXY) {
    FxU32 i;
    FxBool retval = FXTRUE;
    struct voodoo_board *saveBoard;

    /* if we are a single board SLI (proxy dac) we need to do all changes
     * to the master's dac, since it's also ours...
     */
    for (i=0;i<u->board_count;i++) {
      if ((i > 0) && (vinit_board_info(u, i) == u->b)) {
        saveBoard = u->b;
        u->b = vinit_board_info(u, i-1);
        retval = vinit_cvg_sst1InitComputeClkParams(u, freq, clkTiming);
        u->b = saveBoard;
      }
    }

    return retval;
  } else {
    return vinit_cvg_sst1InitComputeClkParamsATT(u, freq, clkTiming);
  }
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitComputeClkParamsATT(struct voodoo_init *u, float freq, struct voodoo_init_clock
    *clkTiming)
{
    float vcoFreqDivide = 0.0f, freqMultRatio, clkError;
    float clkErrorMin;
    FxU32 p, n, m, nPlusTwo;
    int mPlusTwo;

    /* Calculate P parameter */
    p = 4;
    if(((freq * (float) 1.) >= (float) 120.) &&
       ((freq * (float) 1.) <= (float) 240.)) {
           vcoFreqDivide = (float) 1.;
           p = 0;
    }
    if(((freq * (float) 2.) >= (float) 120.) &&
       ((freq * (float) 2.) <= (float) 240.)) {
           vcoFreqDivide = (float) 2.;
           p = 1;
    }
    if(((freq * (float) 4.) >= (float) 120.) &&
       ((freq * (float) 4.) <= (float) 240.)) {
           vcoFreqDivide = (float) 4.;
           p = 2;
    }
    if(((freq * (float) 8.) >= (float) 120.) &&
       ((freq * (float) 8.) <= (float) 240.)) {
           vcoFreqDivide = (float) 8.;
           p = 3;
    }
    if(p > 3)
        return(FXFALSE);

    /* Divide by 14.318 */
    freqMultRatio = (freq * vcoFreqDivide) * (float) 0.06984216;

    /* Calculate proper N and M parameters which yield the lowest error */
    clkErrorMin = (float) 9999.; n = 0; m = 0;
    for(nPlusTwo = 3;!u->b->fault && ( nPlusTwo < 32); nPlusTwo++) {
#ifdef DIRECTX
        mPlusTwo = FTOL( (((float) nPlusTwo * freqMultRatio) + (float) 0.5) );
        clkError = ((float) mPlusTwo * ITOF_INV( nPlusTwo ) ) - freqMultRatio;
#else
        mPlusTwo = (int) (((float) nPlusTwo * freqMultRatio) + (float) 0.5);
        clkError = ((float) mPlusTwo / (float) nPlusTwo) - freqMultRatio;
#endif
        if(clkError < (float) 0.0)
            clkError = -clkError;
        if((clkError < clkErrorMin) && ((mPlusTwo - 2) < 127)) {
            clkErrorMin = clkError;
            n = nPlusTwo - 2;
            m = mPlusTwo - 2;
        }
    }
    if(n == 0)
        return(FXFALSE);

    clkTiming->freq = freq;
    clkTiming->clkTiming_M = m;
    clkTiming->clkTiming_P = p;
    clkTiming->clkTiming_N = n;
    if(freq < (float) 37.) {
        clkTiming->clkTiming_L = 0xa;
        clkTiming->clkTiming_IB = 0x6;
    } else if(freq < (float) 45.) {
        clkTiming->clkTiming_L = 0xc;
        clkTiming->clkTiming_IB = 0x4;
    } else if(freq < (float) 58.) {
        clkTiming->clkTiming_L = 0x8;
        clkTiming->clkTiming_IB = 0x4;
    } else if(freq < (float) 66.) {
        clkTiming->clkTiming_L = 0xa;
        clkTiming->clkTiming_IB = 0x6;
    } else {
        clkTiming->clkTiming_L = 0xa;
        clkTiming->clkTiming_IB = 0x8;
    }
#if 0
    {
        float calc;

        calc = ((float) 14.318 * (float) (m + 2)) /
            ((float) (n + 2) * vcoFreqDivide);
        printf("freq:%.3f  calc:%.3f\n", freq, calc);
        printf("m:%d p:%d n:%d\n", m, p, n);
        fflush(stdout);
    }
#endif
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitComputeClkParamsTI(struct voodoo_init *u, float freq, struct voodoo_init_clock
    *clkTiming)
{
    float clkError, clkErrorMin;
    FxU32 p, n, m, pBest, nBest, mBest;
    float lowVCO, highVCO;

    //lowVCO = (float) 120.; highVCO = (float) 240.;
    lowVCO = (float) 80.; highVCO = (float) 150.;

    /* Loop through all the possible combinations and find the frequency
       with the least error */
    clkErrorMin = (float) 9999.; pBest = 9999; nBest = 9999; mBest = 9999;
    for(p=0;!u->b->fault && ( p<4); p++) {
      for(m=0;!u->b->fault && ( m<64); m++) {
        for(n=0;!u->b->fault && ( n<5); n++) {
          float clkFreq, vcoFreq;
          float pFreqDivide;
          float mPlusTwo = (float) m + (float) 2.0;
          float nPlusTwo = (float) n + (float) 2.0;

          if(p == 0) pFreqDivide = (float) 1.0;
          else if(p == 1) pFreqDivide = (float) 2.0;
          else if(p == 2) pFreqDivide = (float) 4.0;
          else pFreqDivide = (float) 8.0;

          clkFreq = ((float) 14.31818 * mPlusTwo) / (nPlusTwo * pFreqDivide);
          vcoFreq = ((float) 14.31818 * mPlusTwo) / (nPlusTwo);
          clkError = freq - clkFreq;
          if(clkError < (float) 0.0)
             clkError = -clkError;
          if(clkError < clkErrorMin && vcoFreq >= lowVCO &&
           vcoFreq <= highVCO) {
             clkErrorMin = clkError;
             pBest = p;
             mBest = m;
             nBest = n;
           }
        }
      }
    }

    if(nBest == 9999) return(FXFALSE);

    clkTiming->freq = freq;
    clkTiming->clkTiming_M = mBest;
    clkTiming->clkTiming_P = pBest;
    clkTiming->clkTiming_N = nBest;
    // L and IB params are not used by TI DACs...
    clkTiming->clkTiming_L = 0;
    clkTiming->clkTiming_IB = 0;

#if 0
    {
        float clkFreq, vcoFreq, pFreqDivide;

        if(clkTiming->clkTiming_P == 0) pFreqDivide = (float) 1.0;
        else if(clkTiming->clkTiming_P == 1) pFreqDivide = (float) 2.0;
        else if(clkTiming->clkTiming_P == 2) pFreqDivide = (float) 4.0;
        else pFreqDivide = (float) 8.0;

        clkFreq = ((float) 14.31818 * (float) (clkTiming->clkTiming_M + 2)) /
          ((float) (clkTiming->clkTiming_N + 2) * pFreqDivide);
        vcoFreq = ((float) 14.31818 * (float) (clkTiming->clkTiming_M + 2)) /
          ((float) (clkTiming->clkTiming_N + 2));

        printf("freq:%.3f  calc:%.3f\n", freq, clkFreq);
        printf("m:%d p:%d n:%d vco:%.2f\n", clkTiming->clkTiming_M,
          clkTiming->clkTiming_P, clkTiming->clkTiming_N, vcoFreq);
        printf("lowVCO:%.2f  highVCO:%.2f\n", lowVCO, highVCO);
        fflush(stdout);
    }
#endif
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool
vinit_cvg_readAndSum4x4(struct voodoo_init *u, void *sstbase, FxU32 x, FxU32 y,
		FxU32 *r_sum, FxU32 *g_sum, FxU32 *b_sum)
{
    (void)sstbase;
    FxU32 rd_x, rd_y;
    FxU32 rd_col = 0;
    FxU32 rd_r, rd_g, rd_b;


    /* wait for idle board */
    vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_RGBALANES_ARGB | SST_LFB_READFRONTBUFFER);
    vinit_cvg_sst1InitIdle(u, sstbase);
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
vinit_cvg_drawTriangle(struct voodoo_init *u, void *sstbase, int x, int y, int tSize)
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
vinit_cvg_initSumTables(struct voodoo_init *u, void *sstbase)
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

	vinit_cvg_drawTriangle(u, sstbase, x,y,36);
	if(vinit_cvg_readAndSum4x4(u, sstbase, x,y, &r_sum,&g_sum,&b_sum) == FXFALSE)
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
vinit_cvg_unDither(struct voodoo_init *u, FxU32 r_sum, FxU32 g_sum, FxU32 b_sum, FxU32 *result)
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
vinit_cvg_getTmuConfigData(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    int x=0, y=0;
    FxU32 r_sum, g_sum, b_sum;

    FxU32 tmuRevision;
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
    vinit_cvg_drawTriangle(u, sstbase,x,y,36);

    vinit_cvg_readAndSum4x4(u, sstbase, x,y, &r_sum,&g_sum,&b_sum);
    if(vinit_getenv(u, ("SSTV2_TEXMAP_DISABLE"))) {
	info->tmu_config = 0x0;
    } else {
	if(vinit_cvg_unDither(u, r_sum,g_sum,b_sum,&info->tmu_config) == FXFALSE)
	    return(FXFALSE);
    }

	/////////////////////////
	// Get new revision...
	/////////////////////////
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), info->tmu_init1[0] | (1 << 18) |
	  (5 << SST_TEX_SEND_CONFIG_SEL_SHIFT));
    vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), info->tmu_init1[1] | (1 << 18));
    vinit_write(u, sstbase, VINIT_TMU(2, trexInit1), info->tmu_init1[2] | (1 << 18));

    /* render into the frame buffer */
    vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath),
	  SST_RGBSEL_TREXOUT | SST_CC_PASS | SST_ENTEXTUREMAP);
    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0);
    vinit_write(u, sstbase, VINIT_OFFSET(textureMode), SST_AI88 | SST_TC_PASS | SST_TCA_PASS);
    vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0);
    vinit_cvg_drawTriangle(u, sstbase,x,y,36);

    vinit_cvg_readAndSum4x4(u, sstbase, x,y, &r_sum,&g_sum,&b_sum);
    if(vinit_cvg_unDither(u, r_sum,g_sum,b_sum,&tmuRevision) == FXFALSE)
	return(FXFALSE);

    info->tmu_fab[0] = (tmuRevision >> 4) & 0xf;
    info->tmu_fab[1] = (tmuRevision >> 12) & 0xf;
    info->tmu_fab[2] = (tmuRevision >> 20) & 0xf;

    /* Adjust configuration structure for "new" revision ID */
    info->tmu_config &= ~(0x7 | (0x7<<7) | (0x7<<14));
    info->tmu_config |= (((tmuRevision & 0x7) + 3) |
	  ((((tmuRevision >> 8) & 0x7) + 3) << 7) |
	  ((((tmuRevision >> 16) & 0x7) + 3) << 14));

    /* reset trex's init registers */
    vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), info->tmu_init1[0]);
    vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), info->tmu_init1[1]);
    vinit_write(u, sstbase, VINIT_TMU(2, trexInit1), info->tmu_init1[2]);

    envp = vinit_getenv(u, ("SSTV2_TMUCFG"));
    if(envp)
    {
	FxU32 config_value;
	if (ini_scan(envp, "%u", &config_value) == 1)
	    info->tmu_config = config_value;
    }

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_cvg_sense(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
		   FxU32 mem, FxU32 init)
{
    (void)sstbase;

    uint32_t texAddr = 0x800000u + (tmu << 21);

    /* set the Init0 register to enable ? MBytes of memory */
    vinit_cvg_sst1InitIdle(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(tmu, trexInit0), init | (info->tmu_init0[tmu] & ~0x7000));
    vinit_cvg_sst1InitIdle(u, sstbase);

    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x200000>>3);	/* set to 2 MB */
    vinit_write(u, sstbase, texAddr, SENSE2);		/* write a random value */

    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x100000>>3);	/* set to 1 MB */
    vinit_write(u, sstbase, texAddr, SENSE1);		/* write a random value */

    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x000000>>3);	/* set to 0 MB */
    vinit_write(u, sstbase, texAddr, SENSE0);		/* write a random value */

    vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), mem>>3);		/* reset to 2 MB */
    vinit_cvg_drawTriangle(u, sstbase,0,0,4);		/* draw a 4x4 right triangle */
    vinit_cvg_sst1InitIdle(u, sstbase);

    mem = vinit_read(u, sstbase, (SST_LFB_ADDR>>2) * 4u);
    INIT_INFO((2,"data=0x%08x\n", mem));

    /* reset the Init0 register back to its previous value */
    vinit_cvg_sst1InitIdle(u, sstbase);
    vinit_write(u, sstbase, VINIT_TMU(tmu, trexInit0), info->tmu_init0[tmu]);
    vinit_cvg_sst1InitIdle(u, sstbase);
    return mem;
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetTmuMemory(struct voodoo_init *u, void *sstbase, struct voodoo_board *info, FxU32 tmu,
	FxU32 *TmuMemorySize)
{
    (void)sstbase;
    FxU32 i,data;

    const char *envp;

    INIT_INFO((1,"sst1InitGetTmuMemory(0x%x, , %d)\n", sstbase,tmu));

    envp = vinit_getenv(u, ("SSTV2_TMU_MEMSIZE"));
    if(envp) {
	*TmuMemorySize = vinit_atoi(u, envp);
	/* If user specifies 2 MBytes on a 4 MBytes board, disable the
	 * second RAS so that apps which may incorrectly store data in the
	 * upper 2 Mbytes will not function properly... */
	if (*TmuMemorySize == 2) {
	    info->tmu_init0[tmu] &= ~SST_EN_TEX_MEM_SECOND_RAS;
	    vinit_cvg_sst1InitIdle(u, sstbase);
	    vinit_write(u, sstbase, VINIT_TMU(tmu, trexInit0), info->tmu_init0[tmu]);
	    vinit_cvg_sst1InitIdle(u, sstbase);
	}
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

    data = vinit_cvg_sense(u, sstbase,info,tmu,0x200000, 0x5000);
    if (data == SENSE2) {*TmuMemorySize = 4; return(FXTRUE);}

    /* set the Init0 register to enable 2 MBytes of memory and repeat test */
    data = vinit_cvg_sense(u, sstbase,info,tmu,0x100000, 0x2000);
    if (data == SENSE1) {*TmuMemorySize = 2; return(FXTRUE);}

    /* set the Init0 register to enable 1 MBytes of memory and repeat test */
    data = vinit_cvg_sense(u, sstbase,info,tmu,0x000000, 0x2000);
    if (data == SENSE0) {*TmuMemorySize = 1; return(FXTRUE);}

    INIT_PRINTF(("sst1InitGetTmuMemory() ERROR: Could not detect memory size.\n"));
    return(FXFALSE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetTmuInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    const char *envp;
    FxU32 trev __attribute__((unused));

    if(vinit_cvg_initSumTables(u, sstbase) == FXFALSE)
	return(FXFALSE);
    if(vinit_cvg_getTmuConfigData(u, sstbase,info) == FXFALSE)
	return(FXFALSE);

    info->tmus = 1;
    if(vinit_getenv(u, ("SSTV2_TEXMAP_DISABLE"))) {
	info->tmu_revision = 4;
	vinit_cvg_sst1InitGetTmuMemory(u, sstbase, info, 0, &info->tmu_mem_mb[0]);
	info->tmu_mem_mb[0] = 2;
    } else {
	/* Get TMU memory size */
	info->tmu_revision = info->tmu_config & 0x7;
	if(vinit_cvg_sst1InitGetTmuMemory(u, sstbase, info, 0, &info->tmu_mem_mb[0]) == FXFALSE)
	  return(FXFALSE);
    }

    INIT_INFO((1,"TMU0 memory = %d MB\n", info->tmu_mem_mb[0]));
    if (info->tmu_config & FXBIT(6)) {		/* if TMU 1 exists */
	info->tmus++;			/* increment TMU count */
	trev = (info->tmu_config>>7) & 0x7;	/* get its revision */
#if 0 /* Ignore for now... */
	if (info->tmu_revision != trev) {
	    INIT_PRINTF(("sst1InitGetDeviceInfo: ERROR, multiple different TMU revision IDs detected\n"));
	    return(FXFALSE);
	}
#endif
	if (vinit_cvg_sst1InitGetTmuMemory(u, sstbase, info, 1, &info->tmu_mem_mb[1]) == FXFALSE)
	    return(FXFALSE);
    }
    if (info->tmu_config & FXBIT(13)) {		/* if TMU 2 exists */
	info->tmus++;			/* increment TMU count */
	trev = (info->tmu_config>>14) & 0x7;	/* get its revision */
#if 0 /* Ignore for now... */
	if (info->tmu_revision != trev) {
	    INIT_PRINTF(("sst1InitGetDeviceInfo: ERROR, multiple different TMU revision IDs detected\n"));
	    return(FXFALSE);
	}
#endif
	if(vinit_cvg_sst1InitGetTmuMemory(u, sstbase, info, 2, &info->tmu_mem_mb[2]) == FXFALSE)
	    return(FXFALSE);
    }
    envp = vinit_getenv(u, ("SSTV2_NUM_TMUS"));
    if (envp)
	info->tmus = vinit_atoi(u, envp);

    INIT_INFO((1,"numberTMus = %d\n", info->tmus));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) int vinit_cvg_fbiMemSize(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

	FxU32 init0Save = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0));
	FxU32 init1Save = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1));
	FxU32 init2Save = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2));
	int retval = 0;
	const char *envp = vinit_getenv(u, ("SSTV2_FBI_MEMSIZE"));

	if(envp)
		return vinit_atoi(u, envp);

	/* Enable dram refresh, disable memory fifo, and setup memory */
	/* for rendering */
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_MEM_FIFO_EN);
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) | SST_EN_DRAM_REFRESH);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);

	/* Setup Basic rendering datapath */
	vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), SST_CC_MONE);
	vinit_write(u, sstbase, VINIT_OFFSET(fogMode), 0x0);
	vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_RGBWRMASK | SST_ZAWRMASK | SST_DRAWBUFFER_FRONT);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);

	vinit_cvg_sst1InitSetResolution(u, sstbase, vinit_timing(u, &vinit_cvg_timing_800X600_60), 1);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);

	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_ZZ | SST_LFB_WRITEFRONTBUFFER |
		SST_LFB_READDEPTHABUFFER);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);

	/* Check for 4 MBytes... */
	/* Write to Zbuffer in 800x600 resolution in upper 2 MBytes of memory */
	vinit_lfb_put(u, 128, 100, 0xdead);	/* maps to row:0x216, col:0x80, bank:0x1 */
	vinit_lfb_put(u, 0, 0, 0x0);
	vinit_lfb_put(u, 798, 599, 0xffff);
	vinit_lfb_put(u, 200, 200, 0x55aa);	/* maps to row:0x23d, col:0x104, bank:0x0 */
	vinit_lfb_put(u, 20, 20, 0xffff);
	vinit_lfb_put(u, 400, 400, 0x0);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	if((vinit_lfb_get(u, 128, 100) == 0xdead) &&
	   (vinit_lfb_get(u, 200, 200) == 0x55aa)) {
		retval = 4;
		vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), (SST_LFB_565 | SST_LFB_READBACKBUFFER));
		vinit_cvg_sst1InitIdleFBI(u, sstbase);
		goto fbiMemSizeDone;
	}

	/* Check for 2 MBytes... */
	/* Write to color buffer in 640x480 resolution */
	vinit_cvg_sst1InitSetResolution(u, sstbase, vinit_timing(u, &vinit_cvg_timing_640X480_60), 0);
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_565 | SST_LFB_WRITEFRONTBUFFER |
		SST_LFB_READFRONTBUFFER);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	vinit_lfb_put(u, 50, 100, 0xdead);	/* maps to row:0x1e, col:0x99, bank:0x0 */
	vinit_lfb_put(u, 0, 0, 0x0);
	vinit_lfb_put(u, 638, 479, 0xffff);
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_565 | SST_LFB_WRITEBACKBUFFER |
		SST_LFB_READFRONTBUFFER);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	vinit_lfb_put(u, 178, 436, 0xaa55);	/* maps to row:0x11e, col:0x99, bank:0x0 */
	vinit_lfb_put(u, 20, 20, 0x0);
	vinit_lfb_put(u, 400, 400, 0xffff);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	if(vinit_lfb_get(u, 50, 100) != 0xdead)
		goto check1MByte;
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), (SST_LFB_565 | SST_LFB_READBACKBUFFER));
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	if(vinit_lfb_get(u, 178, 436) == 0xaa55) {
		retval = 2;
		goto fbiMemSizeDone;
	}

check1MByte:
	vinit_write(u, sstbase, VINIT_OFFSET(lfbMode), SST_LFB_565 | SST_LFB_WRITEFRONTBUFFER |
		SST_LFB_READFRONTBUFFER);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	vinit_lfb_put(u, 10, 10, 0xdead);	/* maps to row:0x0, col:0x145, bank:0x0 */
	vinit_lfb_put(u, 8, 8, 0x0);
	vinit_lfb_put(u, 340, 340, 0xffff);
	vinit_lfb_put(u, 100, 200, 0x5a5a);	/* maps to row:0x3c, col:0x112, bank:0x1 */
	vinit_lfb_put(u, 66, 0, 0x0);
	vinit_lfb_put(u, 360, 360, 0xffff);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);
	if((vinit_lfb_get(u, 10, 10) == 0xdead) &&
	   (vinit_lfb_get(u, 100, 200) == 0x5a5a))
		retval = 1;

fbiMemSizeDone:
	/* Restore init registers to original state */
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), init0Save);
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), init1Save);
	vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), init2Save);
	vinit_cvg_sst1InitIdleFBI(u, sstbase);

	return(retval);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetFbiInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
	FxU32 config_value;

	const char *envp;

	info->fbi_mem_mb = vinit_cvg_fbiMemSize(u, sstbase);

	/* Detect board identification and memory speed */
	envp = vinit_getenv(u, ("SSTV2_FBICFG"));
	if(envp && (ini_scan(envp, "%u", &config_value) == 1))
		info->fbi_config = config_value;
	else
	  info->fbi_config = (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & SST_FBI_MEM_TYPE) >>
			SST_FBI_MEM_TYPE_SHIFT;

	info->board_id = (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) >> 5) & 0xf;
	if(vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & BIT(0))
		info->board_id |= 0x10;

	/* Detect scanline interleaving */
	info->sli_paired   = vinit_cvg_sst1InitSliPaired(u, sstbase);
	info->sli_detected = vinit_cvg_sst1InitSliDetect(u, sstbase);

	return FXTRUE;
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGetDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    FxBool retval;

    if((retval = vinit_check(u, sstbase)) == FXTRUE)
        *info = *u->b;
    return(retval);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitFillDeviceInfo(struct voodoo_init *u, void *sstbase, struct voodoo_board *info)
{
    (void)sstbase;
    FxU32 config_value;

    if(!sstbase)
        return(FXFALSE);

    if(info->tmu_revision != 0xdead)
        return FXTRUE;  /* if already got it, return */

    if(vinit_getenv(u, ("SSTV2_NODEVICEINFO"))) {
        /* fill device info struct with sane values... */
	const char *envp;
	INIT_PRINTF(("sst1DeviceInfo: Filling info Struct with default values...\n"));

	envp = vinit_getenv(u, ("SSTV2_FBICFG"));
	if(envp && (ini_scan(envp, "%u", &config_value) == 1))
	  info->fbi_config = config_value;
	else
	  info->fbi_config = 0x0;

	envp = vinit_getenv(u, ("SSTV2_TMUCFG"));
	if(envp && (ini_scan(envp, "%u", &config_value) == 1))
	  info->tmu_config = config_value;
	else
	  info->tmu_config = 0x0;

	info->tmus = 1;
	if (info->tmu_config & FXBIT(6)) /* if TMU 1 exists */
	  info->tmus++;
	if (info->tmu_config & FXBIT(13)) /* if TMU 2 exists */
	  info->tmus++;

	info->tmu_revision = info->tmu_config & 0x7;

	envp = vinit_getenv(u, ("SSTV2_FBI_MEMSIZE"));
	if(envp)
	  info->fbi_mem_mb = vinit_atoi(u, envp);
	else
	  info->fbi_mem_mb = 2;

	envp = vinit_getenv(u, ("SSTV2_TMU_MEMSIZE"));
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
	  if (vinit_cvg_sst1InitGetFbiInfo(u, sstbase, info) == FXFALSE)
	    continue;
	  /* get the revision ID of each TMU and verify that they are all the
	     same */
	  if (vinit_cvg_sst1InitGetTmuInfo(u, sstbase, info) == FXFALSE)
	    continue;
	  break;
	}
	if (i == 5)
	  return(FXFALSE);
    }
    /* Measure silicon performance */
    vinit_cvg_sst1InitMeasureSiProcess(u, sstbase, 0); /* measure NAND-tree */
    vinit_cvg_sst1InitMeasureSiProcess(u, sstbase, 1); /* measure NOR-tree  */

    INIT_PRINTF(("sst1DeviceInfo: Board ID: %d\n", info->board_id));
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
    if ((voodoo_ini_has_dac(u->b->ini)) == FXTRUE) {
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
      else if(info->original_dac == SST_FBI_DACTYPE_PROXY)
	INIT_PRINTF(("(SLI PROXY)\n"));
      else
	INIT_PRINTF(("Unknown\n"));
    }
    INIT_PRINTF(("sst1DeviceInfo: SLI Detected:%d\n", info->sli_detected));

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdle(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    if(!sstbase)
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(!u->idle_enabled)
        return(FXTRUE);

    if(u->b->lfb_locked) {
        if(u->slave == (FxU32 *) NULL)
            // SLI not enabled...
            vinit_cvg_sst1InitPciFifoIdleLoop(u, sstbase);
        else {
            // Check idle for Master...
            vinit_cvg_sst1InitPciFifoIdleLoop(u, sstbase);
            // Check idle for Slave...
            vinit_cvg_sst1InitPciFifoIdleLoop(u, u->slave);
        }
    } else {
        if(u->slave == (FxU32 *) NULL)
            // SLI not enabled...
            vinit_cvg_sst1InitIdleLoop(u, sstbase, !u->b->cmdfifo);
        else {
            // Check idle for Master...
            vinit_cvg_sst1InitIdleLoop(u, sstbase, !u->b->cmdfifo);

            // Check idle for Slave...
            // Note that the Slave does not need another NOP command, because
            // it will snoop the NOP command sent to the Master above.
            // Sending a NOP command to the Slave also confuses the callback
            // write routines for the command fifo which are not setup to
            // handle any other base addresses other than the Master's...
            vinit_cvg_sst1InitIdleLoop(u, u->slave, FXFALSE);
        }
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_cvg_sst1InitIdleLoop(struct voodoo_init *u, void *sstbase, FxBool issueNOP)
{
    (void)sstbase;
    FxU32 cntr;


    if(issueNOP)
        vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);

    cntr = 0;
    while(vinit_poll(u)) {
        if(!(vinit_cvg_sst1InitReturnStatus(u, sstbase) & SST_BUSY)) {
            if(++cntr >= 3)
                break;
        } else
            cntr = 0;
    }
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdleFBI(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 cntr;


    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    cntr = 0;
    while(vinit_poll(u)) {
        if(!(vinit_cvg_sst1InitReturnStatus(u, sstbase) & SST_FBI_BUSY)) {
            if(++cntr >= 3)
                break;
        } else
            cntr = 0;
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdleFBINoNOP(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 cntr;


    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    // vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);
    cntr = 0;
    while(vinit_poll(u)) {
        if(!(vinit_cvg_sst1InitReturnStatus(u, sstbase) & SST_FBI_BUSY)) {
            if(++cntr > 5)
                break;
        } else
            cntr = 0;
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitReturnStatus(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;


    return(vinit_read(u, sstbase, VINIT_OFFSET(status)));
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitClearSwapPending(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

    FxU32 displayedBuffer, i;

    INIT_PRINTF(("sst1InitClearSwapPending() WARNING: Clearing pending swapbufferCMDs...\n"));

    vinit_cvg_sst1InitIdle(u, sstbase);
    displayedBuffer =
        (vinit_read(u, sstbase, VINIT_OFFSET(status)) & SST_DISPLAYED_BUFFER) >>
          SST_DISPLAYED_BUFFER_SHIFT;

    // Wait until vsync is inactive to guarantee that swaps queue in the
    // PCI fifo properly
    while(vinit_poll(u) && (!(vinit_read(u, sstbase, VINIT_OFFSET(status)) & SST_VRETRACE) ||
      ((vinit_read(u, sstbase, VINIT_OFFSET(vRetrace)) & 0xfff) > 100) || ((vinit_read(u, sstbase, VINIT_OFFSET(vRetrace)) & 0xfff)
        < 10)))
        ;

    // First swap syncs to Vsync...Subsequent ones do not...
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
    vinit_cvg_sst1InitIdle(u, sstbase);

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVgaPassCtrl(struct voodoo_init *u, void *sstbase, FxU32 enable)
{
    (void)sstbase;


    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    //if (u->b->singleBrdSLISlave) {
    //  enable = 1;
    //}

    if(enable) {
        // VGA controls monitor
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_EN_VGA_PASSTHRU) |
            u->b->pass_enable);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_BLANK_EN);
    } else {
        // SST-1 controls monitor
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_EN_VGA_PASSTHRU) |
            u->b->pass_disable);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_BLANK_EN);
    }

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitResetTmus(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
  volatile int delay;

  FxU32 allowTexturing = (vinit_getenv(u, ("SSTV2_TEXMAP_DISABLE"))) ? 0 : 1;

  if(!vinit_check(u, sstbase))
      return(FXFALSE);

  if(vinit_check(u, sstbase) == FXFALSE)
      return(FXFALSE);

  // Ignore stalls on FT Bus
  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) | SST_TEXMAP_DISABLE);
  // Delay
  vinit_delay(u);

//   while(++cntr < 6) {

    INIT_PRINTF(("sst1InitResetTmus(): Reset Graphics "));

    do
    {
      INIT_PRINTF(("."));

      // Set Default initialization values for all TMUs...
      vinit_write(u, sstbase, VINIT_TMU(0, trexInit0), u->b->tmu_init0[0]);
      vinit_write(u, sstbase, VINIT_TMU(1, trexInit0), u->b->tmu_init0[1]);
      // Delay
      vinit_delay(u);

      vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0]);
      vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), u->b->tmu_init1[1]);
      // Delay
      vinit_delay(u);

      // Reset TMU FIFOs and graphics core for all TMUs...
      vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0] | SST_TEX_RESET_FIFO | SST_TEX_RESET_GRX);
      vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), u->b->tmu_init1[1] | SST_TEX_RESET_FIFO | SST_TEX_RESET_GRX);
      // Delay
      vinit_delay(u);

      vinit_write(u, sstbase, VINIT_TMU(1, trexInit1), u->b->tmu_init1[1]);

      // Allow unreset to propagate backwards...
      // Delay
      vinit_delay(u);

      vinit_write(u, sstbase, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0]);
      // Delay
      vinit_delay(u);

      // Reset in the downstream TMU may cause glitches in FBI's TF FIFO
      // Waiting for Idle in FBI will not stall on something in the TF FIFO,
      // as the TF FIFO empty signal is not part of FBI's "busy" bit
//      sst1InitIdleFBIWithTimeout(sstbase, FXTRUE, 100000);
      vinit_cvg_sst1InitResetFbi(u, sstbase);
/*
      fbiInit0 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET | SST_PCI_FIFO_RESET;

      vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), fbiInit0);
      // Delay
      vinit_delay(u);

      fbiInit0 &= ~SST_PCI_FIFO_RESET;
      vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), fbiInit0);
      // Delay
      vinit_delay(u);

      fbiInit0 &= ~SST_GRX_RESET;
      vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), fbiInit0);
      // Delay
      vinit_delay(u);
*/

      if(allowTexturing)
      {
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & ~SST_TEXMAP_DISABLE);
        vinit_delay(u);
      }

      delay = 0;

      while(vinit_poll(u) && vinit_cvg_sst1InitReturnStatus(u, sstbase) & (SST_TMU_BUSY | SST_FBI_BUSY) && (delay < 50000) )
        delay++;

    }while(vinit_reset_retry(u, delay == 50000));

    INIT_PRINTF(("\n"));

//         INIT_PRINTF(("sst1InitResetTmus(): Could not reset graphics (0x%08lx)\n", ret));
//      else
//         break;
//   }
//   if(cntr == 6) {
//       INIT_PRINTF(("sst1InitResetTmus(): Could not reset TMUs...\n"));
//       return(FXFALSE);
//   }

   // Fix problem where first Texture downloads to TMU weren't being
   //  received properly
   vinit_write(u, sstbase, 0xf00000u, 0xdeadbeef);
   vinit_cvg_sst1InitIdle(u, sstbase);

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitIdleNoNOP(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    if(!sstbase)
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(!u->idle_enabled)
        return(FXTRUE);

    if(u->b->lfb_locked) {
        if(u->slave == (FxU32 *) NULL)
            // SLI not enabled...
            vinit_cvg_sst1InitPciFifoIdleLoop(u, sstbase);
        else {
            // Check idle for Master...
            vinit_cvg_sst1InitPciFifoIdleLoop(u, sstbase);
            // Check idle for Slave...
            vinit_cvg_sst1InitPciFifoIdleLoop(u, u->slave);
        }
    } else {
        if(u->slave == (FxU32 *) NULL)
            // SLI not enabled...
            vinit_cvg_sst1InitIdleLoop(u, sstbase, FXFALSE);
        else {
            // Check idle for Master...
            vinit_cvg_sst1InitIdleLoop(u, sstbase, FXFALSE);
            // Check idle for Slave...
            vinit_cvg_sst1InitIdleLoop(u, u->slave, FXFALSE);
        }
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_cvg_sst1InitPciFifoIdleLoop(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 cntr;

    cntr = 0;
    while(vinit_poll(u)) {
        if(((vinit_cvg_sst1InitReturnStatus(u, sstbase) & SST_FIFOLEVEL)) == 0x3f) {
            // Since sst1InitPciFifoIdleLoop is only called when we're trying
            // to "fake" idle during lfb locks, wait for 6 passes to give the
            // hardware time to drain
            if(++cntr >= 6)
                break;
        } else
            cntr = 0;
    }
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitResetFbi(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

//  int i;
  FxU32 fbiInit0;

/*
  for(i=0;!u->b->fault && (i<20000);i++) sst1InitReturnStatus(sstbase);
  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET | SST_PCI_FIFO_RESET);
  for(i=0;!u->b->fault && (i<20000);i++) sst1InitReturnStatus(sstbase);
  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_RESET);
  for(i=0;!u->b->fault && (i<20000);i++) sst1InitReturnStatus(sstbase);
  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
  for(i=0;!u->b->fault && (i<20000);i++) sst1InitReturnStatus(sstbase);
*/
  fbiInit0 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET | SST_PCI_FIFO_RESET;

  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), fbiInit0);
  // Delay
  vinit_delay(u);

  fbiInit0 &= ~SST_PCI_FIFO_RESET;
  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), fbiInit0);
  // Delay
  vinit_delay(u);

  fbiInit0 &= ~SST_GRX_RESET;
  vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), fbiInit0);
  // Delay
  vinit_delay(u);

  return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitIdleWithTimeoutLoop(struct voodoo_init *u, void *sstbase, FxBool issueNOP, FxU32 timeout)
{
    (void)sstbase;
  FxU32 cntr, loop;


  if(issueNOP) vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x0);

  cntr = loop = 0;
  while(vinit_poll(u) && ++loop < timeout) {
    if(!(vinit_cvg_sst1InitReturnStatus(u, sstbase) & SST_BUSY)) {
      if(++cntr >= 3)
        break;
    } else
      cntr = 0;
  }

  return (loop < timeout);
}

static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitIdleFBIWithTimeout(struct voodoo_init *u, void *sstbase, FxBool issueNop, FxU32 timeout)
{
    (void)sstbase;
  int retVal;

  if(!sstbase)
    return(FXFALSE);

  if(!vinit_check(u, sstbase))
    return(FXFALSE);

  if(u->slave == (FxU32 *) NULL) {
    // SLI not enabled...
    retVal = vinit_cvg_sst1InitIdleWithTimeoutLoop(u, sstbase, issueNop, timeout);
  } else {
    // Check idle for Master...
    if(!vinit_cvg_sst1InitIdleWithTimeoutLoop(u, sstbase, issueNop, timeout))
      return(FXFALSE);

    // Check idle for Slave...
    // Note that the Slave does not need another NOP command, because
    // it will snoop the NOP command sent to the Master above.
    // Sending a NOP command to the Slave also confuses the callback
    // write routines for the command fifo which are not setup to
    // handle any other base addresses other than the Master's...
    retVal = vinit_cvg_sst1InitIdleWithTimeoutLoop(u, u->slave,
                                         FXFALSE,
                                         timeout);
  }

  return retVal;
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCmdFifo(struct voodoo_init *u, void *sstbase, FxBool enable,
  unsigned long *virtAddrStart, FxU32 *memAddrStart, FxU32 *size, FxSet32Proc set32Proc)
{
    (void)sstbase;

    FxU32 fbiInit, fifoStart, fifoSize;
    FxBool directExec = (vinit_getenv(u, ("SSTV2_CMDFIFO_DIRECT"))) ? FXTRUE : FXFALSE;
    FxBool disableHoles = (vinit_getenv(u, ("SSTV2_CMDFIFO_NOHOLES"))) ? FXTRUE : FXFALSE;

    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(u->b->cmdfifo || (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & SST_EN_CMDFIFO))
        vinit_cvg_sst1InitIdleNoNOP(u, sstbase);
    else
        vinit_cvg_sst1InitIdle(u, sstbase);

    if(enable == FXFALSE) {
       // Remove any client set callbacks before continuing since
       // these must go straight to the hw.
       u->set32 = NULL;
       u->b->cmdfifo = 0;

       // Disable Command Fifo
       INIT_PRINTF(("sst1InitCmdFifo(): Disabling Command Fifo...\n"));
       vinit_write(u, sstbase, VINIT_OFFSET(fbiInit7), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & ~SST_EN_CMDFIFO);

       // Reset graphics core to force disable to take effect...
       vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET |
         SST_EN_LFB_MEMFIFO | SST_EN_TEX_MEMFIFO);
       vinit_cvg_sst1InitReturnStatus(u, sstbase);
       vinit_cvg_sst1InitReturnStatus(u, sstbase);
       vinit_cvg_sst1InitReturnStatus(u, sstbase);
       vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);

       if(u->slave) {


          vinit_write(u, u->slave, VINIT_OFFSET(fbiInit7), vinit_read(u, u->slave, VINIT_OFFSET(fbiInit7)) & ~SST_EN_CMDFIFO);
          // Reset graphics core to force disable to take effect...
          vinit_write(u, u->slave, VINIT_OFFSET(fbiInit0), vinit_read(u, u->slave, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET |
            SST_EN_LFB_MEMFIFO | SST_EN_TEX_MEMFIFO);
          vinit_cvg_sst1InitReturnStatus(u, u->slave);
          vinit_cvg_sst1InitReturnStatus(u, u->slave);
          vinit_cvg_sst1InitReturnStatus(u, u->slave);
          vinit_write(u, u->slave, VINIT_OFFSET(fbiInit0), vinit_read(u, u->slave, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);

          if(vinit_check(u, u->slave) == FXFALSE)
              return(FXFALSE);
          u->set32 = NULL;
          u->b->cmdfifo = 0;
       }
       return(FXTRUE);
    }

    vinit_cvg_sst1InitIdle(u, sstbase);
    fbiInit = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4));
    fifoStart =
      (fbiInit & SST_MEM_FIFO_ROW_BASE) >> SST_MEM_FIFO_ROW_BASE_SHIFT;
    fifoStart <<= 12;  // Convert page-address into byte-address

    if(u->b->fbi_mem_mb == 4)
      fifoSize = (1024 - (fifoStart >> 12)) << 12;
    else if(u->b->fbi_mem_mb == 2)
      fifoSize = (512 - (fifoStart >> 12)) << 12;
    else
      fifoSize = (256 - (fifoStart >> 12)) << 12;
    if(fifoSize > (256<<10))
      fifoSize = (256<<10);

    *virtAddrStart = ((unsigned long) sstbase) + SST_CMDFIFO_ADDR;
    *memAddrStart = fifoStart;
    *size = fifoSize;

    if(!vinit_cvg_sst1InitCmdFifoDirect(u, sstbase, 0,
                              fifoStart, fifoSize,
                              directExec, disableHoles,
                              set32Proc)) {
      INIT_PRINTF(("sst1InitCmdFifo(): sst1InitCmdFifoDirect() failed...\n"));
      return(FXFALSE);
    }

    if(u->slave) {
      if(!vinit_cvg_sst1InitCmdFifoDirect(u, u->slave, 0,
                               fifoStart, fifoSize,
                               directExec, disableHoles,
                               set32Proc)) {
          INIT_PRINTF(("sst1InitCmdFifo(): sst1InitCmdFifoDirect() failed for SLI Slave...\n"));
          return(FXFALSE);
      }
    }

    INIT_PRINTF(("sst1InitCmdFifo() exiting with status %d...\n", FXTRUE));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCmdFifoDirect(struct voodoo_init *u, void *sstbase, FxU32 which,
  FxU32 start, FxU32 size, FxBool directExec, FxBool disableHoles,
  FxSet32Proc set32Proc)
{
    (void)sstbase;

    FxU32 fbiInit7, initEnable;
    FxU32 pageStart = start >> 12;
    FxU32 pageEnd = (start+size-1) >> 12;

    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    // sst1Initidle() routines must be properly executed...
    u->idle_enabled = 1;

    INIT_PRINTF(("sst1InitCmdFifoDirect(): Start:0x%x bytes, Size:%d(0x%x) bytes\n",
      start, size, size));
    INIT_PRINTF(("sst1InitCmdFifoDirect(): DirectExec:%d, DisableHoles:%d\n",
      directExec, disableHoles));
    INIT_PRINTF(("sst1InitCmdFifoDirect(): pageStart:%d, pageEnd:%d\n",
      pageStart, pageEnd));
    INIT_PRINTF(("sst1InitCmdFifoDirect(): set32Proc: 0x%lX\n",
                 (unsigned long)set32Proc));

    if(u->b->cmdfifo || (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & SST_EN_CMDFIFO))
        vinit_cvg_sst1InitIdleNoNOP(u, sstbase);
    else
        vinit_cvg_sst1InitIdle(u, sstbase);
    // Disable memory-backed fifo, and disallow lfb and texture writes
    // through command fifo...
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) &
      ~(SST_MEM_FIFO_EN | SST_EN_LFB_MEMFIFO | SST_EN_TEX_MEMFIFO)));
    vinit_cvg_sst1InitReturnStatus(u, sstbase);

    fbiInit7 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7));
    fbiInit7 &= ~(SST_EN_CMDFIFO |
       SST_EN_CMDFIFO_OFFSCREEN | SST_CMDFIFO_DISABLE_HOLES |
       SST_CMDFIFO_REGS_SYNC_WRITES | SST_CMDFIFO_REGS_SYNC_READS |
       SST_CMDFIFO_RDFETCH_THRESH | SST_CMDFIFO_PCI_TIMEOUT);
    fbiInit7 |= SST_CMDFIFO_REGS_SYNC_WRITES | SST_CMDFIFO_REGS_SYNC_READS |
       (0x10<<SST_CMDFIFO_RDFETCH_THRESH_SHIFT) |
       (127<<SST_CMDFIFO_PCI_TIMEOUT_SHIFT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit7), fbiInit7);    // turn off the command fifo
    vinit_cvg_sst1InitReturnStatus(u, sstbase);

    // Disable all writes to the PCI fifo while we're setting up CMDFIFO
    initEnable = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE,
       ((initEnable & ~(SST_INITWR_EN | SST_PCI_FIFOWR_EN)) | SST_INITWR_EN));

    // Setup command fifo...
    vinit_write(u, sstbase, VINIT_OFFSET(cmdFifoBase), (pageEnd << SST_CMDFIFO_END_SHIFT) | pageStart);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);  // prevent PCI bursts...
    vinit_write(u, sstbase, VINIT_OFFSET(cmdFifoReadPtr), start);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(cmdFifoAmin), start-4);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(cmdFifoAmax), start-4);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(cmdFifoDepth), 0);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(cmdFifoHoles), 0);
    vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_cvg_sst1InitIdle(u, sstbase);

    // Turn on command fifo...
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit7), fbiInit7 | SST_EN_CMDFIFO |
      (directExec ? 0 : SST_EN_CMDFIFO_OFFSCREEN) |
      (disableHoles ? SST_CMDFIFO_DISABLE_HOLES : 0));
    // Can't perform sst1InitIdle() here because it will generate
    // writes to the CMDFIFO since the CMDFIFO is now enabled...
    vinit_cvg_sst1InitReturnStatus(u, sstbase);

    // Enable writes to be pushed onto the CMDFIFO...
    vinit_config_write(u, SST1_PCI_INIT_ENABLE,
       (initEnable | SST_INITWR_EN | SST_PCI_FIFOWR_EN));

    u->b->cmdfifo = 1;
    if(vinit_getenv(u, ("SSTV2_IGNORE_IDLE")))
       u->idle_enabled = 0;

    /* Set the client callbacks, if necessary. */
    u->set32 = set32Proc;

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbLock(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
   if(!sstbase)
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   // Idle the hardware...
   vinit_cvg_sst1InitIdle(u, sstbase);

   if(vinit_cvg_sst1InitLfbLockDirect(u, sstbase) == FXFALSE)
       return(FXFALSE);

   if(u->slave) {
       // SLI Enabled
       if(vinit_cvg_sst1InitLfbLockDirect(u, u->slave) == FXFALSE)
           return(FXFALSE);
   }

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbLockDirect(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;


   if(!vinit_check(u, sstbase))
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   if((!(vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & SST_EN_CMDFIFO) &&
     !u->b->cmdfifo) || u->b->lfb_locked)
       return(FXTRUE);

   // Force direct writes...
   u->b->lfb_locked = 1;

   vinit_write(u, sstbase, VINIT_OFFSET(fbiInit7), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & ~SST_EN_CMDFIFO_OFFSCREEN);
   vinit_cvg_sst1InitReturnStatus(u, sstbase);
   vinit_cvg_sst1InitReturnStatus(u, sstbase);
   vinit_cvg_sst1InitReturnStatus(u, sstbase);

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbUnlock(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
   if(!sstbase)
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   // Idle the hardware.  Since lfb lock is set, a NOP will not be issued, and
   // sst1InitPciFifoIdleLoop() will be used instead of sst1InitIdleLoop()...
   vinit_cvg_sst1InitIdle(u, sstbase);

   if(u->slave) {
       // SLI Enabled
       if(vinit_cvg_sst1InitLfbUnlockDirect(u, u->slave) ==
         FXFALSE)
           return(FXFALSE);
   }
   if(vinit_cvg_sst1InitLfbUnlockDirect(u, sstbase) == FXFALSE)
       return(FXFALSE);

   // After the command fifo is re-enabled, make sure the chip is really idle...
   vinit_cvg_sst1InitIdle(u, sstbase);

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitLfbUnlockDirect(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;


   if(!vinit_check(u, sstbase))
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   if(!u->b->cmdfifo || !u->b->lfb_locked)
       return(FXTRUE);

   vinit_write(u, sstbase, VINIT_OFFSET(fbiInit7), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) | SST_EN_CMDFIFO_OFFSCREEN);

   u->b->lfb_locked = 0;

   vinit_cvg_sst1InitReturnStatus(u, sstbase);
   vinit_cvg_sst1InitReturnStatus(u, sstbase);
   vinit_cvg_sst1InitReturnStatus(u, sstbase);

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitMeasureSiProcess(struct voodoo_init *u, void *sstbase, FxU32 which)
{
    (void)sstbase;
    const char *envp;
    FxU32 siProcess, nandOsc, norOsc;
    FxU32 pciCntrLoad = 0xfff;
    FxU32 cntr __attribute__((unused));
    int i;

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    envp = vinit_getenv(u, ("SSTV2_SIPROCESS_CNTR"));
    if(envp && (ini_scan(envp, "%i", &i) == 1) ) {
        pciCntrLoad = i;
        INIT_PRINTF(("sst1InitMeasureSiProcess(): Using PCI Counter preload value of 0x%x...\n", pciCntrLoad));
    }

    if(!which) {
       ////////////////////////////////
       // Test NAND oscillator tree...
       ////////////////////////////////
       vinit_config_write(u, SST1_PCI_SIPROCESS,
        (pciCntrLoad<<SST_SIPROCESS_PCI_CNTR_SHIFT) |
         SST_SIPROCESS_OSC_CNTR_RESET_N | SST_SIPROCESS_OSC_NAND_SEL);

       // Allow oscillator to run...
       siProcess = vinit_config_read(u, SST1_PCI_SIPROCESS);
       vinit_config_write(u, SST1_PCI_SIPROCESS,
        (pciCntrLoad<<SST_SIPROCESS_PCI_CNTR_SHIFT) |
         SST_SIPROCESS_OSC_CNTR_RUN | SST_SIPROCESS_OSC_NAND_SEL);

       // Loop until PCI counter decrements to 0
       cntr = 0 ;
       do {
          ++cntr;
          siProcess = vinit_config_read(u, SST1_PCI_SIPROCESS);
       } while(vinit_poll(u) && (siProcess & SST_SIPROCESS_PCI_CNTR));

       siProcess = vinit_config_read(u, SST1_PCI_SIPROCESS);
       siProcess &= SST_SIPROCESS_OSC_CNTR;
       nandOsc = siProcess;
       if(nandOsc < 3000)
          nandOsc <<= 1; // Running on 66 MHz PCI...
       u->b->nand_tree = nandOsc;

       INIT_PRINTF(("sst1InitInfo(): NAND-tree: %d\n", nandOsc));
    } else {
       ////////////////////////////////
       // Test NOR oscillator tree...
       ////////////////////////////////
       vinit_config_write(u, SST1_PCI_SIPROCESS,
        (pciCntrLoad<<SST_SIPROCESS_PCI_CNTR_SHIFT) |
         SST_SIPROCESS_OSC_CNTR_RESET_N | SST_SIPROCESS_OSC_NOR_SEL);

       // Allow oscillator to run...
       siProcess = vinit_config_read(u, SST1_PCI_SIPROCESS);
       vinit_config_write(u, SST1_PCI_SIPROCESS,
       (pciCntrLoad<<SST_SIPROCESS_PCI_CNTR_SHIFT) |
         SST_SIPROCESS_OSC_CNTR_RUN | SST_SIPROCESS_OSC_NOR_SEL);

       // Loop until PCI counter decrements to 0
       cntr = 0 ;
       do {
          ++cntr;
          siProcess = vinit_config_read(u, SST1_PCI_SIPROCESS);
       } while(vinit_poll(u) && (siProcess & SST_SIPROCESS_PCI_CNTR));

       siProcess = vinit_config_read(u, SST1_PCI_SIPROCESS);
       siProcess &= SST_SIPROCESS_OSC_CNTR;
       norOsc = siProcess;
       if(norOsc < 3000)
          norOsc <<= 1; // Running on 66 MHz PCI...
       u->b->nor_tree = norOsc;

       INIT_PRINTF(("sst1InitInfo(): NOR-tree : %d\n", norOsc));
    }
    return(siProcess);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCalcTClkDelay(struct voodoo_init *u, void *sstbase,
   FxU32 tmuNumber, FxU32 tClkDelay)
{
    (void)sstbase;

   uint32_t texAddr;

   if(vinit_check(u, sstbase) == FXFALSE)
      return(FXFALSE);

   vinit_write(u, sstbase, VINIT_OFFSET(tLOD), 0x0);
   vinit_write(u, sstbase, VINIT_OFFSET(tDetail), 0x0);
   vinit_write(u, sstbase, VINIT_OFFSET(texBaseAddr), 0x0);
   vinit_write(u, sstbase, VINIT_OFFSET(fogMode), 0x0);
   vinit_write(u, sstbase, VINIT_OFFSET(alphaMode), 0x0);
   vinit_write(u, sstbase, VINIT_OFFSET(fbzMode), SST_ENCHROMAKEY);
   vinit_write(u, sstbase, VINIT_OFFSET(fbzColorPath), SST_RGBSEL_TREXOUT | SST_CC_PASS | SST_ENTEXTUREMAP);
   //texAddr = (numTmu<<(21-2)) + (FxU32 *) SST_TEX_ADDRESS(sst);
   texAddr = (0x800000u + (0u << 21));
   vinit_write(u, sstbase, texAddr, 0x0);
   texAddr = (0x800000u + (1u << 21));
   vinit_write(u, sstbase, texAddr, 0x0);
   texAddr = (0x800000u + (2u << 21));
   vinit_write(u, sstbase, texAddr, 0x0);

   vinit_write(u, sstbase, VINIT_TMU(tmuNumber, trexInit1),
      (u->b->tmu_init1[tmuNumber] & ~SST_TEX_TF_CLK_DEL_ADJ) |
      (tClkDelay<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT));

   if(!vinit_cvg_sst1InitIdleFBIWithTimeout(u, sstbase, FXTRUE, 10000))
      return(FXFALSE);

   // Reset pixel stat registers
   vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x3);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0xff0000);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0x00ffff);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0xf0f0f0);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0x0f0f0f);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0x55aa55);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0xaa55aa);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0x5a5a5a);
   vinit_cvg_sst1InitCheckTmuMemConst(u, sstbase, tmuNumber, 0xa5a5a5);

   if(!vinit_cvg_sst1InitIdleFBIWithTimeout(u, sstbase, FXTRUE, 10000))
      return(FXFALSE);

   if(vinit_read(u, sstbase, VINIT_OFFSET(stats.fbiChromaFail)))
      return(FXFALSE);
   else
      return(FXTRUE);
}

static __attribute__((unused, noinline)) void vinit_cvg_sst1InitCheckTmuMemConst(struct voodoo_init *u, void *sstbase, FxU32 tmuNumber,
   FxU32 dataExpect32)
{
    (void)sstbase;

   FxU32 dataExpect6666 = COLOR32TOCOLOR24_6666(dataExpect32);
   FxU32 dataExpect6666To32 = COLOR24_6666TOCOLOR32(dataExpect6666) & 0xffffff;

   vinit_write(u, sstbase, VINIT_OFFSET(chromaKey), dataExpect6666To32);
   vinit_write(u, sstbase, VINIT_OFFSET(chromaRange), dataExpect6666To32 | SST_ENCHROMARANGE |
      SST_CHROMARANGE_BLUE_EX | SST_CHROMARANGE_GREEN_EX |
      SST_CHROMARANGE_RED_EX | SST_CHROMARANGE_BLOCK_OR);

   if(!tmuNumber) {
      vinit_write(u, sstbase, VINIT_OFFSET(textureMode), SST_P8_ARGB6666 | SST_TC_REPLACE | SST_TCA_ZERO);
   } else if(tmuNumber == 1) {
      // Force downstream TMU to passthrough upstream data
      vinit_write(u, sstbase, VINIT_TMU(0, textureMode), SST_P8_ARGB6666 | SST_TC_PASS |
        SST_TCA_PASS);
      vinit_write(u, sstbase, VINIT_TMU(1, textureMode), SST_P8_ARGB6666 | SST_TC_REPLACE |
        SST_TCA_ZERO);
      vinit_write(u, sstbase, VINIT_TMU(2, textureMode), SST_P8_ARGB6666 | SST_TC_REPLACE |
        SST_TCA_ZERO);
   } else {
      // Force downstream TMUs to passthrough upstream data
      vinit_write(u, sstbase, VINIT_TMU(0, textureMode), SST_P8_ARGB6666 | SST_TC_PASS |
        SST_TCA_PASS);
      vinit_write(u, sstbase, VINIT_TMU(1, textureMode), SST_P8_ARGB6666 | SST_TC_PASS |
        SST_TCA_PASS);
      vinit_write(u, sstbase, VINIT_TMU(2, textureMode), SST_P8_ARGB6666 | SST_TC_REPLACE |
        SST_TCA_ZERO);
   }
   // Specify color in palette entry 0...
   //sst->nccTable0[4]=BIT(31) | ((index>>1)<<24) | (palette[index] & 0xffffff);
   vinit_write(u, sstbase, VINIT_OFFSET(nccTable0) + sizeof(FxU32)*(4), BIT(31) | COLOR32TOCOLOR24_6666(dataExpect32));
   vinit_cvg_sst1InitDrawRectUsingTris(u, sstbase, 0, 0, 128);

   return;
}

static __attribute__((unused, noinline)) void vinit_cvg_sst1InitDrawRectUsingTris(struct voodoo_init *u, void *sstbase, FxU32 x, FxU32 y, FxU32 tSize)
{
    (void)sstbase;


   vinit_write(u, sstbase, VINIT_OFFSET(vA.x), (x<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(vA.y), (y<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(vB.x), ((x+tSize)<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(vB.y), (y<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(vC.x), ((x+tSize)<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(vC.y), ((y+tSize)<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(s), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(t), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(w), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(r), (0xff<<SST_XY_INTBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(g), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(b), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(dsdx), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(dtdx), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(dwdx), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(dsdy), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(dtdy), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(dwdy), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(triangleCMD), 0);
   vinit_write(u, sstbase, VINIT_OFFSET(vB.x), (x<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(vB.y), ((y+tSize)<<SST_XY_FRACBITS));
   vinit_write(u, sstbase, VINIT_OFFSET(triangleCMD), 0xFFFFFFFF);
}

static __attribute__((unused, noinline)) void vinit_cvg_sst1InitSetResolution(struct voodoo_init *u, void *sstbase,
                                               struct voodoo_init_timing *sstVideoRez,
                                               FxU32 Banked)
{
    (void)sstbase;


    if(Banked)
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_VIDEO_BUFFER_OFFSET) |
            (sstVideoRez->memOffset << SST_VIDEO_BUFFER_OFFSET_SHIFT) |
            SST_DRAM_BANKING_CONFIG | SST_EN_DRAM_BANKED);
    else
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) & ~SST_VIDEO_BUFFER_OFFSET) |
            (sstVideoRez->memOffset << SST_VIDEO_BUFFER_OFFSET_SHIFT));

    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_TILES_MASK) |
         (((sstVideoRez->tilesInX>>1) & 0xF)<<SST_VIDEO_TILES_IN_X_SHIFT) |
         (((sstVideoRez->tilesInX>>5) & 0x1)<<SST_VIDEO_TILES_IN_X_MSB_SHIFT));

    // u->b must be set previously with a vinit_check(u, )
    // call...
    u->b->fbi_init6 =
      (u->b->fbi_init6 & ~SST_VIDEO_TILES_IN_X_LSB) |
      ((sstVideoRez->tilesInX & 0x1)<<SST_VIDEO_TILES_IN_X_LSB_SHIFT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit6), u->b->fbi_init6);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetVidMode(struct voodoo_init *u, void *sstbase, FxU32 video16BPP)
{
    (void)sstbase;
    int helper = (vinit_getenv(u, ("SSTV2_DEBUGDAC"))) ? 1 : 0;

    if(helper)
        INIT_PRINTF(("sst1InitSetVidMode(): Entered...\n"));

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if((voodoo_ini_has_dac(u->b->ini)) == FXTRUE) {
        return(vinit_mode(u, video16BPP));
    } else {
        if((u->b->original_dac == SST_FBI_DACTYPE_ATT) ||
           (u->b->original_dac == SST_FBI_DACTYPE_TI))
           return(vinit_mode(u, video16BPP));
        else if(u->b->original_dac == SST_FBI_DACTYPE_ICS)
           return(vinit_mode(u, video16BPP));
        else if(u->b->original_dac == SST_FBI_DACTYPE_PROXY)
           return(FXTRUE); /* single board SLI - jeske */
        else
            return(FXFALSE);
    }
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetVidClk(struct voodoo_init *u, void *sstbase, float vidClkFreq)
{
    (void)sstbase;
    struct voodoo_init_clock vidClkTiming;
    int helper = (vinit_getenv(u, ("SSTV2_DEBUGDAC"))) ? 1 : 0;

    if(helper)

        INIT_PRINTF(("sst1InitSetVidClk(): Entered...\n"));

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(vinit_cvg_sst1InitComputeClkParams(u, vidClkFreq, &vidClkTiming) == FXFALSE)
        return(FXFALSE);

    INIT_PRINTF(("sst1InitSetVidClk(): Setting up %.2f MHz Video Clock...\n",
        vidClkFreq));

    if((u->b->original_dac == SST_FBI_DACTYPE_ATT) ||
       (u->b->original_dac == SST_FBI_DACTYPE_TI))
       return(vinit_program(u, CG_INI_VIDEO, &vidClkTiming));
    else if(u->b->original_dac == SST_FBI_DACTYPE_ICS)
       return(vinit_program(u, CG_INI_VIDEO, &vidClkTiming));
    else if(u->b->original_dac == SST_FBI_DACTYPE_PROXY)
       return(FXTRUE); /* single board sli - jeske */
    else
        return(FXFALSE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetGrxClk(struct voodoo_init *u, void *sstbase,
                                             struct voodoo_init_clock *sstGrxClk)
{
    (void)sstbase;
    FxBool retVal = FXFALSE;
    int helper = (vinit_getenv(u, ("SSTV2_DEBUGDAC"))) ? 1 : 0;


    if(helper)
        INIT_PRINTF(("sst1InitSetGrxClk(): Entered...\n"));

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if((voodoo_ini_has_dac(u->b->ini)) == FXTRUE) {
        retVal = vinit_program(u, CG_INI_MEMCLOCK, sstGrxClk);
    } else {
        if((u->b->original_dac == SST_FBI_DACTYPE_ATT) ||
           (u->b->original_dac == SST_FBI_DACTYPE_TI))
           retVal = vinit_program(u, CG_INI_MEMCLOCK, sstGrxClk);
        else if(u->b->original_dac == SST_FBI_DACTYPE_ICS)
           retVal = vinit_program(u, CG_INI_MEMCLOCK, sstGrxClk);
        else if(u->b->original_dac == SST_FBI_DACTYPE_PROXY) {
           /* single board SLI - jeske*/
           FxU32 i;

           /* Reset graphics unit before we change grx clk */
           vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) |
                (SST_GRX_RESET | SST_PCI_FIFO_RESET));
           vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);


           for (i=0;i<u->board_count;i++) {
               if ((i > 0) && (vinit_board_info(u, i) == u->b)) {
                  retVal = vinit_cvg_sst1InitSetGrxClk(u, vinit_board_token(u, i-1),
                       sstGrxClk);
                  break;
               }
           }

           /* Wait for graphics clock to stabilize */
           { int n;
           for(n=0;!u->b->fault && ( n<200000); n++)
             vinit_cvg_sst1InitReturnStatus(u, sstbase);

           /* Unreset PCI FIFO and graphic subsystem */
           vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_RESET);
           vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
           vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
           vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
           }

        }
    }
    if(retVal == FXFALSE)
        return(FXFALSE);

    // Always reset TMUs after a clock change...
    return(vinit_cvg_sst1InitResetTmus(u, sstbase));
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideo(struct voodoo_init *u, void *sstbase,
  int32_t screenResolution, int32_t screenRefresh,
  void *placeHolder)
{
    (void)sstbase;
    FxU32 memSizeInPages;
    struct voodoo_init_timing *videoTiming;
    FxU32 colorBuffs, auxBuffs;

    if(!sstbase)
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(vinit_getenv(u, ("SSTV2_IGNORE_INIT_VIDEO"))) {
        INIT_PRINTF(("WARNING: Ignoring sst1InitVideo()...\n"));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        return(FXTRUE);
    }

    if(!(videoTiming = vinit_cvg_sst1InitFindVideoTimingStruct(u, screenResolution,
      screenRefresh)))
        return(FXFALSE);

    if(u->b->fbi_mem_mb == 1)
      memSizeInPages = 256;
    else if(u->b->fbi_mem_mb == 2)
      memSizeInPages = 512;
    else
      memSizeInPages = 1024;
    if(u->b->sli_detected)
      memSizeInPages <<= 1;

    // Do we have enough memory for the desired resolution?
    if(memSizeInPages > (3 * videoTiming->memOffset)) {
      colorBuffs = 2;
      auxBuffs = 1;
    } else if(memSizeInPages > (2 * videoTiming->memOffset)) {
      colorBuffs = 2;
      auxBuffs = 0;
    } else {
      INIT_PRINTF(("sst1InitVideo(): Insufficient memory available for desired resolution...\n"));
      return(FXFALSE);
    }

    return(vinit_cvg_sst1InitVideoBuffers(u, sstbase, screenResolution, screenRefresh,
      colorBuffs, auxBuffs, (struct voodoo_init_timing *) NULL, FXTRUE));
}

static __attribute__((unused, noinline)) struct voodoo_init_timing* vinit_cvg_sst1InitFindVideoTimingStruct(struct voodoo_init *u, int32_t screenResolution,
                              int32_t screenRefresh)
{
    int32_t screenRez = screenResolution;
    int32_t refreshRate = screenRefresh;
    const char *envp;

    // Override Screen resolution with environment variables
    envp = vinit_getenv(u, ("SSTV2_SCREENREZ"));
    if(envp) {
      FxI32 screenRezEnv = vinit_atoi(u, envp);

      switch(screenRezEnv) {
        case 512256:
          screenRez = GR_RESOLUTION_512x256;
          break;
        case 512:
          screenRez = GR_RESOLUTION_512x384;
          break;
        case 640400:
          screenRez = GR_RESOLUTION_640x400;
          break;
        case 800:
          screenRez = GR_RESOLUTION_800x600;
          break;
        case 856:
          screenRez = GR_RESOLUTION_856x480;
          break;
        case 960:
          screenRez = GR_RESOLUTION_960x720;
          break;
        case 1024:
          screenRez = GR_RESOLUTION_1024x768;
          break;
        default:
          screenRez = GR_RESOLUTION_640x480;
          break;
      }
    }

    // Override Screen resolution with environment variables
    envp = vinit_getenv(u, ("SSTV2_SCREENREFRESH"));
    if(envp) {
      FxI32 refreshRateEnv = vinit_atoi(u, envp);

      switch(refreshRateEnv) {
        case 75:
          refreshRate = GR_REFRESH_75Hz;
          break;
        case 85:
          refreshRate = GR_REFRESH_85Hz;
          break;
        case 120:
          refreshRate = GR_REFRESH_120Hz;
          break;
        default:
          refreshRate = GR_REFRESH_60Hz;
          break;
      }
    }

    switch(screenRez) {

        case(GR_RESOLUTION_512x256):
          return(vinit_timing(u, &vinit_cvg_timing_512X256_60));
          break;

        case(GR_RESOLUTION_512x384):
          envp = vinit_getenv(u, ("SSTV2_REFRESH_512x384"));
          if(envp)
            refreshRate = vinit_cvg_sst1InitConvertRefreshRate(u,  vinit_atoi(u, envp) );

          if(refreshRate == GR_REFRESH_120Hz)
             return(vinit_timing(u, &vinit_cvg_timing_512X384_120));
          else if(refreshRate == GR_REFRESH_85Hz) {
             if(u->b->sli_detected)
                return(vinit_timing(u, &vinit_cvg_timing_512X384_85_NOSCANDOUBLE));
             else
                return(vinit_timing(u, &vinit_cvg_timing_512X384_85));
          } else if(refreshRate == GR_REFRESH_75Hz) {
             if(u->b->sli_detected)
                return(vinit_timing(u, &vinit_cvg_timing_512X384_75_NOSCANDOUBLE));
             else
                return(vinit_timing(u, &vinit_cvg_timing_512X384_75));
          } else {
             if(u->b->sli_detected)
                return(vinit_timing(u, &vinit_cvg_timing_512X384_72));
             else
                return(vinit_timing(u, &vinit_cvg_timing_512X384_60));
          }
          break;

        case(GR_RESOLUTION_640x400):
          envp = vinit_getenv(u, ("SSTV2_REFRESH_640x400"));
          if(envp)
            refreshRate = vinit_cvg_sst1InitConvertRefreshRate(u,  vinit_atoi(u, envp) );

          if(refreshRate == GR_REFRESH_120Hz)
             return(vinit_timing(u, &vinit_cvg_timing_640X400_120));
          else if(refreshRate == GR_REFRESH_85Hz)
             return(vinit_timing(u, &vinit_cvg_timing_640X400_85));
          else if(refreshRate == GR_REFRESH_75Hz)
             return(vinit_timing(u, &vinit_cvg_timing_640X400_75));
          else
             return(vinit_timing(u, &vinit_cvg_timing_640X400_70));
          break;

        case(GR_RESOLUTION_640x480):
          envp = vinit_getenv(u, ("SSTV2_REFRESH_640x480"));
          if(envp)
            refreshRate = vinit_cvg_sst1InitConvertRefreshRate(u,  vinit_atoi(u, envp) );

          if(refreshRate == GR_REFRESH_120Hz)
             return(vinit_timing(u, &vinit_cvg_timing_640X480_120));
          else if(refreshRate == GR_REFRESH_85Hz)
             return(vinit_timing(u, &vinit_cvg_timing_640X480_85));
          else if(refreshRate == GR_REFRESH_75Hz)
             return(vinit_timing(u, &vinit_cvg_timing_640X480_75));
          else
             return(vinit_timing(u, &vinit_cvg_timing_640X480_60));
          break;

        case(GR_RESOLUTION_800x600):
          envp = vinit_getenv(u, ("SSTV2_REFRESH_800x600"));
          if(envp)
            refreshRate = vinit_cvg_sst1InitConvertRefreshRate(u,  vinit_atoi(u, envp) );

          if(refreshRate == GR_REFRESH_120Hz)
             return(vinit_timing(u, &vinit_cvg_timing_800X600_120));
          else if(refreshRate == GR_REFRESH_85Hz)
             return(vinit_timing(u, &vinit_cvg_timing_800X600_85));
          else if(refreshRate == GR_REFRESH_75Hz)
             return(vinit_timing(u, &vinit_cvg_timing_800X600_75));
          else
             return(vinit_timing(u, &vinit_cvg_timing_800X600_60));
          break;

        case(GR_RESOLUTION_856x480):
          return(vinit_timing(u, &vinit_cvg_timing_856X480_60));
          break;

        case(GR_RESOLUTION_960x720):
          envp = vinit_getenv(u, ("SSTV2_REFRESH_960x720"));
          if(envp)
            refreshRate = vinit_cvg_sst1InitConvertRefreshRate(u,  vinit_atoi(u, envp) );

          if(refreshRate == GR_REFRESH_85Hz)
             return(vinit_timing(u, &vinit_cvg_timing_960X720_85));
          else if(refreshRate == GR_REFRESH_75Hz)
             return(vinit_timing(u, &vinit_cvg_timing_960X720_75));
          else
             return(vinit_timing(u, &vinit_cvg_timing_960X720_60));
          break;

        case(GR_RESOLUTION_1024x768):
          envp = vinit_getenv(u, ("SSTV2_REFRESH_1024x768"));
          if(envp)
            refreshRate = vinit_cvg_sst1InitConvertRefreshRate(u,  vinit_atoi(u, envp) );

          if(refreshRate == GR_REFRESH_85Hz)
             return(vinit_timing(u, &vinit_cvg_timing_1024X768_85));
          else if(refreshRate == GR_REFRESH_75Hz)
             return(vinit_timing(u, &vinit_cvg_timing_1024X768_75));
          else
             return(vinit_timing(u, &vinit_cvg_timing_1024X768_60));
          break;

#ifdef H3D
        /*  In the following cases, sli can't handle line doubled LD modes  */
        /*  therefore, we need to return a non-line doubled mode if we're   */
        /*  sli-ing                                                         */

        case (GR_RESOLUTION_640x240_AUTOFLIPPED):
        case (GR_RESOLUTION_640x480_AUTOFLIPPED):
          if (u->b->sli_detected)
            return(vinit_timing(u, &vinit_cvg_timing_640X960_60));
          else
            return(vinit_timing(u, &vinit_cvg_timing_640X960LD_60));
          break;

        case (GR_RESOLUTION_800x300_AUTOFLIPPED):
        case (GR_RESOLUTION_800x600_AUTOFLIPPED):
          if (u->b->sli_detected)
            return(vinit_timing(u, &vinit_cvg_timing_800X630_60));
          else
            return(vinit_timing(u, &vinit_cvg_timing_800X1200LD_45));
          break;

        case (GR_RESOLUTION_960x360_AUTOFLIPPED):
        case (GR_RESOLUTION_960x720_AUTOFLIPPED):
          if (u->b->sli_detected)
            return(vinit_timing(u, &vinit_cvg_timing_960X742_60));
          else
            return((struct voodoo_init_timing *) NULL);
          break;

        case (GR_RESOLUTION_1024x384_AUTOFLIPPED):
        case (GR_RESOLUTION_1024x768_AUTOFLIPPED):
          if (u->b->sli_detected)
            return(vinit_timing(u, &vinit_cvg_timing_1024X768_60));
          else
            return((struct voodoo_init_timing *) NULL);
          break;

#endif

        default:
          INIT_PRINTF(("sst1InitFindVideoTimingStruc(): Unsupported Resolution...\n"));
          return((struct voodoo_init_timing *) NULL);
          break;
    }
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoShutdown(struct voodoo_init *u, void *sstbase,
                                                 FxBool switchPassThruToVGA)
{
    (void)sstbase;


   if(!vinit_check(u, sstbase))
      return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
      return(FXFALSE);

   vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~(SST_VIDEO_DATA_OE_EN |
      SST_VIDEO_DCLK_OE_EN | SST_VIDEO_HVSYNC_OE_EN)) | SST_VIDEO_BLANK_EN);
   vinit_cvg_sst1InitReturnStatus(u, sstbase);
   vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) & ~(
     SST_VIDEO_CLK_SLAVE_OE_EN | SST_VID_CLK_2X_OUT_OE_EN));
   vinit_cvg_sst1InitReturnStatus(u, sstbase);

   if(switchPassThruToVGA == FXTRUE)
      // 2D/VGA now owns monitor...
      vinit_cvg_sst1InitVgaPassCtrl(u, sstbase, 1);

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetClkDelays(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
   FxU32 tf0_clkdel, tf1_clkdel, tf2_clkdel, ft_clkdel;

   const char *envp;
   int i;

   if(u->b->board_id == 0x3) {
      // Early 4-layer 4220 board -- Runs at 83 MHz by default...
      if(u->b->grx_mhz <= 80) {
         ft_clkdel = 0x5;
         tf0_clkdel = 0x7;
         tf1_clkdel = 0x8;
         tf2_clkdel = 0x8;
      } else {
         ft_clkdel = 0x4;
         tf0_clkdel = 0x6;
         tf1_clkdel = 0x7;
         tf2_clkdel = 0x7;
      }
      goto setDelays;
   }

   if(vinit_getenv(u, ("SSTV2_IGNORE_CLKDELAYS"))) {
      INIT_PRINTF(("sst1InitSetClkDelays() WARNING: Bypassing dynamic clock delay detection...\n"));
      ft_clkdel = 0x4;
      tf0_clkdel = 0x6;
      tf1_clkdel = 0x6;
      tf2_clkdel = 0x6;
      goto setDelays;
   }

   // FT Clock Delay...
   if(u->b->nand_tree < 5000)
      // Account for very slow processes...
      ft_clkdel = 0x3;
   else
      ft_clkdel = 0x4;

   {
     const char
       *tf2Str = vinit_getenv(u, "SSTV2_INIT_TF2_RESET_DELAY"),
       *tf1Str = vinit_getenv(u, "SSTV2_INIT_TF1_RESET_DELAY"),
       *tf0Str = vinit_getenv(u, "SSTV2_INIT_TF0_RESET_DELAY");
     const FxU32
       tf2 = ((tf2Str == NULL) ? 11 : vinit_atoi(u, tf2Str)),
       tf1 = ((tf1Str == NULL) ? 11 : vinit_atoi(u, tf1Str)),
       tf0 = ((tf0Str == NULL) ?  9 : vinit_atoi(u, tf0Str));

     // TF2 Clock Delay...
     if(u->b->tmus > 2) {
       if(vinit_cvg_sst1InitCalcTClkDelay(u, sstbase, 2, tf2) == FXTRUE)
         // Test failed.  Fast process TMUs...
         tf2_clkdel = 0x7;
       else
         tf2_clkdel = 0x6;
     } else
       tf2_clkdel = 0x6;

     // TF1 Clock Delay...
     if(u->b->tmus > 1) {
       if(vinit_cvg_sst1InitCalcTClkDelay(u, sstbase, 1, tf1) == FXTRUE)
         // Test failed.  Fast process TMUs...
         tf1_clkdel = 0x7;
       else
         tf1_clkdel = 0x6;
     } else
       tf1_clkdel = 0x6;

     // Reset FBI & TMU, and put TF1 clock delay value back to default...
     if(vinit_cvg_sst1InitResetTmus(u, sstbase) == FXFALSE) {
       INIT_PRINTF(("sst1InitSetClkDelays() ERROR(1): Could not reset TMUs...\n"));
       return(FXFALSE);
     }

     // TF0 Clock Delay...
     if(vinit_cvg_sst1InitCalcTClkDelay(u, sstbase, 0, tf0) == FXTRUE)
       // Test failed.  Fast process TMUs...
       tf0_clkdel = 0x7;
     else
       tf0_clkdel = 0x6;
   }

   // Reset FBI & TMU, and put TF0 clock delay value back to default...
   if(vinit_cvg_sst1InitResetTmus(u, sstbase) == FXFALSE) {
      INIT_PRINTF(("sst1InitSetClkDelays() ERROR(2): Could not reset TMUs...\n"));
      return(FXFALSE);
   }

   // Adjust for lower frequencies...
   if(u->b->grx_mhz < 80) {
      ft_clkdel++;
      tf0_clkdel++;
      tf1_clkdel++;
      tf2_clkdel++;
   }

setDelays:

   // Override with environment variables
   envp = vinit_getenv(u, ("SSTV2_FT_CLKDEL"));
   if(envp && (ini_scan(envp, "%i", &i) == 1))
     ft_clkdel = i;
   envp = vinit_getenv(u, ("SSTV2_TF0_CLKDEL"));
   if(envp && (ini_scan(envp, "%i", &i) == 1))
     tf0_clkdel = i;
   envp = vinit_getenv(u, ("SSTV2_TF1_CLKDEL"));
   if(envp && (ini_scan(envp, "%i", &i) == 1))
     tf1_clkdel = i;
   envp = vinit_getenv(u, ("SSTV2_TF2_CLKDEL"));
   if(envp && (ini_scan(envp, "%i", &i) == 1))
     tf2_clkdel = i;

   INIT_PRINTF(("sst1InitSetClkDelays(): Setting FBI-to-TREX clock delay to 0x%x...\n", ft_clkdel));
   INIT_PRINTF(("sst1InitSetClkDelays(): Setting TREX#0 TREX-to-FBI clock delay to 0x%x\n",
       tf0_clkdel));
   INIT_PRINTF(("sst1InitSetClkDelays(): Setting TREX#1 TREX-to-FBI clock delay to 0x%x\n",
       tf1_clkdel));
   INIT_PRINTF(("sst1InitSetClkDelays(): Setting TREX#2 TREX-to-FBI clock delay to 0x%x\n",
       tf2_clkdel));

   vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & ~SST_FT_CLK_DEL_ADJ) |
       (ft_clkdel << SST_FT_CLK_DEL_ADJ_SHIFT));
   vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

   u->b->tmu_init1[0] = (u->b->tmu_init1[0] &
       ~SST_TEX_TF_CLK_DEL_ADJ) | (tf0_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
   u->b->tmu_init1[1] = (u->b->tmu_init1[1] &
       ~SST_TEX_TF_CLK_DEL_ADJ) | (tf1_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
   u->b->tmu_init1[2] = (u->b->tmu_init1[2] &
       ~SST_TEX_TF_CLK_DEL_ADJ) | (tf2_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);

    // Calling sst1InitResetTmus() will put the new trexinit values in the
    // TMUs, as well as reset FBI and TMU...
   if(vinit_cvg_sst1InitResetTmus(u, sstbase) == FXFALSE) {
      INIT_PRINTF(("sst1InitSetClkDelays() ERROR(3): Could not reset TMUs...\n"));
      return(FXFALSE);
   }
   if (!u->b->fault) {
       u->b->ft_clkdel = ft_clkdel;
       u->b->tf_clkdel[0] = tf0_clkdel;
       u->b->tf_clkdel[1] = tf1_clkdel;
       u->b->tf_clkdel[2] = tf2_clkdel;
   }
   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitMonitorDetect(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;

   FxU32 gammaArray[32];
   FxU32 j, k;
   FxU32 gammaCorrectConstant = 0x5c;
   const char *envp;

   if(!vinit_check(u, sstbase))
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   /* check to see if we are a single board SLI slave, and if
    * so, then don't detect a monitor - jeske
    */
   //if (u->b->singleBrdSLISlave) {
   //   u->b->monitor = 0;
   //   return (FXTRUE);
   // }

   envp = vinit_getenv(u, ("SSTV2_MDETECT_CONST"));
   if(envp && (ini_scan(envp, "%i", &j) == 1)) {
     gammaCorrectConstant = j;
     INIT_PRINTF(("sst1InitMonitorDetect(): Using value 0x%x for constant gamma value...\n", gammaCorrectConstant));
   }

   // Force gamma to always output clearColor value...
   for(j=0;!u->b->fault && ( j<32); j++)
       gammaArray[j] = gammaCorrectConstant;
       //gammaArray[j] = 0xff; // 0xff never detects monitor...
       //gammaArray[j] = 0x0;  // 0x0 always detects monitor...
   vinit_cvg_sst1InitGammaTable(u, sstbase, 32, gammaArray, gammaArray, gammaArray);

   // Wait for for monitor to sync...
   vinit_cvg_sst1InitIdle(u, sstbase);
   for(k=0;!u->b->fault && ( k<(u->b->video_refresh>>2)); k++) {
      // Wait for inactive vsync...
      do {
          j = vinit_read(u, sstbase, VINIT_OFFSET(status));
      } while(vinit_poll(u) && !(j & SST_VRETRACE));

      // Wait for active vsync
      do {
          j = vinit_read(u, sstbase, VINIT_OFFSET(status));
      } while(vinit_poll(u) && (j & SST_VRETRACE));
   }

   while(vinit_poll(u)) {
      FxU32 firstInit6 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit6)) & SST_GPIO_3;
      FxU32 hvRetrace = vinit_read(u, sstbase, VINIT_OFFSET(hvRetrace));
      FxU32 vBeam = hvRetrace & 0x1fff;
      FxU32 hBeam = (hvRetrace>>16) & 0x7ff;
      FxU32 secondInit6 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit6)) & SST_GPIO_3;

      if((vBeam > (vinit_current_timing(u)->vBackPorch + 10)) &&
         (vBeam < (vinit_current_timing(u)->vBackPorch +
                   u->b->video_height - 10)) &&
         (hBeam > (vinit_current_timing(u)->hBackPorch +
                   vinit_current_timing(u)->hSyncOn + 10)) &&
         (hBeam < (vinit_current_timing(u)->hBackPorch +
                   vinit_current_timing(u)->hSyncOn +
                   u->b->video_width - 10))) {
            if(firstInit6 == secondInit6) {
               if(firstInit6)
                  u->b->monitor = 1;
               else
                  u->b->monitor = 0;
               break;
            }
      }
   }

   // Override with environment variable...
   envp = vinit_getenv(u, ("SSTV2_MDETECT"));
   if(envp)
      u->b->monitor = (vinit_atoi(u, envp)) ? 1 : 0;

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitAllocBuffersDirect(struct voodoo_init *u, void *sstbase, FxU32 nColorBuffs, FxU32 nAuxBuffs)
{
    (void)sstbase;

   FxU32 nCol = nColorBuffs;
   FxU32 nAux = nAuxBuffs;

   if(!vinit_check(u, sstbase))
       return(FXFALSE);

   // Setup buffer management...
   if(nCol == 2 && nAux == 0)
     vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) & ~SST_BUFFER_ALLOC) |
       SST_BUFFER_ALLOC_2C0Z);
   else if(nCol == 2 && nAux == 1)
     vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) & ~SST_BUFFER_ALLOC) |
       SST_BUFFER_ALLOC_2C1Z);
   else if(nCol == 3 && nAux == 0)
     vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) & ~SST_BUFFER_ALLOC) |
       SST_BUFFER_ALLOC_3C0Z);
   else if(nCol == 3 && nAux == 1)
     vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) & ~SST_BUFFER_ALLOC) |
       SST_BUFFER_ALLOC_3C1Z);
   else {
     INIT_PRINTF(("sst1InitAllocBuffers(): Unsupported Color/Aux buffer combination (%d/%d)\n",
                  nCol, nAux));
     return(FXFALSE);
   }
   vinit_cvg_sst1InitReturnStatus(u, sstbase);

   return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitAllocBuffers(struct voodoo_init *u, void *sstbase, FxU32 nColorBuffs, FxU32 nAuxBuffs)
{
    (void)sstbase;

   FxBool retVal;

   if(!vinit_check(u, sstbase))
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   retVal = vinit_cvg_sst1InitAllocBuffersDirect(u, sstbase,
                                       nColorBuffs, nAuxBuffs);

   if (retVal && u->b->sli_detected) {
     /* NB: When writing to the slave we need to make sure that it does
      * not have a client callback installed.
      */
     FxSet32Proc saveProc = u->set32;
     u->set32 = NULL;

     vinit_cvg_sst1InitAllocBuffersDirect(u, u->slave,
                                nColorBuffs, nAuxBuffs);

     u->set32 = saveProc;
   }

   return retVal;
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoBuffers(struct voodoo_init *u, void *sstbase,
  int32_t screenResolution, int32_t screenRefresh,
  FxU32 nColorBuffs, FxU32 nAuxBuffs, struct voodoo_init_timing *altVideoTiming,
  FxBool switchPassThru)
{
    (void)sstbase;
    FxU32 n, vtmp;

    struct voodoo_init_timing *sstVideoRez;
    FxU32 video16BPP;
    FxU32 memFifoLwm, memFifoHwm, pciFifoLwm;
    FxU32 vInClkDel, vOutClkDel;
    FxU32 tf0_clkdel, tf1_clkdel, tf2_clkdel;
    FxU32 ft_clkdel, memSizeInPages;
    FxU32 nCol, nAux, miscCtrl;
    int memFifoEntries;
#ifndef DIRECTX
    float vidClkFreq;
#endif
    const char *envp;
    int envval;

    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    if(vinit_getenv(u, ("SSTV2_IGNORE_INIT_VIDEO"))) {
        INIT_PRINTF(("WARNING: Ignoring sst1InitVideo()...\n"));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        return(FXTRUE);
    }

    if(altVideoTiming && !vinit_getenv(u, ("SSTV2_SCREENREZ")) &&
       !vinit_getenv(u, ("SSTV2_SCREENREFRESH")))
         sstVideoRez = altVideoTiming;
    else {
       if(!(sstVideoRez = vinit_cvg_sst1InitFindVideoTimingStruct(u, screenResolution,
         screenRefresh)))
           return(FXFALSE);
    }

    nCol = nColorBuffs;
    nAux = nAuxBuffs;

    // Disallow unsupported buffer combinations...
    if(nCol < 2 || nCol > 3 || nAux > 1)
      return(FXFALSE);

    if(u->b->fbi_mem_mb == 1)
      memSizeInPages = 256;
    else if(u->b->fbi_mem_mb == 2)
      memSizeInPages = 512;
    else
      memSizeInPages = 1024;
    if(u->b->sli_detected)
      memSizeInPages <<= 1;

    // To be compatible with Voodoo1, if there is enough memory to
    // allocate an aux buffer, then do it...
    if(nCol == 2 && nAux == 0) {
       if(memSizeInPages > (3 * sstVideoRez->memOffset)) {
          INIT_PRINTF(("sst1InitVideo(): Allocating 1 Aux Buffer for SST-1 Compatibility...\n"));
          nAux++;
       }
    }

    envp = vinit_getenv(u, ("SSTV2_ALLOC_COLOR"));
    if(envp)
      nCol = vinit_atoi(u, envp);
    envp = vinit_getenv(u, ("SSTV2_ALLOC_AUX"));
    if(envp)
      nAux = vinit_atoi(u, envp);

    // Disallow unsupported buffer combinations (from environment vars)...
    if(nCol < 2 || nCol > 3 || nAux > 1)
      return(FXFALSE);

    //
    // Do we have enough memory for the desired resolution?
    //
    if(memSizeInPages < ((nCol + nAux) * sstVideoRez->memOffset)) {
      INIT_PRINTF(("sst1InitVideo(): Insufficient memory available for desired resolution.\n"));
      return(FXFALSE);
    }
    envp = vinit_getenv(u, ("SSTV2_VIDEO_24BPP"));
    if(envp)
        u->b->video16 = (vinit_atoi(u, envp)) ^ 0x1;
    else {
        u->b->video16 = 0;

        if(u->b->video16 && (sstVideoRez->video16BPPIsOK ==
           FXFALSE))
               u->b->video16 = 0;
        if(!u->b->video16 && (sstVideoRez->video24BPPIsOK ==
           FXFALSE))
               u->b->video16 = 1;

        if(altVideoTiming == (struct voodoo_init_timing *) NULL) {
            // Determine when cannot output 24bpp video...
            // Cannot run at high frequencies across SLI connector...
            if(u->b->sli_detected &&
              sstVideoRez->clkFreq24bpp > 90.0F)
               u->b->video16 = 1;
        }
    }
    video16BPP = u->b->video16;

    // Reset Video Refresh Unit
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);

    // Setup SST video timing registers
    envp = vinit_getenv(u, ("SSTV2_HSYNC"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1) ) {
        INIT_PRINTF(("sst1InitVideo(): Using SST_HSYNC=0x%x\n", vtmp));
        vinit_write(u, sstbase, VINIT_OFFSET(hSync), vtmp);
    } else
        vinit_write(u, sstbase, VINIT_OFFSET(hSync), ((sstVideoRez->hSyncOff << SST_VIDEO_HSYNC_OFF_SHIFT) |
                      (sstVideoRez->hSyncOn << SST_VIDEO_HSYNC_ON_SHIFT)));
    envp = vinit_getenv(u, ("SSTV2_VSYNC"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1) ) {
        INIT_PRINTF(("sst1InitVideo(): Using SST_VSYNC=0x%x\n", vtmp));
        vinit_write(u, sstbase, VINIT_OFFSET(vSync), vtmp);
    } else
        vinit_write(u, sstbase, VINIT_OFFSET(vSync), ((sstVideoRez->vSyncOff << SST_VIDEO_VSYNC_OFF_SHIFT) |
                      (sstVideoRez->vSyncOn << SST_VIDEO_VSYNC_ON_SHIFT)));
    envp = vinit_getenv(u, ("SSTV2_BACKPORCH"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1) ) {
        INIT_PRINTF(("sst1InitVideo(): Using SST_BACKPORCH=0x%x\n", vtmp));
        vinit_write(u, sstbase, VINIT_OFFSET(backPorch), vtmp);
    } else
        vinit_write(u, sstbase, VINIT_OFFSET(backPorch),
                     ((sstVideoRez->vBackPorch << SST_VIDEO_VBACKPORCH_SHIFT) |
                      (sstVideoRez->hBackPorch << SST_VIDEO_HBACKPORCH_SHIFT)));
    envp = vinit_getenv(u, ("SSTV2_DIMENSIONS"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1) ) {
        INIT_PRINTF(("sst1InitVideo(): Using SST_DIMENSIONS=0x%x\n", vtmp));
        sstVideoRez->yDimension = (vtmp >>  SST_VIDEO_YDIM_SHIFT) & 0x3ff;
        sstVideoRez->xDimension = vtmp & 0x3ff;
    }
    if (!vinit_video_extent(u, sstVideoRez, nCol, nAux)) return FXFALSE;
    vinit_write(u, sstbase, VINIT_OFFSET(videoDimensions),
                     ((sstVideoRez->yDimension << SST_VIDEO_YDIM_SHIFT) |
                      ((sstVideoRez->xDimension-1) << SST_VIDEO_XDIM_SHIFT)));
    envp = vinit_getenv(u, ("SSTV2_MEMOFFSET"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1) ) {
        INIT_PRINTF(("sst1InitVideo(): Using video memOffset=0x%x\n", vtmp));
        sstVideoRez->memOffset = vtmp;
    }
    envp = vinit_getenv(u, ("SSTV2_TILESINX"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1) ) {
        INIT_PRINTF(("sst1InitVideo(): Using video tilesInX=0x%x\n", vtmp));
        sstVideoRez->tilesInX = vtmp;
    }

    if (!vinit_video_extent(u, sstVideoRez, nCol, nAux)) return FXFALSE;
    // Update info structure
    u->b->video_width = sstVideoRez->xDimension;
    u->b->video_height = sstVideoRez->yDimension;
    u->b->video_refresh = sstVideoRez->refreshRate;
    u->b->ncol = nCol;
    u->b->naux = nAux;
    u->b->video_memoffset = sstVideoRez->memOffset;
    u->b->video_tiles = sstVideoRez->tilesInX;
    u->selected = sstVideoRez;

    // Setup SST memory mapper for desired resolution
    if(u->b->fbi_mem_mb == 4)
        vinit_cvg_sst1InitSetResolution(u, sstbase, sstVideoRez, 1);
    else
        vinit_cvg_sst1InitSetResolution(u, sstbase, sstVideoRez, 0);

    // Calculate graphics clock frequency
    if(vinit_cvg_sst1InitCalcGrxClk(u, sstbase) == FXFALSE)
        return(FXFALSE);

    // Setup video fifo
    // NOTE: Lower values for the video fifo threshold improve video fifo
    // underflow problems
    envp = vinit_getenv(u, ("SSTV2_VFIFO_THRESH"));
    if(envp) {
        envval = vinit_atoi(u, vinit_getenv(u, ("SSTV2_VFIFO_THRESH")));
        INIT_PRINTF(("sst1InitVideo(): Overriding Default Video Fifo Threshold %d and Storing %d\n",
            sstVideoRez->vFifoThreshold, envval));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & ~SST_VIDEO_FIFO_THRESH) |
            ((uint32_t)envval << SST_VIDEO_FIFO_THRESH_SHIFT));
    } else {
        FxU32 vFifoThresholdVal = sstVideoRez->vFifoThreshold;

        if(u->b->grx_mhz < 45)
            // Lower threshold value for slower graphics clocks
            vFifoThresholdVal = sstVideoRez->vFifoThreshold - 4;

        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & ~SST_VIDEO_FIFO_THRESH) |
            (vFifoThresholdVal << SST_VIDEO_FIFO_THRESH_SHIFT));
    }

    INIT_PRINTF(("sst1InitVideo() Setting up video for resolution (%d, %d), Refresh:%d Hz...\n",
        sstVideoRez->xDimension, sstVideoRez->yDimension,
        sstVideoRez->refreshRate));
    INIT_PRINTF(("sst1InitVideo(): Video Fifo Threshold = %d\n",
        (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & SST_VIDEO_FIFO_THRESH) >>
         SST_VIDEO_FIFO_THRESH_SHIFT));

    // Initialize Y-Origin
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & ~SST_YORIGIN_TOP) |
        ((sstVideoRez->yDimension - 1) << SST_YORIGIN_TOP_SHIFT));

    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    memFifoLwm = 23;
    envp = vinit_getenv(u, ("SSTV2_MEMFIFO_LWM"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
      memFifoLwm = vtmp;
    memFifoHwm = 54;
    envp = vinit_getenv(u, ("SSTV2_MEMFIFO_HWM"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
      memFifoHwm = vtmp;
    pciFifoLwm = 13;
    envp = vinit_getenv(u, ("SSTV2_PCIFIFO_LWM"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
      pciFifoLwm = vtmp;
    INIT_PRINTF(("sst1InitVideo(): pciFifoLwm:%d  memFifoLwm:%d  memFifoHwm:%d\n",
        pciFifoLwm, memFifoLwm, memFifoHwm));

    // Setup Memory FIFO
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) &
      ~(SST_MEM_FIFO_ROW_BASE | SST_MEM_FIFO_ROW_ROLL | SST_MEM_FIFO_LWM));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    if(u->b->fbi_mem_mb == 1)
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) |
          (0xff << SST_MEM_FIFO_ROW_ROLL_SHIFT));
    else if (u->b->fbi_mem_mb == 2)
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) |
          (0x1ff << SST_MEM_FIFO_ROW_ROLL_SHIFT));
    else
        // 4 MBytes frame buffer memory...
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) |
          (0x3ff << SST_MEM_FIFO_ROW_ROLL_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Setup buffer management...
    if(vinit_cvg_sst1InitAllocBuffers(u, sstbase, nCol, nAux) == FXFALSE)
       return(FXFALSE);

    INIT_PRINTF(("sst1InitVideo(): Allocating %d Color Buffers and %d Aux Buffer(s)...\n",
                 u->b->ncol, u->b->naux));
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) |
        (((nCol+nAux)*sstVideoRez->memOffset) << SST_MEM_FIFO_ROW_BASE_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit4), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit4)) |
      (memFifoLwm << SST_MEM_FIFO_LWM_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Set PCI FIFO LWM
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~SST_PCI_FIFO_LWM) |
            (pciFifoLwm << SST_PCI_FIFO_LWM_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Enable Memory Fifo...
    envp = vinit_getenv(u, ("SSTV2_MEMFIFO"));
    if(envp)
        n = vinit_atoi(u, envp);
    else
        n = 1;

    if(n) {
        u->b->memory_fifo = 1;
        memFifoEntries = (65536 - (int)
          (((int) (memSizeInPages - 1) -
            (int) ((nCol+nAux) * sstVideoRez->memOffset)) * 512)) >> 5;
        if(memFifoEntries <= 256)
          memFifoEntries = 0x100; // max. memory fifo size...
        else if(memFifoEntries >= 2048) {
          INIT_PRINTF(("sst1InitVideo(): Invalid memFifoEntries 0x%x\n",
            memFifoEntries));
          return(FXFALSE);
        }
        envp = vinit_getenv(u, ("SSTV2_MEMFIFO_ENTRIES"));
        if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
          memFifoEntries = vtmp;
        INIT_PRINTF(("sst1InitVideo(): Enabling Memory FIFO (Entries=%d)...\n",
            65536 - ((uint32_t)memFifoEntries << 5)));

        u->b->memfifo_status_lwm = ((uint32_t)memFifoEntries << 5) | 0x1f;
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit0)) & ~(SST_MEM_FIFO_EN |
            SST_MEM_FIFO_HWM | SST_PCI_FIFO_LWM | SST_MEM_FIFO_BURST_HWM)) |
            ((uint32_t)memFifoEntries << SST_MEM_FIFO_HWM_SHIFT) |
            (pciFifoLwm << SST_PCI_FIFO_LWM_SHIFT) |
            (memFifoHwm << SST_MEM_FIFO_BURST_HWM_SHIFT) |
            SST_MEM_FIFO_EN);
        INIT_PRINTF(("sst1InitVideo(): Setting memory FIFO LWM to 0x%x (%d)\n",
            u->b->memfifo_status_lwm,
            u->b->memfifo_status_lwm));
    }

    vInClkDel = 1;
    envp = vinit_getenv(u, ("SSTV2_VIN_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
      vInClkDel = vtmp;

    vOutClkDel = 0;
    envp = vinit_getenv(u, ("SSTV2_VOUT_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
      vOutClkDel = vtmp;

    INIT_PRINTF(("sst1InitVideo(): vInClkDel=0x%x  vOutClkDel=0x%x\n",

        vInClkDel, vOutClkDel));

    // Setup miscellaneous control
    miscCtrl = 0;
    if(sstVideoRez->miscCtrl & BIT(0))
      miscCtrl |= SST_SCAN_DOUBLE_HORIZ;
    if(sstVideoRez->miscCtrl & BIT(1))
      miscCtrl |= SST_SCAN_DOUBLE_VERT;
    if(sstVideoRez->miscCtrl & BIT(2))
      miscCtrl |= SST_INVERT_HSYNC;
    if(sstVideoRez->miscCtrl & BIT(3))
      miscCtrl |= SST_INVERT_VSYNC;

    // Drive dac output signals and select input video clock
    if(video16BPP) {
        INIT_PRINTF(("sst1InitVideo(): Setting 16BPP video mode...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_MASK) |
            (SST_VIDEO_DATA_OE_EN |
             SST_VIDEO_BLANK_OE_EN |
             SST_VIDEO_HVSYNC_OE_EN |
             SST_VIDEO_DCLK_OE_EN |
             SST_VIDEO_VID_CLK_2X |
             (vInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
             (vOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
             SST_VIDEO_VCLK_SEL));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) | miscCtrl);
    } else {
        INIT_PRINTF(("sst1InitVideo(): Setting 24BPP video mode...\n"));
#if 0
        // Old clock settings -- probably use for true 24-bit dac output
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_MASK) |
            (SST_VIDEO_DATA_OE_EN |
             SST_VIDEO_BLANK_OE_EN |
             SST_VIDEO_HVSYNC_OE_EN |
             SST_VIDEO_DCLK_OE_EN |
             SST_VIDEO_VID_CLK_2X |
             SST_VIDEO_VCLK_DIV2 |
             (vInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
             (vOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
             SST_VIDEO_24BPP_EN));
#else
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_MASK) |
            (SST_VIDEO_DATA_OE_EN |
             SST_VIDEO_BLANK_OE_EN |
             SST_VIDEO_HVSYNC_OE_EN |
             SST_VIDEO_DCLK_OE_EN |
             // SST_VIDEO_VID_CLK_2X | // BIT(17)
             // SST_VIDEO_VCLK_DIV2 |  // MUX select 0x1
             (0x0 << SST_VIDEO_VCLK_SEL_SHIFT) | // MUX select 0x0
             (vInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
             (vOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
             SST_VIDEO_24BPP_EN));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) |
          SST_VIDEO_CLK_SLAVE_OE_EN | SST_VID_CLK_2X_OUT_OE_EN |
          SST_VID_CLK_DAC_DATA16_SEL | miscCtrl);
#endif
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        if(!vinit_getenv(u, ("SSTV2_VIDEO_FILTER_DISABLE"))) {
            vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_FILTER_EN);
            envp = vinit_getenv(u, ("SSTV2_VIDEO_FILTER_THRESHOLD"));
            if(envp && (ini_scan(envp, "%i", &vtmp) == 1)) {
                INIT_PRINTF(("sst1InitVideo(): Setting Video Filtering Treshold to 0x%x...\n", vtmp));
                vinit_write(u, sstbase, VINIT_OFFSET(videoFilterRgbThreshold), vtmp);
            } else
                // vinit_write(u, sstbase, VINIT_OFFSET(videoFilterRgbThreshold), 0x180c18);
                vinit_write(u, sstbase, VINIT_OFFSET(videoFilterRgbThreshold), 0x080408);
        } else
            INIT_PRINTF(("sst1InitVideo(): Disabling Video Filtering...\n"));
    }

    // Setup prelim. clock delay values...
    if(u->b->board_id == 0x3) {
       // Early 4-layer 4220 board -- Runs at 83 MHz by default...
       if(u->b->grx_mhz <= 80) {
          ft_clkdel = 0x5;
          tf0_clkdel = 0x7;
          tf1_clkdel = 0x8;
          tf2_clkdel = 0x8;
       } else {
          ft_clkdel = 0x4;
          tf0_clkdel = 0x6;
          tf1_clkdel = 0x7;
          tf2_clkdel = 0x7;
       }
    } else if(u->b->board_id == 0x2) {
       // 4400 8-layer bringup board -- Runs at 90 MHz by default...
       ft_clkdel = 0x4;
       tf0_clkdel = 0x6;
       tf1_clkdel = 0x6;
       tf2_clkdel = 0x6;
    } else {
       // Setup basic values...
       ft_clkdel = 0x4;
       tf0_clkdel = 0x6;
       tf1_clkdel = 0x6;
       tf2_clkdel = 0x6;
    }

    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit3)) & ~SST_FT_CLK_DEL_ADJ) |
        (ft_clkdel << SST_FT_CLK_DEL_ADJ_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    u->b->tmu_init1[0] = (u->b->tmu_init1[0] &
        ~SST_TEX_TF_CLK_DEL_ADJ) | (tf0_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    u->b->tmu_init1[1] = (u->b->tmu_init1[1] &
        ~SST_TEX_TF_CLK_DEL_ADJ) | (tf1_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);
    u->b->tmu_init1[2] = (u->b->tmu_init1[2] &
        ~SST_TEX_TF_CLK_DEL_ADJ) | (tf2_clkdel<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT);

    // Calling sst1InitResetTmus() will put the new trexinit values in the
    // TMUs, as well as reset FBI and TMU...
    vinit_cvg_sst1InitResetTmus(u, sstbase);

    /* If we're running on a canopus board we now have to calculate
     * the actual final clock delays and set them otherwise the video
     * reset is going to wait forever because the hw is never going to
     * become idle waiting for pixels from the tmu's.
     */
    if (u->b->board_id == CANOPUS_ID) {
      // Setup graphics clock to 90 MHz for clockdelay measurement
      if (!vinit_cvg_sst1SetGrxClk_Canopus(u, sstbase, 90))
        return(FXFALSE);

      // Calculate final clock delay values...
      if(!vinit_cvg_sst1InitSetClkDelays(u, sstbase)) {
        INIT_PRINTF(("sst1InitVideo() ERROR: Could not calculate clock delay values...\n"));
        return(FXFALSE);
      }
    }


    // Setup graphics clock
    if(vinit_cvg_sst1InitGrxClk(u, sstbase) == FXFALSE)
        return(FXFALSE);

    // Setup video mode
    if(vinit_cvg_sst1InitSetVidMode(u, sstbase, video16BPP) == FXFALSE)
        return(FXFALSE);

    // Adjust Video Clock
#ifndef DIRECTX
    envp = vinit_getenv(u, ("SSTV2_VIDCLK2X"));
    if(envp &&
       (vinit_scan_float(u, envp, &vidClkFreq) == 1)) {
        if(vinit_cvg_sst1InitSetVidClk(u, sstbase, vidClkFreq) == FXFALSE)
            return(FXFALSE);
    } else {
#endif
        if((voodoo_ini_has_dac(u->b->ini)) == FXTRUE) {
            if(vinit_video_ini(u, sstbase, u->b->video_width,
              u->b->video_height,
              u->b->video_refresh, video16BPP) == FXFALSE)
                return(FXFALSE);
        } else {
            if(video16BPP) {
                if(vinit_cvg_sst1InitSetVidClk(u, sstbase, sstVideoRez->clkFreq16bpp) ==
                  FXFALSE)
                    return(FXFALSE);
            } else {
                if(vinit_cvg_sst1InitSetVidClk(u, sstbase, sstVideoRez->clkFreq24bpp) ==
                  FXFALSE)
                    return(FXFALSE);
            }
        }
#ifndef DIRECTX
    }
#endif

    // Wait for video clock to stabilize
    vinit_settle_begin(u);
    for(n=0;!u->b->fault && ( n<200000); n++)
        vinit_cvg_sst1InitReturnStatus(u, sstbase);
    vinit_after_service(u, !u->b->fault);

    // Run Video Reset Module
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit2), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit2)) | SST_EN_DRAM_REFRESH);

    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);

    // Calculate final clock delay values...
    if(vinit_cvg_sst1InitSetClkDelays(u, sstbase) == FXFALSE) {
       INIT_PRINTF(("sst1InitVideo() ERROR: Could not calculate clock delay values...\n"));
       return(FXFALSE);
    }

    // Clear memory...
    if(!vinit_getenv(u, ("SSTV2_VIDEO_NOCLEAR"))) {
        FxU32 clearColor = 0x0;
        FxU32 pagesToFill;

        envp = vinit_getenv(u, ("SSTV2_VIDEO_CLEARCOLOR"));
        if(envp && (ini_scan(envp, "%i", &vtmp) == 1))
          clearColor = vtmp;

        if(u->b->fbi_mem_mb == 1)
           pagesToFill = 256;
        else if(u->b->fbi_mem_mb == 2)
          pagesToFill = 512;
        else
          pagesToFill = 1024;

        vinit_write(u, sstbase, VINIT_OFFSET(bltColor), clearColor);
        vinit_write(u, sstbase, VINIT_OFFSET(bltDstXY), 0x0);
        vinit_write(u, sstbase, VINIT_OFFSET(bltSize), ((pagesToFill-1)<<16) | 511);
        vinit_write(u, sstbase, VINIT_OFFSET(bltCommand), SSTG_FRECTFILL | SSTG_GO);
        vinit_cvg_sst1InitIdle(u, sstbase);
    } else
        INIT_PRINTF(("sst1InitVideo(): Not Clearing Frame Buffer...\n"));

    // Clear fbistat registers after clearing screen
    vinit_write(u, sstbase, VINIT_OFFSET(nopCMD), 0x3);

    // Only switch passthrough and do monitor detection if
    // requested.
    if(switchPassThru == FXTRUE)
    {
      // 3D now owns monitor...
      vinit_cvg_sst1InitVgaPassCtrl(u, sstbase, 0);

      // Detect presence of monitor...
      vinit_cvg_sst1InitMonitorDetect(u, sstbase);
      INIT_PRINTF(("sst1InitVideo(): Monitor Detected:%d\n",
         u->b->monitor));

      // sst1InitMonitorDetect() trashes the gamma table.  Reload to the
      // original value if sst1InitGamma() has already been called -- otherwise
      // load a 1.0 gamma table
      if(u->b->init_gamma_done)
         vinit_cvg_sst1InitGammaRGB(u, sstbase, u->b->gamma_values[0],
           u->b->gamma_values[1], u->b->gamma_values[2]);
      else {
         // Do not display gamma values when called by sst1InitVideo()...
         u->b->init_gamma_done = 1;
         vinit_cvg_sst1InitGammaRGB(u, sstbase, (double) 1.0, (double) 1.0, (double) 1.0);
         u->b->init_gamma_done = 0;
      }
    }

    if(vinit_getenv(u, ("SSTV2_VIDEO_DISABLE"))) {
        INIT_PRINTF(("sst1InitVideo(): Disabling video timing...\n"));
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    }
    vinit_cvg_sst1InitIdle(u, sstbase);

    if(((vinit_read(u, sstbase, VINIT_OFFSET(status)) & SST_SWAPBUFPENDING) >>
      SST_SWAPBUFPENDING_SHIFT) > 0)
        vinit_cvg_sst1InitClearSwapPending(u, sstbase);

    // Since initVideo() is the last init call, if the user wants to
    // disable idling, do it here.  This way, all the calls to initIdle
    // required within the init code still idle the hardware.
    if(vinit_getenv(u, ("SSTV2_IGNORE_IDLE"))) {
       INIT_PRINTF(("sst1InitVideo(): Ignoring calls to sst1InitIdle()...\n"));
       u->idle_enabled = 0;
    }

    // Update info structure for initEnable
    u->b->init_enable = vinit_config_read(u, SST1_PCI_INIT_ENABLE);

    // If this board is SLI-capable, tristate the video output signals so
    // that monitor detection will work properly for the second board.  The
    // video output signals will be re-enabled during SLI initialization for
    // the Master board
    if(u->b->sli_detected) {
       INIT_PRINTF(("sst1InitVideo(): Disabling video output signals for proper monitor detection...\n"));
       vinit_cvg_sst1InitVideoShutdown(u, sstbase, FXFALSE);
    }

    INIT_PRINTF(("sst1InitVideo() exiting with status %d...\n", FXTRUE));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoBorder(struct voodoo_init *u, void *sstbase,
                                               FxU32 mask,
                                               FxU32 color)
{
    (void)sstbase;

    FxU32 fbiInit5;


    if(!vinit_check(u, sstbase))
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    INIT_PRINTF(("sst1InitVideoBorder(): Setting border color to 0x%x...\n",
        color));

    fbiInit5 = vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) &
      ~(SST_COLOR_BORDER_LEFT_EN | SST_COLOR_BORDER_RIGHT_EN |
        SST_COLOR_BORDER_TOP_EN | SST_COLOR_BORDER_BOTTOM_EN);
    fbiInit5 |=
      (mask & SST_COLOR_BORDER_LEFT_EN) ? SST_COLOR_BORDER_LEFT_EN : 0;
    fbiInit5 |=
      (mask & SST_COLOR_BORDER_RIGHT_EN) ? SST_COLOR_BORDER_RIGHT_EN : 0;
    fbiInit5 |=
      (mask & SST_COLOR_BORDER_TOP_EN) ? SST_COLOR_BORDER_TOP_EN : 0;
    fbiInit5 |=
      (mask & SST_COLOR_BORDER_BOTTOM_EN) ? SST_COLOR_BORDER_BOTTOM_EN : 0;

    vinit_write(u, sstbase, VINIT_OFFSET(borderColor), color);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit5), fbiInit5);

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitConvertRefreshRate(struct voodoo_init *u,  FxU32 refreshRate )
{
  switch( refreshRate )
  {
    case 75:
      return( GR_REFRESH_75Hz );
    case 85:
      return( GR_REFRESH_85Hz );
    case 120:
      return( GR_REFRESH_120Hz );
    default:
      return( GR_REFRESH_60Hz );
  }
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries, FxU32 *r, FxU32 *g, FxU32 *b)
{
    (void)sstbase;
    FxU32 x;
    FxU32 gammaTableR[256];
    FxU32 gammaTableG[256];
    FxU32 gammaTableB[256];
    FxBool sstVideoIsReset;


    if(!sstbase)
        return(FXFALSE);

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    // Initialize the gamma table
    for(x=0;!u->b->fault && ( x < nentries); x++) {
      gammaTableR[x] = *r;
      gammaTableG[x] = *g;
      gammaTableB[x] = *b;
      r++; g++; b++;
    }

    // SST-1 video reset must be inactive to load gamma tables
    if(vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & SST_VIDEO_RESET) {
        sstVideoIsReset = FXTRUE;
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
        // wait for video reset to be deasserted
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    } else
        sstVideoIsReset = FXFALSE;

    // SST-1 requires every eighth entry of the gamma table to be loaded,
    // so only 32 basic writes are required.  A 33rd write is used to load
    // the top entry of the gamma table.  The 33rd entry is necessary because
    // SST-1 performs linear interpolation between each gamma table entry to
    // generate 256 unique gamma-corrected values.
    for(x=0;!u->b->fault && ( x < nentries); x++) {
        FxU32 gcR = gammaTableR[(x)];
        FxU32 gcG = gammaTableG[(x)];
        FxU32 gcB = gammaTableB[(x)];
        vinit_write(u, sstbase, VINIT_OFFSET(clutData), ((x<<SST_CLUTDATA_INDEX_SHIFT) |
                         (gcR<<SST_CLUTDATA_RED_SHIFT) |
                         (gcG<<SST_CLUTDATA_GREEN_SHIFT) |
                         (gcB<<SST_CLUTDATA_BLUE_SHIFT)));
    }
    // Last entry in the gamma table is stored as 0x0 to perform proper
    // linear interpolation of the last 8 entries
    // BUG Fix: Last entry in table needs to be 0xffffff for proper linear
    //  interpolation
    vinit_write(u, sstbase, VINIT_OFFSET(clutData), (32<<SST_CLUTDATA_INDEX_SHIFT) | 0xffffff);

    if(sstVideoIsReset == FXTRUE) {
        // wait for gamma table writes to complete
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
        vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    }

    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGamma(struct voodoo_init *u, void *sstbase, double gamma)
{
    (void)sstbase;
  if(sstbase == NULL) return(FXFALSE);
  if(!vinit_check(u, sstbase)) return(FXFALSE);

  return vinit_cvg_sst1InitGammaRGB(u, sstbase, gamma, gamma, gamma);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGammaRGB(struct voodoo_init *u, void *sstbase,
                                            double gammaR,
                                            double gammaG,
                                            double gammaB)
{
    (void)sstbase;
  FxU32
    x,
    gammaTableR[256],
    gammaTableG[256],
    gammaTableB[256];
  FxBool
    sstVideoIsReset;




  if(sstbase == NULL) return(FXFALSE);
  if(!vinit_check(u, sstbase)) return(FXFALSE);

  if(!u->b->init_gamma_done)
    INIT_PRINTF(("sst1InitGammaRGB(): Setting GammaRGB = (%.2f,%.2f,%.2f)\n",
                 gammaR, gammaG, gammaB));

  /* Get the user set definitions (cp or environment) */
  if(!u->b->gamma_called[1]) {
    const char *envp;
    u->b->gamma_called[1] = FXTRUE;
    envp = vinit_getenv(u, ("SSTV2_RGAMMA"));
    if(envp) {
      u->b->user_gamma[0] = (double) vinit_atof(u, envp);
    }
    envp = vinit_getenv(u, ("SSTV2_GGAMMA"));
    if(envp) {
      u->b->user_gamma[1] = (double) vinit_atof(u, envp);
    }
    envp = vinit_getenv(u, ("SSTV2_BGAMMA"));
    if(envp) {
      u->b->user_gamma[2] = (double) vinit_atof(u, envp);
    }
    envp = vinit_getenv(u, ("SSTV2_GAMMA"));
    if(envp) {
      u->b->user_gamma[0] = (double) vinit_atof(u, envp);
      u->b->user_gamma[1] = u->b->user_gamma[0];
      u->b->user_gamma[2] = u->b->user_gamma[0];
    }
  }

  gammaR *= (u->b->user_gamma[0] / kDefaultVoodoo2Gamma);
  gammaG *= (u->b->user_gamma[1] / kDefaultVoodoo2Gamma);
  gammaB *= (u->b->user_gamma[2] / kDefaultVoodoo2Gamma);

  // Initialize the gamma table
  for(x=0;!u->b->fault && ( x<256); x++) {
    gammaTableR[x] = vinit_ftol(u, pow(x/255.0F, 1.0F/gammaR) * 255.0F + 0.5F);
    gammaTableG[x] = vinit_ftol(u, pow(x/255.0F, 1.0F/gammaG) * 255.0F + 0.5F);
    gammaTableB[x] = vinit_ftol(u, pow(x/255.0F, 1.0F/gammaB) * 255.0F + 0.5F);
  }

    vinit_after_service(u, !u->b->fault);
  // Store gamma values in board info structure
  u->b->gamma_values[0] = gammaR;
  u->b->gamma_values[1] = gammaG;
  u->b->gamma_values[2] = gammaB;

  // SST-1 video reset must be inactive to load gamma tables
  if(vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & SST_VIDEO_RESET) {
    sstVideoIsReset = FXTRUE;
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
    // wait for video reset to be deasserted
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
  } else {
    sstVideoIsReset = FXFALSE;
  }

  // SST-1 requires every eighth entry of the gamma table to be loaded,
  // so only 32 basic writes are required.  A 33rd write is used to load
  // the top entry of the gamma table.  The 33rd entry is necessary because
  // SST-1 performs linear interpolation between each gamma table entry to
  // generate 256 unique gamma-corrected values.
  for(x=0;!u->b->fault && ( x<32); x++) {
    FxU32 gcR = gammaTableR[(x<<3)];
    FxU32 gcG = gammaTableG[(x<<3)];
    FxU32 gcB = gammaTableB[(x<<3)];
    vinit_write(u, sstbase, VINIT_OFFSET(clutData), ((x<<SST_CLUTDATA_INDEX_SHIFT) |
                         (gcR<<SST_CLUTDATA_RED_SHIFT) |
                         (gcG<<SST_CLUTDATA_GREEN_SHIFT) |
                         (gcB<<SST_CLUTDATA_BLUE_SHIFT)));
  }

  // Last entry in the gamma table is stored as 0x0 to perform proper
  // linear interpolation of the last 8 entries
  //
  // BUG Fix: Last entry in table needs to be 0xffffff for proper linear
  //  interpolation
  //
  // YABF: Unconditionally using 0xFFFFFF to max out the interpolation
  // causes a problem if the component gamma value is 0 (some
  // developer wants this).   Anyway, we now special case 0 (or close to 0)
  // so that   // this looks right.
#define GAMMA_COMP_FLOOR(__val) ((__val) ? 0xFFu : 0u)
  vinit_write(u, sstbase, VINIT_OFFSET(clutData), ((32 << SST_CLUTDATA_INDEX_SHIFT) |
                       (GAMMA_COMP_FLOOR(gammaTableR[255]) << SST_CLUTDATA_RED_SHIFT) |
                       (GAMMA_COMP_FLOOR(gammaTableG[255]) << SST_CLUTDATA_GREEN_SHIFT) |
                       (GAMMA_COMP_FLOOR(gammaTableB[255]) << SST_CLUTDATA_BLUE_SHIFT)));
#undef GAMMA_COMP_FLOOR

  if(sstVideoIsReset) {
    // wait for gamma table writes to complete
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit1), vinit_read(u, sstbase, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase);
  }

  if(!u->b->init_gamma_done) {
    u->b->init_gamma_done = 1;
    INIT_PRINTF(("sst1InitGammaRGB() exiting with status %d...\n", FXTRUE));
  }

  if (!u->b->fault) vinit_gamma_record(u, gammaTableR, gammaTableG, gammaTableB);
  return FXTRUE;
}

static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitSliDetect(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 sliDetected;
    const char * envp;

    envp = vinit_getenv(u, ("SSTV2_SLIDETECT"));
    if(envp)
      sliDetected = vinit_atoi(u, envp);
    else
      sliDetected = vinit_cvg_sst1InitSliPaired(u, sstbase);

    return sliDetected;
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSli(struct voodoo_init *u, void *sstbase0, void *sstbase1)
{
    FxU32 j, MasterPhysAddr, cntr;
    void *sstMaster = sstbase0;
    void *sstSlave = sstbase1;
    FxU32 masterVInClkDel, masterVOutClkDel;
    FxU32 slaveVInClkDel, slaveVOutClkDel;
    FxU32 masterPVOutClkDel, slavePVOutClkDel;
    FxU32 pciFifoLwm, memFifoLwm;
    FxU32 memOffsetOrig __attribute__((unused)), tilesInXOrig;
    FxU32 memOffsetNew;
    int memFifoEntriesNew;
    FxU32 memSizeInPages;
    FxU32 memFifoRowBaseNew;
    FxU32 swapAlgorithm = SST_SWAP_SLISYNC;
    FxU32 videoWindowActive = 0x1;
    FxU32 videoWindowActiveDrag = 0xf;
    struct voodoo_board *sst1M, *sst1S;
    const char *envp;
    int i;

    if(vinit_check(u, sstbase1) == FXFALSE)
        return(FXFALSE);
    if(!u->b->sli_detected)
        return(FXFALSE);
    sst1S = u->b;

    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);
    if(!u->b->sli_detected)
        return(FXFALSE);
    sst1M = u->b;

    // Verify that the board configurations are identical
    //
    // NB: Some of the tests are no longer necessary because
    // the init code clients are doing the magic to make the
    // board appear as the minimum value for things like memory.
    if(/* (sst1M->fbi_mem_mb != sst1S->fbi_mem_mb) || */
       /*(sst1M->tmu_mem_mb[0] != sst1S->tmu_mem_mb[0]) || */
       (sst1M->tmus != sst1S->tmus) ||
        /* [koolsmoky] mismatched SLI support */
       (!vinit_getenv(u, ("SSTV2_MISMATCHED_SLI")) && (sst1M->board_id != sst1S->board_id)) ||
       /* (sst1M->revision != sst1S->revision) || */
       /* (sst1M->tmu_revision != sst1S->tmu_revision) || */
       (sst1M->init_timing != sst1S->init_timing)) {
         INIT_PRINTF(("sst1InitSli() ERROR: Boards types must be identical...\n"));
         return(FXFALSE);
    }

    // Verify that no video scanline doubling is being used...
    if(sst1M->init_timing->miscCtrl & BIT(1)) {
       INIT_PRINTF(("sst1InitSli() ERROR: Scanline doubling not supported with SLI...\n"));
       return(FXFALSE);
    }

    INIT_PRINTF(("sst1InitSli(): Enabling Scanline Interleaving...\n"));

    // sst1Initidle() routines must be properly executed...
    u->idle_enabled = 1;

    // User override of swap algorithm...
    envp = vinit_getenv(u, ("SSTV2_SLISWAP"));
    if(envp) {
       FxU32 swapAlg = vinit_atoi(u, envp);

       if(swapAlg == 1) {
          INIT_PRINTF(("sst1InitSli(): Using dac_data[0] for swapping(%d, %d)...\n", videoWindowActive, videoWindowActiveDrag));
          swapAlgorithm = SST_SWAP_DACDATA0;
       }
    }

    // Get values setup by sst1InitVideo()...
    memOffsetOrig = (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit2)) & SST_VIDEO_BUFFER_OFFSET) >>
       SST_VIDEO_BUFFER_OFFSET_SHIFT;
    tilesInXOrig = (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) & SST_VIDEO_TILES_IN_X) >>
       SST_VIDEO_TILES_IN_X_SHIFT;
    if(vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) & SST_VIDEO_TILES_IN_X_MSB)
       tilesInXOrig += 16;

    if(tilesInXOrig & 0x1) {
       // (e.g. 800x600 resolution)
       /*
         Integer formula for:
            memOffset =
               (TRUNC((xDimension/64)+.99) *
                TRUNC((((yDimension/2)+1)/32)+.99))
       */
       memOffsetNew = (tilesInXOrig *
         ((((u->b->video_height>>1)+1) + 31) >> 5));
    } else {
       // (e.g. 640x480 resolution)
       // Calculate number of tiles in the vertical dimension
       // Must add entire row of tiles at the bottom for fixes for
       // Y-Origin at lower left
       memOffsetNew = tilesInXOrig *
         (((u->b->video_height >> 1) + 32) >> 5);
    }

    if(u->b->fbi_mem_mb == 1)
      memSizeInPages = 256;
    else if(u->b->fbi_mem_mb == 2)
      memSizeInPages = 512;
    else
      memSizeInPages = 1024;

    memFifoRowBaseNew = (u->b->ncol +
      u->b->naux) * memOffsetNew;

    memFifoEntriesNew = (65536 - (int)
      (((int) (memSizeInPages - 1) -
        (int) memFifoRowBaseNew) * 512)) >> 5;
    if(memFifoEntriesNew <= 256)
      memFifoEntriesNew = 0x100; // max. memory fifo size...
    else if(memFifoEntriesNew >= 2048) {
      INIT_PRINTF(("sst1InitSli(): Invalid memFifoEntriesNew 0x%x\n",
        memFifoEntriesNew));
      return(FXFALSE);
    }

    INIT_PRINTF(("sst1InitSli(): Allocating %d Color Buffers and %d Aux Buffer(s)...\n", u->b->ncol, u->b->naux));
    INIT_PRINTF(("sst1InitSli(): Allocating Memory/Command Fifo starting at page %d...\n", memFifoRowBaseNew));
    INIT_PRINTF(("sst1InitSli(): Memory FIFO Entries: %d...\n",
      65536 - (memFifoEntriesNew << 5)));
#if 0
    INIT_PRINTF(("sst1InitSli(): memOffsetOrig:%d, tilesInXOrig:%d\n",
      memOffsetOrig, tilesInXOrig));
    INIT_PRINTF(("sst1InitSli(): memOffsetNew:%d, memFifoEntriesNew:0x%x\n",
      memOffsetNew, memFifoEntriesNew));
#endif

    // Setup SLI Slave...
    cntr = 0;
    while(vinit_poll(u)) {
        if(vinit_check(u, sstbase1) == FXFALSE)
            return(FXFALSE);
        j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
        vinit_config_write(u, SST1_PCI_INIT_ENABLE,
            ((j & ~SST_SCANLINE_SLV_OWNPCI) | SST_SCANLINE_SLI_SLV));
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) |
          (SST_VIDEO_RESET | SST_EN_SCANLINE_INTERLEAVE));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0] |
            SST_EN_TEX_SCANLINE_INTERLEAVE | SST_TEX_SCANLINE_INTERLEAVE_SLAVE);
        vinit_cvg_sst1InitIdle(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_TMU(1, trexInit1), u->b->tmu_init1[1] |
            SST_EN_TEX_SCANLINE_INTERLEAVE | SST_TEX_SCANLINE_INTERLEAVE_SLAVE);
        vinit_cvg_sst1InitIdle(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_TMU(2, trexInit1), u->b->tmu_init1[2] |
            SST_EN_TEX_SCANLINE_INTERLEAVE | SST_TEX_SCANLINE_INTERLEAVE_SLAVE);
        vinit_cvg_sst1InitIdle(u, sstbase1);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit2)) &
          ~SST_SWAP_ALGORITHM) | swapAlgorithm);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        // Initialize Y-Origin
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit3)) & ~SST_YORIGIN_TOP) |
            (u->b->video_height << SST_YORIGIN_TOP_SHIFT));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit2)) &
          ~SST_VIDEO_BUFFER_OFFSET) |
          (memOffsetNew << SST_VIDEO_BUFFER_OFFSET_SHIFT));
        u->b->video_memoffset = memOffsetNew;
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        // Initialize memory fifo
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit0)) &
          ~SST_MEM_FIFO_HWM) | (memFifoEntriesNew << SST_MEM_FIFO_HWM_SHIFT));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit4), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit4)) &
          ~SST_MEM_FIFO_ROW_BASE) |
          (memFifoRowBaseNew << SST_MEM_FIFO_ROW_BASE_SHIFT));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        // Fix video dimensions
        vinit_write(u, sstSlave, VINIT_OFFSET(videoDimensions),
          (((u->b->video_height+2) << SST_VIDEO_YDIM_SHIFT) |
           ((u->b->video_width-1) << SST_VIDEO_XDIM_SHIFT)));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        // Setup video clocks
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit5), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit5)) &
          ~(SST_VIDEO_CLK_SLAVE_OE_EN | SST_VID_CLK_2X_OUT_OE_EN)) |
          SST_VID_CLK_DAC_DATA16_SEL);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) &
          ~SST_VIDEO_VID_CLK_SLAVE);
        u->b->fbi_init6 &= ~SST_SLI_SYNC_MASTER;
        u->b->fbi_init6 = ((u->b->fbi_init6 &
          ~(SST_SLI_SWAP_VACTIVE | SST_SLI_SWAP_VACTIVE_DRAG)) |
          (videoWindowActive<<SST_SLI_SWAP_VACTIVE_SHIFT) |
          (videoWindowActiveDrag<<SST_SLI_SWAP_VACTIVE_DRAG_SHIFT));
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit6), u->b->fbi_init6);

        slaveVInClkDel = 0;
        slaveVOutClkDel = 0;
        slavePVOutClkDel = 0;

        envp = vinit_getenv(u, ("SSTV2_SLIS_VOUT_CLKDEL"));
        if(envp && (ini_scan(envp, "%i", &i) == 1))
            slaveVOutClkDel = i;
        envp = vinit_getenv(u, ("SSTV2_SLIS_PVOUT_CLKDEL"));
        if(envp && (ini_scan(envp, "%i", &i) == 1))
            slavePVOutClkDel = i;
        envp = vinit_getenv(u, ("SSTV2_SLIS_VIN_CLKDEL"));
        if(envp && (ini_scan(envp, "%i", &i) == 1))
            slaveVInClkDel = i;
        INIT_PRINTF(("sst1InitSli(): slaveVinClkdel=0x%x, slaveVOutClkDel=0x%x, slavePVOutClkDel=0x%x\n",
            slaveVInClkDel, slaveVOutClkDel, slavePVOutClkDel));
        if(u->b->video16)
            // 16-bit Video Output
            vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) &
                    ~(SST_VIDEO_VCLK_2X_OUTPUT_DEL | SST_VIDEO_VCLK_DEL |
                      SST_VIDEO_VCLK_SEL | SST_VIDEO_VCLK_2X_INPUT_DEL)) |
                SST_EN_SCANLINE_INTERLEAVE |
                // SST_VIDEO_VID_CLK_SLAVE |
                // SST_VIDEO_VID_CLK_2X |
                // SST_VIDEO_INVERT_VID_CLK_2X |
                SST_VIDEO_VCLK_SEL |
                SST_PCI_WRWS_1 |
                (slaveVInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
                (slaveVOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
                (slavePVOutClkDel << SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT));
        else
            // 24-bit Video Output
            vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) &
                    ~(SST_VIDEO_VCLK_2X_OUTPUT_DEL | SST_VIDEO_VCLK_DEL |
                      SST_VIDEO_VCLK_SEL | SST_VIDEO_VCLK_2X_INPUT_DEL)) |
                SST_EN_SCANLINE_INTERLEAVE |
                // SST_VIDEO_VID_CLK_SLAVE |
                // SST_VIDEO_VID_CLK_2X |
                // SST_VIDEO_INVERT_VID_CLK_2X |
                (0x0 << SST_VIDEO_VCLK_SEL_SHIFT) |
                SST_PCI_WRWS_1 |
                (slaveVInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
                (slaveVOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
                (slavePVOutClkDel << SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) &
                                  ~(SST_VIDEO_DATA_OE_EN |
                                    SST_VIDEO_BLANK_OE_EN |
                                    SST_VIDEO_BLANK_EN |
                                    SST_VIDEO_DCLK_OE_EN |
                                    SST_VIDEO_HVSYNC_OE_EN));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        // Initialize pci and memory fifos...
        pciFifoLwm = 16;
        memFifoLwm = 26;
        if(!vinit_getenv(u, ("SSTV2_PCIFIFO_LWM")))
            vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit0)) &
              ~SST_PCI_FIFO_LWM) | (pciFifoLwm << SST_PCI_FIFO_LWM_SHIFT));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        if(!vinit_getenv(u, ("SSTV2_MEMFIFO_LWM")))
            vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit4), (vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit4)) &
              ~SST_MEM_FIFO_LWM) | (memFifoLwm << SST_MEM_FIFO_LWM_SHIFT));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        INIT_PRINTF(("sst1InitSli(): Slave pciFifoLwm:%d, memFifoLwm:%d\n",
          ((vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit0)) & SST_PCI_FIFO_LWM) >>
            SST_PCI_FIFO_LWM_SHIFT),
          ((vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit4)) & SST_MEM_FIFO_LWM) >>
            SST_MEM_FIFO_LWM_SHIFT)));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) |
          (SST_EN_SCANLINE_INTERLEAVE | SST_VIDEO_RESET));
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase1);
        if(vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) & SST_VIDEO_RESET) {
            INIT_PRINTF(("sst1InitSli(): Could not unReset Slave Video...\n"));
            if(++cntr < 10)
                continue;
            else
                return(FXFALSE);
        }
        if(!(vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) & SST_EN_SCANLINE_INTERLEAVE)) {
            INIT_PRINTF(("sst1InitSli(): Could not setup SLI Slave...\n"));
            if(++cntr < 10)
                continue;
            else
                return(FXFALSE);
        }
        break;
    }

    // Setup SLI Master...
    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
    vinit_write(u, sstMaster, VINIT_TMU(0, trexInit1), u->b->tmu_init1[0] |
        SST_EN_TEX_SCANLINE_INTERLEAVE);
    vinit_cvg_sst1InitIdle(u, sstbase0);
    vinit_write(u, sstMaster, VINIT_TMU(1, trexInit1), u->b->tmu_init1[1] |
        SST_EN_TEX_SCANLINE_INTERLEAVE);
    vinit_cvg_sst1InitIdle(u, sstbase0);
    vinit_write(u, sstMaster, VINIT_TMU(2, trexInit1), u->b->tmu_init1[2] |
        SST_EN_TEX_SCANLINE_INTERLEAVE);
    vinit_cvg_sst1InitIdle(u, sstbase0);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit2)) &
      ~SST_SWAP_ALGORITHM) | swapAlgorithm);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    // Initialize Y-Origin
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit3), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit3)) & ~SST_YORIGIN_TOP) |
        ((u->b->video_height) << SST_YORIGIN_TOP_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    if(u->b->video_width == 960)
        vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit0), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit0)) & ~SST_MEM_FIFO_EN);
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit2), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit2)) &
        ~SST_VIDEO_BUFFER_OFFSET) |
      (memOffsetNew << SST_VIDEO_BUFFER_OFFSET_SHIFT));
    u->b->video_memoffset = memOffsetNew;
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    // // Initialize memory fifo
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit0)) & ~SST_MEM_FIFO_HWM) |
        (memFifoEntriesNew << SST_MEM_FIFO_HWM_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit4), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit4)) &
        ~SST_MEM_FIFO_ROW_BASE) |
      (memFifoRowBaseNew << SST_MEM_FIFO_ROW_BASE_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    // Fix video dimensions
    vinit_write(u, sstMaster, VINIT_OFFSET(videoDimensions),
      (((u->b->video_height+2) << SST_VIDEO_YDIM_SHIFT) |
       ((u->b->video_width-1) << SST_VIDEO_XDIM_SHIFT)));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    // Setup video clocks
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit5), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit5)) |
      SST_VIDEO_CLK_SLAVE_OE_EN | SST_VID_CLK_2X_OUT_OE_EN |
      SST_VID_CLK_DAC_DATA16_SEL);
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) &
      ~SST_VIDEO_VID_CLK_SLAVE);
    u->b->fbi_init6 |= SST_SLI_SYNC_MASTER;
    u->b->fbi_init6 = ((u->b->fbi_init6 &
      ~(SST_SLI_SWAP_VACTIVE | SST_SLI_SWAP_VACTIVE_DRAG)) |
      (videoWindowActive<<SST_SLI_SWAP_VACTIVE_SHIFT) |
      (videoWindowActiveDrag<<SST_SLI_SWAP_VACTIVE_DRAG_SHIFT));
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit6), u->b->fbi_init6);

    // Following work well up to around 100 MHz...
    // masterVInClkDel = 2;
    // masterVOutClkDel = 0;
    // masterPVOutClkDel = 0;
    // Following seem to work up to 800x600@85 Hz (112 MHz)
    masterVInClkDel = 3;
    masterVOutClkDel = 2;
    masterPVOutClkDel = 0;
    envp = vinit_getenv(u, ("SSTV2_SLIM_VOUT_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &i) == 1))
        masterVOutClkDel = i;
    envp = vinit_getenv(u, ("SSTV2_SLIM_PVOUT_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &i) == 1))
        masterPVOutClkDel = i;
    envp = vinit_getenv(u, ("SSTV2_SLIM_VIN_CLKDEL"));
    if(envp && (ini_scan(envp, "%i", &i) == 1))
        masterVInClkDel = i;
    INIT_PRINTF(("sst1InitSli(): masterVinClkdel=0x%x, masterVOutClkDel=0x%x, masterPVOutClkDel=0x%x\n",
        masterVInClkDel, masterVOutClkDel, masterPVOutClkDel));
    if(u->b->video16)
        // 16-bit Video Output
        vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) &
                ~(SST_VIDEO_VCLK_2X_OUTPUT_DEL | SST_VIDEO_VCLK_DEL |
                  SST_VIDEO_VCLK_SEL | SST_VIDEO_VCLK_2X_INPUT_DEL |
                  SST_VIDEO_BLANK_EN)) |
            SST_EN_SCANLINE_INTERLEAVE |
            // SST_VIDEO_VID_CLK_2X |
            // SST_VIDEO_INVERT_VID_CLK_2X |
            SST_VIDEO_VCLK_SEL |
            SST_PCI_WRWS_1 |
            SST_VIDEO_DATA_OE_EN |
            SST_VIDEO_DCLK_OE_EN |
            SST_VIDEO_HVSYNC_OE_EN |
            (masterVInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
            (masterVOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
            (masterPVOutClkDel << SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT));
    else {
        // 24-bit Video Output
        vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) &
                ~(SST_VIDEO_VCLK_2X_OUTPUT_DEL | SST_VIDEO_VCLK_DEL |
                  SST_VIDEO_VCLK_SEL | SST_VIDEO_VCLK_2X_INPUT_DEL |
                  SST_VIDEO_BLANK_EN)) |
            SST_EN_SCANLINE_INTERLEAVE |
            // SST_VIDEO_VID_CLK_2X |
            // SST_VIDEO_INVERT_VID_CLK_2X |
            (0x0 << SST_VIDEO_VCLK_SEL_SHIFT) |
            SST_PCI_WRWS_1 |
            SST_VIDEO_DATA_OE_EN |
            SST_VIDEO_DCLK_OE_EN |
            SST_VIDEO_HVSYNC_OE_EN |
            (masterVInClkDel << SST_VIDEO_VCLK_DEL_SHIFT) |
            (masterVOutClkDel << SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT) |
            (masterPVOutClkDel << SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT));
            vinit_cvg_sst1InitReturnStatus(u, sstbase0);
            vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit5), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit5)) |
              SST_VIDEO_CLK_SLAVE_OE_EN | SST_VID_CLK_2X_OUT_OE_EN);
    }
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    // Initialize pci and memory fifos...
    pciFifoLwm = 16;
    memFifoLwm = 26;
    if(!vinit_getenv(u, ("SSTV2_PCIFIFO_LWM")))
        vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit0), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit0)) &
          ~SST_PCI_FIFO_LWM) | (pciFifoLwm << SST_PCI_FIFO_LWM_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    if(!vinit_getenv(u, ("SSTV2_MEMFIFO_LWM")))
        vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit4), (vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit4)) &
          ~SST_MEM_FIFO_LWM) | (memFifoLwm << SST_MEM_FIFO_LWM_SHIFT));
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);
    INIT_PRINTF(("sst1InitSli(): Master pciFifoLwm:%d, memFifoLwm:%d\n",
      ((vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit0)) & SST_PCI_FIFO_LWM) >>
        SST_PCI_FIFO_LWM_SHIFT),
      ((vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit4)) & SST_MEM_FIFO_LWM) >>
        SST_MEM_FIFO_LWM_SHIFT)));
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
    vinit_cvg_sst1InitIdleFBINoNOP(u, sstbase0);

    // Master
    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE,
        (j & ~(SST_SCANLINE_SLV_OWNPCI | SST_SCANLINE_SLI_SLV)));
    MasterPhysAddr = u->b->phys_addr;
    vinit_cvg_sst1InitReturnStatus(u, sstbase0); // flush pci packer with reads
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);

    // Slave
    if(vinit_check(u, sstbase1) == FXFALSE)
        return(FXFALSE);
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE,
        ((j & ~(SST_SCANLINE_SLV_OWNPCI)) | SST_SCANLINE_SLI_SLV));

    /* dpc - 19 may 1998 - FixMe
     * Min the clock values for the two boards so that they are
     * happy running together.
     */
#define MIN(__a, __b) (((__a) < (__b)) ? (__a) : (__b))
    {
      struct voodoo_board* infoMaster;
      struct voodoo_board* infoSlave;

      if (!vinit_check(u, sstbase0)) return FXFALSE;
      infoMaster = u->b;

      if (!vinit_check(u, sstbase1)) return FXFALSE;
      infoSlave = u->b;

      /* fbi and tmu clock freqs should be equal since they are
       * both set from sst1InitCalcGrxClk.
       */
      if (infoMaster->grx_mhz != infoSlave->grx_mhz) {
        /* Recompute the actual clock rates before any clocking down
         * due to sli for some board revisions.
         */
        if (!vinit_cvg_sst1InitCalcGrxClk(u, sstbase0)) return FXFALSE;
        if (!vinit_cvg_sst1InitCalcGrxClk(u, sstbase1)) return FXFALSE;

        /* Save the min clock of the two boards */
        infoMaster->grx_mhz =
        infoMaster->tmu_grx_mhz =
        infoSlave->grx_mhz  =
        infoSlave->tmu_grx_mhz  = MIN(infoMaster->grx_mhz, infoSlave->grx_mhz);

        /* Clear the clock setting bits */
        infoMaster->grx_done =
        infoSlave->grx_done  = FXFALSE;

        /* Reset the clocks for each board */
        if (!vinit_cvg_sst1InitGrxClk(u, sstbase0)) return FXFALSE;
        if (!vinit_cvg_sst1InitGrxClk(u, sstbase1)) return FXFALSE;

        /* Now check for the memory configurations of the devices.
         * They no longer need to match, but any future calls to
         * sst1InitGetDeviceInfo should now reflect the current
         * minimized state of the world.
         */
        {
          FxU32 memSize, i;

          if (infoMaster->fbi_mem_mb != infoSlave->fbi_mem_mb) {
            memSize = MIN(infoMaster->fbi_mem_mb, infoSlave->fbi_mem_mb);
            infoMaster->fbi_mem_mb =
            infoSlave->fbi_mem_mb  = memSize;
          }

          for(i = 0;!u->b->fault && ( i < infoMaster->tmus); i++) {
            if (infoMaster->tmu_mem_mb[i] != infoSlave->tmu_mem_mb[i]) {
              memSize = MIN(infoMaster->tmu_mem_mb[i], infoSlave->tmu_mem_mb[i]);
              infoMaster->tmu_mem_mb[i] =
              infoSlave->tmu_mem_mb[i]  = memSize;
            }
          }
        }
      }
    }
#undef MIN

    // Enable SLI Bus Snooping for the Slave
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, (j & ~SST_SLI_SNOOP_MEMBASE) |
        ((MasterPhysAddr>>24 & 0xff) << SST_SLI_SNOOP_MEMBASE_SHIFT));
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, j | SST_SLI_SNOOP_EN);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1); // flush pci packer with reads
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);

    // Reset video unit in both Master and Slave
    // Then, reset graphics unit in both Master and Slave
    // Finally, deassert both resets to guarantee that Master and Slave
    // see the same vsyncs (and maintain the same swap buffer counter)

    // Probit writes to PCI fifo while resetting graphics core
    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, j & ~SST_PCI_FIFOWR_EN);
    if(vinit_check(u, sstbase1) == FXFALSE)
        return(FXFALSE);
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, j & ~SST_PCI_FIFOWR_EN);

    // Reset Video core...
    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) | SST_VIDEO_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);

    // Reset Graphics core...
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit0), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit0), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit0)) | SST_GRX_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);

    // Allow resets to propogate...
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);

    // De-assert reset to Graphics core...
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit0), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit0), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit0)) & ~SST_GRX_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);

    // De-assert reset to Video core...
    vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase0);
    vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) & ~SST_VIDEO_RESET);
    vinit_cvg_sst1InitReturnStatus(u, sstbase1);

    // Allow writes to PCI fifo...
    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, j | SST_PCI_FIFOWR_EN);
    // Update info structure for initEnable
    u->b->init_enable = j | SST_PCI_FIFOWR_EN;

    if(vinit_check(u, sstbase1) == FXFALSE)
        return(FXFALSE);
    j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
    vinit_config_write(u, SST1_PCI_INIT_ENABLE, j | SST_PCI_FIFOWR_EN);
    // Update info structure for initEnable
    u->b->init_enable = j | SST_PCI_FIFOWR_EN;

    if(vinit_check(u, sstbase0) == FXFALSE)
        return(FXFALSE);

    // Clear fbistat registers after clearing screen
    vinit_write(u, sstMaster, VINIT_OFFSET(nopCMD), 0x1);

    u->slave = sstbase1;

    vinit_cvg_sst1InitIdle(u, sstbase0);

    // Synchronize Boards
    for(j=0;!u->b->fault && ( j<3); j++) {
        while(vinit_poll(u) && !(vinit_cvg_sst1InitReturnStatus(u, sstbase0) & SST_VRETRACE))
            ;
        vinit_read(u, sstMaster, VINIT_OFFSET(status));
        vinit_write(u, sstMaster, VINIT_OFFSET(swapbufferCMD), 0x0); // Do not wait for vRetrace...
        vinit_read(u, sstMaster, VINIT_OFFSET(status));
        vinit_cvg_sst1InitIdle(u, sstbase0);
    }
    while(vinit_poll(u) && !(vinit_cvg_sst1InitReturnStatus(u, sstbase0) & SST_VRETRACE))
        ;
    vinit_read(u, sstMaster, VINIT_OFFSET(status));
    vinit_write(u, sstMaster, VINIT_OFFSET(swapbufferCMD), 0x1);     // Sync to vRetrace...
    vinit_read(u, sstMaster, VINIT_OFFSET(status));
    vinit_cvg_sst1InitIdle(u, sstbase0);

    if(vinit_getenv(u, ("SSTV2_IGNORE_IDLE")))
       u->idle_enabled = 0;

    INIT_PRINTF(("sst1InitSli() exiting with status %d...\n", FXTRUE));
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitShutdownSli(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    void *sstMaster = sstbase;
    void *sstSlave = u->slave;
    FxU32 j, cntr;

    if(vinit_check(u, sstbase) == FXFALSE)
        return(FXFALSE);

    sstSlave = u->slave;

    if(u->slave != (FxU32 *) NULL) {
        INIT_PRINTF(("sst1InitShutdownSli(): Disabling Scanline Interleaving...\n"));
        u->slave = (FxU32 *) NULL;

        cntr = 0;
        while(vinit_poll(u)) {
            if(vinit_check(u, (FxU32 *) sstSlave) == FXFALSE)
                return(FXFALSE);
            // Turn off scanline interleaving and snooping in slave...
            j = vinit_config_read(u, SST1_PCI_INIT_ENABLE);
            vinit_config_write(u, SST1_PCI_INIT_ENABLE, j & ~(SST_SCANLINE_SLV_OWNPCI |
              SST_SCANLINE_SLI_SLV | SST_SLI_SNOOP_EN |
              SST_SLI_SNOOP_MEMBASE));
            vinit_write(u, sstSlave, VINIT_OFFSET(fbiInit1), vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) &
              ~SST_EN_SCANLINE_INTERLEAVE);
            vinit_cvg_sst1InitIdle(u, (FxU32 *) sstSlave);

            if(vinit_read(u, sstSlave, VINIT_OFFSET(fbiInit1)) & SST_EN_SCANLINE_INTERLEAVE) {
                if(++cntr < 10)
                    continue;
                else {
                    INIT_PRINTF(("sst1InitShutdown(): Could not disable Slave SLI...\n"));
                    return(FXFALSE);
                }
            }
            break;
        }
        if(vinit_check(u, (FxU32 *) sstMaster) == FXFALSE)
            return(FXFALSE);
        vinit_write(u, sstMaster, VINIT_OFFSET(fbiInit1), vinit_read(u, sstMaster, VINIT_OFFSET(fbiInit1)) &
          ~SST_EN_SCANLINE_INTERLEAVE);
        vinit_cvg_sst1InitIdle(u, (FxU32 *) sstMaster);
    }
    return(FXTRUE);
}

static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitSliPaired(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;



    if(!u->b->sli_checked) {


      u->b->sli_paired = (((vinit_read(u, sstbase, VINIT_OFFSET(fbiInit5)) & SST_SLI_DETECT) == SST_SLI_DETECT) &&
                   (u->board_count > 1));
      u->b->sli_checked = true;
    }

    return u->b->sli_paired;
}

static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitComputeClkParamsATT_Int(struct voodoo_init *u, FFLOAT dwFreq, struct voodoo_init_clock *clkTiming)
{
#define MMAX    (126+2)     /* physical limit of the M parameter */
#define NMID    18          /* PLL: middle N test range          */
#define NDELTA  15          /* PLL: +/- N test range             */
#define FI      (14318180l) /* PLL: PLL frequenz in HZ           */

  FxU32   lPDiv, lRatio;
  FxU16   sN, sM, sP;
  FxU16   sNBest, sMBest;
  FxU32   lError, lActual;
  FxU32   lBestErr, lBestFreq __attribute__((unused));

  // first check range of Frequ
  if ((dwFreq < 15000000) || (dwFreq > 240000000)) return FXFALSE;

  // get the best P divider for the given Frequency
  if (dwFreq < 30000000) {
    sP = 3; /* divide by 16 */
    lPDiv = 8;
  } else if ( dwFreq < 60000000 ) {
    sP = 2; /* divide by 8 */
    lPDiv = 4;
  } else if ( dwFreq < 120000000 ) {
    sP = 1; /* divide by 4 */
    lPDiv = 2;
  } else {
    sP = 0; /* divide by 1 */
    lPDiv = 1;
  }

  // next find the best N/M combination
  lBestErr = 99999999;
  sNBest = 0;
  sMBest = 0;
  lRatio = (FxU32)((dwFreq*10l)/(FI/100l)) * lPDiv; // lRatio in [1/1000]
  for ( sN= (NMID-NDELTA); sN <= (NMID+NDELTA); sN++ ) {
    sM = (unsigned short)((lRatio * sN + 500) / 1000l);
    if (sM > MMAX) sM = MMAX;

    lActual = (FxU32)((FI * sM) / (sN * lPDiv));
    lError = (lActual > dwFreq) ? (lActual - dwFreq) : (dwFreq - lActual);
    if ( lError < lBestErr ) {
      sNBest    = sN;
      sMBest    = sM;
      lBestErr  = lError;
      lBestFreq = lActual;
    } /* if best */

    /* increment M also */
    sM++;
    if (sM > MMAX) sM = MMAX;

    lActual = (FxU32)((FI * sM) / (sN * lPDiv));
    lError = (lActual > dwFreq) ? (lActual - dwFreq) : (dwFreq - lActual);
    if ( lError < lBestErr) {
      sNBest    = sN;
      sMBest    = sM;
      lBestErr  = lError;
      lBestFreq = lActual;
    } /* if best */
  } /* for sN */

  if(sNBest == 0) return(FXFALSE);

  sM    = sMBest-2;
  sN    = sNBest-2;

  clkTiming->freq = (float)(dwFreq / 1000000.0f);
  clkTiming->clkTiming_M = sM;
  clkTiming->clkTiming_P = sP;
  clkTiming->clkTiming_N = sN;
  if(dwFreq <  37000000) {
    clkTiming->clkTiming_L = 0xa;
    clkTiming->clkTiming_IB = 0x6;
  } else if(dwFreq < 45000000) {
    clkTiming->clkTiming_L = 0xc;
    clkTiming->clkTiming_IB = 0x4;
  } else if(dwFreq < 58000000) {
    clkTiming->clkTiming_L = 0x8;
    clkTiming->clkTiming_IB = 0x4;
  } else if(dwFreq < 66000000) {
    clkTiming->clkTiming_L = 0xa;
    clkTiming->clkTiming_IB = 0x6;
  } else {
    clkTiming->clkTiming_L = 0xa;
    clkTiming->clkTiming_IB = 0x8;
  }

  return FXTRUE;
}

static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1SetGrxClk_Canopus(struct voodoo_init *u, void *sstbase, FFLOAT grxclk)
{
    (void)sstbase;
  FxBool  RetVal;
  struct voodoo_init_clock sstGrxClk = {0};

  if(!vinit_check(u, sstbase))
    return(FXFALSE);

  if(!vinit_cvg_sst1InitComputeClkParamsATT_Int(u, grxclk * CLOCK_MULTIPLIER, &sstGrxClk))
    return(FXFALSE);

  u->b->grx_done = 0;  // Allow clk to be reset to user value.

  RetVal = vinit_cvg_sst1InitSetGrxClk(u, sstbase, &sstGrxClk);

  u->b->grx_done = 0;  // Allow clk to be set to the choosen value again

  return(RetVal);
}

#undef CANOPUS_ID
#pragma pop_macro("CANOPUS_ID")
#undef CLOCK_MULTIPLIER
#pragma pop_macro("CLOCK_MULTIPLIER")
#undef COLOR24_6666TOCOLOR32
#pragma pop_macro("COLOR24_6666TOCOLOR32")
#undef COLOR32TOCOLOR24_6666
#pragma pop_macro("COLOR32TOCOLOR24_6666")
#undef GR_REFRESH_120Hz
#pragma pop_macro("GR_REFRESH_120Hz")
#undef GR_REFRESH_60Hz
#pragma pop_macro("GR_REFRESH_60Hz")
#undef GR_REFRESH_75Hz
#pragma pop_macro("GR_REFRESH_75Hz")
#undef GR_REFRESH_85Hz
#pragma pop_macro("GR_REFRESH_85Hz")
#undef GR_RESOLUTION_1024x768
#pragma pop_macro("GR_RESOLUTION_1024x768")
#undef GR_RESOLUTION_512x256
#pragma pop_macro("GR_RESOLUTION_512x256")
#undef GR_RESOLUTION_512x384
#pragma pop_macro("GR_RESOLUTION_512x384")
#undef GR_RESOLUTION_640x400
#pragma pop_macro("GR_RESOLUTION_640x400")
#undef GR_RESOLUTION_640x480
#pragma pop_macro("GR_RESOLUTION_640x480")
#undef GR_RESOLUTION_800x600
#pragma pop_macro("GR_RESOLUTION_800x600")
#undef GR_RESOLUTION_856x480
#pragma pop_macro("GR_RESOLUTION_856x480")
#undef GR_RESOLUTION_960x720
#pragma pop_macro("GR_RESOLUTION_960x720")
#undef SENSE0
#pragma pop_macro("SENSE0")
#undef SENSE1
#pragma pop_macro("SENSE1")
#undef SENSE2
#pragma pop_macro("SENSE2")
#undef SST1_PCI_BUS_SNOOP0
#pragma pop_macro("SST1_PCI_BUS_SNOOP0")
#undef SST1_PCI_BUS_SNOOP1
#pragma pop_macro("SST1_PCI_BUS_SNOOP1")
#undef SST1_PCI_INIT_ENABLE
#pragma pop_macro("SST1_PCI_INIT_ENABLE")
#undef SST1_PCI_SIPROCESS
#pragma pop_macro("SST1_PCI_SIPROCESS")
#undef SSTG_FRECTFILL
#pragma pop_macro("SSTG_FRECTFILL")
#undef SSTG_COMMAND_SHIFT
#pragma pop_macro("SSTG_COMMAND_SHIFT")
#undef SSTG_GO
#pragma pop_macro("SSTG_GO")
#undef SST_AI88
#pragma pop_macro("SST_AI88")
#undef SST_TFORMAT_SHIFT
#pragma pop_macro("SST_TFORMAT_SHIFT")
#undef SST_ALT_REGMAPPING
#pragma pop_macro("SST_ALT_REGMAPPING")
#undef SST_BUFFER_ALLOC
#pragma pop_macro("SST_BUFFER_ALLOC")
#undef SST_BUFFER_ALLOC_SHIFT
#pragma pop_macro("SST_BUFFER_ALLOC_SHIFT")
#undef SST_BUFFER_ALLOC_2C0Z
#pragma pop_macro("SST_BUFFER_ALLOC_2C0Z")
#undef SST_BUFFER_ALLOC_2C1Z
#pragma pop_macro("SST_BUFFER_ALLOC_2C1Z")
#undef SST_BUFFER_ALLOC_3C0Z
#pragma pop_macro("SST_BUFFER_ALLOC_3C0Z")
#undef SST_BUFFER_ALLOC_3C1Z
#pragma pop_macro("SST_BUFFER_ALLOC_3C1Z")
#undef SST_BUSY
#pragma pop_macro("SST_BUSY")
#undef SST_CC_MONE
#pragma pop_macro("SST_CC_MONE")
#undef SST_CC_MSELECT_SHIFT
#pragma pop_macro("SST_CC_MSELECT_SHIFT")
#undef SST_CC_PASS
#pragma pop_macro("SST_CC_PASS")
#undef SST_CHROMARANGE_BLOCK_OR
#pragma pop_macro("SST_CHROMARANGE_BLOCK_OR")
#undef SST_CHROMARANGE_BLUE_EX
#pragma pop_macro("SST_CHROMARANGE_BLUE_EX")
#undef SST_CHROMARANGE_GREEN_EX
#pragma pop_macro("SST_CHROMARANGE_GREEN_EX")
#undef SST_CHROMARANGE_RED_EX
#pragma pop_macro("SST_CHROMARANGE_RED_EX")
#undef SST_CLUTDATA_BLUE_SHIFT
#pragma pop_macro("SST_CLUTDATA_BLUE_SHIFT")
#undef SST_CLUTDATA_GREEN_SHIFT
#pragma pop_macro("SST_CLUTDATA_GREEN_SHIFT")
#undef SST_CLUTDATA_INDEX_SHIFT
#pragma pop_macro("SST_CLUTDATA_INDEX_SHIFT")
#undef SST_CLUTDATA_RED_SHIFT
#pragma pop_macro("SST_CLUTDATA_RED_SHIFT")
#undef SST_CMDFIFO_ADDR
#pragma pop_macro("SST_CMDFIFO_ADDR")
#undef SST_CMDFIFO_DISABLE_HOLES
#pragma pop_macro("SST_CMDFIFO_DISABLE_HOLES")
#undef SST_CMDFIFO_END_SHIFT
#pragma pop_macro("SST_CMDFIFO_END_SHIFT")
#undef SST_CMDFIFO_PCI_TIMEOUT
#pragma pop_macro("SST_CMDFIFO_PCI_TIMEOUT")
#undef SST_CMDFIFO_PCI_TIMEOUT_SHIFT
#pragma pop_macro("SST_CMDFIFO_PCI_TIMEOUT_SHIFT")
#undef SST_CMDFIFO_RDFETCH_THRESH
#pragma pop_macro("SST_CMDFIFO_RDFETCH_THRESH")
#undef SST_CMDFIFO_RDFETCH_THRESH_SHIFT
#pragma pop_macro("SST_CMDFIFO_RDFETCH_THRESH_SHIFT")
#undef SST_CMDFIFO_REGS_SYNC_READS
#pragma pop_macro("SST_CMDFIFO_REGS_SYNC_READS")
#undef SST_CMDFIFO_REGS_SYNC_WRITES
#pragma pop_macro("SST_CMDFIFO_REGS_SYNC_WRITES")
#undef SST_COLOR_BORDER_BOTTOM_EN
#pragma pop_macro("SST_COLOR_BORDER_BOTTOM_EN")
#undef SST_COLOR_BORDER_LEFT_EN
#pragma pop_macro("SST_COLOR_BORDER_LEFT_EN")
#undef SST_COLOR_BORDER_RIGHT_EN
#pragma pop_macro("SST_COLOR_BORDER_RIGHT_EN")
#undef SST_COLOR_BORDER_TOP_EN
#pragma pop_macro("SST_COLOR_BORDER_TOP_EN")
#undef SST_DISEN_RD_AHEAD_WR_RD
#pragma pop_macro("SST_DISEN_RD_AHEAD_WR_RD")
#undef SST_DISPLAYED_BUFFER
#pragma pop_macro("SST_DISPLAYED_BUFFER")
#undef SST_DISPLAYED_BUFFER_SHIFT
#pragma pop_macro("SST_DISPLAYED_BUFFER_SHIFT")
#undef SST_DRAM_BANKING_CONFIG
#pragma pop_macro("SST_DRAM_BANKING_CONFIG")
#undef SST_DRAM_REFRESH_16MS
#pragma pop_macro("SST_DRAM_REFRESH_16MS")
#undef SST_DRAM_REFRESH_CNTR_SHIFT
#pragma pop_macro("SST_DRAM_REFRESH_CNTR_SHIFT")
#undef SST_DRAM_REFRESH_CNTR
#pragma pop_macro("SST_DRAM_REFRESH_CNTR")
#undef SST_DRAWBUFFER_FRONT
#pragma pop_macro("SST_DRAWBUFFER_FRONT")
#undef SST_DRAWBUFFER_SHIFT
#pragma pop_macro("SST_DRAWBUFFER_SHIFT")
#undef SST_ENCHROMAKEY
#pragma pop_macro("SST_ENCHROMAKEY")
#undef SST_ENCHROMARANGE
#pragma pop_macro("SST_ENCHROMARANGE")
#undef SST_ENDITHER
#pragma pop_macro("SST_ENDITHER")
#undef SST_ENTEXTUREMAP
#pragma pop_macro("SST_ENTEXTUREMAP")
#undef SST_EN_CMDFIFO
#pragma pop_macro("SST_EN_CMDFIFO")
#undef SST_EN_CMDFIFO_OFFSCREEN
#pragma pop_macro("SST_EN_CMDFIFO_OFFSCREEN")
#undef SST_EN_DRAM_BANKED
#pragma pop_macro("SST_EN_DRAM_BANKED")
#undef SST_EN_DRAM_RD_AHEAD_FIFO
#pragma pop_macro("SST_EN_DRAM_RD_AHEAD_FIFO")
#undef SST_EN_DRAM_REFRESH
#pragma pop_macro("SST_EN_DRAM_REFRESH")
#undef SST_EN_ENDIAN_SWAPPING
#pragma pop_macro("SST_EN_ENDIAN_SWAPPING")
#undef SST_EN_FAST_RAS_READ
#pragma pop_macro("SST_EN_FAST_RAS_READ")
#undef SST_EN_FAST_RD_AHEAD_WR
#pragma pop_macro("SST_EN_FAST_RD_AHEAD_WR")
#undef SST_EN_LFB_MEMFIFO
#pragma pop_macro("SST_EN_LFB_MEMFIFO")
#undef SST_EN_LFB_RDAHEAD
#pragma pop_macro("SST_EN_LFB_RDAHEAD")
#undef SST_EN_SCANLINE_INTERLEAVE
#pragma pop_macro("SST_EN_SCANLINE_INTERLEAVE")
#undef SST_EN_TEX_MEMFIFO
#pragma pop_macro("SST_EN_TEX_MEMFIFO")
#undef SST_EN_TEX_MEM_SECOND_RAS
#pragma pop_macro("SST_EN_TEX_MEM_SECOND_RAS")
#undef SST_EN_TEX_SCANLINE_INTERLEAVE
#pragma pop_macro("SST_EN_TEX_SCANLINE_INTERLEAVE")
#undef SST_EN_VGA_PASSTHRU
#pragma pop_macro("SST_EN_VGA_PASSTHRU")
#undef SST_FBIINIT0_DEFAULT
#pragma pop_macro("SST_FBIINIT0_DEFAULT")
#undef SST_FBIINIT1_DEFAULT
#pragma pop_macro("SST_FBIINIT1_DEFAULT")
#undef SST_FBIINIT2_DEFAULT
#pragma pop_macro("SST_FBIINIT2_DEFAULT")
#undef SST_FBIINIT3_DEFAULT
#pragma pop_macro("SST_FBIINIT3_DEFAULT")
#undef SST_TEXMAP_DISABLE
#pragma pop_macro("SST_TEXMAP_DISABLE")
#undef SST_FBIINIT4_DEFAULT
#pragma pop_macro("SST_FBIINIT4_DEFAULT")
#undef SST_FBIINIT5_DEFAULT
#pragma pop_macro("SST_FBIINIT5_DEFAULT")
#undef SST_HVRETRACE_SYNC_READS
#pragma pop_macro("SST_HVRETRACE_SYNC_READS")
#undef SST_GAMMA_CORRECT_16BPP_EN
#pragma pop_macro("SST_GAMMA_CORRECT_16BPP_EN")
#undef SST_GPIO_1_SEL
#pragma pop_macro("SST_GPIO_1_SEL")
#undef SST_FBIINIT6_DEFAULT
#pragma pop_macro("SST_FBIINIT6_DEFAULT")
#undef SST_FBIINIT7_DEFAULT
#pragma pop_macro("SST_FBIINIT7_DEFAULT")
#undef SST_TEXMEMWR_BURST_EN
#pragma pop_macro("SST_TEXMEMWR_BURST_EN")
#undef SST_TMU_CHROMA_REG_WR_EN
#pragma pop_macro("SST_TMU_CHROMA_REG_WR_EN")
#undef SST_FBI_BUSY
#pragma pop_macro("SST_FBI_BUSY")
#undef SST_FBI_DACTYPE_ATT
#pragma pop_macro("SST_FBI_DACTYPE_ATT")
#undef SST_FBI_DACTYPE_ICS
#pragma pop_macro("SST_FBI_DACTYPE_ICS")
#undef SST_FBI_DACTYPE_PROXY
#pragma pop_macro("SST_FBI_DACTYPE_PROXY")
#undef SST_FBI_DACTYPE_TI
#pragma pop_macro("SST_FBI_DACTYPE_TI")
#undef SST_FBI_MEM_TYPE
#pragma pop_macro("SST_FBI_MEM_TYPE")
#undef SST_FBI_MEM_TYPE_SHIFT
#pragma pop_macro("SST_FBI_MEM_TYPE_SHIFT")
#undef SST_FIFOLEVEL
#pragma pop_macro("SST_FIFOLEVEL")
#undef SST_FT_CLK_DEL_ADJ
#pragma pop_macro("SST_FT_CLK_DEL_ADJ")
#undef SST_FT_CLK_DEL_ADJ_SHIFT
#pragma pop_macro("SST_FT_CLK_DEL_ADJ_SHIFT")
#undef SST_GPIO_3
#pragma pop_macro("SST_GPIO_3")
#undef SST_GRX_RESET
#pragma pop_macro("SST_GRX_RESET")
#undef SST_INITWR_EN
#pragma pop_macro("SST_INITWR_EN")
#undef SST_INVERT_HSYNC
#pragma pop_macro("SST_INVERT_HSYNC")
#undef SST_INVERT_VSYNC
#pragma pop_macro("SST_INVERT_VSYNC")
#undef SST_LFB_565
#pragma pop_macro("SST_LFB_565")
#undef SST_LFB_FORMAT_SHIFT
#pragma pop_macro("SST_LFB_FORMAT_SHIFT")
#undef SST_LFB_ADDR
#pragma pop_macro("SST_LFB_ADDR")
#undef SST_LFB_BIT
#pragma pop_macro("SST_LFB_BIT")
#undef SST_LFB_READBACKBUFFER
#pragma pop_macro("SST_LFB_READBACKBUFFER")
#undef SST_LFB_READBUFSELECT_SHIFT
#pragma pop_macro("SST_LFB_READBUFSELECT_SHIFT")
#undef SST_LFB_READDEPTHABUFFER
#pragma pop_macro("SST_LFB_READDEPTHABUFFER")
#undef SST_LFB_READFRONTBUFFER
#pragma pop_macro("SST_LFB_READFRONTBUFFER")
#undef SST_LFB_READ_EN
#pragma pop_macro("SST_LFB_READ_EN")
#undef SST_LFB_RGBALANES_ARGB
#pragma pop_macro("SST_LFB_RGBALANES_ARGB")
#undef SST_LFB_RGBALANES_SHIFT
#pragma pop_macro("SST_LFB_RGBALANES_SHIFT")
#undef SST_LFB_WRITEBACKBUFFER
#pragma pop_macro("SST_LFB_WRITEBACKBUFFER")
#undef SST_LFB_WRITEBUFSELECT_SHIFT
#pragma pop_macro("SST_LFB_WRITEBUFSELECT_SHIFT")
#undef SST_LFB_WRITEFRONTBUFFER
#pragma pop_macro("SST_LFB_WRITEFRONTBUFFER")
#undef SST_LFB_ZZ
#pragma pop_macro("SST_LFB_ZZ")
#undef SST_MEM_FIFO_BURST_HWM
#pragma pop_macro("SST_MEM_FIFO_BURST_HWM")
#undef SST_MEM_FIFO_BURST_HWM_SHIFT
#pragma pop_macro("SST_MEM_FIFO_BURST_HWM_SHIFT")
#undef SST_MEM_FIFO_EN
#pragma pop_macro("SST_MEM_FIFO_EN")
#undef SST_MEM_FIFO_HWM
#pragma pop_macro("SST_MEM_FIFO_HWM")
#undef SST_MEM_FIFO_HWM_SHIFT
#pragma pop_macro("SST_MEM_FIFO_HWM_SHIFT")
#undef SST_MEM_FIFO_LWM
#pragma pop_macro("SST_MEM_FIFO_LWM")
#undef SST_MEM_FIFO_LWM_SHIFT
#pragma pop_macro("SST_MEM_FIFO_LWM_SHIFT")
#undef SST_MEM_FIFO_ROW_BASE
#pragma pop_macro("SST_MEM_FIFO_ROW_BASE")
#undef SST_MEM_FIFO_ROW_BASE_SHIFT
#pragma pop_macro("SST_MEM_FIFO_ROW_BASE_SHIFT")
#undef SST_MEM_FIFO_ROW_ROLL
#pragma pop_macro("SST_MEM_FIFO_ROW_ROLL")
#undef SST_MEM_FIFO_ROW_ROLL_SHIFT
#pragma pop_macro("SST_MEM_FIFO_ROW_ROLL_SHIFT")
#undef SST_P8_ARGB6666
#pragma pop_macro("SST_P8_ARGB6666")
#undef SST_PCI_BUS_SNOOP_DEFAULT
#pragma pop_macro("SST_PCI_BUS_SNOOP_DEFAULT")
#undef SST_PCI_FIFOWR_EN
#pragma pop_macro("SST_PCI_FIFOWR_EN")
#undef SST_PCI_FIFO_LWM
#pragma pop_macro("SST_PCI_FIFO_LWM")
#undef SST_PCI_FIFO_LWM_SHIFT
#pragma pop_macro("SST_PCI_FIFO_LWM_SHIFT")
#undef SST_PCI_FIFO_RESET
#pragma pop_macro("SST_PCI_FIFO_RESET")
#undef SST_PCI_RDWS_2
#pragma pop_macro("SST_PCI_RDWS_2")
#undef SST_PCI_WRWS_1
#pragma pop_macro("SST_PCI_WRWS_1")
#undef SST_RGB565
#pragma pop_macro("SST_RGB565")
#undef SST_RGBSEL_C1
#pragma pop_macro("SST_RGBSEL_C1")
#undef SST_RGBSELECT_SHIFT
#pragma pop_macro("SST_RGBSELECT_SHIFT")
#undef SST_RGBSEL_TREXOUT
#pragma pop_macro("SST_RGBSEL_TREXOUT")
#undef SST_RGBSEL_TMUOUT
#pragma pop_macro("SST_RGBSEL_TMUOUT")
#undef SST_RGBWRMASK
#pragma pop_macro("SST_RGBWRMASK")
#undef SST_SCANLINE_SLI_SLV
#pragma pop_macro("SST_SCANLINE_SLI_SLV")
#undef SST_SCANLINE_SLV_OWNPCI
#pragma pop_macro("SST_SCANLINE_SLV_OWNPCI")
#undef SST_SCAN_DOUBLE_HORIZ
#pragma pop_macro("SST_SCAN_DOUBLE_HORIZ")
#undef SST_SCAN_DOUBLE_VERT
#pragma pop_macro("SST_SCAN_DOUBLE_VERT")
#undef SST_SIPROCESS_OSC_CNTR
#pragma pop_macro("SST_SIPROCESS_OSC_CNTR")
#undef SST_SIPROCESS_OSC_CNTR_RESET_N
#pragma pop_macro("SST_SIPROCESS_OSC_CNTR_RESET_N")
#undef SST_SIPROCESS_OSC_CNTR_RUN
#pragma pop_macro("SST_SIPROCESS_OSC_CNTR_RUN")
#undef SST_SIPROCESS_OSC_NAND_SEL
#pragma pop_macro("SST_SIPROCESS_OSC_NAND_SEL")
#undef SST_SIPROCESS_OSC_NOR_SEL
#pragma pop_macro("SST_SIPROCESS_OSC_NOR_SEL")
#undef SST_SIPROCESS_PCI_CNTR
#pragma pop_macro("SST_SIPROCESS_PCI_CNTR")
#undef SST_SIPROCESS_PCI_CNTR_SHIFT
#pragma pop_macro("SST_SIPROCESS_PCI_CNTR_SHIFT")
#undef SST_SLI_DETECT
#pragma pop_macro("SST_SLI_DETECT")
#undef SST_SLI_SNOOP_EN
#pragma pop_macro("SST_SLI_SNOOP_EN")
#undef SST_SLI_SNOOP_MEMBASE
#pragma pop_macro("SST_SLI_SNOOP_MEMBASE")
#undef SST_SLI_SNOOP_MEMBASE_SHIFT
#pragma pop_macro("SST_SLI_SNOOP_MEMBASE_SHIFT")
#undef SST_SLI_SWAP_VACTIVE
#pragma pop_macro("SST_SLI_SWAP_VACTIVE")
#undef SST_SLI_SWAP_VACTIVE_SHIFT
#pragma pop_macro("SST_SLI_SWAP_VACTIVE_SHIFT")
#undef SST_SLI_SWAP_VACTIVE_DRAG
#pragma pop_macro("SST_SLI_SWAP_VACTIVE_DRAG")
#undef SST_SLI_SWAP_VACTIVE_DRAG_SHIFT
#pragma pop_macro("SST_SLI_SWAP_VACTIVE_DRAG_SHIFT")
#undef SST_SLI_SYNC_MASTER
#pragma pop_macro("SST_SLI_SYNC_MASTER")
#undef SST_ST_FRACBITS
#pragma pop_macro("SST_ST_FRACBITS")
#undef SST_SWAPBUFPENDING
#pragma pop_macro("SST_SWAPBUFPENDING")
#undef SST_SWAPBUFPENDING_SHIFT
#pragma pop_macro("SST_SWAPBUFPENDING_SHIFT")
#undef SST_SWAP_ALGORITHM
#pragma pop_macro("SST_SWAP_ALGORITHM")
#undef SST_SWAP_ALGORITHM_SHIFT
#pragma pop_macro("SST_SWAP_ALGORITHM_SHIFT")
#undef SST_SWAP_DACDATA0
#pragma pop_macro("SST_SWAP_DACDATA0")
#undef SST_SWAP_SLISYNC
#pragma pop_macro("SST_SWAP_SLISYNC")
#undef SST_SWAP_VSYNC
#pragma pop_macro("SST_SWAP_VSYNC")
#undef SST_TCA_PASS
#pragma pop_macro("SST_TCA_PASS")
#undef SST_TCA_MONE
#pragma pop_macro("SST_TCA_MONE")
#undef SST_TCA_MSELECT_SHIFT
#pragma pop_macro("SST_TCA_MSELECT_SHIFT")
#undef SST_TCA_REPLACE
#pragma pop_macro("SST_TCA_REPLACE")
#undef SST_TCA_ZERO_OTHER
#pragma pop_macro("SST_TCA_ZERO_OTHER")
#undef SST_TCA_ADD_CLOCAL
#pragma pop_macro("SST_TCA_ADD_CLOCAL")
#undef SST_TCA_ZERO
#pragma pop_macro("SST_TCA_ZERO")
#undef SST_TCA_MZERO
#pragma pop_macro("SST_TCA_MZERO")
#undef SST_TCA_REVERSE_BLEND
#pragma pop_macro("SST_TCA_REVERSE_BLEND")
#undef SST_TC_PASS
#pragma pop_macro("SST_TC_PASS")
#undef SST_TC_MONE
#pragma pop_macro("SST_TC_MONE")
#undef SST_TC_MSELECT_SHIFT
#pragma pop_macro("SST_TC_MSELECT_SHIFT")
#undef SST_TC_REPLACE
#pragma pop_macro("SST_TC_REPLACE")
#undef SST_TC_ZERO_OTHER
#pragma pop_macro("SST_TC_ZERO_OTHER")
#undef SST_TC_ADD_CLOCAL
#pragma pop_macro("SST_TC_ADD_CLOCAL")
#undef SST_TEX_RESET_FIFO
#pragma pop_macro("SST_TEX_RESET_FIFO")
#undef SST_TEX_RESET_GRX
#pragma pop_macro("SST_TEX_RESET_GRX")
#undef SST_TEX_SCANLINE_INTERLEAVE_SLAVE
#pragma pop_macro("SST_TEX_SCANLINE_INTERLEAVE_SLAVE")
#undef SST_TEX_SEND_CONFIG_SEL_SHIFT
#pragma pop_macro("SST_TEX_SEND_CONFIG_SEL_SHIFT")
#undef SST_TEX_TF_CLK_DEL_ADJ
#pragma pop_macro("SST_TEX_TF_CLK_DEL_ADJ")
#undef SST_TEX_TF_CLK_DEL_ADJ_SHIFT
#pragma pop_macro("SST_TEX_TF_CLK_DEL_ADJ_SHIFT")
#undef SST_TF_FIFO_THRESH
#pragma pop_macro("SST_TF_FIFO_THRESH")
#undef SST_TF_FIFO_THRESH_SHIFT
#pragma pop_macro("SST_TF_FIFO_THRESH_SHIFT")
#undef SST_TMU_BUSY
#pragma pop_macro("SST_TMU_BUSY")
#undef SST_TREX0INIT0_DEFAULT
#pragma pop_macro("SST_TREX0INIT0_DEFAULT")
#undef SST_TREXINIT0_DEFAULT
#pragma pop_macro("SST_TREXINIT0_DEFAULT")
#undef SST_EN_TEX_MEM_REFRESH
#pragma pop_macro("SST_EN_TEX_MEM_REFRESH")
#undef SST_TEX_MEM_REFRESH_SHIFT
#pragma pop_macro("SST_TEX_MEM_REFRESH_SHIFT")
#undef SST_TEX_MEM_PAGE_SIZE_9BITS
#pragma pop_macro("SST_TEX_MEM_PAGE_SIZE_9BITS")
#undef SST_TEX_MEM_PAGE_SIZE_SHIFT
#pragma pop_macro("SST_TEX_MEM_PAGE_SIZE_SHIFT")
#undef SST_TEX_MEM_SECOND_RAS_BIT_BIT18
#pragma pop_macro("SST_TEX_MEM_SECOND_RAS_BIT_BIT18")
#undef SST_TEX_MEM_SECOND_RAS_BIT_SHIFT
#pragma pop_macro("SST_TEX_MEM_SECOND_RAS_BIT_SHIFT")
#undef SST_TEX_MEM_TYPE_EDO
#pragma pop_macro("SST_TEX_MEM_TYPE_EDO")
#undef SST_TEX_MEM_TYPE_SHIFT
#pragma pop_macro("SST_TEX_MEM_TYPE_SHIFT")
#undef SST_TEX_MEM_DATA_SIZE_16BIT
#pragma pop_macro("SST_TEX_MEM_DATA_SIZE_16BIT")
#undef SST_TEX_MEM_DO_EXTRA_CAS
#pragma pop_macro("SST_TEX_MEM_DO_EXTRA_CAS")
#undef SST_TEX_MEM2
#pragma pop_macro("SST_TEX_MEM2")
#undef SST_TREX0INIT1_DEFAULT
#pragma pop_macro("SST_TREX0INIT1_DEFAULT")
#undef SST_TREXINIT1_DEFAULT
#pragma pop_macro("SST_TREXINIT1_DEFAULT")
#undef SST_TEX_SCANLINE_INTERLEAVE_MASTER
#pragma pop_macro("SST_TEX_SCANLINE_INTERLEAVE_MASTER")
#undef SST_TEX_FT_FIFO_SIL_SHIFT
#pragma pop_macro("SST_TEX_FT_FIFO_SIL_SHIFT")
#undef SST_TEX_TT_FIFO_SIL_SHIFT
#pragma pop_macro("SST_TEX_TT_FIFO_SIL_SHIFT")
#undef SST_TEX_RG_TTCII_INH
#pragma pop_macro("SST_TEX_RG_TTCII_INH")
#undef SST_TEX_USE_RG_TTCII_INH
#pragma pop_macro("SST_TEX_USE_RG_TTCII_INH")
#undef SST_TEX_SEND_CONFIG
#pragma pop_macro("SST_TEX_SEND_CONFIG")
#undef SST_TEX_PALETTE_DEL_SHIFT
#pragma pop_macro("SST_TEX_PALETTE_DEL_SHIFT")
#undef SST_TREX1INIT0_DEFAULT
#pragma pop_macro("SST_TREX1INIT0_DEFAULT")
#undef SST_TREX1INIT1_DEFAULT
#pragma pop_macro("SST_TREX1INIT1_DEFAULT")
#undef SST_TREX2INIT0_DEFAULT
#pragma pop_macro("SST_TREX2INIT0_DEFAULT")
#undef SST_TREX2INIT1_DEFAULT
#pragma pop_macro("SST_TREX2INIT1_DEFAULT")
#undef SST_VIDEO_24BPP_EN
#pragma pop_macro("SST_VIDEO_24BPP_EN")
#undef SST_VIDEO_BLANK_EN
#pragma pop_macro("SST_VIDEO_BLANK_EN")
#undef SST_VIDEO_BLANK_OE_EN
#pragma pop_macro("SST_VIDEO_BLANK_OE_EN")
#undef SST_VIDEO_BUFFER_OFFSET
#pragma pop_macro("SST_VIDEO_BUFFER_OFFSET")
#undef SST_VIDEO_BUFFER_OFFSET_SHIFT
#pragma pop_macro("SST_VIDEO_BUFFER_OFFSET_SHIFT")
#undef SST_VIDEO_CLK_SLAVE_OE_EN
#pragma pop_macro("SST_VIDEO_CLK_SLAVE_OE_EN")
#undef SST_VIDEO_DATA_OE_EN
#pragma pop_macro("SST_VIDEO_DATA_OE_EN")
#undef SST_VIDEO_DCLK_OE_EN
#pragma pop_macro("SST_VIDEO_DCLK_OE_EN")
#undef SST_VIDEO_FIFO_THRESH
#pragma pop_macro("SST_VIDEO_FIFO_THRESH")
#undef SST_VIDEO_FIFO_THRESH_SHIFT
#pragma pop_macro("SST_VIDEO_FIFO_THRESH_SHIFT")
#undef SST_VIDEO_FILTER_EN
#pragma pop_macro("SST_VIDEO_FILTER_EN")
#undef SST_VIDEO_HBACKPORCH_SHIFT
#pragma pop_macro("SST_VIDEO_HBACKPORCH_SHIFT")
#undef SST_VIDEO_HSYNC_OFF_SHIFT
#pragma pop_macro("SST_VIDEO_HSYNC_OFF_SHIFT")
#undef SST_VIDEO_HSYNC_ON_SHIFT
#pragma pop_macro("SST_VIDEO_HSYNC_ON_SHIFT")
#undef SST_VIDEO_HVSYNC_OE_EN
#pragma pop_macro("SST_VIDEO_HVSYNC_OE_EN")
#undef SST_VIDEO_MASK
#pragma pop_macro("SST_VIDEO_MASK")
#undef SST_VIDEO_RESET
#pragma pop_macro("SST_VIDEO_RESET")
#undef SST_VIDEO_TILES_IN_X
#pragma pop_macro("SST_VIDEO_TILES_IN_X")
#undef SST_VIDEO_TILES_IN_X_SHIFT
#pragma pop_macro("SST_VIDEO_TILES_IN_X_SHIFT")
#undef SST_VIDEO_TILES_IN_X_LSB
#pragma pop_macro("SST_VIDEO_TILES_IN_X_LSB")
#undef SST_VIDEO_TILES_IN_X_LSB_SHIFT
#pragma pop_macro("SST_VIDEO_TILES_IN_X_LSB_SHIFT")
#undef SST_VIDEO_TILES_IN_X_MSB
#pragma pop_macro("SST_VIDEO_TILES_IN_X_MSB")
#undef SST_VIDEO_TILES_IN_X_MSB_SHIFT
#pragma pop_macro("SST_VIDEO_TILES_IN_X_MSB_SHIFT")
#undef SST_VIDEO_TILES_MASK
#pragma pop_macro("SST_VIDEO_TILES_MASK")
#undef SST_VIDEO_VBACKPORCH_SHIFT
#pragma pop_macro("SST_VIDEO_VBACKPORCH_SHIFT")
#undef SST_VIDEO_VCLK_2X_INPUT_DEL
#pragma pop_macro("SST_VIDEO_VCLK_2X_INPUT_DEL")
#undef SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT
#pragma pop_macro("SST_VIDEO_VCLK_2X_INPUT_DEL_SHIFT")
#undef SST_VIDEO_VCLK_2X_OUTPUT_DEL
#pragma pop_macro("SST_VIDEO_VCLK_2X_OUTPUT_DEL")
#undef SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT
#pragma pop_macro("SST_VIDEO_VCLK_2X_OUTPUT_DEL_SHIFT")
#undef SST_VIDEO_VCLK_DEL
#pragma pop_macro("SST_VIDEO_VCLK_DEL")
#undef SST_VIDEO_VCLK_DEL_SHIFT
#pragma pop_macro("SST_VIDEO_VCLK_DEL_SHIFT")
#undef SST_VIDEO_VCLK_DIV2
#pragma pop_macro("SST_VIDEO_VCLK_DIV2")
#undef SST_VIDEO_VCLK_SEL_SHIFT
#pragma pop_macro("SST_VIDEO_VCLK_SEL_SHIFT")
#undef SST_VIDEO_VCLK_SEL
#pragma pop_macro("SST_VIDEO_VCLK_SEL")
#undef SST_VIDEO_VID_CLK_2X
#pragma pop_macro("SST_VIDEO_VID_CLK_2X")
#undef SST_VIDEO_VID_CLK_SLAVE
#pragma pop_macro("SST_VIDEO_VID_CLK_SLAVE")
#undef SST_VIDEO_VSYNC_OFF_SHIFT
#pragma pop_macro("SST_VIDEO_VSYNC_OFF_SHIFT")
#undef SST_VIDEO_VSYNC_ON_SHIFT
#pragma pop_macro("SST_VIDEO_VSYNC_ON_SHIFT")
#undef SST_VIDEO_XDIM_SHIFT
#pragma pop_macro("SST_VIDEO_XDIM_SHIFT")
#undef SST_VIDEO_YDIM_SHIFT
#pragma pop_macro("SST_VIDEO_YDIM_SHIFT")
#undef SST_VID_CLK_2X_OUT_OE_EN
#pragma pop_macro("SST_VID_CLK_2X_OUT_OE_EN")
#undef SST_VID_CLK_DAC_DATA16_SEL
#pragma pop_macro("SST_VID_CLK_DAC_DATA16_SEL")
#undef SST_VRETRACE
#pragma pop_macro("SST_VRETRACE")
#undef SST_XY_FRACBITS
#pragma pop_macro("SST_XY_FRACBITS")
#undef SST_XY_INTBITS
#pragma pop_macro("SST_XY_INTBITS")
#undef SST_YORIGIN_TOP
#pragma pop_macro("SST_YORIGIN_TOP")
#undef SST_YORIGIN_TOP_SHIFT
#pragma pop_macro("SST_YORIGIN_TOP_SHIFT")
#undef SST_ZAWRMASK
#pragma pop_macro("SST_ZAWRMASK")
#undef XY_ONE
#pragma pop_macro("XY_ONE")
#undef kDefaultVoodoo2Gamma
#pragma pop_macro("kDefaultVoodoo2Gamma")
#undef BIT
#undef FXBIT
#undef VINIT_OFFSET
#undef VINIT_TMU
