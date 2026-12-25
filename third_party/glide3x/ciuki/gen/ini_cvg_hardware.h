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


/* MODIFIED by CiukiOS on 2026-12-03, GLIDE license 3.2(d):
 * complete original DAC detect and INI clock/mode transactions;
 * explicit instance and checked owned register/config/idle access.
 * No original vendored byte is changed. See ciuki/PATCHES.md. */

/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):
 * complete original built-in indexed DAC/PLL/video-mode bodies;
 * instance-owned indexed state and checked integer clock inputs. */

#define BIT(n) (1u << (n))

#define SST1_PCI_INIT_ENABLE 0x40u
#define SST_DACDATA_ADDR_SHIFT          8
#define SST_DACDATA_DATA                (0xFF)
#define SST_DACDATA_RD                  BIT(11)
#define SST_DACDATA_WR                  0x0
#define SST_DACREG_CC_ACLK_SELECT_AD       BIT(7)
#define SST_DACREG_CC_ACLK_SEL_SHIFT       4
#define SST_DACREG_CC_BCLK_SELECT_BD       BIT(3)
#define SST_DACREG_CC_BCLK_SEL_SHIFT       0
#define SST_DACREG_CLKREG_IBSHIFT          0
#define SST_DACREG_CLKREG_LSHIFT           4
#define SST_DACREG_CLKREG_MSHIFT           0
#define SST_DACREG_CLKREG_NSHIFT           0
#define SST_DACREG_CLKREG_PSHIFT           6
#define SST_DACREG_CR0_8BITDAC             BIT(1)
#define SST_DACREG_CR0_COLOR_MODE_SHIFT    4
#define SST_DACREG_CR0_COLOR_MODE         (0xF<<SST_DACREG_CR0_COLOR_MODE_SHIFT)
#define SST_DACREG_CR0_COLOR_MODE_16BPP   (0x3<<SST_DACREG_CR0_COLOR_MODE_SHIFT)
#define SST_DACREG_CR0_COLOR_MODE_24BPP   (0x5<<SST_DACREG_CR0_COLOR_MODE_SHIFT)
#define SST_DACREG_CR0_INDEXED_ADDRESSING  BIT(0)
#define SST_DACREG_ICS_CMD                 0x6 /* ICS only */
#define SST_DACREG_ICS_COLORMODE_16BPP     0x50 /* ICS only */
#define SST_DACREG_ICS_COLORMODE_24BPP     0x70 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_CTRL        0xe /* ICS only */
#define SST_DACREG_ICS_PLLADDR_DATA        0x5 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_GCLK0       0xa /* ICS only */
#define SST_DACREG_ICS_PLLADDR_GCLK1       0xb /* ICS only */
#define SST_DACREG_ICS_PLLADDR_GCLK1_DEFAULT 0x79 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_RD          0x7 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_VCLK0       0x0 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_VCLK1       0x1 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_VCLK1_DEFAULT 0x55 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_VCLK7       0x7 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_VCLK7_DEFAULT 0x71 /* ICS only */
#define SST_DACREG_ICS_PLLADDR_WR          0x4 /* ICS only */
#define SST_DACREG_ICS_PLLCTRL_CLK0FREQ    0x7
#define SST_DACREG_ICS_PLLCTRL_CLK0SEL     BIT(5)
#define SST_DACREG_ICS_PLLCTRL_CLK1SEL     BIT(4)
#define SST_DACREG_WMA                     0x0
#define SST_DACREG_INDEXADDR               SST_DACREG_WMA
#define SST_DACREG_RMR                     0x2
#define SST_DACREG_INDEXDATA               SST_DACREG_RMR
#define SST_DACREG_INDEX_AD0               0x4c
#define SST_DACREG_INDEX_AD1               0x4d
#define SST_DACREG_INDEX_AD2               0x4e
#define SST_DACREG_INDEX_BD0               0x6c
#define SST_DACREG_INDEX_BD1               0x6d
#define SST_DACREG_INDEX_BD2               0x6e
#define SST_DACREG_INDEX_CC                0x6
#define SST_DACREG_INDEX_CR0               0x1
#define SST_DACREG_INDEX_DIR               0x3
#define SST_DACREG_INDEX_DIR_ATT_DEFAULT   0x9    /* AT&T */
#define SST_DACREG_INDEX_DIR_TI_DEFAULT    0x9    /* TI */
#define SST_DACREG_INDEX_MIR               0x2
#define SST_DACREG_INDEX_MIR_ATT_DEFAULT   0x84   /* AT&T */
#define SST_DACREG_INDEX_MIR_TI_DEFAULT    0x97   /* TI */
#define SST_EN_DRAM_REFRESH             BIT(22)
#define SST_FBIINIT23_REMAP             BIT(2)
#define SST_FBI_DACTYPE_ATT                0
#define SST_FBI_DACTYPE_ICS                1
#define SST_FBI_DACTYPE_TI                 2
#define SST_GRX_RESET                      BIT(1)
#define SST_INITWR_EN                   BIT(0)
#define SST_PCI_FIFOWR_EN               BIT(1)
#define SST_PCI_FIFO_RESET                 BIT(2)
#define SST_VIDEO_RESET                 BIT(8)
static FxU32 ini_cvg_sst1InitDacRd(struct cg_ini *c, void *sstbase, FxU32 addr);
static void ini_cvg_sst1InitDacWr(struct cg_ini *c, void *sstbase, FxU32 addr, FxU32 data);
static FxBool ini_cvg_sst1InitDacDetect(struct cg_ini *c, void *sstbase);
static FxBool ini_cvg_sst1InitDacDetectATT(struct cg_ini *c, void *sstbase);
static FxBool ini_cvg_sst1InitDacDetectTI(struct cg_ini *c, void *sstbase);
static FxBool ini_cvg_sst1InitDacDetectICS(struct cg_ini *c, void *sstbase);
static FxBool ini_cvg_sst1InitSetVidClkINI(struct cg_ini *c, void *sstbase, FxU32 width,
  FxU32 height, FxU32 refresh, FxU32 video16BPP);
