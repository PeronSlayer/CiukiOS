/* SPDX-License-Identifier: MIT
 * fx-exeicons: the icon a file shows by itself, as Windows 98's shell picks
 * it (docs/design/file-icons.md), for every libdeskui client and the desktop.
 *
 * Resolution (du_file_icon_resolve) maps a path to an icon location: a
 * PE/NE program or library, .ico/.cur/.ani shows its own first icon;
 * native files in /Programs use a sibling <program>.ico, with the shared
 * program:<name> Tango map taking precedence for built-ins; a
 * shortcut (.lnk: CiukiOS CIUKLNK3 or MS-SHLLINK) its IconLocation or else
 * its target's icon; a .pif the icon of its "WINDOWS VMM 4.0" section, else
 * the MS-DOS program icon; an Internet shortcut its IconFile; a read-only or
 * system folder its desktop.ini [.ShellClassInfo] icon; a drive root its
 * AUTORUN.INF [autorun] icon=. Windows paths (C:\..., D:\... = /mnt/d) and
 * paths relative to the naming file are mapped to POSIX paths; a missing
 * component is found case-insensitively, as on FAT and ISO 9660.
 *
 * Extraction uses the bounded iconx core (iconx.h). The cache keeps the
 * pixels per location and size together with the subject's modification
 * time; a lookup with a different time extracts again. With a worker
 * (du_file_icons_start) a miss is queued and NULL is returned until the
 * worker publishes the pixels, bumps du_file_icons_generation() and calls
 * the wake function: the caller draws the type's default meanwhile, and a
 * slow medium (a CD spinning up) never stalls the user interface. Without
 * a worker a lookup extracts at once (tools and host harnesses).
 *
 * Pixel buffers are freed only when an entry unused for FI_GRACE_NS is
 * evicted, so a pointer a caller obtained in its current paint stays valid.
 *
 * deskicons (ShellIconCache): as the Windows 98 shell, an item keeps the
 * last icon it drew until a new one is ready. A changed subject (mtime), an
 * invalidation (du_file_icons_invalidate) or a refresh never drops the
 * pixels: the entry is extracted again in the background and the new pixels
 * replace the old atomically (the old buffer is retired and freed after the
 * grace time). The cache is persistent: du_file_icons_cache_load reads
 * <path> at session start (entries by path, icon location, size, mtime) and
 * the worker rewrites it in place (checksummed; fx-w32fix round 4) when it
 * has been idle after a change, so the first frame already has every icon.
 * du_file_icon_warm extracts on the calling (non-UI) thread so that a list
 * is complete before it is shown,
 * and a lookup that had to answer "not yet" is counted as late
 * (du_file_icons_late) for the log. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "deskui.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#include "../desktop/worker_role.h"
#include "iconx.h"
#include "iconpng.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include "mailbox.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#ifdef __linux__ /* The native host's unistd enums follow different _SC values. */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
#if defined(__ciuki__) || defined(__i386__)
#include <ciuki/fileinfo.h>
#define FI_ATTRIBUTES 1
#endif

#define FI_LINK_BYTES (64u * 1024u)     /* a .lnk, .pif, .url, desktop.ini or AUTORUN.INF read whole */
#define FI_LINK_DEPTH 4u
#define FI_CAP 512u                     /* cached locations, bounded as Explorer bounds its icon cache */
#define FI_BYTES (4u << 20)             /* pixel memory of the cache */
#define FI_GRACE_NS 5000000000ull
#define FI_CI_ENTRIES 1024u             /* directory entries scanned for a case-insensitive match */

#include "iconpng.inc"

/* A short pause or a yield (ns == 0) that builds with every sysroot the toolkit is compiled
 * against: the target timespec has reserved fields, and not every sysroot declares sched_yield. */
static void icon_nap(long ns)
{
    struct timespec t;
    memset(&t, 0, sizeof(t));
    t.tv_nsec = ns;
    nanosleep(&t, NULL);
}

int (*du_file_icon_registry)(const char *, const char *, char *, unsigned);
static char root[DU_FILE_ICON_PATH];   /* host harnesses: every POSIX path lives under this prefix */

int du_file_icons_root(const char *prefix)
{
    if (prefix && strlen(prefix) >= sizeof(root)) return -1;
    snprintf(root, sizeof(root), "%s", prefix ? prefix : "");
    size_t n = strlen(root);
    while (n && root[n - 1] == '/') root[--n] = 0;
    return 0;
}

static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

/* ---- paths ------------------------------------------------------------------ */
/* Normalize an absolute POSIX path: no "." or ".." components, no repeated
 * or trailing slash. 0, or -1 when it would leave the root or not fit. */
static int normalize(const char *in, char *out, size_t cap)
{
    size_t used = 0;
    if (in[0] != '/' || cap < 2) return -1;
    out[used++] = '/';
    for (const char *p = in; *p;) {
        while (*p == '/') p++;
        const char *end = p;
        while (*end && *end != '/') end++;
        size_t len = (size_t)(end - p);
        if (!len) break;
        if (len == 1 && p[0] == '.') { p = end; continue; }
        if (len == 2 && p[0] == '.' && p[1] == '.') {
            if (used == 1) return -1;
            while (used > 1 && out[used - 1] != '/') used--;
            if (used > 1) used--;
            p = end; continue;
        }
        if (used > 1) { if (used + 1 >= cap) return -1; out[used++] = '/'; }
        if (used + len >= cap) return -1;
        memcpy(out + used, p, len); used += len;
        p = end;
    }
    out[used] = 0;
    return 0;
}

static void parent_of(const char *path, char *out, size_t cap)
{
    snprintf(out, cap, "%s", path);
    char *slash = strrchr(out, '/');
    if (slash && slash != out) *slash = 0; else snprintf(out, cap, "/");
}

/* A Windows or POSIX path named by a link, PIF, INI or icon location ->
 * POSIX. base: the folder relative names start from. */
int du_file_icon_native(const char *in, const char *base, char *out, size_t cap)
{
    static const struct { const char *name, *value; } vars[] = {
        {"SystemRoot", "C:\\WINDOWS"}, {"windir", "C:\\WINDOWS"}, {"SystemDrive", "C:"},
        {"ProgramFiles", "C:\\Program Files"}, {"CommonProgramFiles", "C:\\Program Files\\Common Files"}};
    char text[DU_FILE_ICON_PATH * 2], joined[DU_FILE_ICON_PATH * 2];
    size_t used = 0;
    if (!in || !out || !cap) return -1;
    while (*in == ' ' || *in == '\t' || *in == '"') in++;
    for (const char *p = in; *p; p++) {
        if (*p == '%') {
            const char *end = strchr(p + 1, '%');
            size_t k = 0, n = end ? (size_t)(end - p - 1) : 0;
            for (; end && k < sizeof(vars) / sizeof(*vars); k++)
                if (strlen(vars[k].name) == n && !strncasecmp(p + 1, vars[k].name, n)) break;
            if (!end || k == sizeof(vars) / sizeof(*vars)) return -1;   /* an unknown variable */
            for (const char *v = vars[k].value; *v; v++) {
                if (used + 1 >= sizeof(text)) return -1;
                text[used++] = *v == '\\' ? '/' : *v;
            }
            p = end; continue;
        }
        if (used + 1 >= sizeof(text)) return -1;
        text[used++] = *p == '\\' ? '/' : *p;
    }
    while (used && (text[used - 1] == ' ' || text[used - 1] == '\t' || text[used - 1] == '"')) used--;
    text[used] = 0;
    if (!used) return -1;
    const char *drive_root = "";
    if (((text[0] | 32) >= 'a' && (text[0] | 32) <= 'z') && text[1] == ':') {
        char letter = (char)(text[0] | 32);
        if (text[2] && text[2] != '/') return -1;   /* drive-relative "D:name" */
        int n = letter == 'c' ? snprintf(joined, sizeof(joined), "/%s", text + 2)
                              : snprintf(joined, sizeof(joined), "/mnt/%c/%s", letter, text + 2);
        if (n < 0 || (size_t)n >= sizeof(joined)) return -1;
    } else if (text[0] == '/' && text[1] == '/') return -1;          /* UNC: no network names */
    else if (text[0] == '/') {
        /* A POSIX path from a CiukiOS link, or a Windows "\path" on the
         * base's drive: both start at the root here, except on /mnt/x. */
        if (base && !strncmp(base, "/mnt/", 5) && base[5] && (!base[6] || base[6] == '/') && strncmp(text, "/mnt/", 5)) {
            char drive[8] = "/mnt/x"; drive[5] = base[5]; drive_root = drive;
            int n = snprintf(joined, sizeof(joined), "%s%s", drive_root, text);
            if (n < 0 || (size_t)n >= sizeof(joined)) return -1;
        } else snprintf(joined, sizeof(joined), "%s", text);
    } else {
        if (!base || base[0] != '/') return -1;
        int n = snprintf(joined, sizeof(joined), "%s/%s", base, text);
        if (n < 0 || (size_t)n >= sizeof(joined)) return -1;
    }
    return normalize(joined, out, cap);
}

/* The host path of a POSIX path (the harness root prefix), with a
 * case-insensitive walk of components that do not exist as spelled. */
