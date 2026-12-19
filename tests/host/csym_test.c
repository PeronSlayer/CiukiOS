/* fx-hlfps item 4: the kernel's .csym reader (proc/win32/csym.h) against the
 * table scripts/win32/symtab.py appended to a real module, and against
 * damaged tables. Arguments: the section's bytes, the section's RVA, and a
 * file of "rva name offset" lines (name "-": no function) that symtab.lookup
 * computed for the same image. With "--image MODULE QUERIES" the module is
 * mapped at its preferred base as the loader maps it and the production
 * profile_symbols (proc/win32/diagnostics.c, copied verbatim by
 * tests/host/win32/test_hlfps.py into the file CSYM_PROFILE_SYMBOLS names)
 * finds its .csym through the section table, as w32_profile_symbol does in
 * the process's context before csym_find.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/proc/win32/csym.h"

struct blob { uint8_t *data; uint32_t bytes, base; unsigned reads; };
static int blob_read(void *context, void *dst, uint32_t address, uint32_t bytes)
{
    struct blob *b = context;
    b->reads++;
    if (address < b->base || address - b->base > b->bytes || bytes > b->bytes - (address - b->base))
        return -1;
    memcpy(dst, b->data + (address - b->base), bytes);
    return 0;
}
static bool find(struct blob *b, uint32_t rva, char name[CSYM_NAME], uint32_t *offset)
{
    struct csym_header h;
    if (blob_read(b, &h, b->base, sizeof(h)) || !csym_header_valid(&h, b->bytes))
        return false;
    return csym_find(blob_read, b, b->base, b->bytes, &h, rva, name, offset);
}
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void damaged(void)
{
    /* Three functions at 0x1000, 0x1100, 0x1200 in a 64-byte table. */
    uint8_t t[64] = {0};
    put32(t, CSYM_MAGIC); put32(t + 4, 1); put32(t + 8, 3); put32(t + 12, 40);
    put32(t + 16, 0x1000); put32(t + 20, 0); put32(t + 24, 0x1100); put32(t + 28, 2);
    put32(t + 32, 0x1200); put32(t + 36, 4);
    memcpy(t + 40, "a\0b\0c!d\0", 8);
    struct blob b = {t, sizeof(t), 0x5000, 0};
    char name[CSYM_NAME]; uint32_t offset = 0;
    assert(find(&b, 0x1000, name, &offset) && !strcmp(name, "a") && !offset);
    assert(find(&b, 0x11ff, name, &offset) && !strcmp(name, "b") && offset == 0xff);
    assert(find(&b, 0x9000, name, &offset) && !strcmp(name, "c_d") && offset == 0x7e00); /* reduced to [A-Za-z0-9_$@?.] */
    assert(!find(&b, 0x0fff, name, &offset));                                            /* before the first */
    /* An unterminated last name ends at the section. */
    memcpy(t + 44, "cdefghijklmnopqrstuv", 20); /* no NUL in the section */
    assert(find(&b, 0x1200, name, &offset) && !strcmp(name, "cdefghijklmnopqrstuv"));
    memcpy(t + 44, "c!d\0", 4);
    /* Header damage: magic, version, count, names inside the entries or
     * past the section, a name offset past the section. */
    put32(t, 0); assert(!find(&b, 0x1000, name, &offset)); put32(t, CSYM_MAGIC);
    put32(t + 4, 2); assert(!find(&b, 0x1000, name, &offset)); put32(t + 4, 1);
    put32(t + 8, 0); assert(!find(&b, 0x1000, name, &offset));
    put32(t + 8, 4); assert(!find(&b, 0x1000, name, &offset));
    put32(t + 8, CSYM_COUNT_MAX + 1); assert(!find(&b, 0x1000, name, &offset)); put32(t + 8, 3);
    put32(t + 12, 64); assert(!find(&b, 0x1000, name, &offset)); put32(t + 12, 40);
    put32(t + 20, 24); assert(!find(&b, 0x1000, name, &offset)); put32(t + 20, 0);
    /* A huge declared count is never walked: at most CSYM_PROBES + 1 entry
     * reads and one name read per lookup. */
    uint32_t big_bytes = 16 + 8 * CSYM_COUNT_MAX + 8;
    uint8_t *big = calloc(1, big_bytes);
    assert(big);
    put32(big, CSYM_MAGIC); put32(big + 4, 1); put32(big + 8, CSYM_COUNT_MAX); put32(big + 12, 16 + 8 * CSYM_COUNT_MAX);
    for (uint32_t i = 0; i < CSYM_COUNT_MAX; i++) { put32(big + 16 + 8 * i, 0x1000 + 16 * i); put32(big + 20 + 8 * i, 0); }
    memcpy(big + 16 + 8 * CSYM_COUNT_MAX, "f\0", 2);
    struct blob g = {big, big_bytes, 0x10000, 0};
    assert(find(&g, 0x1000 + 16 * 12345 + 3, name, &offset) && !strcmp(name, "f") && offset == 3);
    assert(g.reads <= 1 + CSYM_PROBES + 2);
    free(big);
}
#ifdef CSYM_PROFILE_SYMBOLS
/* The kernel's names for the copied function: a process whose memory is the
 * mapped image, read with ua_read's contract (0 or an error). */
