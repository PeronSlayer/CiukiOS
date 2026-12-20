/* SPDX-License-Identifier: MIT
 * File discovery and lifetime of the original INI parser's setting fallback.
 * The reusable parser/interpreter has no CRT allocation or hardware access.
 * Each chip's library owns one private parser; all symbols are cg_ini_* or
 * cm_voodoo_ini_*. The family host suite checks the linked symbol namespace.
 * Custom DAC text crosses only the copied QUERY_INI/OPEN_INI boundary;
 * its parser and actual hardware transactions belong to the kernel owner. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glue_internal.h"
#include "../../../third_party/glide3x/ciuki/ini.c"

struct ini_cache { struct cg_ini *settings; };
static struct ini_cache empty_cache, *cache;
static void *allocate(void *ctx, size_t bytes) { (void)ctx; return malloc(bytes); }
static void release(void *ctx, void *p) { (void)ctx; free(p); }
void cm_voodoo_ini_reset(void)
{
    /* Bind/unbind is serialized with client operations, as the board's
     * existing lifetime requires. Concurrent lookups need no lock/spin. */
    struct ini_cache *old = __atomic_exchange_n(&cache, NULL, __ATOMIC_ACQ_REL);
    if (old && old != &empty_cache) { cg_ini_destroy(old->settings); free(old); }
}
static int read_file(const char *path, struct cg_ini **settings)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char *text = malloc(CG_INI_MAX_TEXT + 1u);
    if (!text) { fclose(f); return 1; }
    size_t bytes = fread(text, 1, CG_INI_MAX_TEXT + 1u, f);
    int bad = ferror(f);
    fclose(f);
    const struct cg_ini_memory memory = {NULL, allocate, release};
    if (!bad && bytes <= CG_INI_MAX_TEXT)
        (void)cg_ini_parse(&memory,
#ifdef CIUKI_GLIDE_SST1
                           1,
#else
                           0,
#endif
                           text, bytes, settings);
    free(text);
    return 1; /* Found file: a malformed override never selects a different one. */
}
static int read_directory(const char *path, size_t bytes, const char *leaf, struct cg_ini **settings)
{
    size_t leaf_bytes = strlen(leaf);
    char *candidate = malloc(bytes + leaf_bytes + 2u);
    if (!candidate) return 1;
    if (bytes) memcpy(candidate, path, bytes);
    if (bytes && candidate[bytes-1] != '/' && candidate[bytes-1] != '\\') candidate[bytes++] = '/';
    memcpy(candidate + bytes, leaf, leaf_bytes + 1u);
    int found = read_file(candidate, settings);
    free(candidate);
    return found;
}
static int read_defaults(const char *path, size_t bytes, const char *leaf, struct cg_ini **settings)
{
#ifndef CIUKI_GLIDE_SST1
    /* The original non-Linux CVG file-discovery branch uses .var; the
     * shipped example and the CiukiOS contract name .ini. Accept both,
     * retaining the original .var priority within each search directory. */
    if (read_directory(path, bytes, "voodoo2.var", settings)) return 1;
#endif
    return read_directory(path, bytes, leaf, settings);
}
static void discover(struct cg_ini **settings)
{
#ifdef CIUKI_GLIDE_SST1
    const char *file = getenv("VOODOO_FILE"), *path = getenv("VOODOO_PATH");
    const char *leaf = "voodoo.ini";
#else
    const char *file = getenv("VOODOO2_FILE"), *path = getenv("VOODOO2_PATH");
    const char *leaf = "voodoo2.ini";
#endif
    if (file) { (void)read_file(file, settings); return; }
    if (!path) {
        if (read_defaults("", 0, leaf, settings)) return;
        path = getenv("PATH");
    }
    if (!path) return;
    /* DOS PATH is semicolon-separated. Windows' CRT accepts either slash.
     * Allocate the complete candidate; no truncated path is ever opened. */
    while (*path) {
        const char *end = strchr(path, ';');
        size_t bytes = end ? (size_t)(end - path) : strlen(path);
        if (bytes && bytes <= CG_INI_MAX_TEXT) {
            if (read_defaults(path, bytes, leaf, settings)) return;
        }
        if (!end) break;
        path = end + 1;
    }
}
const char *cm_voodoo_ini_get(const char *name)
{
    struct ini_cache *current = __atomic_load_n(&cache, __ATOMIC_ACQUIRE);
    if (!current) {
        struct cg_ini *settings = NULL;
        discover(&settings);
        struct ini_cache *candidate = settings ? malloc(sizeof(*candidate)) : &empty_cache;
        if (!candidate) { cg_ini_destroy(settings); return NULL; }
        if (settings) candidate->settings = settings;
        if (__atomic_compare_exchange_n(&cache, &current, candidate, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            current = candidate;
        else if (candidate != &empty_cache) { cg_ini_destroy(settings); free(candidate); }
    }
    return cg_ini_get(current->settings, name);
}
const char *cm_voodoo_ini_configuration(uint32_t *bytes)
{
    (void)cm_voodoo_ini_get("");
    struct ini_cache *current = __atomic_load_n(&cache, __ATOMIC_ACQUIRE);
    size_t count = 0;
    const char *text = current && cg_ini_has_dac(current->settings) ? cg_ini_source(current->settings, &count) : NULL;
    *bytes = (uint32_t)count;
    return text;
}
