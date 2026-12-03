/* Kernel module ELF loader core (docs/design/kernel-modules.md KM2, KM5,
 * KM9 steps 6-11). Pure: no allocation, I/O or logging, so the kernel and
 * the ASan/UBSan host fixtures run the same code.
 *
 * Sources: the SCO i386 ABI (1997) ("The Intel386 architecture uses only
 * Elf32_Rel relocation entries, the field to be relocated holds the
 * addend"; R_386_32 = S+A, R_386_PC32 = S+A-P, R_386_PLT32 = L+A-P); Linux
 * v6.12 arch/x86/kernel/module.c apply_relocate (R_386_32, PC32, PLT32,
 * anything else "Unknown relocation"), kernel/module/main.c
 * simplify_symbols (SHN_COMMON refused; every missing symbol reported
 * before failing) and kernel/module/strict_rwx.c (W|X sections refused);
 * Linux bb73d07148c4 (R_386_PLT32 treated as R_386_PC32 in a kernel with no
 * PLT). Every value taken from the file is bounded with checked arithmetic
 * before it is used as an offset (KM5 "Bounds"); relocation values
 * themselves wrap modulo 2^32 as the ABI defines.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kmod.h>

#define EHDR_BYTES 52u
#define SHDR_BYTES 40u
#define SYM_BYTES 16u
#define REL_BYTES 8u
#define SHT_NULL 0u
#define SHT_PROGBITS 1u
#define SHT_SYMTAB 2u
#define SHT_STRTAB 3u
#define SHT_RELA 4u
#define SHT_NOBITS 8u
#define SHT_REL 9u
#define SHF_WRITE 1u
#define SHF_ALLOC 2u
#define SHF_EXECINSTR 4u
#define SHF_MERGE 0x10u
#define SHF_STRINGS 0x20u
#define SHF_INFO_LINK 0x40u
#define SHF_TLS 0x400u
#define SHN_UNDEF 0u
#define SHN_LORESERVE 0xff00u
#define SHN_ABS 0xfff1u
#define SHN_COMMON 0xfff2u
#define STB_LOCAL 0u
#define STB_GLOBAL 1u
#define STB_WEAK 2u
#define STT_OBJECT 1u
#define STT_FUNC 2u
#define STT_SECTION 3u
#define STT_FILE 4u
#define STT_TLS 6u
#define STT_NOTYPE 0u
#define R_386_NONE 0u
#define R_386_32 1u
#define R_386_PC32 2u
#define R_386_PLT32 4u
#define RUN_RO 1u
#define RUN_RW 2u
#define PAGE 4096u
#define MAX_RUN_BYTES (16u * 1024u * 1024u)

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v)
{ p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static const char *const reasons[KMOD_REASONS] = {
    [KMOD_OK] = "ok", [KMOD_R_SAFE_MODE] = "safe_mode", [KMOD_R_CLASS_SKIPPED] = "class_skipped",
    [KMOD_R_POLICY] = "policy", [KMOD_R_ASD_SKIPPED] = "asd_skipped",
    [KMOD_R_ATTEMPT_MARKER] = "attempt_marker", [KMOD_R_MEMORY] = "memory",
    [KMOD_R_FILE_OPEN] = "file_open", [KMOD_R_FILE_SIZE] = "file_size", [KMOD_R_FILE_READ] = "file_read",
    [KMOD_R_HASH] = "hash", [KMOD_R_ELF_HEADER] = "elf_header", [KMOD_R_ELF_SECTION] = "elf_section",
    [KMOD_R_ELF_SYMBOL] = "elf_symbol", [KMOD_R_WX_SECTION] = "wx_section",
    [KMOD_R_DESCRIPTOR] = "descriptor", [KMOD_R_IMPORT_MISSING] = "import_missing",
    [KMOD_R_IMPORT_VERSION] = "import_version", [KMOD_R_LAYOUT] = "layout",
    [KMOD_R_RELOCATION_TYPE] = "relocation_type", [KMOD_R_RELOCATION_RANGE] = "relocation_range",
    [KMOD_R_CONTRACT] = "contract", [KMOD_R_EXPORTS_VERSION] = "exports_version",
    [KMOD_R_LAYOUT_VERSION] = "layout_version", [KMOD_R_PROVIDER] = "provider",
    [KMOD_R_SCHEMA] = "schema", [KMOD_R_META] = "meta", [KMOD_R_CHECKPOINT] = "checkpoint",
    [KMOD_R_INIT] = "init", [KMOD_R_VOLUME_NOT_READY] = "volume_not_ready",
    [KMOD_R_DEFUNCT] = "defunct", [KMOD_R_UNKNOWN_MODULE] = "unknown_module",
    [KMOD_R_BUSY] = "busy", [KMOD_R_NOT_BOUND] = "not_bound",
};
const char *kmod_reason_name(enum kmod_reason r)
{ return (unsigned)r < KMOD_REASONS && reasons[r] ? reasons[r] : "unknown"; }

static void elf_copy_text(char *out, unsigned size, const char *in)
{
    unsigned i = 0;
    if (in) for (; i + 1 < size && in[i]; i++) out[i] = in[i];
    out[i] = 0;
}
static int fail(struct kmod_error *err, enum kmod_reason r, const char *field)
{
    if (err) {
        err->reason = r;
        if (!err->error) err->error = -8; /* -ENOEXEC, CiukiOS abi.h value */
        if (field) elf_copy_text(err->field, sizeof(err->field), field);
    }
    return -1;
}
static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int prefix(const char *s, const char *p, bool exact_or_dot)
{
    while (*p) if (*s++ != *p++) return 0;
    return !exact_or_dot || !*s || *s == '.';
}

