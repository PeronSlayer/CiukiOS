/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf: the folder cache hands the model a kept listing
 * (fm_navigate_adopt / fm_history_adopt). The model must end in exactly the
 * state fm_navigate / fm_history leave after reading the same folder: path,
 * entries, selection, active/anchor, sort, history, and the folder left
 * selected when going up. */
#include "../../../apps/libdeskui/deskui.h"
#include "fake_vfs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct fm_entry *copy_entries(const struct fm_model *m)
{
    /* filesperf4: a copy with its own name pool (an empty folder keeps a valid array). */
    struct fm_entry *e = fm_entries_dup(m->entries, m->count, m->count ? m->count : 1); assert(e);
    return e;
}
static unsigned checked;
static void same_state(const struct fm_model *a, const struct fm_model *b, const char *what)
{
    if (strcmp(a->path, b->path) || a->count != b->count || a->active != b->active || a->anchor != b->anchor ||
        a->sort != b->sort || a->descending != b->descending || a->history_count != b->history_count || a->history_at != b->history_at ||
        a->searching != b->searching || a->find_length != b->find_length) {
        fprintf(stderr, "%s: path %s|%s count %u|%u active %u|%u anchor %u|%u history %u/%u|%u/%u\n", what, a->path, b->path, a->count, b->count,
                a->active, b->active, a->anchor, b->anchor, a->history_at, a->history_count, b->history_at, b->history_count);
        assert(!"model state differs");
    }
    for (unsigned i = 0; i < a->history_count; i++) assert(!strcmp(a->history[i], b->history[i]));
    for (unsigned i = 0; i < a->count; i++) {
        assert(!strcmp(a->entries[i].name, b->entries[i].name));
        assert(a->entries[i].selected == b->entries[i].selected);
        assert(a->entries[i].meta.type == b->entries[i].meta.type && a->entries[i].meta.size == b->entries[i].meta.size);
    }
    checked++;
}
int main(void)
{
    fake_reset(); fake_image_tree();
    fake_create("/Documents", FM_DIR); fake_create("/Documents/Alpha", FM_DIR); fake_create("/Documents/Beta", FM_DIR);
    fake_create("/Documents/Alpha/inner", FM_DIR);
    fake_file("/Documents/one.txt", 5, 1); fake_file("/Documents/Two.TXT", 4096, 2); fake_file("/Documents/Alpha/x.bin", 10, 3);
    fake_file("/Documents/Beta/y.dll", 77, 4);
    static const char *const walk[] = {"/Documents", "/Documents/Alpha", "/Documents/Alpha/inner", "/Documents/Beta", "/Documents", "/system", "/Programs"};
    for (unsigned sort = 0; sort < 4; sort++) for (int descending = 0; descending < 2; descending++) {
        struct fm_model ref, cached; fm_init(&ref, &fake_vfs); fm_init(&cached, &fake_vfs);
        ref.sort = cached.sort = sort; ref.descending = cached.descending = descending;
        /* Visit the whole walk on `ref`; keep each folder's listing as the cache would (entries taken when left). */
        struct fm_entry *kept[sizeof(walk) / sizeof(*walk)] = {0}; unsigned kept_count[sizeof(walk) / sizeof(*walk)] = {0};
        assert(!fm_navigate(&ref, walk[0])); assert(!fm_navigate(&cached, walk[0]));
        for (unsigned i = 1; i < sizeof(walk) / sizeof(*walk); i++) {
            assert(!fm_navigate(&ref, walk[i]));
            /* Another model reads the target for real: its listing is what a cache would have kept. */
            struct fm_model reader; fm_init(&reader, &fake_vfs); reader.sort = sort; reader.descending = descending;
            assert(!fm_navigate(&reader, walk[i]));
            kept[i] = copy_entries(&reader); kept_count[i] = reader.count;
            for (unsigned k = 0; k < kept_count[i]; k++) kept[i][k].selected = 1;   /* a stale selection must not survive the adoption */
            fm_destroy(&reader);
            assert(!fm_navigate_adopt(&cached, ref.path, kept[i], kept_count[i], 1));
            kept[i] = NULL;   /* the model owns it */
            same_state(&ref, &cached, "navigate");
        }
        /* Back, Back, Forward on both: the adopted model follows the same history. */
        for (int step = 0; step < 3; step++) {
            int delta = step < 2 ? -1 : 1;
            assert(!fm_history(&ref, delta));
            struct fm_model reader; fm_init(&reader, &fake_vfs); reader.sort = sort; reader.descending = descending;
            assert(!fm_navigate(&reader, ref.path));
            struct fm_entry *entries = copy_entries(&reader); unsigned count = reader.count; fm_destroy(&reader);
            assert(!fm_history_adopt(&cached, delta, entries, count, 1));
            same_state(&ref, &cached, "history");
        }
        /* Up from a child selects the folder that was left, as the read path does. */
        assert(!fm_navigate(&ref, "/Documents/Alpha/inner")); assert(!fm_navigate(&ref, "/Documents/Alpha"));
        struct fm_model reader; fm_init(&reader, &fake_vfs); reader.sort = sort; reader.descending = descending;
        assert(!fm_navigate(&reader, "/Documents/Alpha")); struct fm_entry *entries = copy_entries(&reader); unsigned count = reader.count; fm_destroy(&reader);
        assert(!fm_navigate(&cached, "/Documents/Alpha/inner"));
        struct fm_entry *again = copy_entries(&ref); (void)again; fm_entries_free(again);
        assert(!fm_navigate_adopt(&cached, "/Documents/Alpha", entries, count, 1));
        int selected_inner = 0; for (unsigned i = 0; i < cached.count; i++) selected_inner |= cached.entries[i].selected && !strcmp(cached.entries[i].name, "inner");
        assert(selected_inner);
        /* An unsorted kept listing is sorted by the model, like a read. */
        struct fm_model plain; fm_init(&plain, &fake_vfs); plain.sort = sort; plain.descending = descending;
        assert(!fm_navigate(&plain, "/Documents"));
        struct fm_entry *backwards = copy_entries(&plain); unsigned total = plain.count;
        for (unsigned i = 0; i < total / 2; i++) { struct fm_entry t = backwards[i]; backwards[i] = backwards[total - 1 - i]; backwards[total - 1 - i] = t; }
        struct fm_model adopted; fm_init(&adopted, &fake_vfs); adopted.sort = sort; adopted.descending = descending;
        assert(!fm_navigate_adopt(&adopted, "/Documents", backwards, total, 0));
        assert(adopted.count == plain.count);
        for (unsigned i = 0; i < plain.count; i++) assert(!strcmp(adopted.entries[i].name, plain.entries[i].name));
        fm_destroy(&plain); fm_destroy(&adopted); fm_destroy(&ref); fm_destroy(&cached);
        checked++;
    }
    /* Namespace and recycle paths are refused and take no ownership. */
    struct fm_model m; fm_init(&m, &fake_vfs);
    struct fm_entry *e = fm_entries_resize(NULL, 1); assert(e); memset(e, 0, sizeof(*e));
    assert(fm_navigate_adopt(&m, "", e, 1, 1) == -EINVAL); assert(fm_navigate_adopt(&m, FM_RECYCLE, e, 1, 1) == -EINVAL);
    assert(fm_history_adopt(&m, -1, e, 1, 1) == -ENOENT);
    fm_entries_free(e); fm_destroy(&m);
    fake_assert_clean();
    printf("PASS folder cache adoption: %u model states equal the read path (4 sorts x 2 directions, walk, Back/Forward, Up selection, resort, refusals)\n", checked);
    return 0;
}