static int host_path(const char *path, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s%s", root, path);
    if (n < 0 || (size_t)n >= cap) return -1;
    struct stat st;
    if (!stat(out, &st)) return 0;
    if (errno != ENOENT && errno != ENOTDIR) return -1;
    char built[DU_FILE_ICON_PATH * 2];
    size_t used = (size_t)snprintf(built, sizeof(built), "%s", root);
    for (const char *p = path; *p;) {
        while (*p == '/') p++;
        const char *end = strchr(p, '/');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (!len) break;
        if (used + 1 + len >= sizeof(built)) return -1;
        built[used] = '/'; memcpy(built + used + 1, p, len); built[used + 1 + len] = 0;
        if (stat(built, &st)) {
            built[used] = 0;
            DIR *dir = opendir(used ? built : "/");
            if (!dir) return -1;
            struct dirent *e; unsigned scanned = 0; int found = 0;
            while (!found && scanned++ < FI_CI_ENTRIES && (e = readdir(dir)))
                if (strlen(e->d_name) == len && !strncasecmp(e->d_name, p, len)) {
                    built[used] = '/'; memcpy(built + used + 1, e->d_name, len); built[used + 1 + len] = 0; found = 1;
                }
            closedir(dir);
            if (!found) return -1;
        }
        used += 1 + len;
        p += len;
    }
    if (used >= cap) return -1;
    memcpy(out, built, used + 1);
    return 0;
}

