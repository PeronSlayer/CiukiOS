/* SPDX-License-Identifier: MIT
 * Windows Address Book records and interchange (NW-9).
 * The interchange formats are in wab_format.c (shared with wab32.dll);
 * this file joins them to the people store, the files and the composer. */
#include "wab.h"
#include "mime.h"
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

/* The port of wab_format.c: libc and the MIME library of Mail and News. */
void *wab_port_alloc(size_t n) { return malloc(n ? n : 1); }
void wab_port_free(void *p) { free(p); }
int wab_port_charset(const char *charset, const char *in, size_t n, char *out, size_t cap) { return mime_charset_utf8(charset, in, n, out, cap); }

static void copy(char *dst, size_t cap, const char *s, size_t n)
{
    if (!cap) return;
    if (n >= cap) { n = cap - 1; while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--; }   /* never cut a UTF-8 sequence */
    memcpy(dst, s, n); dst[n] = 0;
}
static void set(char *dst, size_t cap, const char *s) { copy(dst, cap, s, strlen(s)); }
/* Single-line text: controls become spaces, except newlines in notes. */
static void clean(char *s, int keep_newlines)
{
    for (unsigned char *p = (void *)s; *p; p++) if (*p < 32 || *p == 127) { if (!(keep_newlines && *p == '\n')) *p = ' '; }
}
void wab_from_people(const struct people_contact *p, struct wab_contact *w)
{
    memset(w, 0, sizeof(*w));
    set(w->display, sizeof(w->display), p->name); set(w->email, sizeof(w->email), p->email);
    for (const char *s = p->extra; *s;) {
        const char *end = strchr(s, '\t'); size_t n = end ? (size_t)(end - s) : strlen(s);
        const char *eq = memchr(s, '=', n);
        int known = 0;
        for (unsigned f = 0; eq && f < WAB_FIELDS; f++) {
            size_t kl = strlen(wab_field_keys[f]);
            if (kl != (size_t)(eq - s) || strncmp(s, wab_field_keys[f], kl)) continue;
            known = 1;
            size_t o = 0;
            for (const char *v = eq + 1; v < s + n && o + 1 < WAB_VALUE; v++) {
                if (*v == '\\' && v + 1 < s + n) { v++; w->field[f][o++] = *v == 'n' ? '\n' : *v == 't' ? ' ' : *v; }
                else w->field[f][o++] = *v;
            }
            w->field[f][o] = 0;
        }
        size_t used = strlen(w->other);                         /* a named property written through wab32.dll: kept as stored */
        if (eq && !known && used + n + 2 < sizeof(w->other)) { if (used) w->other[used++] = '\t'; memcpy(w->other + used, s, n); w->other[used + n] = 0; }
        s += n + (end ? 1 : 0);
    }
    if (p->phone[0] && !w->field[WAB_BUSINESS_PHONE][0] && !w->field[WAB_HOME_PHONE][0] && !w->field[WAB_MOBILE][0])
        set(w->field[WAB_BUSINESS_PHONE], WAB_VALUE, p->phone);
}
int wab_to_people(const struct wab_contact *w, struct people_contact *p)
{
    memset(p, 0, sizeof(*p));
    char name[96]; set(name, sizeof(name), w->display);
    if (!name[0] && (w->field[WAB_FIRST][0] || w->field[WAB_LAST][0]))
        snprintf(name, sizeof(name), "%s%s%s", w->field[WAB_FIRST], w->field[WAB_FIRST][0] && w->field[WAB_LAST][0] ? " " : "", w->field[WAB_LAST]);
    if (!name[0]) set(name, sizeof(name), w->field[WAB_NICKNAME][0] ? w->field[WAB_NICKNAME] : w->email);
    clean(name, 0); while (name[0] == ' ') memmove(name, name + 1, strlen(name));
    if (!name[0]) return -EINVAL;
    strcpy(p->name, name); set(p->email, sizeof(p->email), w->email); clean(p->email, 0);
    set(p->phone, sizeof(p->phone), wab_main_phone(w)); clean(p->phone, 0);
    size_t o = 0;
    for (unsigned f = 0; f < WAB_FIELDS; f++) {
        if (!w->field[f][0]) continue;
        char value[WAB_VALUE * 2]; size_t v = 0;
        for (const unsigned char *s = (const void *)w->field[f]; *s && v + 2 < sizeof(value); s++) {
            if (*s == '\\') { value[v++] = '\\'; value[v++] = '\\'; }
            else if (*s == '\n') { value[v++] = '\\'; value[v++] = 'n'; }
            else if (*s == '\r') continue;
            else value[v++] = *s < 32 || *s == 127 ? ' ' : (char)*s;
        }
        value[v] = 0;
        while (v && value[v - 1] == ' ') value[--v] = 0;
        if (!v) continue;
        int n = snprintf(p->extra + o, sizeof(p->extra) - o, "%s%s=%s", o ? "\t" : "", wab_field_keys[f], value);
        if (n < 0 || (size_t)n >= sizeof(p->extra) - o) return -E2BIG;
        o += (size_t)n;
    }
    if (w->other[0]) {
        int n = snprintf(p->extra + o, sizeof(p->extra) - o, "%s%s", o ? "\t" : "", w->other);
        if (n < 0 || (size_t)n >= sizeof(p->extra) - o) return -E2BIG;
    }
    return 0;
}

