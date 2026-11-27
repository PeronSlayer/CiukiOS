/* fx-sshchk item 7: DIR as cmd.exe prints it, for the Terminal window and
 * the console front-end (cmd, the SSH session). Included by commands.c.
 *
 * Microsoft, "dir" (Windows Commands reference,
 * https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/dir):
 * - the header shows the volume label and serial number, then
 *   " Directory of <path>"; every entry has its date and time, <DIR> or its
 *   size with the thousands separator (/-C drops it); the summary gives the
 *   files listed with their total size and the free space in bytes;
 * - without /A "all files except hidden and system files"; /A alone shows
 *   every file; /A:<d h s r a i l>, '-' meaning "not";
 * - /B bare names (full paths with /S; overrides /W); /S every matching
 *   entry in the folder and all its subfolders; /W wide, names in columns,
 *   folders in brackets; /P one screen at a time; /O:<n e g s d>, '-'
 *   reverses, /O alone is folders first then names; /L lower case.
 * Dates use the regional short-date order and separator with a four-digit
 * year and two-digit day and month, times the regional 12/24-hour clock
 * (cmd's GetLocaleInfo iDate/sDate/iTime): 21/11/2026  15:16 under it_IT,
 * 11/21/2026  03:16 PM under en_US. Round 3: the pictures are the session
 * user's own Regional Settings (the session's desktop.cfg over the
 * machine's, libciuki regional_file.h, as setlocale reads them), not the
 * process locale, which spawn sets to "C" (LC_ALL) in every session.
 * Round 3 also: /Q "Displays file ownership information" (the OWNER store's
 * uid, named as LookupAccountSid names it), /X "Displays the short names
 * generated for non-8dot3 file names ... the short name is inserted before
 * the long name", /T:C|A|W "Specifies which time field to display or to use
 * for sorting" (creation, last access, last written). The switch
 * interplay as Wine's cmd (programs/cmd/directory.c WCMD_list_directory):
 * /B turns /X off, /B and /X turn /W off, /W turns /Q off; /O:D sorts by the
 * /T field. Round 4 decision 3, column order checked against Windows: the
 * owner is exactly 23 columns, cut and never followed by a separator when
 * longer (Windows 10 `dir /q` captures in
 * https://github.com/msys2/MSYS2-packages/issues/3734:
 * "<DIR>          NT SERVICE\\TrustedInsta." and
 * "1 229 BUILTIN\\Administrators hosts.default", backslashes doubled
 * here), and the short name, 13 columns, comes right before the long
 * name as Microsoft's page says ("the short name is inserted before the
 * long name"), so after the owner when both are on. Wine prints the
 * short name before the owner and pads the owner without cutting it;
 * ReactOS (base/shell/cmd/dir.c) parses /Q but prints no owner and puts
 * the short name in " %-12s" before the name.
 * The system's internal folders (/dev, /mnt, /tmp: fm_internal_attributes)
 * are hidden+system, so they appear only with /A; /S never descends into
 * them (they are mount points, which DIR /S does not follow as it does not
 * follow junctions). */
#include <time.h>
#include "../../sdk/libciuki/regional_file.h"
#pragma weak term_disk_serial
#pragma weak term_accounts_snapshot
#pragma weak term_account_owner

enum { DIR_ATTR_R = 0x01u, DIR_ATTR_H = 0x02u, DIR_ATTR_S = 0x04u, DIR_ATTR_D = 0x10u, DIR_ATTR_A = 0x20u,
       DIR_ATTR_L = 0x400u, DIR_ATTR_I = 0x2000u };
#define DIR_DEPTH 48
struct dir_opts {
    uint32_t want, refuse; int all, bare, recurse, wide, pause, plain, lower, owner, short_names;
    char time_field;  /* 'W' last written (default), 'C' creation, 'A' last access */
    char order[12];   /* sort keys, upper case = ascending, lower case = descending; "" unsorted */
};
struct dir_item { char *name; struct fm_meta meta; char alias[16]; };
struct dir_list { struct dir_item *v; unsigned count, cap; const char *folder; };
struct dir_run {
    struct terminal *t; const struct dir_opts *o; const char *pattern;
    uint64_t files, dirs, bytes, total_files, total_bytes; unsigned lines, listed_dirs; int found;
    char drive;
    struct regional *region;   /* the session user's Regional Settings (round 3) */
    void *accounts;            /* /Q: term_accounts_snapshot */
};

