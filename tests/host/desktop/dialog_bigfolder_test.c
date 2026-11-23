/* SPDX-License-Identifier: MIT
 * fx-bigfolders: the toolkit's Open/Save As and Browse For Folder dialogs over folders of any size.
 * Round 2: the dialogs fill progressively. Three kinds of lister are covered:
 *  - the default one (no lister): its directory is read a batch at a time; the test gives the directory through
 *    internal.h's du_dir_reader_test (CiukiOS's entries carry type, size and attributes: no stat), 10,000 and 50,000
 *    entries (a camera's numbered pictures, folders mixed in, created in shuffled order);
 *  - a streaming lister (du_lister_each) of 50,000 entries: one call by contract, shown in batches;
 *  - a fixed-buffer du_lister of 3,000 (asked again with a larger array).
 * Checked: the first rows are shown by du_file_open itself and the "Loading..." state lasts until the folder ends;
 * every entry is listed once and in the dialog's order; the selection, the focused row, the typed name and the
 * keyboard focus survive the batches; Cancel, a folder change and a typed path supersede a fill and free it (the
 * directory is closed, the heap returns to its level; the sanitized build checks the memory); F5 keeps the rows
 * until the new listing is complete and the selection by name; the Size/Type texts are formatted only for rows the
 * list shows (a bounded ring); a pattern filter; the compact memory per entry; Browse For Folder with 10,000
 * subfolders.
 * T23 model, as files_bigfolder_test.c: host CPU x 32 (the filesperf factor) plus 2 us for each directory entry
 * read. Printed: the first frame (du_file_open + the first paint), the complete fill, the longest single turn (a
 * tick and its paint) during the fill.
 * Round 4: every turn of a fill, F5, a filter, a click and Browse For Folder's turns (also over 50,000 subfolders) are
 * held to one frame of the model (16.7 ms): "PASS|GAP target" lines; clicks while 50,000 entries are read and made
 * into rows. DIALOG_TURNS=<ms> in the environment prints every turn longer than that (a diagnosis aid). */
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/libdeskui/internal.h"
#include <assert.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define W 640
#define H 480
#define BIG 50000u
#define TEN 10000u
#define LEGACY 3000u
#define SUBFOLDERS 10000u
#define SUBFOLDERS_BIG 50000u   /* round 4: Browse For Folder over 50,000 subfolders */
#define T23_CPU_SCALE 32.0
#define T23_ENTRY_NS 2000.0
#define F_LIST 4
#define F_NAME 5
static uint32_t pixels[W * H];
static struct du_ui u;
static unsigned *order;
static uint32_t seed = 0x2545f491u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint64_t cpu_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static size_t heap(void) { struct mallinfo2 m = mallinfo2(); return m.uordblks + m.hblkhd; }
static void handler(struct du_ui *ui, const struct du_event *e, void *ctx) { (void)ui; (void)e; (void)ctx; }
/* Round 4: the lead's target for every single step of the T23 model is one frame (16.7 ms): "PASS|GAP target" lines
 * (a measure, not a failure: the host's load moves CPU figures). */
static void target(const char *name, double ms)
{
#if defined(__has_feature) && __has_feature(address_sanitizer)
    printf("INFO target %s worst_ms=%.1f (sanitized build: not the T23 model)\n", name, ms);
#else
    printf("%s target %s worst_ms=%.1f limit_ms=16.7\n", ms <= 16.7 ? "PASS" : "GAP", name, ms);
#endif
}
/* One input step: the event handled and the paint it asked for (T23 model, CPU only). */
static double input_ms(const struct du_event *e)
{
    uint64_t c0 = cpu_ns();
    assert(u.dialog.on_event(&u, e));
    if (u.dirty) du_render(&u);
    return (double)(cpu_ns() - c0) / 1e6 * T23_CPU_SCALE;
}

/* Entry k of a folder of n: every 500th a folder, the names of a camera card. */
static void big_entry(struct du_file_entry *e, unsigned k)
{
    unsigned i = order[k];
    if (i % 500 == 0) { snprintf(e->name, sizeof(e->name), "Album %05u", i); e->directory = 1; e->size = 0; }
    else { snprintf(e->name, sizeof(e->name), i % 7 ? "IMG_%05u.JPG" : "MVI_%05u.MOV", i); e->directory = 0; e->size = 1000u + i * 37u; }
    e->attributes = DU_FILE_ATTR_KNOWN;
}
/* The default lister's directories: /Big (50,000) and /Ten (10,000), names prepared so that reading an entry costs
 * what a directory entry costs (a copy), not the fixture's formatting. */