static int open_path(const char *path, struct stat *st)
{
    char host[DU_FILE_ICON_PATH * 2];
    if (host_path(path, host, sizeof(host))) return -1;
    int fd = open(host, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    if (st && fstat(fd, st)) { close(fd); return -1; }
    return fd;
}

/* A small text or link file, whole (at most FI_LINK_BYTES). */
static uint8_t *read_small(const char *path, uint32_t *n)
{
    struct stat st;
    int fd = open_path(path, &st);
    if (fd < 0) return NULL;
    uint8_t *data = NULL;
    if (S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= (off_t)FI_LINK_BYTES && (data = malloc((size_t)st.st_size))) {
        size_t got = 0;
        while (got < (size_t)st.st_size) {
            ssize_t r = read(fd, data + got, (size_t)st.st_size - got);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            got += (size_t)r;
        }
        if (got != (size_t)st.st_size) { free(data); data = NULL; }
        else *n = (uint32_t)got;
    }
    close(fd);
    return data;
}

static const char *base_name(const char *path)
{ const char *b = strrchr(path, '/'); return b ? b + 1 : path; }
static const char *extension(const char *path)
{
    const char *b = base_name(path), *dot = strrchr(b, '.');
    return dot && dot != b ? dot + 1 : "";
}
static int ext_in(const char *ext, const char *const *list)
{
    return ciuki_reg_extension_in(ext, list);   /* fx-f9update round 5: the registry's folding (sdk/libreg/extfold.h) */
}
static const char *const own_types[] = {"exe", "com", "cpl", "scr", "icl", "ico", "cur", "ani", NULL}; /* Windows 98: .dll and .ocx keep the generic library icon */;
static const char *const link_types[] = {"lnk", "ciuki", NULL};

int du_file_icon_shortcut(const char *name)
{
    const char *ext = extension(name ? name : "");
    return ext_in(ext, link_types) || !strcasecmp(ext, "pif") || !strcasecmp(ext, "url");
}
/* ---- registered type icons (filesperf3) ----------------------------------------
 * Windows 98 reads a file type's icon from HKCR\<progid>\DefaultIcon (an extension's own
 * .ext\DefaultIcon overrides it here, as in fm_filetype_get). Only a DefaultIcon of "%1" (exefile,
 * icofile: "the file's own icon") makes the shell look at every file of the type; any other value is
 * the type's icon, extracted once and kept in the icon cache by type (Windows 98 Resource Kit,
 * wrkc26_4.htm: the icon cache holds the types' icons; wrkc31_3.htm: DefaultIcon names the file and
 * index of the type's icon). The answer per extension is kept here and dropped with the associations
 * (du_file_icons_invalidate), so a listing asks the registry once per extension, not once per file. */
enum { FI_TYPE_NONE, FI_TYPE_ICON, FI_TYPE_PER_FILE };
#define FI_TYPES 64u
static struct fi_type { char ext[16]; uint8_t used, kind; int32_t index; char icon[DU_FILE_ICON_PATH]; } fi_types[FI_TYPES];
static unsigned fi_type_next, fi_type_epoch;
static pthread_mutex_t fi_type_lock = PTHREAD_MUTEX_INITIALIZER;
static int type_query(const char *ext, char *icon, size_t cap)
{
    char key[400], cls[260];
    if (snprintf(key, sizeof(key), ".%s\\DefaultIcon", ext) < (int)sizeof(key) && !du_file_icon_registry(key, "", icon, (unsigned)cap) && icon[0]) return 1;
    if (snprintf(key, sizeof(key), ".%s", ext) < (int)sizeof(key) && !du_file_icon_registry(key, "", cls, sizeof(cls)) && cls[0] &&
        !strchr(cls, '\\') && !strchr(cls, '/')) {
        snprintf(key, sizeof(key), "%s\\DefaultIcon", cls);
        return !du_file_icon_registry(key, "", icon, (unsigned)cap) && icon[0];
    }
    return 0;
}
/* The kind of the extension's registered icon; FI_TYPE_ICON fills icon (the DefaultIcon location without
 * its index) and *index. */
static int type_icon(const char *ext, char *icon, size_t cap, int32_t *index)
{
    if (!du_file_icon_registry || !*ext || strlen(ext) >= sizeof(fi_types[0].ext)) return FI_TYPE_NONE;
    pthread_mutex_lock(&fi_type_lock);
    for (unsigned k = 0; k < FI_TYPES; k++) {
        struct fi_type *t = &fi_types[k];
        if (!t->used || strcasecmp(t->ext, ext)) continue;
        int kind = t->kind; if (icon && cap) snprintf(icon, cap, "%s", t->icon); if (index) *index = t->index;
        pthread_mutex_unlock(&fi_type_lock);
        return kind;
    }
    unsigned epoch = fi_type_epoch;
    pthread_mutex_unlock(&fi_type_lock);
    char *location = malloc(DU_FILE_ICON_PATH); int32_t at = 0; int kind = FI_TYPE_NONE;
    if (!location) return FI_TYPE_NONE;
    if (type_query(ext, location, DU_FILE_ICON_PATH)) {   /* the registry is asked outside the lock */
        iconx_location_split(location, &at);
        kind = !strcmp(location, "%1") ? FI_TYPE_PER_FILE : FI_TYPE_ICON;
    } else location[0] = 0;
    pthread_mutex_lock(&fi_type_lock);
    if (epoch == fi_type_epoch) {   /* not dropped meanwhile by an association change */
        struct fi_type *t = &fi_types[fi_type_next++ % FI_TYPES];
        snprintf(t->ext, sizeof(t->ext), "%s", ext); t->used = 1; t->kind = (uint8_t)kind; t->index = at;
        snprintf(t->icon, sizeof(t->icon), "%s", location);
    }
    pthread_mutex_unlock(&fi_type_lock);
    if (icon && cap) snprintf(icon, cap, "%s", location);
    if (index) *index = at;
    free(location);
    return kind;
}
static void types_forget(void)
{
    pthread_mutex_lock(&fi_type_lock);
    memset(fi_types, 0, sizeof(fi_types)); fi_type_next = 0; fi_type_epoch++;
    pthread_mutex_unlock(&fi_type_lock);
}
int du_file_icon_candidate(const char *name, int directory)
{
    if (directory) return 1;
    const char *ext = extension(name ? name : "");
    /* The resolver checks extensionless native programs for sidecar icons,
     * retaining the shared Tango map for built-ins. Other extensionless
     * files are harmless cache misses. Callers also submit executable files
     * with suffixes, using the listing's executable metadata.
     * filesperf3: a registered type is looked up per file only when its DefaultIcon is "%1". */
    if (!*ext || ext_in(ext, own_types) || ext_in(ext, link_types) || !strcasecmp(ext, "pif") || !strcasecmp(ext, "url")) return 1;
    return type_icon(ext, NULL, 0, NULL) == FI_TYPE_PER_FILE;
}
int du_file_icon_type_key(const char *name, char *key, size_t cap)
{
    const char *ext = extension(name ? name : "");
    if (!key || !cap || !*ext || ext_in(ext, own_types) || ext_in(ext, link_types) || !strcasecmp(ext, "pif") || !strcasecmp(ext, "url")) return 0;
    char icon[DU_FILE_ICON_PATH], file[DU_FILE_ICON_PATH]; int32_t index = 0;
    if (type_icon(ext, icon, sizeof(icon), &index) != FI_TYPE_ICON || du_file_icon_native(icon, "/", file, sizeof(file))) return 0;
    int n = snprintf(key, cap, "%s|%ld", file, (long)index);
    return n > 0 && (size_t)n < cap && (size_t)n < DU_FILE_ICON_KEY;
}
const uint32_t *du_file_icon_type(const char *name, unsigned size, unsigned flags)
{
    char key[DU_FILE_ICON_KEY];
    return du_file_icon_type_key(name, key, sizeof(key)) ? du_file_icon_flags(key, 0, size, flags & DU_FILE_ICON_LINK) : NULL;
}

/* /, or /mnt/<letter>: a medium's root, where AUTORUN.INF lives. */
static int drive_root(const char *path)
{ return !strcmp(path, "/") || (!strncmp(path, "/mnt/", 5) && path[5] && !path[6]); }

/* Windows 98 reads a folder's desktop.ini only when the folder is read-only
 * or system (PathMakeSystemFolder). */
static int custom_folder(const char *path)
{
#ifdef FI_ATTRIBUTES
    struct ciuki_file_info info;
    char host[DU_FILE_ICON_PATH * 2];
    if (host_path(path, host, sizeof(host)) || ciuki_file_info_get(host, &info)) return 0;
    return (info.attributes & (CIUKI_ATTR_READONLY | CIUKI_ATTR_SYSTEM)) != 0;
#else
    char host[DU_FILE_ICON_PATH * 2];
    struct stat st;
    if (host_path(path, host, sizeof(host)) || stat(host, &st)) return 0;
    return !(st.st_mode & 0200);   /* the host build's read-only mapping (apps/files/vfs.c) */
#endif
}

static void set_fallback(struct du_icon_source *s, const char *object)
{ snprintf(s->fallback, sizeof(s->fallback), "%s", object ? object : "type:unknown"); }

static int set_own(struct du_icon_source *s, const char *location, const char *base, int32_t index)
{
    if (du_file_icon_native(location, base, s->file, sizeof(s->file))) { s->file[0] = 0; return 0; }
    s->index = index; s->own = 1; s->resolved = 1;
    return 1;
}

static int resolve(const char *path, int directory, struct du_icon_source *out, unsigned depth);

/* scheme:... (apps/desktop/shell_link.h desk_target_url): a drive letter is a path. */
static int url(const char *s)
{
    if (!s || !((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z'))) return 0;
    for (unsigned i = 1; s[i] && i < 32; i++) {
        unsigned c = (unsigned char)s[i];
        if (c == ':') return i > 1 && s[i + 1];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')) return 0;
    }
    return 0;
}

/* What a shortcut's target shows: its own icon or its type, by name. */
static void target_icon(const char *target, const char *arguments, const char *link_folder, struct du_icon_source *out, unsigned depth)
{
    const char *t = target;
    if (url(t)) { set_fallback(out, "program:netsurf"); return; }
    char native[DU_FILE_ICON_PATH];
    if (du_file_icon_native(t, link_folder, native, sizeof(native))) { set_fallback(out, "type:executable"); return; }
    const char *name = base_name(native), *dot = strrchr(name, '.');
    if (!strcmp(native, "/Programs/dosbox") && arguments && arguments[0]) {
        set_fallback(out, "menu:game");
        return;
    }
    char tool[24];   /* fx-iconaudit: a Files disk tool shortcut shows the tool, not Files */
    if (!strcmp(native, "/Programs/files") && du_icon_disk_tool(arguments, tool, sizeof(tool))) {
        set_fallback(out, tool);
        return;
    }
    const char *collect = du_icon_collect_logs(native, arguments);   /* fx-startcollect: Collect logs, not Hardware Report */
    if (collect) {
        set_fallback(out, collect);
        return;
    }
    if (depth + 1 < FI_LINK_DEPTH) {
        struct du_icon_source *t_src = malloc(sizeof(*t_src));
        if (t_src) {
            resolve(native, -1, t_src, depth + 1);
            *out = *t_src;
            free(t_src);
            return;
        }
    }
    set_fallback(out, dot ? du_icon_file(name, 0, ext_in(dot + 1, own_types)) : "type:folder");
}

static int resolve(const char *path, int directory, struct du_icon_source *out, unsigned depth)
{
    memset(out, 0, sizeof(*out));
    char host[DU_FILE_ICON_PATH * 2];
    struct stat st;
    if (directory < 0) directory = !host_path(path, host, sizeof(host)) && !stat(host, &st) && S_ISDIR(st.st_mode);
    const char *name = base_name(path), *ext = extension(path);
    char folder[DU_FILE_ICON_PATH];
    if (directory) {
        set_fallback(out, "type:folder");
        uint8_t *data; uint32_t n = 0; char file[DU_FILE_ICON_PATH], ini[DU_FILE_ICON_PATH + 16]; int32_t index = 0;
        if (drive_root(path)) {
            snprintf(ini, sizeof(ini), "%s%sautorun.inf", path, path[1] ? "/" : "");
            if ((data = read_small(ini, &n))) {
                int found = iconx_autorun_inf(data, n, file, sizeof(file), &index);
                free(data);
                if (found && set_own(out, file, path, index)) return 1;
            }
        }
        if (custom_folder(path)) {
            snprintf(ini, sizeof(ini), "%s%sdesktop.ini", path, path[1] ? "/" : "");
            if ((data = read_small(ini, &n))) {
                int found = iconx_desktop_ini(data, n, file, sizeof(file), &index);
                free(data);
                if (found && set_own(out, file, path, index)) return 1;
            }
        }
        return 0;
    }
    parent_of(path, folder, sizeof(folder));
    if (!strncmp(path, "/Programs/", 10) && path[10]) {
        char object[64];
        snprintf(object, sizeof(object), "program:%.55s", name);
        int builtin = !strchr(path + 10, '/') && strcmp(du_icon_name(object), "application-x-executable");
        /* This runs on the icon worker. Read only the ELF magic; sidecars
         * never make a document or directory into a native program. */
        uint8_t magic[4];
        int regular = !host_path(path,host,sizeof(host)) && !stat(host,&st) && S_ISREG(st.st_mode);
        int fd = regular && !builtin ? open(host,O_RDONLY | O_CLOEXEC) : -1;
        int elf = fd >= 0 && pread(fd, magic, sizeof(magic), 0) == sizeof(magic) && !memcmp(magic, "\177ELF", 4);
        if (fd >= 0) close(fd);
        if (builtin || elf || (!*ext && regular)) {
            set_fallback(out, builtin || !strcmp(du_icon_name(object), "application-x-executable") ? object : "type:executable");
            out->resolved = regular;
            if (builtin || !elf) return 0;
            int n = snprintf(out->file, sizeof(out->file), "%s.ico", path);
            if (n > 0 && (size_t)n < sizeof(out->file) &&
                !host_path(out->file, host, sizeof(host)) && !stat(host, &st) &&
                S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= ICONX_READ_BUDGET) {
                out->own = 1;
                return 1;
            }
            out->file[0] = 0;
            return 0;
        }
    }
    if (ext_in(ext, own_types)) {
        set_fallback(out, du_icon_file(name, 0, strcasecmp(ext, "ico") && strcasecmp(ext, "cur") && strcasecmp(ext, "ani")));
        snprintf(out->file, sizeof(out->file), "%s", path);
        out->own = 1;
        out->resolved = !host_path(path, host, sizeof(host)) && !stat(host, &st);
        return 1;
    }
    if (ext_in(ext, link_types)) {
        set_fallback(out, "type:.lnk");
        uint32_t n = 0;
        uint8_t *data = read_small(path, &n);
        struct iconx_link *link = data ? malloc(sizeof(*link)) : NULL;
        int parsed = link && !iconx_link_parse(data, n, link);
        free(data);
        if (!parsed) { free(link); return 0; }
        if (link->target[0]) target_icon(link->target, link->arguments, folder, out, depth);
        out->resolved = 1;   /* the shortcut was read: its target's type is the default */
        /* IconLocation wins; the target's icon stays the fallback. */
        if (link->icon[0]) {
            char saved[sizeof(out->fallback)];
            snprintf(saved, sizeof(saved), "%s", out->fallback);
            if (set_own(out, link->icon, folder, link->icon_index)) snprintf(out->fallback, sizeof(out->fallback), "%s", saved);
        }
        free(link);
        return out->own;
    }
    if (!strcasecmp(ext, "pif")) {
        set_fallback(out, "type:executable");          /* the MS-DOS program icon */
        uint32_t n = 0;
        uint8_t *data = read_small(path, &n);
        char icon[DU_FILE_ICON_PATH], program[DU_FILE_ICON_PATH];
        int32_t index = 0;
        int named = data ? iconx_pif_parse(data, n, icon, sizeof(icon), &index, program, sizeof(program)) : -1;
        free(data);
        out->resolved = named >= 0;
        if (named > 0 && set_own(out, icon, folder, index)) return 1;
        char native[DU_FILE_ICON_PATH];
        if (named >= 0 && program[0] && depth + 1 < FI_LINK_DEPTH && !du_file_icon_native(program, folder, native, sizeof(native))) {
            const char *pe = extension(native);
            if (!strcasecmp(pe, "exe")) {            /* a Windows program's own icon; a DOS one has none */
                snprintf(out->file, sizeof(out->file), "%s", native);
                out->own = 1; out->index = 0;
                return 1;
            }
        }
        return 0;
    }
    if (!strcasecmp(ext, "url")) {
        set_fallback(out, "program:netsurf");
        uint32_t n = 0;
        uint8_t *data = read_small(path, &n);
        char icon[DU_FILE_ICON_PATH], value[32];
        int32_t index = 0;
        out->resolved = data != NULL;
        if (data && iconx_ini_get(data, n, "InternetShortcut", "IconFile", icon, sizeof(icon)) && icon[0]) {
            if (iconx_ini_get(data, n, "InternetShortcut", "IconIndex", value, sizeof(value))) {
                char probe[40] = "x,"; snprintf(probe + 2, sizeof(probe) - 2, "%s", value);
                iconx_location_split(probe, &index);
            }
            free(data);
            return set_own(out, icon, folder, index);
        }
        free(data);
        return 0;
    }
    set_fallback(out, du_icon_file(name, 0, 0));
    if (du_file_icon_registry && *ext) {   /* filesperf3: the extension's answer is kept (type_icon) */
        char icon[DU_FILE_ICON_PATH]; int32_t index = 0;
        int kind = type_icon(ext, icon, sizeof(icon), &index);
        if (kind == FI_TYPE_PER_FILE) return set_own(out, path, folder, index);
        if (kind == FI_TYPE_ICON) return set_own(out, icon, folder, index);
    }
    return 0;
}

int du_file_icon_resolve(const char *path, int directory, struct du_icon_source *out)
{
    if (!out) return -1;
    if (!path || path[0] != '/') { memset(out, 0, sizeof(*out)); set_fallback(out, "type:unknown"); return -1; }
    return resolve(path, directory, out, 0);
}

/* ---- extraction ---------------------------------------------------------------- */
static int fd_read(void *ctx, uint32_t offset, void *buffer, uint32_t bytes)
{
    int fd = *(const int *)ctx;
    uint8_t *p = buffer;
    while (bytes) {
        ssize_t r = pread(fd, p, bytes, (off_t)offset);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        p += r; offset += (uint32_t)r; bytes -= (uint32_t)r;
    }
    return 0;
}

static int extract(const char *file, int32_t index, const unsigned *sizes, uint32_t *const *argb, unsigned count, int *groups)
{
    struct stat st;
    if (!file || !sizes || !argb || !count) return -1;
    int fd = open_path(file, &st);
    if (fd < 0) return -1;
    struct iconx *x = S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 0x7fffffff ? malloc(sizeof(*x)) : NULL;
    int done = 0;
    if (x) {
        iconx_init(x, fd_read, &fd, (uint32_t)st.st_size);
        x->png = du_iconx_png;
        if (groups) *groups = iconx_count(x);
        for (unsigned k = 0; k < count; k++)
            if (!argb[k] || iconx_extract(x, index, sizes[k], argb[k])) break;
            else done++;
    }
    free(x);
    close(fd);
    return done == (int)count ? 0 : -1;
}

int du_file_icon_extract(const char *file, int32_t index, const unsigned *sizes, uint32_t *const *argb, unsigned count)
{ return extract(file, index, sizes, argb, count, NULL); }

int du_file_icon_load(const char *path, int directory, unsigned size, uint32_t *argb, struct du_icon_source *source)
{
    struct du_icon_source local, *s = source ? source : &local;
    if (du_file_icon_resolve(path, directory, s) <= 0) return 0;
    uint32_t *outs[1] = {argb};
    unsigned sizes[1] = {size};
    if (du_file_icon_extract(s->file, s->index, sizes, outs, 1)) { s->own = 0; return 0; }
    return 1;
}

/* ---- the cache --------------------------------------------------------------- */
static const unsigned slot_sizes[DU_FILE_ICON_SLOTS] = {16, 22, 32, 48};
enum { FI_QUEUED, FI_WORKING, FI_DONE };
struct fi_entry {
    char *key; uint32_t hash; int64_t mtime;
    int state, own, dead, resolved;
    int groups;
    int stale, warm, missed, dirty, from_cache;      /* stale: extract again, keep the pixels; warm: loaded from the persistent cache, not yet confirmed; missed: a lookup answered "not yet" */
    uint64_t asked_ns;                   /* the first miss of the current wait */
    char loc[DU_FILE_ICON_PATH]; int32_t loc_index;   /* the icon location the pixels came from (cache record) */
    unsigned want, have, redo;
    uint32_t *px[DU_FILE_ICON_SLOTS], *overlay[DU_FILE_ICON_SLOTS];
    char fallback[sizeof(((struct du_icon_source *)0)->fallback)];
    uint64_t used;
    struct fi_entry *next;              /* queue */
};
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed, completed;
    pthread_t thread;
    int running, stopping, async_requested;
    void (*wake)(void *); void *wake_ctx;
    struct fi_entry *entries[FI_CAP]; unsigned count;
    struct fi_entry *head, *tail;
    unsigned generation, retry;
    size_t bytes;
    struct du_file_icon_stats stats;
    struct fi_junk { uint32_t *p; size_t bytes; uint64_t when; struct fi_junk *next; } *junk;
    char cache_path[DU_FILE_ICON_PATH]; int cache_dirty; uint64_t cache_saved_ns;
    unsigned late_items, late_max_ms;
} C = {.lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER, .completed = PTHREAD_COND_INITIALIZER};

static unsigned keep_epoch;   /* bumped when the cache is emptied: remembered pixel pointers are then dead */
static uint32_t hash_key(const char *s)
{
    uint32_t h = 0x811c9dc5u;
    while (*s) h = (h ^ (uint8_t)*s++) * 0x01000193u;
    return h;
}
static int slot_of(unsigned size)
{
    for (int k = 0; k < DU_FILE_ICON_SLOTS; k++) if (slot_sizes[k] == size) return k;
    return -1;
}
static void entry_free(struct fi_entry *e)
{
    for (int k = 0; k < DU_FILE_ICON_SLOTS; k++) {
        if (e->px[k]) C.bytes -= (size_t)slot_sizes[k] * slot_sizes[k] * 4;
        if (e->overlay[k]) C.bytes -= (size_t)slot_sizes[k] * slot_sizes[k] * 4;
        free(e->px[k]); free(e->overlay[k]);
    }
    free(e->key); free(e);
}
/* A replaced buffer may still be on screen in a paint that obtained it: it is freed once the grace time passed. */
static void retire(uint32_t *p, size_t bytes, uint64_t now)
{
    if (!p) return;
    struct fi_junk *j = malloc(sizeof(*j));
    if (!j) return;   /* never free a possibly visible buffer: leak the few bytes instead */
    j->p = p; j->bytes = bytes; j->when = now; j->next = C.junk; C.junk = j;
}
static void reap(uint64_t now)
{
    struct fi_junk **link = &C.junk;
    while (*link) {
        struct fi_junk *j = *link;
        if (now - j->when >= FI_GRACE_NS) { *link = j->next; free(j->p); free(j); } else link = &j->next;
    }
}
/* Drop the least recently used finished entry idle for the grace time. */
static int evict(uint64_t now)
{
    int victim = -1;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *e = C.entries[k];
        if (e->state != FI_DONE || now - e->used < FI_GRACE_NS) continue;
        if (victim < 0 || e->used < C.entries[victim]->used) victim = (int)k;
    }
    if (victim < 0) return 0;
    entry_free(C.entries[victim]);
    C.entries[victim] = C.entries[--C.count];
    C.stats.evicted++;
    return 1;
}
static void enqueue(struct fi_entry *e)
{
    e->state = FI_QUEUED; e->next = NULL;
    if (C.tail) C.tail->next = e; else C.head = e;
    C.tail = e;
    C.stats.queued++;
    pthread_cond_signal(&C.changed);
}

/* Resolve and extract an entry's wanted sizes; called without the lock. */
static void work(const char *key, unsigned want, int *own, int *resolved, int *groups, char *fallback, size_t cap, uint32_t **px,
                 char *loc, size_t loc_cap, int32_t *loc_index)
{
    struct du_icon_source *s = malloc(sizeof(*s));
    *own = 0; *resolved = 0; *groups = 0; if (loc_cap) loc[0] = 0; *loc_index = 0;
    snprintf(fallback, cap, "type:unknown");
    if (!s) return;
    const char *bar = strchr(key, '|');
    if (bar) {                         /* an explicit location: file|index */
        size_t n = (size_t)(bar - key);
        memset(s, 0, sizeof(*s));
        if (n < sizeof(s->file)) { memcpy(s->file, key, n); s->file[n] = 0; s->index = (int32_t)strtol(bar + 1, NULL, 10); s->own = 1; }
        snprintf(s->fallback, sizeof(s->fallback), "%s", du_icon_file(base_name(s->file), 0, 1));
        s->resolved = 0;   /* an explicit resource without icons: the caller's own default */
    } else resolve(key, -1, s, 0);
    snprintf(fallback, cap, "%s", s->fallback);
    *resolved = s->resolved;
    if (s->own) {
        unsigned sizes[DU_FILE_ICON_SLOTS]; uint32_t *outs[DU_FILE_ICON_SLOTS]; unsigned n = 0;
        for (int k = 0; k < DU_FILE_ICON_SLOTS; k++) if (want & (1u << k)) {
            sizes[n] = slot_sizes[k]; outs[n] = px[k] = malloc((size_t)slot_sizes[k] * slot_sizes[k] * 4);
            if (!px[k]) { n = 0; break; }
            n++;
        }
        *own = n && !extract(s->file, s->index, sizes, outs, n, groups);
        if (*own) { snprintf(loc, loc_cap, "%s", s->file); *loc_index = s->index; }
        if (!*own) for (int k = 0; k < DU_FILE_ICON_SLOTS; k++) { free(px[k]); px[k] = NULL; }
    }
    free(s);
}

/* Publish a finished extraction into its entry; called with the lock. */
/* notify: the worker published (the generation tells the UI to repaint);
 * an extraction in line is seen by the very lookup that asked for it.
 * New pixels replace the old ones of the same size atomically; identical
 * pixels change nothing (no repaint). loc: the icon location they came from. */
static void publish(struct fi_entry *e, unsigned want, int own, int resolved, int groups, const char *fallback, uint32_t **px, int notify,
                    const char *loc, int32_t loc_index)
{
    uint64_t now = now_ns();
    int changed = !e->have;
    e->groups = groups;
    e->resolved = e->resolved || resolved;
    for (int k = 0; k < DU_FILE_ICON_SLOTS; k++) if (px[k]) {
        size_t bytes = (size_t)slot_sizes[k] * slot_sizes[k] * 4;
        if (!e->px[k]) { e->px[k] = px[k]; C.bytes += bytes; changed = 1; }
        else if (!memcmp(e->px[k], px[k], bytes)) free(px[k]);      /* the same icon again */
        else {
            retire(e->px[k], bytes, now); C.bytes -= bytes;
            if (e->overlay[k]) { retire(e->overlay[k], bytes, now); C.bytes -= bytes; e->overlay[k] = NULL; }
            e->px[k] = px[k]; C.bytes += bytes; changed = 1;
        }
    }
    /* An extraction that failed while the item had an icon keeps that icon (the file may be half written). */
    int keep_old = !own && e->own && e->have;
    if (!keep_old) {
        if (!e->have || e->own != own || (!own && strcmp(e->fallback, fallback))) changed = 1;
        e->own = own;
        if (!e->have || !own) snprintf(e->fallback, sizeof(e->fallback), "%s", fallback);
        if (own && loc) { snprintf(e->loc, sizeof(e->loc), "%s", loc); e->loc_index = loc_index; }
    }
    e->have |= want; e->state = FI_DONE; e->stale = 0; e->warm = 0;
    pthread_cond_broadcast(&C.completed);
    if (changed) { e->dirty = 1; C.cache_dirty = 1; if (notify) __atomic_add_fetch(&C.generation, 1, __ATOMIC_RELEASE); }
    if (e->missed && e->asked_ns) {
        uint64_t wait = (now - e->asked_ns) / 1000000ull;
        C.late_items++; if (wait > C.late_max_ms) C.late_max_ms = (unsigned)wait;
        C.stats.late++; if (wait > C.stats.late_max_ms) C.stats.late_max_ms = (uint32_t)wait;
    }
    e->missed = 0; e->asked_ns = 0;
    if (changed) C.stats.extracted++; else C.stats.confirmed++;   /* confirmed: looked at again, the same icon */
    if (!own) C.stats.defaults++;
}
/* No worker (tools, host harnesses, scripted gate runs): extract at once.
 * Called with the lock, which is released around the file I/O. */
static void work_here(struct fi_entry *e, unsigned want)
{
    uint32_t *px[DU_FILE_ICON_SLOTS] = {0};
    int own = 0, resolved = 0, groups = 0; int32_t loc_index = 0;
    char fallback[sizeof(e->fallback)], loc[DU_FILE_ICON_PATH], *key = strdup(e->key);
    e->state = FI_WORKING; e->redo = 0;
    pthread_mutex_unlock(&C.lock);
    loc[0] = 0;
    if (key) work(key, want, &own, &resolved, &groups, fallback, sizeof(fallback), px, loc, sizeof(loc), &loc_index);
    else snprintf(fallback, sizeof(fallback), "type:unknown");
    free(key);
    pthread_mutex_lock(&C.lock);
    publish(e, want, own, resolved, groups, fallback, px, 0, loc, loc_index);
}
static int cache_save_locked(void);   /* worker: the persistent cache, written outside the lock */
static void *worker(void *arg)
{
    desk_worker_role("file-icons");
    (void)arg;
    pthread_mutex_lock(&C.lock);
    for (;;) {
        while (!C.stopping && !C.head) {
            if (C.cache_dirty && C.cache_path[0]) {
                /* Idle after a change: rewrite the cache once it has been quiet for the debounce time. */
                struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += 2;
                if (pthread_cond_timedwait(&C.changed, &C.lock, &until) == ETIMEDOUT && !C.head && !C.stopping && C.cache_dirty) cache_save_locked();
            } else pthread_cond_wait(&C.changed, &C.lock);
        }
        if (C.stopping) break;
        struct fi_entry *e = C.head;
        C.head = e->next; if (!C.head) C.tail = NULL;
        e->state = FI_WORKING;
        unsigned want = (e->want & ~e->have) | e->redo;
        e->redo = 0;
        if (!want) { e->state = FI_DONE; pthread_cond_broadcast(&C.completed); continue; }
        char *key = strdup(e->key);
        pthread_mutex_unlock(&C.lock);
        uint32_t *px[DU_FILE_ICON_SLOTS] = {0};
        int own = 0, resolved = 0, groups = 0; int32_t loc_index = 0;
        char fallback[sizeof(e->fallback)], loc[DU_FILE_ICON_PATH];
        loc[0] = 0;
        if (key) work(key, want, &own, &resolved, &groups, fallback, sizeof(fallback), px, loc, sizeof(loc), &loc_index);
        else snprintf(fallback, sizeof(fallback), "type:unknown");
        free(key);
        pthread_mutex_lock(&C.lock);
        publish(e, want, own, resolved, groups, fallback, px, 1, loc, loc_index);
        reap(now_ns());
        int idle = !C.head;
        void (*wake)(void *) = C.wake; void *ctx = C.wake_ctx;
        pthread_mutex_unlock(&C.lock);
        if (idle && wake) wake(ctx);
        pthread_mutex_lock(&C.lock);
    }
    pthread_mutex_unlock(&C.lock);
    return NULL;
}

int du_file_icons_start(void (*wake)(void *), void *ctx)
{
    pthread_mutex_lock(&C.lock);
    C.async_requested=1;
    C.wake = wake; C.wake_ctx = ctx;
    int e = 0;
    if (!C.running) {
        C.stopping = 0;
        e = pthread_create(&C.thread, NULL, worker, NULL);
        if (!e) {
            C.running = 1;
            for (unsigned i=0;i<C.count;i++) if (!C.entries[i]->have) enqueue(C.entries[i]);
        }
    }
    pthread_mutex_unlock(&C.lock);
    return -e;
}

void du_file_icons_stop(void)
{
    pthread_mutex_lock(&C.lock);
    int running = C.running;
    C.stopping = 1; C.wake = NULL;
    pthread_cond_broadcast(&C.changed);
    pthread_mutex_unlock(&C.lock);
    if (running) pthread_join(C.thread, NULL);
    pthread_mutex_lock(&C.lock);
    C.running = 0; C.stopping = 0; C.async_requested=0;
    if (C.cache_dirty && C.cache_path[0]) cache_save_locked();
    for (unsigned k = 0; k < C.count; k++) entry_free(C.entries[k]);
    C.count = 0; C.head = C.tail = NULL;
    for (struct fi_junk *j = C.junk; j;) { struct fi_junk *next = j->next; free(j->p); free(j); j = next; }
    C.junk = NULL; C.late_items = C.late_max_ms = 0; C.cache_dirty = 0;
    __atomic_add_fetch(&keep_epoch, 1, __ATOMIC_RELEASE);
    memset(&C.stats, 0, sizeof(C.stats));
    pthread_mutex_unlock(&C.lock);
}

void du_file_icons_invalidate(void)
{
    types_forget();   /* filesperf3: the registered type icons are read again */
    /* Windows 98 refreshes the shell icon cache in place: every item keeps the icon it drew; each is resolved
     * and extracted again on its next lookup and the new pixels replace the old atomically. */
    pthread_mutex_lock(&C.lock);
    uint64_t now=now_ns();
    for(unsigned k=0;k<C.count;k++) { C.entries[k]->stale=1; C.entries[k]->used=now; }
    C.generation++; C.stats.invalidations++;
    void (*wake)(void *)=C.wake;void *ctx=C.wake_ctx;
    pthread_mutex_unlock(&C.lock);
    if(wake)wake(ctx);
}
/* fx-explorerperf round 2: a scoped refresh. Files used to call du_file_icons_invalidate on every listing (to notice
 * association edits), so every program icon of every visited folder was extracted again after each visit. Windows
 * refreshes its icon cache when told that something changed (SHChangeNotify: SHCNE_ASSOCCHANGED for file types,
 * SHCNE_UPDATEITEM / SHCNE_UPDATEIMAGE for one item; learn.microsoft.com, SHChangeNotify), not per folder shown.
 * A changed subject file is still noticed by its modification time at its next lookup (the cache key's mtime). */
static void invalidate_where(const char *ext, const char *path)
{
    if (ext) {
        pthread_mutex_lock(&fi_type_lock);
        for (unsigned k = 0; k < FI_TYPES; k++) if (fi_types[k].used && !strcasecmp(fi_types[k].ext, ext)) memset(&fi_types[k], 0, sizeof(fi_types[k]));
        fi_type_epoch++;   /* a query in flight for this type answers the old registration: it is not kept */
        pthread_mutex_unlock(&fi_type_lock);
    }
    pthread_mutex_lock(&C.lock);
    uint64_t now = now_ns(); unsigned marked = 0;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *e = C.entries[k];
        if (e->key[0] != '/') continue;   /* "<file>|<index>" type keys change with the registration itself */
        if (ext ? strcasecmp(extension(e->key), ext) : strcmp(e->key, path)) continue;
        e->stale = 1; e->used = now; marked++;
    }
    C.stats.scoped++; C.stats.scoped_entries += marked;
    if (marked || ext) C.generation++;   /* a type's rows show its icon again (its registered icon may have changed) */
    void (*wake)(void *) = C.wake; void *ctx = C.wake_ctx;
    pthread_mutex_unlock(&C.lock);
    if ((marked || ext) && wake) wake(ctx);
}
void du_file_icons_invalidate_type(const char *ext)
{
    if (!ext) return;
    if (*ext == '.') ext++;
    if (!*ext || strlen(ext) >= sizeof(fi_types[0].ext)) { du_file_icons_invalidate(); return; }   /* no slot could name it: all */
    invalidate_where(ext, NULL);
}
void du_file_icons_invalidate_path(const char *path)
{
    if (!path || path[0] != '/') return;
    invalidate_where(NULL, path);   /* the key a lookup used: the item's path as its owner names it */
}

unsigned du_file_icons_generation(void)
{ return __atomic_load_n(&C.generation,__ATOMIC_ACQUIRE); }
unsigned du_file_icons_take_retry(void)
{ return du_mailbox_take_retry(&C.retry); }
int du_file_icons_lock_free(void)
{
    if (pthread_mutex_trylock(&C.lock)) return 0;
    pthread_mutex_unlock(&C.lock); return 1;
}

void du_file_icons_snapshot(struct du_file_icon_stats *out)
{
    pthread_mutex_lock(&C.lock);
    if (out) { *out = C.stats; out->entries = C.count; out->bytes = (uint32_t)C.bytes; }
    pthread_mutex_unlock(&C.lock);
}

/* The Windows shortcut overlay: the link emblem in the lower-left corner,
 * half the icon's size (area-averaged from the 16 or 32 px emblem). */
static void overlay(const uint32_t *src, uint32_t *dst, unsigned size)
{
    memcpy(dst, src, (size_t)size * size * 4);
    unsigned badge = size / 2 < 8 ? 8 : size / 2, from = badge > 16 ? 32 : 16;
    const uint32_t *arrow = du_icon_argb(du_icon_name("emblem:symlink"), from);
    if (!arrow) return;
    for (unsigned y = 0; y < badge; y++) for (unsigned x = 0; x < badge; x++) {
        uint32_t a = 0, r = 0, g = 0, b = 0, n = 0;
        for (unsigned yy = y * from / badge; yy < (y + 1) * from / badge; yy++)
            for (unsigned xx = x * from / badge; xx < (x + 1) * from / badge; xx++) {
                uint32_t p = arrow[yy * from + xx], pa = p >> 24;
                a += pa; r += (p >> 16 & 255) * pa; g += (p >> 8 & 255) * pa; b += (p & 255) * pa; n++;
            }
        if (!n || !a) continue;
        uint32_t sa = (a + n / 2) / n, sr = (r + a / 2) / a, sg = (g + a / 2) / a, sb = (b + a / 2) / a;
        uint32_t *d = &dst[(size - badge + y) * size + x], da = *d >> 24;
        uint32_t oa = sa + da * (255 - sa) / 255;
        if (!oa) continue;
        uint32_t out = 0, src_c[3] = {sr, sg, sb};
        for (unsigned c = 0; c < 3; c++) {
            uint32_t t = (*d >> (16 - 8 * c)) & 255;
            out |= ((src_c[c] * sa + t * da * (255 - sa) / 255) / oa) << (16 - 8 * c);
        }
        *d = oa << 24 | out;
    }
}

/* Queue or run an extraction of e (finished, state FI_DONE) for the sizes of want; called with the lock. */
static void dispatch(struct fi_entry *e, unsigned want)
{
    e->redo |= want;
    if (C.running) enqueue(e);
    else if (!C.async_requested) { unsigned redo = e->redo; work_here(e, redo); }
}

const uint32_t *du_file_icon_flags(const char *key, int64_t mtime, unsigned size, unsigned flags)
{
    int slot = slot_of(size);
    if (!key || key[0] != '/' || slot < 0 || strlen(key) >= DU_FILE_ICON_KEY) return NULL;
    uint32_t h = hash_key(key);
    uint64_t now = now_ns();
    const uint32_t *result = NULL;
    /* The worker holds the lock for a publication or a copy of one entry: a few microseconds. Try a few
     * times before answering "not now" (the caller keeps the icon it drew and is asked to repaint). */
    for (unsigned tries = 0; pthread_mutex_trylock(&C.lock); tries++) {
        if (tries >= 3) { if (du_mailbox_trylock(&C.lock,&C.retry)) return NULL; break; }
        icon_nap(40000);
    }
    reap(now);
    C.stats.lookups++;
    struct fi_entry *e = NULL;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *c = C.entries[k];
        if (c->hash == h && !c->dead && !strcmp(c->key, key)) { e = c; break; }
    }
    if (e && e->state == FI_DONE) {
        /* Keep what is shown; look again in the background when the subject changed, the associations were
         * invalidated or the entry came from the persistent cache without a time to confirm it. */
        int changed = mtime && e->mtime != mtime;
        if (e->warm && mtime && !changed) e->warm = 0;           /* the cached icon is of this very file */
        else if (changed || e->stale || e->warm) {
            if (changed) { e->mtime = mtime; C.stats.stale++; }
            e->stale = 0; e->warm = 0;
            dispatch(e, e->have | (1u << slot));
        }
    }
    if (!e) {
        if (C.count == FI_CAP || C.bytes > FI_BYTES) evict(now);
        if (C.count == FI_CAP || !(e = calloc(1, sizeof(*e))) || !(e->key = strdup(key))) {
            if (e) free(e);
            C.stats.refused++;
            pthread_mutex_unlock(&C.lock);
            return NULL;
        }
        e->hash = h; e->mtime = mtime; e->used = now; e->state = FI_DONE;
        e->want = 1u << slot | (1u << 0) | (1u << 2);   /* the asked size, 16 and 32 together */
        C.entries[C.count++] = e;
        if (C.running) enqueue(e);
        else if (!C.async_requested) work_here(e, e->want);
    }
    e->used = now;
    if (e->state == FI_DONE && e->own && !(e->have & (1u << slot))) {
        e->want |= 1u << slot;
        dispatch(e, 1u << slot);
    }
    if (e->own && e->px[slot]) result = e->px[slot];   /* also while it is being extracted again */
    else if (!e->own && e->have && e->resolved && (flags & DU_FILE_ICON_DEFAULT))
        result = du_icon_argb(du_icon_name(e->fallback), size);
    if (result && (flags & DU_FILE_ICON_LINK)) {
        if (!e->overlay[slot] && (e->overlay[slot] = malloc((size_t)size * size * 4))) {
            overlay(result, e->overlay[slot], size);
            C.bytes += (size_t)size * size * 4;
        }
        result = e->overlay[slot];
    }
    if (result) { C.stats.hits++; if (e->from_cache) C.stats.warm_hits++; }
    else if (!e->have || e->state != FI_DONE) {
        /* "Not yet": the item draws its default now. The wait is logged when the icon arrives. */
        if (!e->missed) { e->missed = 1; e->asked_ns = now; }
    }
    pthread_mutex_unlock(&C.lock);
    return result;
}

