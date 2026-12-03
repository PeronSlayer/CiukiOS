/* Authored package peers; no vendor payloads or guest execution. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_package.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct fixture {
    struct pp_metadata metadata;
    struct pp_manifest manifest;
    struct pp_package_ops ops;
    struct pp_stage stage;
    const char *mode, *root;
    int fd;
    unsigned opened, closed, reads, polls, host_calls;
    uint64_t clock;
};
static int mode(struct fixture *c, const char *s) { return !strcmp(c->mode, s); }
static uint32_t u32(const uint8_t *p)
{ return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void zero(const void *v, size_t n)
{ const uint8_t *p = v; for (size_t i = 0; i < n; i++) assert(!p[i]); }
static void setup(struct fixture *c, const char *manifest)
{
    struct pp_metadata *m = &c->metadata;
    m->peer = PP_NT; m->count = 3;
    strcpy(m->model, "Authored Printer"); strcpy(m->environment, "Windows 4.0");
    strcpy(m->source, "\\\\server\\print$\\win40\\0"); strcpy(m->driver, "driver.dll");
    strcpy(m->config, "driver.dll"); strcpy(m->data, "model.dat"); strcpy(m->datatype, "RAW");
    strcpy(m->files[0].name, "driver.dll"); strcpy(m->files[1].name, "empty.dll"); strcpy(m->files[2].name, "model.dat");
    uint8_t wire[380]; FILE *f = fopen(manifest, "rb"); assert(f);
    assert(fread(wire, 1, sizeof(wire), f) == sizeof(wire) && fgetc(f) == EOF); assert(!fclose(f));
    assert(!memcmp(wire, "PPST\1\0\0\0", 8));
    c->manifest.count = u32(wire + 8); c->manifest.bytes = u32(wire + 12);
    memcpy(c->manifest.metadata, wire + 16, 32); memcpy(c->manifest.digest, wire + 48, 32);
    for (unsigned i = 0; i < 3; i++) {
        const uint8_t *record = wire + 80 + 100 * i;
        assert(!strcmp((const char *)record, m->files[i].name));
        c->manifest.files[i].bytes = u32(record + 64); memcpy(c->manifest.files[i].digest, record + 68, 32);
    }
    c->stage.owned = c->stage.sealed = 1; c->stage.fd = -1; c->stage.count = 3;
    assert(strlen(c->root) < sizeof(c->stage.path)); strcpy(c->stage.path, c->root);
    for (unsigned i = 0; i < 3; i++) strcpy(c->stage.names[i], m->files[i].name);
}
static uint64_t now(void *v)
{
    struct fixture *c = v;
    if (mode(c, "caller-mutate")) {
        memset(&c->metadata, 0xa5, sizeof(c->metadata)); memset(&c->manifest, 0xa5, sizeof(c->manifest));
        memset(&c->ops, 0, sizeof(c->ops)); memset(&c->stage, 0xa5, sizeof(c->stage));
    }
    return c->clock;
}
static int poll(void *v)
{
    struct fixture *c = v; c->polls++;
    if (c->reads && mode(c, "cancel")) return -ECANCELED;
    if (c->reads && mode(c, "logoff")) return -EACCES;
    if (c->reads && mode(c, "positive-poll")) return 1;
    return 0;
}
static int source_open(void *v, const char *name, uint64_t end, uint32_t *handle, uint32_t *size, uint64_t *generation)
{
    struct fixture *c = v; assert(c->fd < 0 && end > c->clock);
    if (mode(c, "denied")) return -EACCES;
    if (mode(c, "positive-open")) return 1;
    char path[1024]; assert(snprintf(path, sizeof(path), "%s/%s", c->root, name) < (int)sizeof(path));
    c->fd = open(path, O_RDONLY | O_NOFOLLOW); if (c->fd < 0) return -errno;
    struct stat st; assert(!fstat(c->fd, &st)); assert(S_ISREG(st.st_mode));
    *handle = (unsigned)c->fd; *size = (uint32_t)st.st_size; *generation = 42; c->opened++;
    if (mode(c, "size")) (*size)++;
    if (mode(c, "open-timeout")) c->clock += PP_OPERATION_MS;
    if (mode(c, "clock-back")) c->clock--;
    return 0;
}
static int source_read(void *v, uint32_t fd, uint32_t off, void *p, unsigned n, uint64_t end)
{
    struct fixture *c = v; assert((unsigned)c->fd == fd && end > c->clock); c->reads++;
    if (mode(c, "read-error")) return -EIO;
    if (mode(c, "short-file")) return 0;
    if (mode(c, "overread")) return (int)n + 1;
    if (mode(c, "short-positive") && n > 3) n = 3;
    if (mode(c, "read-timeout")) c->clock += PP_OPERATION_MS;
    if (mode(c, "budget")) c->clock += PP_WORK_MS;
    ssize_t got = pread(c->fd, p, n, off); assert(got >= 0);
    if (mode(c, "read-mutate") && got) ((uint8_t *)p)[0] ^= 1;
    if (mode(c, "append") && !got) { *(uint8_t *)p = 1; return 1; }
    return (int)got;
}
static int inspect(void *v, uint32_t fd, uint64_t end, uint32_t *size, uint64_t *generation)
{
    struct fixture *c = v; assert((unsigned)c->fd == fd && end > c->clock);
    struct stat st; assert(!fstat(c->fd, &st)); *size = (uint32_t)st.st_size; *generation = 42;
    if (mode(c, "generation")) (*generation)++;
    if (mode(c, "inspect-size")) (*size)++;
    if (mode(c, "inspect-timeout")) c->clock += PP_OPERATION_MS;
    return mode(c, "inspect-error") ? -EIO : mode(c, "positive-inspect") ? 1 : 0;
}
static int source_close(void *v, uint32_t fd)
{
    struct fixture *c = v; assert((unsigned)c->fd == fd); assert(!close(c->fd)); c->fd = -1; c->closed++;
    return mode(c, "close-error") ? -EIO : mode(c, "positive-close") ? 1 : 0;
}
static int host(void *v, enum pp_binary_kind kind, const char *module, const char *symbol, uint32_t ordinal)
{
    struct fixture *c = v; c->host_calls++; assert(kind == PP_BINARY_PE || kind == PP_BINARY_NE);
    if (mode(c, "host-cancel")) return -ECANCELED;
    if (mode(c, "host-positive")) return 1;
    if (strcmp(module, "kernel") && strcmp(module, "kernel32.dll")) return -ENOENT;
    if (!symbol && !ordinal) return 0;
    if (mode(c, "host-missing")) return -ENOENT;
    return (symbol && (!strcmp(symbol, "Foo") || !strcmp(symbol, "GetVersion"))) || ordinal == 23 ? 0 : -ENOENT;
}
static void manifest_units(struct fixture *c)
{
    struct pp_manifest *m = malloc(sizeof(*m)); assert(m); *m = c->manifest;
    uint8_t digest[32]; assert(!pp_manifest_digest(m, digest)); assert(!memcmp(digest, m->digest, 32));
    m->files[127].bytes = UINT32_MAX; assert(!pp_manifest_digest(m, digest));
    assert(!memcmp(digest, m->digest, 32));
    m->count = 0; assert(pp_manifest_digest(m, digest) == -EINVAL); zero(digest, 32);
    m->count = PP_FILES + 1; assert(pp_manifest_digest(m, digest) == -EINVAL);
    m->count = 5; m->bytes = 0;
    for (unsigned i = 0; i < 5; i++) m->files[i].bytes = PP_FILE_BYTES;
    assert(pp_manifest_digest(m, digest) == -EFBIG); zero(digest, 32);
    assert(pp_metadata_bound_digest(NULL, NULL, digest) < 0); zero(digest, 32);
    free(m);
}
static void create_stage(struct fixture *c)
{
    uint8_t nonce[16] = {8}; uint8_t *buffer = malloc(PP_COPY_BYTES); assert(buffer);
    assert(!pp_stage_init(&c->stage, c->root, nonce)); assert(!pp_stage_begin(&c->stage));
    unsigned missing = 0;
    for (unsigned i = 0; i < 3; i++) {
        const char *name = c->metadata.files[i].name; char path[1024];
        assert(snprintf(path, sizeof(path), "%s/%s", c->root, name) < (int)sizeof(path));
        FILE *f = fopen(path, "rb");
        assert(!pp_stage_open(&c->stage, name));
        if (!f) { assert(errno == ENOENT); missing |= 1u << i; }
        else {
            size_t n;
            while ((n = fread(buffer, 1, PP_COPY_BYTES, f))) assert(!pp_stage_write(&c->stage, buffer, (unsigned)n));
            assert(!ferror(f) && !fclose(f));
        }
        assert(!pp_stage_finish(&c->stage));
    }
    assert(!pp_stage_seal(&c->stage, &c->manifest));
    for (unsigned i = 0; i < 3; i++) if (missing & (1u << i)) {
        char path[1024]; assert(snprintf(path, sizeof(path), "%s/%s", c->stage.path, c->stage.names[i]) < (int)sizeof(path));
        assert(!unlink(path));
    }
    free(buffer);
}
int main(int argc, char **argv)
{
    assert(argc == 7);
    struct fixture *c = calloc(1, sizeof(*c)); assert(c);
    c->root = argv[1]; c->mode = argv[3]; c->fd = -1; c->clock = 1000; setup(c, argv[2]);
    manifest_units(c);
    int staged = !strcmp(argv[6], "stage");
    if (staged) create_stage(c);
    struct pp_stage *saved_stage = malloc(sizeof(*saved_stage)); assert(saved_stage); *saved_stage = c->stage;
    if (mode(c, "disk-manifest")) {
        char path[1024]; assert(snprintf(path, sizeof(path), "%s/manifest.pp", c->stage.path) < (int)sizeof(path));
        FILE *f = fopen(path, "wb"); assert(f); assert(fwrite("untrusted", 1, 9, f) == 9 && !fclose(f));
    }
    if (mode(c, "stage-fifo") || mode(c, "stage-link")) {
        char path[1024]; assert(snprintf(path, sizeof(path), "%s/model.dat", c->stage.path) < (int)sizeof(path));
        assert(!unlink(path));
        if (mode(c, "stage-fifo")) assert(!mkfifo(path, 0600));
        else assert(!symlink("../model.dat", path));
    }
    const uint8_t *binding = NULL; uint8_t bound[32]; memset(bound, 0x98, sizeof(bound));
    if (!strcmp(argv[5], "bound")) binding = bound;
    if (mode(c, "wrong-binding")) { bound[0] ^= 1; binding = bound; }
    if (mode(c, "no-binding")) binding = NULL;
    if (mode(c, "count")) c->manifest.count = 2;
    if (mode(c, "total")) c->manifest.bytes++;
    if (mode(c, "metadata")) c->manifest.metadata[0] ^= 1;
    if (mode(c, "digest")) c->manifest.digest[0] ^= 1;
    if (mode(c, "file-digest")) c->manifest.files[2].digest[0] ^= 1;
    if (mode(c, "oversize")) c->manifest.files[0].bytes = PP_FILE_BYTES + 1;
    if (mode(c, "names")) strcpy(c->metadata.files[1].name, "other.dat");
    if (mode(c, "unterminated")) memset(c->metadata.model, 'x', sizeof(c->metadata.model));
    if (mode(c, "path")) strcpy(c->metadata.files[2].name, "../model.dat");
    if (mode(c, "empty-role")) strcpy(c->metadata.driver, "model.dat");
    if (mode(c, "stage-unsealed")) c->stage.sealed = 0;
    if (mode(c, "stage-unowned")) c->stage.owned = 0;
    if (mode(c, "stage-active")) c->stage.fd = 0;
    if (mode(c, "stage-name")) strcpy(c->stage.names[2], "other.dat");
    if (mode(c, "stage-count")) c->stage.count++;
    if (mode(c, "start-overflow")) c->clock = UINT64_MAX;
    c->ops = (struct pp_package_ops){c, now, poll, source_open, source_read, inspect, source_close};
    struct pp_package *p = (void *)1;
    int e = staged ?
        pp_stage_package(&c->stage, &c->metadata, binding, &c->manifest, c, now, poll, &p) :
        pp_package_open(&c->metadata, binding, &c->manifest, &c->ops, &p);
    assert(c->fd < 0 && c->opened == c->closed);
    if (e != atoi(argv[4])) { fprintf(stderr, "%s/%s got %d expected %s\n", argv[6], c->mode, e, argv[4]); abort(); }
    if (e) assert(!p);
    else {
        struct pp_metadata *m = malloc(sizeof(*m)); struct pp_manifest *f = malloc(sizeof(*f)); assert(m && f);
        assert(!pp_package_records(p, m, f)); assert(!pp_manifest_check(m, binding, f));
        /* Input records and files may be gone before graph inspection/use. */
        memset(&c->metadata, 0, sizeof(c->metadata)); memset(&c->manifest, 0, sizeof(c->manifest));
        for (unsigned i = 0; i < m->count; i++) {
            char path[1024]; assert(snprintf(path, sizeof(path), "%s/%s", staged ? saved_stage->path : c->root, m->files[i].name) < (int)sizeof(path));
            assert(!unlink(path));
        }
        uint8_t bytes[PP_COPY_BYTES];
        for (unsigned i = 0; i < 3; i++) {
            char path[1024]; assert(snprintf(path, sizeof(path), "%s/snapshot-%u", c->root, i) < (int)sizeof(path));
            FILE *out = fopen(path, "wb"); assert(out);
            for (uint32_t off = 0; off < f->files[i].bytes;) {
                int got = pp_package_read(p, i, off, bytes, sizeof(bytes)); assert(got > 0);
                assert(fwrite(bytes, 1, (unsigned)got, out) == (unsigned)got); off += (unsigned)got;
            }
            assert(!fclose(out)); assert(!pp_package_read(p, i, f->files[i].bytes, bytes, 1));
        }
        struct pp_binary_info info; assert(!pp_package_binary(p, 0, &info));
        assert(!memcmp(info.digest, f->files[0].digest, 32) && info.view_bytes);
        assert(pp_package_binary(p, 2, &info) == -ENOEXEC); zero(&info, sizeof(info));
        struct pp_binary_export ex; assert(!pp_package_export(p, 0, "Enable", 0, &ex)); assert(ex.kind == PP_EXPORT_CODE);
        struct pp_binary_links links; memset(&links, 0xa5, sizeof(links));
        e = pp_package_link(p, c, mode(c, "host-none") ? NULL : host, &links);
        int expected = mode(c, "host-none") || mode(c, "host-missing") ? -ENOENT :
            mode(c, "host-cancel") ? -ECANCELED : mode(c, "host-positive") ? -EINVAL : 0;
        assert(e == expected); if (e) zero(&links, sizeof(links));
        memset(m, 0xa5, sizeof(*m)); memset(f, 0xa5, sizeof(*f));
        assert(!pp_package_records(p, m, f)); assert(!pp_manifest_check(m, binding, f));
        assert(pp_package_read(p, 3, 0, bytes, 1) == -EINVAL);
        assert(pp_package_read(p, 0, 0, bytes, PP_COPY_BYTES + 1) == -EINVAL);
        assert(pp_package_read(p, 0, UINT32_MAX, bytes, 1) == -EINVAL);
        free(m); free(f);
    }
    pp_package_close(p); pp_package_close(NULL);
    if (staged) { pp_stage_abort(saved_stage); assert(!saved_stage->owned); }
    free(saved_stage); free(c); return 0;
}
