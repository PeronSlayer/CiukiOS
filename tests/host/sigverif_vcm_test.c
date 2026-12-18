/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 SY-9: Signature Verification Tool and Version Conflict Manager engines (apps/sysrecovery/sigverif.c,
 * vcm.c) over a drive fixture: catalogue trust against the signed update's identity, signed / modified / unsigned
 * files, system and folder searches, SIGVERIF.TXT, and VCM keep / list / restore / restore back.
 * usage: sigverif_vcm_test <empty fixture folder> */
#define _POSIX_C_SOURCE 200809L
#include "../../apps/sysrecovery/recovery.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *root;
static void path_of(char *out, const char *p) { snprintf(out, 600, "%s%s", root, p); }
static void dir(const char *p) { char f[600]; path_of(f, p); mkdir(f, 0755); }
static void put(const char *p, const char *text)
{ char f[600]; path_of(f, p); FILE *o = fopen(f, "wb"); assert(o); fputs(text, o); fclose(o); }
static void get(const char *p, char *out, size_t cap)
{ char f[600]; path_of(f, p); FILE *i = fopen(f, "rb"); assert(i); size_t n = fread(out, 1, cap - 1, i); out[n] = 0; fclose(i); }
static void hex_of(const char *text, char hex[65])
{ struct sha256_ctx c; uint8_t d[32]; sha256_init(&c); sha256_update(&c, text, strlen(text)); sha256_final(&c, d); sha256_hex(d, hex); }
static void catalogue(void)
{
    char a[65], b[65], c[65], text[512];
    hex_of("kernel", a); hex_of("desktop", b); hex_of("shell32", c);
    snprintf(text, sizeof(text), "; SFC.LST\n%s 6 /System/VMM.ELF\n%s 7 /Programs/desktop\n%s 7 /WINDOWS/SYSTEM/SHELL32.DLL\n", a, b, c);
    put("/System/SFC.LST", text);
}
static const struct sv_file *find(const struct sv_result *r, const char *path)
{
    for (unsigned i = 0; i < r->count; i++) if (!strcmp(r->files[i].path, path)) return &r->files[i];
    return NULL;
}

