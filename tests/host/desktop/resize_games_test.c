/* fx-resize: Solitaire, FreeCell and Hearts (apps/games) at their minimum, default and maximised sizes. On
 * Windows 98 the three card games are resizable windows (sizing border, Maximize button): the cards keep their size
 * and the table spreads. Besides the widget audit (the table canvas, the status bar with its size grip, the Pass
 * button), the cards the games paint are checked at every size:
 *   - every card lies on the table (between the menu bar and the status bar) and inside the window;
 *   - two piles (Solitaire, FreeCell) or two players' cards and the Pass button (Hearts) never overlap;
 *   - the columns spread with the width, the extra shared evenly by the margins and the gaps: the right margin
 *     stays wider than the left by what it was at the default size (Solitaire, FreeCell);
 *   - the click on the middle of a pile's top card finds that pile, so input follows the painted table.
 * Deals: Solitaire game 3, FreeCell game #1, Hearts game 3 in its passing phase. SPDX-License-Identifier: MIT */
#include "solitaire.h"
#include "freecell.h"
#include "hearts.h"
#include "resize_audit.h"
#include <assert.h>

static int on_table(struct du_ui *u, struct du_rect r)
{ return r.x >= 0 && r.y >= 22 && r.x + r.w <= u->canvas.width && r.y + r.h <= u->canvas.height - 20; }
static int report(const char *game, const char *size, const char *what, int a, int b)
{ fprintf(stderr, "resize-audit %s %s: %s (%d, %d)\n", game, size, what, a, b); return 1; }

