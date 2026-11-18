/* SPDX-License-Identifier: MIT
 * fx-acctpics: libdeskui's account picture helper (icons.c account_picture.inc)
 * against the committed catalogue, linked with the icon reader alone.
 * usage: account_picture_test <catalogue> | account_picture_test --missing <empty folder> */
#define _POSIX_C_SOURCE 200809L
#include "deskui.h"
#include "accounts.h"   /* acct_picture_syntax, the account service's rule */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *const ids[DU_ACCOUNT_PICTURES] = {"dog.qoi", "cat.qoi", "horse.qoi", "fish.qoi", "butterfly.qoi", "duck.qoi",
    "sunflower.qoi", "leaf.qoi", "mountain.qoi", "guitar.qoi", "chess.qoi", "football.qoi", "car.qoi", "airplane.qoi", "balloon.qoi"};

static void catalogue(void)
{
    for (unsigned i = 0; i < DU_ACCOUNT_PICTURES; i++) {
        assert(!strcmp(du_account_picture_name(i), ids[i]) && du_account_picture_label(i)[0]);
        assert(du_account_picture_index(ids[i]) == (int)i && du_account_picture_syntax(ids[i]) && acct_picture_syntax(ids[i]));
    }
    assert(!du_account_picture_name(DU_ACCOUNT_PICTURES) && !du_account_picture_label(DU_ACCOUNT_PICTURES));
    assert(du_account_picture_index("gone.qoi") == -1 && du_account_picture_index(NULL) == -1);
    /* The toolkit's path rule is the account service's, except that the
     * empty name (the service's "default") is not a file to open. */
    static const char *const names[] = {"dog.qoi", "a/b.qoi", "a.b.c", "../x", "a/../b", "/abs", "a//b", ".hidden", "a/.b", "x..y",
        "trailing/", "sp ace", "semi;colon", "UPPER-case_1.QOI", "a\\b", "\xc3\xa9.qoi"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        assert(du_account_picture_syntax(names[i]) == acct_picture_syntax(names[i]));
    assert(acct_picture_syntax("") && !du_account_picture_syntax("") && !du_account_picture_syntax(NULL));
    char longest[97]; memset(longest, 'a', 96); longest[96] = 0;
    assert(!du_account_picture_syntax(longest) && !acct_picture_syntax(longest));
    puts("PASS account picture catalogue: 15 stable names and labels, the account service's path rule");
}

static void defaults(void)
{
    assert(!strcmp(du_account_picture_default(DU_ACCOUNT_UID_ADMINISTRATOR), "chess.qoi"));
    assert(!strcmp(du_account_picture_default(DU_ACCOUNT_UID_GUEST), "mountain.qoi"));
    static const char *const first[DU_ACCOUNT_PICTURES] = {"dog.qoi", "cat.qoi", "butterfly.qoi", "guitar.qoi", "fish.qoi",
        "sunflower.qoi", "horse.qoi", "football.qoi", "duck.qoi", "airplane.qoi", "leaf.qoi", "car.qoi", "balloon.qoi", "chess.qoi", "mountain.qoi"};
    unsigned seen = 0;
    for (unsigned k = 0; k < DU_ACCOUNT_PICTURES; k++) {
        const char *d = du_account_picture_default(1000 + k);
        assert(!strcmp(d, first[k]) && !strcmp(d, du_account_picture_default(1000 + k + DU_ACCOUNT_PICTURES)));
        seen |= 1u << du_account_picture_index(d);
    }
    assert(seen == (1u << DU_ACCOUNT_PICTURES) - 1);   /* the first 15 accounts all differ */
    for (uint32_t uid = 0; uid < 3000; uid++) assert(du_account_picture_index(du_account_picture_default(uid)) >= 0);
    assert(!strcmp(du_account_picture_resolve(NULL, 1000), "dog.qoi") && !strcmp(du_account_picture_resolve("", 1001), "cat.qoi"));
    assert(!strcmp(du_account_picture_resolve("../etc", 501), "mountain.qoi") && !strcmp(du_account_picture_resolve("car.qoi", 1000), "car.qoi"));
    puts("PASS account picture defaults: fixed built-ins, uid 1000.. through the catalogue, invalid names resolve to the default");
}

static uint32_t alpha(const struct du_icon *p, unsigned x, unsigned y) { return p->argb[y * p->size + x] >> 24; }
/* Representative sizes for every picture (one process keeps every decoded
 * size cached, at most 512 entries); every size 8..128 for two pictures. */
static void sizes(unsigned first, unsigned count, int every)
{
    static const unsigned picked[] = {8, 16, 22, 24, 30, 32, 40, 48, 56, 64, 72, 80, 96, 112, 128};
    unsigned checked = 0, n = every ? 121 : sizeof(picked) / sizeof(picked[0]);
    for (unsigned i = first; i < first + count; i++) for (unsigned k = 0; k < n; k++) {
        unsigned size = every ? 8 + k : picked[k];
        const struct du_icon *square = du_account_picture(ids[i], 0, size, 0);
        const struct du_icon *round = du_account_picture(ids[i], 0, size, DU_ACCOUNT_PICTURE_ROUND);
        assert(square && round && square->size == size && round->size == size && square != round);
        assert(du_account_picture(ids[i], 0, size, 0) == square);   /* cached, stable pointer */
        uint32_t lit = 0;
        for (unsigned k = 0; k < size * size; k++) { assert(alpha(square, k % size, k / size) == 255); lit |= square->argb[k] & 0xffffffu; }
        assert(lit);   /* not an empty picture */
        unsigned c = size / 2;
        assert(!alpha(round, 0, 0) && !alpha(round, size - 1, 0) && !alpha(round, 0, size - 1) && !alpha(round, size - 1, size - 1));
        assert(alpha(round, c, c) == 255 && alpha(round, c, 0) > 0 && alpha(round, 0, c) > 0);
        for (unsigned y = 0; y < size; y++) for (unsigned x = 0; x < size; x++) {
            assert(alpha(round, x, y) == alpha(round, size - 1 - x, y) && alpha(round, x, y) == alpha(round, x, size - 1 - y));
            assert((round->argb[y * size + x] & 0xffffffu) == (alpha(round, x, y) ? square->argb[y * size + x] & 0xffffffu : 0));
        }
        checked++;
    }
    assert(!du_account_picture(ids[0], 0, 7, 0) && !du_account_picture(ids[0], 0, 129, 0) && !du_account_picture(ids[0], 0, 32, 4));
    printf("PASS account picture sizes: %u picture/size pairs (%s), square and round, cached\n", checked, every ? "every size 8..128" : "15 sizes 8..128");
}

static void fallbacks(void)
{
    /* A chosen picture that left the catalogue shows the account's default. */
    assert(du_account_picture("gone.qoi", 1001, 48, 0) == du_account_picture("cat.qoi", 1001, 48, 0));
    assert(du_account_picture("../gone", 501, 48, 0) == du_account_picture("mountain.qoi", 0, 48, 0));
    assert(!du_account_picture("gone.qoi", 1001, 48, DU_ACCOUNT_PICTURE_EXACT));
    assert(du_account_picture("cat.qoi", 0, 48, DU_ACCOUNT_PICTURE_EXACT) == du_account_picture("cat.qoi", 0, 48, 0));
    /* The icon name serves the menus and dialogs through the icon reader. */
    for (unsigned s = 0; s < 4; s++) {
        static const unsigned icon_sizes[4] = {16, 22, 32, 48};
        char name[DU_ICON_ACCOUNT_NAME]; snprintf(name, sizeof(name), "%s%s", DU_ICON_ACCOUNT_PREFIX, "duck.qoi");
        const struct du_icon *icon = du_icon(name, icon_sizes[s]), *direct = du_account_picture("duck.qoi", 0, icon_sizes[s], 0);
        assert(icon && direct && icon->size == icon_sizes[s] && !memcmp(icon->argb, direct->argb, (size_t)icon->size * icon->size * 4));
    }
    puts("PASS account picture fallbacks: missing pictures show the uid's default, EXACT for the grid, account-picture: icon names");
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--missing")) {
        assert(!du_account_picture_root(argv[2]));
        for (unsigned i = 0; i < DU_ACCOUNT_PICTURES; i++) assert(!du_account_picture(ids[i], 0, 48, 0));
        assert(!du_account_picture(NULL, 1000, 32, 0) && du_account_picture_root("/elsewhere") == -1);
        puts("PASS account picture catalogue missing: no picture, the caller's letter fallback");
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--every-size")) {
        assert(!du_account_picture_root(argv[2]));
        sizes(0, 1, 1); sizes(13, 1, 1);
        return 0;
    }
    assert(argc == 2 && !du_account_picture_root(argv[1]));
    catalogue(); defaults(); sizes(0, DU_ACCOUNT_PICTURES, 0); fallbacks();
    return 0;
}