const uint32_t *du_file_icon_cached(const char *key, int64_t mtime, unsigned size)
{
    int slot=slot_of(size);
    if (!key || slot<0 || du_mailbox_trylock(&C.lock,&C.retry)) return NULL;
    const uint32_t *px=NULL;
    for (unsigned k=0;k<C.count;k++) {
        struct fi_entry *e=C.entries[k];
        if (!e->dead && !e->stale && e->state==FI_DONE && (!mtime || e->mtime==mtime) &&
            !strcmp(e->key,key)) { if (e->own) px=e->px[slot]; e->used=now_ns(); break; }
    }
    pthread_mutex_unlock(&C.lock);
    return px;
}

const uint32_t *du_file_icon(const char *key, int64_t mtime, unsigned size)
{ return du_file_icon_flags(key, mtime, size, DU_FILE_ICON_DEFAULT); }

int du_file_icon_groups(const char *key)
{
    if (!key || key[0]!='/' || strlen(key)>=DU_FILE_ICON_KEY) return 0;
    /* A metadata lookup shares the preview's queue entry and read budget. */
    (void)du_file_icon_flags(key, 0, 32, 0);
    int groups = -1;
    if (du_mailbox_trylock(&C.lock,&C.retry)) return -1;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *e = C.entries[k];
        if (!e->dead && !strcmp(e->key, key) && e->have) { groups = e->groups < 0 ? 0 : e->groups; break; }
    }
    pthread_mutex_unlock(&C.lock);
    return groups;
}

