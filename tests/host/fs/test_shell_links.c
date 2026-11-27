/* Boot installer against production FAT/VFS. No .cup protocol extensions.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#include "shell_links.h"
#include <ciuki/sha256.h>
#include <ciuki/update.h>
#define ROOT "C:/System/Assets/shell-links/"
static bool fail_publication, lose_pending;
int __real_vfs_rename(struct vfs_table *, const char *, const char *);
int __wrap_vfs_rename(struct vfs_table *t, const char *from, const char *to)
{
    if (fail_publication && !strcmp(from, "C:/System/Settings/ShellLinks/pending.lnk")) {
        fail_publication = false;
        /* Model the durable source tombstone before destination publish.
         * The old fault stopped before the source disappeared. */
        if (lose_pending) { OK(vfs_delete(t, from)); lose_pending = false; }
        return -FS_EIO;
    }
    return __real_vfs_rename(t, from, to);
}
static void put(const char *path, const void *data, size_t n)
{
    char parent[FS_PATH_BYTES]; strcpy(parent, path);
    for (unsigned i = 3; parent[i]; i++) if (parent[i] == '/') {
        parent[i] = 0; int e = vfs_mkdir(&table, parent, 0); CHECK(!e || e == -FS_EEXIST); parent[i] = '/';
    }
    int fd = vfs_open(&table, path, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0); CHECK(fd >= 0);
    size_t done; OK(vfs_write(&table, fd, data, n, &done)); CHECK(done == n); OK(vfs_commit(&table, fd)); OK(vfs_close(&table, fd));
}
static bool is(const char *path, const char *text)
{
    char buffer[4096]; size_t got;
    int fd = vfs_open(&table, path, VFS_READ, VFS_DENY_WRITE, 0); if (fd < 0) return !text && fd == -FS_ENOENT;
    OK(vfs_read(&table, fd, buffer, sizeof(buffer), &got)); OK(vfs_close(&table, fd));
    return text && got == strlen(text) && !memcmp(buffer, text, got);
}
static size_t record(char *out, const char *relative, const char *content, bool private)
{
    uint8_t hash[32]; char digest[65], path[256]; sha256(content, strlen(content), hash);
    for (unsigned i = 0; i < 32; i++) snprintf(digest + i * 2, 3, "%02x", hash[i]);
    snprintf(path, sizeof(path), ROOT "%s/%s.lnk", private ? "private" : "public", digest);
    put(path, content, strlen(content));
    return (size_t)sprintf(out, "%s %s\n", digest, relative);
}
static void desired(bool next)
{
    char text[4096]; size_t n = 0;
    n += record(text + n, "Desktop/Absent.lnk", next ? "absent-v2" : "absent-v1", false);
    n += record(text + n, "Desktop/Fresh.lnk", next ? "fresh-v2" : "fresh-v1", false);
    n += record(text + n, "Desktop/Deleted.lnk", next ? "deleted-v2" : "deleted-v1", false);
    n += record(text + n, "Desktop/Renamed.lnk", next ? "renamed-v2" : "renamed-v1", false);
    n += record(text + n, "Desktop/Modified.lnk", next ? "modified-v2" : "modified-v1", false);
    n += record(text + n, "Desktop/Collision.lnk", "builder", false);
    n += record(text + n, "Start Menu/Programs/Tools/Sub/Menu.lnk", next ? "menu-v2" : "menu-v1", false);
    n += record(text + n, "Desktop/Caf\xc3\xa9.lnk", "unicode", false);
    if (!next) n += record(text + n, "Desktop/Retire.lnk", "retire-v1", false);
    else n += record(text + n, "Desktop/New.lnk", "new-v2", false);
    put(ROOT "public.lst", text, n);
    n = record(text, "Desktop/Private.lnk", next ? "private-v2" : "private-v1", true);
    put(ROOT "private.lst", text, n);
}
static void lifecycle(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    desired(false);
    put("C:/Windows/Desktop/Fresh.lnk", "fresh-v1", 8);
    put("C:/Windows/Desktop/Collision.lnk", "user-link", 9);
    put("C:/Windows/Desktop/User.lnk", "user-link", 9);
    OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Absent.lnk", "absent-v1"));
    CHECK(is("C:/Windows/Desktop/Fresh.lnk", "fresh-v1"));
    CHECK(is("C:/Windows/Desktop/Private.lnk", "private-v1"));
    CHECK(is("C:/Windows/Desktop/Caf\xc3\xa9.lnk", "unicode"));
    OK(vfs_delete(&table, "C:/Windows/Desktop/Deleted.lnk"));
    OK(vfs_rename(&table, "C:/Windows/Desktop/Renamed.lnk", "C:/Windows/Desktop/My name.lnk"));
    put("C:/Windows/Desktop/Modified.lnk", "my-edit", 7);
    OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Deleted.lnk", 0)); CHECK(is("C:/Windows/Desktop/Renamed.lnk", 0));
    CHECK(is("C:/Windows/Desktop/My name.lnk", "renamed-v1"));
    stop(s, true); /* ownership must survive an actual cold mount */
    s = start(); OK(storage_enable_write(s, 2)); desired(true); OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Absent.lnk", "absent-v2"));
    CHECK(is("C:/Windows/Desktop/Fresh.lnk", "fresh-v2"));
    CHECK(is("C:/Windows/Desktop/Retire.lnk", 0)); CHECK(is("C:/Windows/Desktop/New.lnk", "new-v2"));
    CHECK(is("C:/Windows/Start Menu/Programs/Tools/Sub/Menu.lnk", "menu-v2"));
    CHECK(is("C:/Windows/Desktop/Collision.lnk", "user-link"));
    CHECK(is("C:/Windows/Desktop/User.lnk", "user-link"));
    CHECK(is("C:/Windows/Desktop/Modified.lnk", "my-edit"));
    CHECK(is("C:/Windows/Desktop/Deleted.lnk", 0)); CHECK(is("C:/Windows/Desktop/Renamed.lnk", 0));
    desired(false); OK(shell_links_install(&table)); /* restored OTA staging set */
    CHECK(is("C:/Windows/Desktop/Absent.lnk", "absent-v1")); CHECK(is("C:/Windows/Desktop/Retire.lnk", "retire-v1"));
    CHECK(is("C:/Windows/Desktop/New.lnk", 0)); CHECK(is("C:/Windows/Desktop/Private.lnk", "private-v1"));
    CHECK(is("C:/Windows/Desktop/Modified.lnk", "my-edit"));
    CHECK(is("C:/Windows/Desktop/Deleted.lnk", 0)); CHECK(is("C:/Windows/Desktop/Renamed.lnk", 0));
    CHECK(is("C:/Windows/Desktop/My name.lnk", "renamed-v1"));
    /* Rolling back to an image before catalogues retires only owned links. */
    OK(vfs_delete(&table, ROOT "public.lst")); OK(vfs_delete(&table, ROOT "private.lst"));
    OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Absent.lnk", 0)); CHECK(is("C:/Windows/Desktop/Collision.lnk", "user-link"));
    CHECK(is("C:/Windows/Desktop/Modified.lnk", "my-edit"));
    stop(s, true); reset();
}
static void malformed(void)
{
    const char *bad[] = { "Desktop/../User.lnk", "Desktop/file.txt", "Desktop/Sub/a.lnk", "StartUp/a.lnk",
        "Start Menu/Programs/A/B/C/a.lnk", "Desktop/ALIAS~1.lnk", "Desktop/a.lnk ", "Desktop/a\\b.lnk" };
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        char text[1024]; size_t n = record(text, bad[i], "object", false); put(ROOT "public.lst", text, n);
        CHECK(shell_links_install(&table) == -FS_EINVAL);
    }
    char text[1024]; size_t n = record(text, "Desktop/Same.lnk", "object", false);
    n += record(text + n, "Desktop/same.lnk", "object", false); put(ROOT "public.lst", text, n);
    CHECK(shell_links_install(&table) == -FS_EINVAL);
    n = record(text, "Desktop/Hash.lnk", "object", false);
    put(ROOT "public.lst", text, n - 1); /* no terminating newline */
    CHECK(shell_links_install(&table) == -FS_EINVAL);
    text[65] = 0; put(ROOT "public.lst", text, n); /* embedded NUL */
    CHECK(shell_links_install(&table) == -FS_EINVAL);
    n = record(text, "Desktop/Hash.lnk", "object", false); text[0] = text[0] == '0' ? '1' : '0'; put(ROOT "public.lst", text, n);
    CHECK(shell_links_install(&table) == -FS_ENOENT);
    n = record(text, "Desktop/Hash.lnk", "object", false);
    char object_path[256]; snprintf(object_path, sizeof(object_path), ROOT "public/%.64s.lnk", text);
    put(object_path, "corrupt object", 14); put(ROOT "public.lst", text, n);
    CHECK(shell_links_install(&table) == -FS_EILSEQ);
    /* Both corrupt state slots fail closed; they must not reset tombstones. */
    put(ROOT "public.lst", "", 0);
    put("C:/System/Settings/ShellLinks/state0", "corrupt", 7);
    put("C:/System/Settings/ShellLinks/state1", "corrupt", 7);
    CHECK(shell_links_install(&table) == -FS_EILSEQ);
    stop(s, true); reset();
}
static void interrupted_publication(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char text[1024]; size_t n = record(text, "Desktop/Resume.lnk", "first", false);
    put(ROOT "public.lst", text, n);
    fail_publication = true; CHECK(shell_links_install(&table) == -FS_EIO);
    CHECK(is("C:/Windows/Desktop/Resume.lnk", 0));
    stop(s, true); s = start(); OK(storage_enable_write(s, 2));
    OK(shell_links_install(&table)); CHECK(is("C:/Windows/Desktop/Resume.lnk", "first"));
    /* A torn/corrupt latest slot falls back to the committed intent; the
     * already published new hash completes it without reinstalling. */
    put("C:/System/Settings/ShellLinks/state0", "corrupt", 7);
    OK(shell_links_install(&table)); CHECK(is("C:/Windows/Desktop/Resume.lnk", "first"));
    n = record(text, "Desktop/Resume.lnk", "second", false); put(ROOT "public.lst", text, n);
    fail_publication = true; CHECK(shell_links_install(&table) == -FS_EIO);
    CHECK(is("C:/Windows/Desktop/Resume.lnk", 0));
    /* A later user session can replace the missing target after a failed
     * boot reconciliation. The pending operation must then relinquish it. */
    put("C:/Windows/Desktop/Resume.lnk", "user after error", 16);
    stop(s, true); s = start(); OK(storage_enable_write(s, 2));
    OK(shell_links_install(&table)); CHECK(is("C:/Windows/Desktop/Resume.lnk", "user after error"));
    stop(s, true); reset();
    puts("PASS committed intent resumes after rename EIO/cold mount; checksum fallback and later user collision preserved");
}
static void missing_pending(void)
{
    for (unsigned group = 0; group < 2; group++) {
        struct storage *s = start(); OK(storage_enable_write(s, 2));
        char text[1024]; size_t n = record(text, "Desktop/Resume.lnk", "first", false);
        put(ROOT "public.lst", text, n); OK(shell_links_install(&table));
        n = record(text, "Desktop/Resume.lnk", "replacement", group != 0);
        put(group ? ROOT "private.lst" : ROOT "public.lst", text, n);
        if (group) put(ROOT "public.lst", "", 0); /* intent must remember the new group */
        fail_publication = lose_pending = true;
        CHECK(shell_links_install(&table) == -FS_EIO);
        CHECK(is("C:/Windows/Desktop/Resume.lnk", 0));
        CHECK(is("C:/System/Settings/ShellLinks/pending.lnk", 0));
        stop(s, true); s = start(); OK(storage_enable_write(s, 2));
        OK(shell_links_install(&table)); CHECK(is("C:/Windows/Desktop/Resume.lnk", "replacement"));
        /* Another boot is idempotent, and unrelated links still install. */
        n += record(text + n, "Desktop/Other.lnk", "other", group != 0);
        put(group ? ROOT "private.lst" : ROOT "public.lst", text, n);
        stop(s, true); s = start(); OK(storage_enable_write(s, 2));
        OK(shell_links_install(&table)); CHECK(is("C:/Windows/Desktop/Other.lnk", "other"));
        stop(s, true); reset();
    }
    puts("PASS missing rename source reconstructed from verified staged object across cold mounts, including public/private group change");
}
static void directory_collisions(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    put("C:/Windows/Desktop/Directory.lnk/keep", "user", 4);
    char text[2048]; size_t n = record(text, "Desktop/Directory.lnk", "builder", false);
    n += record(text + n, "Desktop/Owned.lnk", "owned", false);
    n += record(text + n, "Desktop/Other.lnk", "other", false);
    put(ROOT "public.lst", text, n); OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Directory.lnk/keep", "user"));
    CHECK(is("C:/Windows/Desktop/Other.lnk", "other"));
    OK(vfs_delete(&table, "C:/Windows/Desktop/Owned.lnk"));
    OK(vfs_mkdir(&table, "C:/Windows/Desktop/Owned.lnk", 0));
    stop(s, true); s = start(); OK(storage_enable_write(s, 2));
    OK(shell_links_install(&table));
    struct fat_entry e; OK(vfs_stat(&table, "C:/Windows/Desktop/Owned.lnk", &e)); CHECK(e.attr & FAT_ATTR_DIR);
    /* Removing a blocked directory does not grant ownership on next boot. */
    OK(vfs_delete(&table, "C:/Windows/Desktop/Directory.lnk/keep"));
    OK(vfs_rmdir(&table, "C:/Windows/Desktop/Directory.lnk"));
    n = record(text, "Desktop/Directory.lnk", "new-builder", false);
    n += record(text + n, "Desktop/New.lnk", "new", false);
    put(ROOT "public.lst", text, n); OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Directory.lnk", 0)); CHECK(is("C:/Windows/Desktop/New.lnk", "new"));
    OK(vfs_stat(&table, "C:/Windows/Desktop/Owned.lnk", &e)); CHECK(e.attr & FAT_ATTR_DIR);
    stop(s, true); reset();
    puts("PASS directory collisions stay blocked/user-owned across reboot, catalogue change and removal; unrelated links reconcile");
}
/* Same signature stub as the existing FAT update harness; the separate
 * signed-package suite exercises the real BearSSL verifier. */