static FxBool ini_cvg_sst1InitSetGrxClkINI(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstGrxClk);
static FxBool ini_cvg_sst1InitSetVidModeINI(struct cg_ini *c, void *sstbase, FxU32 video16BPP);
static FxBool ini_cvg_sst1InitDacIndexedEnable(struct cg_ini *c, void *sstbase,
  FxU32 Enable);
static FxBool ini_cvg_sst1InitSetVidClkATT(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstVidClk);
static FxBool ini_cvg_sst1InitSetVidClkICS(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstVidClk);
static FxBool ini_cvg_sst1InitSetGrxClkATT(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstGrxClk);
static FxBool ini_cvg_sst1InitSetGrxClkICS(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstGrxClk);
static FxBool ini_cvg_sst1InitSetVidModeATT(struct cg_ini *c, void *sstbase, FxU32 video16BPP);
static FxBool ini_cvg_sst1InitSetVidModeICS(struct cg_ini *c, void *sstbase, FxU32 video16BPP);
static FxU32 ini_cvg_sst1InitDacRd(struct cg_ini *c, void *sstbase, FxU32 addr)
{
    (void)sstbase;

    FxU32 retVal;
    FxBool firstPass = FXTRUE;
    int helper = 0;

    if(firstPass == FXTRUE) {
        firstPass = FXFALSE;
        helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;
    }

    ini_hw_write(c, 0x22cu, ((addr) << SST_DACDATA_ADDR_SHIFT) | SST_DACDATA_RD);
    ini_hw_idle(c);
    retVal = ini_hw_read(c, 0x218u) & SST_DACDATA_DATA;
    if(helper)
        INIT_PRINTF(("dacRd(0x%x,0x%x)\n", addr, retVal));

    return(retVal);
}

static void ini_cvg_sst1InitDacWr(struct cg_ini *c, void *sstbase, FxU32 addr, FxU32 data)
{
    (void)sstbase;

    FxBool firstPass = FXTRUE;
    int helper = 0;

    if(firstPass == FXTRUE) {
        firstPass = FXFALSE;
        helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;
    }

    ini_hw_write(c, 0x22cu,
        (data & SST_DACDATA_DATA) |
        ((addr) << SST_DACDATA_ADDR_SHIFT) |
        SST_DACDATA_WR);
    ini_hw_idle(c);

    if(helper)
        INIT_PRINTF(("dacWr(0x%x,0x%x)\n", addr, data));
}

