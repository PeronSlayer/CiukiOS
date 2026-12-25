/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: register map of the 3dfx Voodoo Graphics (SST-1, 121a:0001)
 * and Voodoo2 (CVG, 121a:0002) 3D add-in boards, as the kernel owner and the
 * verifier use it. Facts only, no code. Sources (vendored, hashes in
 * third_party/glide3x/SHA256SUMS):
 *   glide3x/cvg/incsrc/cvgregs.h   SstRegs word layout (V2)
 *   glide3x/sst1/incsrc/sst.h      Sstregs word layout (V1, same indices up to
 *                                  fbiInit3/dacData, TMU block at 0xc0)
 *   glide3x/cvg/incsrc/cvgdefs.h   bit fields, SSTCP_* packets, address bits
 *   glide3x/cvg/init/sst1init.h    init defaults, fbiInit5-7/trexInit bits
 *   Linux v6.1 include/video/sstfb.h  PCI initEnable/VCLK, DAC registers
 * Register numbers are word indices (byte offset / 4) inside one chip's
 * 1 KiB register block; the chip field (byte offset bits 10-13, cvgdefs.h
 * SST_CHIP/SST_TMU) selects FBI (1), TMU0 (2), TMU1 (4), TMU2 (8) or all (0). */
#ifndef CIUKI_VOODOO_REGS_H
#define CIUKI_VOODOO_REGS_H

/* ---- PCI configuration (sstfb.h; cvgdefs.h SST Configuration Registers) */
#define VD_PCI_INIT_ENABLE   0x40u
#define VD_PCI_BUS_SNOOP0    0x44u
#define VD_PCI_BUS_SNOOP1    0x48u
#define VD_PCI_CFG_STATUS    0x4cu
#define VD_PCI_VCLK_ENABLE   0xc0u      /* write any value: video clock on */
#define VD_PCI_VCLK_DISABLE  0xe0u
#define VD_INITWR_EN         (1u << 0)  /* SST_INITWR_EN */
#define VD_PCI_FIFOWR_EN     (1u << 1)  /* SST_PCI_FIFOWR_EN */
#define VD_FBIINIT23_REMAP   (1u << 2)  /* fbiInit2/3 read the DAC / video checksum */
#define VD_SCANLINE_SLI_SLV  (1u << 11)
/* The kernel owner writes initEnable only with these bits (the values the
 * upstream sequences use); snoop, SLI and interrupt bits stay clear. */
#define VD_INIT_ENABLE_OWNED (VD_INITWR_EN | VD_PCI_FIFOWR_EN | VD_FBIINIT23_REMAP)

/* ---- BAR0 address space (cvgdefs.h SST_*_BIT, sst1init.h SST_CMDFIFO_ADDR) */
#define VD_BAR_BYTES         0x1000000u /* 16 MiB decode, pciUnmapPhysical size */
#define VD_CMDFIFO_ADDR      0x200000u  /* V2: CPU window onto the memory command FIFO */
#define VD_LFB_ADDR          0x400000u
#define VD_TEX_ADDR          0x800000u
#define VD_ALTMAP_BIT        0x200000u  /* SST_ALTMAP_BIT (register space only) */
#define VD_BYTESWAP_BIT      0x100000u
#define VD_CHIP_SHIFT        10u
#define VD_CHIP_FBI          1u
#define VD_CHIP_TMU0         2u
#define VD_CHIP_TMU1         4u
#define VD_CHIP_TMU2         8u
#define VD_REG(chip, index)  (((uint32_t)(chip) << VD_CHIP_SHIFT) | ((uint32_t)(index) << 2))
#define VD_LFB_STRIDE        2048u      /* 1024 pixels of 16 bits (sstfb line_length) */

