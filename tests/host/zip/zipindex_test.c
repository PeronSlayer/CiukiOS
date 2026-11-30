/* SPDX-License-Identifier: MIT
 * fx-explorerperf: the kept member index of apps/files/zip.c. Real archives written by test_zipindex.py, the
 * production reader, the native VFS over a scratch folder; built with ASan/UBSan/LSan.
 *   zipindex_test <fixtures> <scratch> */
#include "../../../apps/files/zip.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *fixtures, *scratch;
struct rows { unsigned count; char names[64][96]; unsigned folder[64]; char targets[64][FM_PATH]; };
static int collect(void *ctx, const struct fm_shell_item *item)
{
    struct rows *r = ctx;
    if (r->count < 64) {
        snprintf(r->names[r->count], sizeof(r->names[0]), "%s", item->name); r->folder[r->count] = item->folder;
        snprintf(r->targets[r->count], sizeof(r->targets[0]), "%s", item->target);
    }
    r->count++; return 0;
}
static void location(char *out, const char *archive, const char *prefix)
{ int n = snprintf(out, FM_PATH, "zip:%s/%s|%s", fixtures, archive, prefix); assert(n > 0 && n < FM_PATH); }
static int list(const char *archive, const char *prefix, unsigned flags, struct rows *r, struct files_zip_stats *st)
{
    char where[FM_PATH]; location(where, archive, prefix); memset(r, 0, sizeof(*r)); memset(st, 0, sizeof(*st));
    return files_zip_list_ex(where, collect, r, flags, st);
}
static int has(const struct rows *r, const char *name, unsigned folder)
{ for (unsigned i = 0; i < r->count && i < 64; i++) if (!strcmp(r->names[i], name)) return r->folder[i] == folder; return 0; }
static void copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb"), *b = fopen(to, "wb"); assert(a && b);
    char buf[65536]; size_t n; while ((n = fread(buf, 1, sizeof(buf), a))) assert(fwrite(buf, 1, n, b) == n);
    fclose(a); assert(!fclose(b));
}
static int file_is(const char *path, const char *text)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char got[256] = ""; size_t n = fread(got, 1, sizeof(got) - 1, f); fclose(f); got[n] = 0; return !strcmp(got, text);
}
/* round 3: what files_zip_stage reports to the copy dialog; cancel_after members complete, then it is cancelled */
struct stage_watch { unsigned files, total_files, members, cancel_after; uint64_t bytes, total_bytes, member_bytes; };
static void watch_update(void *ctx, unsigned files, unsigned total_files, uint64_t bytes, uint64_t total_bytes, const char *name)
{ struct stage_watch *w = ctx; (void)name; assert(bytes >= w->bytes && files >= w->files); w->files = files; w->total_files = total_files; w->bytes = bytes; w->total_bytes = total_bytes; }
static int watch_cancelled(void *ctx) { struct stage_watch *w = ctx; return w->cancel_after && w->members > w->cancel_after; }
static void watch_member(void *ctx, const char *name, uint64_t size) { struct stage_watch *w = ctx; (void)name; w->members++; w->member_bytes += size; }
/* A VFS that refuses the copy in "Temporary Directory 1" as an open file elsewhere would (EACCES). */
static int refuse_first;
static int busy_open(void *ctx, const char *path, int create)
{
    if (refuse_first && create && strstr(path, "/Temporary Directory 1 for ")) return -EACCES;
    return fm_native_vfs()->open(ctx, path, create);
}
static int busy_unlink(void *ctx, const char *path)
{
    if (refuse_first && strstr(path, "/Temporary Directory 1 for ")) return -EACCES;
    return fm_native_vfs()->unlink(ctx, path);
}
/* round 2: a volume that refuses to delete a read-only file, as FAT and Windows DeleteFile do */
static int fat_unlink(void *ctx, const char *path)
{
    struct stat st; if (!lstat(path, &st) && S_ISREG(st.st_mode) && !(st.st_mode & 0200)) return -EACCES;
    return fm_native_vfs()->unlink(ctx, path);
}
static int writable(const char *path) { struct stat st; return !stat(path, &st) && (st.st_mode & 0200); }
static int read_only(const char *path) { struct stat st; return !stat(path, &st) && !(st.st_mode & 0222); }
/* collect_shell (model.c) drops a repeated name of a namespace listing through a hash of its folded characters
 * once a listing has 32 items: names equal for compare() (ASCII case, Unicode case folding) are one item. */
