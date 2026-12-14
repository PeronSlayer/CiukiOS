/* SPDX-License-Identifier: MIT
 * fx-explorerkeys: Files operated from the keyboard as Windows 98 Explorer, through the production controller
 * (apps/files/app.c, included for its control and command ids), model, worker and toolkit. Every key goes through
 * du_input as the window receives it. Sources of the expected behaviour: Windows 98 Resource Kit Appendix G
 * (wrkappg_1.htm, wrkappg_2.htm), Microsoft Windows 98 Keyboard Guide (cc751408: 1.6.1 View Control Keys, 1.6.2
 * Tree View Control Keys), Wine comctl32 listview.c/treeview.c (LISTVIEW_GetNextItem, LISTVIEW_KeySelection,
 * TREEVIEW_KeyDown). Fixtures: folders of 3, 2,000 and Italian long names with accents, a nested tree, My Computer,
 * Control Panel and Network Neighborhood; one folder held by a gate so keys arrive while it loads.
 *
 *   files_keys_test           runs every group and prints one PASS line per group */
#include "replay_base.h"
#include "fake_vfs.h"
#pragma clang diagnostic ignored "-Wunused-function"
#include "../../../apps/files/app.c"
#include "../../../apps/netshare/browse_view.h"
#include <assert.h>
#include <pthread.h>
/* Preserve the asynchronous entry before files_wait.h aliases the names. */
static int (*const files_setup_now)(struct files_app *,struct du_ui *,const struct fm_vfs *,const char *)=files_setup;
#include "files_wait.h"

static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760 * 520];
static uint64_t clock_ns = 1000000000ull;
#define KEY_A 0x1e
#define KEY_B 0x30
#define KEY_C 0x2e
#define KEY_D 0x20
#define KEY_E 0x12
#define KEY_F 0x21
#define KEY_G 0x22
#define KEY_H 0x23
#define KEY_L 0x26
#define KEY_P 0x19
#define KEY_R 0x13
#define KEY_T 0x14
#define KEY_U 0x16
#define KEY_V 0x2f
#define KEY_X 0x2d
#define KEY_Z 0x2c
#define KEY_F3 0x3d
#define KEY_F6 0x40
#define KP_STAR 0x37
#define KP_MINUS 0x4a
#define KP_PLUS 0x4e

/* ---- a gate in front of the fake VFS: a folder's listing waits until the test opens it ---- */
static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_cond = PTHREAD_COND_INITIALIZER;
static int gate_closed, gate_waiting;
static char gate_path[FM_PATH];
static struct fm_vfs gated_vfs;
static int gated_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    pthread_mutex_lock(&gate_lock);
    if (gate_closed && fm_same_path(path, gate_path)) {
        gate_waiting = 1; pthread_cond_broadcast(&gate_cond);
        while (gate_closed) pthread_cond_wait(&gate_cond, &gate_lock);
        gate_waiting = 0;
    }
    pthread_mutex_unlock(&gate_lock);
    return fake_vfs.list(ctx, path, flags, emit, arg);
}
static void gate_close(const char *path)
{ pthread_mutex_lock(&gate_lock); snprintf(gate_path, sizeof(gate_path), "%s", path); gate_closed = 1; pthread_mutex_unlock(&gate_lock); }
static void gate_wait_reached(void)
{
    struct timespec limit; clock_gettime(CLOCK_REALTIME, &limit); limit.tv_sec += 10;
    pthread_mutex_lock(&gate_lock);
    while (!gate_waiting) {
        int r = pthread_cond_timedwait(&gate_cond, &gate_lock, &limit);
        if (r) {
            struct files_worker *w = app.worker;
            fprintf(stderr, "gate timeout: busy %d pending %p result %p kind %d target %s revision %u loading %d reading %d\n", w->busy, (void *)w->pending, (void *)w->result,
                    w->result ? (int)w->result->kind : -1, w->result ? w->result->target : "", w->revision, app.loading, app.reading);
            if (w->result) fprintf(stderr, "result error %d\n", w->result->error);
        }
        assert(!r);
    }
    pthread_mutex_unlock(&gate_lock);
}
static void gate_open(void) { pthread_mutex_lock(&gate_lock); gate_closed = 0; pthread_cond_broadcast(&gate_cond); pthread_mutex_unlock(&gate_lock); }

/* ---- input as the window receives it ---- */
static void raw(unsigned type, unsigned code, int value)
{
    clock_ns += 10000000ull;
    struct ciuki_input_event e = {.type = type, .code = code, .value = value, .monotonic_ns = clock_ns};
    du_input(&ui, &e);
}
static void ev(unsigned type, unsigned code, int value) { raw(type, code, value); files_test_wait(&app); }
static void press(unsigned code) { ev(CIUKI_INPUT_KEY, code, 1); ev(CIUKI_INPUT_KEY, code, 0); }
static void chord(unsigned mod, unsigned code) { ev(CIUKI_INPUT_KEY, mod, 1); press(code); ev(CIUKI_INPUT_KEY, mod, 0); }
static void chord2(unsigned mod1, unsigned mod2, unsigned code) { ev(CIUKI_INPUT_KEY, mod1, 1); chord(mod2, code); ev(CIUKI_INPUT_KEY, mod1, 0); }
static void raw_key(unsigned code) { raw(CIUKI_INPUT_KEY, code, 1); raw(CIUKI_INPUT_KEY, code, 0); }
static void raw_chord(unsigned mod, unsigned code) { raw(CIUKI_INPUT_KEY, mod, 1); raw_key(code); raw(CIUKI_INPUT_KEY, mod, 0); }
/* Time passes (timers due run): the type-ahead timeout, the tree's keyboard browse delay. */
static void pause_ms(unsigned ms) { clock_ns += (uint64_t)ms * 1000000ull; du_tick(&ui, clock_ns); files_test_wait(&app); }
static void command_id(int id) { struct du_event e = {.type = DU_EV_ACTIVATE, .id = id}; files_event(&ui, &e, &app); }
static void job_wait(void)
{
    for (unsigned i = 0; app.job_active && i < 5000; i++) {
        struct du_event e = {.type = DU_EV_TICK, .id = T_JOB}; files_event(&ui, &e, &app);
        struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
    }
    files_test_wait(&app); assert(!app.job_active);
}

/* ---- recorders ---- */
static char opened[32][FM_PATH]; static unsigned open_count;
static char folders[8][FM_PATH]; static unsigned folder_count;
static char spawned[3][FM_PATH]; static unsigned spawn_count;
static int rec_shell_open(struct files_app *a, const char *path) { (void)a; if (open_count < 32) snprintf(opened[open_count], FM_PATH, "%s", path); open_count++; return 0; }
static int rec_folder_open(struct files_app *a, const char *path) { (void)a; if (folder_count < 8) snprintf(folders[folder_count], FM_PATH, "%s", path); folder_count++; return 0; }
static int rec_spawn(struct files_app *a, const char *program, char *const argv[])
{
    (void)a; spawn_count++;
    snprintf(spawned[0], FM_PATH, "%s", program); snprintf(spawned[1], FM_PATH, "%s", argv[0] && argv[1] ? argv[1] : "");
    snprintf(spawned[2], FM_PATH, "%s", argv[0] && argv[1] && argv[2] ? argv[2] : "");
    return 7;
}
static int network_view(struct files_app *a, struct ns_browser *v)
{
    (void)a; memset(v, 0, sizeof(*v)); strcpy(v->selected, "WORKGROUP");
    strcpy(v->peers[0].name, "ALPHA"); strcpy(v->peers[0].group, "WORKGROUP");
    strcpy(v->peers[1].name, "BETA"); strcpy(v->peers[1].group, "WORKGROUP");
    strcpy(v->groups[0].name, "WORKGROUP");
    return 0;
}

/* ---- fixtures ---- */
static const char *const italian[] = {
    "Èlite della città – relazione finale del progetto di ricerca.doc", "àncora nel porto di Genova.txt",
    "Perché sì.txt", "Però no.txt", "Più tardi.txt", "Università degli Studi di Bologna – Facoltà di Ingegneria.pdf",
    "Caffè e cornetto al bar della stazione.txt", "Così è (se vi pare).txt", "Lunedì mattina.txt", "Zucchero filato.txt"};