/* ---- 3D register word indices (cvgregs.h; V1 identical where present) */
enum {
    VR_STATUS = 0x00, VR_INTRCTRL = 0x01,
    VR_VAX = 0x02, VR_VAY, VR_VBX, VR_VBY, VR_VCX, VR_VCY,
    VR_R = 0x08, VR_G, VR_B, VR_Z, VR_A, VR_S, VR_T, VR_W,
    VR_DRDX = 0x10, VR_DSDX = 0x15, VR_DTDX = 0x16, VR_DWDX = 0x17,
    VR_DRDY = 0x18, VR_DSDY = 0x1d, VR_DTDY = 0x1e, VR_DWDY = 0x1f,
    VR_TRIANGLECMD = 0x20, VR_RESERVEDA = 0x21,
    VR_FVAX = 0x22, VR_FTRIANGLECMD = 0x40,
    VR_FBZCOLORPATH = 0x41, VR_FOGMODE = 0x42, VR_ALPHAMODE = 0x43, VR_FBZMODE = 0x44,
    VR_LFBMODE = 0x45, VR_CLIPLEFTRIGHT = 0x46, VR_CLIPBOTTOMTOP = 0x47,
    VR_NOPCMD = 0x48, VR_FASTFILLCMD = 0x49, VR_SWAPBUFFERCMD = 0x4a,
    VR_FOGCOLOR = 0x4b, VR_ZACOLOR = 0x4c, VR_CHROMAKEY = 0x4d, VR_CHROMARANGE = 0x4e,
    VR_RESERVEDB = 0x4f, VR_STIPPLE = 0x50, VR_C0 = 0x51, VR_C1 = 0x52,
    VR_STATS = 0x53,                         /* 5 read-only counters */
    VR_FOGTABLE = 0x58,                      /* 32 words */
    VR_CMDFIFOBASE = 0x78, VR_CMDFIFOBUMP, VR_CMDFIFORDPTR, VR_CMDFIFOAMIN, VR_CMDFIFOAMAX,
    VR_CMDFIFODEPTH, VR_CMDFIFOHOLES, VR_RESERVEDC,
    VR_FBIINIT4 = 0x80, VR_VRETRACE, VR_BACKPORCH, VR_VIDEODIMENSIONS,
    VR_FBIINIT0 = 0x84, VR_FBIINIT1, VR_FBIINIT2, VR_FBIINIT3,
    VR_HSYNC = 0x88, VR_VSYNC, VR_CLUTDATA, VR_DACDATA, VR_VIDEOFILTER, VR_HBORDER, VR_VBORDER,
    VR_BORDERCOLOR,
    VR_HVRETRACE = 0x90, VR_FBIINIT5, VR_FBIINIT6, VR_FBIINIT7,
    VR_SWAPHISTORY = 0x96, VR_TRIANGLESOUT = 0x97,
    VR_SSETUPMODE = 0x98,                    /* .. sTow1 = 0xa7 */
    VR_SDRAWTRICMD = 0xa8, VR_SBEGINTRICMD = 0xa9,
    VR_BLTSRCBASE = 0xb0, VR_BLTDSTBASE, VR_BLTXYSTRIDES, VR_BLTSRCCHROMA, VR_BLTDSTCHROMA,
    VR_BLTCLIPX, VR_BLTCLIPY, VR_RESERVEDF,
    VR_BLTSRCXY = 0xb8, VR_BLTDSTXY, VR_BLTSIZE, VR_BLTROP, VR_BLTCOLOR, VR_RESERVEDG,
    VR_BLTCOMMAND = 0xbe, VR_BLTDATA = 0xbf,
    VR_TEXTUREMODE = 0xc0, VR_TLOD, VR_TDETAIL, VR_TEXBASEADDR, VR_TEXBASEADDR1, VR_TEXBASEADDR2,
    VR_TEXBASEADDR38, VR_TREXINIT0 = 0xc7, VR_TREXINIT1 = 0xc8,
    VR_NCCTABLE0 = 0xc9, VR_NCCTABLE1 = 0xd5, VR_TCHROMAKEY = 0xe1, VR_TCHROMARANGE = 0xe2,
};

/* ---- status (cvgdefs.h SST status bits; V1 uses bits 0-9 the same way) */
#define VD_FIFOLEVEL         0x3fu      /* free PCI FIFO entries */
#define VD_VRETRACE          (1u << 6)
#define VD_FBI_BUSY          (1u << 7)
#define VD_TMU_BUSY          (1u << 8)
#define VD_BUSY              (1u << 9)
#define VD_SWAPPENDING(s)    (((s) >> 28) & 7u)
#define VD_DISPLAYED(s)      (((s) >> 10) & 3u)

