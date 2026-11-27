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

#define GROUPS_HEADER "CiukiOS Address Book Groups 2 next="   /* l10n-ignore: on-disk format */
#define GROUPS_HEADER_V1 "CiukiOS Address Book Groups 1\n"   /* l10n-ignore: on-disk format */
static int clean(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }
/* A stored group id (as people.c): 1..PEOPLE_ID_MAX in decimal, no leading zero. */
static int group_id(const char *s, uint32_t *out, char **end)
{
    unsigned long long v = 0; const char *p = s;
    if (*p < '1' || *p > '9') return 0;
    for (; *p >= '0' && *p <= '9'; p++) { v = v * 10 + (unsigned)(*p - '0'); if (v > PEOPLE_ID_MAX) return 0; }
    *out = (uint32_t)v; *end = (char *)p; return 1;
}
/* The version (2 or 1) of a header line and, for version 2, the next id; 0 when it is not one. */
static int groups_header(char *line, uint32_t *next)
{
    char *end;
    if (!strncmp(line, GROUPS_HEADER, sizeof(GROUPS_HEADER) - 1) && group_id(line + sizeof(GROUPS_HEADER) - 1, next, &end) && !strcmp(end, "\n")) return 2;
    *next = 1;
    return strcmp(line, GROUPS_HEADER_V1) ? 0 : 1;
}
int wab_groups_load(const char *dir, struct wab_group *g, unsigned cap)
{
    char path[600]; if (snprintf(path, sizeof(path), "%s/groups.tsv", dir) >= (int)sizeof(path)) return -ENAMETOOLONG;   /* l10n-ignore: on-disk name */
    FILE *f = fopen(path, "r"); if (!f) return errno == ENOENT ? 0 : -errno;
    char *line = malloc(WAB_GROUP_MEMBERS * 260 + 128); if (!line) { fclose(f); return -ENOMEM; }
    int e = 0, version = 0; unsigned n = 0; uint32_t next = 1;
    if (!fgets(line, WAB_GROUP_MEMBERS * 260 + 128, f) || !(version = groups_header(line, &next))) e = -EINVAL;
    while (!e && fgets(line, WAB_GROUP_MEMBERS * 260 + 128, f)) {
        char *end = strchr(line, '\n'); if (!end) { e = -EINVAL; break; } *end = 0;
        if (!*line) continue;
        if (n >= cap) { e = -EFBIG; break; }
        struct wab_group *x = &g[n]; memset(x, 0, sizeof(*x));
        char *field = line, *tab; unsigned k = 0;
        x->id = n + 1;                                             /* version 1: the position (the one-time migration) */
        if (version == 2) {
            char *after;
            if (!group_id(line, &x->id, &after) || *after != '\t' || x->id >= next) { e = -EINVAL; break; }
            for (unsigned j = 0; j < n; j++) if (g[j].id == x->id) e = -EINVAL;
            if (e) break;
            field = after + 1;
        }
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
int wab_groups_save(const char *dir, struct wab_group *g, unsigned count)
{
    char path[600], tmp[620];
    if (snprintf(path, sizeof(path), "%s/groups.tsv", dir) >= (int)sizeof(path)) return -ENAMETOOLONG;   /* l10n-ignore: on-disk name */
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    /* The next id: the stored file's, above every id in the list; a new group (id 0) takes it. */
    uint32_t next = 1;
    FILE *old = fopen(path, "r");
    if (old) { char head[80]; if (fgets(head, sizeof(head), old)) (void)groups_header(head, &next); fclose(old); }
    for (unsigned i = 0; i < count; i++) {
        if (!g[i].name[0] || !clean(g[i].name) || g[i].count > WAB_GROUP_MEMBERS || g[i].id > PEOPLE_ID_MAX) return -EINVAL;
        for (unsigned j = 0; j < i; j++) if (!strcasecmp(g[i].name, g[j].name)) return -EEXIST;
        for (unsigned j = 0; j < i; j++) if (g[i].id && g[i].id == g[j].id) return -EINVAL;
        for (unsigned m = 0; m < g[i].count; m++) if (!g[i].member[m][0] || !clean(g[i].member[m])) return -EINVAL;
        if (g[i].id >= next) next = g[i].id + 1;
    }
    uint32_t first = next;
    for (unsigned i = 0; i < count; i++) if (!g[i].id) { if (next > PEOPLE_ID_MAX) return -ENOSPC; next++; }
    FILE *f = fopen(tmp, "w"); if (!f) return -errno;
    fprintf(f, "%s%u\n", GROUPS_HEADER, (unsigned)next);
    for (unsigned i = 0; i < count; i++) {
        uint32_t id = g[i].id ? g[i].id : first++;
        fprintf(f, "%u\t%s", (unsigned)id, g[i].name);
        for (unsigned m = 0; m < g[i].count; m++) { fputc('\t', f); fputs(g[i].member[m], f); }
        fputc('\n', f);
    }
    int e = fflush(f) || fsync(fileno(f)) ? -errno : 0;
    if (fclose(f) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) unlink(tmp);
    if (!e) { uint32_t given = next; for (unsigned i = count; i--;) if (!g[i].id) g[i].id = --given; }   /* the ids written, in order */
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