#define BIG 2000u
static void fixtures(void)
{
    fake_image_tree();
    fake_create("/Documents/Tre", FM_DIR);
    fake_file("/Documents/Tre/Alfa.txt", 11, 1); fake_file("/Documents/Tre/Beta.txt", 12, 2); fake_file("/Documents/Tre/Gamma.txt", 13, 3);
    fake_create("/Documents/Duemila", FM_DIR);
    /* 2,000 entries created in a shuffled order (the directory order is not the sorted one): 120 folders and 1,880
     * invoices, as a scanned-documents folder. */
    for (unsigned k = 0; k < BIG; k++) {
        unsigned i = (k * 1031u) % BIG; char p[FM_PATH];
        if (i < 120) { snprintf(p, sizeof(p), "/Documents/Duemila/Cartella %03u", i); fake_create(p, FM_DIR); }
        else { snprintf(p, sizeof(p), "/Documents/Duemila/Fattura n. %04u del 2024 - cliente Rossi S.p.A..pdf", i); fake_file(p, 64 + i % 50, (unsigned char)i); }
    }
    fake_create("/Documents/Italiano", FM_DIR);
    for (unsigned i = 0; i < sizeof(italian) / sizeof(*italian); i++) {
        char p[FM_PATH]; snprintf(p, sizeof(p), "/Documents/Italiano/%s", italian[i]); fake_file(p, 20 + i, (unsigned char)i);
    }
    static const char *const tree[] = {"/Documents/Albero", "/Documents/Albero/Primo livello", "/Documents/Albero/Primo livello/Secondo livello",
        "/Documents/Albero/Primo livello/Secondo livello/Terzo livello", "/Documents/Albero/Primo livello/Fratello", "/Documents/Albero/Altro ramo"};
    for (unsigned i = 0; i < sizeof(tree) / sizeof(*tree); i++) fake_create(tree[i], FM_DIR);
    fake_file("/Documents/Albero/Primo livello/nota.txt", 5, 1);
    fake_create("//ALPHA", FM_DIR); fake_create("//ALPHA/Giochi", FM_DIR);
}
static void start(const char *path)
{
    memset(&app, 0, sizeof(app)); du_init(&ui, pixels, 760, 520);
    gated_vfs = fake_vfs; gated_vfs.list = gated_list;
    assert(!files_setup(&app, &ui, &gated_vfs, path));
    app.shell_open = rec_shell_open; app.folder_open = rec_folder_open; app.spawn = rec_spawn; app.network_view = network_view;
    du_render(&ui);
    open_count = folder_count = spawn_count = 0;
}
static void finish(void) { files_destroy(&app); fake_assert_clean(); }
static struct du_widget *widget(int id) { return du_get(&ui, id); }
static struct du_widget *lv(void) { return widget(W_LIST); }
static int row(const char *name)
{ for (unsigned i = 0; i < app.model.count; i++) if (!strcmp(app.model.entries[i].name, name)) return (int)i; return -1; }
static unsigned selected(void) { return fm_selected(&app.model, NULL); }
static int only(unsigned i) { return selected() == 1 && app.model.entries[i].selected && app.model.active == i; }
/* The listing is shown fresh: nothing chosen, no focused item. */
static void visit(const char *path)
{
    assert(!files_navigate(&app, "/Programs")); assert(!files_navigate(&app, path));
    du_focus(&ui, W_LIST); files_update(&app); du_render(&ui);
    assert(!strcmp(app.model.path, path) && !selected() && (lv()->list_options & DU_LIST_NO_FOCUS));
}
/* du_list_row clips the item's cell to the list body: the item is fully visible when nothing was clipped (the cell
 * height of its view; List and Details rows are DU_ROW high). */
static int fully_visible(unsigned i)
{
    int cw = 0, ch = DU_ROW;
    if (du_list_cell(lv(), &cw, &ch)) ch = DU_ROW;
    struct du_rect r = du_list_row(lv(), i);
    return r.w > 0 && r.h >= ch;
}
static void view_to(int command) { command_id(command); files_update(&app); du_render(&ui); }

/* ---- 1. arrows, Home, End, Page keys in every view ---- */
static void view_case(const char *folder, int command, enum du_view view)
{
    visit(folder); view_to(command); assert(lv()->view == view && !selected() && (lv()->list_options & DU_LIST_NO_FOCUS));
    unsigned last = app.model.count - 1;
    /* Windows 98: a folder just opened has no focused item (no focus rectangle; Space has nothing to select); the
     * first arrow selects the first item. */
    press(DU_KEY_SPACE); assert(!selected() && (lv()->list_options & DU_LIST_NO_FOCUS));
    press(DU_KEY_DOWN); assert(only(0) && fully_visible(0) && !(lv()->list_options & DU_LIST_NO_FOCUS));
    if (view == DU_DETAILS) {
        press(DU_KEY_DOWN); assert(only(1));
        press(DU_KEY_UP); assert(only(0));
        press(DU_KEY_UP); assert(only(0));                      /* no item above: nothing changes */
        press(DU_KEY_RIGHT); press(DU_KEY_LEFT); assert(only(0)); /* no columns of items in Details */
        /* Columns wider than the window: Left and Right scroll a small amount, the focus and selection stay
         * (Keyboard Guide 1.6.1). */
        int width = lv()->columns[0].width; lv()->columns[0].width = 1600; du_render(&ui);
        int h0 = lv()->hscroll; press(DU_KEY_RIGHT); int h1 = lv()->hscroll; assert(h1 > h0 && h1 - h0 <= 32 && only(0));
        press(DU_KEY_RIGHT); assert(lv()->hscroll > h1 && only(0));
        press(DU_KEY_LEFT); press(DU_KEY_LEFT); assert(lv()->hscroll == h0 && only(0));
        press(DU_KEY_LEFT); assert(lv()->hscroll == h0 && only(0));                 /* at the left edge: nothing */
        lv()->columns[0].width = width; du_render(&ui);
    } else if (view == DU_LIST) {
        unsigned rows = 0; while (rows <= last && du_list_row(lv(), rows).x == du_list_row(lv(), 0).x) rows++;
        press(DU_KEY_DOWN); assert(only(1)); press(DU_KEY_UP); assert(only(0));
        if (rows <= last) { press(DU_KEY_RIGHT); assert(only(rows)); press(DU_KEY_LEFT); assert(only(0)); }
        else { press(DU_KEY_RIGHT); assert(only(0)); }          /* no next column: no move */
        press(DU_KEY_LEFT); assert(only(0));
    } else {
        unsigned cols = 0; while (cols <= last && du_list_row(lv(), cols).y == du_list_row(lv(), 0).y) cols++;
        assert(cols >= 1);
        press(DU_KEY_LEFT); assert(only(0)); press(DU_KEY_UP); assert(only(0));   /* first row and column: no move */
        if (cols > 1) { press(DU_KEY_RIGHT); assert(only(1)); press(DU_KEY_LEFT); assert(only(0)); }
        for (unsigned k = 1; k < cols; k++) press(DU_KEY_RIGHT);
        assert(only(cols - 1)); press(DU_KEY_RIGHT); assert(only(cols - 1));    /* end of the row: no wrap */
        if (cols <= last) {
            press(DU_KEY_DOWN); assert(only(cols - 1 + cols <= last ? 2 * cols - 1 : cols - 1));
            press(DU_KEY_HOME); press(DU_KEY_DOWN); assert(only(cols)); press(DU_KEY_UP); assert(only(0));
        }
    }
    press(DU_KEY_END); assert(only(last) && fully_visible(last));
    press(DU_KEY_HOME); assert(only(0) && fully_visible(0));
    /* Page Down: first the bottom visible item, again one screen further (Keyboard Guide 1.6.1). */
    press(DU_KEY_PGDN); unsigned first = app.model.active; assert(only(first) && fully_visible(first));
    if (last > 0) assert(first > 0);
    if (view == DU_DETAILS && first < last) assert(!fully_visible(first + 1));
    press(DU_KEY_PGDN); unsigned second = app.model.active; assert(only(second) && fully_visible(second));
    assert(second >= first && (second > first || second == last));
    if (view == DU_DETAILS && second < last) assert(second - first == first);   /* a screen: visible rows - 1 */
    press(DU_KEY_PGUP); unsigned third = app.model.active; assert(only(third) && fully_visible(third) && third <= second);
    if (view == DU_DETAILS && last > first) assert((int)third == lv()->scroll);   /* the top visible row */
    press(DU_KEY_PGUP); press(DU_KEY_PGUP); press(DU_KEY_PGUP);
    for (unsigned k = 0; k < 64 && app.model.active; k++) press(DU_KEY_PGUP);
    if (!only(0) || !fully_visible(0)) fprintf(stderr, "view %d %s: active %u selected %u scroll %d hscroll %d\n", view, folder, app.model.active, selected(), lv()->scroll, lv()->hscroll);
    assert(only(0) && fully_visible(0));
    /* Page Down in a folder just opened: the bottom item on the screen (Keyboard Guide 1.6.1), not the first. */
    visit(folder); assert(lv()->view == view);
    press(DU_KEY_PGDN); unsigned bottom = app.model.active; assert(only(bottom) && fully_visible(bottom) && bottom == first);
    visit(folder); press(DU_KEY_PGUP); assert(only(0));
}
static void views_tests(void)
{
    fixtures(); start("/Documents");
    static const struct { int command; enum du_view view; } views[] = {{C_ICONS, DU_ICONS}, {C_SMALL_ICONS, DU_SMALL}, {C_LIST, DU_LIST}, {C_DETAILS, DU_DETAILS}};
    for (unsigned v = 0; v < 4; v++) { view_case("/Documents/Tre", views[v].command, views[v].view); view_case("/Documents/Duemila", views[v].command, views[v].view); }
    assert(app.model.count == BIG);
    finish();
    puts("PASS fx-explorerkeys views: Large Icons, Small Icons, List, Details over 3 and 2,000 entries: first arrow selects the first item, rows/columns without wrap, Details Left/Right scroll, Home, End, Page keys to the visible edge then a screen, focused item scrolled into view");
}