static FxBool ini_cvg_sst1InitDacDetect(struct cg_ini *c, void *sstbase)
{
    (void)sstbase;
    FxU32 fbiInit1_save;
    FxU32 fbiInit2_save;

    FxBool retVal = FXFALSE;
    int helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;

    if(!c)
        return(FXFALSE);

    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetect(struct cg_ini *c, ): Entered...\n"));

    if ((!c->error) == FXFALSE)
        return (FXFALSE);

    /* check to see if we are a single board SLI slave, if
     * so we have no dac...
     */
    //if (sst1CurrentBoard->singleBrdSLISlave) {
    //    c->detected_type = SST_FBI_DACTYPE_PROXY;
    //    return FXTRUE;
    //}

    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, SST_INITWR_EN | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    if((c->dacStructBase != NULL) == FXTRUE) {
        retVal = sst1InitDacDetectINI(c, sstbase);
    } else {
        if((retVal = ini_cvg_sst1InitDacDetectICS(c, sstbase)) == FXTRUE)
            goto done;
        if((retVal = ini_cvg_sst1InitDacDetectATT(c, sstbase)) == FXTRUE)
            goto done;
        retVal = ini_cvg_sst1InitDacDetectTI(c, sstbase);
    }

done:
    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, SST_INITWR_EN | SST_PCI_FIFOWR_EN);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);
    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);
    return(retVal);
}

static FxBool ini_cvg_sst1InitDacDetectATT(struct cg_ini *c, void *sstbase)
{
    (void)sstbase;
    FxU32 n, j, dacmir, dacdir;
    int helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;

    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetectATT(struct cg_ini *c, ): Entered...\n"));

    /* Detect ATT */
    /* Sometimes the DACs seem to go into never-never land, so */
    /* try and initialize the DAC multiple times */
    n = 0;
    while(!c->error) {
        if(++n > 100)
            break;

        /* Must guarantee that no rendering is being performed */
        ini_hw_idle(c);

        /* Reset current state of DAC command register 0 (CR0) via the read */
        /* mask register (RMR) */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_WMA, 0x0); /* reset backdoor fsm */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* RMR must be read 5 times */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* Returns contents of CR0 */

        /* Enable indexed programming by setting CR0[0] = 1 */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_WMA, 0x0); /* reset backdoor fsm */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* RMR must be read 4 times */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_RMR,
            SST_DACREG_CR0_INDEXED_ADDRESSING | SST_DACREG_CR0_8BITDAC);

        /* NOW DAC IS IN INDEXED ADDRESS MODE... */

        /* Check the manufacturing ID */
        j = 0;
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_MIR);
        dacmir = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA);
        if(dacmir == SST_DACREG_INDEX_MIR_ATT_DEFAULT)
            j++;
        else
            continue;

        /* Check the device ID */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_DIR);
        dacdir = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA);
        if(dacmir == SST_DACREG_INDEX_MIR_ATT_DEFAULT &&
           dacdir == SST_DACREG_INDEX_DIR_ATT_DEFAULT)
            j++;
        else
            continue;
        if(j == 2) {
            /* Found ATT DAC... */
            c->detected_type = SST_FBI_DACTYPE_ATT;
            ini_hw_idle(c);
            /* Disable indexed-mode addressing */
            ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CR0);
            ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA,
                ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) &
                ~SST_DACREG_CR0_INDEXED_ADDRESSING);
           if(helper)
               INIT_PRINTF(("ini_cvg_sst1InitDacDetectATT(struct cg_ini *c, ): Exiting...\n"));
            return(FXTRUE);
        }
    }
    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetectATT(struct cg_ini *c, ): Exiting...\n"));
    return(FXFALSE);
}

static FxBool ini_cvg_sst1InitDacDetectTI(struct cg_ini *c, void *sstbase)
{
    (void)sstbase;
    FxU32 n, j, dacmir, dacdir;
    int helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;

    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetectTI(struct cg_ini *c, ): Entered...\n"));

    /* Detect TI */
    /* Sometimes the DACs seem to go into never-never land, so */
    /* try and initialize the DAC multiple times */
    n = 0;
    while(!c->error) {
        if(++n > 100)
            break;

        /* Must guarantee that no rendering is being performed */
        ini_hw_idle(c);

        /* Reset current state of DAC command register 0 (CR0) via the read */
        /* mask register (RMR) */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_WMA, 0x0); /* reset backdoor fsm */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* RMR must be read 5 times */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* Returns contents of CR0 */

        /* Enable indexed programming by setting CR0[0] = 1 */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_WMA, 0x0); /* reset backdoor fsm */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* RMR must be read 4 times */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_RMR,
            SST_DACREG_CR0_INDEXED_ADDRESSING | SST_DACREG_CR0_8BITDAC);

        /* NOW DAC IS IN INDEXED ADDRESS MODE... */

        /* Check the manufacturing ID */
        j = 0;
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_MIR);
        dacmir = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA);
        if(dacmir == SST_DACREG_INDEX_MIR_TI_DEFAULT)
            j++;
        else
            continue;

        /* Check the device ID */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_DIR);
        dacdir = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA);
        if(dacmir == SST_DACREG_INDEX_MIR_TI_DEFAULT &&
           dacdir == SST_DACREG_INDEX_DIR_TI_DEFAULT)
            j++;
        else
            continue;
        if(j == 2) {
            /* Found TI DAC... */
            c->detected_type = SST_FBI_DACTYPE_TI;
            ini_hw_idle(c);
            /* Disable indexed-mode addressing */
            ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CR0);
            ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA,
                ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) &
                ~SST_DACREG_CR0_INDEXED_ADDRESSING);
            if(helper)
                INIT_PRINTF(("ini_cvg_sst1InitDacDetectTI(struct cg_ini *c, ): Exiting...\n"));
            return(FXTRUE);
        }
    }
    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetectTI(struct cg_ini *c, ): Exiting...\n"));
    return(FXFALSE);
}