/* "dd/MM/yyyy  HH:mm" from the Regional Settings short date and time
 * pictures (Windows forms, regional_model.h: d dd M MM y yy yyyy, h hh H HH
 * mm ss tt, quoted text): day, month and year in the picture's order with
 * its separator, always two-digit day and month and a four-digit year as
 * cmd prints them; an 'h' (12-hour) picture gives "hh:mm AM". */
size_t term_dir_stamp(const char *date_pic, const char *time_pic, const char *am, const char *pm, const struct tm *tm, char *out, size_t cap)
{
    char order[4] = ""; char sep = 0; unsigned k = 0; int h12 = 0, quote = 0;
    for (const char *p = date_pic ? date_pic : ""; *p && k < 3; p++) {
        if (*p == '\'') { quote = !quote; continue; }
        if (quote) continue;
        char c = *p == 'd' ? 'd' : *p == 'M' ? 'm' : *p == 'y' ? 'y' : 0;
        if (!c) { if (!sep && k && *p != ' ' && *p != ',' && *p != 'g') sep = *p; continue; }
        while (p[1] == *p) p++;
        if (!strchr(order, c)) { order[k++] = c; order[k] = 0; }
    }
    if (k != 3) snprintf(order, sizeof(order), "mdy");
    if (!sep) sep = '/';
    quote = 0;
    for (const char *p = time_pic ? time_pic : ""; *p; p++) {
        if (*p == '\'') { quote = !quote; continue; }
        if (!quote && *p == 'h') h12 = 1;
    }
    char date[16]; size_t n = 0;
    for (unsigned i = 0; i < 3; i++) {
        if (i) date[n++] = sep;
        int v = order[i] == 'd' ? tm->tm_mday : order[i] == 'm' ? tm->tm_mon + 1 : tm->tm_year + 1900;
        n += (size_t)snprintf(date + n, sizeof(date) - n, order[i] == 'y' ? "%04d" : "%02d", v);
    }
    if (!h12) return (size_t)snprintf(out, cap, "%s  %02d:%02d", date, tm->tm_hour, tm->tm_min);
    int hour = tm->tm_hour % 12 ? tm->tm_hour % 12 : 12;
    const char *mark = tm->tm_hour < 12 ? (am && am[0] ? am : "AM") : (pm && pm[0] ? pm : "PM");
    return (size_t)snprintf(out, cap, "%s  %02d:%02d %s", date, hour, tm->tm_min, mark);
}
static void dir_when(const struct dir_run *r, int64_t when, char *out, size_t cap)
{
    time_t v = (time_t)when; struct tm tm;
    if (when <= 0 || !localtime_r(&v, &tm)) { memset(&tm, 0, sizeof(tm)); tm.tm_year = 80; tm.tm_mday = 1; }
    const struct regional *g = r->region;
    if (g) term_dir_stamp(g->value[REG_DATE], g->value[REG_TIME], g->value[REG_AM], g->value[REG_PM], &tm, out, cap);
    else term_dir_stamp("M/d/yy", "h:mm:ss tt", "AM", "PM", &tm, out, cap);   /* l10n-ignore: en_US pictures */
}
/* The time /T selects (/O:D sorts by it too); the last write time when the
 * file system does not keep the other one. */
static int64_t dir_time(char field, const struct fm_meta *m)
{
    if (field == 'C' && (m->time_mask & FM_TIME_CREATED)) return m->created;
    if (field == 'A' && (m->time_mask & FM_TIME_ACCESSED)) return m->accessed;
    return m->modified;
}

static void number_text(uint64_t v, char *out, size_t cap)
{ if (term_group) term_group(v, out, cap); else snprintf(out, cap, "%llu", (unsigned long long)v); }
static void dir_number(const struct dir_opts *o, uint64_t v, char *out, size_t cap)
{ if (o->plain) snprintf(out, cap, "%llu", (unsigned long long)v); else number_text(v, out, cap); }