/* Section header accessors (the table was bounds-checked by check). */
struct shdr { uint32_t name, type, flags, addr, offset, size, link, info, align, entsize; };
static void shdr_at(const struct kmod_elf *e, uint32_t i, struct shdr *s)
{
    const uint8_t *p = e->file + rd32(e->file + 32) + i * SHDR_BYTES;
    s->name = rd32(p); s->type = rd32(p + 4); s->flags = rd32(p + 8); s->addr = rd32(p + 12);
    s->offset = rd32(p + 16); s->size = rd32(p + 20); s->link = rd32(p + 24); s->info = rd32(p + 28);
    s->align = rd32(p + 32); s->entsize = rd32(p + 36);
}
/* A NUL-terminated name inside string table section `table`, or NULL. */
static const char *strtab_name(const struct kmod_elf *e, uint32_t table, uint32_t offset)
{
    struct shdr s;
    shdr_at(e, table, &s);
    if (offset >= s.size) return 0;
    const char *base = (const char *)e->file + s.offset;
    for (uint32_t i = offset; i < s.size; i++) if (!base[i]) return base + offset;
    return 0;
}
struct sym { uint32_t name, value, size; uint8_t info, other; uint16_t shndx; };
static void sym_at(const struct kmod_elf *e, uint32_t i, struct sym *y)
{
    struct shdr s;
    shdr_at(e, e->symtab, &s);
    const uint8_t *p = e->file + s.offset + i * SYM_BYTES;
    y->name = rd32(p); y->value = rd32(p + 4); y->size = rd32(p + 8);
    y->info = p[12]; y->other = p[13]; y->shndx = (uint16_t)rd16(p + 14);
}

enum kind { K_TEXT = 1, K_RODATA, K_INFO, K_DATA, K_BSS, K_SYMTAB, K_STRTAB, K_REL, K_META, K_VERSIONS,
            K_VERSIONS_EXT, K_NULL };
static int classify(const char *name, const struct shdr *s, uint32_t index, struct kmod_error *err)
{
    uint32_t wx = SHF_WRITE | SHF_EXECINSTR;
    if (!index) return s->type == SHT_NULL ? K_NULL : fail(err, KMOD_R_ELF_SECTION, "null");
    if ((s->flags & wx) == wx) return fail(err, KMOD_R_WX_SECTION, name);
    if (s->type == SHT_RELA) return fail(err, KMOD_R_ELF_SECTION, name);
    if (s->flags & SHF_TLS) return fail(err, KMOD_R_ELF_SECTION, name);
    if (s->align > PAGE || (s->align & (s->align - 1u)))
        return fail(err, KMOD_R_ELF_SECTION, name);
    uint32_t allowed_extra = SHF_MERGE | SHF_STRINGS;
    if (s->flags & SHF_ALLOC) {
        if (prefix(name, ".text", true) && s->type == SHT_PROGBITS &&
            (s->flags & ~allowed_extra) == (SHF_ALLOC | SHF_EXECINSTR)) return K_TEXT;
        if (prefix(name, ".rodata", true) && s->type == SHT_PROGBITS &&
            (s->flags & ~allowed_extra) == SHF_ALLOC) return K_RODATA;
        if (streq(name, ".ckm.info") && s->type == SHT_PROGBITS && s->flags == SHF_ALLOC) return K_INFO;
        if (prefix(name, ".data", true) && s->type == SHT_PROGBITS && s->flags == (SHF_ALLOC | SHF_WRITE))
            return K_DATA;
        if (prefix(name, ".bss", true) && s->type == SHT_NOBITS && s->flags == (SHF_ALLOC | SHF_WRITE))
            return K_BSS;
        return fail(err, KMOD_R_ELF_SECTION, name);
    }
    if (s->type == SHT_SYMTAB && streq(name, ".symtab")) return K_SYMTAB;
    if (s->type == SHT_STRTAB && (streq(name, ".strtab") || streq(name, ".shstrtab"))) return K_STRTAB;
    if (s->type == SHT_REL && prefix(name, ".rel", false) && !(s->flags & ~SHF_INFO_LINK)) return K_REL;
    if (s->type == SHT_PROGBITS && !s->flags && streq(name, ".ckm.meta")) return K_META;
    if (s->type == SHT_PROGBITS && !s->flags && streq(name, ".ckm.versions")) return K_VERSIONS;
    if (s->type == SHT_PROGBITS && !s->flags && streq(name, ".ckm.versions_ext")) return K_VERSIONS_EXT;
    return fail(err, KMOD_R_ELF_SECTION, name);
}

/* fx-kmodext: Linux extended modversions use full NUL-terminated names and
 * u32 CRCs (kernel/module/version.c, scripts/mod/modpost.c). CKM packs each
 * CRC beside its name in one non-allocated section (KM2). Bound the entire
 * record before advancing; neither a cast nor a rounded-up offset is valid. */