static FxBool ini_cvg_sst1InitDacDetectICS(struct cg_ini *c, void *sstbase)
{
    (void)sstbase;
    FxU32 n;
    int helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;

    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetectICS(struct cg_ini *c, ): Entered...\n"));

    /* Detect ICS... */
    /* Sometimes the DACs seem to go into never-never land, so */
    /* try and initialize the DAC multiple times */
    n = 0;
    while(!c->error) {
        FxU32 gclk1, vclk1, vclk7;

        if(++n > 100)
            break;
        /* Must guarantee that no rendering is being performed */
        ini_hw_idle(c);

        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_RD,
            SST_DACREG_ICS_PLLADDR_GCLK1);
        gclk1 = ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);
        ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_RD,
            SST_DACREG_ICS_PLLADDR_VCLK1);
        vclk1 = ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);
        ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_RD,
            SST_DACREG_ICS_PLLADDR_VCLK7);
        vclk7 = ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);
        ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);
        if((gclk1 == SST_DACREG_ICS_PLLADDR_GCLK1_DEFAULT) &&
           (vclk1 == SST_DACREG_ICS_PLLADDR_VCLK1_DEFAULT) &&
           (vclk7 == SST_DACREG_ICS_PLLADDR_VCLK7_DEFAULT)) {
            /* found ICS DAC... */
            c->detected_type = SST_FBI_DACTYPE_ICS;
            if(helper)
                INIT_PRINTF(("ini_cvg_sst1InitDacDetectICS(struct cg_ini *c, ): Exiting...\n"));
            return(FXTRUE);
        }
    }


    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitDacDetectICS(struct cg_ini *c, ): Exiting...\n"));
    return(FXFALSE);
}

static FxBool ini_cvg_sst1InitSetVidClkINI(struct cg_ini *c, void *sstbase, FxU32 width,
  FxU32 height, FxU32 refresh, FxU32 video16BPP)
{
    (void)sstbase;
    FxU32 fbiInit1_save, fbiInit2_save, cfgInitEnable;
    sst1InitDacSetVideoStruct *setVideo;

    int helper = (GETENV(("SSTV2_DEBUGDAC"))) ? 1 : 0;
    FxBool retVal = FXFALSE;

    if(helper)
        INIT_PRINTF(("ini_cvg_sst1InitSetVidClkINI(struct cg_ini *c, ): Entered...\n"));

    if(c->iniDac == (sst1InitDacStruct *) NULL)
        return(FXFALSE);

    if((!c->error) == FXFALSE)
        return(FXFALSE);

    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    setVideo = c->iniDac->setVideo;
    while(setVideo && !c->error) {
        if((setVideo->width == width) && (setVideo->height == height) &&
           (setVideo->refresh == refresh) &&
           (setVideo->video16BPP == video16BPP)) {
            if((retVal = sst1InitExecuteDacRdWr(c, sstbase,
              setVideo->setVideoRdWr)) == FXTRUE) {
                retVal = FXTRUE;
                break;
            }
        }
        setVideo = setVideo->nextSetVideo;
    }

    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);
    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);

    return(retVal);
}

