/* SPDX-License-Identifier: GPL-2.0-only
 * Private platform services for complete original Glide init functions.
 * Included after the owner's checked I/O helpers, never in the public SDK.
 */
typedef int32_t FxI32;
/* Original cvg/incsrc/cvginfo.h callback type; the owner supplies NULL. */
typedef void (*FxSet32Proc)(volatile uint32_t *const, const uint32_t);
struct voodoo_init_timing { uint32_t memOffset, tilesInX, tilesInX_Over2; };
struct voodoo_init_clock { uint32_t khz; };
static int dac_detect(struct voodoo_board *);
static int set_grx_clock(struct voodoo_board *, uint32_t);
static int builtin_program(struct voodoo_board *, enum cg_ini_program, const struct voodoo_clk *, bool);
static int ini_program(struct voodoo_board *, enum cg_ini_program, unsigned, unsigned, unsigned, unsigned);
static void clk_record(struct voodoo_pll *, const struct voodoo_clk *);
static struct cg_ini_hardware ini_hardware(struct voodoo_board *);
struct voodoo_init {
    struct voodoo_board *b;
    uint64_t since, last;
    unsigned reads, limit, reset_tries;
    int idle_enabled, sli;
    void *slave;
    FxSet32Proc set32;
    bool shutdown_clock_missing;
    unsigned board_count;
    struct voodoo_init_timing timing640, timing800;
};
static struct voodoo_init vinit_begin(struct voodoo_board *b)
{
    uint64_t t = b->fault ? 0 : now(b);
    const struct voodoo_mode *m640 = voodoo_find_mode(b->chip, 640, 480, 60);
    const struct voodoo_mode *m800 = voodoo_find_mode(b->chip, 800, 600, 60);
    struct voodoo_init u = {.b=b, .since=t, .last=t, .limit=VOODOO_WAIT_US, .idle_enabled=1, .board_count=1};
    if (m640) u.timing640 = (struct voodoo_init_timing){m640->mem_offset, m640->tiles_in_x, m640->tiles_in_x >> 1};
    if (m800) u.timing800 = (struct voodoo_init_timing){m800->mem_offset, m800->tiles_in_x, m800->tiles_in_x >> 1};
    return u;
}
static int vinit_poll(struct voodoo_init *u)
{
    if (u->b->fault) return 0;
    if (++u->reads >= VOODOO_READ_CAP) {
        fail(u->b, -ETIMEDOUT_, "original_init_reads");
        return 0;
    }
    if ((u->reads & 1023u) == 1u) {
        uint64_t t = now(u->b);
        if (t < u->last || t - u->since > u->limit) {
            fail(u->b, -ETIMEDOUT_, "original_init_time");
            return 0;
        }
        u->last = t;
    }
    return 1;
}
static int vinit_check(struct voodoo_init *u, void *base)
{
    if (u->b->fault) return 0;
    /* A private instance token replaces the original physical pointer.
     * The owner has exactly one board; an absent peer grants no authority. */
    if (base != u) { fail(u->b, -EINVAL_, "original_init_board"); return 0; }
    return 1;
}
static int vinit_reset_retry(struct voodoo_init *u, int again)
{
    if (u->b->fault) return 0;
    if (!again) { u->reset_tries = 0; return 0; }
    /* Preserve the previous owner's six-attempt safety bound around the
     * original routine's otherwise unbounded reset/retry sequence. */
    if (++u->reset_tries >= 6u) {
        fail(u->b, -ETIMEDOUT_, "original_init_reset"); return 0;
    }
    return vinit_poll(u);
}
static uint32_t vinit_read(struct voodoo_init *u, void *base, uint32_t at)
{
    if (!vinit_check(u, base) || !vinit_poll(u)) return 0;
    if ((at & 3u) || at >= 0x800000u || (at >= 0x200000u && at < VD_LFB_ADDR)) {
        fail(u->b, -EINVAL_, "original_init_read"); return 0;
    }
    uint32_t value = at ? rd(u->b, at) : status(u->b);
    if (!at && value == UINT32_MAX) fail(u->b, -EIO_, "original_init_dead");
    return value;
}
static void vinit_write(struct voodoo_init *u, void *base, uint32_t at, uint32_t value)
{
    if (!vinit_check(u, base) || !vinit_poll(u)) return;
    if ((at & 3u) || (at >= 0x200000u && (at < 0x800000u || at >= 0x1000000u))) {
        fail(u->b, -EINVAL_, "original_init_write"); return;
    }
    wr(u->b, at, value);
}
static uint32_t vinit_config_read(struct voodoo_init *u, uint32_t at)
{
    if (!vinit_poll(u)) return 0;
    if (at == 8u) return u->b->revision; /* immutable identity from PCI discovery */
    if (at != VD_PCI_INIT_ENABLE && at != VD_PCI_SIPROCESS) { fail(u->b, -EINVAL_, "original_init_cfg"); return 0; }
    uint32_t value = cfg_rd(u->b, at);
    if (value == UINT32_MAX) fail(u->b, -EIO_, "original_init_cfg_dead");
    return value;
}
static void vinit_config_write(struct voodoo_init *u, uint32_t at, uint32_t value)
{
    if (!vinit_poll(u)) return;
    if ((at != VD_PCI_INIT_ENABLE && at != VD_PCI_VCLK_ENABLE && at != VD_PCI_SIPROCESS &&
         at != VD_PCI_VCLK_DISABLE && at != VD_PCI_BUS_SNOOP0 && at != VD_PCI_BUS_SNOOP1) ||
        (at == VD_PCI_INIT_ENABLE && (value & ~VD_INIT_ENABLE_OWNED)) ||
        ((at == VD_PCI_VCLK_ENABLE || at == VD_PCI_VCLK_DISABLE ||
          at == VD_PCI_BUS_SNOOP0 || at == VD_PCI_BUS_SNOOP1) && value)) {
        fail(u->b, -EINVAL_, "original_init_cfg"); return;
    }
    cfg(u->b, at, value);
}
static void vinit_delay(struct voodoo_init *u)
{
    if (vinit_poll(u)) spin(u->b);
}
static const char *vinit_getenv(struct voodoo_init *u, const char *name)
{
    return u->b->ini ? voodoo_ini_get(u->b->ini, name) : NULL;
}
static int vinit_atoi(struct voodoo_init *u, const char *text)
{
    int value = 0;
    if (!text || !ini_scan(text, "%i", &value)) fail(u->b, -EINVAL_, "original_init_number");
    return value;
}
static int vinit_clock(struct voodoo_init *u, uint32_t khz, struct voodoo_init_clock *clock)
{
    if (u->b->fault) return 0;
    if (!u->b->ini && !voodoo_clock_params(u->b->chip, u->b->dac, khz)) {
        fail(u->b, -EINVAL_, "original_init_clock"); return 0;
    }
    clock->khz = khz;
    return 1;
}
static uint32_t vinit_mhz(struct voodoo_init *u, uint32_t mhz)
{
    if (mhz > UINT32_MAX / 1000u) { fail(u->b, -EINVAL_, "original_init_clock"); return 0; }
    return mhz * 1000u;
}
static int vinit_after_service(struct voodoo_init *u, int ok)
{
    if (!ok || u->b->fault) return 0;
    /* The DAC service independently supervises its mandatory 200000-read
     * settling interval (500 ms). Start the next ordinary 200 ms wait
     * after that completed interval, retaining monotonicity checks. */
    uint64_t t = now(u->b);
    if (t < u->last) { fail(u->b, -ETIMEDOUT_, "original_init_time"); return 0; }
    u->since = u->last = t;
    u->reads = 0;
    return 1;
}
static int vinit_program(struct voodoo_init *u, enum cg_ini_program kind, const struct voodoo_init_clock *clock)
{
    if (u->b->fault) return 0;
    if (u->b->ini) {
        if (kind == CG_INI_VIDEO && !u->b->mode) { fail(u->b, -EINVAL_, "original_init_video"); return 0; }
        struct cg_ini_hardware hardware = ini_hardware(u->b);
        bool missing = false;
        if (kind == CG_INI_MEMCLOCK && clock->khz == 30000u && u->b->ini->iniDac) {
            /* The pre-existing platform permits an INI without a low-power
             * shutdown frequency. Distinguish that absence from an entry
             * whose actual program ran and failed. Never fake its result. */
            missing = true;
            for (const sst1InitDacSetMemClkStruct *p = u->b->ini->iniDac->setMemClk; p; p = p->nextSetMemClk)
                if (p->frequency == 30u) missing = false;
        }
        int e = voodoo_ini_hardware_run(u->b->ini, &hardware, kind,
                            kind == CG_INI_VIDEO ? u->b->mode->width : clock->khz / 1000u,
                            kind == CG_INI_VIDEO ? u->b->mode->height : 0,
                            kind == CG_INI_VIDEO ? u->b->mode->refresh : 0, u->b->video16);
        /* Missing INI entry is the original callee's false result. In
         * particular CVG shutdown warns and continues without a 30 MHz
         * entry; an access failure still latches and suppresses handback. */
        if (e && e != -ENODEV_) fail(u->b, e, "ini_dac_program");
        u->shutdown_clock_missing = missing && e == -ENODEV_ && !u->b->fault;
        if (!e) *(kind == CG_INI_MEMCLOCK ? &u->b->grx_pll : &u->b->vid_pll) = (struct voodoo_pll){.khz=clock->khz};
        return vinit_after_service(u, !e);
    }
    const struct voodoo_clk *c = voodoo_clock_params(u->b->chip, u->b->dac, clock->khz);
    if (!c) { fail(u->b, -EINVAL_, "original_init_clock"); return 0; }
    int e = builtin_program(u->b, kind, c, false);
    if (!e) clk_record(kind == CG_INI_MEMCLOCK ? &u->b->grx_pll : &u->b->vid_pll, c);
    return vinit_after_service(u, !e);
}
static int vinit_mode(struct voodoo_init *u, unsigned video16)
{
    return !u->b->fault && !(u->b->ini ? ini_program(u->b, CG_INI_VIDEOMODE, video16, 0, 0, 0) :
                           builtin_program(u->b, CG_INI_VIDEOMODE, NULL, video16 != 0));
}
static void *vinit_board_token(struct voodoo_init *u, unsigned index)
{
    if (index) { fail(u->b, -EINVAL_, "original_init_peer"); return NULL; }
    return u;
}
static int vinit_shutdown_sli(struct voodoo_init *u, void *base)
{
    (void)base;
    /* No second board resource token exists in this add-in owner. */
    fail(u->b, -EOPNOTSUPP_, "original_init_peer");
    return 0;
}
static void vinit_lfb_put(struct voodoo_init *u, uint32_t x, uint32_t y, uint32_t value)
{
    if (x >= 1024u || y >= 1024u) { fail(u->b, -EINVAL_, "original_init_lfb"); return; }
    if (vinit_poll(u)) u->b->io.write16(u->b->io.ctx, VD_LFB_ADDR + (x << 1) + (y << 11), value & 0xffffu);
}
static uint32_t vinit_lfb_get(struct voodoo_init *u, uint32_t x, uint32_t y)
{
    if (x >= 1024u || y >= 1024u) { fail(u->b, -EINVAL_, "original_init_lfb"); return 0; }
    uint32_t at = VD_LFB_ADDR + (x << 1) + (y << 11);
    uint32_t value = vinit_read(u, u, at & ~3u);
    return at & 2u ? value >> 16 : value & 0xffffu;
}
#define INIT_INFO(x) ((void)0)
#define VINIT_PCI_REVISION 8u
#include "../../../../../third_party/glide3x/ciuki/gen/init_sst1_upstream.h"
#include "../../../../../third_party/glide3x/ciuki/gen/init_cvg_upstream.h"
#undef VINIT_PCI_REVISION
#undef INIT_INFO
#define VINIT_CALL(u, name, ...) ((u)->b->chip == VOODOO_CVG ? \
    vinit_cvg_##name((u), (u), ##__VA_ARGS__) : vinit_sst1_##name((u), (u), ##__VA_ARGS__))