static bool extended_record(const uint8_t *data, uint32_t size, uint32_t *offset, const char **name)
{
    uint32_t off = *offset;
    if (off > size || size - off < 4u) return false;
    uint32_t start = off + 4u, end = start;
    while (end < size && data[end]) end++;
    if (end == size || end - start < CKM_VERSION_NAME_BYTES) return false;
    *name = (const char *)data + start;
    *offset = end + 1u;
    return true;
}
static bool extended_versions_valid(const uint8_t *data, uint32_t size)
{
    uint32_t off = 0;
    const char *previous = 0;
    while (off < size) {
        const char *name;
        if (!extended_record(data, size, &off, &name)) return false;
        if (previous) {
            const unsigned char *a = (const unsigned char *)previous, *b = (const unsigned char *)name;
            while (*a && *a == *b) { a++; b++; }
            if (*a >= *b) return false; /* strictly sorted: no duplicate version for an import */
        }
        previous = name;
    }
    return true;
}

/* Append a section to a run: honour its alignment, check the total. */
static bool place(uint32_t *cursor, uint32_t size, uint32_t align, uint32_t *offset)
{
    uint32_t a = align ? align : 1u, at;
    if (__builtin_add_overflow(*cursor, a - 1u, &at)) return false;
    at &= ~(a - 1u);
    uint32_t end;
    if (__builtin_add_overflow(at, size, &end) || end > MAX_RUN_BYTES) return false;
    *offset = at;
    *cursor = end;
    return true;
}