static FxBool ini_cvg_sst1InitSetGrxClkINI(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstGrxClk)
{
    (void)sstbase;
    FxU32 n, fbiInit1_save, fbiInit2_save, cfgInitEnable;
    sst1InitDacSetMemClkStruct *setMemClk;
    FxBool retVal = FXFALSE;


    if(c->iniDac == (sst1InitDacStruct *) NULL)
        return(FXFALSE);

    /* Reset graphics unit before we change grx clk */
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) |
      (SST_GRX_RESET | SST_PCI_FIFO_RESET));
    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    setMemClk = c->iniDac->setMemClk;
    while(setMemClk && !c->error) {
        if(setMemClk->frequency == (FxU32) sstGrxClk->freq) {
            if((retVal = sst1InitExecuteDacRdWr(c, sstbase,
              setMemClk->setMemClkRdWr)) == FXTRUE) {
                retVal = FXTRUE;
                break;
            }
        }
        setMemClk = setMemClk->nextSetMemClk;
    }
    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);

    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);

    /* Wait for graphics clock to stabilize */
    if(retVal == FXTRUE) {
        for(n=0; n<200000 && !c->error; n++)
            ini_hw_read(c, 0);
    }

    /* Unreset PCI FIFO and graphic subsystem */
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) & ~SST_PCI_FIFO_RESET);
    ini_hw_idle(c);
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) & ~SST_GRX_RESET);
    ini_hw_idle(c);

    return(retVal);
}

static FxBool ini_cvg_sst1InitSetVidModeINI(struct cg_ini *c, void *sstbase, FxU32 video16BPP)
{
    (void)sstbase;
    FxU32 fbiInit1_save, fbiInit2_save, cfgInitEnable;
    sst1InitDacSetVideoModeStruct *setVideoMode;
    FxBool retVal = FXFALSE;


    if(c->iniDac == (sst1InitDacStruct *) NULL)
        return(FXFALSE);

    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    setVideoMode = c->iniDac->setVideoMode;
    while(setVideoMode && !c->error) {
        if(setVideoMode->video16BPP == video16BPP) {
            if((retVal = sst1InitExecuteDacRdWr(c, sstbase,
              setVideoMode->setVideoModeRdWr)) == FXTRUE) {
                retVal = FXTRUE;
                break;
            }
        }
        setVideoMode = setVideoMode->nextSetVideoMode;
    }
    ini_hw_idle(c);

    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);
    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);

    return(retVal);
}

static FxBool ini_cvg_sst1InitDacIndexedEnable(struct cg_ini *c, void *sstbase,
  FxU32 Enable)
{
    (void)sstbase;
    FxU32 n, j, dacmir, dacdir, cr0_save;


    if(!c)
        return(FXFALSE);

    ini_hw_idle(c);
    if(!Enable) {
        /* Disable indexed-mode addressing */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CR0);
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA,
            ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) &
             ~SST_DACREG_CR0_INDEXED_ADDRESSING);

        /* Disable fbiinit23 address remapping */
        ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, c->indexed_cfgInitEnable);

        /* Restore init register states */
        ini_hw_idle(c);

            ini_hw_write(c, 0x214u, c->indexed_fbiInit1_save);

            ini_hw_write(c, 0x218u, c->indexed_fbiInit2_save);
        ini_hw_idle(c);
        return(FXTRUE);
    }

    /* Save init register states before overwriting them */
    c->indexed_fbiInit1_save = ini_hw_read(c, 0x214u);
    c->indexed_fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    c->indexed_cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, c->indexed_cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    /* Sometimes the DACs seem to go into never-never land, so */
    /* try and initialize the DAC multiple times */
    n = 0;
    while(!c->error) {
        if(++n > 100) {
            INIT_PRINTF(("ini_cvg_sst1InitDacIndexedEnable(struct cg_ini *c, ) ERROR: Could not Initialize DAC\n"));
            return(FXFALSE);
        }

        /* Must guarantee that no rendering is being performed */
        ini_hw_idle(c);

        /* Reset current state of DAC command register 0 (CR0) via the read */
        /* mask register (RMR) */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_WMA, 0x0); /* reset backdoor fsm */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* RMR must be read 5 times */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        cr0_save = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);

        /* Enable indexed programming by setting CR0[0] = 1 */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_WMA, 0x0); /* reset backdoor fsm */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);      /* RMR must be read 4 times */
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_RMR);
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_RMR, ((cr0_save & 0xf0) |
            SST_DACREG_CR0_INDEXED_ADDRESSING | SST_DACREG_CR0_8BITDAC));

        /* NOW DAC IS IN INDEXED ADDRESS MODE... */

        /* Check the manufacturing ID for sanity */
        j = 0;
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_MIR);
        dacmir = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA);

        if((dacmir == SST_DACREG_INDEX_MIR_ATT_DEFAULT) ||
           (dacmir == SST_DACREG_INDEX_MIR_TI_DEFAULT))
            j++;
        else
            continue;

        /* Check the device ID for sanity */
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_DIR);
        dacdir = ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA);
        if((dacmir == SST_DACREG_INDEX_MIR_ATT_DEFAULT &&
            dacdir == SST_DACREG_INDEX_DIR_ATT_DEFAULT) ||
           (dacmir == SST_DACREG_INDEX_MIR_TI_DEFAULT &&
            dacdir == SST_DACREG_INDEX_DIR_TI_DEFAULT))
            j++;
        else
            continue;
        if(j == 2)
            break;
    }
    ini_hw_idle(c);
    return(FXTRUE);
}