int update_verify_signature(const uint8_t *m, size_t n, const uint8_t *sig, size_t bytes)
{
    (void)m; (void)n; return bytes == 2 && !memcmp(sig, "OK", 2) ? 0 : -FS_EILSEQ;
}
static int package_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{
    memcpy(buf, (const uint8_t *)ctx + at, n); return 0;
}
static void ota_rollback(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    const char old[] = "old owned link", fresh[] = "new owned link";
    const char old_sfc[] = "; previous SFC\n", new_sfc[] = "; next SFC\n";
    char old_hash[65], new_hash[65], old_identity[65], new_identity[65]; uint8_t hash[32];
    sha256(old, strlen(old), hash); sha256_hex(hash, old_hash);
    sha256(fresh, strlen(fresh), hash); sha256_hex(hash, new_hash);
    sha256(old_sfc, strlen(old_sfc), hash); sha256_hex(hash, old_identity);
    sha256(new_sfc, strlen(new_sfc), hash); sha256_hex(hash, new_identity);
    char old_catalogue[1024], new_catalogue[1024], old_object[256], new_object[256];
    snprintf(old_catalogue, sizeof(old_catalogue), "%s Desktop/Owned.lnk\n%s Desktop/Retired.lnk\n", old_hash, old_hash);
    snprintf(new_catalogue, sizeof(new_catalogue), "%s Desktop/Owned.lnk\n%s Desktop/New.lnk\n", new_hash, new_hash);
    snprintf(old_object, sizeof(old_object), ROOT "public/%s.lnk", old_hash);
    snprintf(new_object, sizeof(new_object), "/System/Assets/shell-links/public/%s.lnk", new_hash);
    put(old_object, old, strlen(old)); put(ROOT "public.lst", old_catalogue, strlen(old_catalogue));
    put("C:/System/SFC.LST", old_sfc, strlen(old_sfc));
    put("C:/Windows/Desktop/User.lnk", "user", 4);
    OK(shell_links_install(&table)); CHECK(is("C:/Windows/Desktop/Owned.lnk", old));
    char catalogue_hash[65]; sha256(new_catalogue, strlen(new_catalogue), hash); sha256_hex(hash, catalogue_hash);
    char manifest[2048];
    int m = snprintf(manifest, sizeof(manifest),
        "cup=1\nversion=shell-staging\nbase_image_sha256=unknown\nbase_identity=%s\ntarget_identity=%s\n"
        "file add %zu %s %s\nfile replace %zu %s /System/Assets/shell-links/public.lst\n"
        "file remove 0 - %s\nfile replace %zu %s /System/SFC.LST\n",
        old_identity, new_identity, strlen(fresh), new_hash, new_object,
        strlen(new_catalogue), catalogue_hash, old_object + 2, strlen(new_sfc), new_identity);
    CHECK(m > 0 && (size_t)m < sizeof(manifest));
    uint8_t package[4096]; memcpy(package, "CUP1", 4); fs_wr32(package + 4, (uint32_t)m);
    fs_wr32(package + 8, 2); fs_wr32(package + 12, (uint32_t)(strlen(fresh) + strlen(new_catalogue) + strlen(new_sfc)));
    size_t at = 16; memcpy(package + at, manifest, (size_t)m); at += (size_t)m;
    memcpy(package + at, "OK", 2); at += 2;
    memcpy(package + at, fresh, strlen(fresh)); at += strlen(fresh);
    memcpy(package + at, new_catalogue, strlen(new_catalogue)); at += strlen(new_catalogue);
    memcpy(package + at, new_sfc, strlen(new_sfc)); at += strlen(new_sfc);
    struct update_source source = { .ctx = package, .bytes = (uint32_t)at, .read = package_read };
    char reason[96]; OK(update_stage(&table, 2, &source, old_identity, false, reason));
    struct update_result result; OK(update_boot_apply(&table, 2, &result)); CHECK(result.applied == 4);
    OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Owned.lnk", fresh)); CHECK(is("C:/Windows/Desktop/Retired.lnk", 0));
    CHECK(is("C:/Windows/Desktop/New.lnk", fresh)); CHECK(is("C:/Windows/Desktop/User.lnk", "user"));
    OK(update_boot_rollback(&table, 2, &result));
    CHECK(is(ROOT "public.lst", old_catalogue));
    OK(shell_links_install(&table));
    CHECK(is("C:/Windows/Desktop/Owned.lnk", old)); CHECK(is("C:/Windows/Desktop/Retired.lnk", old));
    CHECK(is("C:/Windows/Desktop/New.lnk", 0)); CHECK(is("C:/Windows/Desktop/User.lnk", "user"));
    stop(s, true); reset();
    puts("PASS cup=1 production stage/apply/rollback restores staged objects/catalogue and previous owned shell set");
}
int main(int argc, char **argv)
{
    CHECK(argc == 4 || argc == 5);
    for (unsigned i = 0; i < 3; i++) OK(fake_open(&media[i], argv[i + 1]));
    baseline();
    if (argc == 5) {
        if (!strcmp(argv[4], "missing-pending")) missing_pending();
        else { CHECK(!strcmp(argv[4], "directory")); directory_collisions(); }
    } else {
        lifecycle(); malformed(); interrupted_publication(); missing_pending(); directory_collisions(); ota_rollback();
    }
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    printf("shell_links: %u checks PASS (fresh/absent, deleted, renamed, modified, upgraded, retired, restored, private, Unicode, invalid paths/state)\n", checks);
    return 0;
}