int kmod_elf_check(const uint8_t *f, uint32_t size, struct kmod_elf *e, struct kmod_error *err)
{
    __builtin_memset(e, 0, sizeof(*e));
    if (err) __builtin_memset(err, 0, sizeof(*err));
    e->file = f;
    e->size = size;
    /* Header: ELF32, LSB, current version, ET_REL, EM_386, no program headers. */
    if (!f || size < EHDR_BYTES || f[0] != 0x7f || f[1] != 'E' || f[2] != 'L' || f[3] != 'F' ||
        f[4] != 1 || f[5] != 1 || f[6] != 1 || rd16(f + 16) != 1 || rd16(f + 18) != 3 ||
        rd32(f + 20) != 1 || rd32(f + 36) != 0 || rd16(f + 40) != EHDR_BYTES ||
        rd16(f + 44) != 0 || rd32(f + 28) != 0 || rd16(f + 46) != SHDR_BYTES)
        return fail(err, KMOD_R_ELF_HEADER, "header");
    uint32_t shoff = rd32(f + 32), shnum = rd16(f + 48), shstrndx = rd16(f + 50), shend;
    if (!shnum || shnum > KMOD_ELF_SECTIONS_MAX || shstrndx >= shnum ||
        __builtin_mul_overflow(shnum, SHDR_BYTES, &shend) ||
        __builtin_add_overflow(shend, shoff, &shend) || shend > size)
        return fail(err, KMOD_R_ELF_HEADER, "sections");
    e->shnum = shnum;
    e->shstrndx = shstrndx;
    /* Section bounds, links and string tables, before any name is read. */
    for (uint32_t i = 0; i < shnum; i++) {
        struct shdr s;
        shdr_at(e, i, &s);
        uint32_t end;
        if (s.type != SHT_NOBITS && (__builtin_add_overflow(s.offset, s.size, &end) || end > size))
            return fail(err, KMOD_R_ELF_SECTION, "bounds");
        if (s.link >= shnum || (s.type == SHT_REL && s.info >= shnum))
            return fail(err, KMOD_R_ELF_SECTION, "link");
        if (s.type != SHT_REL && s.type != SHT_SYMTAB && s.link)
            return fail(err, KMOD_R_ELF_SECTION, "link");
        if (s.addr) return fail(err, KMOD_R_ELF_SECTION, "address");
    }
    struct shdr names;
    shdr_at(e, shstrndx, &names);
    if (names.type != SHT_STRTAB || !names.size) return fail(err, KMOD_R_ELF_SECTION, "shstrtab");
    uint8_t kind[KMOD_ELF_SECTIONS_MAX];
    uint32_t text = 0, ro = 0, rw = 0;
    e->symtab = e->strtab = e->versions = e->info = 0;
    for (uint32_t i = 0; i < shnum; i++) {
        struct shdr s;
        shdr_at(e, i, &s);
        const char *name = strtab_name(e, shstrndx, s.name);
        if (!name) return fail(err, KMOD_R_ELF_SECTION, "name");
        int k = classify(name, &s, i, err);
        if (k < 0) return -1;
        kind[i] = (uint8_t)k;
        if (k == K_SYMTAB) {
            if (e->symtab || s.entsize != SYM_BYTES || s.size % SYM_BYTES || !s.size)
                return fail(err, KMOD_R_ELF_SECTION, ".symtab");
            e->symtab = i;
        } else if (k == K_REL) {
            if (s.entsize != REL_BYTES || s.size % REL_BYTES) return fail(err, KMOD_R_ELF_SECTION, name);
        } else if (k == K_VERSIONS) {
            if (e->versions || s.size % sizeof(struct ckm_version_record)) return fail(err, KMOD_R_ELF_SECTION, name);
            e->versions = i;
        } else if (k == K_VERSIONS_EXT) {
            if (e->versions_ext || !extended_versions_valid(f + s.offset, s.size))
                return fail(err, KMOD_R_ELF_SECTION, name);
            e->versions_ext = i;
        } else if (k == K_INFO) {
            if (e->info) return fail(err, KMOD_R_ELF_SECTION, name);
            e->info = i;
        }
    }
    if (!e->symtab || !e->info) return fail(err, KMOD_R_ELF_SECTION, e->symtab ? ".ckm.info" : ".symtab");
    struct shdr st;
    shdr_at(e, e->symtab, &st);
    struct shdr strs;
    shdr_at(e, st.link, &strs);
    if (!st.link || strs.type != SHT_STRTAB || kind[st.link] != K_STRTAB) return fail(err, KMOD_R_ELF_SECTION, ".strtab");
    e->strtab = st.link;
    e->symbols = st.size / SYM_BYTES;
    if (st.info > e->symbols) return fail(err, KMOD_R_ELF_SECTION, ".symtab");
    /* Layout (KM6): text first, then rodata, then .ckm.info in the RO run;
     * data then bss in the RW run. Section-index order inside each kind. */
    static const uint8_t ro_order[] = { K_TEXT, K_RODATA, K_INFO }, rw_order[] = { K_DATA, K_BSS };
    for (unsigned k = 0; k < sizeof(ro_order); k++) {
        for (uint32_t i = 1; i < shnum; i++) if (kind[i] == ro_order[k]) {
            struct shdr s;
            shdr_at(e, i, &s);
            e->place[i].run = RUN_RO;
            if (!place(&ro, s.size, s.align, &e->place[i].offset)) return fail(err, KMOD_R_LAYOUT, "ro");
        }
        if (ro_order[k] == K_TEXT) text = ro;
    }
    for (unsigned k = 0; k < sizeof(rw_order); k++)
        for (uint32_t i = 1; i < shnum; i++) if (kind[i] == rw_order[k]) {
            struct shdr s;
            shdr_at(e, i, &s);
            e->place[i].run = RUN_RW;
            if (!place(&rw, s.size, s.align, &e->place[i].offset)) return fail(err, KMOD_R_LAYOUT, "rw");
        }
    e->ro_bytes = ro;
    e->text_bytes = text;
    e->rw_bytes = rw;
    e->ro_pages = (ro + PAGE - 1u) / PAGE;
    e->rw_pages = (rw + PAGE - 1u) / PAGE;
    if (!text) return fail(err, KMOD_R_ELF_SECTION, ".text");
    /* Symbols: names, indices, values (KM5), the one global (KM2/KM9 step 7). */
    bool descriptor = false;
    for (uint32_t i = 1; i < e->symbols; i++) {
        struct sym y;
        sym_at(e, i, &y);
        const char *name = strtab_name(e, e->strtab, y.name);
        uint32_t bind = y.info >> 4, type = y.info & 15u;
        if (!name) return fail(err, KMOD_R_ELF_SYMBOL, "name");
        if (type == STT_TLS || type > STT_TLS || (bind != STB_LOCAL && bind != STB_GLOBAL && bind != STB_WEAK))
            return fail(err, KMOD_R_ELF_SYMBOL, name);
        if (y.shndx == SHN_COMMON) return fail(err, KMOD_R_ELF_SYMBOL, name);
        if (y.shndx >= SHN_LORESERVE && y.shndx != SHN_ABS) return fail(err, KMOD_R_ELF_SYMBOL, name);
        if (y.shndx != SHN_UNDEF && y.shndx != SHN_ABS) {
            if (y.shndx >= shnum) return fail(err, KMOD_R_ELF_SYMBOL, name);
            struct shdr s;
            shdr_at(e, y.shndx, &s);
            uint32_t end;
            if (y.value > s.size) return fail(err, KMOD_R_ELF_SYMBOL, name);
            if ((type == STT_OBJECT || type == STT_FUNC) &&
                (__builtin_add_overflow(y.value, y.size, &end) || end > s.size))
                return fail(err, KMOD_R_ELF_SYMBOL, name);
        }
        if (bind == STB_LOCAL) {
            if (y.shndx == SHN_UNDEF) return fail(err, KMOD_R_ELF_SYMBOL, name);
            if (i >= st.info) return fail(err, KMOD_R_ELF_SYMBOL, name);
            continue;
        }
        if (i < st.info) return fail(err, KMOD_R_ELF_SYMBOL, name);
        if (y.shndx == SHN_UNDEF) {
            if (type != STT_NOTYPE && type != STT_FUNC && type != STT_OBJECT)
                return fail(err, KMOD_R_ELF_SYMBOL, name);
            e->imports++;
            continue;
        }
        /* A defined global: only ckm_module, exactly once, in .ckm.info. */
        if (!streq(name, "ckm_module") || descriptor || y.shndx != e->info ||
            y.size != CKM_INFO_BYTES || type != STT_OBJECT || bind != STB_GLOBAL)
            return fail(err, KMOD_R_DESCRIPTOR, name);
        struct shdr s;
        shdr_at(e, e->info, &s);
        uint32_t end;
        if ((y.value & 3u) || __builtin_add_overflow(y.value, CKM_INFO_BYTES, &end) || end > s.size)
            return fail(err, KMOD_R_DESCRIPTOR, name);
        descriptor = true;
        e->descriptor_symbol = i;
        e->descriptor_offset = y.value;
    }
    if (!descriptor) return fail(err, KMOD_R_DESCRIPTOR, "ckm_module");
    /* Relocation sections and entries, before anything is allocated. */
    for (uint32_t i = 1; i < shnum; i++) if (kind[i] == K_REL) {
        struct shdr r, t;
        shdr_at(e, i, &r);
        if (r.link != e->symtab || !r.info || !e->place[r.info].run) return fail(err, KMOD_R_ELF_SECTION, "rel");
        shdr_at(e, r.info, &t);
        if (t.type == SHT_NOBITS) return fail(err, KMOD_R_ELF_SECTION, "rel");
        for (uint32_t off = 0; off < r.size; off += REL_BYTES) {
            const uint8_t *p = f + r.offset + off;
            uint32_t where = rd32(p), info = rd32(p + 4), type = info & 0xffu, symbol = info >> 8;
            if (type == R_386_NONE) continue;
            if (type != R_386_32 && type != R_386_PC32 && type != R_386_PLT32) {
                if (err) err->type = type;
                return fail(err, KMOD_R_RELOCATION_TYPE, "type");
            }
            if (!symbol || symbol >= e->symbols) return fail(err, KMOD_R_ELF_SYMBOL, "relocation");
            if (t.size < 4u || where > t.size - 4u) return fail(err, KMOD_R_RELOCATION_RANGE, "offset");
            struct sym y;
            sym_at(e, symbol, &y);
            if (y.shndx != SHN_UNDEF && y.shndx != SHN_ABS && !e->place[y.shndx].run)
                return fail(err, KMOD_R_ELF_SYMBOL, "relocation");
            e->relocations++;
        }
    }
    return 0;
}