/* Every line goes through here: /P pauses after a screenful. */
static int dir_put(struct dir_run *r, const char *text)
{
    term_write(r->t, text);
    for (const char *p = text; *p; p++) if (*p == '\n') r->lines++;
    if (r->o->pause && r->lines + 1 >= (r->t->rows > 4 ? r->t->rows : 24)) {
        r->lines = 0;
        int e = term_pause(r->t);
        if (e && e != -ENOSYS) return e;
    }
    if (r->t->interrupted) return -EINTR;
    return r->t->capture_error;
}

/* The attribute bits DIR filters on (FAT bits, D for a folder). */
static uint32_t dir_bits(const struct fm_meta *m) { return (m->attributes & ~(uint32_t)DIR_ATTR_D & ~FM_ATTR_VIEW) | (m->type == FM_DIR ? DIR_ATTR_D : 0); }
static int dir_shown(const struct dir_opts *o, const struct fm_meta *m)
{
    uint32_t a = dir_bits(m);
    if (o->all) return 1;
    if (o->want || o->refuse) return (a & o->want) == o->want && !(a & o->refuse);
    return !(a & (DIR_ATTR_H | DIR_ATTR_S));
}

static int dir_collect(const char *name, const struct fm_meta *m, void *ctx)
{
    struct dir_list *l = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (l->count == l->cap) {
        unsigned cap = l->cap ? l->cap * 2 : 64;
        if (cap > 1u << 20) return -E2BIG;
        struct dir_item *v = realloc(l->v, cap * sizeof(*v));
        if (!v) return -ENOMEM;
        l->v = v; l->cap = cap;
    }
    char *copy = strdup(name);
    if (!copy) return -ENOMEM;
    l->v[l->count].name = copy; l->v[l->count].meta = *m; l->v[l->count].alias[0] = 0;
    if (l->folder && fm_hidden(l->folder, name)) l->v[l->count].meta.attributes |= FM_ATTR_INTERNAL;   /* whatever the file system says */
    l->count++;
    return 0;
}
static void dir_free(struct dir_list *l)
{
    for (unsigned i = 0; i < l->count; i++) free(l->v[i].name);
    free(l->v); memset(l, 0, sizeof(*l));
}
static const char *dir_ext(const char *name) { const char *d = strrchr(name, '.'); return d && d != name ? d + 1 : ""; }
static int dir_casecmp(const char *a, const char *b)
{
    for (;; a++, b++) { unsigned x = lower((unsigned char)*a), y = lower((unsigned char)*b); if (x != y || !x) return (int)x - (int)y; }
}
static const char *dir_sort_keys;
static char dir_sort_time = 'W';
static int dir_compare(const void *pa, const void *pb)
{
    const struct dir_item *a = pa, *b = pb;
    for (const char *k = dir_sort_keys; *k; k++) {
        int r = 0, up = *k >= 'A' && *k <= 'Z';
        switch (*k | 0x20) {
        case 'n': r = dir_casecmp(a->name, b->name); break;
        case 'e': r = dir_casecmp(dir_ext(a->name), dir_ext(b->name)); break;
        case 'g': r = (b->meta.type == FM_DIR) - (a->meta.type == FM_DIR); break;
        case 's': r = (a->meta.type == FM_DIR ? 0 : a->meta.size) < (b->meta.type == FM_DIR ? 0 : b->meta.size) ? -1 :
                      (a->meta.type == FM_DIR ? 0 : a->meta.size) > (b->meta.type == FM_DIR ? 0 : b->meta.size); break;
        case 'd': { int64_t x = dir_time(dir_sort_time, &a->meta), y = dir_time(dir_sort_time, &b->meta); r = x < y ? -1 : x > y; break; }
        }
        if (r) return up ? r : -r;
    }
    return 0;
}

/* /Q, /X, /T: what the listing does not carry (the creation and access
 * times, the owner, the 8.3 alias), read per entry like cmd's FindFirstFile
 * data and GetFileSecurity. An entry that vanished keeps its listing data. */