int du_file_icon_fallback(const char *key, char *out, size_t cap)
{
    if (!key || !out || !cap) return -1;
    uint32_t h = hash_key(key);
    int found = -1;
    if (du_mailbox_trylock(&C.lock,&C.retry)) return -1;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *c = C.entries[k];
        if (c->hash == h && !c->dead && !strcmp(c->key, key) && c->have) {
            snprintf(out, cap, "%s", c->fallback); found = c->own; break;
        }
    }
    pthread_mutex_unlock(&C.lock);
    return found;
}

/* fx-areafix item 6: the icon location the cached pixels of `key` came from ("<file>,<index>"), without I/O:
 * 1 own location, 0 the key shows a default (no location), -1 unknown (not cached yet, or the cache is busy). */
int du_file_icon_location(const char *key, char *out, size_t cap)
{
    if (!key || !out || !cap) return -1;
    out[0] = 0;
    uint32_t h = hash_key(key);
    int found = -1;
    if (du_mailbox_trylock(&C.lock,&C.retry)) return -1;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *c = C.entries[k];
        if (c->hash == h && !c->dead && !strcmp(c->key, key) && c->have) {
            found = c->own && c->loc[0];
            if (found) snprintf(out, cap, "%s,%d", c->loc, (int)c->loc_index);
            break;
        }
    }
    pthread_mutex_unlock(&C.lock);
    return found;
}