/* ---- 2. focus and selection ---- */
static void selection_tests(void)
{
    fixtures(); start("/Documents"); visit("/Documents/Duemila"); view_to(C_DETAILS);
    press(DU_KEY_DOWN); chord(DU_KEY_LSHIFT, DU_KEY_DOWN); chord(DU_KEY_LSHIFT, DU_KEY_DOWN);
    assert(selected() == 3 && app.model.entries[0].selected && app.model.entries[2].selected && app.model.active == 2 && app.model.anchor == 0);
    chord(DU_KEY_LCTRL, DU_KEY_DOWN);   /* Ctrl moves the focus rectangle alone */
    assert(selected() == 3 && app.model.active == 3 && !app.model.entries[3].selected && lv()->active == 3);
    chord(DU_KEY_LCTRL, DU_KEY_SPACE); assert(selected() == 4 && app.model.entries[3].selected && app.model.anchor == 3);
    chord(DU_KEY_LCTRL, DU_KEY_SPACE); assert(selected() == 3 && !app.model.entries[3].selected);
    press(DU_KEY_SPACE); assert(only(3));                                  /* Space: one click on the focused item */
    chord(DU_KEY_LCTRL, DU_KEY_DOWN); chord(DU_KEY_LCTRL, DU_KEY_DOWN);
    chord(DU_KEY_LSHIFT, DU_KEY_SPACE); assert(selected() == 3 && app.model.entries[3].selected && app.model.entries[5].selected && app.model.active == 5);
    chord(DU_KEY_LCTRL, DU_KEY_DOWN); chord(DU_KEY_LCTRL, DU_KEY_DOWN); chord(DU_KEY_LCTRL, DU_KEY_SPACE);   /* 3..5 and 7 */
    chord2(DU_KEY_LCTRL, DU_KEY_LSHIFT, DU_KEY_DOWN);                    /* Ctrl+Shift adds the range from the anchor */
    assert(selected() == 5 && app.model.entries[7].selected && app.model.entries[8].selected && app.model.entries[4].selected);
    chord(DU_KEY_LSHIFT, DU_KEY_END); assert(selected() == BIG - 7 && app.model.entries[BIG - 1].selected && !app.model.entries[6].selected && fully_visible(BIG - 1));
    chord(DU_KEY_LSHIFT, DU_KEY_HOME); assert(selected() == 8 && app.model.entries[0].selected && app.model.active == 0 && fully_visible(0));
    press(DU_KEY_END); press(DU_KEY_DOWN); assert(only(BIG - 1));            /* nothing below: kept */
    chord(DU_KEY_LSHIFT, DU_KEY_PGUP); assert(selected() > 2 && app.model.entries[BIG - 1].selected && app.model.anchor == BIG - 1);
    chord(DU_KEY_LCTRL, KEY_A); assert(selected() == BIG);              /* Ctrl+A */
    chord(DU_KEY_LCTRL, DU_KEY_END); assert(selected() == BIG && app.model.active == BIG - 1 && fully_visible(BIG - 1));
    press(DU_KEY_DOWN); assert(selected() == BIG);                         /* at the end: the selection stays */
    press(DU_KEY_UP); assert(only(BIG - 2));
    /* Large Icons: Shift with arrows extends in the grid, Ctrl moves the focus. */
    visit("/Documents/Tre"); view_to(C_ICONS); press(DU_KEY_RIGHT); chord(DU_KEY_LSHIFT, DU_KEY_RIGHT);
    assert(selected() == 2 && app.model.active == 1); chord(DU_KEY_LCTRL, DU_KEY_RIGHT); assert(selected() == 2 && app.model.active == 2);
    finish();
    puts("PASS fx-explorerkeys selection: focus separate from selection (Ctrl+arrows), Shift ranges from the anchor, Ctrl+Shift adds, Space, Ctrl+Space toggle, Shift+Space, Shift+Home/End/PgUp, Ctrl+A, edges keep the selection");
}

/* ---- 3. type-ahead with accents ---- */
static void typeahead_tests(void)
{
    fixtures(); start("/Documents"); visit("/Documents/Italiano"); view_to(C_DETAILS);
    ui.input_layout = 1;   /* Italian keyboard: the è, à keys type the letters */
    press(0x1a /* è */); assert(only((unsigned)row(italian[0])) && fully_visible(app.model.active));
    pause_ms(1100); press(KEY_U); assert(only((unsigned)row(italian[5])));
    pause_ms(1100); press(KEY_P); press(KEY_E); press(KEY_R); press(KEY_C);   /* "perc" within the timeout */
    assert(only((unsigned)row("Perché sì.txt")));
    pause_ms(1100); press(KEY_P); assert(only((unsigned)row("Però no.txt")));   /* one letter again: the next item with it */
    press(KEY_P); assert(only((unsigned)row("Più tardi.txt")));
    press(KEY_P); assert(only((unsigned)row("Perché sì.txt")));                 /* and round */
    pause_ms(1100); press(0x28 /* à */); assert(only((unsigned)row(italian[1])));
    pause_ms(1100); press(KEY_L); assert(only((unsigned)row("Lunedì mattina.txt")));
    ui.input_layout = 0;
    visit("/Documents/Duemila"); press(KEY_F); press(0x1e); assert(only((unsigned)row("Fattura n. 0120 del 2024 - cliente Rossi S.p.A..pdf")));
    pause_ms(1100); press(KEY_C); assert(only(0) && !strcmp(app.model.entries[0].name, "Cartella 000"));
    finish();
    puts("PASS fx-explorerkeys type-ahead: accented Italian names (è, à) case-insensitively, a run of letters within the timeout, one letter cycling, 2,000 entries");
}

