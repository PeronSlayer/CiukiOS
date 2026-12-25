/* Drives pp_trust_pe over files named on the command line for pointprint_trust_cases.py.
 * usage: test <now> <root-count> <root.der>... <image>...  (one RESULT line per image)
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_trust.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb"); assert(f);
    assert(!fseek(f, 0, SEEK_END)); long size = ftell(f); assert(size >= 0); assert(!fseek(f, 0, SEEK_SET));
    uint8_t *p = malloc((size_t)size ? (size_t)size : 1); assert(p);
    assert(fread(p, 1, (size_t)size, f) == (size_t)size); fclose(f);
    *n = (size_t)size; return p;
}
/* --package: builds an in-memory package of the named files (the first is driver, config and data) and prints its
 * pp_trust_package_check outcome. usage: test --package <now> <root-count> <root.der>... -- <name>=<path>... */
struct mem { struct pp_metadata md; uint8_t *bytes[PP_FILES]; uint32_t size[PP_FILES]; };
static uint64_t mem_now(void *v) { (void)v; return 1000; }
static int mem_poll(void *v) { (void)v; return 0; }
static int mem_open(void *v, const char *name, uint64_t end, uint32_t *handle, uint32_t *size, uint64_t *generation)
{
    struct mem *m = v; (void)end;
    for (unsigned i = 0; i < m->md.count; i++) if (!strcmp(m->md.files[i].name, name)) {
        *handle = i + 1; *size = m->size[i]; *generation = 1; return 0;
    }
    return -ENOENT;
}
static int mem_read(void *v, uint32_t h, uint32_t off, void *p, unsigned n, uint64_t end)
{
    struct mem *m = v; (void)end; unsigned i = h - 1;
    if (off > m->size[i]) return -EINVAL;
    if (n > m->size[i] - off) n = m->size[i] - off;
    memcpy(p, m->bytes[i] + off, n); return (int)n;
}
static int mem_inspect(void *v, uint32_t h, uint64_t end, uint32_t *size, uint64_t *generation)
{ struct mem *m = v; (void)end; *size = m->size[h - 1]; *generation = 1; return 0; }
static int mem_close(void *v, uint32_t h) { (void)v; (void)h; return 0; }
static void free_roots(struct pp_trust_root *r, unsigned roots)
{
    for (unsigned i = 0; i < roots; i++) free((void *)r[i].der);
    free(r);
}
static int package_mode(int argc, char **argv)
{
    int64_t now = strtoll(argv[2], NULL, 10);
    unsigned roots = (unsigned)strtoul(argv[3], NULL, 10);
    struct pp_trust_root *r = calloc(roots ? roots : 1, sizeof(*r)); assert(r);
    for (unsigned i = 0; i < roots; i++) { size_t n; r[i].der = slurp(argv[4 + i], &n); r[i].size = n; }
    int at = 4 + (int)roots; assert(at < argc && !strcmp(argv[at], "--")); at++;
    struct mem *m = calloc(1, sizeof(*m)); assert(m);
    struct pp_metadata *md = &m->md;
    md->peer = PP_NT; strcpy(md->model, "Authored Printer"); strcpy(md->environment, "Windows 4.0");
    strcpy(md->source, "\\\\server\\print$\\win40\\0"); strcpy(md->datatype, "RAW");
    struct pp_manifest *mf = calloc(1, sizeof(*mf)); assert(mf);
    for (; at < argc; at++) {
        char *eq = strchr(argv[at], '='); assert(eq); *eq = 0;
        unsigned i = md->count++;
        strcpy(md->files[i].name, argv[at]);
        m->bytes[i] = slurp(eq + 1, &(size_t){0}); 
        FILE *f = fopen(eq + 1, "rb"); assert(f); fseek(f, 0, SEEK_END); m->size[i] = (uint32_t)ftell(f); fclose(f);
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h, m->bytes[i], m->size[i]);
        mf->files[i].bytes = m->size[i]; sha256_final(&h, mf->files[i].digest); mf->bytes += m->size[i];
        if (!i) { strcpy(md->driver, argv[at]); strcpy(md->config, argv[at]); strcpy(md->data, argv[at]); }
    }
    mf->count = md->count;
    assert(!pp_metadata_digest(md, mf->metadata)); assert(!pp_manifest_digest(mf, mf->digest));
    struct pp_package_ops ops = {m, mem_now, mem_poll, mem_open, mem_read, mem_inspect, mem_close};
    struct pp_package *pkg = NULL;
    int e = pp_package_open(md, NULL, mf, &ops, &pkg);
    if (e) printf("OPEN %d\n", e);
    else {
        struct pp_trust_package res; e = pp_trust_package_check(pkg, r, roots, now, &res);
        printf("PACKAGE %d sig=%d reason=%d pe=%u verified=%u unsigned=%u catalogs=%u bad=%u signer=%s\n", e, res.signature,
               res.reason, res.pe_files, res.verified_files, res.unsigned_files, res.catalogs, res.first_bad, res.signer);
        pp_package_close(pkg);
    }
    for (unsigned i = 0; i < md->count; i++) free(m->bytes[i]);
    free(mf); free(m); free_roots(r, roots);
    return 0;
}
int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--package")) return package_mode(argc, argv);
    if (argc == 2 && !strcmp(argv[1], "--roots")) {
        size_t count; const struct pp_trust_root *roots = pp_trust_default_roots(&count);
        for (size_t i = 0; i < count; i++) {
            char name[96]; int rsa = -1, ca = -2;
            int e = pp_trust_root_name(&roots[i], name, &rsa, &ca);
            printf("ROOT %zu %d %d %d %zu %s\n", i, e, rsa, ca, roots[i].size, name);
        }
        return 0;
    }
    assert(argc >= 4);
    int64_t now = strtoll(argv[1], NULL, 10);
    unsigned roots = (unsigned)strtoul(argv[2], NULL, 10);
    assert(argc >= 3 + (int)roots);
    struct pp_trust_root *r = calloc(roots ? roots : 1, sizeof(*r)); assert(r);
    for (unsigned i = 0; i < roots; i++) { size_t n; r[i].der = slurp(argv[3 + i], &n); r[i].size = n; }
    for (int i = 3 + (int)roots; i < argc; i++) {
        size_t n; uint8_t *image = slurp(argv[i], &n);
        struct pp_trust_result res; memset(&res, 0xaa, sizeof(res));
        int e = pp_trust_pe(image, n, r, roots, now, &res);
        if (e) { printf("ERROR %s %d\n", argv[i], e); free(image); continue; }
        printf("RESULT %s %d %d %u %lld %u signer=%s root=%s\n", argv[i], res.signature, res.reason, res.timestamped,
               (long long)res.signing_time, res.digest, res.signer, res.root);
        free(image);
    }
    free_roots(r, roots);
    return 0;
}