static int dir_details(struct dir_run *r, const char *folder, struct dir_list *l)
{
    struct terminal *t = r->t; const struct dir_opts *o = r->o;
    char *full = malloc(FM_PATH);
    if (!full) return -ENOMEM;
    for (unsigned i = 0; i < l->count; i++) {
        struct dir_item *it = &l->v[i];
        if (fm_join(full, folder, it->name)) continue;
        struct fm_meta m;
        if ((o->owner || o->time_field != 'W') && !t->host.fs.stat_path(t->host.fs.ctx, full, &m)) {
            it->meta.created = m.created; it->meta.accessed = m.accessed; it->meta.time_mask = m.time_mask;
            it->meta.uid = m.uid; it->meta.owner_known = m.owner_known;
        }
        char alias[16];
        if (o->short_names && t->host.short_name && !t->host.short_name(t->host.ctx, full, alias) && memchr(alias, 0, sizeof(alias)) &&
            dir_casecmp(alias, it->name))   /* an 8.3 name has no other short name */
            snprintf(it->alias, sizeof(it->alias), "%s", alias);
    }
    free(full);
    return 0;
}

static void dir_display(char *out, const char *path)
{ if (fm_display_path(out, path)) snprintf(out, FM_PATH, "%s", path); }
static void dir_lower(char *s) { for (; *s; s++) *s = (char)lower((unsigned char)*s); }
/* round 4: text in a field of exactly `width` characters, cut or padded with
 * spaces, counting UTF-8 characters as cmd counts WCHARs (an account named
 * with accents keeps the columns aligned and is never cut inside a
 * character). Returns the bytes written. */
static size_t dir_column(char *out, size_t cap, const char *text, unsigned width)
{
    size_t at = 0; unsigned chars = 0;
    if (!cap) return 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && chars < width;) {
        size_t n = 1;
        while ((p[n] & 0xc0u) == 0x80u) n++;   /* continuation bytes of this character */
        if (at + n >= cap) break;
        memcpy(out + at, p, n); at += n; p += n; chars++;
    }
    while (chars < width && at + 1 < cap) { out[at++] = ' '; chars++; }
    out[at] = 0;
    return at;
}