/* ---- fbiInit0..7 (cvgdefs.h, sst1init.h) */
#define VD_EN_VGA_PASSTHRU   (1u << 0)
#define VD_GRX_RESET         (1u << 1)
#define VD_PCI_FIFO_RESET    (1u << 2)
#define VD_EN_ENDIAN_SWAP    (1u << 3)
#define VD_PCI_FIFO_LWM_SHIFT 6u
#define VD_PCI_FIFO_LWM      (0x1fu << 6)
#define VD_EN_LFB_MEMFIFO    (1u << 11)
#define VD_EN_TEX_MEMFIFO    (1u << 12)
#define VD_MEM_FIFO_EN       (1u << 13)
#define VD_MEM_FIFO_HWM_SHIFT 14u
#define VD_MEM_FIFO_HWM      (0x7ffu << 14)
#define VD_MEM_FIFO_BURST_HWM_SHIFT 25u
#define VD_MEM_FIFO_BURST_HWM (0x3fu << 25)
#define VD_FBIINIT0_DEFAULT_V1 0x00000410u
#define VD_FBIINIT0_DEFAULT_V2 (0x00000410u | VD_EN_TEX_MEMFIFO | VD_EN_LFB_MEMFIFO)

#define VD_PCI_WRWS_1        (1u << 1)
#define VD_LFB_READ_EN       (1u << 3)
#define VD_TILES_IN_X_SHIFT  4u
#define VD_VIDEO_RESET       (1u << 8)
#define VD_VIDEO_BLANK_EN    (1u << 12)
#define VD_VIDEO_DATA_OE_EN  (1u << 13)
#define VD_VIDEO_BLANK_OE_EN (1u << 14)
#define VD_VIDEO_HVSYNC_OE_EN (1u << 15)
#define VD_VIDEO_DCLK_OE_EN  (1u << 16)
#define VD_VIDEO_VCLK_SEL_SHIFT 20u
#define VD_VIDEO_VCLK_SEL    (3u << 20)
#define VD_VIDEO_24BPP_EN    (1u << 22)
#define VD_TILES_IN_X_MSB_SHIFT 24u
#define VD_VIDEO_FILTER_EN   (1u << 25)
#define VD_VCLK_2X_OUT_DEL_SHIFT 27u
#define VD_VCLK_DEL_SHIFT    29u
#define VD_VIDEO_MASK_V2     0x7e7ffe00u    /* cvgdefs.h SST_VIDEO_MASK */
#define VD_VIDEO_MASK_V1     0x7e7ffe00u    /* sst.h SST_VIDEO_MASK (same value as V2) */
#define VD_TILES_MASK_V2     0x010000f0u    /* sst1init.h SST_VIDEO_TILES_MASK */
#define VD_TILES_MASK_V1     0x000000f0u
#define VD_FBIINIT1_DEFAULT  0x00201102u

#define VD_DRAM_BANKING_CONFIG (1u << 1)
#define VD_EN_TRIPLE_BUFFERING (1u << 4) /* SST-1: the auxiliary slot becomes color 2 */
#define VD_EN_FAST_RAS_READ  (1u << 5)
#define VD_EN_FAST_RD_AHEAD_WR (1u << 7)
#define VD_SWAP_ALGORITHM    (3u << 9)
#define VD_VIDEO_BUFFER_OFFSET_SHIFT 11u
#define VD_VIDEO_BUFFER_OFFSET (0x1ffu << 11)
#define VD_EN_DRAM_BANKED    (1u << 20)
#define VD_EN_DRAM_RD_AHEAD_FIFO (1u << 21)
#define VD_EN_DRAM_REFRESH   (1u << 22)
#define VD_DRAM_REFRESH_CNTR (0x1ffu << 23)
#define VD_DRAM_REFRESH_16MS (0x30u << 23)
#define VD_FBIINIT2_DEFAULT  0x80000040u

#define VD_ALT_REGMAPPING    (1u << 0)
#define VD_VIDEO_FIFO_THRESH_SHIFT 1u
#define VD_VIDEO_FIFO_THRESH (0x1fu << 1)
#define VD_TEXMAP_DISABLE    (1u << 6)
#define VD_FBI_MEM_TYPE_SHIFT 8u
#define VD_FT_CLK_DEL_SHIFT  13u
#define VD_FT_CLK_DEL        (0xfu << 13)
#define VD_TF_FIFO_THRESH_SHIFT 17u
#define VD_TF_FIFO_THRESH    (0x1fu << 17)
#define VD_YORIGIN_SHIFT     22u
#define VD_YORIGIN           (0x3ffu << 22)
#define VD_FBIINIT3_DEFAULT_V1 0x001e4000u
#define VD_FBIINIT3_DEFAULT_V2 (0x001e4000u | VD_TEXMAP_DISABLE)