/* ---- import/export files ---- */
struct collect { struct people_contact *list; unsigned count, cap, too_long; struct wab_group *groups; unsigned group_count; };
static int collect_add(void *ctx, const struct wab_contact *w)
{
    struct collect *c = ctx;
    if (c->count == c->cap) {
        if (c->cap >= PEOPLE_CONTACTS * 2) { c->too_long++; return 0; }
        unsigned cap = c->cap ? c->cap * 2 : 64; struct people_contact *n = realloc(c->list, cap * sizeof(*n));
        if (!n) return -ENOMEM; c->list = n; c->cap = cap;
    }
    if (wab_to_people(w, &c->list[c->count])) { c->too_long++; return 0; }
    c->count++; return 0;
}
static int collect_record(void *ctx, uint32_t id, const struct wab_contact *w) { (void)id; return collect_add(ctx, w); }
/* fx-gap61 round 4: a distribution list of a .wab file becomes a group. */
static int collect_list(void *ctx, uint32_t id, const struct wab_list *l)
{
    (void)id; struct collect *c = ctx;
    if (!c->groups && !(c->groups = calloc(WAB_GROUPS, sizeof(*c->groups)))) return -ENOMEM;
    if (c->group_count >= WAB_GROUPS || strpbrk(l->name, ",;\t")) { c->too_long++; return 0; }
    struct wab_group *g = &c->groups[c->group_count++]; memset(g, 0, sizeof(*g));
    snprintf(g->name, sizeof(g->name), "%s", l->name);
    for (unsigned i = 0; i < l->count && g->count < WAB_GROUP_MEMBERS; i++) snprintf(g->member[g->count++], sizeof(g->member[0]), "%s", l->member[i]);
    c->too_long += l->dropped;
    return 0;
}
/* Adds the collected groups after the stored ones; a group whose name is taken is skipped. */
static int add_groups(const char *directory, struct collect *c, unsigned *added, unsigned *skipped)
{
    *added = *skipped = 0;
    if (!c->group_count) return 0;
    struct wab_group *all = calloc(WAB_GROUPS, sizeof(*all)); if (!all) return -ENOMEM;
    int n = wab_groups_load(directory, all, WAB_GROUPS), e = n < 0 ? n : 0;
    unsigned total = n > 0 ? (unsigned)n : 0;
    for (unsigned i = 0; !e && i < c->group_count; i++) {
        int taken = total >= WAB_GROUPS;
        for (unsigned j = 0; j < total && !taken; j++) taken = !strcasecmp(all[j].name, c->groups[i].name);
        if (taken) { ++*skipped; continue; }
        all[total++] = c->groups[i]; ++*added;
    }
    if (!e && *added) e = wab_groups_save(directory, all, total);
    if (e) *added = 0;
    free(all); return e;
}
int wab_import_file(const char *directory, const char *path, unsigned *skipped)
{
    *skipped = 0;
    int fd = open(path, O_RDONLY); if (fd < 0) return -errno;
    struct stat st; int e = fstat(fd, &st) ? -errno : !S_ISREG(st.st_mode) ? -EINVAL : st.st_size > (off_t)(32u << 20) ? -EFBIG : 0;
    char *data = e ? NULL : malloc((size_t)st.st_size + 1); if (!e && !data) e = -ENOMEM;
    size_t got = 0;
    while (!e && got < (size_t)st.st_size) { ssize_t r = read(fd, data + got, (size_t)st.st_size - got); if (r < 0 && errno == EINTR) continue; if (r <= 0) e = r ? -errno : -EIO; else got += (size_t)r; }
    close(fd);
    if (e) { free(data); return e; }
    data[got] = 0;
    struct collect c = {0}; unsigned bad = 0; int r;
    if (wab_is_binary((const unsigned char *)data, got)) {
        struct wab_binary_sink sink = {&c, collect_record, collect_list};
        r = wab_read_binary_records((unsigned char *)data, got, &sink, &bad);
    }
    else if (memchr(data, 0, got)) r = -EINVAL;
    else {
        const char *p = data; if (got >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) p += 3;
        while (*p == '\r' || *p == '\n' || *p == ' ') p++;
        size_t left = got - (size_t)(p - data);
        if (!strncasecmp(p, "BEGIN:VCARD", 11)) r = wab_read_vcard(p, left, collect_add, &c);
        else if (!strncasecmp(p, "dn:", 3) || !strncasecmp(p, "version:", 8)) r = wab_read_ldif(p, left, collect_add, &c);
        else r = wab_read_csv(p, left, collect_add, &c);
    }
    free(data);
    unsigned added = 0, dup = 0, groups = 0, taken = 0;
    if (r >= 0 && c.count && people_add_many(directory, c.list, c.count, &added, &dup)) r = -errno;
    if (r >= 0) { int e = add_groups(directory, &c, &groups, &taken); if (e) r = e; }   /* after the contacts its members name */
    free(c.list); free(c.groups);
    *skipped = bad + c.too_long + dup + taken;
    return r < 0 ? r : (int)(added + groups);
}
int wab_export_file(const char *directory, const char *path, int format)
{
    struct people_book *book = malloc(sizeof(*book)); if (!book) return -ENOMEM;
    int e = people_load(directory, book) ? -errno : 0;
    struct wab_contact *list = e ? NULL : calloc(book->count ? book->count : 1, sizeof(*list));
    if (!e && !list) e = -ENOMEM;
    for (unsigned i = 0; !e && i < book->count; i++) wab_from_people(&book->contact[i], &list[i]);
    char *out = NULL; size_t n = 0;
    if (!e) e = format == 1 ? wab_write_vcard(list, book->count, &out, &n) : format == 2 ? wab_write_ldif(list, book->count, &out, &n) : wab_write_csv(list, book->count, &out, &n);
    free(list); free(book);
    if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600); if (fd < 0) { e = -errno; free(out); return e; }
    for (size_t at = 0; !e && at < n;) { ssize_t w = write(fd, out + at, n - at); if (w < 0 && errno == EINTR) continue; if (w <= 0) e = w ? -errno : -EIO; else at += (size_t)w; }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (e) unlink(path);
    free(out); return e;
}