const struct ckm_export *kmod_export_find(const char *name, void *ctx)
{
    (void)ctx;
    uint32_t lo = 0, hi = kmod_exports_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        const char *a = kmod_exports[mid].name, *b = name;
        while (*a && *a == *b) { a++; b++; }
        int c = (int)(unsigned char)*a - (int)(unsigned char)*b;
        if (!c) return &kmod_exports[mid];
        if (c < 0) lo = mid + 1u; else hi = mid;
    }
    return 0;
}

/* Both version tables use full-name equality. Only diagnostics truncate.
 * Sections are added by objcopy with byte alignment: read CRCs byte-wise. */
static bool version_of(const struct kmod_elf *e, const char *name, uint32_t *version)
{
    struct shdr s;
    if (e->versions) {
        shdr_at(e, e->versions, &s);
        for (uint32_t off = 0; off < s.size; off += sizeof(struct ckm_version_record)) {
            const uint8_t *r = e->file + s.offset + off;
            const char *n = (const char *)r + 4;
            unsigned k = 0;
            for (; k < CKM_VERSION_NAME_BYTES && n[k] && n[k] == name[k]; k++) {}
            if (k < CKM_VERSION_NAME_BYTES && !n[k] && !name[k]) { *version = rd32(r); return true; }
        }
    }
    if (e->versions_ext) {
        shdr_at(e, e->versions_ext, &s);
        const uint8_t *data = e->file + s.offset;
        uint32_t off = 0;
        while (off < s.size) {
            uint32_t crc_off = off;
            const char *n;
            if (!extended_record(data, s.size, &off, &n)) return false;
            if (streq(n, name)) { *version = rd32(data + crc_off); return true; }
        }
    }
    return false;
}

int kmod_elf_imports(struct kmod_elf *e, kmod_export_lookup_fn lookup, void *ctx,
                     void (*report)(const char *, enum kmod_reason, void *), void *report_ctx,
                     struct kmod_error *err)
{
    struct shdr st;
    shdr_at(e, e->symtab, &st);
    unsigned missing = 0, mismatched = 0;
    const char *first_missing = 0, *first_mismatch = 0;
    enum kmod_reason mismatch_reason = KMOD_R_IMPORT_VERSION;
    for (uint32_t i = st.info; i < e->symbols; i++) {
        struct sym y;
        sym_at(e, i, &y);
        if (y.shndx != SHN_UNDEF) continue;
        const char *name = strtab_name(e, e->strtab, y.name);
        const struct ckm_export *x = lookup(name, ctx);
        if (!x) {
            if (missing < KMOD_MISSING_REPORT && report) report(name, KMOD_R_IMPORT_MISSING, report_ctx);
            if (!missing) first_missing = name;
            missing++;
            continue;
        }
        uint32_t version;
        if (!version_of(e, name, &version) || version != x->version) {
            if (mismatched < KMOD_MISSING_REPORT && report) report(name, mismatch_reason, report_ctx);
            if (!mismatched) first_mismatch = name;
            mismatched++;
        }
    }
    if (missing) {
        if (err) { err->missing = missing; elf_copy_text(err->symbol, sizeof(err->symbol), first_missing); err->error = -2; }
        return fail(err, KMOD_R_IMPORT_MISSING, 0);   /* -ENOENT as Linux "Unknown symbol" */
    }
    if (mismatched) {
        if (err) { err->missing = mismatched; elf_copy_text(err->symbol, sizeof(err->symbol), first_mismatch); }
        return fail(err, KMOD_R_IMPORT_VERSION, 0);
    }
    return 0;
}