struct fake_name { char name[20]; uint8_t directory; uint32_t size; };
static struct fake_name *big_names, *ten_names, *sub_names, *sub50_names;
struct fake_dir { const struct fake_name *v; unsigned count, at; };
static unsigned dir_opens, dir_closes; static uint64_t dir_reads;
static void *fake_open(const char *path, int *error)
{
    struct fake_dir *d = calloc(1, sizeof(*d)); assert(d);
    if (!strcmp(path, "/Big")) { d->v = big_names; d->count = BIG; }
    else if (!strcmp(path, "/Ten")) { d->v = ten_names; d->count = TEN; }
    else if (!strcmp(path, "/Subs")) { d->v = sub_names; d->count = SUBFOLDERS; }
    else if (!strcmp(path, "/Subs50")) { d->v = sub50_names; d->count = SUBFOLDERS_BIG; }
    else if (!strncmp(path, "/Subs/", 6) || !strncmp(path, "/Subs50/", 8) || !strncmp(path, "/Big/", 5)) d->at = 2;   /* an empty folder */
    else if (strcmp(path, "/") && strcmp(path, "/mnt")) { free(d); *error = -2; return NULL; }
    dir_opens++;
    return d;
}
static int fake_next(void *dir, struct du_file_entry *out)
{
    struct fake_dir *d = dir;
    if (d->at >= d->count) {
        /* the root lists the two folders */
        if (!d->v && d->count == 0 && d->at < 2) { strcpy(out->name, d->at ? "Ten" : "Big"); out->directory = 1; out->size = 0; out->attributes = DU_FILE_ATTR_KNOWN; d->at++; return 1; }
        return 0;
    }
    const struct fake_name *n = &d->v[d->at++];
    strcpy(out->name, n->name); out->directory = n->directory; out->size = n->size; out->attributes = DU_FILE_ATTR_KNOWN;
    dir_reads++;
    return 1;
}
static void fake_close(void *dir) { dir_closes++; free(dir); }
static const struct du_dir_reader fake_reader = {fake_open, fake_next, fake_close};