static void signatures(void)
{
    dir("/System"); dir("/Programs"); dir("/WINDOWS"); dir("/WINDOWS/SYSTEM"); dir("/Documents"); dir("/Documents/Sub");
    put("/System/VMM.ELF", "kernel"); put("/Programs/desktop", "desktop"); put("/Programs/tool", "unknown program");
    put("/System/settings.cfg", "not a system file type"); put("/System/EXTRA.DLL", "foreign dll");
    put("/WINDOWS/SYSTEM/SHELL32.DLL", "shell32"); put("/Documents/a.dll", "x"); put("/Documents/readme", "y");
    put("/Documents/Sub/b.DLL", "z");
    catalogue();
    assert(sv_match("*.dll", "SHELL32.DLL") && sv_match("*.*", "a.b") && !sv_match("*.dll", "a.exe") && sv_match("a?c", "abc"));
    struct sv_options sys = {.system = 1};
    struct sv_result r;
    assert(!sv_scan(root, &sys, &r));
    /* image baseline (no update applied yet): the listed files are signed, the others are not */
    assert(r.catalog == 0 && r.scanned == 4 && r.signed_files == 2 && r.unsigned_files == 2 && r.count == 2);
    assert(find(&r, "/Programs/tool")->status == SV_UNSIGNED && find(&r, "/System/EXTRA.DLL")->status == SV_UNSIGNED && !find(&r, "/System/settings.cfg"));
    sv_free(&r);
    /* a modified system file is "not signed" (modified after signing); SFC.DAT's "update verification" does not sign it */
    put("/Programs/desktop", "patched"); put("/System/SFC.DAT", "0000000000000000000000000000000000000000000000000000000000000000 7 /Programs/desktop\n");
    assert(!sv_scan(root, &sys, &r) && r.signed_files == 1 && find(&r, "/Programs/desktop")->status == SV_MODIFIED);
    sv_free(&r);
    put("/Programs/desktop", "desktop");
    /* the signed update named this catalogue: verified; a different SFC.LST is not trusted at all */
    char hex[65], text[200], listing[1024];
    get("/System/SFC.LST", listing, sizeof(listing)); hex_of(listing, hex);
    dir("/System/Update"); snprintf(text, sizeof(text), "identity=%s\nversion=1.0.0-beta.1\n", hex); put(SV_UPDATE_APPLIED, text);
    assert(!sv_scan(root, &sys, &r) && r.catalog == 1 && r.signed_files == 2); sv_free(&r);
    put(SV_UPDATE_APPLIED, "identity=0123456789012345678901234567890123456789012345678901234567890123\nversion=x\n");
    assert(!sv_scan(root, &sys, &r) && r.catalog == -1 && !r.signed_files && r.unsigned_files == 4); sv_free(&r);
    /* fx-updatedist round 8 (review r7 finding 2): an APPLIED.TXT that cannot be read now (on CiukiOS the kernel's
     * READ answers EBUSY while an update runs; here a folder entry, a read error) is not a mismatch: the trust is
     * unknown, no file is trusted, and SIGVERIF.TXT says that the catalogue was not checked */
    { char applied[600]; path_of(applied, SV_UPDATE_APPLIED); assert(!remove(applied) && !mkdir(applied, 0755));
      assert(!sv_scan(root, &sys, &r) && r.catalog == SV_CATALOG_UNKNOWN && !r.signed_files && r.unsigned_files == 4);
      assert(!sv_log(root, NULL, &sys, &r, 0, 1762880000)); sv_free(&r);
      char log[8192]; get(SV_LOG, log, sizeof(log)); assert(strstr(log, "Catalog: not checked") && !strstr(log, "does not match"));
      assert(!remove(applied)); }   /* POSIX remove(): rmdir() for a directory (<unistd.h> clashes with abi.h's _SC_*) */
    snprintf(text, sizeof(text), "identity=%s\nversion=1.0.0-beta.1\n", hex); put(SV_UPDATE_APPLIED, text);
    /* "Look for other files": folder, pattern, subfolders */
    struct sv_options other = {.system = 0, .folder = "/Documents", .pattern = "*.dll", .subfolders = 0};
    assert(!sv_scan(root, &other, &r) && r.scanned == 1 && r.count == 1 && find(&r, "/Documents/a.dll")); sv_free(&r);
    other.subfolders = 1;
    assert(!sv_scan(root, &other, &r) && r.scanned == 2 && find(&r, "/Documents/Sub/b.DLL")); sv_free(&r);
    strcpy(other.pattern, "*.*");
    assert(!sv_scan(root, &other, &r) && r.scanned == 3); sv_free(&r);
    strcpy(other.folder, "/WINDOWS"); strcpy(other.pattern, "*.dll");
    assert(!sv_scan(root, &other, &r) && r.scanned == 1 && r.signed_files == 1 && !r.count); sv_free(&r);
    struct sv_options bad = {.system = 0, .folder = "Documents"};
    assert(sv_scan(root, &bad, &r) == -EINVAL);
    /* SIGVERIF.TXT: overwrite, then append */
    assert(!sv_scan(root, &sys, &r));
    assert(!sv_log(root, NULL, &sys, &r, 0, 1762880000));
    assert(!sv_log(root, NULL, &sys, &r, 1, 1762880060));
    char log[8192]; get(SV_LOG, log, sizeof(log));
    assert(strstr(log, "CiukiOS Signature Verification") && strstr(log, "Total files: 4, Signed: 2, Unsigned: 2") &&
           strstr(log, "verified against the signed update package") && strstr(log, "/System/EXTRA.DLL") && strstr(log, "Not signed"));
    assert(strstr(strstr(log, "CiukiOS Signature Verification") + 10, "CiukiOS Signature Verification"));   /* appended */
    assert(!sv_log(root, NULL, &sys, &r, 0, 1762880120));
    get(SV_LOG, log, sizeof(log));
    assert(!strstr(strstr(log, "CiukiOS Signature Verification") + 10, "CiukiOS Signature Verification"));  /* overwritten */
    sv_free(&r);
    /* no catalogue at all: nothing is signed */
    char f[600]; path_of(f, "/System/SFC.LST"); remove(f);
    assert(!sv_scan(root, &sys, &r) && r.catalog == -1 && !r.signed_files); sv_free(&r);
    catalogue();
    puts("PASS sigverif: catalogue trust, signed/modified/unsigned, system and folder searches, SIGVERIF.TXT");
    puts("PASS fx-updatedist round 8 sigverif: an unreadable update record is an unknown catalogue trust, not a mismatch");
}

