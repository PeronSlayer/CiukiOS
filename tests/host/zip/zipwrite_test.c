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
    const struct files_zip_progress p = {w, w_update, w_cancelled, w_member, NULL, NULL};
    if (w) w->monotone = 1;
    return files_zip_update(fm_native_vfs(), archive, e, w ? &p : NULL);
}
/* round 6: Explorer's replace question, answered from a script (one answer per question; the questions are kept) */
struct script { const int *answers; unsigned count, asked; char names[8][64]; int folder[8]; uint64_t existing[8], incoming[8]; };
static int s_replace(void *ctx, const char *name, int folder, const struct fm_meta *existing, const struct fm_meta *incoming)
{
    struct script *s = ctx; unsigned i = s->asked++;
    if (i < 8) { snprintf(s->names[i], sizeof(s->names[i]), "%s", name); s->folder[i] = folder; s->existing[i] = existing->size; s->incoming[i] = incoming->size; }
    return i < s->count ? s->answers[i] : FM_CANCEL;
}
static int update_asking(const char *archive, struct files_zip_edit *e, struct script *s)
{
    const struct files_zip_progress p = {s, NULL, NULL, NULL, s_replace, NULL};
    return files_zip_update(fm_native_vfs(), archive, e, &p);
}
/* The first n bytes of x and y are equal (an append leaves the old archive as it was). */
static int same_prefix(const char *x, const char *y, long n)
{
    FILE *a = fopen(x, "rb"), *b = fopen(y, "rb"); int same = a && b;
    for (long i = 0; same && i < n; i++) { int p = fgetc(a), q = fgetc(b); if (p != q || p == EOF) same = 0; }
    if (a) fclose(a);
    if (b) fclose(b);
    return same;
}
static long file_size(const char *path) { struct stat st; return stat(path, &st) ? -1 : (long)st.st_size; }
/* One member of an archive extracted through the window's path (files_zip_open_member) and compared with text. */
static int member_is(const char *archive, const char *member, const char *text)
{
    char location[FM_PATH], got[FM_PATH], temp[FM_PATH];
    int n = snprintf(location, sizeof(location), "zip:%s|%s", archive, member); assert(n > 0 && n < FM_PATH);
    path_of(temp, scratch, "temp"); mkdir(temp, 0755);
    int e = files_zip_open_member(fm_native_vfs(), location, temp, got);
    if (e) return e;
    FILE *f = fopen(got, "rb"); if (!f) return -EIO;
    char buf[256]; size_t r = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[r] = 0;
    chmod(got, 0644); unlink(got);
    return strcmp(buf, text) ? -EILSEQ : 0;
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
      e = update(archive, &ed, NULL); CHECK(!e && ed.written && ed.removed == 1, "round 6: a protected member is removed without its password (%d)", e); }
    /* the kept index follows the new archive */
    { start(archive, "nested.zip", "index.zip"); CHECK(!list(archive, "", &r), "listed"); char where[FM_PATH]; snprintf(where, sizeof(where), "zip:%s|", archive);
      CHECK(files_zip_known(where), "the index is kept");
      struct files_zip_edit ed = {.mkdir = "Fresh"}; e = update(archive, &ed, NULL);
      CHECK(!e && !files_zip_known(where), "an update drops the kept index (%d)", e);
      CHECK(!list(archive, "", &r) && has(&r, "Fresh", 1), "the next listing reads the new archive"); }

    /* ---- round 6 (lead decision 4): names in the system's OEM code page, UTF-8 with bit 11 only when they are not there ---- */
    files_zip_codepage(437);
    { start(archive, "oem.zip", "oem_read.zip");
      CHECK(!list(archive, "", &r) && has(&r, "Caffè.txt", 0) && has(&r, "Città", 1) && has(&r, "日本.txt", 0), "OEM code page names (no bit 11) and a UTF-8 one (bit 11) are both read (%u rows)", r.count);
      CHECK(!list(archive, "Città/", &r) && has(&r, "più.txt", 0), "a folder with an OEM name");
      CHECK(member_is(archive, "Città/più.txt", "oem member") == 0, "an OEM-named member opens");
      struct files_zip_edit ed = {.rename_from = "Caffè.txt", .rename_to = "Tè.txt"};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && has(&r, "Tè.txt", 0) && has(&r, "日本.txt", 0), "a rename in an OEM archive (%d)", e); }
    path_of(path, src, "Più è.txt"); write_file(path, "cp437 name\n");
    char euro[FM_PATH]; path_of(euro, src, "Prezzo €.txt"); write_file(euro, "utf-8 name\n");
    char oem_name[FM_PATH]; snprintf(oem_name, sizeof(oem_name), "%s", path);
    { start(archive, "nested.zip", "names437.zip"); char *add[] = {oem_name, euro}; struct files_zip_edit ed = {.add = add, .add_count = 2};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.added == 2 && !list(archive, "", &r) && has(&r, "Più è.txt", 0) && has(&r, "Prezzo €.txt", 0), "added names read back (%d)", e); }
    path_of(path, src, "Søren.txt"); write_file(path, "cp850 name\n");
    { files_zip_codepage(850); start(archive, "nested.zip", "names850.zip"); char *add[] = {path}; struct files_zip_edit ed = {.add = add, .add_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && has(&r, "Søren.txt", 0), "an Italian system writes code page 850 (%d)", e);
      files_zip_codepage(437); }

    /* ---- round 6 (lead decision 5): Explorer's replace question per item: Yes, Yes to All, No, Cancel ---- */
    char clash_dir[FM_PATH]; path_of(clash_dir, scratch, "clash6"); mkdir(clash_dir, 0755);
    char g_new[FM_PATH], h_new[FM_PATH], a_new[FM_PATH]; path_of(g_new, clash_dir, "g.txt"); write_file(g_new, "new g\n");
    path_of(path, clash_dir, "A"); mkdir(path, 0755); snprintf(a_new, sizeof(a_new), "%s", path);
    path_of(h_new, clash_dir, "A/d.txt"); write_file(h_new, "new d\n");
    { start(archive, "nested.zip", "ask_no_yes.zip"); char *add[] = {g_new, a_new}; static const int answers[] = {FM_NO, FM_YES, FM_YES};
      struct script s = {answers, 3, 0, {{0}}, {0}, {0}, {0}}; struct files_zip_edit ed = {.add = add, .add_count = 2};
      e = update_asking(archive, &ed, &s);
      CHECK(!e && ed.written && ed.skipped == 1 && s.asked == 3 && !strcmp(s.names[0], "g.txt") && !s.folder[0] && s.existing[0] == 200 && s.incoming[0] == 6 &&
            !strcmp(s.names[1], "A") && s.folder[1] && !strcmp(s.names[2], "d.txt") && !s.folder[2],
            "No keeps g.txt; Confirm Folder Replace Yes merges A and asks for A/d.txt, Yes replaces it (%d skipped=%u asked=%u %s %s %s)", e, ed.skipped, s.asked, s.names[0], s.names[1], s.names[2]); }
    { start(archive, "nested.zip", "ask_all.zip"); char *add[] = {g_new, a_new}; static const int answers[] = {FM_YES_ALL};
      struct script s = {answers, 1, 0, {{0}}, {0}, {0}, {0}}; struct files_zip_edit ed = {.add = add, .add_count = 2};
      e = update_asking(archive, &ed, &s);
      CHECK(!e && ed.written && !ed.skipped && s.asked == 1, "Yes to All answers every later question (%d asked=%u)", e, s.asked); }
    { start(archive, "nested.zip", "ask_cancel.zip"); char *add[] = {notes, g_new}; static const int answers[] = {FM_CANCEL};
      struct script s = {answers, 1, 0, {{0}}, {0}, {0}, {0}}; struct files_zip_edit ed = {.add = add, .add_count = 2};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip");
      e = update_asking(archive, &ed, &s);
      CHECK(e == -ECANCELED && !ed.written && same_file(archive, before) && no_temp(out), "Cancel: nothing is written (%d)", e); }
    { start(archive, "nested.zip", "ask_folder_no.zip"); char *add[] = {a_new}; static const int answers[] = {FM_NO};
      struct script s = {answers, 1, 0, {{0}}, {0}, {0}, {0}}; struct files_zip_edit ed = {.add = add, .add_count = 1, .flags = FILES_ZIP_MOVE};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip"); struct stat st;
      e = update_asking(archive, &ed, &s);
      CHECK(!e && !ed.written && ed.skipped == 1 && same_file(archive, before) && !stat(h_new, &st), "No to Confirm Folder Replace: nothing moves in (%d)", e); }

    /* ---- round 6: a move (or a copy) between folders of the archive ---- */
    { start(archive, "nested.zip", "rel_file.zip"); char *rel[] = {"g.txt"}; struct files_zip_edit ed = {.folder = "A/", .relocate = rel, .relocate_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && !ed.appended && !list(archive, "A/", &r) && has(&r, "g.txt", 0) && !list(archive, "", &r) && !has(&r, "g.txt", 0), "a file moves into a folder (%d)", e); }
    { start(archive, "nested.zip", "rel_folder.zip"); char *rel[] = {"E"}; struct files_zip_edit ed = {.folder = "H/", .relocate = rel, .relocate_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "H/E/", &r) && has(&r, "f.txt", 0) && !list(archive, "", &r) && !has(&r, "E", 1), "a folder moves with its members (%d)", e); }
    { start(archive, "nested.zip", "rel_out.zip"); char *rel[] = {"E/f.txt", "A/B"}; struct files_zip_edit ed = {.folder = "", .relocate = rel, .relocate_count = 2};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "", &r) && has(&r, "f.txt", 0) && has(&r, "B", 1) && has(&r, "E", 1) && !list(archive, "E/", &r) && r.count == 0 &&
            !list(archive, "A/", &r) && !has(&r, "B", 1), "items move up to the root; the folder they left stays (%d)", e); }
    { start(archive, "nested.zip", "rel_copy.zip"); char *rel[] = {"A/B"}; struct files_zip_edit ed = {.folder = "H/", .relocate = rel, .relocate_count = 1, .flags = FILES_ZIP_COPY};
      e = update(archive, &ed, NULL);
      CHECK(!e && !list(archive, "H/B/", &r) && has(&r, "c.txt", 0) && !list(archive, "A/B/", &r) && has(&r, "c.txt", 0), "Ctrl: a copy inside the archive (%d)", e); }
    { start(archive, "nested.zip", "rel_self.zip"); char *rel[] = {"A"}; struct files_zip_edit ed = {.folder = "A/B/", .relocate = rel, .relocate_count = 1};
      char before[FM_PATH]; path_of(before, fixtures, "nested.zip");
      CHECK(update(archive, &ed, NULL) == -EINVAL && same_file(archive, before), "a folder into its own subfolder is refused"); }
    { start(archive, "nested.zip", "rel_clash.zip"); char *rel[] = {"A/d.txt"}; static const int answers[] = {FM_YES};
      char mk[FM_PATH]; path_of(mk, scratch, "d.txt"); write_file(mk, "root d\n"); char *add[] = {mk};
      struct files_zip_edit put = {.add = add, .add_count = 1}; CHECK(!update(archive, &put, NULL), "a root d.txt");
      struct script s = {answers, 1, 0, {{0}}, {0}, {0}, {0}}; struct files_zip_edit ed = {.folder = "", .relocate = rel, .relocate_count = 1};
      e = update_asking(archive, &ed, &s);
      CHECK(!e && s.asked == 1 && !strcmp(s.names[0], "d.txt") && !list(archive, "", &r) && has(&r, "d.txt", 0) && !list(archive, "A/", &r) && !has(&r, "d.txt", 0),
            "a clash inside the archive asks, Yes replaces (%d)", e); }

    /* ---- round 6: File > Add a Password / Remove Password (APPNOTE 6.1), Password Needed ---- */
    { start(archive, "nested.zip", "encrypt.zip"); struct files_zip_edit ed = {.password = "Ciuki", .flags = FILES_ZIP_ENCRYPT};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && files_zip_password(archive, NULL) == 1, "Add a Password protects every file and keeps the password (%d)", e);
      CHECK(!list(archive, "A/B/", &r) && has(&r, "c.txt", 0), "a protected archive is listed");
      CHECK(member_is(archive, "A/B/c.txt", "deep c\n") == 0, "a protected member opens with the kept password");
      files_zip_password(archive, "");
      CHECK(member_is(archive, "A/B/c.txt", "deep c\n") == -EACCES, "without the password: -EACCES (Password Needed)");
      files_zip_password(archive, "wrong");
      CHECK(member_is(archive, "A/B/c.txt", "deep c\n") == -EACCES, "a wrong password: -EACCES");
      files_zip_password(archive, "Ciuki");
      char dest[FM_PATH]; path_of(dest, scratch, "extracted6");
      CHECK(!files_zip_extract(fm_native_vfs(), archive, dest), "Extract All with the password");
      path_of(path, dest, "A/B/c.txt"); FILE *f = fopen(path, "rb"); char got[32] = ""; if (f) { size_t n = fread(got, 1, sizeof(got) - 1, f); got[n] = 0; fclose(f); }
      CHECK(!strcmp(got, "deep c\n"), "the extracted protected file");
      struct files_zip_edit again = {.password = "x", .flags = FILES_ZIP_ENCRYPT};
      CHECK(update(archive, &again, NULL) == -EEXIST, "a second Add a Password is refused while one is set"); }
    { path_of(archive, out, "decrypt_wrong.zip"); path_of(other, out, "encrypt.zip"); copy_file(other, archive); files_zip_cache_clear();
      struct files_zip_edit ed = {.password = "nope", .flags = FILES_ZIP_DECRYPT};
      e = update(archive, &ed, NULL);
      CHECK(e == -EACCES && !ed.written && same_file(archive, other) && no_temp(out), "Remove Password with a wrong password: the archive as it was (%d)", e);
      path_of(path, out, "decrypt.zip"); copy_file(other, path); files_zip_cache_clear();
      struct files_zip_edit ok = {.password = "Ciuki", .flags = FILES_ZIP_DECRYPT};
      e = update(path, &ok, NULL);
      char g200[201]; memset(g200, 'g', 200); g200[200] = 0;
      CHECK(!e && ok.written && files_zip_password(path, NULL) == 0 && member_is(path, "g.txt", g200) == 0, "Remove Password: the members open without one (%d)", e); }
    { start(archive, "protected.zip", "protected_delete.zip"); char *rm[] = {"plain.txt"}; struct files_zip_edit ed = {.remove = rm, .remove_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written, "an archive with protected members is rewritten without its password (%d)", e);
      path_of(other, out, "protected_decrypt.zip"); copy_file(archive, other); files_zip_cache_clear();
      struct files_zip_edit dec = {.password = "pw", .flags = FILES_ZIP_DECRYPT};
      e = update(other, &dec, NULL);
      CHECK(!e && dec.written, "Remove Password of members whose check byte is their time's (bit 3) (%d)", e); }

    /* ---- round 6: a small addition to a large archive is appended (the old bytes never change) ---- */
    { start(archive, "flat.zip", "append.zip"); long before = file_size(archive); char original[FM_PATH]; path_of(original, fixtures, "flat.zip");
      char *add[] = {notes}; struct files_zip_edit ed = {.add = add, .add_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && ed.appended && ed.writes == 1 && same_prefix(archive, original, before) && file_size(archive) > before,
            "an addition is appended in one write after the old archive (%d appended=%d writes=%u)", e, ed.appended, ed.writes);
      CHECK(!list(archive, "", &r) && r.count == 4001 && member_is(archive, "notes.txt", "notes from disk\n") == 0, "the appended archive lists 4,001 members (%u)", r.count);
      printf("INFO append to flat.zip (%ld bytes, 4000 members): reads=%u read_bytes=%llu writes=%u write_bytes=%llu\n", before, ed.reads,
             (unsigned long long)ed.read_bytes, ed.writes, (unsigned long long)ed.write_bytes);
      path_of(other, out, "append_rewrite.zip"); copy_file(original, other); files_zip_cache_clear();
      struct files_zip_edit full = {.add = add, .add_count = 1, .flags = FILES_ZIP_NO_APPEND};
      e = update(other, &full, NULL);
      CHECK(!e && full.written && !full.appended, "the whole rewrite, for comparison (%d)", e);
      printf("INFO rewrite of flat.zip for the same addition: reads=%u read_bytes=%llu writes=%u write_bytes=%llu\n", full.reads,
             (unsigned long long)full.read_bytes, full.writes, (unsigned long long)full.write_bytes); }
    { start(archive, "flat.zip", "append_cancel.zip"); char original[FM_PATH]; path_of(original, fixtures, "flat.zip");
      char *add[] = {notes}; struct files_zip_edit ed = {.add = add, .add_count = 1}; struct watch w = {.cancel_after = 1};
      e = update(archive, &ed, &w);
      CHECK(e == -ECANCELED && !ed.written && same_file(archive, original) && no_temp(out), "Cancel of an append: the archive as it was (%d)", e); }
    { start(archive, "nested.zip", "append_large.zip"); char big[FM_PATH]; path_of(big, scratch, "large.bin");
      FILE *f = fopen(big, "wb"); assert(f); unsigned x = 777; for (unsigned i = 0; i < (3u << 20); i++) { x = x * 1103515245u + 12345u; fputc((int)(x >> 16) & 0xff, f); } assert(!fclose(f));
      char *add[] = {big}; struct files_zip_edit ed = {.add = add, .add_count = 1};
      e = update(archive, &ed, NULL);
      CHECK(!e && ed.written && !ed.appended && !list(archive, "", &r) && has(&r, "large.bin", 0), "an addition larger than one write rewrites the archive (%d)", e);
      unlink(big); }

    files_zip_cache_clear();
    if (failures) { printf("FAIL zip write (%u failures)\n", failures); return 1; }
    printf("PASS zip write\n"); return 0;
}
