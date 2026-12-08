/* fx-gta3: the shared PE mechanism (sdk/pe/pe.c) on an import table laid out like a SafeDisc 2 wrapped
 * executable, the kind of image Grand Theft Auto III's gta3.exe is (boot 156: "load check=
 * import-thunk-alignment", ERROR_BAD_EXE_FORMAT). Authored synthetic bytes only: no commercial data.
 *
 * Layout: .text, .rdata, .data, .rsrc and the two wrapper sections stxt774 and stxt371; an unmapped gap
 * between .data and .rsrc. The import directory starts at an odd RVA inside stxt371 and its Size covers
 * two descriptors although three precede the terminator; the wrapper's KERNEL32.dll descriptor keeps
 * its lookup and address tables at odd RVAs in stxt371; the program's own KERNEL32.dll descriptor uses
 * aligned tables in .rdata; USER32.dll has a stale OriginalFirstThunk outside the image; the terminator
 * has Name and FirstThunk 0 but other fields set. What the loaders CiukiOS follows accept (Wine 10.0
 * dlls/ntdll/loader.c import_dll/fixup_imports, ReactOS dll/ntdll/ldr/ldrpe.c LdrpSnapIAT and
 * LdrpHandleOldFormatImportDescriptors) loads; any read outside the mapped image is still refused.
 * Decision and sources: docs/validation/fx-gta3.md.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../sdk/pe/pe.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "pe import layout line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define FILE_SIZE 0x2e00u
#define IMAGE_SIZE 0x8000u
static uint8_t f[FILE_SIZE];
static const struct { const char *name; uint32_t rva, vsize, raw, offset, flags; } sections[] = {
    {".text", 0x1000, 0x1000, 0x200, 0x400, 0x60000020},
    {".rdata", 0x2000, 0x1000, 0x400, 0x600, 0x40000040},   /* read-only: the IAT is made writable */
    {".data", 0x3000, 0x1000, 0x200, 0xa00, 0xc0000040},
    {".rsrc", 0x5000, 0x200, 0x200, 0xc00, 0x40000040},     /* 0x4000-0x4fff and 0x5200-0x5fff unmapped */
    {"stxt774", 0x6000, 0x1000, 0x1000, 0xe00, 0xe0000020},
    {"stxt371", 0x7000, 0x1000, 0x1000, 0x1e00, 0xe0000040},
};
#define SECTIONS (sizeof(sections) / sizeof(*sections))
static uint32_t fo(uint32_t rva) {
    for (unsigned i = 0; i < SECTIONS; i++)
        if (rva >= sections[i].rva && rva - sections[i].rva < sections[i].raw)
            return sections[i].offset + rva - sections[i].rva;
    fprintf(stderr, "rva %#x has no file data\n", rva);
    exit(1);
}
static void w32(uint32_t rva, uint32_t v) { pe_put32(f + fo(rva), v); }
static void words(uint32_t rva, const uint32_t *v, unsigned n) { for (unsigned i = 0; i < n; i++) w32(rva + 4 * i, v[i]); }
static void hint_name(uint32_t rva, uint16_t hint, const char *name) {
    pe_put16(f + fo(rva), hint);
    memcpy(f + fo(rva + 2), name, strlen(name) + 1);
}
static void text(uint32_t rva, const char *s) { memcpy(f + fo(rva), s, strlen(s) + 1); }
static void descriptor(uint32_t rva, uint32_t oft, uint32_t stamp, uint32_t chain, uint32_t name, uint32_t ft) {
    w32(rva, oft); w32(rva + 4, stamp); w32(rva + 8, chain); w32(rva + 12, name); w32(rva + 16, ft);
}
static void directory(unsigned i, uint32_t rva, uint32_t size) {
    uint8_t *o = f + 0x80 + 24;
    pe_put32(o + 96 + i * 8, rva); pe_put32(o + 100 + i * 8, size);
}
enum { K32_STUB = 0x7180, K32 = 0x2180, USER32 = 0x2190 };
static void build(void) {
    memset(f, 0, sizeof(f));
    memcpy(f, "MZ", 2);
    pe_put32(f + 60, 0x80);
    uint8_t *pe = f + 0x80, *o = pe + 24;
    pe_put32(pe, 0x4550); pe_put16(pe + 4, 0x14c); pe_put16(pe + 6, SECTIONS); pe_put16(pe + 20, 224);
    pe_put16(pe + 22, 0x10f);
    pe_put16(o, 0x10b); pe_put32(o + 16, 0x1000); pe_put32(o + 28, 0x400000); pe_put32(o + 32, 0x1000);
    pe_put32(o + 36, 0x200); pe_put32(o + 56, IMAGE_SIZE); pe_put32(o + 60, 0x400); pe_put16(o + 68, 2);
    pe_put32(o + 92, 16);
    uint8_t *t = o + 224;
    for (unsigned i = 0; i < SECTIONS; i++, t += 40) {
        memcpy(t, sections[i].name, strlen(sections[i].name));
        pe_put32(t + 8, sections[i].vsize); pe_put32(t + 12, sections[i].rva); pe_put32(t + 16, sections[i].raw);
        pe_put32(t + 20, sections[i].offset); pe_put32(t + 36, sections[i].flags);
    }
    f[0x400] = 0xc3;
    /* The wrapper's own imports: odd RVAs in stxt371. */
    hint_name(0x71a0, 0x0126, "GetModuleHandleA");
    hint_name(0x71c0, 0x013e, "GetProcAddress");
    text(K32_STUB, "KERNEL32.dll");
    words(0x7101, (const uint32_t[]){0x71a0, 0x71c0, 0}, 3);
    words(0x7141, (const uint32_t[]){0x71a0, 0x71c0, 0}, 3);
    /* The program's own tables, aligned, in .rdata. */
    hint_name(0x2200, 0x01c2, "LoadLibraryA");
    hint_name(0x2220, 0x01be, "MessageBoxA");
    text(K32, "KERNEL32.dll");
    text(USER32, "USER32.dll");
    words(0x2100, (const uint32_t[]){0x2200, 0x80000001u, 0}, 3);
    words(0x2000, (const uint32_t[]){0x2200, 0x80000001u, 0}, 3);
    words(0x2010, (const uint32_t[]){0x2220, 0}, 2);
    /* Directory at an odd RVA; Size names two descriptors, three come before the terminator. */
    directory(1, 0x7001, 40);
    descriptor(0x7001, 0x7101, 0, 0, K32_STUB, 0x7141);
    descriptor(0x7015, 0x2100, 0, 0, K32, 0x2000);
    descriptor(0x7029, 0xdeadbeefu, 0, 0, USER32, 0x2010);       /* stale OriginalFirstThunk */
    descriptor(0x703d, 0x12345678u, 0xffffffffu, 0xffffffffu, 0, 0);
}
/* ---- PE mechanism host ---------------------------------------------------- */
static uint8_t image[IMAGE_SIZE];
static unsigned unaligned_notes, lookup_notes, other_notes, writable_calls;
static void diagnostic(void *ctx, const char *why) {
    (void)ctx;
    if (!strcmp(why, "import-thunk-unaligned-accepted")) unaligned_notes++;
    else if (!strcmp(why, "import-lookup-outside-image-ignored")) lookup_notes++;
    else other_notes++;
}
static int writable(void *ctx, struct pe_image *p, uint32_t rva, uint32_t bytes) {
    (void)ctx; (void)p; (void)rva; (void)bytes; writable_calls++; return 1;
}
static void *allocate(void *ctx, uint32_t preferred, uint32_t bytes, uint32_t *base) {
    (void)ctx; CHECK(bytes == IMAGE_SIZE); *base = preferred; return image;
}
static void release(void *ctx, void *v, uint32_t bytes) { (void)ctx; (void)v; (void)bytes; }
static const struct pe_ops ops = {.diagnostic = diagnostic, .writable = writable, .allocate = allocate, .release = release};
struct bound { struct pe_image *pe; const char *module[8]; unsigned modules; char symbol[8][32]; uint32_t iat[8]; unsigned symbols; };
static int on_descriptor(void *ctx, const struct pe_import *i) {
    struct bound *b = ctx;
    CHECK(b->modules < 8);
    b->module[b->modules++] = i->module;
    return 1;
}
static uint32_t address(const struct pe_import *i) {
    return 0x7ff00000u + (i->name ? (uint32_t)strlen(i->name) * 16u : i->ordinal);
}
static int on_symbol(void *ctx, const struct pe_import *i) {
    struct bound *b = ctx;
    struct pe_image *p = b->pe;
    CHECK(b->symbols < 8);
    snprintf(b->symbol[b->symbols], sizeof(b->symbol[0]), "%s", i->name ? i->name : "#");
    b->iat[b->symbols++] = i->iat;
    if (!pe_write(p, i->iat, 4)) return 0;
    pe_put32(p->image + i->iat, address(i));
    return 1;
}
static void reset(void) { unaligned_notes = lookup_notes = other_notes = writable_calls = 0; }
static int load(struct pe_image *p, struct pe_error *e) {
    reset();
    return pe_parse(p, f, sizeof(f), e, &ops) && pe_allocate_image(p);
}
static void refused(const char *why) {
    static struct pe_image p;
    struct pe_error e = {0};
    int ok = load(&p, &e);
    if (ok) {
        struct bound b = {.pe = &p};
        ok = pe_walk_imports(&p, &b, on_descriptor, on_symbol);
    }
    if (ok || !e.reason || strcmp(e.reason, why))
        fprintf(stderr, "expected refusal %s, got %s\n", why, ok ? "success" : e.reason ? e.reason : "NULL");
    CHECK(!ok && e.code == 193 && e.reason && !strcmp(e.reason, why));
}
/* Round 2: with a directory argument, the case's bytes go to <dir>/<name>.bin so that test_loader.py
 * checks scripts/win32/census.py, the loader's mirror, on the same image. */
