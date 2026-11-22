/* SPDX-License-Identifier: MIT
 * fx-bigfolders: the toolkit's Open/Save As and Browse For Folder dialogs over folders of any size.
 * A streaming lister (du_lister_each) gives a folder of 50,000 entries (a camera's numbered pictures, folders mixed
 * in, created in shuffled order); a fixed-buffer du_lister gives 3,000 (the dialog asks it again with a larger array);
 * Browse For Folder expands a folder of 10,000 subfolders. Checked: every entry listed and in the dialog's order, the
 * Size/Type texts formatted only for rows the list shows (a bounded ring), the end of the list drawn with its texts, a
 * pattern filter, a selection kept by name across a refresh, the compact memory per entry, and the T23-model time of
 * opening the folder (host CPU x 32, the filesperf factor). */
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
#define LEGACY 3000u
#define SUBFOLDERS 10000u
#define T23_CPU_SCALE 32.0
static uint32_t pixels[W * H];
static struct du_ui u;
static unsigned *order;
static uint32_t seed = 0x2545f491u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint64_t cpu_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static size_t heap(void) { struct mallinfo2 m = mallinfo2(); return m.uordblks + m.hblkhd; }
static void handler(struct du_ui *ui, const struct du_event *e, void *ctx) { (void)ui; (void)e; (void)ctx; }

