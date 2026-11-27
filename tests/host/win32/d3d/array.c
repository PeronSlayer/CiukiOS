/* Exercise the exact patched WineD3D helper, including allocation failure.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef size_t SIZE_T;
typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define max(a, b) ((a) > (b) ? (a) : (b))
static int reject_realloc;
static unsigned calls;
static void *test_realloc(void *p, size_t n) {
    ++calls;
    return reject_realloc ? NULL : realloc(p, n);
}
#define realloc test_realloc
#include "array_reserve.inc"
#undef realloc

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    size_t capacity = 0;
    void *elements = NULL;
    assert(wined3d_array_reserve(&elements, &capacity, 0, sizeof(uint32_t)));
    assert(!elements && !capacity && !calls);
    assert(wined3d_array_reserve(&elements, &capacity, 3, sizeof(uint32_t)));
    assert(capacity == 4);
    uint32_t *words = elements;
    for (size_t i = 0; i < capacity; ++i) {
        assert(!words[i]);
        words[i] = 0x12340000 + (uint32_t)i;
    }
    assert(wined3d_array_reserve(&elements, &capacity, 9, sizeof(uint32_t)));
    assert(capacity == 16);
    words = elements;
    for (size_t i = 0; i < capacity; ++i)
        assert(words[i] == (i < 4 ? 0x12340000 + (uint32_t)i : 0));
    void *saved = elements;
    reject_realloc = 1;
    assert(!wined3d_array_reserve(&elements, &capacity, 17, sizeof(uint32_t)));
    assert(elements == saved && capacity == 16 && words[0] == 0x12340000);
    unsigned before = calls;
    assert(!wined3d_array_reserve(&elements, &capacity, SIZE_MAX, sizeof(uint32_t)));
    assert(elements == saved && capacity == 16 && calls == before);
    assert(wined3d_array_reserve(&elements, &capacity, 2, sizeof(uint32_t)));
    assert(elements == saved && capacity == 16 && calls == before);
    free(elements);
    puts("PASS exact WineD3D array growth, zero tail, retained prefix, failure and overflow");
    return 0;
}