static int sol_check(struct du_ui *u, const char *size, void *ctx)
{
    struct sol_app *a = ctx; int failures = 0;
    for (int p = 0; p < SOL_PILES; p++) {
        const struct sol_pile *pp = &a->game.s.pile[p];
        for (int i = 0; i < pp->count; i++)
            if (!on_table(u, sol_card_rect(a, p, i))) failures += report("solitaire", size, "card off the table", p, i);
        struct du_rect slot = sol_card_rect(a, p, 0);
        for (int q = p + 1; q < SOL_PILES; q++) {
            struct du_rect other = sol_card_rect(a, q, 0);
            if (ra_meet(slot, other)) failures += report("solitaire", size, "piles overlap", p, q);
        }
        if (pp->count) {
            struct du_rect top = sol_card_rect(a, p, pp->count - 1); int hp = -1, hi = -1;
            if (!sol_hit(a, top.x + top.w / 2 + (p == SOL_WASTE ? top.w / 3 : 0), top.y + top.h / 2, &hp, &hi) || hp != p)
                failures += report("solitaire", size, "a click on the top card misses its pile", p, hp);
        }
    }
    struct du_rect first = sol_card_rect(a, SOL_TAB0, 0), last = sol_card_rect(a, SOL_TAB6, 0);
    int left = first.x, right = u->canvas.width - (last.x + last.w);
    if (abs((right - left) - 22) > 4) failures += report("solitaire", size, "the margins are not balanced", left, right);   /* 48, 70 by default */
    if (u->canvas.width > SOL_W && sol_card_rect(a, SOL_TAB1, 0).x - first.x <= 72)
        failures += report("solitaire", size, "the columns did not spread", first.x, sol_card_rect(a, SOL_TAB1, 0).x);
    return failures;
}
static int fc_check(struct du_ui *u, const char *size, void *ctx)
{
    struct fc_app *a = ctx; int failures = 0;
    for (int loc = 0; loc < FC_FOUND0 + 4; loc++) {
        int n = loc < FC_COLS ? a->game.ncol[loc] : 1;
        for (int i = 0; i < (n ? n : 1); i++)
            if (!on_table(u, fc_loc_rect(a, loc, i))) failures += report("freecell", size, "card off the table", loc, i);
        for (int other = loc + 1; other < FC_FOUND0 + 4; other++)
            if (ra_meet(fc_loc_rect(a, loc, 0), fc_loc_rect(a, other, 0))) failures += report("freecell", size, "places overlap", loc, other);
        if (loc < FC_COLS && n) {
            struct du_rect top = fc_loc_rect(a, loc, n - 1); int hl = -1, hi = -1;
            if (!fc_hit(a, top.x + top.w / 2, top.y + top.h / 2, &hl, &hi) || hl != loc)
                failures += report("freecell", size, "a click on the top card misses its column", loc, hl);
        }
    }
    struct du_rect first = fc_loc_rect(a, 0, 0), last = fc_loc_rect(a, FC_COLS - 1, 0);
    int left = first.x, right = u->canvas.width - (last.x + last.w);
    if (abs((right - left) - 22) > 4) failures += report("freecell", size, "the margins are not balanced", left, right);   /* 12, 34 by default */
    if (u->canvas.width > FC_W && fc_loc_rect(a, 1, 0).x - first.x <= 72)
        failures += report("freecell", size, "the columns did not spread", first.x, fc_loc_rect(a, 1, 0).x);
    return failures;
}
static int he_check(struct du_ui *u, const char *size, void *ctx)
{
    struct hearts_app *a = ctx; int failures = 0;
    struct du_rect pass = du_get(u, HV_PASS)->box;
    for (int p = 0; p < HE_PLAYERS; p++)
        for (int i = 0; i < a->game.nhand[p]; i++) {
            struct du_rect r = hearts_card_rect(a, p, i);
            if (!on_table(u, r)) failures += report("hearts", size, "card off the table", p, i);
            if (!du_get(u, HV_PASS)->hidden && ra_meet(r, pass)) failures += report("hearts", size, "a card under the Pass button", p, i);
            for (int q = p + 1; q < HE_PLAYERS; q++)
                for (int k = 0; k < a->game.nhand[q]; k++)
                    if (ra_meet(r, hearts_card_rect(a, q, k))) failures += report("hearts", size, "two players' cards overlap", p, q);
        }
    struct du_rect mine = hearts_card_rect(a, 0, 0), last = hearts_card_rect(a, 0, a->game.nhand[0] - 1);
    if (u->canvas.height - 20 - (mine.y + mine.h) > 30) failures += report("hearts", size, "your hand left the bottom edge", mine.y, u->canvas.height);
    if (abs(mine.x - (u->canvas.width - (last.x + last.w))) > 2) failures += report("hearts", size, "your hand is not centred", mine.x, last.x);
    return failures;
}
static int run(struct ra_case *c, struct du_ui *u, uint32_t **pixels)
{
    int failures = ra_run(c, u, pixels);
    du_release(u); free(*pixels);
    return failures;
}
int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    int failures = 0;
    {
        static struct du_ui u; static struct sol_app a;
        uint32_t *pixels = calloc(SOL_W * SOL_H, 4); assert(pixels);
        du_init(&u, pixels, SOL_W, SOL_H); sol_init(&a.game, 3); sol_attach(&a, &u);
        struct ra_case c = {.name = "solitaire-deal", .default_w = SOL_W, .default_h = SOL_H, .min_w = SOL_W, .min_h = SOL_H,
                            .folder = folder, .check = sol_check, .ctx = &a};
        failures += run(&c, &u, &pixels);
    }
    {
        static struct du_ui u; static struct fc_app a;
        uint32_t *pixels = calloc(FC_W * FC_H, 4); assert(pixels);
        du_init(&u, pixels, FC_W, FC_H); fc_deal(&a.game, 1); fc_attach(&a, &u);
        struct ra_case c = {.name = "freecell-game1", .default_w = FC_W, .default_h = FC_H, .min_w = FC_W, .min_h = FC_H,
                            .folder = folder, .check = fc_check, .ctx = &a};
        failures += run(&c, &u, &pixels);
    }
    {
        static struct du_ui u; static struct hearts_app a;
        uint32_t *pixels = calloc(HE_W * HE_H, 4); assert(pixels);
        du_init(&u, pixels, HE_W, HE_H); hearts_new_game(&a.game, 3); hearts_attach(&a, &u);
        assert(!du_get(&u, HV_PASS)->hidden);
        struct ra_case c = {.name = "hearts-pass", .default_w = HE_W, .default_h = HE_H, .min_w = HE_W, .min_h = HE_H,
                            .folder = folder, .check = he_check, .ctx = &a};
        failures += run(&c, &u, &pixels);
    }
    printf("resize-audit games failures=%d\n", failures);
    return failures ? 1 : 0;
}
