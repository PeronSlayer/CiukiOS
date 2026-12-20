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

/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):
 * complete original initialization bodies and register declarations;
 * checked owned accesses, explicit board state and bounded waits.
 * See ciuki/PATCHES.md; original vendored bytes are unchanged. */
#define BIT(n) (1u << (n))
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
#define SST1_PCI_INIT_ENABLE 0x40u
#define SST1_PCI_SIPROCESS 0x54u
#define SST_BUSY                BIT(9)
#define SST_CC_PASS       (SST_CC_MONE)
#define SST_CC_MONE              (0<<SST_CC_MSELECT_SHIFT)
#define SST_CC_MSELECT_SHIFT    10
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
#define SST_DISPLAYED_BUFFER    (0x3<<SST_DISPLAYED_BUFFER_SHIFT)
#define SST_DISPLAYED_BUFFER_SHIFT 10
#define SST_DRAM_BANKING_CONFIG         BIT(1)
#define SST_ENCHROMAKEY         BIT(1)
#define SST_ENCHROMARANGE        BIT(28)
#define SST_ENTEXTUREMAP        BIT(27)
#define SST_EN_CMDFIFO			BIT(8)
#define SST_EN_CMDFIFO_OFFSCREEN	BIT(9)
#define SST_EN_DRAM_BANKED              BIT(20)
#define SST_EN_LFB_MEMFIFO      BIT(11)
#define SST_EN_TEX_MEMFIFO      BIT(12)
#define SST_EN_VGA_PASSTHRU     BIT(0)
#define SST_FBI_BUSY            BIT(7)
#define SST_FIFOLEVEL           0x3F
#define SST_FT_CLK_DEL_ADJ                 (0xF<<SST_FT_CLK_DEL_ADJ_SHIFT)
#define SST_FT_CLK_DEL_ADJ_SHIFT           13
#define SST_GPIO_3                         (0x3<<11)
#define SST_GRX_RESET                      BIT(1)
#define SST_INITWR_EN                   BIT(0)
#define SST_MEM_FIFO_EN         BIT(13)
#define SST_MEM_FIFO_ROW_BASE              (0x3FF<<SST_MEM_FIFO_ROW_BASE_SHIFT)
#define SST_MEM_FIFO_ROW_BASE_SHIFT        8
#define SST_P8_ARGB6666          (6<<SST_TFORMAT_SHIFT)
#define SST_TFORMAT_SHIFT       8
#define SST_PCI_FIFOWR_EN               BIT(1)
#define SST_PCI_FIFO_RESET                 BIT(2)
#define SST_RGBSEL_TREXOUT       SST_RGBSEL_TMUOUT
#define SST_RGBSEL_TMUOUT        (1<<SST_RGBSELECT_SHIFT)
#define SST_RGBSELECT_SHIFT     0
#define SST_SIPROCESS_OSC_CNTR             0xFFFF
#define SST_SIPROCESS_OSC_CNTR_RESET_N     0
#define SST_SIPROCESS_OSC_CNTR_RUN         BIT(28)
#define SST_SIPROCESS_OSC_NAND_SEL         0
#define SST_SIPROCESS_OSC_NOR_SEL          BIT(29)
#define SST_SIPROCESS_PCI_CNTR             (0xFFF<<SST_SIPROCESS_PCI_CNTR_SHIFT)
#define SST_SIPROCESS_PCI_CNTR_SHIFT       16
#define SST_TCA_PASS      (SST_TCA_MONE)
#define SST_TCA_MONE             (0<<SST_TCA_MSELECT_SHIFT)
#define SST_TCA_MSELECT_SHIFT   23
#define SST_TCA_ZERO      (SST_TCA_MZERO)
#define SST_TCA_MZERO (SST_TCA_MONE | SST_TCA_REVERSE_BLEND)
#define SST_TCA_REVERSE_BLEND   BIT(26)
#define SST_TC_PASS       (SST_TC_MONE)
#define SST_TC_MONE              (0<<SST_TC_MSELECT_SHIFT)
#define SST_TC_MSELECT_SHIFT    14
#define SST_TC_REPLACE    (SST_TC_ZERO_OTHER | SST_TC_ADD_CLOCAL)
#define SST_TC_ZERO_OTHER       BIT(12)
#define SST_TC_ADD_CLOCAL       BIT(18)
#define SST_TEXMAP_DISABLE                 BIT(6)
#define SST_TEX_RESET_FIFO                 BIT(19)
#define SST_TEX_RESET_GRX                  BIT(20)
#define SST_TEX_TF_CLK_DEL_ADJ             (0xF<<SST_TEX_TF_CLK_DEL_ADJ_SHIFT)
#define SST_TEX_TF_CLK_DEL_ADJ_SHIFT       12
#define SST_TMU_BUSY            BIT(8)
#define SST_VIDEO_BLANK_EN              BIT(12)
#define SST_VIDEO_BUFFER_OFFSET         (0x1FF<<SST_VIDEO_BUFFER_OFFSET_SHIFT)
#define SST_VIDEO_BUFFER_OFFSET_SHIFT   11
#define SST_VIDEO_CLK_SLAVE_OE_EN          BIT(11)
#define SST_VIDEO_DATA_OE_EN            BIT(13)
#define SST_VIDEO_DCLK_OE_EN            BIT(16)
#define SST_VIDEO_HVSYNC_OE_EN          BIT(15)
#define SST_VIDEO_RESET                 BIT(8)
#define SST_VIDEO_TILES_IN_X_LSB           (1<<SST_VIDEO_TILES_IN_X_LSB_SHIFT)
#define SST_VIDEO_TILES_IN_X_LSB_SHIFT     30
#define SST_VIDEO_TILES_IN_X_MSB_SHIFT     24
#define SST_VIDEO_TILES_IN_X_SHIFT      4
#define SST_VIDEO_TILES_MASK               0x010000F0
#define SST_VID_CLK_2X_OUT_OE_EN           BIT(12)
#define SST_VRETRACE            BIT(6)
#define SST_XY_FRACBITS  4
#define SST_XY_INTBITS  12
static __attribute__((unused, noinline)) void vinit_cvg_sst1InitRenderingRegisters(struct voodoo_init *u, void *sstbase);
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
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoShutdown(struct voodoo_init *u, void *sstbase,
                                                 FxBool switchPassThruToVGA);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitSetClkDelays(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitMonitorDetect(struct voodoo_init *u, void *sstbase);
static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitGammaTable(struct voodoo_init *u, void *sstbase, FxU32 nentries, FxU32 *r, FxU32 *g, FxU32 *b);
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


    if(!sstbase)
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


    if(!sstbase)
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

    //if (sst1CurrentBoard->singleBrdSLISlave) {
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

  if(!sstbase)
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

    if(!sstbase)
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

    if(!sstbase)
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


   if(!sstbase)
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


   if(!sstbase)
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

    // sst1CurrentBoard must be set previously with a vinit_check(u, )
    // call...
    u->b->fbi_init6 =
      (u->b->fbi_init6 & ~SST_VIDEO_TILES_IN_X_LSB) |
      ((sstVideoRez->tilesInX & 0x1)<<SST_VIDEO_TILES_IN_X_LSB_SHIFT);
    vinit_write(u, sstbase, VINIT_OFFSET(fbiInit6), u->b->fbi_init6);
}