static int dup_claims(void *ctx, const char *path, int *augment) { (void)ctx; *augment = 0; return !strncmp(path, "zip:/dup|", 9); }
static int dup_list(void *ctx, const char *path, const struct fm_vfs *fs, fm_shell_emit emit, void *out)
{
    (void)ctx; (void)path; (void)fs; struct fm_shell_item *item = calloc(1, sizeof(*item)); assert(item);
    static const char *const extra[] = {"name07", "NAME39", "CAF\xc3\x89", "caf\xc3\xa9", "Caf\xc3\xa9", "\xc3\x80 la carte", "\xc3\xa0 LA CARTE", "a/b", "A/B"};
    int error = 0;
    for (unsigned i = 0; !error && i < 40; i++) { memset(item, 0, sizeof(*item)); snprintf(item->name, sizeof(item->name), "Name%02u", i); error = emit(out, item); }
    for (unsigned i = 0; !error && i < sizeof(extra) / sizeof(*extra); i++) { memset(item, 0, sizeof(*item)); snprintf(item->name, sizeof(item->name), "%s", extra[i]); error = emit(out, item); }
    free(item); return error;
}
static void *reader(void *arg)
{
    (void)arg; struct rows r; struct files_zip_stats st;
    for (unsigned i = 0; i < 400; i++) { int e = list("live.zip", "A/", FILES_ZIP_MEMORY, &r, &st); assert(!e || e == -EWOULDBLOCK); if (!e) assert(r.count >= 1); }
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 3); fixtures = argv[1]; scratch = argv[2];
    struct rows r; struct files_zip_stats st; char where[FM_PATH];
    /* nothing kept yet: the UI thread's memory-only answer is EWOULDBLOCK */
    assert(list("nested.zip", "", FILES_ZIP_MEMORY, &r, &st) == -EWOULDBLOCK);
    location(where, "nested.zip", ""); assert(!files_zip_known(where));
    /* the first listing parses the archive with at most three reads */
    assert(!list("nested.zip", "", 0, &r, &st));
    assert(!st.cached && st.reads >= 1 && st.reads <= 3 && st.members == 8 && st.rows == r.count);
    assert(r.count == 5 && has(&r, "A", 1) && has(&r, "E", 1) && has(&r, "H", 1) && has(&r, "Mixed", 1) && has(&r, "g.txt", 0));
    for (unsigned i = 0; i < r.count; i++) if (r.folder[i]) { char want[FM_PATH]; snprintf(want, sizeof(want), "%s%s/", where, r.names[i]); assert(!strcmp(r.targets[i], want)); }
    /* every folder afterwards: a lookup (no read), any case of the path */
    assert(!list("nested.zip", "a/", 0, &r, &st) && st.cached && !st.reads && r.count == 2 && has(&r, "B", 1) && has(&r, "d.txt", 0));
    assert(!list("nested.zip", "A/B/", FILES_ZIP_MEMORY, &r, &st) && st.cached && r.count == 1 && has(&r, "c.txt", 0));
    assert(!list("nested.zip", "E/", 0, &r, &st) && r.count == 1 && has(&r, "f.txt", 0));   /* E/ is implied by E/f.txt */
    assert(!list("nested.zip", "H/", 0, &r, &st) && r.count == 0);                          /* an empty folder entry */
    assert(!list("nested.zip", "mixed/", 0, &r, &st) && r.count == 1 && has(&r, "Case.TXT", 0));
    assert(list("nested.zip", "missing/", 0, &r, &st) == -ENOENT && list("nested.zip", "g.txt/", 0, &r, &st) == -ENOENT);
    location(where, "nested.zip", "A/B/"); assert(files_zip_known(where));
    location(where, "nested.zip", "missing/"); assert(!files_zip_known(where));
    /* UTF-8 names (APPNOTE 4.4.4 bit 11) */
    assert(!list("nested.zip", "A/", 0, &r, &st));
    assert(!list("utf8.zip", "", 0, &r, &st) && r.count == 2 && has(&r, "Caff\xc3\xa8", 1) && has(&r, "\xc3\xa0 la carte.txt", 0));
    /* refusals are the reader's (EPERM, EACCES, ENOTSUP) and are kept: a second listing reads nothing */
    assert(list("conflict.zip", "", 0, &r, &st) == -EPERM && !st.cached);
    assert(list("conflict.zip", "", 0, &r, &st) == -EPERM && st.cached && !st.reads);
    assert(list("filedir.zip", "", 0, &r, &st) == -EPERM && list("unsafe.zip", "", 0, &r, &st) == -EPERM);
    /* fx-explorerperf round 6: an archive protected with the traditional PKWARE encryption is listed (Windows XP shows
     * its files and asks for the password when one is opened or extracted); an unknown method is still refused */
    assert(!list("encrypted.zip", "", 0, &r, &st) && r.count == 1 && has(&r, "secret", 0));
    assert(list("method.zip", "", 0, &r, &st) == -ENOTSUP);
    assert(list("truncated.zip", "", 0, &r, &st) == -EILSEQ);
    location(where, "conflict.zip", ""); assert(!files_zip_known(where));
    /* Zip64 end records and extra fields */
    assert(!list("zip64.zip", "", 0, &r, &st) && !st.cached && st.members == 12 && r.count == 3 && has(&r, "D0", 1));
    assert(!list("zip64.zip", "D1/S1/", FILES_ZIP_MEMORY, &r, &st) && r.count == 2 && has(&r, "F11.TXT", 0));
    /* many members in one folder */
    assert(!list("flat.zip", "", 0, &r, &st) && r.count == 4000 && st.members == 4000);
    /* a changed archive (another size and time) is parsed again; the memory-only answer is the kept one until then */
    char live[FM_PATH], src[FM_PATH]; snprintf(live, sizeof(live), "%s/live.zip", fixtures);
    snprintf(src, sizeof(src), "%s/nested.zip", fixtures); copy_file(src, live);
    assert(!list("live.zip", "A/", 0, &r, &st) && !st.cached && r.count == 2);
    snprintf(src, sizeof(src), "%s/nested2.zip", fixtures); copy_file(src, live);
    { struct timespec t[2] = {{1000000000, 0}, {1000000000, 0}}; assert(!utimensat(AT_FDCWD, live, t, 0)); }
    assert(!list("live.zip", "A/", FILES_ZIP_MEMORY, &r, &st) && r.count == 2);           /* stale while revalidating */
    assert(!list("live.zip", "A/", 0, &r, &st) && !st.cached && r.count == 3 && has(&r, "new.txt", 0));
    assert(!list("live.zip", "A/", FILES_ZIP_MEMORY, &r, &st) && r.count == 3);
    /* concurrent memory-only listings while the worker side revalidates and replaces the index */
    pthread_t t; assert(!pthread_create(&t, NULL, reader, NULL));
    for (unsigned i = 0; i < 40; i++) {
        snprintf(src, sizeof(src), "%s/%s", fixtures, i % 2 ? "nested.zip" : "nested2.zip"); copy_file(src, live);
        struct timespec tt[2] = {{1000000000 + (time_t)i * 7, 0}, {1000000000 + (time_t)i * 7, 0}}; assert(!utimensat(AT_FDCWD, live, tt, 0));
        assert(!list("live.zip", "A/", 0, &r, &st));
    }
    assert(!pthread_join(t, NULL));
    /* the cache keeps eight archives: the least recently used goes */
    for (unsigned i = 0; i < 9; i++) { char name[32]; snprintf(name, sizeof(name), "lru%u.zip", i); assert(!list(name, "", 0, &r, &st) && r.count == 1); }
    assert(list("lru0.zip", "", FILES_ZIP_MEMORY, &r, &st) == -EWOULDBLOCK);
    assert(!list("lru8.zip", "", FILES_ZIP_MEMORY, &r, &st));
    /* opening a member: its copy in <temp>/Temporary Directory N for <archive>/<path>, replaced when opened again */
    char out[FM_PATH] = "", member[FM_PATH], expect[FM_PATH];
    snprintf(member, sizeof(member), "zip:%s/nested.zip|A/B/c.txt", fixtures);
    assert(!files_zip_open_member(fm_native_vfs(), member, scratch, out));
    snprintf(expect, sizeof(expect), "%s/Temporary Directory 1 for nested.zip/A/B/c.txt", scratch);
    assert(!strcmp(out, expect) && file_is(out, "deep c\n"));
    { struct stat s; assert(!stat(out, &s) && s.st_mtime == 1103980454); }   /* the member's date (UTC extra field) */
    assert(read_only(out));   /* round 2 (lead decision 2): an opened member's copy is read-only, as XP's */
    assert(!chmod(out, 0644));   /* the user made it writable and edited it */
    FILE *f = fopen(out, "w"); assert(f); fputs("edited", f); fclose(f);
    assert(!files_zip_open_member(fm_native_vfs(), member, scratch, out) && !strcmp(out, expect) && file_is(out, "deep c\n") && read_only(out));
    {   /* a read-only copy on a volume that refuses to delete it: its attribute is cleared, then it is replaced in place */
        struct fm_vfs fat = *fm_native_vfs(); fat.unlink = fat_unlink;
        assert(!files_zip_open_member(&fat, member, scratch, out) && !strcmp(out, expect) && file_is(out, "deep c\n") && read_only(out));
    }
    /* a copy still in use (EACCES) moves the open to Temporary Directory 2 */
    struct fm_vfs busy = *fm_native_vfs(); busy.open = busy_open; busy.unlink = busy_unlink; refuse_first = 1;
    assert(!files_zip_open_member(&busy, member, scratch, out));
    snprintf(expect, sizeof(expect), "%s/Temporary Directory 2 for nested.zip/A/B/c.txt", scratch);
    assert(!strcmp(out, expect) && file_is(out, "deep c\n")); refuse_first = 0;
    snprintf(member, sizeof(member), "zip:%s/nested.zip|A/B", fixtures); assert(files_zip_open_member(fm_native_vfs(), member, scratch, out) == -EISDIR);
    snprintf(member, sizeof(member), "zip:%s/nested.zip|A/nothing.txt", fixtures); assert(files_zip_open_member(fm_native_vfs(), member, scratch, out) == -ENOENT);
    snprintf(member, sizeof(member), "zip:%s/nested.zip|../escape", fixtures); assert(files_zip_open_member(fm_native_vfs(), member, scratch, out) == -EPERM);
    snprintf(member, sizeof(member), "zip:%s/encrypted.zip|secret", fixtures); assert(files_zip_open_member(fm_native_vfs(), member, scratch, out) == -EACCES);
    snprintf(member, sizeof(member), "zip:%s/zip64.zip|D1/S1/F11.TXT", fixtures);
    assert(!files_zip_open_member(fm_native_vfs(), member, scratch, out) && file_is(out, "zip64 F11\n"));
    snprintf(member, sizeof(member), "zip:%s/flat.zip|FILE3999.TXT", fixtures);
    assert(!files_zip_open_member(fm_native_vfs(), member, scratch, out) && file_is(out, "flat 3999\n"));
    {   /* round 2 (lead decision 3): copy and drag out of a compressed folder, files_zip_stage */
        struct fm_vfs fat = *fm_native_vfs(); fat.unlink = fat_unlink;
        char where[FM_PATH], **paths = NULL, *types = NULL, path[FM_PATH + 64];
        location(where, "nested.zip", "A/");
        char *both[] = {"B", "d.txt"};
        /* the read-only copy opened above (Temporary Directory 1 .../A/B/c.txt) is replaced by a writable one */
        assert(!files_zip_stage(&fat, where, both, 2, scratch, NULL, &paths, &types));
        snprintf(expect, sizeof(expect), "%s/Temporary Directory 1 for nested.zip/A/B", scratch);
        assert(!strcmp(paths[0], expect) && types[0] == 'D' && types[1] == 'F');
        snprintf(path, sizeof(path), "%s/c.txt", paths[0]); assert(file_is(path, "deep c\n") && writable(path));
        { struct stat s; assert(!stat(path, &s) && s.st_mtime == 1103980454); }
        assert(file_is(paths[1], "d") && writable(paths[1]));
        for (unsigned i = 0; i < 2; i++) free(paths[i]);
        free(paths); free(types);
        /* the root: an implied folder (no entry of its own) and a deflated member */
        location(where, "nested.zip", "");
        char *root[] = {"E", "g.txt", "H"};
        assert(!files_zip_stage(&fat, where, root, 3, scratch, NULL, &paths, &types));
        snprintf(path, sizeof(path), "%s/f.txt", paths[0]); assert(types[0] == 'D' && file_is(path, "implied folder"));
        { char g[201]; memset(g, 'g', 200); g[200] = 0; assert(types[1] == 'F' && file_is(paths[1], g)); }
        { struct stat s; assert(types[2] == 'D' && !stat(paths[2], &s) && S_ISDIR(s.st_mode)); }   /* an empty folder */
        for (unsigned i = 0; i < 3; i++) free(paths[i]);
        free(paths); free(types);
        /* staged again: the same Temp folder, the copies replaced */
        assert(!files_zip_stage(&fat, where, root, 1, scratch, NULL, &paths, &types) && strstr(paths[0], "/Temporary Directory 1 for nested.zip/E"));
        free(paths[0]); free(paths); free(types);
        /* Zip64: a whole folder */
        location(where, "zip64.zip", "D1/");
        char *s1[] = {"S1"};
        assert(!files_zip_stage(&fat, where, s1, 1, scratch, NULL, &paths, &types));
        snprintf(path, sizeof(path), "%s/F11.TXT", paths[0]); assert(types[0] == 'D' && file_is(path, "zip64 F11\n"));
        free(paths[0]); free(paths); free(types);
        /* refusals: an item the folder does not have, a name that is not one item, an encrypted member */
        location(where, "nested.zip", "A/");
        char *missing[] = {"nothing.txt"}, *slash[] = {"B/c.txt"}, *dots[] = {".."};
        assert(files_zip_stage(&fat, where, missing, 1, scratch, NULL, &paths, &types) == -ENOENT && !paths && !types);
        assert(files_zip_stage(&fat, where, slash, 1, scratch, NULL, &paths, &types) == -EINVAL);
        assert(files_zip_stage(&fat, where, dots, 1, scratch, NULL, &paths, &types) == -EINVAL);
        location(where, "encrypted.zip", "");
        char *secret[] = {"secret"};
        assert(files_zip_stage(&fat, where, secret, 1, scratch, NULL, &paths, &types) == -EACCES && !paths);
        /* round 3: the copy dialog's totals (the whole selection's files and bytes), each member's size, and a cancel
         * while the third member is being written that removes only what that copy created (the unfinished file too) */
        location(where, "zip64.zip", "D2/");
        char *s2[] = {"S0", "S1"};
        struct stage_watch w = {0}; const struct files_zip_progress watch = {&w, watch_update, watch_cancelled, watch_member, NULL, NULL};
        assert(!files_zip_stage(&fat, where, s2, 2, scratch, &watch, &paths, &types));
        if (!(w.total_files == 4 && w.files == 4 && w.members == 4 && w.bytes == w.total_bytes && w.total_bytes == w.member_bytes && w.total_bytes == 40))
            printf("stage totals files=%u/%u members=%u bytes=%llu/%llu member_bytes=%llu\n", w.files, w.total_files, w.members,
                   (unsigned long long)w.bytes, (unsigned long long)w.total_bytes, (unsigned long long)w.member_bytes);
        assert(w.total_files == 4 && w.files == 4 && w.members == 4 && w.bytes == w.total_bytes && w.total_bytes == w.member_bytes && w.total_bytes == 40);   /* "zip64 Fbc\n" x 4 */
        for (unsigned i = 0; i < 2; i++) free(paths[i]);
        free(paths); free(types);
        snprintf(path, sizeof(path), "%s/Temporary Directory 1 for zip64.zip/D2/keep.txt", scratch);
        { FILE *f = fopen(path, "w"); assert(f); fputs("kept", f); assert(!fclose(f)); }   /* beside the copies: not this copy's */
        w = (struct stage_watch){.cancel_after = 2};
        assert(files_zip_stage(&fat, where, s2, 2, scratch, &watch, &paths, &types) == -ECANCELED && !paths && !types);
        assert(w.members == 3 && w.files == 2);   /* the third member was opened, then the cancel */
        struct stat gone;
        snprintf(path, sizeof(path), "%s/Temporary Directory 1 for zip64.zip/D2/S0", scratch); assert(stat(path, &gone) && errno == ENOENT);
        snprintf(path, sizeof(path), "%s/Temporary Directory 1 for zip64.zip/D2/S1", scratch); assert(stat(path, &gone) && errno == ENOENT);
        snprintf(path, sizeof(path), "%s/Temporary Directory 1 for zip64.zip/D2/keep.txt", scratch); assert(file_is(path, "kept"));
    }
    files_zip_cache_clear();
    assert(list("nested.zip", "", FILES_ZIP_MEMORY, &r, &st) == -EWOULDBLOCK);
    {
        struct fm_model *m = calloc(1, sizeof(*m)); assert(m);
        fm_init(m, fm_native_vfs()); m->namespaces[0] = (struct fm_namespace){NULL, dup_claims, dup_list, NULL}; m->namespace_count = 1;
        assert(!fm_navigate(m, "zip:/dup|"));
        assert(m->count == 43 && m->shell_count == 43);   /* 40 + CAFÉ/café/Café + À la carte/à LA CARTE + a/b, A/B */
        fm_destroy(m); free(m);
    }
    puts("PASS zip index: tree, any-case lookup, memory-only answers, rebuild on change, kept refusals, Zip64, 4,000 members, LRU, concurrent readers, member open (read-only), copy out (files_zip_stage, round 3 totals and cancel)");
    return 0;
}
