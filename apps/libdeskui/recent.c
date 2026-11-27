/* SPDX-License-Identifier: MIT
 * Recent documents list; see recent.h. */
#include "recent.h"
#include "../desktop/profile.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* fx-layout L5: a native session keeps the list in its Recent folder
 * (contract folder 24, <profile>/Recent), created on first use; a layout-0
 * or profile-less process keeps $HOME/recent.lst unchanged. The list a
 * migrated profile still has in Documents is read once (du_recent_load)
 * and written to Recent by the next store. */
static int native_recent(char *out, size_t cap, int legacy)
{
    const char *root = profile_root_path();
    if (!profile_native(root)) return 0;
    int n = legacy ? snprintf(out, cap, "%s%s/%s", root, nl_name_profile_suffix(6, true), DU_RECENT_FILE)
                   : snprintf(out, cap, "%s%s/%s", root, nl_name_profile_suffix(24, true), DU_RECENT_FILE);
    return n > 0 && (size_t)n < cap ? 1 : -1;
}
int du_recent_file(char *out, size_t cap)
{
    int native = native_recent(out, cap, 0);
    if (native) return native > 0 ? 0 : -1;
    const char *home = getenv("HOME");
    if (!home || home[0] != '/') home = "/Documents";
    int n = snprintf(out, cap, "%s%s%s", home, home[strlen(home) - 1] == '/' ? "" : "/", DU_RECENT_FILE);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}
static int valid(const char *path, size_t n)
{
    if (!n || n >= DU_RECENT_PATH || path[0] != '/') return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)path[i] < 0x20 || path[i] == 0x7f) return 0;
    return 1;
}
void du_recent_parse(struct du_recent *r, const char *text, size_t length)
{
    r->count = 0;
    size_t at = 0;
    while (at < length && r->count < DU_RECENT_MAX) {
        size_t end = at;
        while (end < length && text[end] != '\n') end++;
        size_t n = end - at;
        if (n && text[at + n - 1] == '\r') n--;
        if (valid(text + at, n)) {
            int duplicate = 0;
            for (unsigned i = 0; i < r->count; i++)
                if (strlen(r->paths[i]) == n && !memcmp(r->paths[i], text + at, n)) duplicate = 1;
            if (!duplicate) { memcpy(r->paths[r->count], text + at, n); r->paths[r->count][n] = 0; r->count++; }
        }
        at = end + 1;
    }
}
int du_recent_push(struct du_recent *r, const char *path)
{
    size_t n = strlen(path);
    if (!valid(path, n)) return -1;
    unsigned at = r->count < DU_RECENT_MAX ? r->count : DU_RECENT_MAX - 1;
    for (unsigned i = 0; i < r->count; i++) if (!strcmp(r->paths[i], path)) { at = i; break; }
    if (at == r->count) r->count++;
    memmove(r->paths[1], r->paths[0], (size_t)at * sizeof(r->paths[0]));
    memcpy(r->paths[0], path, n + 1);
    return 0;
}
size_t du_recent_format(const struct du_recent *r, char *out, size_t cap)
{
    size_t n = 0;
    if (!cap) return 0;
    out[0] = 0;
    for (unsigned i = 0; i < r->count; i++) {
        size_t len = strlen(r->paths[i]);
        if (n + len + 2 > cap) break;
        memcpy(out + n, r->paths[i], len); n += len; out[n++] = '\n'; out[n] = 0;
    }
    return n;
}
#define TEXT_CAP (DU_RECENT_MAX * (DU_RECENT_PATH + 1) + 1)   /* on the heap: the SDK limits stack frames to 4 KB */
int du_recent_load(struct du_recent *r)
{
    char path[DU_RECENT_PATH + 32];
    r->count = 0;
    if (du_recent_file(path, sizeof(path))) return -ENAMETOOLONG;
    FILE *f = fopen(path, "rb");
    if (!f && errno == ENOENT && native_recent(path, sizeof(path), 1) > 0) f = fopen(path, "rb");
    if (!f) return errno == ENOENT ? 0 : -errno;
    char *text = malloc(TEXT_CAP);
    if (!text) { fclose(f); return -ENOMEM; }
    size_t n = fread(text, 1, TEXT_CAP - 1, f);
    int err = ferror(f) ? -EIO : 0;
    fclose(f);
    du_recent_parse(r, text, n);
    free(text);
    return err;
}
/* fx-w32fix round 3 (lead decision 4): the list is rewritten for every
 * document a program opens or saves, so it is overwritten in place, never
 * truncated: on CiukiOS FAT an O_TRUNC of a non-empty file publishes its
 * entry, the released chain and FSInfo behind device barriers (3-6 device
 * flushes, docs/validation/fx-w32fix.md section 2), while an in-place
 * overwrite or an append costs none. A shorter list leaves the rest of the
 * file as blank lines, which du_recent_parse skips, so the file only grows
 * to its longest list (DU_RECENT_MAX paths, below TEXT_CAP). Its crash rule
 * is a cache's: every line is validated, so a torn rewrite can only lose
 * entries, never stop a reader. */
static int write_all(int fd, const char *p, size_t n)
{
    while (n) {
        ssize_t k = write(fd, p, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return k < 0 ? -errno : -EIO;
        p += k; n -= (size_t)k;
    }
    return 0;
}
static int overwrite(const char *path, const char *text, size_t n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    struct stat st;
    size_t old = !fstat(fd, &st) && st.st_size > 0 ? (size_t)st.st_size : 0;
    int err = write_all(fd, text, n);
    char pad[256]; memset(pad, '\n', sizeof(pad));
    for (size_t at = n; !err && at < old;) {
        size_t k = old - at < sizeof(pad) ? old - at : sizeof(pad);
        err = write_all(fd, pad, k); at += k;
    }
    if (close(fd) && !err) err = -errno;
    return err;
}
static int store(const struct du_recent *r)
{
    char path[DU_RECENT_PATH + 32];
    if (du_recent_file(path, sizeof(path))) return -ENAMETOOLONG;
    char *text = malloc(TEXT_CAP);
    if (!text) return -ENOMEM;
    size_t n = du_recent_format(r, text, TEXT_CAP);
    int err = overwrite(path, text, n);
    if (err == -ENOENT && profile_native(profile_root_path())) {
        /* The native Recent folder of a new or migrated profile. */
        char *slash = strrchr(path, '/');
        if (slash) { *slash = 0; (void)mkdir(path, 0700); *slash = '/'; err = overwrite(path, text, n); }
    }
    free(text);
    return err;
}
int du_recent_add(const char *path)
{
    struct du_recent *r = malloc(sizeof(*r));
    if (!r) return -ENOMEM;
    int err = du_recent_load(r);
    if (err) r->count = 0;   /* an unreadable list is rebuilt */
    err = du_recent_push(r, path) ? -EINVAL : store(r);
    free(r);
    return err;
}
int du_recent_clear(void)
{
    struct du_recent *r = calloc(1, sizeof(*r));
    if (!r) return -ENOMEM;
    int err = store(r);
    free(r);
    return err;
}