static __attribute__((unused, noinline)) FxBool vinit_cvg_sst1InitVideoShutdown(struct voodoo_init *u, void *sstbase,
                                                 FxBool switchPassThruToVGA)
{
    (void)sstbase;


   if(!sstbase)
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

   if(!sstbase)
       return(FXFALSE);

   if(vinit_check(u, sstbase) == FXFALSE)
       return(FXFALSE);

   /* check to see if we are a single board SLI slave, and if
    * so, then don't detect a monitor - jeske
    */
   //if (sst1CurrentBoard->singleBrdSLISlave) {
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

#undef COLOR24_6666TOCOLOR32
#undef COLOR32TOCOLOR24_6666
#undef SST1_PCI_INIT_ENABLE
#undef SST1_PCI_SIPROCESS
#undef SST_BUSY
#undef SST_CC_PASS
#undef SST_CC_MONE
#undef SST_CC_MSELECT_SHIFT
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
#undef SST_DISPLAYED_BUFFER
#undef SST_DISPLAYED_BUFFER_SHIFT
#undef SST_DRAM_BANKING_CONFIG
#undef SST_ENCHROMAKEY
#undef SST_ENCHROMARANGE
#undef SST_ENTEXTUREMAP
#undef SST_EN_CMDFIFO
#undef SST_EN_CMDFIFO_OFFSCREEN
#undef SST_EN_DRAM_BANKED
#undef SST_EN_LFB_MEMFIFO
#undef SST_EN_TEX_MEMFIFO
#undef SST_EN_VGA_PASSTHRU
#undef SST_FBI_BUSY
#undef SST_FIFOLEVEL
#undef SST_FT_CLK_DEL_ADJ
#undef SST_FT_CLK_DEL_ADJ_SHIFT
#undef SST_GPIO_3
#undef SST_GRX_RESET
#undef SST_INITWR_EN
#undef SST_MEM_FIFO_EN
#undef SST_MEM_FIFO_ROW_BASE
#undef SST_MEM_FIFO_ROW_BASE_SHIFT
#undef SST_P8_ARGB6666
#undef SST_TFORMAT_SHIFT
#undef SST_PCI_FIFOWR_EN
#undef SST_PCI_FIFO_RESET
#undef SST_RGBSEL_TREXOUT
#undef SST_RGBSEL_TMUOUT
#undef SST_RGBSELECT_SHIFT
#undef SST_SIPROCESS_OSC_CNTR
#undef SST_SIPROCESS_OSC_CNTR_RESET_N
#undef SST_SIPROCESS_OSC_CNTR_RUN
#undef SST_SIPROCESS_OSC_NAND_SEL
#undef SST_SIPROCESS_OSC_NOR_SEL
#undef SST_SIPROCESS_PCI_CNTR
#undef SST_SIPROCESS_PCI_CNTR_SHIFT
#undef SST_TCA_PASS
#undef SST_TCA_MONE
#undef SST_TCA_MSELECT_SHIFT
#undef SST_TCA_ZERO
#undef SST_TCA_MZERO
#undef SST_TCA_REVERSE_BLEND
#undef SST_TC_PASS
#undef SST_TC_MONE
#undef SST_TC_MSELECT_SHIFT
#undef SST_TC_REPLACE
#undef SST_TC_ZERO_OTHER
#undef SST_TC_ADD_CLOCAL
#undef SST_TEXMAP_DISABLE
#undef SST_TEX_RESET_FIFO
#undef SST_TEX_RESET_GRX
#undef SST_TEX_TF_CLK_DEL_ADJ
#undef SST_TEX_TF_CLK_DEL_ADJ_SHIFT
#undef SST_TMU_BUSY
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
#undef BIT
#undef VINIT_OFFSET
#undef VINIT_TMU