static FxBool ini_cvg_sst1InitSetVidClkATT(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstVidClk)
{
    (void)sstbase;
    if(ini_cvg_sst1InitDacIndexedEnable(c, sstbase, 1) == FXFALSE)
        return(FXFALSE);

    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_AD0);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, (sstVidClk->clkTiming_M) << SST_DACREG_CLKREG_MSHIFT);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_AD1);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, ((sstVidClk->clkTiming_P) << SST_DACREG_CLKREG_PSHIFT) |
        ((sstVidClk->clkTiming_N)
           << SST_DACREG_CLKREG_NSHIFT));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_AD2);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, ((sstVidClk->clkTiming_L) << SST_DACREG_CLKREG_LSHIFT) |
        ((sstVidClk->clkTiming_IB) << SST_DACREG_CLKREG_IBSHIFT));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CC);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, (ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) | (0x3 << SST_DACREG_CC_ACLK_SEL_SHIFT) |
        SST_DACREG_CC_ACLK_SELECT_AD));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CC);

    if(ini_cvg_sst1InitDacIndexedEnable(c, sstbase, 0) == FXFALSE)
        return(FXFALSE);

    return(FXTRUE);
}

static FxBool ini_cvg_sst1InitSetVidClkICS(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstVidClk)
{
    (void)sstbase;
    FxU32 fbiInit1_save, fbiInit2_save, pllCtrl, cfgInitEnable;


    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_RD,
        SST_DACREG_ICS_PLLADDR_CTRL);
    pllCtrl = ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);

    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_WR,
        SST_DACREG_ICS_PLLADDR_VCLK0);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_DATA,
        sstVidClk->clkTiming_M);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_DATA,
        (((sstVidClk->clkTiming_P) << 5) | sstVidClk->clkTiming_N));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_WR,
        SST_DACREG_ICS_PLLADDR_CTRL);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_DATA,
        ((pllCtrl & ~SST_DACREG_ICS_PLLCTRL_CLK0FREQ) |
          SST_DACREG_ICS_PLLCTRL_CLK0SEL));
    ini_hw_idle(c);

    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);
    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);

    return(FXTRUE);
}

static FxBool ini_cvg_sst1InitSetGrxClkATT(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstGrxClk)
{
    (void)sstbase;
    FxU32 n;


    /* Reset graphics unit before we change grx clk */
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) |
      (SST_GRX_RESET | SST_PCI_FIFO_RESET));
    ini_hw_idle(c);

    /* Enable DAC indexed addressing */
    /* sst1InitDacIndexedEnable resets the video module, turns off dram refresh */
    /* and disallows writes to the PCI fifo */
    if(ini_cvg_sst1InitDacIndexedEnable(c, sstbase, 1) == FXFALSE)
        return(FXFALSE);

    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_BD0);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, (sstGrxClk->clkTiming_M) << SST_DACREG_CLKREG_MSHIFT);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_BD1);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, ((sstGrxClk->clkTiming_P) << SST_DACREG_CLKREG_PSHIFT) |
                ((sstGrxClk->clkTiming_N) << SST_DACREG_CLKREG_NSHIFT));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_BD2);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, ((sstGrxClk->clkTiming_L) << SST_DACREG_CLKREG_LSHIFT) |
                ((sstGrxClk->clkTiming_IB) << SST_DACREG_CLKREG_IBSHIFT));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CC);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, (ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) | (0x3 << SST_DACREG_CC_BCLK_SEL_SHIFT) |
        SST_DACREG_CC_BCLK_SELECT_BD));
    ini_hw_idle(c);

    /* Turn off DAC indexed addressing */

    /* Disabling dac indexed mode re-enables writes to pass through the */
    /* PCI fifo (and restores video refresh and dram refresh if previously */
    /* enabled) */
    if(ini_cvg_sst1InitDacIndexedEnable(c, sstbase, 0) == FXFALSE)
        return(FXFALSE);

    /* Wait for graphics clock to stabilize */
    for(n=0; n<200000 && !c->error; n++)
        ini_hw_read(c, 0);

    /* Unreset PCI FIFO and graphic subsystem */
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) & ~SST_PCI_FIFO_RESET);
    ini_hw_idle(c);
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) & ~SST_GRX_RESET);
    ini_hw_idle(c);

    return(FXTRUE);
}