/* ---- warm extraction, persistent cache, late log ------------------------------------ */
/* Extract the sizes of mask (bits of the 16, 22, 32, 48 slots) on the CALLING thread, off the UI: a list is
 * made complete before it is shown. 1 when the entry has them, 0 when another thread is extracting it (the
 * lookup will find it ready) or nothing could be stored. A cached entry is never extracted again here. */
int du_file_icon_warm(const char *key, int64_t mtime, unsigned mask)
{
    mask &= (1u << DU_FILE_ICON_SLOTS) - 1;
    if (!key || key[0] != '/' || !mask || strlen(key) >= DU_FILE_ICON_KEY) return 0;
    uint32_t h = hash_key(key);
    uint64_t now = now_ns();
    pthread_mutex_lock(&C.lock);
    reap(now);
    struct fi_entry *e = NULL;
    for (unsigned k = 0; k < C.count; k++) {
        struct fi_entry *c = C.entries[k];
        if (c->hash == h && !c->dead && !strcmp(c->key, key)) { e = c; break; }
    }
    if (!e) {
        if (C.count == FI_CAP || C.bytes > FI_BYTES) evict(now);
        if (C.count == FI_CAP || !(e = calloc(1, sizeof(*e))) || !(e->key = strdup(key))) {
            if (e) free(e);
            C.stats.refused++; pthread_mutex_unlock(&C.lock); return 0;
        }
        e->hash = h; e->mtime = mtime; e->used = now; e->state = FI_DONE; e->want = mask;
        C.entries[C.count++] = e;
    }
    if (e->state != FI_DONE) { pthread_mutex_unlock(&C.lock); return 0; }
    if (mtime && e->mtime != mtime && !e->warm) { e->mtime = mtime; e->redo |= e->have; C.stats.stale++; }
    else if (mtime && e->warm) { if (e->mtime != mtime) e->redo |= e->have; e->mtime = mtime; }
    if (e->stale) { e->redo |= e->have; e->stale = 0; }
    unsigned want = (mask & ~e->have) | e->redo;
    if (e->have && !e->own && e->resolved && !e->redo) want = 0;     /* a default is complete */
    if (!want) { e->used = now; if (mtime && e->warm && e->mtime == mtime) e->warm = 0; pthread_mutex_unlock(&C.lock); return 1; }
    e->want |= mask; e->redo = 0; e->state = FI_WORKING; e->used = now;
    char *copy = strdup(e->key);
    pthread_mutex_unlock(&C.lock);
    uint32_t *px[DU_FILE_ICON_SLOTS] = {0};
    int own = 0, resolved = 0, groups = 0; int32_t loc_index = 0;
    char fallback[sizeof(e->fallback)], loc[DU_FILE_ICON_PATH];
    loc[0] = 0;
    if (copy) work(copy, want, &own, &resolved, &groups, fallback, sizeof(fallback), px, loc, sizeof(loc), &loc_index);
    else snprintf(fallback, sizeof(fallback), "type:unknown");
    free(copy);
    pthread_mutex_lock(&C.lock);
    publish(e, want, own, resolved, groups, fallback, px, 1, loc, loc_index);
    pthread_mutex_unlock(&C.lock);
    return 1;
}