/* ---- 4. commands from the keyboard ---- */
static void commands_tests(void)
{
    fixtures(); start("/Documents"); view_to(C_DETAILS); visit("/Documents");
    /* Enter without a selection does nothing; with one opens it; Backspace returns with the folder left selected. */
    press(DU_KEY_ENTER); assert(!strcmp(app.model.path, "/Documents") && !open_count && !spawn_count);
    int albero = row("Albero"); fm_select(&app.model, (unsigned)albero, 0); files_update(&app);
    press(DU_KEY_ENTER); assert(!strcmp(app.model.path, "/Documents/Albero"));
    press(DU_KEY_BACKSPACE); assert(!strcmp(app.model.path, "/Documents") && only((unsigned)row("Albero")));
    chord(DU_KEY_LALT, DU_KEY_LEFT); assert(!strcmp(app.model.path, "/Documents/Albero"));
    chord(DU_KEY_LALT, DU_KEY_RIGHT); assert(!strcmp(app.model.path, "/Documents"));
    visit("/Documents/Tre"); press(DU_KEY_DOWN); press(DU_KEY_ENTER); assert(open_count == 1 && !strcmp(opened[0], "/Documents/Tre/Alfa.txt"));
    chord(DU_KEY_LCTRL, KEY_A); press(DU_KEY_ENTER); assert(open_count == 4 && !strcmp(opened[3], "/Documents/Tre/Gamma.txt"));
    /* Lead decision D2 (round 2): Enter opens every selected item, with no cap of our own (Windows 98 has none):
     * Ctrl+A in the 2,000-entry folder opens its 120 folders in their own windows and its 1,880 files, and the
     * window keeps its folder and its selection. */
    visit("/Documents/Duemila"); open_count = folder_count = 0;
    chord(DU_KEY_LCTRL, KEY_A); assert(selected() == BIG); press(DU_KEY_ENTER);
    assert(folder_count == 120 && open_count == BIG - 120 && !strcmp(app.model.path, "/Documents/Duemila") && selected() == BIG);
    assert(!strcmp(folders[0], "/Documents/Duemila/Cartella 000") && strstr(opened[0], "/Documents/Duemila/Fattura n. 0120 "));
    /* Shift+Up from the last item: exactly the two selected files open, nothing else. */
    visit("/Documents/Duemila"); open_count = folder_count = 0;
    press(DU_KEY_END); chord(DU_KEY_LSHIFT, DU_KEY_UP); assert(selected() == 2); press(DU_KEY_ENTER);
    assert(folder_count == 0 && open_count == 2);
    visit("/Documents/Tre"); open_count = 0;
    /* F2 renames in place; Esc cancels, Enter commits; Alt+Backspace undoes it (Keyboard Guide 1.1). */
    press(DU_KEY_HOME); press(DU_KEY_F2); assert(app.rename_index == 0 && du_focused(&ui) == W_RENAME);
    press(DU_KEY_ESC); assert(app.rename_index < 0 && fake_lookup("/Documents/Tre/Alfa.txt") >= 0 && du_focused(&ui) == W_LIST);
    press(DU_KEY_F2); du_set_text(widget(W_RENAME), "Alfabeto.txt"); press(DU_KEY_ENTER);
    assert(fake_lookup("/Documents/Tre/Alfabeto.txt") >= 0);
    command_id(C_REFRESH); files_test_wait(&app); assert(app.undo_available);
    chord(DU_KEY_LALT, DU_KEY_BACKSPACE); job_wait(); assert(fake_lookup("/Documents/Tre/Alfa.txt") >= 0 && fake_lookup("/Documents/Tre/Alfabeto.txt") < 0);
    /* F5 shows what changed on disk. */
    fake_file("/Documents/Tre/Delta.txt", 4, 4); assert(row("Delta.txt") < 0); press(DU_KEY_F5); assert(row("Delta.txt") >= 0);
    /* Ctrl+C, Ctrl+V into another folder, Ctrl+Z undoes the copy; Ctrl+X, Ctrl+V moves. */
    visit("/Documents/Tre"); press(DU_KEY_DOWN); chord(DU_KEY_LCTRL, KEY_C); assert(app.model.clipboard_count == 1);
    visit("/Documents/Albero"); chord(DU_KEY_LCTRL, KEY_V); job_wait(); assert(fake_lookup("/Documents/Albero/Alfa.txt") >= 0);
    chord(DU_KEY_LCTRL, KEY_Z); job_wait(); assert(fake_lookup("/Documents/Albero/Alfa.txt") < 0);
    visit("/Documents/Tre"); press(DU_KEY_END); chord(DU_KEY_LCTRL, KEY_X); visit("/Documents/Albero"); chord(DU_KEY_LCTRL, KEY_V); job_wait();
    assert(fake_lookup("/Documents/Albero/Gamma.txt") >= 0 && fake_lookup("/Documents/Tre/Gamma.txt") < 0);
    /* Delete asks (Recycle Bin), Esc keeps the file; Shift+Delete asks without the bin. */
    visit("/Documents/Tre"); press(DU_KEY_DOWN); press(DU_KEY_DELETE); assert(du_dialog_id(&ui) == D_DELETE && strstr(ui.dialog.text, "Recycle Bin"));
    press(DU_KEY_ESC); assert(!du_dialog_id(&ui) && fake_lookup("/Documents/Tre/Alfa.txt") >= 0);
    chord(DU_KEY_LSHIFT, DU_KEY_DELETE); assert(du_dialog_id(&ui) == D_DELETE && !strstr(ui.dialog.text, "Recycle Bin"));
    press(DU_KEY_ESC); assert(!du_dialog_id(&ui));
    /* Alt+Enter: Properties; Shift+F10 and the Application key: the item's shortcut menu. */
    chord(DU_KEY_LALT, DU_KEY_ENTER); job_wait(); assert(du_dialog_id(&ui) == D_PROPERTIES); press(DU_KEY_ESC); assert(!du_dialog_id(&ui));
    chord(DU_KEY_LSHIFT, DU_KEY_F10); assert(ui.popup && app.popup_count > 3); press(DU_KEY_ESC); assert(!ui.popup);
    press(DU_KEY_MENU); assert(ui.popup); press(DU_KEY_ESC); assert(!ui.popup && du_focused(&ui) == W_LIST);
    /* F3 and Ctrl+F: Find. */
    spawn_count = 0; press(KEY_F3); assert(spawn_count == 1 && !strcmp(spawned[0], "/Programs/files") && !strcmp(spawned[1], "find:/Documents/Tre"));
    chord(DU_KEY_LCTRL, KEY_F); assert(spawn_count == 2 && !strcmp(spawned[1], "find:/Documents/Tre"));
    finish();
    /* F4: the address list, a second F4 returns; F6 and Tab cycle the panes, Shift reverses. */
    fixtures(); start("/Documents"); du_focus(&ui, W_LIST);
    press(DU_KEY_F4); assert(ui.combo_open == widget(W_ADDRESS) && du_focused(&ui) == W_ADDRESS);
    press(DU_KEY_F4); assert(!ui.combo_open && du_focused(&ui) == W_LIST);
    int order[8]; unsigned n = 0;
    for (unsigned k = 0; k < 8; k++) { press(DU_KEY_TAB); order[n++] = du_focused(&ui); if (order[n - 1] == W_LIST) break; }
    assert(order[n - 1] == W_LIST && n >= 3);
    int seen_tree = 0, seen_address = 0;
    for (unsigned k = 0; k < n; k++) { seen_tree |= order[k] == W_TREE; seen_address |= order[k] == W_ADDRESS; assert(order[k] == W_LIST || order[k] == W_TREE || order[k] == W_ADDRESS || order[k] == W_PLACES || order[k] == W_BAR); }
    assert(seen_tree && seen_address);
    for (unsigned k = 0; k < n; k++) { press(KEY_F6); assert(du_focused(&ui) == order[k]); }                       /* F6: the same cycle */
    for (unsigned k = n - 1; k > 0; k--) { chord(DU_KEY_LSHIFT, DU_KEY_TAB); assert(du_focused(&ui) == order[k - 1]); }
    finish();
    /* Ctrl/Shift drag semantics (RK Appendix G): Ctrl copies, Shift moves, Ctrl+Shift links; the same drive moves,
     * another drive copies. */
    assert(fm_drop_effect('C', 'C', 0, FM_EFFECTS) == FM_EFFECT_MOVE && fm_drop_effect('C', 'D', 0, FM_EFFECTS) == FM_EFFECT_COPY);
    assert(fm_drop_effect('C', 'C', FM_KEY_CTRL, FM_EFFECTS) == FM_EFFECT_COPY && fm_drop_effect('C', 'D', FM_KEY_SHIFT, FM_EFFECTS) == FM_EFFECT_MOVE);
    assert(fm_drop_effect('C', 'C', FM_KEY_CTRL | FM_KEY_SHIFT, FM_EFFECTS) == FM_EFFECT_LINK);
    puts("PASS fx-explorerkeys commands: Enter (none, one, several, all 2,000 with no cap), Backspace selects the folder left, Alt+Left/Right, F2 with Esc and Enter, Alt+Backspace and Ctrl+Z undo, F5, Ctrl+C/X/V, Delete and Shift+Delete, Alt+Enter, Shift+F10, Application key, F3, Ctrl+F, F4 twice, Tab/Shift+Tab/F6 over the panes, Ctrl/Shift drag effects");
}

