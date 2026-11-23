/* SPDX-License-Identifier: MIT
 * Mail and News local store (NW-9). Folder names follow Outlook Express 5
 * (Inbox, Outbox, Sent Items, Deleted Items, Drafts); messages are plain
 * RFC 5322 files so they can be opened, copied and attached as .eml. */
#include "store.h"
#include "mime.h"
#include <dirent.h>
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>   /* EPROTO and the other network errno values of the ABI */
#endif
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../libdeskui/publish.h"

const char *const mail_standard_folders[MAIL_STANDARD] = {"Inbox", "Outbox", "Sent Items", "Deleted Items", "Drafts"}; /* l10n-ignore: on-disk names */
#define ACCOUNTS_HEADER "CiukiOS Mail Accounts 3\n"   /* l10n-ignore; version 2 adds security and IMAP, 3 Secure Password Authentication */
#define ACCOUNTS_HEADER_V2 "CiukiOS Mail Accounts 2\n"   /* l10n-ignore */
#define ACCOUNTS_HEADER_V1 "CiukiOS Mail Accounts 1\n"   /* l10n-ignore */

static int name_ok(const char *s, size_t max, int group)
{
    size_t n = strlen(s);
    if (!n || n >= max || !strcmp(s, ".") || !strcmp(s, "..") || s[0] == '.' ) return 0;
    for (const unsigned char *p = (const void *)s; *p; p++) {
        if (*p < 32 || *p == 127 || *p == '/' || *p == '\\' || *p == '\t') return 0;
        if (group && !((*p | 32) >= 'a' && (*p | 32) <= 'z') && !(*p >= '0' && *p <= '9') && !strchr(".+_-", *p)) return 0;
    }
    return 1;
}
static int cmp_names(const void *a, const void *b) { return strcasecmp(a, b); }
static int reserved(const char *name) { return !strcmp(name, "News") || !strcmp(name, "IMAP"); }   /* l10n-ignore: on-disk names */
int store_valid_folder(const char *f)
{
    int imap = !strncmp(f, "IMAP/", 5);                          /* IMAP/<account>/<mailbox, store_imap_encode> */
    if (strncmp(f, "News/", 5) && !imap) return name_ok(f, MAIL_FOLDER_NAME, 0) && !reserved(f);
    const char *a = f + 5, *slash = strchr(a, '/');
    if (!slash || (size_t)(slash - a) >= 16) return 0;
    char id[16]; memcpy(id, a, (size_t)(slash - a)); id[slash - a] = 0;
    return name_ok(id, 16, 1) && name_ok(slash + 1, 128, !imap);
}
int store_imap_encode(const char *mailbox, char *out, size_t cap)
{
    size_t o = 0;
    for (const unsigned char *p = (const void *)mailbox; *p; p++) {
        int escape = *p < 32 || *p == 127 || *p == '/' || *p == '\\' || *p == '%' || *p == '\t' || (p == (const void *)mailbox && *p == '.');
        if (o + (escape ? 3 : 1) >= cap) return -ENAMETOOLONG;
        if (escape) o += (size_t)snprintf(out + o, cap - o, "%%%02X", *p); else out[o++] = (char)*p;
    }
    if (!o) return -EINVAL;
    out[o] = 0; return 0;
}
int store_imap_decode(const char *name, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *p = name; *p; p++) {
        if (o + 1 >= cap) return -ENAMETOOLONG;
        unsigned v;
        if (*p == '%') { if (sscanf(p + 1, "%2x", &v) != 1 || !p[1] || !p[2]) return -EINVAL; out[o++] = (char)v; p += 2; }
        else out[o++] = *p;
    }
    out[o] = 0; return 0;
}
int store_imap_folders(const struct mail_store *s, const char *account, char names[][128], unsigned cap)
{
    char dir[512]; if (!name_ok(account, 16, 1)) return -EINVAL;
    if (snprintf(dir, sizeof(dir), "%s/IMAP/%s", s->root, account) >= (int)sizeof(dir)) return -ENAMETOOLONG;   /* l10n-ignore: on-disk names */
    DIR *d = opendir(dir); if (!d) return errno == ENOENT ? 0 : -errno;
    unsigned n = 0; struct dirent *e;
    while ((e = readdir(d)) && n < cap) if (name_ok(e->d_name, 128, 0)) strcpy(names[n++], e->d_name);
    closedir(d); qsort(names, n, 128, cmp_names); return (int)n;
}
static int join(char *out, size_t cap, const char *a, const char *b, const char *c)
{
    int n = c ? snprintf(out, cap, "%s/%s/%s", a, b, c) : snprintf(out, cap, "%s/%s", a, b);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int mkdirs(const char *path)
{
    char p[512]; if (strlen(path) >= sizeof(p)) return -ENAMETOOLONG;
    strcpy(p, path);
    for (char *s = p + 1;; s++) {
        if (*s && *s != '/') continue;
        char c = *s; *s = 0; struct stat st;
        if (stat(p, &st)) { if (errno != ENOENT || (mkdir(p, 0700) && errno != EEXIST)) return -errno; }
        else if (!S_ISDIR(st.st_mode)) return -ENOTDIR;
        *s = c; if (!c) return 0;
    }
}
int store_open(struct mail_store *s, const char *root)
{
    if (!root || !*root || strlen(root) >= sizeof(s->root)) return -EINVAL;
    strcpy(s->root, root);
    int e = mkdirs(root);
    for (unsigned i = 0; !e && i < MAIL_STANDARD; i++) { char d[512]; e = store_folder_dir(s, mail_standard_folders[i], d, sizeof(d)); if (!e) e = mkdirs(d); }
    return e;
}
int store_folder_dir(const struct mail_store *s, const char *folder, char *out, size_t cap)
{ return store_valid_folder(folder) ? join(out, cap, s->root, folder, NULL) : -EINVAL; }
int store_ensure_folder(const struct mail_store *s, const char *folder, char *out, size_t cap)
{ int e = store_folder_dir(s, folder, out, cap); return e ? e : mkdirs(out); }
static int standard(const char *f) { for (unsigned i = 0; i < MAIL_STANDARD; i++) if (!strcmp(f, mail_standard_folders[i])) return 1; return 0; }
int store_create_folder(const struct mail_store *s, const char *name)
{
    char d[512]; if (!name_ok(name, MAIL_FOLDER_NAME, 0) || reserved(name)) return -EINVAL;
    int e = store_folder_dir(s, name, d, sizeof(d)); if (e) return e;
    return mkdir(d, 0700) ? -errno : 0;
}
int store_delete_folder(const struct mail_store *s, const char *name)
{
    char d[512], f[600]; if (standard(name) || !name_ok(name, MAIL_FOLDER_NAME, 0)) return -EPERM;
    int e = store_folder_dir(s, name, d, sizeof(d)); if (e) return e;
    if (!join(f, sizeof(f), d, "flags.txt", NULL)) (void)unlink(f);
    return rmdir(d) ? -errno : 0;
}
int store_folders(const struct mail_store *s, char names[][MAIL_FOLDER_NAME], unsigned cap)
{
    DIR *d = opendir(s->root); if (!d) return -errno;
    unsigned n = 0; struct dirent *e;
    while ((e = readdir(d)) && n < cap) {
        if (!name_ok(e->d_name, MAIL_FOLDER_NAME, 0) || standard(e->d_name) || reserved(e->d_name)) continue;
        char p[512]; struct stat st;
        if (join(p, sizeof(p), s->root, e->d_name, NULL) || stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
        strcpy(names[n++], e->d_name);
    }
    closedir(d); qsort(names, n, MAIL_FOLDER_NAME, cmp_names); return (int)n;
}
static int write_all(int fd, const char *p, size_t n)
{
    while (n) { ssize_t w = write(fd, p, n); if (w < 0 && errno == EINTR) continue; if (w <= 0) return w ? -errno : -EIO; p += w; n -= (size_t)w; }
    return 0;
}
/* Publish a synced stage with recovery on a non-replacing FAT backend. */
static int replace_file(const char *path, const char *data, size_t n)
{
    char tmp[600]; int k = snprintf(tmp, sizeof(tmp), "%s.tmp-XXXXXX", path);
    if (k < 0 || (size_t)k >= sizeof(tmp)) return -ENAMETOOLONG;
    int fd = mkstemp(tmp); if (fd < 0) return -errno;
    int e = write_all(fd, data, n);
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e) e = du_publish_file(tmp, path);
    if (e) unlink(tmp);
    return e;
}
static int read_file(const char *path, char **out, size_t *len, size_t max)
{
    int fd = open(path, O_RDONLY); if (fd < 0) return -errno;
    struct stat st; if (fstat(fd, &st)) { int e = -errno; close(fd); return e; }
    if (!S_ISREG(st.st_mode) || (size_t)st.st_size > max) { close(fd); return S_ISREG(st.st_mode) ? -EFBIG : -EINVAL; }
    char *d = malloc((size_t)st.st_size + 1); if (!d) { close(fd); return -ENOMEM; }
    size_t got = 0; int e = 0;
    while (got < (size_t)st.st_size) { ssize_t r = read(fd, d + got, (size_t)st.st_size - got); if (r < 0 && errno == EINTR) continue; if (r <= 0) { e = r ? -errno : -EIO; break; } got += (size_t)r; }
    close(fd); if (e) { free(d); return e; }
    d[got] = 0; *out = d; if (len) *len = got; return 0;
}
static int message_name(const char *n) { size_t l = strlen(n); if (l != 12 || strcmp(n + 8, ".eml")) return 0; for (int i = 0; i < 8; i++) if (n[i] < '0' || n[i] > '9') return 0; return 1; }
int store_add(const struct mail_store *s, const char *folder, const char *data, size_t n, unsigned flags, char file[24])
{
    char dir[512], path[600]; int e = store_folder_dir(s, folder, dir, sizeof(dir)); if (e) return e;
    if ((e = mkdirs(dir))) return e;
    unsigned long next = 1;
    if (flags & MAIL_FLAG_NEWS && file[0]) { next = strtoul(file, NULL, 10); if (!next || next > 99999999ul) return -EINVAL; }
    else {
        DIR *d = opendir(dir); if (!d) return -errno;
        struct dirent *ent; while ((ent = readdir(d))) if (message_name(ent->d_name)) { unsigned long v = strtoul(ent->d_name, NULL, 10); if (v >= next) next = v + 1; }
        closedir(d);
        if (next > 99999999ul) return -ENOSPC;
    }
    snprintf(file, 24, "%08lu.eml", next);
    if ((e = join(path, sizeof(path), dir, file, NULL))) return e;
    if (!(flags & MAIL_FLAG_NEWS)) { struct stat st; if (!stat(path, &st)) return -EEXIST; }
    e = replace_file(path, data, n);
    if (!e && (flags & ~(unsigned)MAIL_FLAG_NEWS)) e = store_set_flags(s, folder, file, flags & ~(unsigned)MAIL_FLAG_NEWS);
    return e;
}
int store_read(const struct mail_store *s, const char *folder, const char *file, char **data, size_t *n)
{
    char dir[512], path[600]; int e = store_folder_dir(s, folder, dir, sizeof(dir)); if (e) return e;
    if (!message_name(file)) return -EINVAL;
    if ((e = join(path, sizeof(path), dir, file, NULL))) return e;
    return read_file(path, data, n, MIME_MESSAGE_MAX);
}
/* flags.txt: "file<TAB>flags" lines; missing means unread with no flags. */
static int flags_path(const struct mail_store *s, const char *folder, char *out, size_t cap)
{ char dir[512]; int e = store_folder_dir(s, folder, dir, sizeof(dir)); return e ? e : join(out, cap, dir, "flags.txt", NULL); }
unsigned store_flags(const struct mail_store *s, const char *folder, const char *file)
{
    char path[600], *data; if (flags_path(s, folder, path, sizeof(path)) || read_file(path, &data, NULL, 1u << 20)) return 0;
    unsigned flags = 0; size_t fl = strlen(file);
    for (char *p = data; *p;) {
        char *e = strchr(p, '\n'); if (!e) break;
        if (!strncmp(p, file, fl) && p[fl] == '\t') flags = (unsigned)strtoul(p + fl + 1, NULL, 10);
        p = e + 1;
    }
    free(data); return flags;
}
int store_set_flags(const struct mail_store *s, const char *folder, const char *file, unsigned flags)
{
    char path[600], *data = NULL; size_t n = 0; int e = flags_path(s, folder, path, sizeof(path)); if (e) return e;
    e = read_file(path, &data, &n, 1u << 20);
    if (e == -ENOENT) { data = calloc(1, 1); n = 0; e = data ? 0 : -ENOMEM; }
    if (e) return e;
    char *out = malloc(n + 64); if (!out) { free(data); return -ENOMEM; }
    size_t o = 0, fl = strlen(file);
    for (char *p = data; *p;) {
        char *end = strchr(p, '\n'); if (!end) break;
        if (!(!strncmp(p, file, fl) && p[fl] == '\t')) { memcpy(out + o, p, (size_t)(end - p) + 1); o += (size_t)(end - p) + 1; }
        p = end + 1;
    }
    if (flags) o += (size_t)snprintf(out + o, 64, "%s\t%u\n", file, flags);
    e = replace_file(path, out, o); free(out); free(data); return e;
}
time_t store_parse_date(const char *d)
{
    static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    const char *p = d; while (*p == ' ') p++;
    if (strchr(p, ',')) p = strchr(p, ',') + 1;
    int day, year, hh, mm, ss = 0; char mon[4] = {0}, zone[8] = {0};
    int n = sscanf(p, " %d %3s %d %d:%d:%d %7s", &day, mon, &year, &hh, &mm, &ss, zone);
    if (n < 5) return 0;
    if (n == 5) { const char *z = strchr(p, ':'); z = z ? strchr(z, ' ') : NULL; if (z) sscanf(z, " %7s", zone); }
    int month = -1; for (int i = 0; i < 12; i++) if (!strncasecmp(mon, months + i * 3, 3)) month = i;
    if (month < 0 || day < 1 || day > 31 || hh > 23 || mm > 59 || ss > 60) return 0;
    if (year < 50) year += 2000; else if (year < 1000) year += 1900;
    /* Days from the civil date (H. Hinnant's algorithm), independent of the host time zone. */
    int y = year - (month < 2), era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int doy = (153 * (month + (month > 1 ? -2 : 10)) + 2) / 5 + day - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = (long long)era * 146097 + doe - 719468, t = days * 86400 + hh * 3600 + mm * 60 + ss;
    if ((zone[0] == '+' || zone[0] == '-') && strlen(zone) == 5) {
        int v = atoi(zone + 1); long long off = (v / 100) * 3600 + (v % 100) * 60; t += zone[0] == '+' ? -off : off;
    }
    return (time_t)t;
}
void store_summarize(const char *data, size_t n, struct mail_summary *m)
{
    char ct[256];
    if (mime_header(data, n, "From", m->from, sizeof(m->from)) < 0 && !m->from[0]) m->from[0] = 0;
    char display[128]; mime_display_name(m->from, display, sizeof(display)); snprintf(m->from, sizeof(m->from), "%s", display);
    if (mime_header(data, n, "Subject", m->subject, sizeof(m->subject)) == -ENOENT) m->subject[0] = 0;
    if (mime_header_raw(data, n, "Date", m->date, sizeof(m->date)) == -ENOENT) m->date[0] = 0;
    m->when = store_parse_date(m->date);
    m->attachments = !mime_header_raw(data, n, "Content-Type", ct, sizeof(ct)) && !strncasecmp(ct, "multipart/mixed", 15);
    m->size = n;
}
static int newest_first(const void *a, const void *b)
{
    const struct mail_summary *x = a, *y = b;
    if (x->when != y->when) return x->when < y->when ? 1 : -1;
    return strcmp(y->file, x->file);
}
int store_list(const struct mail_store *s, const char *folder, struct mail_summary **out, unsigned *count)
{
    char dir[512], fpath[600], *flags = NULL; int e = store_folder_dir(s, folder, dir, sizeof(dir)); if (e) return e;
    DIR *d = opendir(dir); if (!d) return -errno;
    struct mail_summary *list = calloc(MAIL_LIST_MAX, sizeof(*list)); if (!list) { closedir(d); return -ENOMEM; }
    char *head = malloc(16384); if (!head) { free(list); closedir(d); return -ENOMEM; }
    if (!flags_path(s, folder, fpath, sizeof(fpath)) && read_file(fpath, &flags, NULL, 1u << 20)) flags = NULL;
    unsigned n = 0; struct dirent *ent;
    while ((ent = readdir(d)) && n < MAIL_LIST_MAX) {
        if (!message_name(ent->d_name)) continue;
        char path[600]; if (join(path, sizeof(path), dir, ent->d_name, NULL)) continue;
        int fd = open(path, O_RDONLY); if (fd < 0) continue;
        struct stat st; ssize_t got = fstat(fd, &st) ? -1 : read(fd, head, 16383); close(fd);
        if (got < 0) continue;
        head[got] = 0;
        struct mail_summary *m = &list[n++]; memset(m, 0, sizeof(*m));
        snprintf(m->file, sizeof(m->file), "%s", ent->d_name);
        store_summarize(head, (size_t)got, m); m->size = (size_t)st.st_size;
        if (!strncmp(folder, "News/", 5)) m->number = strtoul(ent->d_name, NULL, 10);
        if (flags) { size_t fl = strlen(m->file);
            for (char *p = flags; *p;) { char *end = strchr(p, '\n'); if (!end) break; if (!strncmp(p, m->file, fl) && p[fl] == '\t') m->flags = (unsigned)strtoul(p + fl + 1, NULL, 10); p = end + 1; } }
    }
    closedir(d); free(head); free(flags);
    qsort(list, n, sizeof(*list), newest_first);
    *out = list; *count = n; return 0;
}
int store_unread(const struct mail_store *s, const char *folder)
{
    struct mail_summary *list; unsigned n; int e = store_list(s, folder, &list, &n); if (e) return e;
    int unread = 0; for (unsigned i = 0; i < n; i++) if (!(list[i].flags & MAIL_FLAG_READ)) unread++;
    free(list); return unread;
}
int store_move(const struct mail_store *s, const char *from, const char *file, const char *to)
{
    if (!strcmp(from, to)) return 0;
    char *data; size_t n; int e = store_read(s, from, file, &data, &n); if (e) return e;
    unsigned flags = store_flags(s, from, file); char added[24] = "";
    e = store_add(s, to, data, n, flags & ~(unsigned)MAIL_FLAG_NEWS, added); free(data);
    if (!e) e = store_delete(s, from, file);
    return e;
}
int store_delete(const struct mail_store *s, const char *folder, const char *file)
{
    char dir[512], path[600]; int e = store_folder_dir(s, folder, dir, sizeof(dir)); if (e) return e;
    if (!message_name(file) || (e = join(path, sizeof(path), dir, file, NULL))) return e ? e : -EINVAL;
    if (unlink(path)) return -errno;
    (void)store_set_flags(s, folder, file, 0);
    return 0;
}
int store_empty_deleted(const struct mail_store *s)
{
    struct mail_summary *list; unsigned n; int e = store_list(s, mail_standard_folders[MAIL_DELETED], &list, &n); if (e) return e;
    for (unsigned i = 0; !e && i < n; i++) e = store_delete(s, mail_standard_folders[MAIL_DELETED], list[i].file);
    free(list); return e;
}
/* ---- accounts ---- */
static int field_ok(const char *s, size_t cap) { if (!memchr(s, 0, cap)) return 0; for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }
int store_account_valid(const struct mail_account *a)
{
    if (!name_ok(a->id, sizeof(a->id), 1) || !field_ok(a->name, sizeof(a->name)) || !a->name[0] || !field_ok(a->server, sizeof(a->server)) || !a->server[0] ||
        !field_ok(a->smtp, sizeof(a->smtp)) || !field_ok(a->user, sizeof(a->user)) || !field_ok(a->display, sizeof(a->display)) ||
        !field_ok(a->email, sizeof(a->email)) || !field_ok(a->reply_to, sizeof(a->reply_to))) return 0;
    if (strpbrk(a->server, " /\\") || strpbrk(a->smtp, " /\\")) return 0;
    if ((unsigned)a->security > 2 || (unsigned)a->smtp_security > 2 || (a->imap && a->kind != MAIL_ACCOUNT_MAIL) || (a->spa && a->kind != MAIL_ACCOUNT_MAIL)) return 0;
    if (a->kind == MAIL_ACCOUNT_MAIL) return a->smtp[0] && strchr(a->email, '@') && a->port && a->port < 65536 && a->smtp_port && a->smtp_port < 65536;
    return a->kind == MAIL_ACCOUNT_NEWS && a->port && a->port < 65536;
}
int store_accounts_load(const struct mail_store *s, struct mail_account *out, unsigned cap)
{
    char path[600], *data; int e = join(path, sizeof(path), s->root, "accounts.cfg", NULL); if (e) return e;
    e = read_file(path, &data, NULL, 64 * 1024); if (e == -ENOENT) return 0; if (e) return e;
    unsigned fields = 18;                                        /* version 1 files are read unchanged: no security, POP3; version 2: no SPA */
    if (!strncmp(data, ACCOUNTS_HEADER_V1, sizeof(ACCOUNTS_HEADER_V1) - 1)) fields = 14;
    else if (!strncmp(data, ACCOUNTS_HEADER_V2, sizeof(ACCOUNTS_HEADER_V2) - 1)) fields = 17;
    else if (strncmp(data, ACCOUNTS_HEADER, sizeof(ACCOUNTS_HEADER) - 1)) { free(data); return -EINVAL; }
    unsigned n = 0;
    for (char *p = data + sizeof(ACCOUNTS_HEADER) - 1; *p && !e;) {
        char *end = strchr(p, '\n'); if (!end) { e = -EINVAL; break; } *end = 0;
        char *f[19]; unsigned k = 0; f[k++] = p;
        for (char *t = p; *t && k < 19; t++) if (*t == '\t') { *t = 0; f[k++] = t + 1; }
        if (k != fields || n >= cap) { e = k != fields ? -EINVAL : -EFBIG; break; }
        struct mail_account *a = &out[n]; memset(a, 0, sizeof(*a));
        const char *values[] = {f[0], f[2], f[3], f[5], f[7], f[8], f[9], f[10]};
        char *dest[] = {a->id, a->name, a->server, a->smtp, a->user, a->display, a->email, a->reply_to};
        size_t caps[] = {sizeof(a->id), sizeof(a->name), sizeof(a->server), sizeof(a->smtp), sizeof(a->user), sizeof(a->display), sizeof(a->email), sizeof(a->reply_to)};
        for (unsigned i = 0; i < 8; i++) { if (strlen(values[i]) >= caps[i]) e = -EINVAL; else strcpy(dest[i], values[i]); }
        a->kind = atoi(f[1]); a->port = (unsigned)strtoul(f[4], NULL, 10); a->smtp_port = (unsigned)strtoul(f[6], NULL, 10);
        a->leave_on_server = atoi(f[11]) != 0; a->smtp_auth = atoi(f[12]) != 0; a->news_auth = atoi(f[13]) != 0;
        if (fields >= 17) { a->security = atoi(f[14]); a->smtp_security = atoi(f[15]); a->imap = atoi(f[16]) != 0; }
        if (fields == 18) a->spa = atoi(f[17]) != 0;
        if (!e && !store_account_valid(a)) e = -EINVAL;
        if (!e) n++;
        p = end + 1;
    }
    free(data); return e ? e : (int)n;
}
int store_accounts_save(const struct mail_store *s, const struct mail_account *a, unsigned count)
{
    char path[600]; int e = join(path, sizeof(path), s->root, "accounts.cfg", NULL); if (e) return e;
    size_t cap = sizeof(ACCOUNTS_HEADER) + count * 1100; char *out = malloc(cap); if (!out) return -ENOMEM;
    size_t o = (size_t)snprintf(out, cap, "%s", ACCOUNTS_HEADER);
    for (unsigned i = 0; i < count && !e; i++) {
        if (!store_account_valid(&a[i])) { e = -EINVAL; break; }
        for (unsigned j = 0; j < i; j++) if (!strcmp(a[i].id, a[j].id)) e = -EEXIST;
        o += (size_t)snprintf(out + o, cap - o, "%s\t%d\t%s\t%s\t%u\t%s\t%u\t%s\t%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", a[i].id, a[i].kind, a[i].name, a[i].server, a[i].port,
                              a[i].smtp, a[i].smtp_port, a[i].user, a[i].display, a[i].email, a[i].reply_to, a[i].leave_on_server, a[i].smtp_auth, a[i].news_auth,
                              a[i].security, a[i].smtp_security, a[i].imap, a[i].spa != 0);
    }
    if (!e) e = replace_file(path, out, o);
    free(out); return e;
}
/* ---- fx-mail round 2: options.cfg ---- */
#define OPTIONS_HEADER "CiukiOS Mail options 1\n"   /* l10n-ignore: on-disk format */
int store_options_load(const struct mail_store *s, struct mail_options *o)
{
    *o = (struct mail_options){30, 1};
    char path[600], *data; int e = join(path, sizeof(path), s->root, "options.cfg", NULL); if (e) return e;
    e = read_file(path, &data, NULL, 4096); if (e == -ENOENT) return 0; if (e) return e;
    if (strncmp(data, OPTIONS_HEADER, sizeof(OPTIONS_HEADER) - 1)) { free(data); return -EINVAL; }
    for (char *p = data + sizeof(OPTIONS_HEADER) - 1; *p;) {
        char *nl = strchr(p, '\n'); if (nl) *nl = 0;
        unsigned long v; char key[32];
        if (sscanf(p, "%31[a-z_]\t%lu", key, &v) == 2) {
            if (!strcmp(key, "check_minutes") && v <= MAIL_CHECK_MAX) o->check_minutes = (unsigned)v;   /* l10n-ignore: on-disk keys */
            if (!strcmp(key, "idle")) o->idle = v != 0;   /* l10n-ignore: on-disk keys */
        }
        if (!nl) break; p = nl + 1;
    }
    free(data); return 0;
}
int store_options_save(const struct mail_store *s, const struct mail_options *o)
{
    if (o->check_minutes > MAIL_CHECK_MAX) return -EINVAL;
    char path[600], text[128]; int e = join(path, sizeof(path), s->root, "options.cfg", NULL); if (e) return e;
    int n = snprintf(text, sizeof(text), "%scheck_minutes\t%u\nidle\t%d\n", OPTIONS_HEADER, o->check_minutes, o->idle != 0);   /* l10n-ignore: on-disk format */
    return replace_file(path, text, (size_t)n);
}
/* ---- POP3 UIDLs (RFC 1939: 1..70 printable characters) ---- */
static int uidl_path(const struct mail_store *s, const char *account, char *out, size_t cap)
{
    if (!name_ok(account, 16, 1)) return -EINVAL;
    char leaf[40]; snprintf(leaf, sizeof(leaf), "%s.uidl", account); return join(out, cap, s->root, leaf, NULL);
}
static int uidl_ok(const char *u) { size_t n = strlen(u); if (!n || n > 70) return 0; for (; *u; u++) if (*u < 0x21 || *u > 0x7e) return 0; return 1; }
int store_uidl_seen(const struct mail_store *s, const char *account, const char *uidl)
{
    char path[600], *data; if (!uidl_ok(uidl) || uidl_path(s, account, path, sizeof(path))) return 0;
    if (read_file(path, &data, NULL, 8u << 20)) return 0;
    size_t n = strlen(uidl); int seen = 0;
    for (char *p = data; *p && !seen;) { char *e = strchr(p, '\n'); if (!e) break; seen = (size_t)(e - p) == n && !memcmp(p, uidl, n); p = e + 1; }
    free(data); return seen;
}
int store_uidl_add(const struct mail_store *s, const char *account, const char *uidl)
{
    char path[600]; if (!uidl_ok(uidl)) return -EINVAL;
    int e = uidl_path(s, account, path, sizeof(path)); if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600); if (fd < 0) return -errno;
    char line[80]; int n = snprintf(line, sizeof(line), "%s\n", uidl);
    e = write_all(fd, line, (size_t)n); if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno; return e;
}
/* ---- news ---- */
int store_news_dir(const struct mail_store *s, const char *account, const char *group, char *out, size_t cap)
{
    if (!name_ok(account, 16, 1) || (group && !name_ok(group, 128, 1))) return -EINVAL;
    char sub[200]; snprintf(sub, sizeof(sub), "News/%s", account);
    int e = group ? join(out, cap, s->root, sub, group) : join(out, cap, s->root, sub, NULL);
    return e ? e : mkdirs(out);
}
int store_subscribed(const struct mail_store *s, const char *account, char names[][128], unsigned cap)
{
    char dir[512], path[600], *data; int e = store_news_dir(s, account, NULL, dir, sizeof(dir)); if (e) return e;
    if ((e = join(path, sizeof(path), dir, "subscribed.txt", NULL))) return e;
    e = read_file(path, &data, NULL, 1u << 20); if (e == -ENOENT) return 0; if (e) return e;
    unsigned n = 0;
    for (char *p = data; *p && n < cap;) { char *end = strchr(p, '\n'); if (!end) break; *end = 0; if (name_ok(p, 128, 1)) strcpy(names[n++], p); p = end + 1; }
    free(data); qsort(names, n, 128, cmp_names); return (int)n;
}
int store_subscribe(const struct mail_store *s, const char *account, const char *group, int subscribe)
{
    if (!name_ok(group, 128, 1)) return -EINVAL;
    char (*names)[128] = calloc(1024, 128); if (!names) return -ENOMEM;
    int n = store_subscribed(s, account, names, 1024), e = n < 0 ? n : 0, at = -1;
    for (int i = 0; i < n; i++) if (!strcmp(names[i], group)) at = i;
    if (!e && subscribe && at < 0) { if (n == 1024) e = -ENOSPC; else strcpy(names[n++], group); }
    if (!e && !subscribe && at >= 0) { memmove(names[at], names[at + 1], (size_t)(n - at - 1) * 128); n--; }
    if (!e) {
        char dir[512], path[600], *out = malloc((size_t)n * 129 + 1); size_t o = 0;
        if (!out) e = -ENOMEM;
        else {
            for (int i = 0; i < n; i++) o += (size_t)sprintf(out + o, "%s\n", names[i]);
            e = store_news_dir(s, account, NULL, dir, sizeof(dir)); if (!e) e = join(path, sizeof(path), dir, "subscribed.txt", NULL);
            if (!e) e = replace_file(path, out, o);
            free(out);
        }
    }
    free(names); return e;
}