#define VD_FBIINIT4_DEFAULT  0x00000001u
#define VD_PCI_RDWS_2        (1u << 0)
#define VD_EN_LFB_RDAHEAD    (1u << 1)
#define VD_MEM_FIFO_LWM_SHIFT 2u
#define VD_MEM_FIFO_LWM      (0x3fu << 2)
#define VD_MEM_FIFO_ROW_BASE_SHIFT 8u
#define VD_MEM_FIFO_ROW_BASE (0x3ffu << 8)
#define VD_MEM_FIFO_ROW_ROLL_SHIFT 18u
#define VD_MEM_FIFO_ROW_ROLL (0x3ffu << 18)

#define VD_BUFFER_ALLOC      (3u << 9)      /* fbiInit5 */
#define VD_BUFFER_ALLOC_2C1Z (0u << 9)
#define VD_BUFFER_ALLOC_3C0Z (1u << 9)
#define VD_BUFFER_ALLOC_3C1Z (2u << 9)
#define VD_VIDEO_CLK_SLAVE_OE_EN (1u << 11)
#define VD_VID_CLK_2X_OUT_OE_EN (1u << 12)
#define VD_VID_CLK_DAC_DATA16_SEL (1u << 13)
#define VD_FBIINIT5_DEFAULT  ((1u << 15) | (1u << 22) | (1u << 27))
#define VD_TILES_IN_X_LSB_SHIFT 30u         /* fbiInit6 */
#define VD_TILES_IN_X_LSB    (1u << 30)
#define VD_FBIINIT6_DEFAULT  0u
#define VD_EN_CMDFIFO        (1u << 8)      /* fbiInit7 */
#define VD_EN_CMDFIFO_OFFSCREEN (1u << 9)
#define VD_CMDFIFO_DISABLE_HOLES (1u << 10)
#define VD_CMDFIFO_RDFETCH_THRESH_SHIFT 11u
#define VD_CMDFIFO_RDFETCH_THRESH (0x1fu << 11)
#define VD_CMDFIFO_SYNC_WRITES (1u << 16)
#define VD_CMDFIFO_SYNC_READS (1u << 17)
#define VD_CMDFIFO_PCI_TIMEOUT_SHIFT 20u
#define VD_CMDFIFO_PCI_TIMEOUT (0x7fu << 20)
#define VD_FBIINIT7_DEFAULT  ((1u << 27) | (1u << 19))
#define VD_CMDFIFO_END_SHIFT 16u            /* cmdFifoBase */

/* ---- trexInit0/1 (sst1init.h) */
#define VD_TREXINIT0_DEFAULT (1u | (0x020u << 1) | (1u << 10) | (1u << 12) | (1u << 14))
#define VD_EN_TEX_MEM_SECOND_RAS (1u << 14)
#define VD_TREXINIT1_DEFAULT ((0x8u << 2) | (0x8u << 7) | (0xfu << 12))
#define VD_TEX_TF_CLK_DEL_SHIFT 12u
#define VD_TEX_TF_CLK_DEL    (0xfu << 12)
#define VD_TEX_SEND_CONFIG   (1u << 18)
#define VD_TEX_RESET_FIFO    (1u << 19)
#define VD_TEX_RESET_GRX     (1u << 20)
#define VD_TEX_SEND_CONFIG_SEL_SHIFT 23u