/* ---- 5. the folder tree ---- */
static int node(const char *path) { for (unsigned i = 0; i < app.tree_count; i++) if (!strcmp(app.tree[i].path, path)) return (int)i; return -1; }
static unsigned tree_active(void) { return widget(W_TREE)->active; }
static void tree_tests(void)
{
    fixtures(); start("/Documents/Albero"); du_focus(&ui, W_TREE); files_update(&app); du_render(&ui);
    int albero = node("/Documents/Albero"); assert(albero >= 0 && (int)tree_active() == albero);
    if (app.tree[albero].expanded) { press(DU_KEY_LEFT); assert(!app.tree[node("/Documents/Albero")].expanded); }
    press(DU_KEY_RIGHT); albero = node("/Documents/Albero"); assert(app.tree[albero].expanded && (int)tree_active() == albero);   /* opens the branch */
    press(DU_KEY_RIGHT); assert(!strcmp(app.tree[tree_active()].path, "/Documents/Albero/Altro ramo"));                      /* then its first item */
    /* A keyboard move browses once the keys pause; a run of arrows opens only the last folder. */
    assert(!strcmp(app.model.path, "/Documents/Albero") && app.tree_nav_pending);
    press(DU_KEY_DOWN); assert(!strcmp(app.tree[tree_active()].path, "/Documents/Albero/Primo livello") && !strcmp(app.model.path, "/Documents/Albero"));
    pause_ms(700); assert(!strcmp(app.model.path, "/Documents/Albero/Primo livello") && !app.tree_nav_pending);
    int primo = node("/Documents/Albero/Primo livello"); assert((int)tree_active() == primo);
    press(KP_STAR); pause_ms(10);   /* keypad *: everything below */
    assert(node("/Documents/Albero/Primo livello/Secondo livello/Terzo livello") >= 0 && app.tree[node("/Documents/Albero/Primo livello/Secondo livello")].expanded);
    press(KP_MINUS); assert(!app.tree[node("/Documents/Albero/Primo livello")].expanded && node("/Documents/Albero/Primo livello/Fratello") < 0);
    press(KP_PLUS); assert(app.tree[node("/Documents/Albero/Primo livello")].expanded && node("/Documents/Albero/Primo livello/Fratello") >= 0);
    /* + expands back to the state it had (Keyboard Guide 1.6.2): the branch * opened below is open again. */
    assert(node("/Documents/Albero/Primo livello/Secondo livello/Terzo livello") >= 0);
    press(DU_KEY_LEFT); assert(!app.tree[node("/Documents/Albero/Primo livello")].expanded && (int)tree_active() == node("/Documents/Albero/Primo livello"));
    press(DU_KEY_LEFT); assert((int)tree_active() == node("/Documents/Albero"));   /* collapsed: to the parent */
    pause_ms(700); assert(!strcmp(app.model.path, "/Documents/Albero"));
    press(DU_KEY_DOWN); press(DU_KEY_DOWN); pause_ms(700); assert(!strcmp(app.model.path, "/Documents/Albero/Primo livello"));
    press(DU_KEY_BACKSPACE); assert((int)tree_active() == node("/Documents/Albero")); pause_ms(700); assert(!strcmp(app.model.path, "/Documents/Albero"));
    /* Enter browses at once. */
    press(DU_KEY_DOWN); press(DU_KEY_ENTER); assert(!strcmp(app.model.path, "/Documents/Albero/Altro ramo") && !app.tree_nav_pending);
    press(DU_KEY_HOME); assert(tree_active() == 0); press(DU_KEY_END); assert(tree_active() == app.tree_count - 1); pause_ms(700);
    press(DU_KEY_HOME); pause_ms(700);
    /* Typing: the next folder starting with the letters. */
    press(KEY_A); press(KEY_L); press(KEY_B); assert(!strcmp(app.tree[tree_active()].name, "Albero")); pause_ms(700);
    /* Ctrl with the navigation keys scrolls without moving the selection. */
    unsigned active = tree_active(); int scroll = widget(W_TREE)->scroll;
    chord(DU_KEY_LCTRL, DU_KEY_PGDN); chord(DU_KEY_LCTRL, DU_KEY_DOWN); assert(tree_active() == active && widget(W_TREE)->scroll >= scroll);
    chord(DU_KEY_LCTRL, DU_KEY_HOME); assert(tree_active() == active && widget(W_TREE)->scroll == 0);
    press(DU_KEY_PGDN); assert(tree_active() > active); pause_ms(700);
    finish();
    puts("PASS fx-explorerkeys tree: Right expands then goes to the first child, Left collapses then goes to the parent, keypad * + (back to the opened state) -, Backspace, Home, End, Page Down, typing, Ctrl+keys scroll, keyboard choices browsed after a pause and Enter at once");
}

/* ---- 6. menus: mnemonics, accelerators, enable rules ---- */
static int menu_item(unsigned menu, int id)
{
    const struct du_menu *m = &ui.menus[menu];
    for (unsigned i = 0; i < m->count; i++) if (m->items[i].id == id && !(m->items[i].flags & DU_ITEM_SEPARATOR)) return (int)i;
    return -1;
}
static int enabled(unsigned menu, int id) { int i = menu_item(menu, id); assert(i >= 0); return !(ui.menus[menu].items[i].flags & DU_ITEM_DISABLED); }
static unsigned mnemonic_of(const char *label) { const char *p = strchr(label, '&'); return p && p[1] ? (unsigned)(p[1] | 0x20) : 0; }
static void menus_tests(void)
{
    fixtures(); start("/Documents/Tre"); du_focus(&ui, W_LIST);
    static const unsigned titles[] = {KEY_F, KEY_E, KEY_V, KEY_G, KEY_A, KEY_T, KEY_H};
    assert(ui.menu_count == 7);
    for (unsigned m = 0; m < 7; m++) {
        chord(DU_KEY_LALT, titles[m]); assert(ui.menu == (int)m); press(DU_KEY_ESC); press(DU_KEY_ESC); assert(ui.menu < 0);
        /* each item of a menu has its own mnemonic */
        const struct du_menu *menu = &ui.menus[m];
        for (unsigned i = 0; i < menu->count; i++) for (unsigned j = i + 1; j < menu->count; j++) {
            if ((menu->items[i].flags | menu->items[j].flags) & DU_ITEM_SEPARATOR) continue;
            unsigned a = mnemonic_of(menu->items[i].label), b = mnemonic_of(menu->items[j].label);
            if (a && a == b) { fprintf(stderr, "menu %u: '%s' and '%s' share a mnemonic\n", m, menu->items[i].label, menu->items[j].label); assert(0); }
        }
    }
    /* Windows 98 Explorer accelerators */
    static const struct { unsigned menu; int id; unsigned key, modifiers; } accel[] = {
        {0, C_DELETE, DU_KEY_DELETE, 0}, {0, C_RENAME, DU_KEY_F2, 0}, {0, C_PROPERTIES, DU_KEY_ENTER, DU_ALT}, {0, C_CLOSE, DU_KEY_F4, DU_ALT},
        {1, FILES_UNDO, KEY_Z, DU_CTRL}, {1, C_CUT, KEY_X, DU_CTRL}, {1, C_COPY, KEY_C, DU_CTRL}, {1, C_PASTE, KEY_V, DU_CTRL}, {1, C_SELECT_ALL, KEY_A, DU_CTRL},
        {2, C_REFRESH, DU_KEY_F5, 0}, {3, C_BACK, DU_KEY_LEFT, DU_ALT}, {3, C_FORWARD, DU_KEY_RIGHT, DU_ALT}, {5, C_GOTO, KEY_G, DU_CTRL}};
    for (unsigned k = 0; k < sizeof(accel) / sizeof(*accel); k++) {
        int i = menu_item(accel[k].menu, accel[k].id); assert(i >= 0);
        assert(ui.menus[accel[k].menu].items[i].key == accel[k].key && ui.menus[accel[k].menu].items[i].modifiers == accel[k].modifiers);
    }
    /* A menu chosen with its mnemonics: Edit > Select All, View > Large Icons, View > Details. */
    chord(DU_KEY_LALT, KEY_E); press(KEY_A); assert(ui.menu < 0 && selected() == 3);
    chord(DU_KEY_LALT, KEY_V); press(0x22 /* G */); assert(lv()->view == DU_ICONS);
    chord(DU_KEY_LALT, KEY_V); press(KEY_D); assert(lv()->view == DU_DETAILS);
    /* Enable rules for the selection (Windows 98: commands that need a selection are unavailable without one). */
    visit("/Documents/Tre");
    assert(!enabled(0, C_OPEN) && !enabled(0, C_DELETE) && !enabled(0, C_RENAME) && !enabled(1, C_CUT) && !enabled(1, C_COPY) && !enabled(0, FILES_SHORTCUT));
    assert(enabled(0, C_PROPERTIES) && enabled(1, C_SELECT_ALL) && enabled(0, C_NEW_MENU));
    press(DU_KEY_DELETE); assert(!du_dialog_id(&ui));   /* a disabled accelerator does nothing */
    press(DU_KEY_DOWN); assert(enabled(0, C_OPEN) && enabled(0, C_DELETE) && enabled(0, C_RENAME) && enabled(1, C_CUT) && enabled(1, C_COPY));
    chord(DU_KEY_LSHIFT, DU_KEY_DOWN); assert(!enabled(0, C_RENAME) && enabled(0, C_DELETE));
    assert(!enabled(1, C_PASTE)); chord(DU_KEY_LCTRL, KEY_C); assert(enabled(1, C_PASTE));
    /* My Computer and Control Panel: their objects are not files. */
    assert(!files_navigate(&app, FM_COMPUTER)); press(DU_KEY_DOWN);
    assert(!enabled(0, C_DELETE) && !enabled(0, C_RENAME) && !enabled(1, C_CUT) && !enabled(1, C_COPY) && !enabled(1, C_PASTE) && !enabled(0, C_NEW_MENU));
    assert(!files_navigate(&app, FM_CONTROL)); press(DU_KEY_DOWN); assert(selected() == 1);
    assert(!enabled(0, C_DELETE) && !enabled(0, C_RENAME) && !enabled(1, C_CUT) && !enabled(1, C_COPY) && !enabled(1, C_PASTE) && !enabled(0, C_NEW_MENU) && enabled(0, C_OPEN));
    press(DU_KEY_DELETE); press(DU_KEY_F2); assert(!du_dialog_id(&ui) && app.rename_index < 0);
    /* The Recycle Bin has its own File menu (Restore, Empty Recycle Bin, Delete, Properties, Close). */
    assert(!files_navigate(&app, FM_RECYCLE)); assert(menu_item(0, C_RESTORE) >= 0 && menu_item(0, C_EMPTY_BIN) >= 0);
    finish();
    puts("PASS fx-explorerkeys menus: Alt+F/E/V/G/A/T/H open the seven menus, every menu's mnemonics distinct, Windows 98 accelerators, mnemonic commands, enable rules for no/one/several selected items, My Computer, Control Panel, Recycle Bin");
}