/* ---- composer integration ---- */
static int prefix_of(const char *s, const char *prefix) { return *prefix && !strncasecmp(s, prefix, strlen(prefix)); }
int wab_complete(const struct people_book *book, const char *prefix, char (*out)[256], unsigned cap)
{
    unsigned n = 0; struct wab_contact *w = malloc(sizeof(*w)); if (!w) return -ENOMEM;
    for (unsigned i = 0; i < book->count && n < cap; i++) {
        const struct people_contact *p = &book->contact[i];
        if (!p->email[0]) continue;
        wab_from_people(p, w);
        if (prefix_of(p->name, prefix) || prefix_of(p->email, prefix) || prefix_of(w->field[WAB_NICKNAME], prefix) || prefix_of(w->field[WAB_LAST], prefix))
            snprintf(out[n++], 256, "%s <%s>", p->name, p->email);
    }
    free(w); return (int)n;
}
int wab_resolve(const struct people_book *book, const char *typed, char *out, size_t cap)
{
    size_t o = 0; int unresolved = 0; out[0] = 0;
    for (const char *p = typed; *p;) {
        while (*p == ' ' || *p == ',' || *p == ';') p++;
        if (!*p) break;
        const char *start = p; int quote = 0;
        for (; *p && (quote || (*p != ',' && *p != ';')); p++) if (*p == '"') quote = !quote;
        const char *end = p; while (end > start && end[-1] == ' ') end--;
        char item[256]; copy(item, sizeof(item), start, (size_t)(end - start));
        char resolved[256]; snprintf(resolved, sizeof(resolved), "%s", item);
        if (!strchr(item, '@')) {
            char match[2][256]; int k = wab_complete(book, item, match, 2);
            for (unsigned i = 0; i < book->count; i++) if (!strcasecmp(book->contact[i].name, item) && book->contact[i].email[0]) { snprintf(match[0], 256, "%s <%s>", book->contact[i].name, book->contact[i].email); k = 1; break; }
            if (k == 1) snprintf(resolved, sizeof(resolved), "%s", match[0]); else unresolved = 1;
        }
        int w = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", resolved);
        if (w < 0 || (size_t)w >= cap - o) return -E2BIG;
        o += (size_t)w;
    }
    return unresolved ? -ENOENT : 0;
}
