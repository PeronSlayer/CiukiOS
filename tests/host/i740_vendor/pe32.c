/* CiukiOS host harness: i386 PE32 loader (see pe32.h). */
#define _GNU_SOURCE
#include "capture.h"

#include <asm/ldt.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define MAX_IMAGES 8
#define MAX_TRAPS 1024

static struct pe_image images[MAX_IMAGES];
static int image_count;

struct trap { char dll[32]; char name[64]; };
static struct trap traps[MAX_TRAPS];
static int trap_count;
static uint8_t *trap_code;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int name_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

void __attribute__((used, force_align_arg_pointer)) pe_trap_report(int index)
{
    fprintf(stderr, "i740-capture: unimplemented import %s!%s\n",
            index >= 0 && index < trap_count ? traps[index].dll : "?",
            index >= 0 && index < trap_count ? traps[index].name : "?");
    fflush(stderr);
    _exit(3);
}

__asm__(".text\n.globl pe_trap_entry\npe_trap_entry:\n\tpush %eax\n\tcall pe_trap_report\n\thlt\n");
extern void pe_trap_entry(void);

static void *make_trap(const char *dll, const char *name)
{
    if (!trap_code) {
        trap_code = mmap(NULL, MAX_TRAPS * 16, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if (trap_code == MAP_FAILED) { perror("trap mmap"); _exit(4); }
    }
    if (trap_count >= MAX_TRAPS) { fprintf(stderr, "too many traps\n"); _exit(4); }
    int k = trap_count++;
    snprintf(traps[k].dll, sizeof traps[k].dll, "%s", dll);
    snprintf(traps[k].name, sizeof traps[k].name, "%s", name);
    uint8_t *c = trap_code + k * 16;
    c[0] = 0xb8; memcpy(c + 1, &k, 4);
    int32_t rel = (int32_t)((uintptr_t)pe_trap_entry - (uintptr_t)(c + 10));
    c[5] = 0xe9; memcpy(c + 6, &rel, 4);
    return c;
}

struct pe_image *pe_find(const char *name)
{
    for (int i = 0; i < image_count; i++)
        if (name_eq(images[i].name, name)) return &images[i];
    return NULL;
}

void *pe_export(const struct pe_image *img, const char *name)
{
    if (!img->export_rva) return NULL;
    const uint8_t *e = img->base + img->export_rva;
    uint32_t nfunc = rd32(e + 0x14), nnames = rd32(e + 0x18);
    const uint8_t *funcs = img->base + rd32(e + 0x1c);
    const uint8_t *names = img->base + rd32(e + 0x20);
    const uint8_t *ords = img->base + rd32(e + 0x24);
    for (uint32_t i = 0; i < nnames; i++) {
        const char *n = (const char *)img->base + rd32(names + 4 * i);
        if (strcmp(n, name) == 0) {
            uint16_t o = rd16(ords + 2 * i);
            if (o >= nfunc) return NULL;
            return img->base + rd32(funcs + 4 * o);
        }
    }
    return NULL;
}

static void *pe_export_ordinal(const struct pe_image *img, uint16_t ordinal)
{
    const uint8_t *e = img->base + img->export_rva;
    uint32_t ord_base = rd32(e + 0x10), nfunc = rd32(e + 0x14);
    const uint8_t *funcs = img->base + rd32(e + 0x1c);
    if (ordinal < ord_base || ordinal - ord_base >= nfunc) return NULL;
    return img->base + rd32(funcs + 4 * (ordinal - ord_base));
}

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    *len = (size_t)n;
    return b;
}

static int is_vendor_dll(const char *dir, const char *name)
{
    char path[512];
    if (name_eq(name, "gfxdd32.dll")) return 0; /* replaced by the recording shim */
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (access(path, R_OK) == 0) return 1;
    /* case-insensitive match in the vendor directory */
    char lower[64];
    snprintf(lower, sizeof lower, "%s", name);
    for (char *p = lower; *p; p++) *p = (char)tolower((unsigned char)*p);
    snprintf(path, sizeof path, "%s/%s", dir, lower);
    return access(path, R_OK) == 0;
}

struct pe_image *pe_load(const char *dir, const char *name, pe_shim_resolver resolve)
{
    struct pe_image *have = pe_find(name);
    if (have) return have;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    size_t len = 0;
    uint8_t *file = read_file(path, &len);
    if (!file) {
        char lower[64];
        snprintf(lower, sizeof lower, "%s", name);
        for (char *p = lower; *p; p++) *p = (char)tolower((unsigned char)*p);
        snprintf(path, sizeof path, "%s/%s", dir, lower);
        file = read_file(path, &len);
    }
    if (!file || len < 0x100 || file[0] != 'M' || file[1] != 'Z') { fprintf(stderr, "cannot read PE %s\n", path); return NULL; }
    uint32_t pe = rd32(file + 0x3c);
    if (pe + 0xf8 > len || memcmp(file + pe, "PE\0\0", 4) != 0 || rd16(file + pe + 4) != 0x14c) { fprintf(stderr, "not i386 PE: %s\n", path); return NULL; }
    uint16_t nsec = rd16(file + pe + 6), optsz = rd16(file + pe + 0x14);
    const uint8_t *opt = file + pe + 0x18;
    uint32_t image_base = rd32(opt + 0x1c), image_size = rd32(opt + 0x38), hdr_size = rd32(opt + 0x3c);
    uint32_t entry = rd32(opt + 0x10);
    const uint8_t *dd = opt + 0x60;
    uint32_t exp_rva = rd32(dd + 0), exp_size = rd32(dd + 4), imp_rva = rd32(dd + 8), rel_rva = rd32(dd + 0x28), rel_size = rd32(dd + 0x2c);