static bool symbol_value(const struct kmod_elf *e, uint32_t index, uint32_t ro_va, uint32_t rw_va,
                         kmod_export_lookup_fn lookup, void *ctx, uint32_t *value)
{
    struct sym y;
    sym_at(e, index, &y);
    if (y.shndx == SHN_ABS) { *value = y.value; return true; }
    if (y.shndx == SHN_UNDEF) {
        const struct ckm_export *x = lookup(strtab_name(e, e->strtab, y.name), ctx);
        if (!x) return false;
        *value = (uint32_t)(uintptr_t)x->addr;
        return true;
    }
    const struct kmod_section_place *p = &e->place[y.shndx];
    if (!p->run) return false;
    *value = (p->run == RUN_RO ? ro_va : rw_va) + p->offset + y.value;
    return true;
}

int kmod_elf_place(const struct kmod_elf *e, uint32_t ro_va, uint8_t *ro_buf, uint32_t rw_va,
                   uint8_t *rw_buf, kmod_export_lookup_fn lookup, void *ctx, struct kmod_error *err)
{
    if (err) __builtin_memset(err, 0, sizeof(*err));
    if (!ro_buf || (e->rw_pages && !rw_buf)) return fail(err, KMOD_R_MEMORY, "run");
    __builtin_memset(ro_buf, 0, (size_t)e->ro_pages * PAGE);
    if (e->rw_pages) __builtin_memset(rw_buf, 0, (size_t)e->rw_pages * PAGE);
    for (uint32_t i = 1; i < e->shnum; i++) {
        const struct kmod_section_place *p = &e->place[i];
        if (!p->run) continue;
        struct shdr s;
        shdr_at(e, i, &s);
        if (s.type == SHT_NOBITS) continue;          /* zero-filled above */
        __builtin_memcpy((p->run == RUN_RO ? ro_buf : rw_buf) + p->offset, e->file + s.offset, s.size);
    }
    for (uint32_t i = 1; i < e->shnum; i++) {
        struct shdr r;
        shdr_at(e, i, &r);
        if (r.type != SHT_REL) continue;
        const struct kmod_section_place *t = &e->place[r.info];
        uint8_t *base = t->run == RUN_RO ? ro_buf : rw_buf;
        uint32_t base_va = (t->run == RUN_RO ? ro_va : rw_va) + t->offset;
        struct shdr ts;
        shdr_at(e, r.info, &ts);
        for (uint32_t off = 0; off < r.size; off += REL_BYTES) {
            const uint8_t *q = e->file + r.offset + off;
            uint32_t where = rd32(q), info = rd32(q + 4), type = info & 0xffu, value;
            if (type == R_386_NONE) continue;
            /* Re-checked here so place never trusts a skipped check. */
            if (ts.size < 4u || where > ts.size - 4u) return fail(err, KMOD_R_RELOCATION_RANGE, "offset");
            if (!symbol_value(e, info >> 8, ro_va, rw_va, lookup, ctx, &value))
                return fail(err, KMOD_R_ELF_SYMBOL, "relocation");
            uint8_t *at = base + t->offset + where;
            uint32_t addend = rd32(at), p = base_va + where;
            if (type == R_386_32) wr32(at, addend + value);
            else if (type == R_386_PC32 || type == R_386_PLT32) wr32(at, addend + value - p);
            else { if (err) err->type = type; return fail(err, KMOD_R_RELOCATION_TYPE, "type"); }
        }
    }
    return 0;
}

