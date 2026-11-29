/* SPDX-License-Identifier: MIT
 * fx-duke3dperf round 3: desktop.cfg is saved only when an icon position or a
 * setting actually changed.
 *
 * Trial machine, boot 93 (Duke Nukem 3D in full screen): every shortcut
 * refresh re-laid the auto-arranged desktop icons and saved desktop.cfg
 * although nothing moved; each save is a temporary file, a rename and two
 * fsyncs (`desktop#59` storage barriers of 1536-3072 bytes, 400-853 ms each,
 * s2 1251/1257/1266 and 3555/3564/3572). Two causes, both checked here on the
 * production code:
 * 1. settings.c position_write removed and appended an icon's line even when
 *    its position was the same, so re-saving an unchanged layout in another
 *    order formatted a different text (the line order changed);
 * 2. every save request reached the writer (settings_memo.h now compares the
 *    formatted text with the text the file holds).
 * The shell side (shell.c icons_layout, no request for an unchanged layout)
 * is replayed through the production shell in desktop_arrange_test.h. */
#include "settings.h"
#include "settings_memo.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static struct ciuki_settings cfg, next;
static char text_a[CFG_TEXT_MAX], text_b[CFG_TEXT_MAX];

/* The desktop of the trial: 12 icons, auto-arranged on a 1024x768 grid. */
static const char *const names[] = {"My Computer", "My Documents", "Network Neighborhood", "Recycle Bin",
    "DUKE3D.lnk", "Setup.lnk", "Games", "Programs", "readme.txt", "notes.txt", "CiukiDOS.lnk", "Help.lnk"};
#define ICONS (sizeof(names) / sizeof(names[0]))
static void layout(struct ciuki_settings *s, const unsigned *order)
{
    /* icons_layout: every icon at its column-major cell, then the grid record. */
    for (unsigned k = 0; k < ICONS; k++) {
        unsigned i = order[k];
        CHECK(cfg_icon_move_at(s, names[i], 1024, 768, 8 + (int)(i / 7) * 75, 34 + (int)(i % 7) * 75));
    }
    CHECK(cfg_icon_grid_set_at(s, 1024, 768, 75, 75));
}

/* A save request in desktop.c settings_save, with the writer completing it. */
static unsigned writes;
static void save(struct cfg_save_memo *m, const struct ciuki_settings *s, int fail)
{
    static char text[CFG_TEXT_MAX];
    size_t n = cfg_format(s, text, sizeof(text));
    CHECK(n);
    if (cfg_save_memo_same(m, text, n)) { (void)cfg_save_memo_skip(m); return; }
    cfg_save_memo_submitted(m, text, n); writes++;
    cfg_save_memo_completed(m, fail);
}

