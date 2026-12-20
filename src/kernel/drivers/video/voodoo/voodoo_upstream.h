/* SPDX-License-Identifier: GPL-2.0-only
 * Private platform services for complete original Glide init functions.
 * Included after the owner's checked I/O helpers, never in the public SDK.
 */
typedef int32_t FxI32;
/* Original cvg/incsrc/cvginfo.h callback type; the owner supplies NULL. */
typedef void (*FxSet32Proc)(volatile uint32_t *const, const uint32_t);
struct voodoo_init_timing { uint32_t memOffset, tilesInX, tilesInX_Over2; };
struct voodoo_init {
    struct voodoo_board *b;
    uint64_t since, last;
    unsigned reads, limit, reset_tries;
    int idle_enabled, sli;
    void *slave;
    FxSet32Proc set32;
};
static struct voodoo_init vinit_begin(struct voodoo_board *b)
{
    uint64_t t = b->fault ? 0 : now(b);
    return (struct voodoo_init){.b=b, .since=t, .last=t, .limit=VOODOO_WAIT_US, .idle_enabled=1};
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
    if ((at & 3u) || at >= 0x200000u) {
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
    if (at != VD_PCI_INIT_ENABLE && at != VD_PCI_SIPROCESS) { fail(u->b, -EINVAL_, "original_init_cfg"); return 0; }
    uint32_t value = cfg_rd(u->b, at);
    if (value == UINT32_MAX) fail(u->b, -EIO_, "original_init_cfg_dead");
    return value;
}
static void vinit_config_write(struct voodoo_init *u, uint32_t at, uint32_t value)
{
    if (!vinit_poll(u)) return;
    if ((at != VD_PCI_INIT_ENABLE && at != VD_PCI_VCLK_ENABLE && at != VD_PCI_SIPROCESS) ||
        (at == VD_PCI_INIT_ENABLE && (value & ~VD_INIT_ENABLE_OWNED)) ||
        (at == VD_PCI_VCLK_ENABLE && value)) {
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
#include "../../../../../third_party/glide3x/ciuki/gen/init_sst1_upstream.h"
#include "../../../../../third_party/glide3x/ciuki/gen/init_cvg_upstream.h"
#define VINIT_CALL(u, name, ...) ((u)->b->chip == VOODOO_CVG ? \
    vinit_cvg_##name((u), (u), ##__VA_ARGS__) : vinit_sst1_##name((u), (u), ##__VA_ARGS__))
