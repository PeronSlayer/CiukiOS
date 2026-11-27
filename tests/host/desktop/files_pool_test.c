/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf4: struct fm_entry names live in a pool owned by the entry array
 * (fm_entries_resize / fm_entries_name / fm_entries_dup / fm_entries_free). Checked under ASan/UBSan and
 * LeakSanitizer: names survive growing the array, a duplicate owns its own copy (the source can be freed first),
 * the longest name (FM_NAME - 1 bytes) and a thousand names fit across chunks, an array moved between structures as
 * a pointer keeps its names, and the record shrank from 944 to under 200 bytes. */
#include "fake_vfs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void name_of(char *out, unsigned i)
{
    static const char *const ext[] = {"dll", "exe", "drv", "vxd", "cpl", "txt"};
    snprintf(out, 64, "MODULE%04u-%s.%s", i, i % 7 ? "driver" : "x", ext[i % 6]);
}
int main(void)
{
    /* The record: the 766-byte name was most of 944 bytes. */
    printf("sizeof(struct fm_entry)=%zu\n", sizeof(struct fm_entry));
    assert(sizeof(struct fm_entry) < 200);

    /* An empty array and nothing to free. */
    fm_entries_free(NULL); assert(!fm_entries_pool_bytes(NULL));
    struct fm_entry *empty = fm_entries_resize(NULL, 0); assert(empty && fm_entries_pool_bytes(empty) == 0); fm_entries_free(empty);

    /* 1,103 names across growth steps (the array moves, the names do not). */
    struct fm_entry *a = NULL; unsigned count = 0, capacity = 0;
    const char *first = NULL;
    for (unsigned i = 0; i < 1103; i++) {
        if (count == capacity) { capacity = capacity ? capacity * 2 : 32; struct fm_entry *p = fm_entries_resize(a, capacity); assert(p); a = p; }
        char text[64]; name_of(text, i);
        memset(&a[count], 0, sizeof(a[count]));
        a[count].name = fm_entries_name(a, text); assert(a[count].name && a[count].name != text);
        if (!i) first = a[0].name;
        count++;
    }
    assert(a[0].name == first);   /* growth never moved a name */
    for (unsigned i = 0; i < count; i++) { char text[64]; name_of(text, i); assert(!strcmp(a[i].name, text)); }
    size_t pool = fm_entries_pool_bytes(a);
    printf("1,103 names: pool %zu bytes (%zu per name)\n", pool, pool / 1103);
    assert(pool >= 1103 * 17 && pool < 1103 * 17 * 2);

    /* The longest legal name, and a name longer than a chunk's first size. */
    char longest[FM_NAME]; memset(longest, 'n', sizeof(longest) - 1); longest[sizeof(longest) - 1] = 0;
    const char *l1 = fm_entries_name(a, longest), *l2 = fm_entries_name(a, longest);
    assert(l1 && l2 && l1 != l2 && !strcmp(l1, longest) && !strcmp(l2, longest));
    char huge[40000]; memset(huge, 'h', sizeof(huge) - 1); huge[sizeof(huge) - 1] = 0;   /* more than the largest chunk */
    const char *h = fm_entries_name(a, huge); assert(h && !strcmp(h, huge));
    const char *e0 = fm_entries_name(a, ""); assert(e0 && !e0[0]);

    /* A duplicate owns its own names: free the source first, then read the copy. */
    struct fm_entry *b = fm_entries_dup(a, count, count + 5); assert(b);
    for (unsigned i = 0; i < count; i++) assert(b[i].name != a[i].name && !strcmp(b[i].name, a[i].name));
    fm_entries_free(a);
    for (unsigned i = 0; i < count; i++) { char text[64]; name_of(text, i); assert(!strcmp(b[i].name, text)); }
    /* A record added to the copy's spare capacity takes its name from the copy's pool. */
    memset(&b[count], 0, sizeof(b[count])); b[count].name = fm_entries_name(b, "added.txt"); assert(b[count].name);

    /* The array is one pointer: moved through a model and a listing-like struct it keeps its names. */
    struct fm_model m; fm_init(&m, &fake_vfs);
    m.entries = b; m.count = count + 1; m.capacity = count + 5;
    struct { struct fm_entry *entries; unsigned count; } moved = {m.entries, m.count};
    m.entries = NULL; m.count = 0;
    assert(!strcmp(moved.entries[count].name, "added.txt"));
    m.entries = moved.entries; m.count = moved.count;
    char last[64]; name_of(last, 1102); assert(!strcmp(m.entries[1102].name, last));
    fm_destroy(&m);   /* frees the array and its pool (ASan/LSan: nothing leaks) */

    /* Many small arrays, as a window's folder cache holds (six of them): independent pools. */
    struct fm_entry *six[6];
    for (unsigned k = 0; k < 6; k++) {
        six[k] = fm_entries_resize(NULL, 3);
        for (unsigned i = 0; i < 3; i++) { memset(&six[k][i], 0, sizeof(six[k][i])); char t[32]; snprintf(t, sizeof(t), "f%u-%u", k, i); six[k][i].name = fm_entries_name(six[k], t); }
    }
    for (unsigned k = 0; k < 6; k++) { for (unsigned i = 0; i < 3; i++) { char t[32]; snprintf(t, sizeof(t), "f%u-%u", k, i); assert(!strcmp(six[k][i].name, t)); } fm_entries_free(six[k]); }
    puts("PASS files name pool: 1,103 names over growth steps, longest names, duplicate independent of its source, array moves keep names, record under 200 bytes");
    return 0;
}