/* A worker may join another resident window's extraction. Never keep an
 * entry pointer across a wait: eviction/invalidation may replace it. The
 * bounded wait checks navigation cancellation even when I/O is still held. */
int du_file_icon_warm_wait(const char *key, int64_t mtime, unsigned mask,
                          int (*cancelled)(void *), void *ctx)
{
    mask &= (1u<<DU_FILE_ICON_SLOTS)-1;
    if (!key || key[0]!='/' || !mask || strlen(key)>=DU_FILE_ICON_KEY) return 0;
    for (;;) {
        if (cancelled && cancelled(ctx)) return -ECANCELED;
        int ready=du_file_icon_warm(key,mtime,mask);
        if (cancelled && cancelled(ctx)) return -ECANCELED;
        if (ready) return 1;
        pthread_mutex_lock(&C.lock);
        int found=0, pending=0;
        for (unsigned k=0;k<C.count;k++) {
            struct fi_entry *e=C.entries[k];
            if (!e->dead && !strcmp(e->key,key)) { found=1; pending=e->state!=FI_DONE; break; }
        }
        if (pending) {
            struct timespec until; clock_gettime(CLOCK_REALTIME,&until);
            until.tv_nsec+=10000000;
            if (until.tv_nsec>=1000000000) { until.tv_nsec-=1000000000; until.tv_sec++; }
            (void)pthread_cond_timedwait(&C.completed,&C.lock,&until);
        }
        pthread_mutex_unlock(&C.lock);
        if (!found) return 0;
    }
}

/* Items that waited for an icon (a lookup answered "not yet") since the last call, and the longest wait. */
unsigned du_file_icons_late(unsigned *max_ms)
{
    if (max_ms) *max_ms = 0;
    if (du_mailbox_trylock(&C.lock,&C.retry)) return 0;   /* UI thread: never wait; the next tick asks again */
    unsigned n = C.late_items;
    if (max_ms) *max_ms = C.late_max_ms;
    C.late_items = C.late_max_ms = 0;
    pthread_mutex_unlock(&C.lock);
    return n;
}

/* The persistent cache (Windows 98's ShellIconCache). One record: magic, version, count, the record's
 * length (version 2), then per entry the path, the subject's mtime, the icon location (file and index)
 * the pixels came from, the resolved default object and the pixels of the extracted sizes; a trailing
 * FNV-1a over everything before it. Anything wrong with the record leaves the cache cold.
 * fx-w32fix round 4 (lead decision 1): the worker overwrites the file in place (no temporary file, no
 * rename, no truncation: each of those costs FAT device flushes, section 2 of
 * docs/validation/fx-w32fix.md). The file may therefore be longer than its record: the bytes after the
 * record's length are a longer earlier cache's tail and are ignored. A cut write leaves a record whose
 * checksum fails, and the cache is rebuilt, as Windows 98 rebuilds its icon cache (Resource Kit ch. 26).
 * Version 1 files (the whole file is the record) are still read. */