/* A streaming lister. /Big: 50,000 entries; /Sub: 10,000 subfolders; anything else empty. */
static unsigned listings;
static int big_each(void *ctx, const char *path, du_file_emit emit, void *sink)
{
    (void)ctx; listings++;
    struct du_file_entry *e = calloc(1, sizeof(*e)); assert(e);
    int r = 0;
    if (!strcmp(path, "/Big")) for (unsigned k = 0; k < BIG && !r; k++) { big_entry(e, k); r = emit(sink, e); }
    else if (!strcmp(path, "/Sub")) for (unsigned k = 0; k < SUBFOLDERS && !r; k++) {
        snprintf(e->name, sizeof(e->name), "Folder %05u", (k * 7919u) % SUBFOLDERS); e->directory = 1; e->attributes = DU_FILE_ATTR_KNOWN;
        r = emit(sink, e);
    } else if (strcmp(path, "/") && strncmp(path, "/Sub/", 5) && strcmp(path, "/mnt")) r = -2;
    free(e);
    return r;
}
/* A fixed-buffer lister of 3,000 entries: fills what it is given and says how many it wrote. */
static unsigned legacy_calls;
static int legacy_lister(void *ctx, const char *path, struct du_file_entry *out, unsigned capacity, unsigned *count)
{
    (void)ctx; legacy_calls++; *count = 0;
    if (strcmp(path, "/Old")) return strcmp(path, "/") ? -2 : 0;
    for (unsigned i = 0; i < LEGACY && *count < capacity; i++) {
        struct du_file_entry *e = &out[(*count)++];
        snprintf(e->name, sizeof(e->name), "doc%04u.txt", i); e->directory = 0; e->size = i; e->attributes = 0;
    }
    return 0;
}
static int name_order(const struct du_file_item *a, const struct du_file_item *b)
{
    if (a->directory != b->directory) return a->directory ? -1 : 1;
    int r = strcasecmp(a->name, b->name);
    return r ? r : strcmp(a->name, b->name);
}
static unsigned formatted_rows(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < u.dialog.items[F_LIST].count; i++) n += u.dialog.rows[i].text[1] && u.dialog.rows[i].text[2] && u.dialog.rows[i].text[2][0];
    return n;
}
static int filling(void) { return du_dialog_deadline(&u) == u.now; }   /* a folder being read asks for the next turn at once */
static void key(unsigned code)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = code, .value = 1};
    du_input(&u, &e); e.value = 0; du_input(&u, &e);
}
/* The entries are all of the folder of n, once, in the dialog's order. */
static void check_complete(unsigned n)
{
    struct du_widget *list = &u.dialog.items[F_LIST];
    if (u.dialog.entry_count != n) { fprintf(stderr, "listed %u, want %u\n", u.dialog.entry_count, n); exit(1); }
    assert(list->count == n && list->items == u.dialog.rows);
    for (unsigned i = 1; i < n; i++) assert(name_order(&u.dialog.entries[i - 1], &u.dialog.entries[i]) < 0);   /* strict: no name twice */
    unsigned folders = 0; uint64_t sizes = 0, want = 0;
    for (unsigned i = 0; i < n; i++) { folders += u.dialog.entries[i].directory != 0; sizes += u.dialog.entries[i].size; }
    for (unsigned i = 0; i < n; i++) if (i % 500) want += 1000u + i * 37u;
    assert(folders == n / 500 && sizes == want);
    for (unsigned i = 0; i < n; i += 997) assert(list->items[i].text[0] == u.dialog.entries[i].name);   /* no filter: row i is entry i */
}
struct fill_times { double first_ms, full_ms, worst_turn_ms, paint_ms, read_ms; unsigned turns, partial_lists, first_rows, paints; };
/* Run the toolkit's turns (a tick, then the paint it asked for) until the folder is complete. */
static void pump(struct fill_times *t)
{
    struct du_widget *list = &u.dialog.items[F_LIST];
    unsigned rows = list->count;
    while (filling()) {
        uint64_t r0 = dir_reads, c0 = cpu_ns();
        du_tick(&u, u.now + 1000000);
        uint64_t c1 = cpu_ns();
        if (u.dirty) { du_render(&u); t->paints++; }   /* as the window loop: a paint only when something changed */
        uint64_t c2 = cpu_ns();
        double ms = (double)(c2 - c0) / 1e6 * T23_CPU_SCALE + (double)(dir_reads - r0) * T23_ENTRY_NS / 1e6;
        t->paint_ms += (double)(c2 - c1) / 1e6 * T23_CPU_SCALE; t->read_ms += (double)(dir_reads - r0) * T23_ENTRY_NS / 1e6;
        t->full_ms += ms; t->turns++;
        if (ms > t->worst_turn_ms) t->worst_turn_ms = ms;
        if (getenv("DIALOG_TURNS") && ms > atof(getenv("DIALOG_TURNS"))) fprintf(stderr, "TURN %u: %.1f ms (tick %.1f paint %.1f) rows=%u\n", t->turns, ms, (double)(c1 - c0) / 1e6 * T23_CPU_SCALE, (double)(c2 - c1) / 1e6 * T23_CPU_SCALE, list->count);
        if (list->count != rows) { rows = list->count; if (filling()) t->partial_lists++; }
        assert(t->turns < 100000);
    }
}
/* Round 4: clicks while the folder is read and its rows are made in turns: every 7th turn a row of the shown list is
 * selected (single selection); at the end exactly the last one clicked is selected, by its name. */
static void pump_clicking(char *last, size_t size)
{
    struct du_widget *list = &u.dialog.items[F_LIST];
    unsigned turns = 0;
    while (filling()) {
        du_tick(&u, u.now + 1000000);
        if (u.dirty) du_render(&u);
        if (++turns % 7 == 0 && list->count) {
            unsigned row = (turns * 7919u) % list->count;
            while (row && u.dialog.entries[u.dialog.items[F_LIST].items == u.dialog.rows ? row : 0].directory) row--;
            list->active = row;
            struct du_event select = {.type = DU_EV_SELECT, .id = list->id, .index = (int)row};
            assert(u.dialog.on_event(&u, &select));
            snprintf(last, size, "%s", u.dialog.rows[row].text[0]);
        }
        assert(turns < 100000);
    }
}
/* Open folder with the default lister: the first rows at once, the rest in turns; selection, focus and the typed name
 * are kept across the batches. */