/* ---- 6b. every menu command from the keyboard: Alt+menu letter, then the item's mnemonic ---- */
static int last_activate; static unsigned activations;
static void recording_event(struct du_ui *u, const struct du_event *e, void *arg)
{
    if (e->type == DU_EV_ACTIVATE) { last_activate = e->id; activations++; }
    files_event(u, e, arg);
}
static unsigned letter_key(unsigned c)
{
    static const unsigned char scan[26] = {0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                                           0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c};
    return c >= 'a' && c <= 'z' ? scan[c - 'a'] : 0;
}
/* The window is put back to a plain state: dialogs, menus, the rename box and jobs closed. */
static void settle(void)
{
    for (unsigned k = 0; k < 8 && (du_dialog_id(&ui) || ui.popup || ui.menu >= 0 || app.rename_index >= 0 || app.job_active || ui.combo_open); k++) {
        if (app.job_active) job_wait();
        if (du_dialog_id(&ui) || ui.popup || ui.menu >= 0 || app.rename_index >= 0 || ui.combo_open) press(DU_KEY_ESC);
    }
}
static void menu_sweep_tests(void)
{
    static const unsigned titles[] = {KEY_F, KEY_E, KEY_V, KEY_G, KEY_A, KEY_T, KEY_H};
    unsigned ran = 0;
    for (unsigned scene = 0; scene < 3; scene++) {
        /* Scenes: a file folder with a file selected, the same with nothing selected, My Computer with C: selected. */
        for (unsigned m = 0; m < 7; m++) for (unsigned i = 0; ; i++) {
            if (!i) fixtures();   /* once per menu: a command may add a file (Create Shortcut); the first row stays Alfa.txt */
            start(scene == 2 ? FM_COMPUTER : "/Documents/Tre"); du_focus(&ui, W_LIST); files_update(&app);
            if (scene != 1) press(DU_KEY_DOWN);
            du_render(&ui);
            if (i >= ui.menus[m].count) { finish(); break; }
            struct du_menu_item item = ui.menus[m].items[i];
            unsigned letter = item.label ? mnemonic_of(item.label) : 0;
            if ((item.flags & (DU_ITEM_SEPARATOR | DU_ITEM_SUBMENU | DU_ITEM_DISABLED)) || !letter_key(letter)) { finish(); continue; }
            ui.event = recording_event; last_activate = 0; activations = 0;
            chord(DU_KEY_LALT, titles[m]); assert(ui.menu == (int)m);
            press(letter_key(letter));
            if (last_activate != item.id || activations != 1 || ui.menu >= 0) {
                fprintf(stderr, "menu %u item '%s' (id %d): activated %d (%u), menu %d\n", m, item.label, item.id, last_activate, activations, ui.menu);
                assert(0);
            }
            settle();
            assert(!du_dialog_id(&ui) && !ui.popup && ui.menu < 0);
            ran++;
            finish();
        }
    }
    assert(ran >= 60);
    printf("PASS fx-explorerkeys menu sweep: %u enabled commands of File, Edit, View, Go, Favorites, Tools and Help run from Alt+menu letter and their mnemonic (a file folder with and without a selection, My Computer)\n", ran);
}

/* ---- 7. My Computer, Control Panel, Network Neighborhood behave as folders ---- */
static void namespace_tests(void)
{
    fixtures(); start(FM_COMPUTER); du_focus(&ui, W_LIST); files_update(&app);
    assert(lv()->list_options & DU_LIST_NO_FOCUS);
    press(DU_KEY_DOWN); assert(only(0)); press(DU_KEY_END); assert(only(app.model.count - 1)); press(DU_KEY_HOME); assert(only(0));
    int c = row("C:"), panel = row("Control Panel"); assert(c >= 0 && panel >= 0);
    /* The displayed names are searched; a letter the current item starts with goes to the next item with it. */
    press(DU_KEY_HOME); press(KEY_C); assert(only((unsigned)panel)); pause_ms(1100);
    press(KEY_C); assert(only((unsigned)c));
    press(DU_KEY_ENTER); assert(!strcmp(app.model.path, "/"));
    press(DU_KEY_BACKSPACE); assert(!app.model.path[0] && only((unsigned)row("C:")));     /* back in My Computer, C: chosen */
    press(DU_KEY_BACKSPACE); assert(at_desktop(app.model.path));                          /* the Desktop, My Computer chosen */
    assert(selected() == 1 && fm_entry_shell(&app.model, app.model.active) && !fm_entry_shell(&app.model, app.model.active)->target[0]);
    press(DU_KEY_ENTER); assert(!app.model.path[0]);
    /* Control Panel: arrows, letters, Enter starts the applet, Alt+Enter, Backspace. */
    assert(!files_navigate(&app, FM_CONTROL)); du_focus(&ui, W_LIST); files_update(&app); assert(app.model.count >= 10);
    press(DU_KEY_DOWN); assert(only(0)); press(DU_KEY_DOWN); assert(only(1));
    press(KEY_D); assert(!strncmp(app.model.entries[app.model.active].name, "D", 1));
    unsigned spawns = spawn_count; press(DU_KEY_ENTER); assert(spawn_count == spawns + 1 && !strcmp(spawned[0], "/Programs/control"));
    press(DU_KEY_F5); assert(!strcmp(app.model.path, FM_CONTROL) && app.model.count >= 10);
    press(DU_KEY_BACKSPACE); assert(strcmp(app.model.path, FM_CONTROL));
    /* Network Neighborhood: computers as rows; Enter opens one, Backspace returns to it. */
    assert(!files_navigate(&app, FM_NETWORK)); du_focus(&ui, W_LIST); files_update(&app);
    int alpha = row("ALPHA"); assert(alpha >= 0);
    press(DU_KEY_DOWN); assert(only(0)); press(KEY_A); assert(only((unsigned)alpha));
    press(DU_KEY_ENTER); assert(!strcmp(app.model.path, "//ALPHA") && row("Giochi") >= 0);
    press(DU_KEY_BACKSPACE); assert(!strcmp(app.model.path, FM_NETWORK) && only((unsigned)row("ALPHA")));
    chord(DU_KEY_LSHIFT, DU_KEY_F10); assert(ui.popup); press(DU_KEY_ESC);
    finish();
    puts("PASS fx-explorerkeys namespace: My Computer, the Desktop, Control Panel and Network Neighborhood take arrows, Home/End, letters, Enter, F5, Backspace (the object left chosen) and Shift+F10 as folders");
}

