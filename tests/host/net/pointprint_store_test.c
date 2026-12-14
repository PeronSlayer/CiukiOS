/* Real filesystem persistence/fault adapter; authored binaries only.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_store.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *fault;
static unsigned writes, syncs, renames, closes, polls, armed;
static uint64_t clock_ms = 1000;
static unsigned fail(const char *name, unsigned n)
{
    if (!armed) return 0;
    char text[64]; snprintf(text, sizeof(text), "%s-%u", name, n);
    return !strcmp(text, fault);
}
ssize_t __real_write(int, const void *, size_t);
int __real_fsync(int);
int __real_rename(const char *, const char *);
int __real_close(int);
ssize_t __wrap_write(int fd, const void *p, size_t n)
{
    if (!armed) return __real_write(fd, p, n);
    writes++;
    if (fail("write", writes)) { errno = ENOSPC; return -1; }
    if (fail("crash-write", writes)) _exit(77);
    if (!strcmp(fault, "zero-write")) return 0;
    if (!strcmp(fault, "eintr") && writes == 1) { errno = EINTR; return -1; }
    if (!strcmp(fault, "short-write") && n > 7) n = 7;
    return __real_write(fd, p, n);
}
int __wrap_fsync(int fd)
{
    if (!armed) return __real_fsync(fd);
    syncs++;
    if (fail("sync", syncs)) { errno = EIO; return -1; }
    if (fail("crash-sync", syncs)) _exit(77);
    int e = __real_fsync(fd);
    if (fail("crash-after-sync", syncs)) _exit(77);
    return e;
}
int __wrap_rename(const char *a, const char *b)
{
    if (!armed) return __real_rename(a, b);
    renames++;
    if (!strcmp(fault, "rename")) { errno = EIO; return -1; }
    if (!strcmp(fault, "crash-before-rename")) _exit(77);
    int e = __real_rename(a, b);
    if (!strcmp(fault, "crash-after-rename")) _exit(77);
    return e;
}
int __wrap_close(int fd)
{
    int e = __real_close(fd);
    if (armed && fail("close", ++closes)) { errno = EIO; return -1; }
    return e;
}
static uint64_t now(void *v) { (void)v; return clock_ms; }
static int poll(void *v)
{
    (void)v; polls++;
    if (fail("crash-poll", polls)) _exit(77);
    if (fail("cancel", polls)) return -ECANCELED;
    if (fail("logoff", polls)) return -EACCES;
    if (fail("positive", polls)) return 1;
    if (fail("back", polls)) clock_ms--;
    if (fail("deadline", polls)) clock_ms += PP_OPERATION_MS;
    return 0;
}
static uint32_t u32(const uint8_t *p)
{ return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static struct pp_package *source(const char *root, const uint8_t *binding, uint8_t digest[32])
{
    struct pp_metadata *m = calloc(1, sizeof(*m)); struct pp_manifest *f = calloc(1, sizeof(*f));
    struct pp_stage *s = calloc(1, sizeof(*s)); assert(m && f && s);
    m->peer = PP_NT; m->count = 3;
    strcpy(m->model, "Authored Printer"); strcpy(m->environment, "Windows 4.0");
    strcpy(m->source, "\\\\server\\print$\\win40\\0"); strcpy(m->driver, "driver.dll");
    strcpy(m->config, "driver.dll"); strcpy(m->data, "model.dat"); strcpy(m->datatype, "RAW");
    strcpy(m->files[0].name, "driver.dll"); strcpy(m->files[1].name, "empty.dll"); strcpy(m->files[2].name, "model.dat");
    char path[1024]; snprintf(path, sizeof(path), "%s/manifest.pp", root);
    uint8_t wire[380]; FILE *file = fopen(path, "rb"); assert(file);
    assert(fread(wire, 1, sizeof(wire), file) == sizeof(wire) && fgetc(file) == EOF); assert(!fclose(file));
    assert(!memcmp(wire, "PPST\1\0\0\0", 8));
    f->count = u32(wire+8); f->bytes = u32(wire+12);
    memcpy(f->metadata, wire+16, 32); memcpy(f->digest, wire+48, 32); memcpy(digest, f->digest, 32);
    for (unsigned i=0; i<3; i++) {
        assert(!strcmp((const char *)wire+80+100*i, m->files[i].name));
        f->files[i].bytes = u32(wire+144+100*i); memcpy(f->files[i].digest, wire+148+100*i, 32);
        strcpy(s->names[i], m->files[i].name);
    }
    assert(strlen(root) < sizeof(s->path)); strcpy(s->path, root);
    s->owned = s->sealed = 1; s->fd = -1; s->count = 3;
    struct pp_package *p = NULL; assert(!pp_stage_package(s, m, binding, f, NULL, now, poll, &p));
    free(s); free(m); free(f); return p;
}
static void compare(const struct pp_package *a, const struct pp_package *b)
{
    struct pp_manifest *f = malloc(sizeof(*f)); assert(f);
    assert(!pp_package_records(a, NULL, f));
    uint8_t x[PP_COPY_BYTES], y[PP_COPY_BYTES];
    for (unsigned i=0; i<f->count; i++) for (uint32_t off=0; off<f->files[i].bytes;) {
        int n = pp_package_read(a, i, off, x, sizeof(x)); assert(n > 0);
        assert(pp_package_read(b, i, off, y, sizeof(y)) == n && !memcmp(x, y, (size_t)n));
        off += (unsigned)n;
    }
    free(f);
}
int main(int argc, char **argv)
{
    assert(argc == 7);
    fault = argv[4]; uint8_t binding[32], id[32], nonce[16] = {0x98}; memset(binding, 0x98, 32);
    struct pp_package *p = source(argv[1], !strcmp(argv[6], "bound") ? binding : NULL, id);
    polls = 0;
    const struct pp_store_ops ops = {NULL, now, poll}; struct pp_store_result result = {0};
    struct pp_package *loaded = NULL; unsigned removed = 0;
    armed = 1; int e;
    if (!strcmp(argv[3], "put")) e = pp_store_put(argv[2], nonce, p,
        !strcmp(argv[6], "bound") ? binding : NULL, &ops, &result);
    else if (!strcmp(argv[3], "wrong-binding")) e = pp_store_put(argv[2], nonce, p, binding, &ops, &result);
    else if (!strcmp(argv[3], "get")) e = pp_store_get(argv[2], id, &ops, &loaded);
    else if (!strcmp(argv[3], "recover")) e = pp_store_recover(argv[2], &ops, &removed);
    else { assert(0); return 1; }
    armed = 0;
    printf("RESULT %d state=%u reused=%u removed=%u writes=%u syncs=%u renames=%u closes=%u polls=%u\n",
           e, result.state, result.reused, removed, writes, syncs, renames, closes, polls);
    if (atoi(argv[5]) != 9999) assert(e == atoi(argv[5])); else assert(e < 0);
    if (!strcmp(argv[3], "put") || !strcmp(argv[3], "wrong-binding")) {
        if (result.state) {
            assert(result.state == PP_STORE_DURABLE || (e && result.state == PP_STORE_VISIBLE));
            assert(!memcmp(result.digest, id, 32));
            clock_ms = 1000; assert(!pp_store_get(argv[2], id, &ops, &loaded)); compare(p, loaded);
        } else { uint8_t zero[sizeof(result)] = {0}; assert(!memcmp(&result, zero, sizeof(result))); }
    } else if (!strcmp(argv[3], "get")) { if (e) assert(!loaded); else compare(p, loaded); }
    pp_package_close(loaded); pp_package_close(p); return 0;
}