/* The entries of one folder that match; prints them; 0 or -errno. */
static int dir_folder(struct dir_run *r, const char *folder, int depth)
{
    struct terminal *t = r->t; const struct dir_opts *o = r->o;
    struct dir_list l = {0};
    l.folder = folder;
    int e = t->host.fs.list(t->host.fs.ctx, folder, FM_LIST_METADATA, dir_collect, &l);
    if (e) { dir_free(&l); return e; }
    unsigned keep = 0;
    for (unsigned i = 0; i < l.count; i++) {
        if (!wildcard(r->pattern, l.v[i].name) || !dir_shown(o, &l.v[i].meta)) { free(l.v[i].name); continue; }
        l.v[keep++] = l.v[i];
    }
    l.count = keep;
    if ((o->owner || o->short_names || o->time_field != 'W') && (e = dir_details(r, folder, &l))) { dir_free(&l); return e; }
    if (o->order[0]) { dir_sort_keys = o->order; dir_sort_time = o->time_field; qsort(l.v, l.count, sizeof(*l.v), dir_compare); }
    char *display = malloc(FM_PATH), *line = malloc(FM_PATH + 96);
    if (!display || !line) { free(display); free(line); dir_free(&l); return -ENOMEM; }
    dir_display(display, folder);
    uint64_t files = 0, bytes = 0, dirs = 0;
    if (l.count) {
        r->found = 1;
        if (!o->bare) {
            snprintf(line, FM_PATH + 96, _(" Directory of %s\n\n"), display);
            if ((e = dir_put(r, line))) goto out;
        }
        size_t width = 0;
        if (o->wide && !o->bare) for (unsigned i = 0; i < l.count; i++) { size_t w = strlen(l.v[i].name) + (l.v[i].meta.type == FM_DIR ? 2 : 0); if (w > width) width = w; }
        unsigned columns = width ? (unsigned)(79 / (width + 2)) : 1, column = 0;
        if (!columns) columns = 1;
        for (unsigned i = 0; i < l.count; i++) {
            const struct dir_item *it = &l.v[i];
            int folder_entry = it->meta.type == FM_DIR;
            if (folder_entry) dirs++; else { files++; bytes += it->meta.size; }
            char name[FM_NAME + 2]; snprintf(name, sizeof(name), "%s", it->name);
            if (o->lower) dir_lower(name);
            if (o->bare) {
                if (o->recurse) snprintf(line, FM_PATH + 96, "%s%s%s\n", display, display[0] && display[strlen(display) - 1] == '\\' ? "" : "\\", name);
                else snprintf(line, FM_PATH + 96, "%s\n", name);
            } else if (o->wide) {
                char cell[FM_NAME + 4]; snprintf(cell, sizeof(cell), folder_entry ? "[%s]" : "%s", name);
                if (++column == columns || i + 1 == l.count) { snprintf(line, FM_PATH + 96, "%s\n", cell); column = 0; }
                else snprintf(line, FM_PATH + 96, "%-*s", (int)(width + 2), cell);
            } else {
                char when[48], size[32], columns_text[128] = "", owner[64] = "", alias[16];
                dir_when(r, dir_time(o->time_field, &it->meta), when, sizeof(when));
                size_t at = 0;
                if (o->owner) {   /* round 4: exactly 23 columns, cut like cmd's (NT SERVICE\TrustedInsta) */
                    if (it->meta.owner_known && term_account_owner) term_account_owner(t, r->accounts, it->meta.uid, owner, sizeof(owner));
                    at += dir_column(columns_text + at, sizeof(columns_text) - at, owner, 23);
                }
                if (o->short_names) {   /* "inserted before the long name": after the owner */
                    snprintf(alias, sizeof(alias), "%s", it->alias);
                    if (o->lower) dir_lower(alias);
                    snprintf(columns_text + at, sizeof(columns_text) - at, "%-13s", alias);
                }
                if (folder_entry) snprintf(line, FM_PATH + 96, "%s    <DIR>          %s%s\n", when, columns_text, name);  /* l10n-ignore: cmd's column */
                else { dir_number(o, it->meta.size, size, sizeof(size)); snprintf(line, FM_PATH + 96, "%s %17s %s%s\n", when, size, columns_text, name); }
            }
            if ((e = dir_put(r, line))) goto out;
        }
        if (!o->bare) {
            char a[32], b[32];
            dir_number(o, files, a, sizeof(a)); dir_number(o, bytes, b, sizeof(b));
            snprintf(line, FM_PATH + 96, _("%16s File(s) %14s bytes\n"), a, b);
            if ((e = dir_put(r, line))) goto out;
            if (o->recurse && (e = dir_put(r, "\n"))) goto out;
        }
    }
    r->files += files; r->bytes += bytes; r->dirs += dirs;
    if (o->recurse && depth < DIR_DEPTH) {
        /* every subfolder, matching or not, hidden ones too, never the internal mount points */
        dir_free(&l);
        l.folder = folder;
        e = t->host.fs.list(t->host.fs.ctx, folder, FM_LIST_METADATA, dir_collect, &l);
        if (e) goto out;
        if (o->order[0]) { dir_sort_keys = o->order; qsort(l.v, l.count, sizeof(*l.v), dir_compare); }
        char *child = malloc(FM_PATH);
        if (!child) { e = -ENOMEM; goto out; }
        for (unsigned i = 0; !e && i < l.count; i++) {
            if (l.v[i].meta.type != FM_DIR || fm_hidden(folder, l.v[i].name) || (l.v[i].meta.attributes & FM_ATTR_VIEW)) continue;
            if (fm_join(child, folder, l.v[i].name)) continue;
            if (t->host.pump) t->host.pump(t->host.ctx);
            e = dir_folder(r, child, depth + 1);
            if (e == -EACCES || e == -EPERM) e = 0;   /* a folder this user may not list is skipped, as cmd does */
        }
        free(child);
    }
out:
    free(display); free(line); dir_free(&l);
    return e;
}