/* ---- Step 11: the relocated descriptor (no module code runs) ---- */
struct walk {
    const struct kmod_validate_ctx *v;
    uint32_t ro_bytes, text_bytes;
    struct kmod_error *err;
};
static bool in_ro(const struct walk *w, uint32_t va, uint32_t bytes)
{
    uint32_t off, end;
    if (va < w->v->ro_va) return false;
    off = va - w->v->ro_va;
    return !__builtin_add_overflow(off, bytes, &end) && end <= w->ro_bytes;
}
static uint32_t ro32(const struct walk *w, uint32_t va) { return rd32(w->v->ro_buf + (va - w->v->ro_va)); }
static bool code_ok(const struct walk *w, uint32_t va)
{
    if (!va) return true;
    if (va >= w->v->ro_va && va - w->v->ro_va < w->text_bytes) return true;
    return w->v->exported_code && w->v->exported_code(va, w->v->ctx);
}
static bool string_ok(const struct walk *w, uint32_t va)
{
    if (!va) return true;
    if (!in_ro(w, va, 1)) return false;
    for (uint32_t at = va - w->v->ro_va; at < w->ro_bytes; at++) if (!w->v->ro_buf[at]) return true;
    return false;
}
static int field_fail(const struct walk *w, const struct ckm_schema *s, const struct ckm_schema_field *f)
{
    char name[32];
    unsigned n = 0;
    for (const char *a = s->name; a && *a && n + 2 < sizeof(name); a++) name[n++] = *a;
    if (n + 2 < sizeof(name)) name[n++] = '.';
    for (const char *a = f->name; a && *a && n + 1 < sizeof(name); a++) name[n++] = *a;
    name[n] = 0;
    return fail(w->err, KMOD_R_SCHEMA, name);
}
static uint32_t count_at(const struct walk *w, uint32_t record, const struct ckm_schema_field *f)
{
    const uint8_t *p = w->v->ro_buf + (record - w->v->ro_va) + f->count_offset;
    return f->count_size == 1 ? p[0] : f->count_size == 2 ? rd16(p) : rd32(p);
}
static int walk_record(const struct walk *w, uint32_t record, uint32_t schema, unsigned depth)
{
    if (schema >= w->v->schema_count) return fail(w->err, KMOD_R_SCHEMA, "schema");
    const struct ckm_schema *s = &w->v->schemas[schema];
    uint32_t align = s->align ? s->align : 1u;
    if ((record & (align - 1u)) || !in_ro(w, record, s->size)) return fail(w->err, KMOD_R_SCHEMA, s->name);
    for (uint32_t i = 0; i < s->field_count; i++) {
        const struct ckm_schema_field *f = &s->fields[i];
        uint32_t end;
        if (__builtin_add_overflow(f->offset, 4u, &end) || end > s->size) return field_fail(w, s, f);
        if (f->kind == CKM_FIELD_U32) continue;
        uint32_t ptr = ro32(w, record + f->offset);
        if (f->kind == CKM_FIELD_CODE) { if (!code_ok(w, ptr)) return field_fail(w, s, f); continue; }
        if (f->kind == CKM_FIELD_STRING) { if (!string_ok(w, ptr)) return field_fail(w, s, f); continue; }
        uint32_t count = 1;
        if (f->kind == CKM_FIELD_ARRAY) {
            if ((f->count_size != 1 && f->count_size != 2 && f->count_size != 4) ||
                __builtin_add_overflow(f->count_offset, f->count_size, &end) || end > s->size)
                return field_fail(w, s, f);
            count = count_at(w, record, f);
            if (!ptr) { if (count) return field_fail(w, s, f); continue; }
        } else if (f->kind != CKM_FIELD_DATA) return field_fail(w, s, f);
        if (!ptr) continue;
        uint32_t bytes;
        if (!f->elem_size || __builtin_mul_overflow(count, f->elem_size, &bytes) || !in_ro(w, ptr, bytes ? bytes : 1u))
            return field_fail(w, s, f);
        if (f->schema == CKM_SCHEMA_NONE) continue;
        if (depth + 1u >= CKM_SCHEMA_DEPTH) continue;  /* bounded above; not followed further */
        for (uint32_t n = 0; n < count; n++)
            if (walk_record(w, ptr + n * f->elem_size, f->schema, depth + 1u)) return -1;
    }
    return 0;
}
static const struct ckm_schema_field *field_named(const struct ckm_schema *s, const char *name, uint32_t kind)
{
    for (uint32_t i = 0; i < s->field_count; i++)
        if (s->fields[i].kind == kind && s->fields[i].name && streq(s->fields[i].name, name)) return &s->fields[i];
    return 0;
}
static bool ro_string_equals(const struct walk *w, uint32_t va, const char *expect, unsigned limit)
{
    if (!va) return !expect[0];
    const char *a = (const char *)w->v->ro_buf + (va - w->v->ro_va);
    for (unsigned i = 0; i < limit; i++) {
        if (a[i] != expect[i]) return false;
        if (!a[i]) return true;
    }
    return false;  /* longer than the manifest field can hold */
}
/* Display: the provider's declarations equal the manifest's (KM9 step 11). */
static int display_meta(const struct walk *w, uint32_t ops, const struct ckm_schema *s,
                        const struct kmod_manifest_provider *mp, uint32_t provider_index)
{
    const struct kmod_manifest *m = w->v->manifest;
    const struct ckm_schema_field *f;
    if (!(f = field_named(s, "id", CKM_FIELD_STRING)) ||
        !ro_string_equals(w, ro32(w, ops + f->offset), mp->id, sizeof(mp->id))) return fail(w->err, KMOD_R_META, "id");
    if (!(f = field_named(s, "name", CKM_FIELD_STRING)) ||
        !ro_string_equals(w, ro32(w, ops + f->offset), mp->name, sizeof(mp->name))) return fail(w->err, KMOD_R_META, "name");
    for (unsigned i = 0; i < CKM_ATTEMPT_FILES; i++) {
        char key[20] = "attempt_files[0]";
        key[14] = (char)('0' + i);
        f = field_named(s, key, CKM_FIELD_STRING);
        if (!f || !ro_string_equals(w, ro32(w, ops + f->offset), mp->attempt_files[i], sizeof(mp->attempt_files[i])))
            return fail(w->err, KMOD_R_META, "attempt_files");
    }
    if (!(f = field_named(s, "attempt_3d_mask", CKM_FIELD_U32)) || ro32(w, ops + f->offset) != mp->attempt_3d_mask)
        return fail(w->err, KMOD_R_META, "attempt_3d_mask");
    if (!(f = field_named(s, "framebuffer_bar", CKM_FIELD_U32)) || ro32(w, ops + f->offset) != mp->framebuffer_bar)
        return fail(w->err, KMOD_R_META, "framebuffer_bar");
    /* matches[] equals this provider's PCI records, in order. */
    if (!(f = field_named(s, "matches", CKM_FIELD_ARRAY)) || f->elem_size < 6u) return fail(w->err, KMOD_R_META, "matches");
    uint32_t count = count_at(w, ops, f), array = ro32(w, ops + f->offset), seen = 0;
    const struct kmod_manifest_module *mod = &m->modules[w->v->module];
    for (uint32_t d = 0; d < mod->device_count; d++) {
        const struct kmod_manifest_device *dv = &m->devices[mod->first_device + d];
        if (dv->provider != mod->first_provider + provider_index || dv->kind != CKM_META_PCI) continue;
        if (seen >= count) return fail(w->err, KMOD_R_META, "matches");
        const uint8_t *e = w->v->ro_buf + (array - w->v->ro_va) + seen * f->elem_size;
        if (rd16(e) != dv->vendor || rd16(e + 2) != dv->device || e[4] != dv->class_code || e[5] != dv->class_mask)
            return fail(w->err, KMOD_R_META, "matches");
        seen++;
    }
    if (seen != count) return fail(w->err, KMOD_R_META, "matches");
    return 0;
}

