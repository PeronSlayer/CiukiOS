/* SPDX-License-Identifier: MIT
 * Address Book groups (NW-9 round 3): the "New Group" of the Windows 98
 * Address Book, a named list of contacts and addresses that the composer
 * expands when the group's name is typed as a recipient. */
#include "wab.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define GROUPS_HEADER "CiukiOS Address Book Groups 1\n"   /* l10n-ignore: on-disk format */
static int clean(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }
int wab_groups_load(const char *dir, struct wab_group *g, unsigned cap)
{
    char path[600]; if (snprintf(path, sizeof(path), "%s/groups.tsv", dir) >= (int)sizeof(path)) return -ENAMETOOLONG;   /* l10n-ignore: on-disk name */
    FILE *f = fopen(path, "r"); if (!f) return errno == ENOENT ? 0 : -errno;
    char *line = malloc(WAB_GROUP_MEMBERS * 260 + 128); if (!line) { fclose(f); return -ENOMEM; }
    int e = 0; unsigned n = 0;
    if (!fgets(line, WAB_GROUP_MEMBERS * 260 + 128, f) || strcmp(line, GROUPS_HEADER)) e = -EINVAL;
    while (!e && fgets(line, WAB_GROUP_MEMBERS * 260 + 128, f)) {
        char *end = strchr(line, '\n'); if (!end) { e = -EINVAL; break; } *end = 0;
        if (!*line) continue;
        if (n >= cap) { e = -EFBIG; break; }
        struct wab_group *x = &g[n]; memset(x, 0, sizeof(*x));
        char *field = line, *tab; unsigned k = 0;
        for (;;) {
            tab = strchr(field, '\t'); if (tab) *tab = 0;
            if (!k) { if (!*field || strlen(field) >= sizeof(x->name)) { e = -EINVAL; break; } strcpy(x->name, field); }
            else if (*field) { if (x->count >= WAB_GROUP_MEMBERS || strlen(field) >= sizeof(x->member[0])) { e = -EINVAL; break; } strcpy(x->member[x->count++], field); }
            k++; if (!tab) break; field = tab + 1;
        }
        if (!e) n++;
    }
    free(line); fclose(f); return e ? e : (int)n;
}
int wab_groups_save(const char *dir, const struct wab_group *g, unsigned count)
{
    char path[600], tmp[620];
    if (snprintf(path, sizeof(path), "%s/groups.tsv", dir) >= (int)sizeof(path)) return -ENAMETOOLONG;   /* l10n-ignore: on-disk name */
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    for (unsigned i = 0; i < count; i++) {
        if (!g[i].name[0] || !clean(g[i].name) || g[i].count > WAB_GROUP_MEMBERS) return -EINVAL;
        for (unsigned j = 0; j < i; j++) if (!strcasecmp(g[i].name, g[j].name)) return -EEXIST;
        for (unsigned m = 0; m < g[i].count; m++) if (!g[i].member[m][0] || !clean(g[i].member[m])) return -EINVAL;
    }
    FILE *f = fopen(tmp, "w"); if (!f) return -errno;
    fputs(GROUPS_HEADER, f);
    for (unsigned i = 0; i < count; i++) {
        fputs(g[i].name, f);
        for (unsigned m = 0; m < g[i].count; m++) { fputc('\t', f); fputs(g[i].member[m], f); }
        fputc('\n', f);
    }
    int e = fflush(f) || fsync(fileno(f)) ? -errno : 0;
    if (fclose(f) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) unlink(tmp);
    return e;
}
int wab_group_set_members(struct wab_group *g, const struct people_book *book, const char *typed, char *bad, size_t bad_cap)
{
    char *resolved = malloc(WAB_GROUP_MEMBERS * 260); if (!resolved) return -ENOMEM;
    if (bad && bad_cap) bad[0] = 0;
    int e = wab_resolve(book, typed, resolved, WAB_GROUP_MEMBERS * 260);
    unsigned n = 0;
    for (char *p = resolved; e != -E2BIG && *p;) {               /* wab_resolve joins with ", " and keeps quoted commas */
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        char *start = p; int quote = 0;
        for (; *p && (quote || *p != ','); p++) if (*p == '"') quote = !quote;
        char *end = p; while (end > start && end[-1] == ' ') end--;
        size_t len = (size_t)(end - start);
        if (!memchr(start, '@', len)) {
            if (bad && bad_cap && !bad[0]) snprintf(bad, bad_cap, "%.*s", (int)len, start);
            e = -ENOENT; continue;
        }
        if (n >= WAB_GROUP_MEMBERS || len >= sizeof(g->member[0])) { e = -E2BIG; break; }
        memcpy(g->member[n], start, len); g->member[n][len] = 0; n++;
    }
    if (!e) g->count = n;
    free(resolved); return e;
}
int wab_group_list(const struct wab_group *g, char *out, size_t cap)
{
    size_t o = 0; if (cap) out[0] = 0;
    for (unsigned i = 0; i < g->count; i++) {
        int w = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", g->member[i]);
        if (w < 0 || (size_t)w >= cap - o) return -E2BIG;
        o += (size_t)w;
    }
    return 0;
}
int wab_expand_groups(const struct wab_group *g, unsigned count, const char *typed, char *out, size_t cap)
{
    size_t o = 0; if (!cap) return -E2BIG;
    out[0] = 0;
    for (const char *p = typed; *p;) {
        while (*p == ' ' || *p == ',' || *p == ';') p++;
        if (!*p) break;
        const char *start = p; int quote = 0;
        for (; *p && (quote || (*p != ',' && *p != ';')); p++) if (*p == '"') quote = !quote;
        const char *end = p; while (end > start && end[-1] == ' ') end--;
        size_t len = (size_t)(end - start); const struct wab_group *hit = NULL;
        for (unsigned i = 0; i < count && !hit; i++) if (strlen(g[i].name) == len && !strncasecmp(g[i].name, start, len)) hit = &g[i];
        if (hit) {
            for (unsigned m = 0; m < hit->count; m++) {
                int w = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", hit->member[m]);
                if (w < 0 || (size_t)w >= cap - o) return -E2BIG;
                o += (size_t)w;
            }
        } else {
            int w = snprintf(out + o, cap - o, "%s%.*s", o ? ", " : "", (int)len, start);
            if (w < 0 || (size_t)w >= cap - o) return -E2BIG;
            o += (size_t)w;
        }
    }
    return 0;
}