/* ---- rendering bits the owner's own sequences use (cvgdefs.h) */
#define VD_ENRECTCLIP        (1u << 0)
#define VD_ENDITHER          (1u << 8)
#define VD_RGBWRMASK         (1u << 9)
#define VD_ZAWRMASK          (1u << 10)
#define VD_DRAWBUFFER_SHIFT  14u
#define VD_DRAWBUFFER        (3u << 14)
#define VD_RGBSEL_TMUOUT     1u
#define VD_RGBSEL_C1         2u
#define VD_ENTEXTUREMAP      (1u << 27)
#define VD_TFORMAT_RGB565    (10u << 8)
#define VD_TFORMAT_AI88      (13u << 8)
#define VD_TC_REPLACE        0x00041000u
#define VD_TCA_REPLACE       0x08200000u
#define VD_LFB_FORMAT        0xfu
#define VD_LFB_565           0u
#define VD_LFB_ZZ            15u
#define VD_LFB_WRITEBUF_SHIFT 4u
#define VD_LFB_READBUF_SHIFT 6u
#define VD_LFB_ENPIXPIPE     (1u << 8)
#define VD_LFB_YORIGIN       (1u << 13)
#define VD_XY_FRACBITS       4u
#define VD_ST_FRACBITS       18u
#define SSTG_GO              (1u << 31)     /* bltCommand launch */
#define SSTG_FRECTFILL       3u
#define SSTG_EN_CLIP         (1u << 16)

/* ---- DAC (dacData; sstfb.h DACREG_*) */
#define VD_DAC_READ_CMD      (1u << 11)
#define VD_DACREG_WMA        0u
#define VD_DACREG_RMR        2u
#define VD_DACREG_ICS_PLLWMA 4u
#define VD_DACREG_ICS_PLLDATA 5u
#define VD_DACREG_ICS_CMD    6u
#define VD_DACREG_ICS_PLLRMA 7u
#define VD_DACREG_ADDR_I     VD_DACREG_WMA
#define VD_DACREG_DATA_I     VD_DACREG_RMR
#define VD_DACREG_CR0_I      0x01u
#define VD_DACREG_CC_I       0x06u
#define VD_DACREG_AC0_I      0x48u
#define VD_DACREG_AC1_I      0x49u
#define VD_DACREG_BD0_I      0x6cu
#define VD_DACREG_BD1_I      0x6du
#define VD_CR0_EN_INDEXED    (1u << 0)
#define VD_CR0_8BIT          (1u << 1)
#define VD_CR0_PWDOWN        (1u << 3)
#define VD_CR0_16BPP         0x30u
#define VD_CR0_24BPP         0x50u
#define VD_CC_CLKA           (1u << 7)
#define VD_CC_CLKA_C         (2u << 4)
#define VD_CC_CLKB           (1u << 3)
#define VD_CC_CLKB_D         3u
#define VD_MIR_TI            0x97u
#define VD_DIR_TI            0x09u
#define VD_MIR_ATT           0x84u
#define VD_DIR_ATT           0x09u
#define VD_ICS_CMD_16BPP     0x50u
#define VD_ICS_CMD_24BPP     0x70u
#define VD_ICS_PLL_CLK0_1_INI 0x55u
#define VD_ICS_PLL_CLK0_7_INI 0x71u
#define VD_ICS_PLL_CLK1_B_INI 0x79u
#define VD_ICS_PLL_CTRL      0x0eu
#define VD_ICS_CLK0          (1u << 5)
#define VD_DAC_FREF_KHZ      14318u
#define VD_VCO_MAX_KHZ       260000u

/* ---- round 2: Glide's own DAC programming (cvg init/sst1init.h:442-523,
 * incsrc/cvgdefs.h:778-782; the Voodoo Graphics sst1/init/sst1init.h has
 * the same values) */
#define VD_DACDATA_RD        (1u << 11)     /* SST_DACDATA_RD; SST_DACDATA_WR is 0 */
#define VD_DACREG_INDEX_MIR  0x02u
#define VD_DACREG_INDEX_DIR  0x03u
#define VD_DACREG_INDEX_AD0  0x4cu          /* video clock: A set, register D */
#define VD_DACREG_INDEX_AD1  0x4du
#define VD_DACREG_INDEX_AD2  0x4eu
#define VD_DACREG_INDEX_BD2  0x6eu          /* graphics clock: B set, register D */
#define VD_DACREG_CC_BCLK_SEL_SHIFT 0u
#define VD_DACREG_CC_BCLK_SELECT_BD (1u << 3)
#define VD_DACREG_CC_ACLK_SEL_SHIFT 4u
#define VD_DACREG_CC_ACLK_SELECT_AD (1u << 7)
#define VD_DACREG_CLKREG_PSHIFT 6u          /* M shift 0, N shift 0 (register 1) */
#define VD_DACREG_CLKREG_LSHIFT 4u          /* register 2: loop filter L, IB shift 0 */
#define VD_DACREG_CR0_COLOR_MODE 0xf0u
#define VD_ICS_PLLADDR_VCLK0 0x0u
#define VD_ICS_PLLADDR_VCLK1 0x1u
#define VD_ICS_PLLADDR_VCLK7 0x7u
#define VD_ICS_PLLADDR_GCLK0 0xau
#define VD_ICS_PLLADDR_GCLK1 0xbu
#define VD_ICS_PLLCTRL_CLK1SEL (1u << 4)
#define VD_ICS_PLLCTRL_CLK0SEL (1u << 5)
#define VD_ICS_PLLCTRL_CLK0FREQ 0x7u
/* Silicon process counter, PCI configuration 54h (cvg sst1init.h:189-196,
 * :777 SST1_PCI_SIPROCESS; Voodoo2 only). */