    uint8_t *base = mmap((void *)(uintptr_t)image_base, image_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (base == MAP_FAILED || (uintptr_t)base != image_base) {
        if (base != MAP_FAILED) munmap(base, image_size);
        base = mmap(NULL, image_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if (base == MAP_FAILED) { perror("image mmap"); return NULL; }
    }
    memcpy(base, file, hdr_size < len ? hdr_size : len);
    const uint8_t *sec = opt + optsz;
    for (int i = 0; i < nsec; i++, sec += 40) {
        uint32_t va = rd32(sec + 12), rawsz = rd32(sec + 16), rawptr = rd32(sec + 20);
        if (rawsz && rawptr + rawsz <= len && va + rawsz <= image_size) memcpy(base + va, file + rawptr, rawsz);
    }
    int32_t delta = (int32_t)((uintptr_t)base - image_base);
    if (delta && rel_rva) {
        const uint8_t *r = base + rel_rva, *end = r + rel_size;
        while (r + 8 <= end) {
            uint32_t page = rd32(r), blk = rd32(r + 4);
            if (blk < 8) break;
            for (uint32_t k = 8; k + 2 <= blk; k += 2) {
                uint16_t e = rd16(r + k);
                if ((e >> 12) == 3) {
                    uint8_t *p = base + page + (e & 0xfff);
                    uint32_t v = rd32(p) + (uint32_t)delta;
                    memcpy(p, &v, 4);
                } else if ((e >> 12) != 0) {
                    fprintf(stderr, "unsupported relocation type %u in %s\n", e >> 12, name);
                    return NULL;
                }
            }
            r += blk;
        }
    }
    if (image_count >= MAX_IMAGES) return NULL;
    struct pe_image *img = &images[image_count++];
    snprintf(img->name, sizeof img->name, "%s", name);
    img->base = base; img->size = image_size; img->entry_rva = entry;
    img->export_rva = exp_rva; img->export_size = exp_size;
    free(file);

    if (imp_rva) {
        for (const uint8_t *d = base + imp_rva; rd32(d + 12); d += 20) {
            const char *dll = (const char *)base + rd32(d + 12);
            uint32_t ilt = rd32(d) ? rd32(d) : rd32(d + 16);
            uint32_t iat = rd32(d + 16);
            struct pe_image *dep = NULL;
            if (is_vendor_dll(dir, dll)) {
                dep = pe_load(dir, dll, resolve);
                if (!dep) return NULL;
            }
            for (uint32_t k = 0;; k++) {
                uint32_t ent = rd32(base + ilt + 4 * k);
                if (!ent) break;
                void *addr = NULL;
                char nm[64];
                uint16_t ord = 0;
                if (ent & 0x80000000u) {
                    ord = (uint16_t)ent;
                    snprintf(nm, sizeof nm, "#%u", ord);
                    if (dep) addr = pe_export_ordinal(dep, ord);
                } else {
                    snprintf(nm, sizeof nm, "%s", (const char *)base + ent + 2);
                    if (dep) addr = pe_export(dep, nm);
                }
                if (!addr && !dep) addr = resolve(dll, nm, ord);
                if (!addr) addr = make_trap(dll, nm);
                uint32_t a = (uint32_t)(uintptr_t)addr;
                memcpy(base + iat + 4 * k, &a, 4);
            }
        }
    }
    return img;
}

typedef int (W32 *dllmain_fn)(void *, uint32_t, void *);

int pe_call_dllmain(struct pe_image *img, uint32_t reason)
{
    if (!img->entry_rva) return 1;
    dllmain_fn f = (dllmain_fn)(void *)(img->base + img->entry_rva);
    return f(img->base, reason, NULL);
}

static uint8_t *teb;

uint8_t *teb_base(void) { return teb; }

void teb_init(void)
{
    teb = mmap(NULL, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (teb == MAP_FAILED) { perror("teb"); _exit(4); }
    uint32_t self = (uint32_t)(uintptr_t)teb;
    uint32_t none = 0xffffffffu;
    memcpy(teb + 0x00, &none, 4);       /* SEH chain end */
    memcpy(teb + 0x18, &self, 4);       /* NT_TIB.Self */
    struct user_desc d;
    memset(&d, 0, sizeof d);
    d.entry_number = 0;
    d.base_addr = self;
    d.limit = 0x1fff;
    d.seg_32bit = 1;
    d.contents = 0;
    d.read_exec_only = 0;
    d.limit_in_pages = 0;
    d.seg_not_present = 0;
    d.useable = 1;
    if (syscall(SYS_modify_ldt, 1, &d, sizeof d) != 0) { perror("modify_ldt"); _exit(4); }
    uint16_t sel = (uint16_t)((0 << 3) | 4 | 3);
    __asm__ volatile("movw %0, %%fs" : : "r"(sel));
}

struct pe_image *pe_image_at(int i) { return i >= 0 && i < image_count ? &images[i] : NULL; }
void *pe_make_trap(const char *dll, const char *name) { return make_trap(dll, name); }