/* Parses one switch ("/A:HS", "/-C", "/O-D", ...); 0 or -EINVAL. */
static int dir_switch(struct dir_opts *o, const char *s)
{
    if (s[0] != '/' || !s[1]) return -EINVAL;
    const char *p = s + 1;
    int negate = *p == '-'; if (negate) p++;
    char c = (char)lower((unsigned char)*p++);
    if (*p == ':') p++;
    switch (c) {
    case 'a': {
        if (negate) return -EINVAL;
        o->want = o->refuse = 0; o->all = !*p;
        for (; *p; p++) {
            int not = *p == '-'; if (not) p++;
            uint32_t bit = 0;
            switch (lower((unsigned char)*p)) {
            case 'd': bit = DIR_ATTR_D; break; case 'h': bit = DIR_ATTR_H; break; case 's': bit = DIR_ATTR_S; break;
            case 'r': bit = DIR_ATTR_R; break; case 'a': bit = DIR_ATTR_A; break; case 'i': bit = DIR_ATTR_I; break;
            case 'l': bit = DIR_ATTR_L; break; default: return -EINVAL;
            }
            if (not) o->refuse |= bit; else o->want |= bit;
        }
        return 0;
    }
    case 'o': {
        if (negate) return -EINVAL;
        size_t k = 0;
        if (!*p) { snprintf(o->order, sizeof(o->order), "GN"); return 0; }
        for (; *p && k + 1 < sizeof(o->order); p++) {
            int down = *p == '-'; if (down) p++;
            char key = (char)lower((unsigned char)*p);
            if (!strchr("negsd", key) || !key) return -EINVAL;
            o->order[k++] = down ? key : (char)(key - 32);
        }
        if (*p) return -EINVAL;
        o->order[k] = 0;
        return 0;
    }
    case 'c': if (*p) return -EINVAL; o->plain = negate; return 0;
    case 'b': case 's': case 'w': case 'p': case 'l': case 'n': case '4': case 'x': case 'q':
        if (*p) return -EINVAL;
        if (c == 'b') o->bare = !negate; else if (c == 's') o->recurse = !negate; else if (c == 'w') o->wide = !negate;
        else if (c == 'p') o->pause = !negate; else if (c == 'l') o->lower = !negate;
        else if (c == 'q') o->owner = !negate; else if (c == 'x') o->short_names = !negate;
        return 0;   /* /N, /4: cmd's default long format and four-digit years */
    case 't':   /* /T, /T:W last written; /T:C creation; /T:A last access */
        if (negate || (*p && (!strchr("cawCAW", *p) || p[1]))) return -EINVAL;
        o->time_field = *p ? (char)(lower((unsigned char)*p) - 32) : 'W';
        return 0;
    default: return -EINVAL;
    }
}

/* The volume lines of the drive of `path` (once per drive). */
static int dir_volume(struct dir_run *r, const char *path, char *line, size_t cap)
{
    int letter = fm_volume(path);
    if (letter < 'A' || letter > 'Z' || letter == r->drive) return 0;
    r->drive = (char)letter;
    char label[33] = "";
    unsigned drive = (unsigned)(letter - 'A');
    if (!r->t->host.label_get || r->t->host.label_get(r->t->host.ctx, drive, label)) label[0] = 0;
    if (label[0]) snprintf(line, cap, _(" Volume in drive %c is %s\n"), letter, label);
    else snprintf(line, cap, _(" Volume in drive %c has no label.\n"), letter);
    int e = dir_put(r, line);
    uint32_t serial = term_disk_serial ? term_disk_serial(drive) : 0;
    if (!e && serial) { snprintf(line, cap, _(" Volume Serial Number is %04X-%04X\n"), (unsigned)(serial >> 16), (unsigned)(serial & 0xffffu)); e = dir_put(r, line); }
    if (!e) e = dir_put(r, "\n");
    return e;
}

static int dir_footer(struct dir_run *r, const char *path, char *line, size_t cap)
{
    char a[32], b[32]; int e = 0;
    if (r->o->recurse) {
        if ((e = dir_put(r, _("     Total Files Listed:\n")))) return e;
        dir_number(r->o, r->files, a, sizeof(a)); dir_number(r->o, r->bytes, b, sizeof(b));
        snprintf(line, cap, _("%16s File(s) %14s bytes\n"), a, b);
        if ((e = dir_put(r, line))) return e;
    }
    int letter = fm_volume(path);
    uint64_t total = 0, free_bytes = 0;
    dir_number(r->o, r->dirs, a, sizeof(a));
    if (letter >= 'A' && letter <= 'Z' && r->t->host.space && !r->t->host.space(r->t->host.ctx, (unsigned)(letter - 'A'), &total, &free_bytes)) {
        dir_number(r->o, free_bytes, b, sizeof(b)); snprintf(line, cap, _("%16s Dir(s) %15s bytes free\n"), a, b);
    } else snprintf(line, cap, _("%16s Dir(s)\n"), a);
    return dir_put(r, line);
}