#define VD_PCI_SIPROCESS     0x54u
#define VD_SIPROCESS_OSC_CNTR 0xffffu
#define VD_SIPROCESS_PCI_CNTR_SHIFT 16u
#define VD_SIPROCESS_PCI_CNTR (0xfffu << 16)
#define VD_SIPROCESS_OSC_CNTR_RUN (1u << 28)
#define VD_SIPROCESS_OSC_NOR_SEL (1u << 29)
#define VD_SIPROCESS_PCI_LOAD 0xfffu        /* sst1InitMeasureSiProcess pciCntrLoad default */
/* Monitor sense and clock-delay measurement (cvg sst1init.h:295,
 * cvgdefs.h:326-633, cvgregs.h:121-127 stats) */
#define VD_GPIO_3            (0x3u << 11)   /* fbiInit6: the DAC's monitor sense input */
#define VD_STAT_CHROMA_FAIL  (VR_STATS + 1u) /* stats.fbiChromaFail */
#define VD_ENCHROMAKEY       (1u << 1)      /* fbzMode */
#define VD_ENCHROMARANGE     (1u << 28)
#define VD_CHROMARANGE_RGB_EX (7u << 24)    /* BLUE_EX | GREEN_EX | RED_EX */
#define VD_CHROMARANGE_BLOCK_OR (1u << 27)
#define VD_TFORMAT_P8_6666   (6u << 8)      /* SST_P8_ARGB6666 */
#define VD_TCA_ZERO          (1u << 26)     /* SST_TCA_MZERO */
#define VD_XY_INTBITS        12u            /* SST_XY_INTBITS (colour iterators 12.12) */
#define VD_FT_CLK_DEL_DEFAULT 0x4u          /* sst1InitVideoBuffers "basic values" (video.c:513-518) */
#define VD_TF_CLK_DEL_DEFAULT 0x6u

/* ---- command FIFO packets (cvgdefs.h SSTCP_*) */
#define VD_PKT(h)            ((h) & 7u)
#define VD_PKT0_FUNC(h)      (((h) >> 3) & 7u)
#define VD_PKT0_NOP          0u
#define VD_PKT0_JMP_LOCAL    3u
#define VD_PKT0_ADDR(h)      (((h) >> 6) & 0x7fffffu)
#define VD_PKT_REG(h)        (((h) >> 3) & 0xffu)   /* register number, bits 3-10 */
#define VD_PKT_CHIP(h)       (((h) >> 11) & 0xfu)   /* chip field, bits 11-14 */
#define VD_PKT1_INC          (1u << 15)
#define VD_PKT1_NWORDS(h)    ((h) >> 16)
#define VD_PKT3_CMD(h)       (((h) >> 3) & 7u)
#define VD_PKT3_NVERTEX(h)   (((h) >> 6) & 0xfu)
#define VD_PKT3_PMASK(h)     (((h) >> 10) & 0xfffu)
#define VD_PKT3_SMODE(h)     (((h) >> 22) & 0x3fu)
#define VD_PKT3_PACKED       (1u << 28)
#define VD_PKT4_MASK(h)      (((h) >> 15) & 0x3fffu)
#define VD_PKT5_NWORDS(h)    (((h) >> 3) & 0x7ffffu)
#define VD_PKT5_SPACE(h)     ((h) >> 30)
#define VD_PKT5_LFB          0u
#define VD_PKT5_YUV          1u
#define VD_PKT5_3DLFB        2u
#define VD_PKT5_TEXPORT      3u
#define VD_PKT5_BASE         0x1ffffffu
#endif