static const char *dump_dir;
static void dump(const char *name) {
    if (!dump_dir) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.bin", dump_dir, name);
    FILE *o = fopen(path, "wb");
    CHECK(o && fwrite(f, 1, sizeof(f), o) == sizeof(f) && !fclose(o));
}
int main(int argc, char **argv) {
    dump_dir = argc > 1 ? argv[1] : NULL;
    static struct pe_image p;
    struct pe_error e = {0};
    /* 1. The wrapped layout loads and binds; the IAT is written at its odd RVAs. */
    build();
    CHECK(load(&p, &e));
    CHECK(unaligned_notes == 1 && lookup_notes == 1 && !other_notes);   /* once per image */
    struct bound b = {.pe = &p};
    CHECK(pe_walk_imports(&p, &b, on_descriptor, on_symbol));
    CHECK(unaligned_notes == 1 && lookup_notes == 1 && !other_notes);
    CHECK(b.modules == 3 && !strcmp(b.module[0], "KERNEL32.dll") && !strcmp(b.module[1], "KERNEL32.dll") &&
          !strcmp(b.module[2], "USER32.dll"));
    static const struct { const char *name; uint32_t iat, value; } want[] = {
        {"GetModuleHandleA", 0x7141, 0x7ff00000u + 16 * 16}, {"GetProcAddress", 0x7145, 0x7ff00000u + 14 * 16},
        {"LoadLibraryA", 0x2000, 0x7ff00000u + 12 * 16}, {"#", 0x2004, 0x7ff00001u},
        {"MessageBoxA", 0x2010, 0x7ff00000u + 11 * 16},
    };
    CHECK(b.symbols == 5 && writable_calls == 5);
    for (unsigned i = 0; i < 5; i++) {
        CHECK(!strcmp(b.symbol[i], want[i].name) && b.iat[i] == want[i].iat);
        CHECK(pe_u32(image + want[i].iat) == want[i].value);
    }
    CHECK(pe_u32(image + 0x7149) == 0 && pe_u32(image + 0x2008) == 0 && pe_u32(image + 0x2014) == 0);
    CHECK(pe_u32(image + 0x7101) == 0x71a0);   /* the lookup table is never written */
    puts("PASS fx-gta3 wrapped layout: odd directory, odd lookup/address tables in stxt371, stale "
         "OriginalFirstThunk, short Size and a non-zero terminator load and bind; notes once per image");
    /* 2. An aligned, conventional image reports nothing. */
    build();
    directory(1, 0x7200, 60);
    descriptor(0x7200, 0x2100, 0, 0, K32, 0x2000);
    descriptor(0x7214, 0x2300, 0, 0, USER32, 0x2010);
    words(0x2300, (const uint32_t[]){0x2220, 0}, 2);
    CHECK(load(&p, &e) && !unaligned_notes && !lookup_notes && !other_notes);
    puts("PASS fx-gta3 aligned image: no unaligned or lookup note");
    /* 3. A lookup table that straddles stxt774 and stxt371 at an odd RVA. */
    build();
    w32(0x6ffe, 0x71a0); w32(0x7002, 0);   /* entry 0 crosses the section boundary, entry 1 ends it */
    descriptor(0x7015, 0x6ffe, 0, 0, K32, 0x2000);
    words(0x2000, (const uint32_t[]){0x71a0, 0}, 2);
    directory(1, 0x7015, 40);
    descriptor(0x7029, 0, 0, 0, 0, 0);
    CHECK(load(&p, &e) && unaligned_notes == 1);
    puts("PASS fx-gta3 odd lookup table across two contiguous sections");
    /* 4. What still fails closed: reads outside the mapped image. */
    build();
    w32(0x7ff9, 0x71a0);                       /* entry 0 inside, entry 1 crosses SizeOfImage */
    descriptor(0x7001, 0x7ff9, 0, 0, K32_STUB, 0x7141);
    refused("rva-bounds");
    build();
    descriptor(0x7001, 0x4001, 0, 0, K32_STUB, 0x7141);   /* lookup table in the unmapped gap */
    refused("rva-unmapped");
    build();
    descriptor(0x7001, 0, 0, 0, K32_STUB, 0x5201);        /* address table in the unmapped gap */
    refused("rva-unmapped");
    build();
    directory(1, 0x7fec, 20);                              /* no terminator before the image ends */
    descriptor(0x7fec, 0x7101, 0, 0, K32_STUB, 0x7141);
    refused("rva-bounds");
    build();
    words(0x7101, (const uint32_t[]){0x71a0, 0x7ffe, 0}, 3); /* hint/name crossing SizeOfImage */
    refused("rva-bounds");
    build();
    words(0x7141, (const uint32_t[]){0x71a0, 0x8100000bu, 0}, 3);
    descriptor(0x7001, 0, 0, 0, K32_STUB, 0x7141);        /* reserved ordinal bits, odd table */
    refused("import-ordinal-reserved-bits");
    puts("PASS fx-gta3 out-of-image reads refused: table across SizeOfImage, lookup/address table in a gap, "
         "unterminated list, name across SizeOfImage, reserved ordinal bits");
    /* 5. OriginalFirstThunk in the headers is ignored too (ReactOS LdrpSnapIAT: below SizeOfHeaders). */
    build();
    descriptor(0x7001, 0x100, 0, 0, K32_STUB, 0x7141);
    CHECK(load(&p, &e) && lookup_notes == 1);
    b = (struct bound){.pe = &p};
    CHECK(pe_walk_imports(&p, &b, on_descriptor, on_symbol) && b.symbols == 5 && !strcmp(b.symbol[0], "GetModuleHandleA"));
    puts("PASS fx-gta3 OriginalFirstThunk below SizeOfHeaders falls back to FirstThunk");
    /* 6. A descriptor with an empty thunk list (the wrapper's "nothing" import) names a DLL that is not
     * loaded: no descriptor callback, no symbol; its tables must still lie inside the image. */
    build();
    text(0x71e0, "NOSUCH32.dll");
    w32(0x7161, 0); w32(0x7165, 0);
    descriptor(0x7029, 0x7161, 0, 0, 0x71e0, 0x7165);   /* odd, empty lookup and address tables */
    descriptor(0x703d, 0, 0, 0, USER32, 0x2010);
    descriptor(0x7051, 0, 0, 0, 0, 0);
    CHECK(load(&p, &e));
    b = (struct bound){.pe = &p};
    CHECK(pe_walk_imports(&p, &b, on_descriptor, on_symbol));
    CHECK(b.modules == 3 && !strcmp(b.module[2], "USER32.dll") && b.symbols == 5);
    for (unsigned i = 0; i < b.modules; i++) CHECK(strcmp(b.module[i], "NOSUCH32.dll"));
    build();
    descriptor(0x7029, 0, 0, 0, 0x71e0, 0x7ffe);          /* empty list whose IAT crosses SizeOfImage */
    refused("rva-bounds");
    puts("PASS fx-gta3 empty thunk list: its DLL is not loaded, its address table is still bounded");
    /* 7. Round 3: contract [F5] (win32-personality-contract.md) is binding: "an empty or absent
     * original-first-thunk table (Borland style) MUST use the IAT itself". An in-image OFT whose first
     * word is 0, with an address table naming functions, binds through that address table, as an absent
     * OFT does. Wine 10.0 import_dll would skip the DLL here ("import_list = OriginalFirstThunk ? OFT :
     * IAT; if (!import_list->u1.Ordinal) Skipping unused import"); the difference is recorded in
     * docs/validation/fx-gta3.md. */
    build();
    w32(0x7161, 0);
    descriptor(0x7001, 0x7161, 0, 0, K32_STUB, 0x7141);
    dump("empty-lookup-full-iat");
    CHECK(load(&p, &e));
    b = (struct bound){.pe = &p};
    CHECK(pe_walk_imports(&p, &b, on_descriptor, on_symbol));
    CHECK(b.modules == 3 && !strcmp(b.module[0], "KERNEL32.dll") && b.symbols == 5);
    CHECK(!strcmp(b.symbol[0], "GetModuleHandleA") && writable_calls == 5);
    /* The same image with no OFT at all binds identically (Borland style). */
    build();
    descriptor(0x7001, 0, 0, 0, K32_STUB, 0x7141);
    dump("no-lookup-full-iat");
    CHECK(load(&p, &e));
    struct bound c = (struct bound){.pe = &p};
    CHECK(pe_walk_imports(&p, &c, on_descriptor, on_symbol) && c.modules == b.modules && c.symbols == b.symbols);
    for (unsigned i = 0; i < b.symbols; i++) CHECK(!strcmp(b.symbol[i], c.symbol[i]));
    puts("PASS fx-gta3 empty lookup list with a full address table binds through the address table (contract F5)");
    /* 8. Round 2 (F5): a skipped descriptor's DLL name is still read (Wine import_dll reads it first). */
    build();
    w32(0x7161, 0);
    f[fo(0x7ffe)] = 'A'; f[fo(0x7fff)] = 'B';
    descriptor(0x7001, 0x7161, 0, 0, 0x7ffe, 0x7165);        /* empty lists; name runs across SizeOfImage */
    dump("skipped-name-across-end");
    refused("rva-bounds");
    build();
    descriptor(0x7001, 0x7161, 0, 0, 0x4800, 0x7165);        /* empty lists; name in the unmapped gap */
    dump("skipped-name-unmapped");
    refused("rva-unmapped");
    build();
    dump("wrapped");
    puts("PASS fx-gta3 skipped descriptor: its DLL name is still bounded");
    return 0;
}