struct process { struct blob *memory; };
static int ua_read(struct blob *memory, void *dst, uint32_t address, uint32_t bytes)
{
    return blob_read(memory, dst, address, bytes);
}
#include CSYM_PROFILE_SYMBOLS
static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t get16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
/* MODULE mapped at its preferred base: the headers, then every section's
 * raw data at its RVA (the rest zero), SizeOfImage bytes in all. */
static void map_image(const uint8_t *file, uint32_t size, struct blob *image)
{
    assert(size > 64);
    uint32_t pe = get32(file + 60);
    assert(pe < size - 248 && !memcmp(file + pe, "PE\0\0", 4));
    uint16_t sections = get16(file + pe + 6), optional = get16(file + pe + 20);
    const uint8_t *opt = file + pe + 24;
    image->base = get32(opt + 28);
    image->bytes = get32(opt + 56);
    uint32_t headers = get32(opt + 60), table = pe + 24 + optional;
    assert(image->bytes && image->bytes < 64 * 1024 * 1024 && headers <= size && headers <= image->bytes);
    image->data = calloc(1, image->bytes);
    assert(image->data);
    memcpy(image->data, file, headers);
    for (unsigned i = 0; i < sections; i++) {
        const uint8_t *row = file + table + 40 * i;
        uint32_t va = get32(row + 12), raw = get32(row + 16), at = get32(row + 20);
        uint32_t n = raw < get32(row + 8) || !get32(row + 8) ? raw : get32(row + 8);
        assert(at <= size && n <= size - at && va <= image->bytes && n <= image->bytes - va);
        memcpy(image->data + va, file + at, n);
    }
}
static int image_mode(const char *module, const char *queries)
{
    FILE *f = fopen(module, "rb");
    assert(f);
    assert(!fseek(f, 0, SEEK_END));
    long size = ftell(f);
    assert(size > 64 && size < 16 * 1024 * 1024);
    rewind(f);
    uint8_t *file = malloc((size_t)size);
    assert(file && fread(file, 1, (size_t)size, f) == (size_t)size);
    fclose(f);
    struct blob image = {0};
    map_image(file, (uint32_t)size, &image);
    free(file);
    struct process p = {&image};
    uint32_t sym = 0, sym_bytes = 0;
    /* Not found: a module size that ends before the table, a base whose
     * headers are not there. */
    assert(!profile_symbols(&p, image.base, 63, &sym, &sym_bytes));
    assert(!profile_symbols(&p, image.base + 0x1000, image.bytes - 0x1000, &sym, &sym_bytes));
    assert(profile_symbols(&p, image.base, image.bytes, &sym, &sym_bytes));
    assert(sym > image.base && sym_bytes >= 16 && sym - image.base + sym_bytes <= image.bytes);
    uint32_t got = sym - image.base, end = got + sym_bytes;
    assert(!profile_symbols(&p, image.base, end - 1, &sym, &sym_bytes));
    assert(profile_symbols(&p, image.base, image.bytes, &sym, &sym_bytes) && sym - image.base == got);
    FILE *q = fopen(queries, "r");
    assert(q);
    unsigned checked = 0, named = 0, rva, off;
    char expect[64];
    while (fscanf(q, "%x %63s %x", &rva, expect, &off) == 3) {
        /* w32_profile_symbol after profile_symbols: the header from the
         * process's memory, then csym_find with address - base. */
        struct csym_header h;
        char name[CSYM_NAME]; uint32_t offset = 0;
        bool ok = !ua_read(&image, &h, sym, sizeof(h)) && csym_header_valid(&h, sym_bytes) &&
                  csym_find(blob_read, &image, sym, sym_bytes, &h, rva, name, &offset);
        if (!strcmp(expect, "-")) assert(!ok);
        else {
            if (!ok || strcmp(name, expect) || offset != off) {
                fprintf(stderr, "image rva %x: %s+%x, expected %s+%x\n", rva, ok ? name : "-", offset, expect, off);
                return 1;
            }
            named++;
        }
        checked++;
    }
    fclose(q);
    /* A module whose .csym was renamed has no table. */
    uint32_t pe = get32(image.data + 60);
    uint8_t *table = image.data + pe + 24 + get16(image.data + pe + 20);
    for (unsigned i = 0; i < get16(image.data + pe + 6); i++)
        if (!memcmp(table + 40 * i, ".csym\0\0\0", 8)) table[40 * i + 1] = 'x';
    assert(!profile_symbols(&p, image.base, image.bytes, &sym, &sym_bytes));
    free(image.data);
    assert(checked > 100 && named > 100);
    printf("PASS fx-hlfps profile_symbols: mapped image, .csym at rva %x (%u bytes), %u lookups (%u named) as symtab.py\n",
           got, end - got, checked, named);
    return 0;
}
#endif
int main(int argc, char **argv)
{
    damaged();
#ifdef CSYM_PROFILE_SYMBOLS
    if (argc == 4 && !strcmp(argv[1], "--image"))
        return image_mode(argv[2], argv[3]);
#endif
    if (argc != 4) {
        puts("PASS fx-hlfps .csym reader: damaged tables");
        return 0;
    }
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    assert(!fseek(f, 0, SEEK_END));
    long size = ftell(f);
    assert(size > 16 && size < 4 * 1024 * 1024);
    rewind(f);
    struct blob b = {malloc((size_t)size), (uint32_t)size, (uint32_t)strtoul(argv[2], 0, 16), 0};
    assert(b.data && fread(b.data, 1, b.bytes, f) == b.bytes);
    fclose(f);
    FILE *q = fopen(argv[3], "r");
    assert(q);
    unsigned checked = 0, named = 0;
    char expect[64];
    unsigned rva, off;
    while (fscanf(q, "%x %63s %x", &rva, expect, &off) == 3) {
        char name[CSYM_NAME]; uint32_t offset = 0;
        /* The table holds RVAs; the kernel passes address - base. */
        bool ok = find(&b, rva, name, &offset);
        if (!strcmp(expect, "-")) assert(!ok);
        else {
            if (!ok || strcmp(name, expect) || offset != off) {
                fprintf(stderr, "rva %x: %s+%x, expected %s+%x\n", rva, ok ? name : "-", offset, expect, off);
                return 1;
            }
            named++;
        }
        checked++;
    }
    fclose(q);
    free(b.data);
    assert(checked > 100 && named > 100);
    printf("PASS fx-hlfps .csym reader: damaged tables, %u lookups (%u named) as symtab.py\n", checked, named);
    return 0;
}