static void conflicts(void)
{
    struct vcm_entry *list; unsigned count;
    assert(!vcm_list(root, &list, &count) && !count && !list);
    put("/WINDOWS/SYSTEM/MSVCRT.DLL", "newer 6.0.8397");
    assert(!vcm_record(root, "/WINDOWS/SYSTEM/MSVCRT.DLL", "6.0.8397.0", "5.0.0.7128", 1762880000));
    put("/WINDOWS/SYSTEM/MSVCRT.DLL", "older 5.0.7128");          /* the installer's copy */
    dir("/Programs/Game"); put("/Programs/Game/MSVCRT.DLL", "private newer");
    assert(!vcm_record(root, "/Programs/Game/MSVCRT.DLL", "6.1.0.0", "5.0.0.7128", 1762880001));
    assert(vcm_record(root, "relative", "1", "2", 0) == -EINVAL && vcm_record(root, "/WINDOWS/X\tY", "1", "2", 0) == -EINVAL);
    assert(vcm_record(root, "/WINDOWS/SYSTEM/MISSING.DLL", "1", "2", 0) == -ENOENT);
    assert(!vcm_list(root, &list, &count) && count == 2);
    assert(!strcmp(list[0].target, "/WINDOWS/SYSTEM/MSVCRT.DLL") && !strcmp(list[0].backup, "MSVCRT.DLL") &&
           !strcmp(list[0].backed_version, "6.0.8397.0") && !strcmp(list[0].current_version, "5.0.0.7128") && list[0].date == 1762880000);
    assert(!strcmp(list[1].backup, "MSVCRT~2.DLL"));
    free(list);
    char text[64]; get("/WINDOWS/VCM/MSVCRT.DLL", text, sizeof(text)); assert(!strcmp(text, "newer 6.0.8397"));
    /* restore: the newer file is back, the installer's is kept in its place, the versions swap */
    assert(!vcm_restore(root, 0));
    get("/WINDOWS/SYSTEM/MSVCRT.DLL", text, sizeof(text)); assert(!strcmp(text, "newer 6.0.8397"));
    get("/WINDOWS/VCM/MSVCRT.DLL", text, sizeof(text)); assert(!strcmp(text, "older 5.0.7128"));
    assert(!vcm_list(root, &list, &count) && count == 2 && !strcmp(list[0].backed_version, "5.0.0.7128") && !strcmp(list[0].current_version, "6.0.8397.0"));
    free(list);
    assert(!vcm_restore(root, 0));                                  /* and back again */
    get("/WINDOWS/SYSTEM/MSVCRT.DLL", text, sizeof(text)); assert(!strcmp(text, "older 5.0.7128"));
    assert(vcm_restore(root, 7) == -ENOENT);
    char f[600]; path_of(f, "/Programs/Game/MSVCRT.DLL"); remove(f);
    assert(vcm_restore(root, 1) == -ENOENT);                         /* the installed file is gone: nothing changes */
    get("/WINDOWS/VCM/MSVCRT~2.DLL", text, sizeof(text)); assert(!strcmp(text, "private newer"));
    puts("PASS vcm: keep the newer file, list, restore and restore back, refusals");
}

int main(int argc, char **argv)
{
    assert(argc == 2); root = argv[1];
    signatures(); conflicts();
    puts("PASS fx-bc-acc1 sigverif and vcm");
    return 0;
}