#define FI_MAGIC "CIUKICIC"
#define FI_VERSION 2u
#define FI_HEADER 20u                   /* version 2: magic, version, count, record length */
#define FI_FILE_MAX ((off_t)FI_BYTES + (1 << 20))
static void put32(uint8_t **p, uint32_t v) { for (int i = 0; i < 4; i++) *(*p)++ = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t **p, uint64_t v) { put32(p, (uint32_t)v); put32(p, (uint32_t)(v >> 32)); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t fnv_bytes(const uint8_t *p, size_t n)
{ uint32_t h = 0x811c9dc5u; while (n--) h = (h ^ *p++) * 0x01000193u; return h; }
static int cache_host_path(const char *path, char *out, size_t cap)
{ int n = snprintf(out, cap, "%s%s", root, path); return n < 0 || (size_t)n >= cap ? -1 : 0; }

/* A growing output buffer for the cache file. */
struct fi_out { uint8_t *p; size_t n, cap; int bad; };
static uint8_t *out_room(struct fi_out *o, size_t need)
{
    if (o->bad) return NULL;
    if (o->n + need > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 65536;
        while (cap < o->n + need) cap *= 2;
        uint8_t *q = realloc(o->p, cap);
        if (!q) { o->bad = 1; return NULL; }
        o->p = q; o->cap = cap;
    }
    return o->p + o->n;
}
/* One entry's record, with the lock held; 1 when it was written. */
static int cache_record(struct fi_out *o, const struct fi_entry *e)
{
    if (e->dead || e->state != FI_DONE || !e->have || (!e->own && !e->resolved)) return 0;
    uint32_t mask = 0; size_t pixels = 0;
    if (e->own) for (int s = 0; s < DU_FILE_ICON_SLOTS; s++) if (e->px[s]) { mask |= 1u << s; pixels += (size_t)slot_sizes[s] * slot_sizes[s] * 4; }
    size_t kl = strlen(e->key), ll = strlen(e->loc), fl = strlen(e->fallback);
    uint8_t *p = out_room(o, 28 + kl + ll + fl + pixels);
    if (!p) return 0;
    uint8_t *start = p;
    put32(&p, (uint32_t)kl); put64(&p, (uint64_t)e->mtime);
    put32(&p, (uint32_t)ll); put32(&p, (uint32_t)e->loc_index);
    put32(&p, (uint32_t)fl); put32(&p, mask | (e->own ? 0x100u : 0) | (e->resolved ? 0x200u : 0));
    memcpy(p, e->key, kl); p += kl; memcpy(p, e->loc, ll); p += ll; memcpy(p, e->fallback, fl); p += fl;
    for (int s = 0; s < DU_FILE_ICON_SLOTS; s++) if (mask & (1u << s)) {
        size_t n = (size_t)slot_sizes[s] * slot_sizes[s];
        for (size_t i = 0; i < n; i++) put32(&p, e->px[s][i]);
    }
    o->n += (size_t)(p - start);
    return 1;
}
/* Write the cache in place (fx-w32fix round 4). Called with the lock, which is released: the entries
 * are copied one at a time, each under the lock for the few microseconds its copy takes, so that a lookup
 * of the UI never waits for the whole cache; the file I/O runs with no lock. */
static int cache_write(const char *host, const uint8_t *p, size_t n)
{
    int fd = open(host, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int r = 0;
    for (size_t at = 0; !r && at < n;) {
        ssize_t k = write(fd, p + at, n - at);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) r = -1; else at += (size_t)k;
    }
    /* A tail the loader would refuse (the file past its size limit) goes; never on the usual path. */
    struct stat st;
    if (!r && !fstat(fd, &st) && st.st_size > FI_FILE_MAX && ftruncate(fd, (off_t)n)) r = -1;
    if (close(fd)) r = -1;
    return r;
}
static int cache_save_locked(void)
{
    char path[DU_FILE_ICON_PATH]; snprintf(path, sizeof(path), "%s", C.cache_path);
    C.cache_dirty = 0;
    struct fi_out o = {0};
    uint8_t *head = out_room(&o, FI_HEADER);
    if (!head) { pthread_mutex_unlock(&C.lock); pthread_mutex_lock(&C.lock); return -1; }
    memcpy(head, FI_MAGIC, 8); { uint8_t *q = head + 8; put32(&q, FI_VERSION); put32(&q, 0); put32(&q, 0); }
    o.n = FI_HEADER;
    unsigned count = 0;
    for (unsigned k = 0;; k++) {
        if (k >= C.count) break;
        count += (unsigned)cache_record(&o, C.entries[k]);
        pthread_mutex_unlock(&C.lock);     /* between entries: a waiting lookup goes first */
        icon_nap(0);
        pthread_mutex_lock(&C.lock);
    }
    pthread_mutex_unlock(&C.lock);
    int r = -1;
    uint8_t *tail = out_room(&o, 4);
    if (tail && o.n + 4 <= UINT32_MAX) {
        uint8_t *c = o.p + 12; put32(&c, count); put32(&c, (uint32_t)(o.n + 4));
        put32(&tail, fnv_bytes(o.p, o.n));
        o.n += 4;
        char host[DU_FILE_ICON_PATH * 2 + 8];
        if (!cache_host_path(path, host, sizeof(host))) r = cache_write(host, o.p, o.n);
    }
    free(o.p);
    pthread_mutex_lock(&C.lock);
    if (r) fprintf(stderr, "[desktop] icon-cache save failed (%s)\n", path); else C.cache_saved_ns = now_ns();   /* a failure waits for the next change: no retry loop */
    return r;
}
int du_file_icons_cache_save(void)
{
    pthread_mutex_lock(&C.lock);
    int r = C.cache_path[0] ? cache_save_locked() : -1;
    pthread_mutex_unlock(&C.lock);
    return r;
}

/* Read the cache file at session start. Entries become finished and warm: each is confirmed by the mtime of
 * its first lookup, or looked at again once in the background when the caller has no time. Returns the
 * number of entries loaded, or -1 (a missing or damaged file: the cache starts cold). */
int du_file_icons_cache_load(const char *path)
{
    if (!path || path[0] != '/' || strlen(path) >= DU_FILE_ICON_PATH) return -1;
    pthread_mutex_lock(&C.lock);
    snprintf(C.cache_path, sizeof(C.cache_path), "%s", path);
    pthread_mutex_unlock(&C.lock);
    char host[DU_FILE_ICON_PATH * 2 + 8];
    if (cache_host_path(path, host, sizeof(host))) return -1;
    FILE *f = fopen(host, "rb");
    if (!f) return -1;
    struct stat st;
    if (fstat(fileno(f), &st) || st.st_size < 20 || st.st_size > FI_FILE_MAX) { fclose(f); return -1; }
    size_t n = (size_t)st.st_size;
    uint8_t *data = malloc(n);
    if (!data || fread(data, 1, n, f) != n) { fclose(f); free(data); return -1; }
    fclose(f);
    int loaded = -1;
    /* The record: the whole file (version 1) or its declared length (version 2, a file overwritten in place). */
    uint32_t version = get32(data + 8);
    size_t header = version == 1 ? 16 : FI_HEADER, record = version == 1 ? n : get32(data + 16);
    if (memcmp(data, FI_MAGIC, 8) || (version != 1 && version != FI_VERSION) || record < header + 4 || record > n ||
        get32(data + record - 4) != fnv_bytes(data, record - 4)) { free(data); return -1; }
    uint32_t count = get32(data + 12);
    const uint8_t *p = data + header, *end = data + record - 4;
    pthread_mutex_lock(&C.lock);
    uint64_t now = now_ns();
    loaded = 0;
    for (uint32_t i = 0; i < count && C.count < FI_CAP; i++) {
        if ((size_t)(end - p) < 28) break;
        uint32_t kl = get32(p), ll = get32(p + 12), fl = get32(p + 20), flags = get32(p + 24);
        int64_t mtime = (int64_t)((uint64_t)get32(p + 4) | (uint64_t)get32(p + 8) << 32);
        int32_t index = (int32_t)get32(p + 16);
        p += 28;
        if (kl >= DU_FILE_ICON_KEY || ll >= DU_FILE_ICON_PATH || fl >= sizeof(((struct fi_entry *)0)->fallback) || (size_t)(end - p) < (size_t)kl + ll + fl) break;
        size_t pixels = 0;
        for (int s = 0; s < DU_FILE_ICON_SLOTS; s++) if (flags & (1u << s)) pixels += (size_t)slot_sizes[s] * slot_sizes[s] * 4;
        if ((size_t)(end - p) < (size_t)kl + ll + fl + pixels) break;
        struct fi_entry *e = calloc(1, sizeof(*e));
        if (!e) break;
        e->key = malloc(kl + 1);
        if (!e->key) { free(e); break; }
        memcpy(e->key, p, kl); e->key[kl] = 0; p += kl;
        memcpy(e->loc, p, ll); e->loc[ll] = 0; p += ll;
        memcpy(e->fallback, p, fl); e->fallback[fl] = 0; p += fl;
        e->hash = hash_key(e->key); e->mtime = mtime; e->loc_index = index;
        e->own = (flags & 0x100u) != 0; e->resolved = (flags & 0x200u) != 0;
        int ok = 1;
        for (int s = 0; s < DU_FILE_ICON_SLOTS && ok; s++) if (flags & (1u << s)) {
            size_t cells = (size_t)slot_sizes[s] * slot_sizes[s];
            e->px[s] = malloc(cells * 4);
            if (!e->px[s]) { ok = 0; break; }
            for (size_t c = 0; c < cells; c++) e->px[s][c] = get32(p + c * 4);
            p += cells * 4; C.bytes += cells * 4; e->have |= 1u << s;
        }
        if (!ok || C.bytes > FI_BYTES) { entry_free(e); break; }
        if (!e->own) e->have = 0x5;                         /* a default: 16 and 32 stand for "resolved" */
        e->want = e->have; e->state = FI_DONE; e->warm = 1; e->from_cache = 1; e->used = now;
        C.entries[C.count++] = e; loaded++;
    }
    C.stats.loaded = (uint32_t)loaded;
    pthread_mutex_unlock(&C.lock);
    free(data);
    return loaded;
}

/* The icon last drawn for a key: a lookup that cannot answer (the cache lock is held by the worker for a
 * publication, or the entry is being extracted again) leaves the item with the icon it had. UI thread only,
 * so no lock; a remembered pointer is used for FI_KEEP_NS after its last confirmation, well inside the grace
 * time of a retired or evicted buffer (FI_GRACE_NS). */
#define FI_KEEP_SLOTS 256u
#define FI_KEEP_NS 2000000000ull
static struct fi_keep { uint32_t hash; unsigned size, flags, epoch; const uint32_t *px; uint64_t seen; char key[DU_FILE_ICON_KEY]; } keeps[FI_KEEP_SLOTS];
const uint32_t *du_file_icon_keep(const char *key, int64_t mtime, unsigned size, unsigned flags)
{
    const uint32_t *px = du_file_icon_flags(key, mtime, size, flags);
    if (!key || key[0] != '/' || strlen(key) >= DU_FILE_ICON_KEY) return px;
    uint32_t h = hash_key(key) ^ size * 0x9e3779b1u ^ flags * 0x85ebca6bu;
    struct fi_keep *k = &keeps[h % FI_KEEP_SLOTS];
    uint64_t now = now_ns();
    unsigned epoch = __atomic_load_n(&keep_epoch, __ATOMIC_ACQUIRE);
    int same = k->hash == h && k->size == size && k->flags == flags && k->epoch == epoch && !strcmp(k->key, key);
    if (px) {
        if (!same) { k->hash = h; k->size = size; k->flags = flags; k->epoch = epoch; snprintf(k->key, sizeof(k->key), "%s", key); }
        k->px = px; k->seen = now;
        return px;
    }
    if (same && k->px && now - k->seen < FI_KEEP_NS) return k->px;
    return NULL;
}
