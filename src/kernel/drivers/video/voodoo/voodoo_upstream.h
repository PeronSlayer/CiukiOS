/* SPDX-License-Identifier: GPL-2.0-only
 * Private platform services for complete original Glide init functions.
 * Included after the owner's checked I/O helpers, never in the public SDK.
 */
typedef int32_t FxI32;
/* Original cvg/incsrc/cvginfo.h callback type; the owner supplies NULL. */
typedef void (*FxSet32Proc)(volatile uint32_t *const, const uint32_t);
typedef uint16_t FxU16;
typedef uint32_t FFLOAT;
double pow(double, double);
struct voodoo_init_clock {
    float freq;
    uint32_t clkTiming_M, clkTiming_P, clkTiming_N, clkTiming_L, clkTiming_IB;
};
static int dac_detect(struct voodoo_board *);
static int set_grx_clock(struct voodoo_board *, uint32_t);
static int builtin_program(struct voodoo_board *, enum cg_ini_program, const struct voodoo_clk *, bool);
static int ini_program(struct voodoo_board *, enum cg_ini_program, unsigned, unsigned, unsigned, unsigned);
static void clk_record(struct voodoo_pll *, const struct voodoo_clk *);
static struct cg_ini_hardware ini_hardware(struct voodoo_board *);
struct voodoo_init {
    struct voodoo_board *b;
    struct voodoo_board *root, *peer;
    uint64_t since, last;
    unsigned reads, limit, reset_tries;
    int idle_enabled, sli;
    void *slave;
    FxSet32Proc set32;
    bool shutdown_clock_missing;
    bool switch_pass;
    bool fresh_storage;
    unsigned board_count;
    unsigned master_pci_owner;
    const char *const *gamma_settings;
    struct voodoo_init_timing timing;
    struct voodoo_init_timing *selected;
};
static struct voodoo_init vinit_begin(struct voodoo_board *b)
{
    uint64_t t = b->fault ? 0 : now(b);
    struct voodoo_init u = {.b=b, .root=b, .peer=b->peer, .since=t, .last=t, .limit=VOODOO_WAIT_US, .idle_enabled=1,
        .board_count=b->peer ? 2u : 1u, .switch_pass=true, .sli=b->sli_enabled,
        .master_pci_owner=!b->sli_enabled || b->master_pci_owner, .slave=b->sli_enabled ? b->peer : NULL};
    if (b->mode) {
        const struct voodoo_mode *m = b->mode;
        u.timing = (struct voodoo_init_timing){.memOffset=m->mem_offset, .tilesInX=m->tiles_in_x,
            .tilesInX_Over2=m->tiles_in_x>>1, .xDimension=m->width, .yDimension=m->height,
            .refreshRate=m->refresh, .hBackPorch=m->hback, .vBackPorch=m->vback, .hSyncOn=m->hsync_on};
    }
    return u;
}
static struct voodoo_init_timing *vinit_timing(struct voodoo_init *u, const struct voodoo_init_timing *value)
{
    u->timing = *value;
    u->selected = &u->timing;
    return u->selected;
}
static struct voodoo_init_timing *vinit_current_timing(struct voodoo_init *u)
{
    return u->selected ? u->selected : &u->timing;
}
static int vinit_video_extent(struct voodoo_init *u, const struct voodoo_init_timing *t,
                              uint32_t colors, uint32_t auxiliary)
{
    uint32_t tiles = u->b->chip == VOODOO_CVG ? t->tilesInX : t->tilesInX_Over2 * 2u;
    uint32_t pages = u->b->fbi_mem_mb == 1 ? 256u : u->b->fbi_mem_mb == 2 ? 512u : 1024u;
    /* The complete original video entry uses aggregate capacity before
     * SLI setup installs packed per-card spacing. Only an owned peer can
     * supply it. No client is admitted until the final physical check. */
    if (u->b->peer && u->b->sli_detected) pages *= 2u;
    if (!t->xDimension || t->xDimension > 1024u || !t->yDimension || t->yDimension > 1024u ||
        (u->b->chip != VOODOO_CVG && t->tilesInX_Over2 > 16u) ||
        !tiles || tiles > 32u || tiles < (t->xDimension + 31u) / 32u ||
        colors < 2u || colors > 3u || auxiliary > 1u || !t->memOffset || t->memOffset > 0x1ffu ||
        t->memOffset > pages / (colors + auxiliary) ||
        (uint64_t)tiles * 32u * t->yDimension * 2u > (uint64_t)t->memOffset * 4096u) {
        fail(u->b, -EINVAL_, "original_init_extent"); return 0;
    }
    return 1;
}
static void vinit_gamma_record(struct voodoo_init *u, const uint32_t *r, const uint32_t *g, const uint32_t *b)
{
    for (unsigned i = 0; i < 32; i++) {
        u->b->gamma[0][i] = r[i*8]; u->b->gamma[1][i] = g[i*8]; u->b->gamma[2][i] = b[i*8];
    }
    u->b->gamma_set = true;
}
static int vinit_poll(struct voodoo_init *u)
{
    /* A callback may latch an error on either participant. No subsequent
     * access to the other board can turn that into a successful pair. */
    struct voodoo_board *bad = u->root->fault ? u->root :
        u->peer && u->peer->fault ? u->peer : NULL;
    if (bad) {
        fail(u->root, bad->fault, bad->reason);
        if (u->peer) fail(u->peer, bad->fault, bad->reason);
        return 0;
    }
    if (++u->reads >= VOODOO_READ_CAP) {
        fail(u->b, -ETIMEDOUT_, "original_init_reads");
        return 0;
    }
    if ((u->reads & 1023u) == 1u) {
        uint64_t t = now(u->root);
        if (t < u->last || t - u->since > u->limit) {
            fail(u->b, -ETIMEDOUT_, "original_init_time");
            return 0;
        }
        u->last = t;
    }
    return 1;
}
static struct voodoo_board *vinit_target(struct voodoo_init *u, void *base)
{
    /* Address resolution does not change sst1CurrentBoard. Original IGET/
     * ISET and original CheckBoard have deliberately different effects. */
    if (base == u) return u->root;
    if (base && base == u->peer) return u->peer;
    fail(u->root, -EINVAL_, "original_init_board");
    return NULL;
}
static int vinit_check(struct voodoo_init *u, void *base)
{
    if (!vinit_poll(u)) return 0;
    struct voodoo_board *target = vinit_target(u, base);
    if (!target) return 0;
    u->b = target;
    return 1;
}
static void *vinit_current_token(struct voodoo_init *u)
{
    return u->b == u->root ? (void *)u : (void *)u->peer;
}
static void *vinit_optional_slave(struct voodoo_init *u)
{
    /* A detected pair may reach AllocBuffers before setup has selected its
     * slave. Preserve that original NULL/false result only within genuine
     * reciprocal authority; a claimed pair without a peer still faults. */
    if (!u->peer || u->peer->peer != u->root || !u->root->phys_addr || !u->peer->phys_addr ||
        u->root->phys_addr == u->peer->phys_addr) {
        fail(u->root, -EINVAL_, "original_init_peer"); return NULL;
    }
    return u->slave;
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
    if (!vinit_poll(u)) return 0;
    struct voodoo_board *target = vinit_target(u, base);
    if (!target) return 0;
    if ((at & 3u) || at >= 0x800000u || (at >= 0x200000u && at < VD_LFB_ADDR)) {
        fail(u->b, -EINVAL_, "original_init_read"); return 0;
    }
    uint32_t value = at ? rd(target, at) : status(target);
    if (!at && value == UINT32_MAX) fail(target, -EIO_, "original_init_dead");
    return value;
}
static void vinit_write(struct voodoo_init *u, void *base, uint32_t at, uint32_t value)
{
    if (!vinit_poll(u)) return;
    struct voodoo_board *target = vinit_target(u, base);
    if (!target) return;
    if ((at & 3u) || (at >= 0x200000u && (at < 0x800000u || at >= 0x1000000u))) {
        fail(u->b, -EINVAL_, "original_init_write"); return;
    }
    wr(target, at, value);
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
    if (at == 0x10u && u->peer && u->b == u->peer && u->b->chip == VOODOO_SST1 &&
        (value == u->root->phys_addr || value == u->peer->phys_addr) && value && !(value & 0xffffffu)) {
        cfg(u->b, at, value); return;
    }
    uint32_t allowed = VD_INIT_ENABLE_OWNED;
    if (u->peer) {
        allowed |= (1u << 10) | VD_SCANLINE_SLI_SLV;
        if (u->b == u->peer && u->b->chip == VOODOO_CVG) allowed |= 0xff800000u;
    }
    if ((at != VD_PCI_INIT_ENABLE && at != VD_PCI_VCLK_ENABLE && at != VD_PCI_SIPROCESS &&
         at != VD_PCI_VCLK_DISABLE && at != VD_PCI_BUS_SNOOP0 && at != VD_PCI_BUS_SNOOP1) ||
        (at == VD_PCI_INIT_ENABLE && (value & ~allowed)) ||
        (at == VD_PCI_INIT_ENABLE && u->peer && u->b == u->peer && u->b->chip == VOODOO_CVG &&
         (value & 0xff000000u) && (value & 0xff000000u) != (u->root->phys_addr & 0xff000000u)) ||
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
    if (u->gamma_settings) {
        static const char *const names[2][4] = {
            {"SST_RGAMMA", "SST_GGAMMA", "SST_BGAMMA", "SST_GAMMA"},
            {"SSTV2_RGAMMA", "SSTV2_GGAMMA", "SSTV2_BGAMMA", "SSTV2_GAMMA"},
        };
        for (unsigned i = 0; i < 4; i++)
            if (!ini_strcmp(name, names[u->b->chip == VOODOO_CVG][i])) return u->gamma_settings[i];
    }
    /* A fresh process allocation must be initialized before it can read
     * storage from an earlier owner. Original direct callers may still
     * skip their optional video clear; that setting grants no such right
     * over newly assigned kernel storage. Execute the original clear body. */
    if (u->fresh_storage && (!ini_strcmp(name, "SST_VIDEO_NOCLEAR") ||
        !ini_strcmp(name, "SSTV2_VIDEO_NOCLEAR") || !ini_strcmp(name, "SST_IGNORE_INIT_VIDEO") ||
        !ini_strcmp(name, "SSTV2_IGNORE_INIT_VIDEO"))) return NULL;
    const struct cm_voodoo_video *video = u->b->video;
    if (video) {
        uint32_t at = 0;
        for (unsigned i = 0; i < CM_VOODOO_VIDEO_SETTINGS; i++) {
            if (!ini_strcmp(name, cm_voodoo_video_settings[i]))
                return video->setting_bytes[i] ? video->data + at : NULL;
            at += video->setting_bytes[i];
        }
    }
    return u->b->ini ? voodoo_ini_get(u->b->ini, name) : NULL;
}
static int vinit_atoi(struct voodoo_init *u, const char *text)
{
    int value = 0;
    if (!text || !ini_scan(text, "%i", &value)) fail(u->b, -EINVAL_, "original_init_number");
    return value;
}
static int vinit_after_service(struct voodoo_init *u, int ok)
{
    if (!ok || u->b->fault) return 0;
    /* The DAC service independently supervises its mandatory 200000-read
     * settling interval (500 ms). Start the next ordinary 200 ms wait
     * after that completed interval, retaining monotonicity checks. */
    uint64_t t = now(u->root);
    if (t < u->last) { fail(u->b, -ETIMEDOUT_, "original_init_time"); return 0; }
    u->since = u->last = t;
    u->reads = 0;
    u->limit = VOODOO_WAIT_US;
    return 1;
}
static void vinit_settle_begin(struct voodoo_init *u)
{
    if (vinit_after_service(u, !u->b->fault)) u->limit = 500000u;
}
static int vinit_program(struct voodoo_init *u, enum cg_ini_program kind, const struct voodoo_init_clock *clock)
{
    if (u->b->fault) return 0;
    double scaled = (double)clock->freq * 1000.0 + 0.5;
    if (!(clock->freq >= 0.0f && scaled < 4294967296.0)) {
        fail(u->b, -EINVAL_, "original_init_clock"); return 0;
    }
    uint32_t khz = (uint32_t)scaled;
    if (voodoo_ini_has_dac(u->b->ini)) {
        if (kind == CG_INI_VIDEO && !u->b->mode) { fail(u->b, -EINVAL_, "original_init_video"); return 0; }
        struct cg_ini_hardware hardware = ini_hardware(u->b);
        bool missing = false;
        if (kind == CG_INI_MEMCLOCK && khz == 30000u && u->b->ini->iniDac) {
            /* The pre-existing platform permits an INI without a low-power
             * shutdown frequency. Distinguish that absence from an entry
             * whose actual program ran and failed. Never fake its result. */
            missing = true;
            for (const sst1InitDacSetMemClkStruct *p = u->b->ini->iniDac->setMemClk; p; p = p->nextSetMemClk)
                if (p->frequency == 30u) missing = false;
        }
        int e = voodoo_ini_hardware_run(u->b->ini, &hardware, kind,
                            kind == CG_INI_VIDEO ? u->b->mode->width : khz / 1000u,
                            kind == CG_INI_VIDEO ? u->b->mode->height : 0,
                            kind == CG_INI_VIDEO ? u->b->mode->refresh : 0, u->b->video16);
        /* Missing INI entry is the original callee's false result. In
         * particular CVG shutdown warns and continues without a 30 MHz
         * entry; an access failure still latches and suppresses handback. */
        if (e && e != -ENODEV_) fail(u->b, e, "ini_dac_program");
        u->shutdown_clock_missing = missing && e == -ENODEV_ && !u->b->fault;
        if (!e) *(kind == CG_INI_MEMCLOCK ? &u->b->grx_pll : &u->b->vid_pll) = (struct voodoo_pll){.khz=khz};
        return vinit_after_service(u, !e);
    }
    if (clock->clkTiming_M > 255u || clock->clkTiming_N > 255u || clock->clkTiming_P > 3u ||
        clock->clkTiming_L > 15u || clock->clkTiming_IB > 15u) {
        fail(u->b, -EINVAL_, "original_init_clock"); return 0;
    }
    struct voodoo_clk params = {khz, clock->clkTiming_M, clock->clkTiming_N,
        clock->clkTiming_P, clock->clkTiming_L, clock->clkTiming_IB};
    const struct voodoo_clk *c = &params;
    int e = builtin_program(u->b, kind, c, false);
    if (!e) clk_record(kind == CG_INI_MEMCLOCK ? &u->b->grx_pll : &u->b->vid_pll, c);
    return vinit_after_service(u, !e);
}
static int vinit_mode(struct voodoo_init *u, unsigned video16)
{
    return !u->b->fault && !(voodoo_ini_has_dac(u->b->ini) ? ini_program(u->b, CG_INI_VIDEOMODE, video16, 0, 0, 0) :
                           builtin_program(u->b, CG_INI_VIDEOMODE, NULL, video16 != 0));
}
static void *vinit_board_token(struct voodoo_init *u, unsigned index)
{
    if (index == 1u && u->peer) return u->peer;
    if (index) { fail(u->b, -EINVAL_, "original_init_peer"); return NULL; }
    return u;
}
static struct voodoo_board *vinit_board_info(struct voodoo_init *u, unsigned index)
{
    void *base = vinit_board_token(u, index);
    return base ? vinit_target(u, base) : NULL;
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
    uint32_t value = vinit_read(u, vinit_current_token(u), at & ~3u);
    return at & 2u ? value >> 16 : value & 0xffffu;
}
/* Decimal settings are private copied INI strings. Bound both accumulation
 * and exponent processing before original float-to-integer conversions. */
static int vinit_decimal(const char *text, double *out)
{
    if (!text) return 0;
    while (*text == ' ' || *text == '\t') text++;
    int negative = *text == '-';
    if (*text == '+' || *text == '-') text++;
    double value = 0, scale = 1;
    unsigned digits = 0, length = 0;
    int fraction = 0;
    while (*text) {
        if (++length > 128) return 0;
        if (*text == '.' && !fraction) { fraction = 1; text++; continue; }
        if (*text < '0' || *text > '9') break;
        value = value * 10 + (*text++ - '0');
        if (fraction) scale *= 10;
        digits++;
    }
    if (!digits) return 0;
    value /= scale;
    if (*text == 'e' || *text == 'E') {
        text++;
        int minus = *text == '-';
        if (*text == '+' || *text == '-') text++;
        unsigned exponent = 0, count = 0;
        while (*text >= '0' && *text <= '9') {
            unsigned digit = *text++ - '0';
            if (++length > 128) return 0;
            count++;
            /* Larger exponents have the same IEEE overflow/underflow
             * outcome for any bounded finite significand. */
            if (exponent < 1000) {
                exponent = exponent * 10 + digit;
                if (exponent > 1000) exponent = 1000;
            }
        }
        if (!count) return 0;
        while (exponent--) value = minus ? value / 10 : value * 10;
    }
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') text++;
    if (*text || !(value <= 1.7976931348623157e308)) return 0;
    *out = negative ? -value : value;
    return 1;
}
static double vinit_atof(struct voodoo_init *u, const char *text)
{
    double value = 0;
    if (!vinit_decimal(text, &value)) fail(u->b, -EINVAL_, "original_init_number");
    return value;
}
static int vinit_scan_float(struct voodoo_init *u, const char *text, float *out)
{
    double value;
    if (!vinit_decimal(text, &value) || !(value >= 0 && value <= 3.4028234663852886e38)) {
        fail(u->b, -EINVAL_, "original_init_clock"); return 0;
    }
    *out = (float)value;
    return 1;
}
static uint32_t vinit_ftol(struct voodoo_init *u, double value)
{
    if (!(value >= 0 && value < 4294967296.0)) {
        fail(u->b, -EINVAL_, "original_init_gamma"); return 0;
    }
    return (uint32_t)value;
}
static int vinit_video_ini(struct voodoo_init *u, void *base, unsigned width,
                           unsigned height, unsigned refresh, unsigned video16)
{
    if (!vinit_check(u, base)) return 0;
    int ok = !ini_program(u->b, CG_INI_VIDEO, width, height, refresh, video16);
    if (ok) {
        /* Preserve the owner's nominal requested-clock diagnostic. The
         * original INI transaction supplies its own actual PLL script. */
        const struct voodoo_init_timing *t = vinit_current_timing(u);
        double khz = (double)(video16 ? t->clkFreq16bpp : t->clkFreq24bpp) * 1000.0 + 0.5;
        if (!(khz >= 0 && khz < 4294967296.0)) {
            fail(u->b, -EINVAL_, "original_init_clock"); return 0;
        }
        u->b->vid_pll = (struct voodoo_pll){.khz=(uint32_t)khz};
    }
    return vinit_after_service(u, ok);
}
#define INIT_INFO(x) ((void)0)
#define VINIT_PCI_REVISION 8u
#define VINIT_PCI_BAR0 0x10u
#include "../../../../../third_party/glide3x/ciuki/gen/init_sst1_upstream.h"
#include "../../../../../third_party/glide3x/ciuki/gen/init_cvg_upstream.h"
#undef VINIT_PCI_REVISION
#undef VINIT_PCI_BAR0
#undef INIT_INFO
#define VINIT_CALL(u, name, ...) ((u)->b->chip == VOODOO_CVG ? \
    vinit_cvg_##name((u), (u), ##__VA_ARGS__) : vinit_sst1_##name((u), (u), ##__VA_ARGS__))
