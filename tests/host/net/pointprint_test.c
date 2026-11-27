/* Authored metadata/copy failure harness. No vendor payloads or fake DDI.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static uint8_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb"); assert(f);
    assert(!fseek(f, 0, SEEK_END)); long size = ftell(f); assert(size >= 0);
    rewind(f); uint8_t *p = malloc((size_t)size + 1); assert(p);
    assert(fread(p, 1, (size_t)size, f) == (size_t)size); assert(!fclose(f));
    *n = (size_t)size; return p;
}
static int decode(const char *mode, const char *path, struct pp_metadata *m)
{
    size_t n; uint8_t *p = load(path, &n); int e;
    if (!strcmp(mode, "nt")) e = pp_driver_info3(p, n, PP_NT, "\\\\ntpeer\\print$\\win40\\0", m);
    else { assert(n >= 6); e = pp_rap_info52(p, 6, p + 6, n - 6, m); }
    free(p); return e;
}
static void filenames(void)
{
    const char *bad[] = {"../driver.drv", "x/../driver.drv", "x//y.drv", "\\\\other\\d$\\x.dll", "/tmp/driver", "C:driver.drv",
        "C:\\..\\x.dll", "x.", "x ", "con", "CON.dll", "nul.dat", "lpt1.drv", "aux.hlp", "x:stream", "x~1.dll",
        "x?dll", "x*dll", "gdi32.dll", "USER32.DLL", "krnl386.exe", "a/", "a/./b", "", "x\n.drv"};
    char name[PP_NAME];
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) assert(pp_filename(bad[i], name) < 0 && !name[0]);
    assert(!pp_filename("C:\\WINDOWS\\SYSTEM\\UNIDRV.DLL", name) && !strcmp(name, "unidrv.dll"));
    assert(!pp_filename("relative/path/Model.DRV", name) && !strcmp(name, "model.drv"));
    const char *good_sources[]={"\\\\server\\PRINTER$\\model.drv", "\\\\server\\PRINTER$\\disk\\drivers\\model.dr_",
        "\\\\server\\print$\\win40\\0\\disk\\model.drv", "\\\\SERVER\\PRINT$\\WIN40\\0\\model.drv"};
    for (unsigned i=0;i<sizeof(good_sources)/sizeof(*good_sources);i++) assert(!pp_source_file(good_sources[i]));
    const char *bad_sources[]={"", "x", "\\\\server\\other\\model.drv", "\\\\server\\print$\\win40\\1\\model.drv",
        "\\\\server\\PRINTER$\\..\\model.drv", "\\\\server\\PRINTER$\\.\\model.drv",
        "\\\\server\\PRINTER$\\disk\\\\model.drv", "\\\\server\\PRINTER$\\DISK\\model.drv",
        "\\\\server\\PRINTER$\\disk.\\model.drv", "\\\\server\\PRINTER$\\disk~1\\model.drv",
        "\\\\server\\PRINTER$\\nul\\model.drv", "\\\\server\\PRINTER$\\disk/other\\model.drv",
        "\\\\server\\PRINTER$\\disk\\kernel32.dll", "\\\\server\\PRINTER$\\disk\\MODEL.DRV"};
    for (unsigned i=0;i<sizeof(bad_sources)/sizeof(*bad_sources);i++) assert(pp_source_file(bad_sources[i])<0);
    char unterminated[PP_PATH];memset(unterminated,'x',sizeof(unterminated));
    assert(pp_source_file(unterminated)==-ENAMETOOLONG);
}
static void trust(void)
{
    unsigned p = 99;
    assert(!pp_signing_policy(NULL, 0, &p) && p == 0);
    for (unsigned policy = 0; policy < 3; policy++) {
        uint8_t bytes[4] = {(uint8_t)policy, 0, 0, 0};
        assert(!pp_signing_policy(bytes, 4, &p) && p == policy);
        for (unsigned status = PP_UNSIGNED; status <= PP_UNVERIFIED; status++) {
            enum pp_trust_action action = PP_BLOCK;
            assert(!pp_signature_action(policy, (enum pp_signature)status, &action));
            unsigned expected = !policy || status == PP_VERIFIED ? PP_ALLOW : policy == 1 ? PP_WARN : PP_BLOCK;
            assert(action == expected);
        }
    }
    uint8_t bad[4] = {3, 0, 0, 0};
    assert(pp_signing_policy(bad, 4, &p) == -EINVAL);
    bad[0] = 0; bad[3] = 1;
    assert(pp_signing_policy(bad, 4, &p) == -EINVAL);
    assert(pp_signing_policy(bad, 3, &p) == -EINVAL);
    assert(pp_signature_action(3, PP_VERIFIED, (void *)&p) == -EINVAL);
    assert(pp_signature_action(0, (enum pp_signature)99, (void *)&p) == -EINVAL);
}
struct fixture {
    struct pp_metadata metadata;
    struct pp_stage stage;
    const char *source, *fault;
    uint64_t time;
    unsigned opened, closed, snapshots, polls, reads, seals, begins;
    unsigned second_pass;
    uint32_t previous_offset;
};
static int fault(struct fixture *f, const char *what) { return !strcmp(f->fault, what); }
static uint64_t now(void *v) { return ((struct fixture *)v)->time; }
static int poll_attempt(void *v)
{
    struct fixture *f = v; f->polls++;
    if (fault(f, "cancel") && f->polls == 6) return -ECANCELED;
    if (fault(f, "logoff") && f->polls == 8) return -EACCES;
    if (fault(f, "cancel-sealed") && f->seals) return -ECANCELED;
    return 0;
}
static int snapshot(void *v, uint64_t deadline, struct pp_metadata *m)
{
    struct fixture *f = v; assert(deadline >= f->time);
    f->snapshots++; *m = f->metadata;
    if (fault(f, "stale") && f->snapshots == 2) m->revision++;
    if (fault(f, "initial-stale")) m->model[0] = 'X';
    if (fault(f, "snapshot")) return -EACCES;
    if (fault(f, "snapshot-timeout")) f->time = deadline + 1;
    return 0;
}
static uint64_t generation(const struct stat *s)
{ return (uint64_t)s->st_mtim.tv_sec * 1000000000u + (unsigned)s->st_mtim.tv_nsec; }
static int source_open(void *v, const char *name, uint64_t deadline, uint32_t *handle, uint32_t *bytes, uint64_t *gen)
{
    struct fixture *f = v; assert(deadline >= f->time);
    if (fault(f, "open")) return -EACCES;
    char path[1024]; snprintf(path, sizeof(path), "%s/%s", f->source, name);
    int fd = open(path, O_RDONLY); if (fd < 0) return -errno;
    struct stat s; assert(!fstat(fd, &s) && s.st_size >= 0 && (uint64_t)s.st_size <= UINT32_MAX);
    *handle = (uint32_t)fd; *bytes = (uint32_t)s.st_size; *gen = generation(&s);
    f->opened++; f->previous_offset = 0; f->second_pass = 0;
    if (fault(f, "oversize")) *bytes = PP_FILE_BYTES + 1;
    if (fault(f, "open-timeout")) f->time = deadline + 1;
    return 0;
}
static int source_read(void *v, uint32_t handle, uint32_t offset, void *p, unsigned bytes, uint64_t deadline)
{
    struct fixture *f = v; assert(deadline >= f->time); f->reads++;
    if (fault(f, "read")) return -EIO;
    if (fault(f, "short")) return 0;
    if (fault(f, "overread")) return (int)bytes + 1;
    if (offset < f->previous_offset) f->second_pass = 1;
    f->previous_offset = offset;
    if (fault(f, "short-positive") && bytes > 17) bytes = 17;
    ssize_t n = pread((int)handle, p, bytes, offset); assert(n >= 0);
    if (fault(f, "mutate") && f->second_pass && n) ((uint8_t *)p)[0] ^= 1;
    if (fault(f, "append") && !n) { *(uint8_t *)p = 'x'; n = 1; }
    if (fault(f, "read-timeout")) f->time = deadline + 1;
    if (fault(f, "budget")) f->time += 19000;
    if (fault(f, "clock-back")) f->time = 0;
    return (int)n;
}
static int inspect(void *v, uint32_t handle, uint64_t deadline, uint32_t *bytes, uint64_t *gen)
{
    struct fixture *f = v; assert(deadline >= f->time);
    struct stat s; assert(!fstat((int)handle, &s));
    *bytes = (uint32_t)s.st_size; *gen = generation(&s);
    if (fault(f, "generation")) (*gen)++;
    if (fault(f, "size")) (*bytes)++;
    return fault(f, "inspect") ? -EIO : 0;
}
static int source_close(void *v, uint32_t handle)
{
    struct fixture *f = v; assert(!close((int)handle)); f->closed++;
    return fault(f, "close") ? -EIO : 0;
}
static int sink_begin(void *v)
{
    struct fixture *f = v; f->begins++;
    int e = pp_stage_begin(&f->stage);
    return !e && fault(f, "begin") ? -ENOSPC : e;
}
static int sink_open(void *v, const char *name)
{
    struct fixture *f = v;
    return fault(f, "sink-open") ? -ENOSPC : pp_stage_open(&f->stage, name);
}
static int sink_write(void *v, const void *p, unsigned n)
{
    struct fixture *f = v;
    if (fault(f, "disk-full")) { assert(!pp_stage_write(&f->stage, p, n / 2)); return -ENOSPC; }
    return pp_stage_write(&f->stage, p, n);
}
static int sink_finish(void *v)
{
    struct fixture *f = v; int e = pp_stage_finish(&f->stage);
    return !e && fault(f, "fsync") ? -EIO : e;
}
static int sink_seal(void *v, const struct pp_manifest *m)
{
    struct fixture *f = v; f->seals++;
    int e = pp_stage_seal(&f->stage, m);
    return !e && fault(f, "seal") ? -EIO : e;
}
static void sink_abort(void *v) { pp_stage_abort(&((struct fixture *)v)->stage); }
static void copy(const char *metadata, const char *source, const char *parent, const char *fault_name, int expected)
{
    struct fixture *f = calloc(1, sizeof(*f)); assert(f);
    assert(!decode("nt", metadata, &f->metadata));
    f->source = source; f->fault = fault_name; f->time = 100;
    uint8_t nonce[16] = {1}; assert(!pp_stage_init(&f->stage, parent, nonce));
    if (fault(f, "collision")) { assert(!mkdir(f->stage.path, 0700)); }
    struct pp_copy_ops ops = {f, now, poll_attempt, snapshot, source_open, source_read, inspect, source_close,
        sink_begin, sink_open, sink_write, sink_finish, sink_seal, sink_abort};
    struct pp_manifest m; memset(&m, 0xff, sizeof(m));
    int result = pp_copy_package(&f->metadata, &ops, &m);
    if (result != expected) fprintf(stderr, "%s: got %d expected %d\n", fault_name, result, expected);
    assert(result == expected && f->opened == f->closed);
    if (result) {
        const uint8_t *b = (void *)&m;
        for (size_t i = 0; i < sizeof(m); i++) assert(!b[i]);
        struct stat s;
        if (fault(f, "collision")) { assert(!stat(f->stage.path, &s)); assert(!rmdir(f->stage.path)); }
        else assert(stat(f->stage.path, &s) && errno == ENOENT);
    } else {
        assert(f->stage.sealed && f->seals == 1 && m.count == f->metadata.count);
        printf("STAGED %s\n", f->stage.path);
    }
    free(f);
}
int main(int argc, char **argv)
{
    assert(argc >= 2);
    if (!strcmp(argv[1], "policy")) { filenames(); trust(); }
    else if (!strcmp(argv[1], "copy")) { assert(argc == 7); copy(argv[2], argv[3], argv[4], argv[5], atoi(argv[6])); }
    else {
        assert(argc == 4); struct pp_metadata *m = malloc(sizeof(*m)); assert(m);
        memset(m, 0xff, sizeof(*m)); int e = decode(argv[1], argv[2], m), expected = atoi(argv[3]);
        if (e != expected) fprintf(stderr, "%s: got %d expected %d\n", argv[2], e, expected);
        assert(e == expected);
        if (e) { const uint8_t *p = (void *)m; for (size_t i = 0; i < sizeof(*m); i++) assert(!p[i]); }
        else {
            assert(!pp_metadata_valid(m));
            printf("MODEL %s\nSOURCE %s\nDRIVER %s\nDATA %s\nCONFIG %s\nCOUNT %u\n", m->model, m->source, m->driver, m->data, m->config, m->count);
            for (unsigned i = 0; i < m->count; i++) printf("FILE %s\n", m->files[i].name);
        }
        free(m);
    }
    puts("PASS Point and Print component"); return 0;
}