static FxBool ini_cvg_sst1InitSetGrxClkICS(struct cg_ini *c, void *sstbase, struct ini_hw_clock
    *sstGrxClk)
{
    (void)sstbase;
    FxU32 n, fbiInit1_save, fbiInit2_save, pllCtrl, cfgInitEnable;


    /* Reset graphics unit before we change grx clk */
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) |
      (SST_GRX_RESET | SST_PCI_FIFO_RESET));
    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_RD,
        SST_DACREG_ICS_PLLADDR_CTRL);
    pllCtrl = ini_cvg_sst1InitDacRd(c, sstbase,  SST_DACREG_ICS_PLLADDR_DATA);

    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_WR,
        SST_DACREG_ICS_PLLADDR_GCLK0);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_DATA,
        sstGrxClk->clkTiming_M);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_DATA,
        (((sstGrxClk->clkTiming_P) << 5) | sstGrxClk->clkTiming_N));
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_WR,
        SST_DACREG_ICS_PLLADDR_CTRL);
    ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_PLLADDR_DATA,
        (pllCtrl & ~SST_DACREG_ICS_PLLCTRL_CLK1SEL));
    ini_hw_idle(c);

    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);
    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);

    /* Wait for graphics clock to stabilize */
    for(n=0; n<200000 && !c->error; n++)
        ini_hw_read(c, 0);

    /* Unreset PCI FIFO and graphic subsystem */
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) & ~SST_PCI_FIFO_RESET);
    ini_hw_idle(c);
    ini_hw_write(c, 0x210u, ini_hw_read(c, 0x210u) & ~SST_GRX_RESET);
    ini_hw_idle(c);

    return(FXTRUE);
}

static FxBool ini_cvg_sst1InitSetVidModeATT(struct cg_ini *c, void *sstbase, FxU32 video16BPP)
{
    (void)sstbase;
    if(ini_cvg_sst1InitDacIndexedEnable(c, sstbase, 1) == FXFALSE)
        return(FXFALSE);

    /* Set 16 or 24-bit pixel output */
    if(video16BPP) {
       ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CR0);
       ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, (ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) & ~SST_DACREG_CR0_COLOR_MODE) |
           SST_DACREG_CR0_COLOR_MODE_16BPP | SST_DACREG_CR0_8BITDAC);
    } else {
       ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXADDR, SST_DACREG_INDEX_CR0);
       ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_INDEXDATA, (ini_cvg_sst1InitDacRd(c, sstbase, SST_DACREG_INDEXDATA) & ~SST_DACREG_CR0_COLOR_MODE) |
           SST_DACREG_CR0_COLOR_MODE_24BPP | SST_DACREG_CR0_8BITDAC);
    }

    if(ini_cvg_sst1InitDacIndexedEnable(c, sstbase, 0) == FXFALSE)
        return(FXFALSE);


    return(FXTRUE);
}

static FxBool ini_cvg_sst1InitSetVidModeICS(struct cg_ini *c, void *sstbase, FxU32 video16BPP)
{
    (void)sstbase;
    FxU32 fbiInit1_save, fbiInit2_save, cfgInitEnable;


    ini_hw_idle(c);

    /* Save init register states before overwriting them */
    fbiInit1_save = ini_hw_read(c, 0x214u);
    fbiInit2_save = ini_hw_read(c, 0x218u);

    /* Reset video unit to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x214u, ini_hw_read(c, 0x214u) | SST_VIDEO_RESET);
    /* Turn off dram refresh to guarantee no contentions on the memory bus */
    ini_hw_write(c, 0x218u, ini_hw_read(c, 0x218u) & ~SST_EN_DRAM_REFRESH);
    ini_hw_idle(c);

    /* Enable reads from the DAC (multiplexed on the fbiInit2 address) */
    /* Disallow writes to pass through the PCI FIFO */
    cfgInitEnable = ini_hw_config_read(c, SST1_PCI_INIT_ENABLE);
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable | SST_FBIINIT23_REMAP);
    ini_hw_idle(c);

    if(video16BPP)
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_CMD,
            SST_DACREG_ICS_COLORMODE_16BPP);
    else
        ini_cvg_sst1InitDacWr(c, sstbase, SST_DACREG_ICS_CMD,
            SST_DACREG_ICS_COLORMODE_24BPP);
    ini_hw_idle(c);

    /* Disable fbiinit23 address remapping */
    ini_hw_config_write(c, SST1_PCI_INIT_ENABLE, cfgInitEnable);

    /* Restore init register states */
    ini_hw_idle(c);
    ini_hw_write(c, 0x214u, fbiInit1_save);
    ini_hw_write(c, 0x218u, fbiInit2_save);
    ini_hw_idle(c);

    return(FXTRUE);
}

