/* SPDX-License-Identifier: MIT
 * fx-i915 round 7: the shared classic core's program cache
 * (src/mesa/program/prog_cache.c of Mesa 7.11.2) with the listed backport of
 * upstream Mesa commit c4629ad3f944 ("mesa: don't memcmp() off the end of a
 * cache key.", Chris Forbes, 2013-04-01; third_party/mesa-7.11.2/
 * CORE-PATCHES.md). Run by tests/host/test_mesa_prog_cache.py under
 * ASan/UBSan against the patched copy the SDK compiles (every case passes)
 * and against the unpatched release file (every case must stop with ASan's
 * heap-buffer-overflow: the defect the backport removes).
 *
 * The cache keys of the fixed-function fragment program (Mesa 7.11.2
 * texenvprogram.c make_state_key: offsetof(struct state_key, unit[nr_enabled
 * units])) and of the fixed-function vertex program differ in size; the
 * unpatched search compared a cached key with memcmp(.., size of the key
 * looked up), reading past a shorter cached key. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/mtypes.h"
#include "program/prog_cache.h"

/* prog_cache.c's two other imports (clear_cache drops the cached programs'
 * references); the test caches no real program. */
static unsigned refs;
void _mesa_reference_program(struct gl_context *ctx, struct gl_program **ptr, struct gl_program *prog)
{
    (void)ctx; (void)prog;
    *ptr = NULL; refs++;
}
void _mesa_reference_shader_program(struct gl_context *ctx, struct gl_shader_program **ptr,
                                    struct gl_shader_program *prog)
{
    (void)ctx; (void)prog;
    *ptr = NULL; refs++;
}

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static struct gl_program *tag(uintptr_t n) { return (struct gl_program *)n; }

/* A key of `words` 32-bit words whose first words are 1, 2, 3 ... (the
 * cache hashes whole words, prog_cache.c hash_key). */
static void *key(unsigned words)
{
    uint32_t *k = malloc(words * 4u);
    CHECK(k);
    for (unsigned i = 0; i < words; i++) k[i] = i + 1;
    return k;
}

/* cache->last holds a 4-byte key; a lookup with an 8-byte key that starts
 * with the same bytes must miss without reading past the cached key. */
static void last_case(void)
{
    struct gl_program_cache *c = _mesa_new_program_cache();
    void *small = key(1), *large = key(2);
    _mesa_program_cache_insert(NULL, c, small, 4, tag(0x1000));
    CHECK(_mesa_search_program_cache(c, small, 4) == tag(0x1000));   /* now cache->last */
    CHECK(_mesa_search_program_cache(c, large, 8) == NULL);
    free(small); free(large);
    _mesa_delete_program_cache(NULL, c);
}

/* One step of prog_cache.c hash_key (65-72): hash += w; hash += hash << 10;
 * hash ^= hash >> 6. */
static uint32_t step(uint32_t h, uint32_t w) { h += w; h += h << 10; h ^= h >> 6; return h; }

/* The bucket walk: a 4-byte key {1} and an 8-byte key {1, 1 - step(0, 1)}
 * whose hashes are equal (the second step adds 1 - h to h, then repeats the
 * first step's mixing of 1), so both lie in one bucket with one hash;
 * cache->last points elsewhere. */
static void bucket_case(void)
{
    struct gl_program_cache *c = _mesa_new_program_cache();
    uint32_t *small = key(1), *large = key(2), *other = key(3);
    large[1] = 1u - step(0, 1);
    CHECK(step(step(0, large[0]), large[1]) == step(0, small[0]));
    _mesa_program_cache_insert(NULL, c, small, 4, tag(0x2000));
    _mesa_program_cache_insert(NULL, c, other, 12, tag(0x3000));
    CHECK(_mesa_search_program_cache(c, other, 12) == tag(0x3000));  /* cache->last = the 12-byte key */
    CHECK(_mesa_search_program_cache(c, large, 8) == NULL);
    CHECK(_mesa_search_program_cache(c, small, 4) == tag(0x2000));
    free(small); free(large); free(other);
    _mesa_delete_program_cache(NULL, c);
}

/* Equal sizes still hit, through `last` and through the bucket, and the
 * cache grows (rehash) and clears as upstream does. */
static void hits_case(void)
{
    struct gl_program_cache *c = _mesa_new_program_cache();
    enum { N = 200 };
    for (unsigned i = 0; i < N; i++) {
        uint32_t k[3] = { i, i * 7u, 3u };
        _mesa_program_cache_insert(NULL, c, k, (i % 3 + 1) * 4u, tag(0x10000 + i));
    }
    for (unsigned i = 0; i < N; i++) {
        uint32_t k[3] = { i, i * 7u, 3u };
        CHECK(_mesa_search_program_cache(c, k, (i % 3 + 1) * 4u) == tag(0x10000 + i));
        CHECK(_mesa_search_program_cache(c, k, (i % 3 + 1) * 4u) == tag(0x10000 + i));   /* the `last` path */
    }
    _mesa_delete_program_cache(NULL, c);
    CHECK(refs >= N);
}

int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "all";
    if (!strcmp(which, "last") || !strcmp(which, "all")) last_case();
    if (!strcmp(which, "bucket") || !strcmp(which, "all")) bucket_case();
    if (!strcmp(which, "hits") || !strcmp(which, "all")) hits_case();
    printf("prog_cache %s: PASS\n", which);
    return 0;
}
