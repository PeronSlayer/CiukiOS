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

/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):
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
#define COLOR24_6666TOCOLOR32(X)                                         (((((X >> 0) & 0x3F) << 2) | (((X >> 4) & 0x3) << 0)) |             ((((X >> 6) & 0x3F) << 10) | (((X >> 10) & 0x3) << 8)) |           ((((X >> 12) & 0x3F) << 18) | (((X >> 16) & 0x3) << 16)) |         ((((X >> 18) & 0x3F) << 26) | (((X >> 22) & 0x3) << 24)))
#define COLOR32TOCOLOR24_6666(X)              ((((X >> 2) & 0x3F) << 0) |              (((X >> 10) & 0x3F) << 6) |             (((X >> 18) & 0x3F) << 12) |            (((X >> 26) & 0x3F) << 18))
#define SENSE0 0xBADBEEF1
#define SENSE1 0xF2A916B5
#define SENSE2 0x92F56EB0
#define SST1_PCI_BUS_SNOOP0 0x44u
#define SST1_PCI_BUS_SNOOP1 0x48u
#define SST1_PCI_INIT_ENABLE 0x40u
#define SST1_PCI_SIPROCESS 0x54u
#define SST_AI88                 (13u<<SST_TFORMAT_SHIFT)
#define SST_TFORMAT_SHIFT       8
#define SST_ALT_REGMAPPING              BIT(0)
#define SST_BUFFER_ALLOC                   (0x3u << SST_BUFFER_ALLOC_SHIFT)
#define SST_BUFFER_ALLOC_SHIFT             9
#define SST_BUFFER_ALLOC_2C0Z       (0x0u << SST_BUFFER_ALLOC_SHIFT)
#define SST_BUFFER_ALLOC_2C1Z       (0x0u << SST_BUFFER_ALLOC_SHIFT)
#define SST_BUFFER_ALLOC_3C0Z       (0x1u << SST_BUFFER_ALLOC_SHIFT)
#define SST_BUFFER_ALLOC_3C1Z       (0x2u << SST_BUFFER_ALLOC_SHIFT)
#define SST_BUSY                BIT(9)
#define SST_CC_MONE              (0u<<SST_CC_MSELECT_SHIFT)
#define SST_CC_MSELECT_SHIFT    10
#define SST_CC_PASS       (SST_CC_MONE)
#define SST_CHROMARANGE_BLOCK_OR BIT(27)// Union of all colors.
#define SST_CHROMARANGE_BLUE_EX	 BIT(24)// Blue value in exclusive mode
#define SST_CHROMARANGE_GREEN_EX BIT(25)// Green value in exclusive mode
#define SST_CHROMARANGE_RED_EX   BIT(26)// Red  value in exclusive mode
#define SST_CLUTDATA_BLUE_SHIFT            0
#define SST_CLUTDATA_GREEN_SHIFT           8
#define SST_CLUTDATA_INDEX_SHIFT           24
#define SST_CLUTDATA_RED_SHIFT             16
#define SST_CMDFIFO_ADDR                   BIT(21)
#define SST_CMDFIFO_DISABLE_HOLES          BIT(10)
#define SST_CMDFIFO_END_SHIFT	16
#define SST_CMDFIFO_PCI_TIMEOUT          (0x7FUL<<SST_CMDFIFO_PCI_TIMEOUT_SHIFT)
#define SST_CMDFIFO_PCI_TIMEOUT_SHIFT      20
#define SST_CMDFIFO_RDFETCH_THRESH    (0x1FUL<<SST_CMDFIFO_RDFETCH_THRESH_SHIFT)
#define SST_CMDFIFO_RDFETCH_THRESH_SHIFT   11
#define SST_CMDFIFO_REGS_SYNC_READS	BIT(17)
#define SST_CMDFIFO_REGS_SYNC_WRITES	BIT(16)
#define SST_DISEN_RD_AHEAD_WR_RD        BIT(31)
#define SST_DISPLAYED_BUFFER    (0x3u<<SST_DISPLAYED_BUFFER_SHIFT)
#define SST_DISPLAYED_BUFFER_SHIFT 10
#define SST_DRAM_BANKING_CONFIG         BIT(1)
#define SST_DRAM_REFRESH_16MS              (0x30u << SST_DRAM_REFRESH_CNTR_SHIFT)
#define SST_DRAM_REFRESH_CNTR_SHIFT     23
#define SST_DRAM_REFRESH_CNTR            (0x1FFu<<SST_DRAM_REFRESH_CNTR_SHIFT)
#define SST_DRAWBUFFER_FRONT            (0u<<SST_DRAWBUFFER_SHIFT)
#define SST_DRAWBUFFER_SHIFT    14
#define SST_ENCHROMAKEY         BIT(1)
#define SST_ENCHROMARANGE        BIT(28)
#define SST_ENDITHER            BIT(8)
#define SST_ENTEXTUREMAP        BIT(27)
#define SST_EN_CMDFIFO			BIT(8)
#define SST_EN_CMDFIFO_OFFSCREEN	BIT(9)
#define SST_EN_DRAM_BANKED              BIT(20)
#define SST_EN_DRAM_RD_AHEAD_FIFO       BIT(21)
#define SST_EN_DRAM_REFRESH             BIT(22)
#define SST_EN_ENDIAN_SWAPPING             BIT(3)
#define SST_EN_FAST_RAS_READ            BIT(5)
#define SST_EN_FAST_RD_AHEAD_WR         BIT(7)
#define SST_EN_LFB_MEMFIFO      BIT(11)
#define SST_EN_LFB_RDAHEAD                 BIT(1)
#define SST_EN_TEX_MEMFIFO      BIT(12)
#define SST_EN_TEX_MEM_SECOND_RAS          BIT(14)
#define SST_EN_VGA_PASSTHRU     BIT(0)
#define SST_FBIINIT0_DEFAULT               (0x00000410 | SST_EN_TEX_MEMFIFO |                                              SST_EN_LFB_MEMFIFO)
#define SST_FBIINIT1_DEFAULT               0x00201102
#define SST_FBIINIT2_DEFAULT               0x80000040
#define SST_FBIINIT3_DEFAULT               (0x001E4000|SST_TEXMAP_DISABLE)
#define SST_TEXMAP_DISABLE                 BIT(6)
#define SST_FBIINIT4_DEFAULT               0x00000001
#define SST_FBIINIT5_DEFAULT    (SST_HVRETRACE_SYNC_READS |     SST_GAMMA_CORRECT_16BPP_EN |     SST_GPIO_1_SEL)
#define SST_HVRETRACE_SYNC_READS           BIT(15)
#define SST_GAMMA_CORRECT_16BPP_EN         BIT(22)
#define SST_GPIO_1_SEL                     BIT(27)
#define SST_FBIINIT6_DEFAULT               0x0
#define SST_FBIINIT7_DEFAULT    (SST_TEXMEMWR_BURST_EN | SST_TMU_CHROMA_REG_WR_EN)
#define SST_TEXMEMWR_BURST_EN              BIT(27)
#define SST_TMU_CHROMA_REG_WR_EN           BIT(19)
#define SST_FBI_BUSY            BIT(7)
#define SST_FBI_DACTYPE_ATT                0
#define SST_FBI_DACTYPE_ICS                1
#define SST_FBI_DACTYPE_PROXY              3  /* for single-dac SLI */
#define SST_FBI_DACTYPE_TI                 2
#define SST_FBI_MEM_TYPE                   (0x7u<<SST_FBI_MEM_TYPE_SHIFT)
#define SST_FBI_MEM_TYPE_SHIFT             8
#define SST_FIFOLEVEL           0x3F
#define SST_FT_CLK_DEL_ADJ                 (0xFu<<SST_FT_CLK_DEL_ADJ_SHIFT)
#define SST_FT_CLK_DEL_ADJ_SHIFT           13
#define SST_GPIO_3                         (0x3u<<11)
#define SST_GRX_RESET                      BIT(1)
#define SST_INITWR_EN                   BIT(0)
#define SST_LFB_565              (0u<<SST_LFB_FORMAT_SHIFT)
#define SST_LFB_FORMAT_SHIFT    0
#define SST_LFB_ADDR            SST_LFB_BIT
#define SST_LFB_BIT             BIT(22)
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
#define SST_MEM_FIFO_ROW_BASE              (0x3FFu<<SST_MEM_FIFO_ROW_BASE_SHIFT)
#define SST_MEM_FIFO_ROW_BASE_SHIFT        8
#define SST_P8_ARGB6666          (6u<<SST_TFORMAT_SHIFT)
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
#define SST_SIPROCESS_OSC_CNTR             0xFFFF
#define SST_SIPROCESS_OSC_CNTR_RESET_N     0
#define SST_SIPROCESS_OSC_CNTR_RUN         BIT(28)
#define SST_SIPROCESS_OSC_NAND_SEL         0
#define SST_SIPROCESS_OSC_NOR_SEL          BIT(29)
#define SST_SIPROCESS_PCI_CNTR             (0xFFFu<<SST_SIPROCESS_PCI_CNTR_SHIFT)
#define SST_SIPROCESS_PCI_CNTR_SHIFT       16
#define SST_SLI_DETECT                     BIT(14)
#define SST_ST_FRACBITS 18
#define SST_SWAP_ALGORITHM                 (0x3u<<SST_SWAP_ALGORITHM_SHIFT)
#define SST_SWAP_ALGORITHM_SHIFT           9
#define SST_SWAP_VSYNC              (0u<<SST_SWAP_ALGORITHM_SHIFT)
#define SST_TCA_PASS      (SST_TCA_MONE)
#define SST_TCA_MONE             (0u<<SST_TCA_MSELECT_SHIFT)
#define SST_TCA_MSELECT_SHIFT   23
#define SST_TCA_REPLACE   (SST_TCA_ZERO_OTHER | SST_TCA_ADD_CLOCAL)
#define SST_TCA_ZERO_OTHER      BIT(21)
#define SST_TCA_ADD_CLOCAL      BIT(27)
#define SST_TCA_ZERO      (SST_TCA_MZERO)
#define SST_TCA_MZERO (SST_TCA_MONE | SST_TCA_REVERSE_BLEND)
#define SST_TCA_REVERSE_BLEND   BIT(26)
#define SST_TC_PASS       (SST_TC_MONE)
#define SST_TC_MONE              (0u<<SST_TC_MSELECT_SHIFT)
#define SST_TC_MSELECT_SHIFT    14
#define SST_TC_REPLACE    (SST_TC_ZERO_OTHER | SST_TC_ADD_CLOCAL)
#define SST_TC_ZERO_OTHER       BIT(12)
#define SST_TC_ADD_CLOCAL       BIT(18)
#define SST_TEX_RESET_FIFO                 BIT(19)
#define SST_TEX_RESET_GRX                  BIT(20)
#define SST_TEX_SEND_CONFIG_SEL_SHIFT      23
#define SST_TEX_TF_CLK_DEL_ADJ             (0xFu<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT)
#define SST_TEX_TF_CLK_DEL_ADJ_SHIFT       12
#define SST_TF_FIFO_THRESH                 (0x1Fu<<SST_TF_FIFO_THRESH_SHIFT)
#define SST_TF_FIFO_THRESH_SHIFT           17
#define SST_TMU_BUSY            BIT(8)
#define SST_TREX0INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#define SST_TREXINIT0_DEFAULT    ( (SST_EN_TEX_MEM_REFRESH)     | (0x020u << SST_TEX_MEM_REFRESH_SHIFT)    | (SST_TEX_MEM_PAGE_SIZE_9BITS)    | (SST_TEX_MEM_SECOND_RAS_BIT_BIT18)    | (SST_EN_TEX_MEM_SECOND_RAS)    | (SST_TEX_MEM_TYPE_EDO)    | (SST_TEX_MEM_DATA_SIZE_16BIT)    | (0 & SST_TEX_MEM_DO_EXTRA_CAS)    | (0 & SST_TEX_MEM2)  )
#define SST_EN_TEX_MEM_REFRESH             BIT(0)
#define SST_TEX_MEM_REFRESH_SHIFT          1
#define SST_TEX_MEM_PAGE_SIZE_9BITS        (0x1u<<SST_TEX_MEM_PAGE_SIZE_SHIFT)
#define SST_TEX_MEM_PAGE_SIZE_SHIFT        10
#define SST_TEX_MEM_SECOND_RAS_BIT_BIT18   (0x1u<<SST_TEX_MEM_SECOND_RAS_BIT_SHIFT)
#define SST_TEX_MEM_SECOND_RAS_BIT_SHIFT   12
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
#define SST_TEX_TT_FIFO_SIL_SHIFT          7
#define SST_TEX_RG_TTCII_INH               BIT(16)
#define SST_TEX_USE_RG_TTCII_INH           BIT(17)
#define SST_TEX_SEND_CONFIG                BIT(18)
#define SST_TEX_PALETTE_DEL_SHIFT          21
#define SST_TREX1INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#define SST_TREX1INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#define SST_TREX2INIT0_DEFAULT             SST_TREXINIT0_DEFAULT
#define SST_TREX2INIT1_DEFAULT              SST_TREXINIT1_DEFAULT
#define SST_VIDEO_BLANK_EN              BIT(12)
#define SST_VIDEO_BUFFER_OFFSET         (0x1FFu<<SST_VIDEO_BUFFER_OFFSET_SHIFT)
#define SST_VIDEO_BUFFER_OFFSET_SHIFT   11
#define SST_VIDEO_CLK_SLAVE_OE_EN          BIT(11)
#define SST_VIDEO_DATA_OE_EN            BIT(13)
#define SST_VIDEO_DCLK_OE_EN            BIT(16)
#define SST_VIDEO_HVSYNC_OE_EN          BIT(15)
#define SST_VIDEO_RESET                 BIT(8)
#define SST_VIDEO_TILES_IN_X_LSB           (1u<<SST_VIDEO_TILES_IN_X_LSB_SHIFT)
#define SST_VIDEO_TILES_IN_X_LSB_SHIFT     30
#define SST_VIDEO_TILES_IN_X_MSB_SHIFT     24
#define SST_VIDEO_TILES_IN_X_SHIFT      4
#define SST_VIDEO_TILES_MASK               0x010000F0
#define SST_VID_CLK_2X_OUT_OE_EN           BIT(12)
#define SST_VRETRACE            BIT(6)
#define SST_XY_FRACBITS  4
#define SST_XY_INTBITS  12
#define SST_ZAWRMASK            BIT(10)
#define XY_ONE (1u<<SST_XY_FRACBITS)
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitRegisters(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitShutdown(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitCalcGrxClk(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGrxClk(struct voodoo_init *u, void *sstbase);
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
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetVidClk(struct voodoo_init *u, void *sstbase, uint32_t vidClkFreq);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetGrxClk(struct voodoo_init *u, void *sstbase,
                                             struct voodoo_init_clock *sstGrxClk);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoShutdown(struct voodoo_init *u, void *sstbase,
                                                 FxBool switchPassThruToVGA);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetClkDelays(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitMonitorDetect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool
vinit_cvg_sst1InitAllocBuffersDirect(struct voodoo_init *u, void *sstbase, FxU32 nColorBuffs, FxU32 nAuxBuffs);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitAllocBuffers(struct voodoo_init *u, void *sstbase, FxU32 nColorBuffs, FxU32 nAuxBuffs);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries, FxU32 *r, FxU32 *g, FxU32 *b);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitSliDetect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxU32 vinit_cvg_sst1InitSliPaired(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitRegisters(struct voodoo_init *u, void *sstbase)
{
    (void)sstbase;
    FxU32 n, tf_fifo_thresh;
    FxU32 ft_clkdel, tf0_clkdel, tf1_clkdel, tf2_clkdel;
    struct voodoo_init_clock sstGrxClk;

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
    if(!vinit_clock(u, 16000u, &sstGrxClk))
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
    vinit_cvg_sst1InitSetResolution(u, sstbase, &u->timing640, 0);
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
    struct voodoo_init_clock sstGrxClk;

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
       (vinit_read(u, sstbase, VINIT_OFFSET(fbiInit7)) & SST_EN_CMDFIFO))
       vinit_cvg_sst1InitCmdFifo(u, sstbase, FXFALSE, (void *) NULL, (void *) NULL,
        (void *) NULL, NULL);

    vinit_cvg_sst1InitIdle(u, sstbase);

    if(sliEnabled && !vinit_getenv(u, ("SSTV2_NOSHUTDOWN"))) {
        if(vinit_shutdown_sli(u, sstbase) == FXFALSE)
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
        vinit_clock(u, 30000u, &sstGrxClk);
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
    struct voodoo_init_clock sstGrxClk;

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
    if(vinit_clock(u, vinit_mhz(u, u->b->grx_mhz),
      &sstGrxClk) == FXFALSE)
        return(FXFALSE);

    return(vinit_cvg_sst1InitSetGrxClk(u, sstbase, &sstGrxClk));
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

	vinit_cvg_sst1InitSetResolution(u, sstbase, &u->timing800, 1);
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
	vinit_cvg_sst1InitSetResolution(u, sstbase, &u->timing640, 0);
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

    if((u->b->ini != NULL) == FXTRUE) {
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

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetVidClk(struct voodoo_init *u, void *sstbase, uint32_t vidClkFreq)
{
    (void)sstbase;
    struct voodoo_init_clock vidClkTiming;
    int helper = (vinit_getenv(u, ("SSTV2_DEBUGDAC"))) ? 1 : 0;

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

    if((u->b->ini != NULL) == FXTRUE) {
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
               if ((i > 0) && (&u->b[i] == u->b)) {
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
   for(k=0;!u->b->fault && ( k<(u->b->mode->refresh>>2)); k++) {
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

      if((vBeam > (u->b->mode->vback + 10)) &&
         (vBeam < (u->b->mode->vback +
                   u->b->mode->height - 10)) &&
         (hBeam > (u->b->mode->hback +
                   u->b->mode->hsync_on + 10)) &&
         (hBeam < (u->b->mode->hback +
                   u->b->mode->hsync_on +
                   u->b->mode->width - 10))) {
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

#undef COLOR24_6666TOCOLOR32
#undef COLOR32TOCOLOR24_6666
#undef SENSE0
#undef SENSE1
#undef SENSE2
#undef SST1_PCI_BUS_SNOOP0
#undef SST1_PCI_BUS_SNOOP1
#undef SST1_PCI_INIT_ENABLE
#undef SST1_PCI_SIPROCESS
#undef SST_AI88
#undef SST_TFORMAT_SHIFT
#undef SST_ALT_REGMAPPING
#undef SST_BUFFER_ALLOC
#undef SST_BUFFER_ALLOC_SHIFT
#undef SST_BUFFER_ALLOC_2C0Z
#undef SST_BUFFER_ALLOC_2C1Z
#undef SST_BUFFER_ALLOC_3C0Z
#undef SST_BUFFER_ALLOC_3C1Z
#undef SST_BUSY
#undef SST_CC_MONE
#undef SST_CC_MSELECT_SHIFT
#undef SST_CC_PASS
#undef SST_CHROMARANGE_BLOCK_OR
#undef SST_CHROMARANGE_BLUE_EX
#undef SST_CHROMARANGE_GREEN_EX
#undef SST_CHROMARANGE_RED_EX
#undef SST_CLUTDATA_BLUE_SHIFT
#undef SST_CLUTDATA_GREEN_SHIFT
#undef SST_CLUTDATA_INDEX_SHIFT
#undef SST_CLUTDATA_RED_SHIFT
#undef SST_CMDFIFO_ADDR
#undef SST_CMDFIFO_DISABLE_HOLES
#undef SST_CMDFIFO_END_SHIFT
#undef SST_CMDFIFO_PCI_TIMEOUT
#undef SST_CMDFIFO_PCI_TIMEOUT_SHIFT
#undef SST_CMDFIFO_RDFETCH_THRESH
#undef SST_CMDFIFO_RDFETCH_THRESH_SHIFT
#undef SST_CMDFIFO_REGS_SYNC_READS
#undef SST_CMDFIFO_REGS_SYNC_WRITES
#undef SST_DISEN_RD_AHEAD_WR_RD
#undef SST_DISPLAYED_BUFFER
#undef SST_DISPLAYED_BUFFER_SHIFT
#undef SST_DRAM_BANKING_CONFIG
#undef SST_DRAM_REFRESH_16MS
#undef SST_DRAM_REFRESH_CNTR_SHIFT
#undef SST_DRAM_REFRESH_CNTR
#undef SST_DRAWBUFFER_FRONT
#undef SST_DRAWBUFFER_SHIFT
#undef SST_ENCHROMAKEY
#undef SST_ENCHROMARANGE
#undef SST_ENDITHER
#undef SST_ENTEXTUREMAP
#undef SST_EN_CMDFIFO
#undef SST_EN_CMDFIFO_OFFSCREEN
#undef SST_EN_DRAM_BANKED
#undef SST_EN_DRAM_RD_AHEAD_FIFO
#undef SST_EN_DRAM_REFRESH
#undef SST_EN_ENDIAN_SWAPPING
#undef SST_EN_FAST_RAS_READ
#undef SST_EN_FAST_RD_AHEAD_WR
#undef SST_EN_LFB_MEMFIFO
#undef SST_EN_LFB_RDAHEAD
#undef SST_EN_TEX_MEMFIFO
#undef SST_EN_TEX_MEM_SECOND_RAS
#undef SST_EN_VGA_PASSTHRU
#undef SST_FBIINIT0_DEFAULT
#undef SST_FBIINIT1_DEFAULT
#undef SST_FBIINIT2_DEFAULT
#undef SST_FBIINIT3_DEFAULT
#undef SST_TEXMAP_DISABLE
#undef SST_FBIINIT4_DEFAULT
#undef SST_FBIINIT5_DEFAULT
#undef SST_HVRETRACE_SYNC_READS
#undef SST_GAMMA_CORRECT_16BPP_EN
#undef SST_GPIO_1_SEL
#undef SST_FBIINIT6_DEFAULT
#undef SST_FBIINIT7_DEFAULT
#undef SST_TEXMEMWR_BURST_EN
#undef SST_TMU_CHROMA_REG_WR_EN
#undef SST_FBI_BUSY
#undef SST_FBI_DACTYPE_ATT
#undef SST_FBI_DACTYPE_ICS
#undef SST_FBI_DACTYPE_PROXY
#undef SST_FBI_DACTYPE_TI
#undef SST_FBI_MEM_TYPE
#undef SST_FBI_MEM_TYPE_SHIFT
#undef SST_FIFOLEVEL
#undef SST_FT_CLK_DEL_ADJ
#undef SST_FT_CLK_DEL_ADJ_SHIFT
#undef SST_GPIO_3
#undef SST_GRX_RESET
#undef SST_INITWR_EN
#undef SST_LFB_565
#undef SST_LFB_FORMAT_SHIFT
#undef SST_LFB_ADDR
#undef SST_LFB_BIT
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
#undef SST_MEM_FIFO_ROW_BASE
#undef SST_MEM_FIFO_ROW_BASE_SHIFT
#undef SST_P8_ARGB6666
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
#undef SST_SIPROCESS_OSC_CNTR
#undef SST_SIPROCESS_OSC_CNTR_RESET_N
#undef SST_SIPROCESS_OSC_CNTR_RUN
#undef SST_SIPROCESS_OSC_NAND_SEL
#undef SST_SIPROCESS_OSC_NOR_SEL
#undef SST_SIPROCESS_PCI_CNTR
#undef SST_SIPROCESS_PCI_CNTR_SHIFT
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
#undef SST_TCA_ZERO
#undef SST_TCA_MZERO
#undef SST_TCA_REVERSE_BLEND
#undef SST_TC_PASS
#undef SST_TC_MONE
#undef SST_TC_MSELECT_SHIFT
#undef SST_TC_REPLACE
#undef SST_TC_ZERO_OTHER
#undef SST_TC_ADD_CLOCAL
#undef SST_TEX_RESET_FIFO
#undef SST_TEX_RESET_GRX
#undef SST_TEX_SEND_CONFIG_SEL_SHIFT
#undef SST_TEX_TF_CLK_DEL_ADJ
#undef SST_TEX_TF_CLK_DEL_ADJ_SHIFT
#undef SST_TF_FIFO_THRESH
#undef SST_TF_FIFO_THRESH_SHIFT
#undef SST_TMU_BUSY
#undef SST_TREX0INIT0_DEFAULT
#undef SST_TREXINIT0_DEFAULT
#undef SST_EN_TEX_MEM_REFRESH
#undef SST_TEX_MEM_REFRESH_SHIFT
#undef SST_TEX_MEM_PAGE_SIZE_9BITS
#undef SST_TEX_MEM_PAGE_SIZE_SHIFT
#undef SST_TEX_MEM_SECOND_RAS_BIT_BIT18
#undef SST_TEX_MEM_SECOND_RAS_BIT_SHIFT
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
#undef SST_TEX_TT_FIFO_SIL_SHIFT
#undef SST_TEX_RG_TTCII_INH
#undef SST_TEX_USE_RG_TTCII_INH
#undef SST_TEX_SEND_CONFIG
#undef SST_TEX_PALETTE_DEL_SHIFT
#undef SST_TREX1INIT0_DEFAULT
#undef SST_TREX1INIT1_DEFAULT
#undef SST_TREX2INIT0_DEFAULT
#undef SST_TREX2INIT1_DEFAULT
#undef SST_VIDEO_BLANK_EN
#undef SST_VIDEO_BUFFER_OFFSET
#undef SST_VIDEO_BUFFER_OFFSET_SHIFT
#undef SST_VIDEO_CLK_SLAVE_OE_EN
#undef SST_VIDEO_DATA_OE_EN
#undef SST_VIDEO_DCLK_OE_EN
#undef SST_VIDEO_HVSYNC_OE_EN
#undef SST_VIDEO_RESET
#undef SST_VIDEO_TILES_IN_X_LSB
#undef SST_VIDEO_TILES_IN_X_LSB_SHIFT
#undef SST_VIDEO_TILES_IN_X_MSB_SHIFT
#undef SST_VIDEO_TILES_IN_X_SHIFT
#undef SST_VIDEO_TILES_MASK
#undef SST_VID_CLK_2X_OUT_OE_EN
#undef SST_VRETRACE
#undef SST_XY_FRACBITS
#undef SST_XY_INTBITS
#undef SST_ZAWRMASK
#undef XY_ONE
#undef BIT
#undef FXBIT
#undef VINIT_OFFSET
#undef VINIT_TMU