int kmod_elf_validate(const struct kmod_elf *e, const struct kmod_validate_ctx *v,
                      struct kmod_info_copy *info, struct kmod_error *err)
{
    if (err) __builtin_memset(err, 0, sizeof(*err));
    __builtin_memset(info, 0, sizeof(*info));
    struct walk w = { .v = v, .ro_bytes = e->ro_bytes, .text_bytes = e->text_bytes, .err = err };
    const struct kmod_manifest *m = v->manifest;
    if (!m || !m->header || v->module >= m->header->module_count) return fail(err, KMOD_R_CONTRACT, "manifest");
    const struct kmod_manifest_module *mod = &m->modules[v->module];
    uint32_t d = v->ro_va + e->place[e->info].offset + e->descriptor_offset;
    if (!in_ro(&w, d, CKM_INFO_BYTES)) return fail(err, KMOD_R_DESCRIPTOR, "ckm_module");
    const uint8_t *p = v->ro_buf + (d - v->ro_va);
    if (rd32(p + CKM_INFO_OFF_MAGIC) != CKM_MAGIC || rd32(p + CKM_INFO_OFF_SIZE) != CKM_INFO_BYTES ||
        rd32(p + CKM_INFO_OFF_CONTRACT) != CKM_CONTRACT) return fail(err, KMOD_R_CONTRACT, "header");
    const char *name = (const char *)p + CKM_INFO_OFF_NAME;
    unsigned n = 0;
    for (; n < CKM_NAME_BYTES && name[n]; n++) if (name[n] != mod->name[n]) break;
    if (n == CKM_NAME_BYTES || name[n] || mod->name[n]) return fail(err, KMOD_R_CONTRACT, "name");
    elf_copy_text(info->name, sizeof(info->name), name);
    if (rd32(p + CKM_INFO_OFF_EXPORTS) != v->exports_version) return fail(err, KMOD_R_EXPORTS_VERSION, 0);
    if (rd32(p + CKM_INFO_OFF_LAYOUT) != v->layout_version) return fail(err, KMOD_R_LAYOUT_VERSION, 0);
    info->init = rd32(p + CKM_INFO_OFF_INIT);
    info->exit = rd32(p + CKM_INFO_OFF_EXIT);
    uint32_t text_end = v->ro_va + e->text_bytes;
    if ((info->init && (info->init < v->ro_va || info->init >= text_end)) ||
        (info->exit && (info->exit < v->ro_va || info->exit >= text_end)) || (info->init && !info->exit))
        return fail(err, KMOD_R_DESCRIPTOR, info->init && !info->exit ? "exit" : "init");
    info->provider_count = rd32(p + CKM_INFO_OFF_COUNT);
    info->providers = rd32(p + CKM_INFO_OFF_PROVIDERS);
    uint32_t bytes;
    if (!info->provider_count || info->provider_count > CKM_PROVIDERS_MAX ||
        info->provider_count != mod->provider_count || (info->providers & 3u) ||
        __builtin_mul_overflow(info->provider_count, CKM_PROVIDER_BYTES, &bytes) || !in_ro(&w, info->providers, bytes))
        return fail(err, KMOD_R_PROVIDER, "providers");
    uint32_t schema = mod->class_id < CKM_CLASSES ? v->class_schema[mod->class_id] : CKM_SCHEMA_NONE;
    if (schema == CKM_SCHEMA_NONE || schema >= v->schema_count) return fail(err, KMOD_R_SCHEMA, "class");
    const struct ckm_schema *s = &v->schemas[schema];
    for (uint32_t i = 0; i < info->provider_count; i++) {
        const uint8_t *q = v->ro_buf + (info->providers + i * CKM_PROVIDER_BYTES - v->ro_va);
        uint32_t cls = rd32(q + CKM_PROVIDER_OFF_CLASS), meta = rd32(q + CKM_PROVIDER_OFF_META),
                 ops = rd32(q + CKM_PROVIDER_OFF_OPS), align = s->align ? s->align : 1u;
        if (cls != mod->class_id || meta != i || !ops || (ops & (align - 1u)) || !in_ro(&w, ops, s->size))
            return fail(err, KMOD_R_PROVIDER, "provider");
        info->provider_ops[i] = ops;
        if (walk_record(&w, ops, schema, 0)) return -1;
        if ((mod->class_id == CKM_DISPLAY || mod->class_id == CKM_ADDIN) &&
            display_meta(&w, ops, s, &m->providers[mod->first_provider + i], i)) return -1;
    }
    return 0;
}