int main(void)
{
    /* 1. position_write: an unchanged position keeps its line where it is. */
    static const unsigned forward[ICONS] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    static const unsigned sorted[ICONS] = {0, 1, 3, 2, 6, 7, 10, 4, 11, 9, 8, 5};   /* layout_order by name */
    cfg_defaults(&cfg);
    layout(&cfg, forward);
    size_t na = cfg_format(&cfg, text_a, sizeof(text_a));
    CHECK(na);
    next = cfg;
    layout(&next, sorted);
    size_t nb = cfg_format(&next, text_b, sizeof(text_b));
    CHECK(nb == na && !memcmp(text_a, text_b, na));
    CHECK(!strcmp(cfg.extra, next.extra));   /* what icons_layout compares */
    /* A real move changes the text, once. */
    CHECK(cfg_icon_move_at(&next, "readme.txt", 1024, 768, 158, 34 + 3 * 75));
    CHECK(strcmp(cfg.extra, next.extra));
    int x = 0, y = 0;
    CHECK(cfg_icon_position_at(&next, "readme.txt", 1024, 768, &x, &y) && x == 158 && y == 34 + 3 * 75);
    nb = cfg_format(&next, text_b, sizeof(text_b));
    CHECK(nb != na || memcmp(text_a, text_b, na));
    /* A file's line with another spelling of the same position (leading zero)
     * is rewritten once, then kept. */
    {
        static struct ciuki_settings parsed;
        static char file[CFG_TEXT_MAX];
        size_t n = cfg_format(&cfg, file, sizeof(file));
        char key[32]; snprintf(key, sizeof(key), "icon.1024x768.");
        char *at = strstr(file, key);
        CHECK(at);
        char *comma = strchr(at, ',');
        CHECK(comma && comma[1] != '0');
        memmove(comma + 2, comma + 1, strlen(comma + 1) + 1); comma[1] = '0'; n++;
        cfg_defaults(&parsed);
        CHECK(!cfg_parse(&parsed, file, n));
        static struct ciuki_settings again;
        again = parsed; layout(&again, sorted);
        CHECK(strcmp(again.extra, parsed.extra));          /* normalised once */
        parsed = again; layout(&again, forward);
        CHECK(!strcmp(again.extra, parsed.extra));         /* then unchanged */
    }

    /* 2. The memo: boot 93's links refreshes during play, before and after. */
    struct cfg_save_memo memo = {0};
    unsigned before = 0;
    for (unsigned refresh = 0; refresh < 6; refresh++) before++;   /* the old rule: one save per refresh */
    save(&memo, &cfg, 0);                                          /* the session's first save */
    CHECK(writes == 1);
    for (unsigned refresh = 0; refresh < 6; refresh++) {
        next = cfg; layout(&next, refresh & 1 ? sorted : forward);
        save(&memo, &next, 0);
    }
    printf("fx-duke3dperf r3 desktop.cfg: refreshes=6 writes_before=%u writes_after=%u skipped=%u\n",
           before, writes - 1, memo.skipped);
    CHECK(writes == 1 && memo.skipped == 6);
    /* A real change is written; going back is written too (the file holds the change). */
    next = cfg; CHECK(cfg_icon_move_at(&next, "notes.txt", 1024, 768, 233, 109));
    save(&memo, &next, 0); CHECK(writes == 2);
    save(&memo, &cfg, 0); CHECK(writes == 3);
    save(&memo, &cfg, 0); CHECK(writes == 3);
    /* A failed write forgets what the file holds: the same text is written again. */
    next.desktop_icons = !cfg.desktop_icons;
    save(&memo, &next, EIO); CHECK(writes == 4 && !memo.confirmed_valid);
    save(&memo, &next, 0); CHECK(writes == 5 && memo.confirmed_valid);
    /* A submit forgets the confirmed text until it completes. */
    {
        struct cfg_save_memo m = {0};
        size_t n = cfg_format(&cfg, text_a, sizeof(text_a)), n2 = cfg_format(&next, text_b, sizeof(text_b));
        cfg_save_memo_submitted(&m, text_a, n); cfg_save_memo_completed(&m, 0);
        CHECK(cfg_save_memo_same(&m, text_a, n));
        cfg_save_memo_submitted(&m, text_b, n2);
        CHECK(!cfg_save_memo_same(&m, text_a, n));          /* B may already be on disk */
        cfg_save_memo_completed(&m, 0);
        CHECK(cfg_save_memo_same(&m, text_b, n2) && !cfg_save_memo_same(&m, text_a, n));
        /* Another writer's text (a read that differs) forgets it; the same text keeps it. */
        cfg_save_memo_read(&m, text_b, n2); CHECK(cfg_save_memo_same(&m, text_b, n2));
        cfg_save_memo_read(&m, text_a, n); CHECK(!cfg_save_memo_same(&m, text_b, n2));
        /* A new session or profile forgets it. */
        cfg_save_memo_submitted(&m, text_b, n2); cfg_save_memo_completed(&m, 0);
        cfg_save_memo_forget(&m); CHECK(!cfg_save_memo_same(&m, text_b, n2));
        /* The skip record prints at 1, 2, 4, 8 skips. */
        unsigned printed = 0;
        for (unsigned i = 0; i < 16; i++) printed += cfg_save_memo_skip(&m) != 0;
        CHECK(printed == 5);
    }
    printf("PASS fx-duke3dperf settings memo (%u checks)\n", checks);
    return 0;
}
