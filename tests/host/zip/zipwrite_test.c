/* SPDX-License-Identifier: MIT
 * fx-explorerperf round 5: writing compressed (zipped) folders (apps/files/zip_write.inc). Real archives written by
 * test_zipwrite.py, the production reader and writer, the native VFS over a scratch folder; ASan/UBSan/LSan.
 * Every archive this program leaves in <out> is then read by Python's zipfile (an independent reader) with the
 * expectations test_zipwrite.py states for it.
 *   zipwrite_test <fixtures> <scratch> <out> */
#include "../../../apps/files/zip.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *fixtures, *scratch, *out;
static unsigned failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

struct rows { unsigned count; char names[128][128]; unsigned folder[128]; };
static int collect(void *ctx, const struct fm_shell_item *item)
{
    struct rows *r = ctx;
    if (r->count < 128) { snprintf(r->names[r->count], sizeof(r->names[0]), "%s", item->name); r->folder[r->count] = item->folder; }
    r->count++; return 0;
}
static int list(const char *archive, const char *prefix, struct rows *r)
{
    char where[FM_PATH]; int n = snprintf(where, sizeof(where), "zip:%s|%s", archive, prefix); assert(n > 0 && n < FM_PATH);
    memset(r, 0, sizeof(*r)); return files_zip_list(where, collect, r);
}
static int has(const struct rows *r, const char *name, unsigned folder)
{ for (unsigned i = 0; i < r->count && i < 128; i++) if (!strcmp(r->names[i], name)) return r->folder[i] == folder; return 0; }
static void copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb"), *b = fopen(to, "wb"); assert(a && b);
    char buf[65536]; size_t n; while ((n = fread(buf, 1, sizeof(buf), a))) assert(fwrite(buf, 1, n, b) == n);
    fclose(a); assert(!fclose(b));
}
static int same_file(const char *x, const char *y)
{
    FILE *a = fopen(x, "rb"), *b = fopen(y, "rb"); if (!a || !b) { if (a) fclose(a); if (b) fclose(b); return 0; }
    int same = 1; char p[4096], q[4096];
    for (;;) { size_t n = fread(p, 1, sizeof(p), a), m = fread(q, 1, sizeof(q), b); if (n != m || memcmp(p, q, n)) { same = 0; break; } if (!n) break; }
    fclose(a); fclose(b); return same;
}
static void write_file(const char *path, const char *text) { FILE *f = fopen(path, "wb"); assert(f); fputs(text, f); assert(!fclose(f)); }
static void path_of(char *buf, const char *folder, const char *name) { int n = snprintf(buf, FM_PATH, "%s/%s", folder, name); assert(n > 0 && n < FM_PATH); }
/* The archive of a case: a copy of a fixture in <out>, so Python reads what the writer left. */
static void start(char *archive, const char *fixture, const char *name)
{
    char from[FM_PATH]; path_of(from, fixtures, fixture); path_of(archive, out, name); copy_file(from, archive);
    files_zip_cache_clear();
}
/* No temporary file is left in a folder. */
static int no_temp(const char *folder)
{
    DIR *d = opendir(folder); assert(d); int clean = 1;
    for (struct dirent *e; (e = readdir(d));) if (!strncmp(e->d_name, "~ZW", 3)) clean = 0;
    closedir(d); return clean;
}
struct watch { unsigned files, total_files, members, cancel_after; uint64_t bytes, total, chunks; int monotone; };
static void w_update(void *ctx, unsigned files, unsigned total_files, uint64_t bytes, uint64_t total, const char *name)
{
    struct watch *w = ctx; (void)name;
    if (bytes < w->bytes || files < w->files || (total && bytes > total)) w->monotone = 0;
    w->files = files; w->total_files = total_files; w->bytes = bytes; w->total = total; w->chunks++;
}
static int w_cancelled(void *ctx) { struct watch *w = ctx; return w->cancel_after && w->chunks >= w->cancel_after; }
static void w_member(void *ctx, const char *name, uint64_t size) { struct watch *w = ctx; (void)name; (void)size; w->members++; }
static int update(const char *archive, struct files_zip_edit *e, struct watch *w)
{
    const struct files_zip_progress p = {w, w_update, w_cancelled, w_member};
    if (w) w->monotone = 1;
    return files_zip_update(fm_native_vfs(), archive, e, w ? &p : NULL);
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    fixtures = argv[1]; scratch = argv[2]; out = argv[3];
    char archive[FM_PATH], other[FM_PATH], src[FM_PATH], path[FM_PATH]; struct rows r; int e;

    /* ---- removing (Delete, a move out) ---- */
    { start(archive, "nested.zip", "del_file.zip"); char *rm[] = {"A/d.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1}; struct watch w = {0};
      e = update(archive, &ed, &w);
      CHECK(!e && ed.written && ed.removed == 1 && !ed.added, "delete a file: %d written=%d removed=%u", e, ed.written, ed.removed);
      CHECK(!list(archive, "A/", &r) && r.count == 1 && has(&r, "B", 1), "A/ keeps B only (%u rows)", r.count);
      CHECK(w.monotone && w.files == w.total_files && w.bytes == w.total && w.members == w.total_files, "progress: files %u/%u bytes %llu/%llu members %u",
            w.files, w.total_files, (unsigned long long)w.bytes, (unsigned long long)w.total, w.members);
      CHECK(no_temp(out), "no temporary file left"); }
    { start(archive, "nested.zip", "del_implied.zip"); char *rm[] = {"E/f.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && has(&r, "E", 1), "a folder emptied by a delete stays (%d)", e);
      CHECK(!list(archive, "E/", &r) && r.count == 0, "E/ is empty (%u)", r.count); }
    { start(archive, "nested.zip", "del_folder.zip"); char *rm[] = {"A", "g.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 2};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.removed == 5 && !list(archive, "", &r) && !has(&r, "A", 1) && !has(&r, "g.txt", 0) && has(&r, "E", 1) && has(&r, "H", 1),
            "delete a folder with its members and a file: %d removed=%u", e, ed.removed); }
    { start(archive, "nested.zip", "del_missing.zip"); char *rm[] = {"nothing.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip");
      e = update(archive, &ed, NULL);
      CHECK(e == -ENOENT && !ed.written && same_file(archive, before), "a missing member: -ENOENT, archive unchanged (%d)", e); }

    /* ---- renaming ---- */
    { start(archive, "nested.zip", "ren_file.zip"); struct files_zip_edit ed = {.rename_from = "g.txt", .rename_to = "Renamed.txt"};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && !list(archive, "", &r) && has(&r, "Renamed.txt", 0) && !has(&r, "g.txt", 0), "rename a file (%d)", e); }
    { start(archive, "nested.zip", "ren_folder.zip"); struct files_zip_edit ed = {.rename_from = "A", .rename_to = "Alpha"};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "Alpha/B/", &r) && has(&r, "c.txt", 0), "rename a folder: its members follow (%d)", e);
      CHECK(!list(archive, "", &r) && !has(&r, "A", 1), "A is gone"); }
    { start(archive, "nested.zip", "ren_implied.zip"); struct files_zip_edit ed = {.rename_from = "E", .rename_to = "Echo"};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "Echo/", &r) && has(&r, "f.txt", 0), "rename a folder implied by its members (%d)", e); }
    { start(archive, "nested.zip", "ren_conflict.zip"); struct files_zip_edit ed = {.rename_from = "g.txt", .rename_to = "h"};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip");
      e = update(archive, &ed, NULL);
      CHECK(e == -EEXIST && !strcmp(ed.conflict, "h") && same_file(archive, before) && no_temp(out), "rename onto an existing name (any case): -EEXIST (%d '%s')", e, ed.conflict); }
    { start(archive, "nested.zip", "ren_case.zip"); struct files_zip_edit ed = {.rename_from = "g.txt", .rename_to = "G.TXT"};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && !list(archive, "", &r) && has(&r, "G.TXT", 0), "a case-only rename (%d)", e); }
    { start(archive, "nested.zip", "ren_same.zip"); struct files_zip_edit ed = {.rename_from = "g.txt", .rename_to = "g.txt"};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip");
      e = update(archive, &ed, NULL);
      CHECK(!e && !ed.written && same_file(archive, before), "an unchanged name writes nothing (%d)", e); }
    { start(archive, "nested.zip", "ren_bad.zip"); struct files_zip_edit ed = {.rename_from = "g.txt", .rename_to = "a/b"};
      CHECK(update(archive, &ed, NULL) == -EINVAL, "a name with a separator is refused");
      struct files_zip_edit ed2 = {.rename_from = "g.txt", .rename_to = "CON"};
      CHECK(update(archive, &ed2, NULL) == -EINVAL, "a device name is refused"); }
    { start(archive, "unicode.zip", "ren_unicode.zip"); struct files_zip_edit ed = {.rename_from = "old name.txt", .rename_to = "nuovo è.txt"};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && has(&r, "nuovo è.txt", 0), "rename to a UTF-8 name (%d)", e); }
    { start(archive, "descriptor.zip", "descriptor.zip"); struct files_zip_edit ed = {.rename_from = "streamed.txt", .rename_to = "kept.txt"};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && has(&r, "kept.txt", 0) && has(&r, "plain.txt", 0), "an archive with data descriptors (%d)", e); }

    /* ---- New Folder ---- */
    { start(archive, "nested.zip", "mkdir.zip"); struct files_zip_edit ed = {.folder = "A/", .mkdir = "New Folder"};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.added == 1 && !list(archive, "A/", &r) && has(&r, "New Folder", 1), "a new folder inside A (%d)", e);
      struct files_zip_edit again = {.folder = "A/", .mkdir = "new folder"};
      CHECK(update(archive, &again, NULL) == -EEXIST && !strcmp(again.conflict, "new folder"), "the same name again: -EEXIST");
      struct files_zip_edit nowhere = {.folder = "Nope/", .mkdir = "X"};
      CHECK(update(archive, &nowhere, NULL) == -ENOENT, "into a folder that does not exist: -ENOENT"); }

    /* ---- adding from disk (Paste, a drop, Send To) ---- */
    path_of(src, scratch, "src"); mkdir(src, 0755);
    path_of(path, src, "notes.txt"); write_file(path, "notes from disk\n");
    path_of(path, src, "empty.txt"); write_file(path, "");
    path_of(path, src, "Tree"); mkdir(path, 0755);
    path_of(path, src, "Tree/inner.txt"); write_file(path, "inner\n");
    path_of(path, src, "Tree/Deep"); mkdir(path, 0755);
    path_of(path, src, "Tree/Deep/leaf.bin");
    { FILE *f = fopen(path, "wb"); assert(f); unsigned x = 12345; for (unsigned i = 0; i < 300000; i++) { x = x * 1103515245u + 12345u; fputc((int)(x >> 16) & 0xff, f); } assert(!fclose(f)); }
    path_of(path, src, "Tree/Empty"); mkdir(path, 0755);
    path_of(path, src, "Caffè.txt"); write_file(path, "utf-8\n");
    { struct timespec t[2] = {{1103980454, 0}, {1103980454, 0}}; path_of(path, src, "notes.txt"); utimensat(AT_FDCWD, path, t, 0); }
    char notes[FM_PATH], empty[FM_PATH], tree[FM_PATH], caffe[FM_PATH];
    path_of(notes, src, "notes.txt"); path_of(empty, src, "empty.txt"); path_of(tree, src, "Tree"); path_of(caffe, src, "Caffè.txt");
    { start(archive, "nested.zip", "add_root.zip"); char *add[] = {notes, empty, tree, caffe}; struct files_zip_edit ed = {.add = add, .add_count = 4}; struct watch w = {0};
      e = update(archive, &ed, &w);
      CHECK(!e && ed.added == 8, "add files and a tree to the root: %d added=%u", e, ed.added);
      CHECK(!list(archive, "", &r) && has(&r, "notes.txt", 0) && has(&r, "Tree", 1) && has(&r, "Caffè.txt", 0) && has(&r, "empty.txt", 0), "root rows");
      CHECK(!list(archive, "Tree/", &r) && has(&r, "Deep", 1) && has(&r, "Empty", 1) && has(&r, "inner.txt", 0), "Tree/ rows");
      CHECK(w.monotone && w.bytes == w.total && w.total >= 300000, "progress counts the added bytes (%llu/%llu)", (unsigned long long)w.bytes, (unsigned long long)w.total);
      struct stat st; CHECK(!stat(notes, &st) && !stat(tree, &st), "a copy leaves the sources"); }
    { start(archive, "nested.zip", "add_sub.zip"); char *add[] = {notes}; struct files_zip_edit ed = {.folder = "A/B/", .add = add, .add_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "A/B/", &r) && has(&r, "notes.txt", 0) && has(&r, "c.txt", 0), "add into a folder of the archive (%d)", e); }
    { start(archive, "nested.zip", "add_replace.zip"); path_of(path, scratch, "g.txt"); write_file(path, "replacement g\n");
      char *add[] = {path}; struct files_zip_edit ed = {.add = add, .add_count = 1};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip");
      e = update(archive, &ed, NULL);
      CHECK(e == -EEXIST && !strcmp(ed.conflict, "g.txt") && same_file(archive, before), "an existing file: -EEXIST and nothing written (%d)", e);
      ed.flags = FILES_ZIP_REPLACE; e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && ed.added == 1 && !ed.removed, "Yes: the file is replaced (%d)", e); }
    { start(archive, "nested.zip", "add_merge.zip"); char merge[FM_PATH]; path_of(merge, scratch, "merge"); mkdir(merge, 0755);
      path_of(path, merge, "A"); mkdir(path, 0755); path_of(path, merge, "A/fresh.txt"); write_file(path, "fresh\n");
      path_of(path, merge, "A/B"); mkdir(path, 0755); path_of(path, merge, "A/B/also.txt"); write_file(path, "also\n");
      path_of(path, merge, "A"); char *add[] = {path}; struct files_zip_edit ed = {.add = add, .add_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.added == 2 && !list(archive, "A/B/", &r) && has(&r, "also.txt", 0) && has(&r, "c.txt", 0), "a folder merges with the existing one (%d added=%u)", e, ed.added); }
    { start(archive, "nested.zip", "add_clash.zip"); char clash[FM_PATH]; path_of(clash, scratch, "clash"); mkdir(clash, 0755);
      path_of(path, clash, "H"); write_file(path, "a file named like a folder\n");
      char *add[] = {path}; struct files_zip_edit ed = {.add = add, .add_count = 1, .flags = FILES_ZIP_REPLACE};
      CHECK(update(archive, &ed, NULL) == -EISDIR, "a file over a folder: -EISDIR");
      path_of(path, clash, "g.txt"); mkdir(path, 0755); char *add2[] = {path}; struct files_zip_edit ed2 = {.add = add2, .add_count = 1, .flags = FILES_ZIP_REPLACE};
      CHECK(update(archive, &ed2, NULL) == -ENOTDIR, "a folder over a file: -ENOTDIR");
      char *self[] = {archive}; struct files_zip_edit ed3 = {.add = self, .add_count = 1};
      CHECK(update(archive, &ed3, NULL) == -EINVAL && no_temp(out), "the archive into itself is refused"); }
    { start(archive, "nested.zip", "add_move.zip"); char moved[FM_PATH]; path_of(moved, scratch, "moved"); mkdir(moved, 0755);
      path_of(path, moved, "Moving"); mkdir(path, 0755); path_of(other, moved, "Moving/one.txt"); write_file(other, "one\n");
      char *add[] = {path}; struct files_zip_edit ed = {.add = add, .add_count = 1, .flags = FILES_ZIP_MOVE};
      e = update(archive, &ed, NULL); struct stat st;
      CHECK(!e && !ed.move_error && stat(path, &st) && !list(archive, "Moving/", &r) && has(&r, "one.txt", 0), "a move in removes the source (%d)", e); }

    /* ---- Send To > Compressed (zipped) Folder: a new archive ---- */
    { path_of(archive, out, "created.zip"); unlink(archive); char *add[] = {notes, tree}; struct files_zip_edit ed = {.add = add, .add_count = 2, .flags = FILES_ZIP_CREATE};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && !list(archive, "", &r) && r.count == 2 && has(&r, "notes.txt", 0) && has(&r, "Tree", 1), "a new archive (%d, %u rows)", e, r.count);
      struct files_zip_edit again = {.add = add, .add_count = 1, .flags = FILES_ZIP_CREATE};
      CHECK(update(archive, &again, NULL) == -EEXIST, "an existing name is not overwritten"); }
    { path_of(archive, out, "empty_new.zip"); path_of(other, fixtures, "empty.zip"); copy_file(other, archive); files_zip_cache_clear();
      char *add[] = {notes}; struct files_zip_edit ed = {.add = add, .add_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && r.count == 1, "New > Compressed (zipped) Folder's empty archive takes files (%d)", e); }

    /* ---- the original stays when the new archive cannot be finished ---- */
    { start(archive, "flat.zip", "cancel.zip"); char *rm[] = {"FILE0000.TXT"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      struct watch w = {.cancel_after = 50}; char before[FM_PATH]; path_of(before, fixtures, "flat.zip");
      e = update(archive, &ed, &w);
      CHECK(e == -ECANCELED && !ed.written && same_file(archive, before) && no_temp(out), "Cancel: the archive is as it was (%d)", e); }
    { start(archive, "big.zip", "full.zip"); char *rm[] = {"small.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      char before[FM_PATH]; path_of(before, fixtures, "big.zip");
      signal(SIGXFSZ, SIG_IGN); struct rlimit was, cap = {256 * 1024, 256 * 1024}; getrlimit(RLIMIT_FSIZE, &was);
      cap.rlim_max = was.rlim_max; setrlimit(RLIMIT_FSIZE, &cap);
      e = update(archive, &ed, NULL);
      setrlimit(RLIMIT_FSIZE, &was);
      CHECK(e == -EFBIG && same_file(archive, before) && no_temp(out), "a full disk: the write fails and the archive is as it was (%d)", e); }
    { char ro[FM_PATH]; path_of(ro, scratch, "readonly"); mkdir(ro, 0755); path_of(archive, ro, "locked.zip"); path_of(other, fixtures, "nested.zip"); copy_file(other, archive);
      chmod(ro, 0555); files_zip_cache_clear();
      char *rm[] = {"g.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL); chmod(ro, 0755);
      CHECK((e == -EACCES || e == -EPERM || geteuid() == 0) && same_file(archive, other), "a folder that takes no new file: the archive is as it was (%d)", e); }

    /* ---- archives of every shape ---- */
    { start(archive, "zip64.zip", "zip64.zip"); char *rm[] = {"D0/S0/F00.TXT"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "D0/S0/", &r) && r.count == 1 && has(&r, "F01.TXT", 0), "a Zip64 archive (%d)", e); }
    { start(archive, "comment.zip", "comment.zip"); char *rm[] = {"drop.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL); CHECK(!e, "an archive with comments (%d)", e); }
    { start(archive, "many.zip", "many.zip"); char *rm[] = {"M00000.TXT"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      clock_t t0 = clock(); e = update(archive, &ed, NULL);
      CHECK(!e && ed.removed == 1, "70,000 members: Zip64 end records (%d)", e);
      printf("INFO many.zip delete one of 70000 members: %.0f ms CPU\n", (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC); }
    { start(archive, "flat.zip", "flat.zip"); char *rm[] = {"FILE2000.TXT"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      clock_t t0 = clock(); e = update(archive, &ed, NULL);
      CHECK(!e, "4,000 members (%d)", e);
      printf("INFO flat.zip delete one of 4000 members: %.0f ms CPU\n", (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC); }
    { start(archive, "stub.zip", "stub.zip"); char *rm[] = {"inner.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL); CHECK(e == -ENOTSUP || e == -EILSEQ, "an archive behind a stub is not rewritten (%d)", e); }
    { start(archive, "encrypted.zip", "encrypted.zip"); char *rm[] = {"secret"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL); CHECK(e == -EACCES, "an encrypted archive is refused as the reader refuses it (%d)", e); }
    /* the kept index follows the new archive */
    { start(archive, "nested.zip", "index.zip"); CHECK(!list(archive, "", &r), "listed"); char where[FM_PATH]; snprintf(where, sizeof(where), "zip:%s|", archive);
      CHECK(files_zip_known(where), "the index is kept");
      struct files_zip_edit ed = {.mkdir = "Fresh"}; e = update(archive, &ed, NULL);
      CHECK(!e && !files_zip_known(where), "an update drops the kept index (%d)", e);
      CHECK(!list(archive, "", &r) && has(&r, "Fresh", 1), "the next listing reads the new archive"); }

    files_zip_cache_clear();
    if (failures) { printf("FAIL zip write (%u failures)\n", failures); return 1; }
    printf("PASS zip write\n"); return 0;
}