/* ---- 8. keys while a folder loads ---- */
static void loading_tests(void)
{
    fixtures(); start("/Documents"); view_to(C_DETAILS); du_focus(&ui, W_LIST); files_update(&app);
    gate_close("/Documents/Italiano");
    int italiano = row("Italiano"); fm_select(&app.model, (unsigned)italiano, 0); files_update(&app);
    raw_key(DU_KEY_ENTER);
    gate_wait_reached();
    assert(app.loading && !strcmp(app.model.path, "/Documents"));
    raw_key(DU_KEY_DOWN); raw_key(DU_KEY_DOWN); raw_key(KEY_L);   /* typed before the rows came */
    assert(app.held_count == 3);
    raw_key(KEY_F6); assert(du_focused(&ui) != W_LIST); raw(CIUKI_INPUT_KEY, DU_KEY_LSHIFT, 1); raw_key(KEY_F6); raw(CIUKI_INPUT_KEY, DU_KEY_LSHIFT, 0);
    assert(du_focused(&ui) == W_LIST && app.held_count == 3);                    /* the panes answer at once */
    gate_open(); files_test_wait(&app); du_render(&ui);
    assert(!strcmp(app.model.path, "/Documents/Italiano") && !app.held_count);
    assert(only((unsigned)row("Lunedì mattina.txt")) && fully_visible(app.model.active));
    /* Back while the next folder loads goes back from that folder, as it is applied once the folder shows. */
    gate_close("/Documents/Albero"); assert(!files_navigate(&app, "/Documents")); du_focus(&ui, W_LIST);
    int albero = row("Albero"); fm_select(&app.model, (unsigned)albero, 0); files_update(&app);
    raw_key(DU_KEY_ENTER); gate_wait_reached(); raw_chord(DU_KEY_LALT, DU_KEY_LEFT); assert(app.held_count == 1);
    gate_open(); files_test_wait(&app);
    assert(!strcmp(app.model.path, "/Documents") && app.model.history_count >= 2 && !strcmp(app.model.history[app.model.history_at + 1], "/Documents/Albero"));
    /* Lead decision 2026-11-30: no cap of ours below Windows' queue bound. 300 Down keys typed while the 2,000-entry
     * folder loads are all held (the buffer grows past its first 64) and replayed: the first selects the first row (no
     * focused item yet), the other 299 move down. */
    gate_close("/Documents/Duemila"); assert(!files_navigate(&app, "/Documents")); du_focus(&ui, W_LIST);
    int duemila = row("Duemila"); fm_select(&app.model, (unsigned)duemila, 0); files_update(&app);
    raw_key(DU_KEY_ENTER); gate_wait_reached();
    for (int i = 0; i < 300; i++) raw_key(DU_KEY_DOWN);
    assert(app.held_count == 300 && app.held_cap >= 300 && !app.held_dropped);
    gate_open(); files_test_wait(&app); du_render(&ui);
    assert(!strcmp(app.model.path, "/Documents/Duemila") && !app.held_count && only(299u));
    assert(!files_navigate(&app, "/Documents")); du_focus(&ui, W_LIST);
    /* A folder that fails to load drops the keys held for it. */
    gate_close("/Documents/Tre"); albero = row("Tre"); fm_select(&app.model, (unsigned)albero, 0); files_update(&app);
    raw_key(DU_KEY_ENTER); gate_wait_reached(); raw_key(DU_KEY_DOWN); raw_key(DU_KEY_ENTER); assert(app.held_count == 2);
    for (int i = 0; i < FAKE_NODES; i++) if (fake_nodes[i].live && fm_beneath(fake_nodes[i].path, "/Documents/Tre")) fake_nodes[i].live = 0;
    gate_open(); files_test_wait(&app);
    assert(!app.held_count && !open_count && !strcmp(app.model.path, "/Documents"));
    if (du_dialog_id(&ui)) press(DU_KEY_ESC);
    finish();
    puts("PASS fx-explorerkeys loading: keys for the rows typed while a folder loads apply to its rows in order (arrows, type-ahead), panes answer at once, Alt+Left waits for the folder, a failed load drops them");
}

/* A physical optical query is held independently of the listing worker. */
static int optical_calls;
static int optical_state(struct ciuki_media_state *state)
{
    memset(state,0,sizeof(*state)); state->type[3]=CIUKI_MEDIA_OPTICAL;
    state->removable_mask=1u<<3; state->generation[3]=17; return 0;
}
static int blocked_optical_space(unsigned d,struct ciuki_media_space *sp)
{
    if (d==3) {
        pthread_mutex_lock(&gate_lock); optical_calls++; gate_waiting=1; pthread_cond_broadcast(&gate_cond);
        while (gate_closed) pthread_cond_wait(&gate_cond,&gate_lock);
        gate_waiting=0; pthread_mutex_unlock(&gate_lock);
    }
    memset(sp,0,sizeof(*sp)); sp->cluster_bytes=4096; sp->total_clusters=1000; return 0;
}
static void stfiles_optical_local(void)
{
    fixtures(); fake_create("/mnt/d",FM_DIR);
    gate_close("optical"); optical_calls=0;
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    app.media_read=optical_state; app.media_space=blocked_optical_space;
    assert(!files_setup_now(&app,&ui,&fake_vfs,"/Documents/Tre"));
    for (unsigned i=0;i<3000 && !app.listed;i++) {
        struct du_event e={.type=DU_EV_TICK,.id=3}; files_event_now(&ui,&e,&app);
        struct timespec t={.tv_nsec=1000000}; nanosleep(&t,NULL);
    }
    assert(app.listed && app.model.count==3 && !strcmp(app.model.path,"/Documents/Tre"));
    /* fx-integ13v: fx-uiperf publishes the rows before its SCAN_TREE.
     * Keep dispatching the real UI completions: applying that deferred
     * tree submits optical discovery. Blocking the UI here would strand
     * the tree result, rather than test whether optical I/O blocks rows. */
    for (unsigned i=0;i<3000;i++) {
        pthread_mutex_lock(&gate_lock); int waiting=gate_waiting; pthread_mutex_unlock(&gate_lock);
        if (waiting) break;
        struct du_event e={.type=DU_EV_TICK,.id=3}; files_event_now(&ui,&e,&app);
        struct timespec t={.tv_nsec=1000000}; nanosleep(&t,NULL);
    }
    /* The discovery still reaches the closed gate after rows were published. */
    gate_wait_reached(); assert(optical_calls==1 && gate_closed);
    gate_open(); files_test_wait(&app); assert(app.volume_spaces[3].known==3); finish();
    /* A second resident window consumes the completed discovery, including
     * its generation, before its first Computer rows. No optical call. */
    unsigned calls=(unsigned)optical_calls;
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    app.media_read=optical_state; app.media_space=blocked_optical_space;
    assert(!files_setup_now(&app,&ui,&fake_vfs,FM_COMPUTER));
    for (unsigned i=0;i<3000 && !app.listed;i++) {
        struct du_event e={.type=DU_EV_TICK,.id=3}; files_event_now(&ui,&e,&app);
        struct timespec t={.tv_nsec=1000000}; nanosleep(&t,NULL);
    }
    assert(app.listed && app.volume_spaces[3].known==3 && app.volume_spaces[3].generation==17);
    pthread_mutex_lock(&gate_lock); assert((unsigned)optical_calls==calls); pthread_mutex_unlock(&gate_lock);
    files_test_wait(&app); finish();
    puts("PASS fx-u13stfiles local rows publish while physical optical discovery is blocked; next window uses discovered counters");
}

/* The native root exposes physical directories; /Documents is a lookup
 * view, absent from its parent's enumeration (fm_canonical's same rule). */