#undef SST1_PCI_INIT_ENABLE
#undef SST_DACDATA_ADDR_SHIFT
#undef SST_DACDATA_DATA
#undef SST_DACDATA_RD
#undef SST_DACDATA_WR
#undef SST_DACREG_CC_ACLK_SELECT_AD
#undef SST_DACREG_CC_ACLK_SEL_SHIFT
#undef SST_DACREG_CC_BCLK_SELECT_BD
#undef SST_DACREG_CC_BCLK_SEL_SHIFT
#undef SST_DACREG_CLKREG_IBSHIFT
#undef SST_DACREG_CLKREG_LSHIFT
#undef SST_DACREG_CLKREG_MSHIFT
#undef SST_DACREG_CLKREG_NSHIFT
#undef SST_DACREG_CLKREG_PSHIFT
#undef SST_DACREG_CR0_8BITDAC
#undef SST_DACREG_CR0_COLOR_MODE_SHIFT
#undef SST_DACREG_CR0_COLOR_MODE
#undef SST_DACREG_CR0_COLOR_MODE_16BPP
#undef SST_DACREG_CR0_COLOR_MODE_24BPP
#undef SST_DACREG_CR0_INDEXED_ADDRESSING
#undef SST_DACREG_ICS_CMD
#undef SST_DACREG_ICS_COLORMODE_16BPP
#undef SST_DACREG_ICS_COLORMODE_24BPP
#undef SST_DACREG_ICS_PLLADDR_CTRL
#undef SST_DACREG_ICS_PLLADDR_DATA
#undef SST_DACREG_ICS_PLLADDR_GCLK0
#undef SST_DACREG_ICS_PLLADDR_GCLK1
#undef SST_DACREG_ICS_PLLADDR_GCLK1_DEFAULT
#undef SST_DACREG_ICS_PLLADDR_RD
#undef SST_DACREG_ICS_PLLADDR_VCLK0
#undef SST_DACREG_ICS_PLLADDR_VCLK1
#undef SST_DACREG_ICS_PLLADDR_VCLK1_DEFAULT
#undef SST_DACREG_ICS_PLLADDR_VCLK7
#undef SST_DACREG_ICS_PLLADDR_VCLK7_DEFAULT
#undef SST_DACREG_ICS_PLLADDR_WR
#undef SST_DACREG_ICS_PLLCTRL_CLK0FREQ
#undef SST_DACREG_ICS_PLLCTRL_CLK0SEL
#undef SST_DACREG_ICS_PLLCTRL_CLK1SEL
#undef SST_DACREG_WMA
#undef SST_DACREG_INDEXADDR
#undef SST_DACREG_RMR
#undef SST_DACREG_INDEXDATA
#undef SST_DACREG_INDEX_AD0
#undef SST_DACREG_INDEX_AD1
#undef SST_DACREG_INDEX_AD2
#undef SST_DACREG_INDEX_BD0
#undef SST_DACREG_INDEX_BD1
#undef SST_DACREG_INDEX_BD2
#undef SST_DACREG_INDEX_CC
#undef SST_DACREG_INDEX_CR0
#undef SST_DACREG_INDEX_DIR
#undef SST_DACREG_INDEX_DIR_ATT_DEFAULT
#undef SST_DACREG_INDEX_DIR_TI_DEFAULT
#undef SST_DACREG_INDEX_MIR
#undef SST_DACREG_INDEX_MIR_ATT_DEFAULT
#undef SST_DACREG_INDEX_MIR_TI_DEFAULT
#undef SST_EN_DRAM_REFRESH
#undef SST_FBIINIT23_REMAP
#undef SST_FBI_DACTYPE_ATT
#undef SST_FBI_DACTYPE_ICS
#undef SST_FBI_DACTYPE_TI
#undef SST_GRX_RESET
#undef SST_INITWR_EN
#undef SST_PCI_FIFOWR_EN
#undef SST_PCI_FIFO_RESET
#undef SST_VIDEO_RESET
#undef BIT