/* /Big: 50,000 entries (every 500th a folder), in shuffled order; /Sub: 10,000 subfolders; anything else empty. */
static unsigned listings;
static int big_each(void *ctx, const char *path, du_file_emit emit, void *sink)
{
    (void)ctx; listings++;
    struct du_file_entry *e = calloc(1, sizeof(*e)); assert(e);
    int r = 0;
    if (!strcmp(path, "/Big")) for (unsigned k = 0; k < BIG && !r; k++) {
        unsigned i = order[k];
        if (i % 500 == 0) { snprintf(e->name, sizeof(e->name), "Album %05u", i); e->directory = 1; e->size = 0; }
        else { snprintf(e->name, sizeof(e->name), i % 7 ? "IMG_%05u.JPG" : "MVI_%05u.MOV", i); e->directory = 0; e->size = 1000u + i * 37u; }
        e->attributes = DU_FILE_ATTR_KNOWN;
        r = emit(sink, e);
    } else if (!strcmp(path, "/Sub")) for (unsigned k = 0; k < SUBFOLDERS && !r; k++) {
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
    for (unsigned i = 0; i < u.dialog.items[4].count; i++) n += u.dialog.rows[i].text[1] && u.dialog.rows[i].text[2] && u.dialog.rows[i].text[2][0];
    return n;
}
int main(void)
{
    order = malloc(BIG * sizeof(*order)); assert(order);
    for (unsigned i = 0; i < BIG; i++) order[i] = i;
    for (unsigned i = BIG - 1; i; i--) { unsigned j = rnd() % (i + 1), t = order[i]; order[i] = order[j]; order[j] = t; }
    du_init(&u, pixels, W, H); u.event = handler;

    /* Open over 50,000 streamed entries */
    size_t h0 = heap(); uint64_t c0 = cpu_ns();
    struct du_file_options o = {.title = "Open", .folder = "/Big", .name = "", .list_each = big_each};
    assert(!du_file_open(&u, 1, &o));
    uint64_t open_ns = cpu_ns() - c0; size_t h1 = heap();
    struct du_widget *list = &u.dialog.items[4];
    assert(u.dialog.kind == DU_DLG_OPEN && !strcmp(u.dialog.folder, "/Big"));
    if (u.dialog.entry_count != BIG) { fprintf(stderr, "listed %u, want %u\n", u.dialog.entry_count, BIG); return 1; }
    assert(list->count == BIG && list->items == u.dialog.rows);
    for (unsigned i = 1; i < u.dialog.entry_count; i++) assert(name_order(&u.dialog.entries[i - 1], &u.dialog.entries[i]) < 0);
    unsigned eager = formatted_rows();
    assert(eager <= 64);   /* only the first page is formatted at once */
    c0 = cpu_ns(); u.dirty = 1; du_render(&u); uint64_t first_frame_ns = cpu_ns() - c0;
    /* the end of the folder: its row is drawn with its texts, earlier rows' texts are recycled */
    c0 = cpu_ns(); du_list_ensure(list, list->count - 1); u.dirty = 1; du_render(&u); uint64_t end_frame_ns = cpu_ns() - c0;
    struct du_item *last = &u.dialog.rows[list->count - 1];
    assert(last->text[2] && last->text[2][0] && last->icon16 && strstr(last->text[1], "KB"));
    unsigned shown = formatted_rows();
    assert(shown <= 256);   /* FILE_TEXT_RING: never more texts than a ring */
    printf("PERF dialog open 50,000 entries: open_ms=%.1f first_frame_ms=%.1f end_frame_ms=%.1f (T23 model) heap_kib=%zu bytes_per_entry=%.0f formatted_rows=%u\n",
           open_ns / 1e6 * T23_CPU_SCALE, first_frame_ns / 1e6 * T23_CPU_SCALE, end_frame_ns / 1e6 * T23_CPU_SCALE,
           (h1 - h0) / 1024, (double)(h1 - h0) / BIG, shown);
    assert((double)(h1 - h0) / BIG < 200.0);   /* compact: the 784-byte du_file_entry per entry is not kept */
    /* a selection by name survives F5 (any number of rows) */
    unsigned pick = list->count - 7;
    char picked[64]; snprintf(picked, sizeof(picked), "%s", u.dialog.entries[pick].name);
    u.dialog.rows[pick].selected = 1; list->active = pick;
    unsigned before = listings;
    struct ciuki_input_event f5 = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_F5, .value = 1}; u.dialog.focus = 4; du_input(&u, &f5);
    f5.value = 0; du_input(&u, &f5);
    assert(listings == before + 1);
    unsigned selected = 0; int at = -1;
    for (unsigned i = 0; i < list->count; i++) if (u.dialog.rows[i].selected) { selected++; at = (int)i; }
    assert(selected == 1 && at >= 0 && !strcmp(u.dialog.entries[at].name, picked));
    /* a typed pattern filters all 50,000 */
    du_set_text(&u.dialog.items[5], "*.MOV"); u.dialog.focus = 5;
    struct ciuki_input_event enter = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_ENTER, .value = 1}; du_input(&u, &enter); enter.value = 0; du_input(&u, &enter);
    unsigned movs = 0, folders = 0; for (unsigned i = 0; i < BIG; i++) { if (order[i] % 500 == 0) folders++; else if (order[i] % 7 == 0) movs++; }
    if (list->count != movs + folders) { fprintf(stderr, "filter: %u rows, want %u\n", list->count, movs + folders); return 1; }
    printf("PASS fx-bigfolders Open dialog: %u entries listed in order, %u formatted at once, the last row drawn with its texts, a ring of at most 256 formatted rows, selection kept by name across F5, *.MOV filter %u rows\n",
           BIG, eager, list->count);
    du_dialog_close_all(&u);

    /* a fixed-buffer lister is asked again with a larger array until everything fits */
    legacy_calls = 0;
    struct du_file_options old = {.title = "Open", .folder = "/Old", .name = "", .lister = legacy_lister};
    assert(!du_file_open(&u, 2, &old));
    if (u.dialog.entry_count != LEGACY) { fprintf(stderr, "legacy: %u entries, want %u\n", u.dialog.entry_count, LEGACY); return 1; }
    assert(legacy_calls >= 3);   /* 512, 2,048, 8,192 */
    printf("PASS fx-bigfolders fixed-buffer lister: %u entries after %u calls with growing arrays\n", LEGACY, legacy_calls);
    du_dialog_close_all(&u);

    /* Browse For Folder: a folder of 10,000 subfolders, in name order, the last one selectable */
    c0 = cpu_ns();
    struct du_folder_options fo = {.title = "Browse", .root = "/Sub", .initial = "/Sub", .list_each = big_each};
    assert(!du_folder_dialog(&u, 3, &fo));
    uint64_t folder_ns = cpu_ns() - c0;
    struct du_widget *tree = NULL;
    for (unsigned i = 0; i < u.dialog.count; i++) if (u.dialog.items[i].kind == DU_TREE) tree = &u.dialog.items[i];
    assert(tree);
    if (tree->count != SUBFOLDERS + 1) { fprintf(stderr, "tree: %u rows, want %u\n", tree->count, SUBFOLDERS + 1); return 1; }
    for (unsigned i = 2; i < tree->count; i++) assert(strcasecmp(tree->items[i - 1].text[0], tree->items[i].text[0]) < 0);
    assert(!strcmp(tree->items[tree->count - 1].text[0], "Folder 09999"));
    du_list_ensure(tree, tree->count - 1); u.dirty = 1; du_render(&u);
    printf("PERF browse for folder 10,000 subfolders: open_ms=%.1f (T23 model)\n", folder_ns / 1e6 * T23_CPU_SCALE);
    printf("PASS fx-bigfolders Browse For Folder: %u subfolders in name order, the last drawn\n", SUBFOLDERS);
    du_dialog_close_all(&u);
    free(order);
    return 0;
}