static int alias_emit(const char *name,const struct fm_meta *meta,void *arg)
{
    struct { fm_emit emit; void *arg; } *sink=arg;
    if (strcmp(name,"CiukiOS")) return 0;   /* physical layout root; the other names are lookup views */
    return sink->emit(name,meta,sink->arg);
}
static int alias_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    struct { fm_emit emit; void *arg; } sink={emit,arg};
    return fake_vfs.list(ctx,path,flags,!strcmp(path,"/") ? alias_emit:emit,!strcmp(path,"/") ? &sink:arg);
}
/* Pre-correction picker adapter: a raw enumeration cannot reconstruct a
 * lookup-only initial ancestor. Keep this control to explain the recorded
 * replacement dialog, without inserting a destination collision by hand. */
static int raw_operation_list(void *ctx,const char *path,struct du_file_entry *out,unsigned cap,unsigned *count)
{
    struct files_app *a=ctx;
    struct { struct du_file_entry *rows; unsigned count,capacity; int folders; } l={out,0,cap,1};
    int e=a->model.fs.list(a->model.fs.ctx,path,FM_LIST_NAMES_ONLY,operation_lister_emit,&l);
    *count=l.count; return e;
}
static void stfiles_scratch_replace_control(void)
{
    fixtures(); fake_create("/CiukiOS",FM_DIR);
    fake_create("/Documents/SelfTest",FM_DIR); fake_create("/Documents/SelfTest/AreaTest",FM_DIR);
    fake_create("/Documents/SelfTest/AreaTest/sub",FM_DIR);
    fake_file("/Documents/SelfTest/AreaTest/golf.txt",64,1);
    fake_file("/Documents/SelfTest/AreaTest/hotel.txt",64,2);
    for (unsigned repeat=0;repeat<2;repeat++) {
        memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
        struct fm_vfs fs=fake_vfs; fs.list=alias_list;
        assert(!files_setup(&app,&ui,&fs,"/Documents/SelfTest/AreaTest"));
        fm_select(&app.model,(unsigned)row("golf.txt"),0); files_update(&app);
        command_id(FILES_COPY_TO); du_dialog_close(&ui);
        struct du_folder_options o={.root="/",.initial=app.model.path,.lister=raw_operation_list,.lister_ctx=&app};
        assert(!du_folder_dialog(&ui,D_OP_DEST,&o));
        struct du_widget *tree=&ui.dialog.items[2]; assert(!strcmp(tree->items[tree->active].text[0],"CiukiOS (C:)"));
        press(DU_KEY_RIGHT); pause_ms(800); press(0x1f); press(KEY_U); press(KEY_B);
        tree=&ui.dialog.items[2]; assert(!strcmp(tree->items[tree->active].text[0],"CiukiOS"));
        press(DU_KEY_TAB); press(DU_KEY_TAB); press(DU_KEY_ENTER);
        if (!repeat) {
            job_wait(); assert(fake_lookup("/CiukiOS/golf.txt")>=0);
            assert(fake_lookup("/Documents/SelfTest/AreaTest/sub/golf.txt")<0);
        } else {
            for (unsigned i=0;i<3000 && du_dialog_id(&ui)!=D_REPLACE;i++) {
                struct du_event e={.type=DU_EV_TICK,.id=T_JOB}; files_event_now(&ui,&e,&app);
                struct timespec t={.tv_nsec=1000000}; nanosleep(&t,NULL);
            }
            assert(du_dialog_id(&ui)==D_REPLACE);
            transfer_command(&app,0,FM_CANCEL); du_dialog_close(&ui); job_wait();
        }
        finish();
    }
    puts("PASS fx-u13stfiles replace diagnosis: raw alias traversal copies outside scratch; repeating the recipe asks Confirm File Replace");
}

static void stfiles_scratch_copy_to(void)
{
    fixtures(); fake_create("/CiukiOS",FM_DIR);
    fake_create("/Documents/SelfTest",FM_DIR); fake_create("/Documents/SelfTest/AreaTest",FM_DIR);
    fake_create("/Documents/SelfTest/AreaTest/sub",FM_DIR);
    fake_file("/Documents/SelfTest/AreaTest/golf.txt",64,1);
    fake_file("/Documents/SelfTest/AreaTest/hotel.txt",64,2);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,760,520);
    struct fm_vfs fs=fake_vfs; fs.list=alias_list;
    assert(!files_setup(&app,&ui,&fs,"/Documents/SelfTest/AreaTest"));
    press(KEY_G); press(0x18); press(KEY_L); press(KEY_F); /* golf */
    assert(only((unsigned)row("golf.txt")));
    command_id(FILES_COPY_TO); assert(du_dialog_id(&ui)==D_OP_DEST);
    struct du_widget *tree=&ui.dialog.items[2];
    printf("scratch picker initial=%s\n",tree->items[tree->active].text[0]);
    assert(!strcmp(tree->items[tree->active].text[0],"AreaTest"));
    press(DU_KEY_RIGHT); pause_ms(800); press(0x1f); press(KEY_U); press(KEY_B);
    tree=&ui.dialog.items[2]; assert(!strcmp(tree->items[tree->active].text[0],"sub"));
    press(DU_KEY_TAB); press(DU_KEY_TAB); press(DU_KEY_ENTER); job_wait();
    assert(!du_dialog_id(&ui));
    int src=fake_lookup("/Documents/SelfTest/AreaTest/golf.txt"),dst=fake_lookup("/Documents/SelfTest/AreaTest/sub/golf.txt");
    assert(src>=0 && dst>=0 && !memcmp(fake_nodes[src].data,fake_nodes[dst].data,64));
    pause_ms(1200); press(KEY_H); press(0x18); press(KEY_T); press(KEY_E); press(KEY_L);
    command_id(FILES_MOVE_TO); assert(du_dialog_id(&ui)==D_OP_DEST);
    tree=&ui.dialog.items[2]; assert(!strcmp(tree->items[tree->active].text[0],"AreaTest"));
    press(DU_KEY_RIGHT); pause_ms(800); press(0x1f); press(KEY_U); press(KEY_B);
    press(DU_KEY_TAB); press(DU_KEY_TAB); press(DU_KEY_ENTER); job_wait();
    assert(!du_dialog_id(&ui) && fake_lookup("/Documents/SelfTest/AreaTest/hotel.txt")<0);
    dst=fake_lookup("/Documents/SelfTest/AreaTest/sub/hotel.txt"); assert(dst>=0 && fake_nodes[dst].data[0]==2);
    finish(); puts("PASS fx-u13stfiles actual scratch Copy To/Move To: lookup-only namespace ancestor, exact destination and bytes, no replace prompt");
}

static void stfiles_copy_to(void)
{
    fixtures();fake_create("/Documents/Tre/sub",FM_DIR);
    /* FAT lookups accept this spelling while enumeration keeps Tre's case. */
    start("/documents/tre");files_test_wait(&app);
    strcpy(app.model.path,"/documents/tre");
    fm_select(&app.model,(unsigned)row("Alfa.txt"),0);files_update(&app);
    command_id(FILES_COPY_TO);assert(du_dialog_id(&ui)==D_OP_DEST);
    struct du_widget *tree=&ui.dialog.items[2];
    assert(!strcmp(tree->items[tree->active].text[0],"Tre"));
    press(DU_KEY_RIGHT);pause_ms(800);
    press(0x1f);press(KEY_U);press(KEY_B); /* sub */
    press(DU_KEY_TAB);press(DU_KEY_TAB);press(DU_KEY_ENTER);
    job_wait();
    assert(fake_lookup("/Documents/Tre/sub/Alfa.txt")>=0);
    strcpy(app.model.path,"/documents/tre");
    fm_select(&app.model,(unsigned)row("Beta.txt"),0);files_update(&app);
    command_id(FILES_MOVE_TO);assert(du_dialog_id(&ui)==D_OP_DEST);
    tree=&ui.dialog.items[2];assert(!strcmp(tree->items[tree->active].text[0],"Tre"));
    press(DU_KEY_RIGHT);pause_ms(800);press(0x1f);press(KEY_U);press(KEY_B);
    press(DU_KEY_TAB);press(DU_KEY_TAB);press(DU_KEY_ENTER);job_wait();
    assert(fake_lookup("/Documents/Tre/sub/Beta.txt")>=0 && fake_lookup("/Documents/Tre/Beta.txt")<0);
    finish();puts("PASS fx-stfiles Copy To recipe selects the destination and copies bytes");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    stfiles_optical_local(); stfiles_scratch_replace_control(); stfiles_scratch_copy_to(); stfiles_copy_to();
    views_tests(); selection_tests(); typeahead_tests(); commands_tests(); tree_tests(); menus_tests(); menu_sweep_tests(); namespace_tests(); loading_tests();
    return 0;
}