static void progressive(const char *folder, unsigned n, struct fill_times *t)
{
    memset(t, 0, sizeof(*t));
    struct du_widget *list = &u.dialog.items[F_LIST];
    uint64_t r0 = dir_reads, c0 = cpu_ns();
    struct du_file_options o = {.title = "Open", .folder = folder, .name = ""};
    assert(!du_file_open(&u, 1, &o));
    u.dirty = 1; du_render(&u);
    t->first_ms = (double)(cpu_ns() - c0) / 1e6 * T23_CPU_SCALE + (double)(dir_reads - r0) * T23_ENTRY_NS / 1e6;
    t->full_ms = t->first_ms; t->first_rows = list->count;
    assert(u.dialog.kind == DU_DLG_OPEN && !strcmp(u.dialog.folder, folder));
    /* the first rows are there before any tick, sorted, and the folder is still being read */
    assert(filling() && list->count >= 1024 && list->count <= 2048 && u.dialog.entry_count == list->count);
    for (unsigned i = 1; i < list->count; i++) assert(name_order(&u.dialog.entries[i - 1], &u.dialog.entries[i]) < 0);
    assert(formatted_rows() <= 64);   /* only the first page is formatted at once */
    /* the user picks a row of the first list (not the first one), scrolls nothing, and types a name */
    unsigned pick = list->count / 2;
    while (u.dialog.entries[pick].directory) pick++;
    char picked[64]; snprintf(picked, sizeof(picked), "%s", u.dialog.entries[pick].name);
    struct du_event select = {.type = DU_EV_SELECT, .id = list->id, .index = (int)pick};
    list->active = pick; assert(u.dialog.on_event(&u, &select));
    assert(u.dialog.rows[pick].selected && !strcmp(u.dialog.items[F_NAME].text, picked));
    du_set_text(&u.dialog.items[F_NAME], "typed while loading.txt"); u.dialog.focus = F_NAME;
    pump(t);
    assert(!filling() && du_dialog_deadline(&u) != u.now);
    check_complete(n);
    unsigned selected = 0; int at = -1;
    for (unsigned i = 0; i < list->count; i++) if (u.dialog.rows[i].selected) { selected++; at = (int)i; }
    assert(selected == 1 && at >= 0 && !strcmp(u.dialog.entries[at].name, picked));
    assert(list->active == (unsigned)at && (unsigned)at != pick);   /* the row moved with its name */
    assert(!strcmp(u.dialog.items[F_NAME].text, "typed while loading.txt") && u.dialog.focus == F_NAME);
    /* the selected row is in view */
    du_render(&u);
    assert(u.dialog.rows[at].icon16);
}
int main(void)
{
    order = malloc(BIG * sizeof(*order)); assert(order);
    for (unsigned i = 0; i < BIG; i++) order[i] = i;
    for (unsigned i = BIG - 1; i; i--) { unsigned j = rnd() % (i + 1), t = order[i]; order[i] = order[j]; order[j] = t; }
    big_names = calloc(BIG, sizeof(*big_names)); ten_names = calloc(TEN, sizeof(*ten_names)); assert(big_names && ten_names);
    struct du_file_entry *scratch = calloc(1, sizeof(*scratch)); assert(scratch);
    for (unsigned k = 0, t = 0; k < BIG; k++) {
        big_entry(scratch, k);
        snprintf(big_names[k].name, sizeof(big_names[k].name), "%s", scratch->name); big_names[k].directory = (uint8_t)scratch->directory; big_names[k].size = (uint32_t)scratch->size;
        if (order[k] < TEN) ten_names[t++] = big_names[k];   /* the 10,000 lowest numbers, in the same shuffled order */
    }
    free(scratch);
    sub_names = calloc(SUBFOLDERS, sizeof(*sub_names)); assert(sub_names);
    for (unsigned k = 0; k < SUBFOLDERS; k++) { snprintf(sub_names[k].name, sizeof(sub_names[k].name), "Folder %05u", (k * 7919u) % SUBFOLDERS); sub_names[k].directory = 1; }
    sub50_names = calloc(SUBFOLDERS_BIG, sizeof(*sub50_names)); assert(sub50_names);
    for (unsigned k = 0; k < SUBFOLDERS_BIG; k++) { snprintf(sub50_names[k].name, sizeof(sub50_names[k].name), "Folder %05u", (k * 7919u) % SUBFOLDERS_BIG); sub50_names[k].directory = 1; }
    du_init(&u, pixels, W, H); u.event = handler;
    du_dir_reader_test = &fake_reader;

    /* one open and close first: the icon, font and label caches are filled, as in a running program */
    { struct du_file_options o = {.title = "Open", .folder = "/", .name = ""}; assert(!du_file_open(&u, 1, &o)); u.dirty = 1; du_render(&u); du_dialog_close_all(&u); }
    assert(dir_opens == dir_closes);

    /* ---- the default lister: 10,000 and 50,000 entries, progressive ---- */
    struct fill_times ten, big;
    progressive("/Ten", TEN, &ten);
    du_dialog_close_all(&u);
    size_t h0 = heap();
    progressive("/Big", BIG, &big);
    size_t h1 = heap();
    struct du_widget *list = &u.dialog.items[F_LIST];
    printf("PERF dialog fill 10,000 entries (T23 model): first_frame_ms=%.1f full_fill_ms=%.1f worst_turn_ms=%.1f turns=%u first_rows=%u partial_lists=%u\n",
           ten.first_ms, ten.full_ms, ten.worst_turn_ms, ten.turns, ten.first_rows, ten.partial_lists);
    printf("PERF dialog fill 50,000 entries (T23 model): first_frame_ms=%.1f full_fill_ms=%.1f worst_turn_ms=%.1f turns=%u first_rows=%u partial_lists=%u (of the fill: directory %.1f ms, %u paints %.1f ms) heap_kib=%zu bytes_per_entry=%.0f\n",
           big.first_ms, big.full_ms, big.worst_turn_ms, big.turns, big.first_rows, big.partial_lists, big.read_ms, big.paints, big.paint_ms, (h1 - h0) / 1024, (double)(h1 - h0) / BIG);
    if (h1 > h0) assert((double)(h1 - h0) / BIG < 200.0);   /* compact: the 784-byte du_file_entry per entry is not kept (no figure under ASan) */
    assert(big.partial_lists >= 1 && ten.turns >= 5 && big.turns >= 40);
#if !defined(__has_feature) || !__has_feature(address_sanitizer)
    /* the directive's target: the first rows within 100 ms on the T23 model, whatever the folder's size */
    if (ten.first_ms >= 100.0 || big.first_ms >= 100.0) { fprintf(stderr, "first frame: %.1f ms (10,000), %.1f ms (50,000), target 100\n", ten.first_ms, big.first_ms); return 1; }
#endif
    /* the end of the folder: its row is drawn with its texts, earlier rows' texts are recycled */
    uint64_t c0 = cpu_ns(); du_list_ensure(list, list->count - 1); u.dirty = 1; du_render(&u); uint64_t end_frame_ns = cpu_ns() - c0;
    struct du_item *last = &u.dialog.rows[list->count - 1];
    assert(last->text[2] && last->text[2][0] && last->icon16 && strstr(last->text[1], "KB"));
    unsigned shown = formatted_rows();
    assert(shown <= 256);   /* FILE_TEXT_RING: never more texts than a ring */
    printf("PERF dialog 50,000 entries: end_frame_ms=%.1f (T23 model) formatted_rows=%u\n", end_frame_ns / 1e6 * T23_CPU_SCALE, shown);

    /* round 4: clicks during a fill (partial lists and the rows made in turns) and during F5 */
    du_dialog_close_all(&u);
    for (int pass = 0; pass < 2; pass++) {
        struct du_file_options o = {.title = "Open", .folder = "/Big", .name = ""};
        if (!pass) assert(!du_file_open(&u, 1, &o));
        else { u.dialog.focus = F_LIST; key(DU_KEY_F5); }
        char last[64] = "";
        pump_clicking(last, sizeof(last));
        check_complete(BIG);
        unsigned selected = 0, at = 0;
        for (unsigned i = 0; i < list->count; i++) if (u.dialog.rows[i].selected) { selected++; at = i; }
        if (selected != 1 || strcmp(u.dialog.rows[at].text[0], last) || list->active != at) {
            fprintf(stderr, "clicks during the fill (pass %d): %u selected, row %u '%s', want '%s', active %u\n", pass, selected, at, selected ? u.dialog.rows[at].text[0] : "", last, list->active);
            return 1;
        }
    }
    printf("PASS fx-bigfolders clicks during the fill: the last row clicked while 50,000 entries are read, merged and made into rows is the one selected and focused (fill and F5)\n");
    /* F5: the rows stay until the folder is read again; the selection is kept by name */
    for (unsigned i = 0; i < list->count; i++) u.dialog.rows[i].selected = 0;
    unsigned pick = list->count - 7;
    char picked[64]; snprintf(picked, sizeof(picked), "%s", u.dialog.entries[pick].name);
    u.dialog.rows[pick].selected = 1; list->active = pick;
    unsigned opens = dir_opens;
    u.dialog.focus = F_LIST; key(DU_KEY_F5);
    assert(dir_opens == opens + 1 && filling() && list->count == BIG && u.dialog.rows[pick].selected);
    struct fill_times refresh = {0}; pump(&refresh);
    check_complete(BIG);
    unsigned selected = 0; int at = -1;
    for (unsigned i = 0; i < list->count; i++) if (u.dialog.rows[i].selected) { selected++; at = (int)i; }
    assert(selected == 1 && at >= 0 && !strcmp(u.dialog.entries[at].name, picked));
    printf("PERF dialog F5 at 50,000 entries (T23 model): full_ms=%.1f worst_turn_ms=%.1f (the rows stay shown meanwhile)\n", refresh.full_ms, refresh.worst_turn_ms);
    /* round 4: a click on a row of the 50,000 (selection and its paint) */
    double click = 0;
    for (unsigned k = 0; k < 3; k++) {
        unsigned row = 1000u + k * 20000u; list->active = row;
        struct du_event sel = {.type = DU_EV_SELECT, .id = list->id, .index = (int)row};
        double ms = input_ms(&sel); if (ms > click) click = ms;
        assert(u.dialog.rows[row].selected);
    }
    printf("PERF dialog click at 50,000 entries (T23 model): worst_ms=%.1f\n", click);
    /* a typed pattern filters all 50,000 */
    du_set_text(&u.dialog.items[F_NAME], "*.MOV"); u.dialog.focus = F_NAME; key(DU_KEY_ENTER);
    struct fill_times filter = {0}; pump(&filter);   /* round 4: 50,000 rows are filtered in turns */
    unsigned movs = 0, folders = 0; for (unsigned i = 0; i < BIG; i++) { if (i % 500 == 0) folders++; else if (i % 7 == 0) movs++; }
    if (list->count != movs + folders) { fprintf(stderr, "filter: %u rows, want %u\n", list->count, movs + folders); return 1; }
    printf("PERF dialog *.MOV filter of 50,000 entries (T23 model): turns=%u worst_turn_ms=%.1f\n", filter.turns, filter.worst_turn_ms);
    target("dialog fill 10,000 (turn)", ten.worst_turn_ms); target("dialog fill 50,000 (turn)", big.worst_turn_ms);
    target("dialog F5 50,000 (turn)", refresh.worst_turn_ms); target("dialog filter 50,000 (turn)", filter.worst_turn_ms);
    target("dialog click 50,000", click);
    printf("PASS fx-bigfolders Open dialog: 10,000 and %u entries filled progressively, all listed once in order, selection/focus/typed name kept across the batches, the last row drawn with its texts, a ring of at most 256 formatted rows, selection kept by name across F5, *.MOV filter %u rows\n",
           BIG, list->count);
    du_dialog_close_all(&u);
    assert(dir_opens == dir_closes);

    /* ---- a fill is superseded: Cancel, the parent folder, a typed folder; nothing is left behind ---- */
    size_t level = heap();
    for (int round = 0; round < 3; round++) {
        struct du_file_options o = {.title = "Open", .folder = "/Big", .name = ""};
        assert(!du_file_open(&u, 1, &o));
        du_render(&u);
        for (int k = 0; k < 3 + round * 9; k++) { du_tick(&u, u.now + 1000000); if (u.dirty) du_render(&u); }   /* 3 turns; 12 and 21: past the second list (16,384) */
        assert(filling() && u.dialog.entry_count < BIG);
        if (round == 0) {
            key(DU_KEY_ESC);   /* Cancel while the folder is being read */
            assert(!u.dialog.kind);
        } else if (round == 1) {
            u.dialog.focus = F_LIST; key(DU_KEY_BACKSPACE);   /* up one level: the root, 2 folders */
            assert(u.dialog.kind && !strcmp(u.dialog.folder, "/") && !filling() && u.dialog.entry_count == 2);
            assert(!strcmp(u.dialog.entries[0].name, "Big") && !strcmp(u.dialog.entries[1].name, "Ten"));
            du_render(&u);
            du_dialog_close_all(&u);
        } else {
            du_set_text(&u.dialog.items[F_NAME], "/Ten"); u.dialog.focus = F_NAME; key(DU_KEY_ENTER);   /* another folder, typed */
            assert(u.dialog.kind && !strcmp(u.dialog.folder, "/Ten") && filling() && u.dialog.entry_count <= 2048);
            struct fill_times t = {0}; pump(&t);
            check_complete(TEN);
            du_dialog_close_all(&u);
        }
        assert(dir_opens == dir_closes);
    }
    size_t after = heap();
    if (after > level + 65536) { fprintf(stderr, "superseded fills left %zu bytes\n", after - level); return 1; }
    /* a name typed while its folder is being read is found once all of it is (the last name of the folder) */
    {
        struct du_file_options o = {.flags = DU_FILE_FILE_MUST_EXIST, .title = "Open", .folder = "/Big", .name = ""};
        assert(!du_file_open(&u, 7, &o));
        assert(filling());
        du_set_text(&u.dialog.items[F_NAME], "MVI_49994.MOV"); u.dialog.focus = F_NAME; key(DU_KEY_ENTER);
        assert(!u.dialog.kind);   /* accepted: the dialog closed, no "File not found" prompt */
        assert(dir_opens == dir_closes);
    }
    printf("PASS fx-bigfolders superseded fill: Cancel, Up One Level and a typed folder end a fill in progress (directory closed, heap back within %zu bytes), a name typed during the fill is found\n",
           after > level ? after - level : 0);
    du_dir_reader_test = NULL;

    /* ---- a streaming lister: one call for the 50,000 entries, shown in batches ---- */
    listings = 0;
    c0 = cpu_ns();
    struct du_file_options o = {.title = "Open", .folder = "/Big", .name = "", .list_each = big_each};
    assert(!du_file_open(&u, 1, &o));
    u.dirty = 1; du_render(&u);
    double each_first = (double)(cpu_ns() - c0) / 1e6 * T23_CPU_SCALE;
    list = &u.dialog.items[F_LIST];
    assert(listings == 1 && filling() && list->count >= 1024 && list->count <= 2048);
    struct fill_times each = {0}; pump(&each);
    assert(listings == 1);
    check_complete(BIG);
    printf("PERF dialog streaming lister 50,000 entries (T23 model, CPU only; the lister's one call is in the first frame): first_frame_ms=%.1f full_fill_ms=%.1f worst_turn_ms=%.1f\n",
           each_first, each_first + each.full_ms, each.worst_turn_ms);
    target("dialog streaming lister 50,000 (turn)", each.worst_turn_ms);
    printf("PASS fx-bigfolders streaming lister: %u entries from one call, shown in batches, all listed once in order\n", BIG);
    du_dialog_close_all(&u);

    /* a fixed-buffer lister is asked again with a larger array until everything fits */
    legacy_calls = 0;
    struct du_file_options old = {.title = "Open", .folder = "/Old", .name = "", .lister = legacy_lister};
    assert(!du_file_open(&u, 2, &old));
    assert(legacy_calls >= 3);   /* 512, 2,048, 8,192 */
    unsigned calls = legacy_calls;
    assert(u.dialog.entry_count >= 2048);   /* the first rows; the rest in the next turns */
    { struct fill_times t = {0}; pump(&t); }
    if (u.dialog.entry_count != LEGACY) { fprintf(stderr, "legacy: %u entries, want %u\n", u.dialog.entry_count, LEGACY); return 1; }
    assert(legacy_calls == calls);   /* not asked again by the batches */
    for (unsigned i = 0; i < LEGACY; i++) { char want[16]; snprintf(want, sizeof(want), "doc%04u.txt", i); assert(!strcmp(u.dialog.entries[i].name, want)); }
    printf("PASS fx-bigfolders fixed-buffer lister: %u entries after %u calls with growing arrays\n", LEGACY, legacy_calls);
    du_dialog_close_all(&u);

    /* ---- Browse For Folder ---- */
    /* a streaming lister: 10,000 subfolders from one call, the first at once and the rest in the next turns */
    c0 = cpu_ns();
    struct du_folder_options fo = {.title = "Browse", .root = "/Sub", .initial = "/Sub", .list_each = big_each};
    assert(!du_folder_dialog(&u, 3, &fo));
    u.dirty = 1; du_render(&u);
    double sub_first = (double)(cpu_ns() - c0) / 1e6 * T23_CPU_SCALE;
    struct du_widget *tree = NULL;
    for (unsigned i = 0; i < u.dialog.count; i++) if (u.dialog.items[i].kind == DU_TREE) tree = &u.dialog.items[i];
    assert(tree && filling() && tree->count == 2048 + 1);
    struct fill_times sub = {0}; pump(&sub);
    if (tree->count != SUBFOLDERS + 1) { fprintf(stderr, "tree: %u rows, want %u\n", tree->count, SUBFOLDERS + 1); return 1; }
    for (unsigned i = 2; i < tree->count; i++) assert(strcasecmp(tree->items[i - 1].text[0], tree->items[i].text[0]) < 0);
    assert(!strcmp(tree->items[tree->count - 1].text[0], "Folder 09999"));
    du_list_ensure(tree, tree->count - 1); u.dirty = 1; du_render(&u);
    printf("PERF browse for folder 10,000 subfolders, streaming lister (T23 model, CPU only): first_frame_ms=%.1f full_fill_ms=%.1f worst_turn_ms=%.1f\n",
           sub_first, sub_first + sub.full_ms, sub.worst_turn_ms);
    target("browse 10,000 streaming (turn)", sub.worst_turn_ms);
    du_dialog_close_all(&u);
    /* the default lister: /Subs (10,000 subfolders) and /Big (100 folders among 50,000 entries), read in batches;
     * the selected folder and the status line across the batches; Cancel while a folder is read */
    du_dir_reader_test = &fake_reader;
    for (int which = 0; which < 4; which++) {
        const char *root = which == 1 ? "/Big" : which == 2 ? "/Subs50" : "/Subs";
        unsigned want = which == 1 ? BIG / 500 : which == 2 ? SUBFOLDERS_BIG : SUBFOLDERS;
        uint64_t r0 = dir_reads; c0 = cpu_ns();
        struct du_folder_options po = {.title = "Browse", .root = root, .initial = root};
        assert(!du_folder_dialog(&u, 4, &po));
        u.dirty = 1; du_render(&u);
        double first = (double)(cpu_ns() - c0) / 1e6 * T23_CPU_SCALE + (double)(dir_reads - r0) * T23_ENTRY_NS / 1e6;
        tree = NULL; struct du_widget *status = NULL;
        for (unsigned i = 0; i < u.dialog.count; i++) { if (u.dialog.items[i].kind == DU_TREE) tree = &u.dialog.items[i]; else if (u.dialog.items[i].kind == DU_LABEL && !status) status = &u.dialog.items[i]; }
        assert(tree && status && filling() && tree->count >= 1 && tree->count <= 2048 + 1 && dir_reads - r0 >= 2048 && dir_reads - r0 <= 3072);
        if (which == 3) {
            du_tick(&u, u.now + 1000000); du_tick(&u, u.now + 1000000);
            assert(filling());
            key(DU_KEY_ESC);
            assert(!u.dialog.kind && dir_opens == dir_closes);
            break;
        }
        char picked[64] = "";
        if (which == 0) {   /* a subfolder of the first batch is selected; it keeps the selection while its row moves */
            unsigned row = tree->count / 2; snprintf(picked, sizeof(picked), "%s", tree->items[row].text[0]);
            struct du_event select = {.type = DU_EV_SELECT, .id = tree->id, .index = (int)row};
            assert(u.dialog.on_event(&u, &select) && tree->items[row].selected && tree->active == row);
        }
        du_tick(&u, u.now + 1000000);
        assert(filling() && !strcmp(status->text, "Loading..."));
        struct fill_times t = {0}; pump(&t);
        assert(!filling() && !status->text[0]);
        if (tree->count != want + 1) { fprintf(stderr, "tree %s: %u rows, want %u\n", root, tree->count, want + 1); return 1; }
        for (unsigned i = 2; i < tree->count; i++) assert(strcasecmp(tree->items[i - 1].text[0], tree->items[i].text[0]) < 0);
        if (which == 0) {
            unsigned selected = 0, at = 0;
            for (unsigned i = 0; i < tree->count; i++) if (tree->items[i].selected) { selected++; at = i; }
            assert(selected == 1 && !strcmp(tree->items[at].text[0], picked) && tree->active == at);
            /* a subfolder is opened while nothing is read: it is a leaf, and the tree is as it was */
            struct du_event open = {.type = DU_EV_OPEN, .id = tree->id, .index = (int)at};
            assert(u.dialog.on_event(&u, &open) && !filling() && tree->count == want + 1);
        }
        printf("PERF browse for folder %s, default lister (T23 model): first_frame_ms=%.1f full_fill_ms=%.1f worst_turn_ms=%.1f subfolders=%u\n",
               root, first, first + t.full_ms, t.worst_turn_ms, want);
        { char name[64]; snprintf(name, sizeof(name), "browse %s (turn)", root); target(name, t.worst_turn_ms); }
        if (which == 2) {   /* round 4: a click, then the folder closed and opened again, at 50,000 subfolders */
            unsigned row = tree->count / 2; char picked[64]; snprintf(picked, sizeof(picked), "%s", tree->items[row].text[0]);
            struct du_event select = {.type = DU_EV_SELECT, .id = tree->id, .index = (int)row};
            double click = input_ms(&select);
            assert(tree->items[row].selected && tree->active == row);
            unsigned selected = 0; for (unsigned i = 0; i < tree->count; i++) selected += tree->items[i].selected;
            assert(selected == 1);
            struct du_event toggle = {.type = DU_EV_CHANGE, .id = tree->id, .index = 0};
            double close = input_ms(&toggle);
            assert(tree->count == 1);
            double reopen = input_ms(&toggle);
            assert(tree->count == want + 1 && !filling());
            printf("PERF browse for folder %s (T23 model): click_ms=%.1f close_ms=%.1f reopen_ms=%.1f\n", root, click, close, reopen);
            target("browse 50,000 click", click); target("browse 50,000 close", close); target("browse 50,000 reopen", reopen);
        }
#if !defined(__has_feature) || !__has_feature(address_sanitizer)
        if (first >= 100.0) { fprintf(stderr, "browse for folder %s: first frame %.1f ms, target 100\n", root, first); return 1; }
#endif
        du_dialog_close_all(&u);
        assert(dir_opens == dir_closes);
    }
    du_dir_reader_test = NULL;
    printf("PASS fx-bigfolders Browse For Folder: %u subfolders in name order from a stream and from the directory in batches, 100 folders among 50,000 entries, %u subfolders, the selection and Loading... across the batches, Cancel during the read\n", SUBFOLDERS, SUBFOLDERS_BIG);
    free(order); free(big_names); free(ten_names); free(sub_names); free(sub50_names);
    return 0;
}