/* Computer (no drive): the volumes, as before. */
struct dir_volumes { struct terminal *t; uint64_t dirs; };
static int dir_volume_entry(const char *name, const struct fm_meta *m, void *ctx)
{
    struct dir_volumes *v = ctx; (void)m;
    term_printf(v->t, "<DIR>          %s\n", name); v->dirs++;   /* l10n-ignore: cmd's column */
    return 0;
}

static int directory_command(struct terminal *t, int n, char **a)
{
    struct dir_opts o; memset(&o, 0, sizeof(o)); o.time_field = 'W';
    const char *paths[TERM_ARGS]; int count = 0;
    for (int i = 1; i < n; i++) {
        /* a word that parses as a DIR switch is one (/S, /AD, /O-D, /-C); another
         * "/x" or "/x:..." is an invalid switch; anything else is a path (the
         * Terminal also takes POSIX paths such as /Documents) */
        struct dir_opts trial = o;
        if (a[i][0] == '/' && !dir_switch(&trial, a[i])) o = trial;
        else if (a[i][0] == '/' && a[i][1] && (!a[i][2] || a[i][2] == ':')) { term_printf(t, _("Invalid switch - \"%s\".\n"), a[i] + 1); return 1; }
        else if (count < TERM_ARGS) paths[count++] = a[i];
    }
    if (o.bare) o.short_names = 0;   /* Wine cmd: bare drops /X, bare or /X drops /W, /W drops /Q */
    if (o.bare || o.short_names) o.wide = 0;
    if (o.wide) o.owner = 0;
    if (!count) paths[count++] = t->cwd[0] ? t->cwd : "Computer";   /* l10n-ignore: namespace name */
    struct dir_run r; memset(&r, 0, sizeof(r));
    r.t = t; r.o = &o;
    r.region = malloc(sizeof(*r.region));
    if (r.region) reg_session_region(r.region, REG_FILE, reg_session_file());
    if (o.owner && term_accounts_snapshot) r.accounts = term_accounts_snapshot(t);
    char *path = malloc(FM_PATH), *folder = malloc(FM_PATH), *line = malloc(FM_PATH + 96);
    int e = path && folder && line ? 0 : -ENOMEM, missing = 0;
    for (int k = 0; !e && k < count; k++) {
        if ((e = term_path(t, paths[k], path))) break;
        if (!path[0]) {   /* Computer */
            struct dir_volumes v = {t, 0};
            e = fm_volumes(&t->host.fs, dir_volume_entry, &v);
            if (!e) { char d[32]; number_text(v.dirs, d, sizeof(d)); term_printf(t, _("%16s Dir(s)\n"), d); }
            continue;
        }
        const char *pattern = "*";
        struct fm_meta m;
        if (strpbrk(path, "*?")) {
            if (fm_parent(folder, path) || strpbrk(folder, "*?")) { e = -EINVAL; break; }
            pattern = fm_basename(path);
        } else {
            int s = t->host.fs.stat_path(t->host.fs.ctx, path, &m);
            if (s == -ENOENT && !o.recurse) {
                if (!o.bare && (e = dir_volume(&r, path, line, FM_PATH + 96))) break;
                term_write(t, _("File Not Found\n")); missing = 1; continue;
            }
            if (s == -ENOENT) { if (fm_parent(folder, path)) { e = -ENOENT; break; } pattern = fm_basename(path); }
            else if (s) { e = s; break; }
            else if (m.type != FM_DIR) { if (fm_parent(folder, path)) { e = -EINVAL; break; } pattern = fm_basename(path); }
            else snprintf(folder, FM_PATH, "%s", path);
        }
        r.pattern = pattern; r.found = 0;
        if (!o.bare && (e = dir_volume(&r, folder, line, FM_PATH + 96))) break;
        if ((e = dir_folder(&r, folder, 0))) break;
        if (!r.found) {
            if (!o.bare && !o.recurse) { dir_display(path, folder); snprintf(line, FM_PATH + 96, _(" Directory of %s\n\n"), path); if ((e = dir_put(&r, line))) break; }
            term_write(t, _("File Not Found\n")); missing = 1;
        } else if (!o.bare && (e = dir_footer(&r, folder, line, FM_PATH + 96))) break;
        r.files = r.bytes = r.dirs = 0;
    }
    free(path); free(folder); free(line); free(r.region); free(r.accounts);
    if (e) return e;
    return missing ? 1 : 0;
}
