/* fx-area-selftest: manifest, report, request and log-slice model (model.h).
 * SPDX-License-Identifier: MIT */
#include "model.h"
#include "pointer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kind_names[AT_KIND_COUNT] = {
    "none", "program", "menu", "frames", "scroll", "gl", "win32", "dos", "installer", "standby", "keys", "kernel", "input", "files", "game", "logon", "session", "ui", "desk"
};
static const char *const status_names[AT_STATUS_COUNT] = {"PENDING", "PASS", "FAIL", "SKIP", "UNCHECKED", "KERNEL"};

const char *at_kind_name(unsigned kind) { return kind < AT_KIND_COUNT ? kind_names[kind] : "none"; }
unsigned at_kind_parse(const char *name)
{
    for (unsigned i = 1; i < AT_KIND_COUNT; i++) if (name && !strcmp(name, kind_names[i])) return i;
    return AT_KIND_NONE;
}
const char *at_status_name(unsigned status) { return status < AT_STATUS_COUNT ? status_names[status] : "PENDING"; }
unsigned at_status_parse(const char *name)
{
    for (unsigned i = 0; i < AT_STATUS_COUNT; i++) if (name && !strcmp(name, status_names[i])) return i;
    return AT_STATUS_COUNT;
}

uint32_t at_fnv1a(const void *data, size_t length, uint32_t seed)
{
    const uint8_t *p = data; uint32_t h = seed;
    for (size_t i = 0; i < length; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

/* ---- tokens ------------------------------------------------------------ */
/* Splits one line into words; a value may be "quoted" (no escapes). Words are
 * written NUL-terminated into the line buffer. Returns the word count. */
static unsigned split(char *line, char *words[], unsigned cap)
{
    unsigned n = 0; char *p = line;
    while (*p && n < cap) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') break;
        words[n++] = p;
        char *w = p; int quoted = 0;
        while (*p && (quoted || (*p != ' ' && *p != '\t'))) {
            if (*p == '"') { quoted = !quoted; p++; continue; }
            *w++ = *p++;
        }
        if (*p) p++;
        *w = 0;
    }
    return n;
}
static int copy_field(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) return -1;
    memcpy(dst, src, n + 1);
    return 0;
}
static int row_id_valid(const char *s)
{
    size_t n = strlen(s), i = 0;
    if (n < 3 || n >= AT_ROW_ID_MAX || s[0] < 'A' || s[0] > 'Z') return 0;
    while ((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9')) i++;
    if (s[i] != '-') return 0;
    i++;
    if (s[i] < '0' || s[i] > '9') return 0;
    while (s[i] >= '0' && s[i] <= '9') i++;
    if (s[i] >= 'a' && s[i] <= 'z') i++;
    return !s[i];
}
static int id_valid(const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= AT_ID_MAX) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == '_' || s[i] == '-')) return 0;
    return 1;
}
static int fail(char *error, size_t cap, unsigned line, const char *what, const char *detail)
{
    if (error && cap) snprintf(error, cap, "line %u: %s%s%s", line, what, detail ? " " : "", detail ? detail : "");
    return -1;
}

int at_manifest_check_index(const struct at_manifest *m, const char *id)
{
    for (unsigned i = 0; i < m->check_count; i++) if (!strcmp(m->checks[i].id, id)) return (int)i;
    return -1;
}
int at_manifest_row_index(const struct at_manifest *m, const char *id)
{
    for (unsigned i = 0; i < m->row_count; i++) if (!strcmp(m->rows[i].id, id)) return (int)i;
    return -1;
}

static int parse_check(struct at_manifest *m, char *words[], unsigned n, unsigned line, char *error, size_t cap)
{
    if (n < 2 || !id_valid(words[1])) return fail(error, cap, line, "bad check id", n > 1 ? words[1] : NULL);
    if (at_manifest_check_index(m, words[1]) >= 0) return fail(error, cap, line, "duplicate check", words[1]);
    if (m->check_count >= AT_CHECKS_MAX) return fail(error, cap, line, "too many checks", NULL);
    struct at_check *c = &m->checks[m->check_count];
    memset(c, 0, sizeof(*c));
    strcpy(c->id, words[1]);
    c->area = AT_AREAS; c->bound_ms = 10000;
    unsigned expects = 0, rejects = 0;
    for (unsigned k = 2; k < n; k++) {
        char *eq = strchr(words[k], '=');
        if (!eq) return fail(error, cap, line, "expected key=value:", words[k]);
        *eq = 0; const char *key = words[k], *value = eq + 1;
        if (!strcmp(key, "kind")) { if (!(c->kind = at_kind_parse(value))) return fail(error, cap, line, "unknown kind", value); }
        else if (!strcmp(key, "area")) {
            char *end; unsigned long a = strtoul(value, &end, 10);
            if (*end || !*value || a >= AT_AREAS) return fail(error, cap, line, "bad area", value);
            c->area = (unsigned)a;
        } else if (!strcmp(key, "bound")) {
            char *end; unsigned long b = strtoul(value, &end, 10);
            if (*end || !*value || b < 100 || b > 900000) return fail(error, cap, line, "bad bound", value);
            c->bound_ms = (unsigned)b;
        } else if (!strcmp(key, "program")) { if (copy_field(c->program, sizeof(c->program), value)) return fail(error, cap, line, "program too long", NULL); }
        else if (!strcmp(key, "arg")) { if (copy_field(c->arg, sizeof(c->arg), value)) return fail(error, cap, line, "arg too long", NULL); }
        else if (!strcmp(key, "kernel")) { if (!id_valid(value) || copy_field(c->kernel, sizeof(c->kernel), value)) return fail(error, cap, line, "bad kernel id", value); }
        else if (!strcmp(key, "steps")) { if (!*value || copy_field(c->steps, sizeof(c->steps), value)) return fail(error, cap, line, "bad steps", NULL); }
        else if (!strcmp(key, "expect")) {
            if (expects >= AT_PREDICATES || !*value || copy_field(c->expect[expects], sizeof(c->expect[0]), value)) return fail(error, cap, line, "bad expect", value);
            expects++;
        } else if (!strcmp(key, "reject")) {
            if (rejects >= AT_PREDICATES || !*value || copy_field(c->reject[rejects], sizeof(c->reject[0]), value)) return fail(error, cap, line, "bad reject", value);
            rejects++;
        } else if (!strcmp(key, "rows")) {
            char *p = (char *)value;
            while (*p) {
                char *comma = strchr(p, ',');
                if (comma) *comma = 0;
                if (!row_id_valid(p)) return fail(error, cap, line, "bad row id", p);
                if (c->row_count >= AT_CHECK_ROWS) return fail(error, cap, line, "too many rows", NULL);
                for (unsigned r = 0; r < c->row_count; r++) if (!strcmp(c->rows[r], p)) return fail(error, cap, line, "duplicate row", p);
                strcpy(c->rows[c->row_count++], p);
                if (!comma) break;
                p = comma + 1;
            }
        } else return fail(error, cap, line, "unknown key", key);
    }
    if (!c->kind) return fail(error, cap, line, "check without kind", c->id);
    if (c->area >= AT_AREAS) return fail(error, cap, line, "check without area", c->id);
    if ((c->kind == AT_KIND_PROGRAM || c->kind == AT_KIND_GL || c->kind == AT_KIND_DOS) && !c->program[0])
        return fail(error, cap, line, "check needs program=", c->id);
    if (c->kind == AT_KIND_WIN32 && c->program[0] != '/') return fail(error, cap, line, "win32 check needs an absolute program=", c->id);
    if (c->kind == AT_KIND_KERNEL && !c->kernel[0]) return fail(error, cap, line, "kernel check needs kernel=", c->id);
    if (c->kind == AT_KIND_INPUT && (!c->arg[0] || !c->program[0])) return fail(error, cap, line, "input check needs arg=<chords> and program=", c->id);
    if (c->kind == AT_KIND_FILES) {   /* arg is the folder to enter: /<parent...>/<child>, a name of letters and digits */
        const char *slash = strrchr(c->arg, '/');
        if (c->arg[0] != '/' || !slash || slash == c->arg || !slash[1]) return fail(error, cap, line, "files check needs arg=/<parent>/<child>", c->id);
        for (const char *p = slash + 1; *p; p++)
            if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9')))
                return fail(error, cap, line, "files check child must be letters and digits", c->id);
        if (strcmp(c->program, "files")) return fail(error, cap, line, "files check needs program=files", c->id);
    }
    if ((c->kind == AT_KIND_UI) != (c->steps[0] != 0)) return fail(error, cap, line, "steps= belongs to a ui check, which needs it", c->id);
    if (c->kind == AT_KIND_UI) {   /* fx-rtfm: the script must parse here, not fail on the trial machine */
        static struct at_ui_step scratch[AT_UI_STEPS];
        char why[80];
        if (at_ui_parse(c->steps, scratch, AT_UI_STEPS, why, sizeof(why)) < 0) return fail(error, cap, line, why, c->id);
    }
    if (c->kind == AT_KIND_GAME) {   /* fx-gamecheck: the installed executable and a known recipe */
        if (c->program[0] != '/') return fail(error, cap, line, "game check needs an absolute program=", c->id);
        if (at_game_recipe(c->arg) == AT_GAME_NONE) return fail(error, cap, line, "game check needs arg=<recipe>", c->id);
        char route[AT_TEXT_MAX];   /* fx-t23verify: the Worms front end's key route is part of the recipe */
        if (at_game_recipe(c->arg) == AT_GAME_WORMSMATCH && at_game_route(c->arg, route, sizeof(route)))
            return fail(error, cap, line, "wormsmatch needs keys=<chords>", c->id);
    }
    if (c->kind == AT_KIND_DESK && at_desk_recipe(c->arg) == AT_DESK_NONE) return fail(error, cap, line, "desk check needs arg=<recipe>", c->id);
    m->check_count++;
    return 0;
}

int at_manifest_parse(struct at_manifest *m, const char *text, size_t length, char *error, size_t cap)
{
    memset(m, 0, sizeof(*m));
    if (error && cap) error[0] = 0;
    unsigned line_no = 0;
    size_t at = 0;
    char line[AT_MANIFEST_LINE_MAX];
    char *words[40];
    while (at < length) {
        size_t start = at;
        while (at < length && text[at] != '\n') at++;
        size_t n = at - start;
        if (at < length) at++;
        line_no++;
        while (n && (text[start + n - 1] == '\r' || text[start + n - 1] == ' ')) n--;
        if (n >= sizeof(line)) return fail(error, cap, line_no, "line too long", NULL);
        memcpy(line, text + start, n); line[n] = 0;
        unsigned w = split(line, words, sizeof(words) / sizeof(words[0]));
        if (!w) continue;
        if (!strcmp(words[0], "format")) {
            if (w != 2 || strcmp(words[1], "1")) return fail(error, cap, line_no, "unsupported format", w > 1 ? words[1] : NULL);
            m->format = AT_FORMAT;
        } else if (!m->format) return fail(error, cap, line_no, "format line must come first", NULL);
        else if (!strcmp(words[0], "area")) {
            char *end; unsigned long a = w >= 4 ? strtoul(words[1], &end, 10) : AT_AREAS;
            if (w != 4 || a >= AT_AREAS || *end || m->area_key[a][0]) return fail(error, cap, line_no, "bad area line", NULL);
            if (copy_field(m->area_key[a], sizeof(m->area_key[a]), words[2]) || copy_field(m->area_name[a], sizeof(m->area_name[a]), words[3]))
                return fail(error, cap, line_no, "area text too long", NULL);
            if (a + 1 > m->area_count) m->area_count = (unsigned)a + 1;
        } else if (!strcmp(words[0], "check")) {
            if (parse_check(m, words, w, line_no, error, cap)) return -1;
        } else if (!strcmp(words[0], "row")) {
            if (w < 3 || !row_id_valid(words[1])) return fail(error, cap, line_no, "bad row", w > 1 ? words[1] : NULL);
            if (at_manifest_row_index(m, words[1]) >= 0) return fail(error, cap, line_no, "duplicate row", words[1]);
            if (m->row_count >= AT_ROWS_MAX) return fail(error, cap, line_no, "too many rows", NULL);
            struct at_row *r = &m->rows[m->row_count];
            memset(r, 0, sizeof(*r)); strcpy(r->id, words[1]); r->area = AT_AREAS;
            for (unsigned k = 2; k < w; k++) {
                if (!strncmp(words[k], "area=", 5)) {
                    char *end; unsigned long a = strtoul(words[k] + 5, &end, 10);
                    if (*end || !words[k][5] || a >= AT_AREAS) return fail(error, cap, line_no, "bad row area", words[k]);
                    r->area = (unsigned)a;
                } else if (!strncmp(words[k], "gap=", 4)) {
                    if (!words[k][4] || copy_field(r->gap, sizeof(r->gap), words[k] + 4)) return fail(error, cap, line_no, "bad gap", words[k]);
                } else return fail(error, cap, line_no, "unknown row key", words[k]);
            }
            if (r->area >= AT_AREAS) return fail(error, cap, line_no, "row without area", r->id);
            m->row_count++;
        } else return fail(error, cap, line_no, "unknown directive", words[0]);
    }
    if (!m->format) return fail(error, cap, line_no, "empty manifest", NULL);
    for (unsigned i = 0; i < m->check_count; i++) {
        const struct at_check *c = &m->checks[i];
        if (!m->area_key[c->area][0]) return fail(error, cap, 0, "check names an undeclared area:", c->id);
        for (unsigned r = 0; r < c->row_count; r++)
            if (at_manifest_row_index(m, c->rows[r]) < 0) return fail(error, cap, 0, "check names an unknown row:", c->rows[r]);
    }
    for (unsigned i = 0; i < m->row_count; i++)
        if (!m->area_key[m->rows[i].area][0]) return fail(error, cap, 0, "row names an undeclared area:", m->rows[i].id);
    return 0;
}

void at_manifest_filter(struct at_manifest *m, const char *prefixes)
{
    if (!prefixes || !*prefixes) return;
    for (unsigned i = 0; i < m->check_count; i++) {
        struct at_check *c = &m->checks[i];
        int keep = 0;
        const char *p = prefixes;
        while (*p && !keep) {
            const char *comma = strchr(p, ',');
            size_t n = comma ? (size_t)(comma - p) : strlen(p);
            if (n && !strncmp(c->id, p, n)) keep = 1;
            p = comma ? comma + 1 : p + n;
        }
        if (!keep && c->kind != AT_KIND_KERNEL) { c->status = AT_SKIP; at_set_reason(c, "filtered"); }
    }
}

void at_rows_aggregate(struct at_manifest *m)
{
    for (unsigned r = 0; r < m->row_count; r++) {
        unsigned n = 0, pass = 0, failed = 0, kernel = 0, pending = 0;
        for (unsigned i = 0; i < m->check_count; i++) {
            const struct at_check *c = &m->checks[i];
            for (unsigned k = 0; k < c->row_count; k++) {
                if (strcmp(c->rows[k], m->rows[r].id)) continue;
                n++;
                switch (c->status) {
                case AT_PASS: pass++; break;
                case AT_FAIL: failed++; break;
                case AT_SKIP: break;
                case AT_KERNEL: kernel++; break;
                default: pending++; break;
                }
            }
        }
        unsigned s;
        if (!n) s = AT_UNCHECKED;
        else if (failed) s = AT_FAIL;
        else if (pending) s = AT_UNCHECKED;
        else if (kernel) s = AT_KERNEL;
        else if (pass) s = AT_PASS;
        else s = AT_SKIP;
        m->rows[r].status = s;
    }
}
void at_counts(const struct at_manifest *m, struct at_counts *out)
{
    memset(out, 0, sizeof(*out));
    for (unsigned i = 0; i < m->check_count; i++) if (m->checks[i].status < AT_STATUS_COUNT) out->checks[m->checks[i].status]++;
    for (unsigned i = 0; i < m->row_count; i++) if (m->rows[i].status < AT_STATUS_COUNT) out->rows[m->rows[i].status]++;
}

/* ---- figures ----------------------------------------------------------- */
static int value_byte(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == ':' || c == '.' || c == ',' || c == '/' || c == '+' || c == '-' || c == '%';
}
void at_figure(char *f, size_t cap, const char *key, const char *value)
{
    size_t n = strlen(f), k = strlen(key), v = value ? strlen(value) : 0;
    if (!v) { value = "-"; v = 1; }
    if (v > 96) v = 96;
    if (n + (n ? 1 : 0) + k + 1 + v + 1 > cap) return;
    if (n) f[n++] = ' ';
    memcpy(f + n, key, k); n += k; f[n++] = '=';
    for (size_t i = 0; i < v; i++) f[n++] = value_byte(value[i]) ? value[i] : '_';
    f[n] = 0;
}
void at_figure_u(char *f, size_t cap, const char *key, unsigned long long value)
{
    char text[24]; snprintf(text, sizeof(text), "%llu", value);
    at_figure(f, cap, key, text);
}
static void reason_copy(char *out, size_t cap, const char *reason)
{
    size_t n = 0;
    for (; reason && reason[n] && n + 1 < cap; n++) out[n] = value_byte(reason[n]) ? reason[n] : '_';
    out[n] = 0;
}
void at_set_reason(struct at_check *c, const char *reason) { reason_copy(c->reason, sizeof(c->reason), reason); }
void at_fail_reason(struct at_check *c, const char *reason)
{
    if (!c->reason_failed || !c->reason[0]) { at_set_reason(c, reason); c->reason_failed = 1; return; }
    char stored[AT_REASON_MAX]; reason_copy(stored, sizeof(stored), reason);
    if (!strcmp(stored, c->reason)) return;
    char token[AT_REASON_MAX + 8]; snprintf(token, sizeof(token), "then=%s", stored);
    size_t k = strlen(token);
    for (const char *f = c->figures; (f = strstr(f, token)); f += k)
        if ((f == c->figures || f[-1] == ' ') && (!f[k] || f[k] == ' ')) return;   /* said already */
    at_figure(c->figures, sizeof(c->figures), "then", stored);
}
void at_manifest_abort(struct at_manifest *m, const char *id, const char *reason)
{
    if (m->aborted) return;
    m->aborted = 1;
    reason_copy(m->aborted_by, sizeof(m->aborted_by), id && *id ? id : "-");
    reason_copy(m->abort_reason, sizeof(m->abort_reason), reason && *reason ? reason : "unspecified");
}
void at_check_finish(struct at_check *c, unsigned status, unsigned ms)
{
    c->ms = ms;
    c->status = status;
    if (status == AT_PASS && ms > c->bound_ms) {
        c->status = AT_FAIL;
        at_figure(c->figures, sizeof(c->figures), "deadline_exceeded", "1");
        at_figure_u(c->figures, sizeof(c->figures), "limit_ms", c->bound_ms);
        if (!c->reason[0]) at_fail_reason(c, "deadline_exceeded");
    }
    if ((c->status == AT_FAIL || c->status == AT_SKIP) && !c->reason[0]) at_set_reason(c, "unspecified");
    /* fx-areafix item 4: a check that returned FAIL with its reason set directly keeps it as the first failure */
    if (c->status == AT_FAIL) c->reason_failed = 1;
}

/* ---- report ------------------------------------------------------------ */
static size_t fit(char *out, size_t cap, int n) { return n > 0 && (size_t)n < cap ? (size_t)n : (cap ? (out[0] = 0, 0) : 0); }
size_t at_report_header(char *out, size_t cap, const char *run, const char *request, const char *build, uint64_t started)
{
    return fit(out, cap, snprintf(out, cap, "CiukiOS area self-test format=%u run=%s request=%s build=%s started=%llu\n",
                                  AT_FORMAT, run, request && *request ? request : "-", build && *build ? build : "-",
                                  (unsigned long long)started));
}
size_t at_report_check(char *out, size_t cap, const struct at_check *c)
{
    char rows[AT_CHECK_ROWS * AT_ROW_ID_MAX + 1]; size_t r = 0;
    rows[0] = 0;
    for (unsigned k = 0; k < c->row_count; k++) {
        size_t n = strlen(c->rows[k]);
        if (r + n + 2 > sizeof(rows)) break;
        if (r) rows[r++] = ',';
        memcpy(rows + r, c->rows[k], n); r += n; rows[r] = 0;
    }
    return fit(out, cap, snprintf(out, cap, "CHECK %s %s kind=%s area=%u ms=%u pid=%u rows=%s%s%s%s%s\n",
                                  at_status_name(c->status), c->id, at_kind_name(c->kind), c->area, c->ms, (unsigned)c->pid,
                                  r ? rows : "-", c->reason[0] ? " reason=" : "", c->reason,
                                  c->figures[0] ? " " : "", c->figures));
}
size_t at_report_row(char *out, size_t cap, const struct at_manifest *m, unsigned row)
{
    const struct at_row *r = &m->rows[row];
    char checks[200]; size_t n = 0; checks[0] = 0;
    for (unsigned i = 0; i < m->check_count; i++)
        for (unsigned k = 0; k < m->checks[i].row_count; k++)
            if (!strcmp(m->checks[i].rows[k], r->id)) {
                size_t l = strlen(m->checks[i].id);
                if (n + l + 2 > sizeof(checks)) { if (n + 4 < sizeof(checks)) { memcpy(checks + n, ",..", 4); n += 3; } goto done; }
                if (n) checks[n++] = ',';
                memcpy(checks + n, m->checks[i].id, l + 1); n += l;
            }
done:
    return fit(out, cap, snprintf(out, cap, "ROW %s %s area=%u checks=%s%s%s\n", at_status_name(r->status), r->id, r->area,
                                  n ? checks : "-", r->gap[0] && !n ? " gap=" : "", r->gap[0] && !n ? r->gap : ""));
}
size_t at_report_summary(char *out, size_t cap, const struct at_manifest *m, uint64_t ms)
{
    struct at_counts k; at_counts(m, &k);
    char abort[24 + AT_ID_MAX + AT_REASON_MAX] = "";   /* fx-areafix item 4 */
    if (m->aborted) snprintf(abort, sizeof(abort), " aborted=1 aborted_by=%s abort_reason=%s", m->aborted_by, m->abort_reason);
    return fit(out, cap, snprintf(out, cap,
        "SUMMARY checks=%u passed=%u failed=%u skipped=%u unchecked=%u kernel=%u rows=%u rows_pass=%u rows_fail=%u rows_skip=%u rows_unchecked=%u rows_kernel=%u ms=%llu%s\n",
        m->check_count, k.checks[AT_PASS], k.checks[AT_FAIL], k.checks[AT_SKIP], k.checks[AT_UNCHECKED] + k.checks[AT_PENDING],
        k.checks[AT_KERNEL], m->row_count, k.rows[AT_PASS], k.rows[AT_FAIL], k.rows[AT_SKIP], k.rows[AT_UNCHECKED] + k.rows[AT_PENDING],
        k.rows[AT_KERNEL], (unsigned long long)ms, abort));
}
static const char *token_value(const char *line, const char *key, char *out, size_t cap)
{
    size_t k = strlen(key);
    for (const char *p = line; (p = strstr(p, key)); p += k) {
        if ((p == line || p[-1] == ' ') && p[k] == '=') {
            const char *v = p + k + 1; size_t n = strcspn(v, " \n");
            if (n >= cap) n = cap - 1;
            memcpy(out, v, n); out[n] = 0; return out;
        }
    }
    return NULL;
}
int at_report_load(struct at_manifest *m, const char *text, size_t length, char *run, size_t run_size, int *complete)
{
    if (complete) *complete = 0;
    size_t at = 0; int updated = 0, header = 0;
    char line[AT_LINE_MAX];
    while (at < length) {
        size_t start = at;
        while (at < length && text[at] != '\n') at++;
        size_t n = at - start; if (at < length) at++;
        if (n >= sizeof(line)) continue;
        memcpy(line, text + start, n); line[n] = 0;
        if (!strncmp(line, "CiukiOS area self-test ", 23)) {
            char v[16];
            if (!token_value(line, "format", v, sizeof(v)) || strcmp(v, "1")) return -1;
            if (run && run_size && !token_value(line, "run", run, run_size)) run[0] = 0;
            header = 1; continue;
        }
        if (!header) continue;
        if (!strncmp(line, "SUMMARY ", 8)) {
            if (complete) *complete = 1;
            char v[AT_REASON_MAX], by[AT_ID_MAX];
            if (token_value(line, "aborted", v, sizeof(v)) && !strcmp(v, "1"))   /* fx-areafix item 4 */
                at_manifest_abort(m, token_value(line, "aborted_by", by, sizeof(by)) ? by : "-",
                                  token_value(line, "abort_reason", v, sizeof(v)) ? v : "unspecified");
            continue;
        }
        if (strncmp(line, "CHECK ", 6)) continue;
        char status[16], id[AT_ID_MAX];
        if (sscanf(line + 6, "%15s %31s", status, id) != 2) continue;
        int i = at_manifest_check_index(m, id);
        unsigned s = at_status_parse(status);
        if (i < 0 || s >= AT_STATUS_COUNT) continue;
        struct at_check *c = &m->checks[i];
        c->status = s;
        char v[AT_FIGURES_MAX];
        if (token_value(line, "ms", v, sizeof(v))) c->ms = (unsigned)strtoul(v, NULL, 10);
        if (token_value(line, "pid", v, sizeof(v))) c->pid = (uint32_t)strtoul(v, NULL, 10);
        c->reason[0] = 0; c->reason_failed = 0;
        if (token_value(line, "reason", v, sizeof(v))) { at_set_reason(c, v); c->reason_failed = s == AT_FAIL; }
        /* figures: everything after rows=... and reason=... */
        const char *f = strstr(line, " rows=");
        c->figures[0] = 0;
        if (f) {
            f = strchr(f + 1, ' ');
            if (f && !strncmp(f, " reason=", 8)) f = strchr(f + 1, ' ');
            if (f) { snprintf(c->figures, sizeof(c->figures), "%s", f + 1); }
        }
        updated++;
    }
    return header ? updated : -1;
}

/* ---- request ----------------------------------------------------------- */
size_t at_request_format(char *out, size_t cap, const struct at_request *r)
{
    return fit(out, cap, snprintf(out, cap, "areatest-request format=1 id=%s time=%llu only=%s standby=%d\n",
                                  r->id, (unsigned long long)r->time, r->only[0] ? r->only : "-", r->standby ? 1 : 0));
}
int at_request_parse(struct at_request *r, const char *text, size_t length)
{
    memset(r, 0, sizeof(*r));
    char line[AT_LINE_MAX];
    size_t n = 0;
    while (n < length && n + 1 < sizeof(line) && text[n] != '\n') { line[n] = text[n]; n++; }
    line[n] = 0;
    if (strncmp(line, "areatest-request ", 17)) return -1;
    char v[AT_TEXT_MAX];
    if (!token_value(line, "format", v, sizeof(v)) || strcmp(v, "1")) return -1;
    if (!token_value(line, "id", v, sizeof(v)) || strlen(v) != 8 || strspn(v, "0123456789abcdef") != 8) return -1;
    strcpy(r->id, v);
    if (!token_value(line, "time", v, sizeof(v)) || !*v || strspn(v, "0123456789") != strlen(v)) return -1;
    r->time = strtoull(v, NULL, 10);
    if (token_value(line, "only", v, sizeof(v)) && strcmp(v, "-")) {
        for (const char *p = v; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '.' || *p == '_' || *p == '-' || *p == ',')) return -1;
        strcpy(r->only, v);
    }
    if (token_value(line, "standby", v, sizeof(v))) {
        if (strcmp(v, "0") && strcmp(v, "1")) return -1;
        r->standby = v[0] == '1';
    }
    return 0;
}
/* The request the desktop honoured, handed over on the child's argv: the
 * desktop starts /Programs/areatest through the argument vector (the single
 * `argument` of desk_task_launch reaches only programs that take a file or a
 * page, desktop.c launch_prepare), and the program reads no settings file. */
int at_request_args(const struct at_request *r, char *out, size_t stride, unsigned count)
{
    if (!r || !out || count < AT_REQUEST_ARGC || stride < AT_TEXT_MAX + 16 || !r->id[0]) return -1;
    snprintf(out, stride, "--request=%s", r->id);
    snprintf(out + stride, stride, "--time=%llu", (unsigned long long)r->time);
    snprintf(out + 2 * stride, stride, "--only=%s", r->only[0] ? r->only : "-");
    snprintf(out + 3 * stride, stride, "--standby=%d", r->standby ? 1 : 0);
    return (int)AT_REQUEST_ARGC;
}
int at_request_from_args(struct at_request *r, int argc, char *const *argv, char **rest, int *rest_count)
{
    memset(r, 0, sizeof(*r));
    char line[AT_LINE_MAX];
    int have_id = 0, have_time = 0, n = 0;
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (i && !strncmp(a, "--request=", 10)) { if (have_id) return -1; snprintf(r->id, sizeof(r->id), "%s", a + 10); have_id = 1; }
        else if (i && !strncmp(a, "--time=", 7)) { if (have_time) return -1; snprintf(line, sizeof(line), "%s", a + 7); have_time = 1;
            if (!*line || strspn(line, "0123456789") != strlen(line)) return -1; r->time = strtoull(line, NULL, 10); }
        else if (i && !strncmp(a, "--only=", 7)) snprintf(r->only, sizeof(r->only), "%s", strcmp(a + 7, "-") ? a + 7 : "");
        else if (i && !strncmp(a, "--standby=", 10)) { if (strcmp(a + 10, "0") && strcmp(a + 10, "1")) return -1; r->standby = a[10] == '1'; }
        else if (rest) rest[n++] = argv[i];
    }
    if (rest_count) *rest_count = n;
    /* the same validation the request file gets */
    snprintf(line, sizeof(line), "areatest-request format=1 id=%s time=%llu only=%s standby=%d\n", r->id,
             (unsigned long long)r->time, r->only[0] ? r->only : "-", r->standby);
    struct at_request check;
    if (!have_id || !have_time || at_request_parse(&check, line, strlen(line))) { memset(r, 0, sizeof(*r)); return -1; }
    *r = check;
    return 0;
}
int at_request_fresh(const struct at_request *r, uint64_t now)
{
    if (!r->id[0]) return 0;
    if (r->time > now + 60) return 0;
    return now - (r->time > now ? now : r->time) <= AT_REQUEST_MAX_AGE_S;
}
int at_trial_ssh_enabled(const char *input, size_t size)
{
    for (size_t at = 0; at < size;) {
        size_t first = at; while (at < size && input[at] != '\n') at++;
        size_t n = at - first; if (at < size) at++;
        const char *p = input + first;
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        while (n && (p[0] == ' ' || p[0] == '\t')) { p++; n--; }
        if (n == 5 && !memcmp(p, "ssh=1", 5)) return 1;
    }
    return 0;
}

int at_request_should_launch(const char *trial, size_t trial_length, const char *request, size_t request_length,
                             uint64_t now, const char *last_id, struct at_request *out)
{
    struct at_request r;
    if (!trial || !request || !at_trial_ssh_enabled(trial, trial_length)) return 0;
    if (at_request_parse(&r, request, request_length) || !at_request_fresh(&r, now)) return 0;
    if (last_id && !strcmp(last_id, r.id)) return 0;
    if (out) *out = r;
    return 1;
}

/* ---- fx-sshchk item 6: run record and cancel -------------------------- */
static const char *const run_states[AT_RUN_STATES] = {"none", "running", "ended", "cancelled", "interrupted", "failed"};
const char *at_run_state_name(unsigned state) { return state < AT_RUN_STATES ? run_states[state] : "none"; }
static int hex_id(const char *v) { return strlen(v) == 8 && strspn(v, "0123456789abcdef") == 8; }
static int decimal(const char *v, uint64_t *out)
{
    if (!*v || strspn(v, "0123456789") != strlen(v) || strlen(v) > 19) return 0;
    *out = strtoull(v, NULL, 10);
    return 1;
}
size_t at_run_format(char *out, size_t cap, const struct at_run *r)
{
    return fit(out, cap, snprintf(out, cap, "areatest-run format=1 id=%s state=%s pid=%lu started=%llu changed=%llu refused=%s refused_time=%llu\n",
                                  r->id[0] ? r->id : "-", at_run_state_name(r->state), (unsigned long)r->pid,
                                  (unsigned long long)r->started, (unsigned long long)r->changed,
                                  r->refused[0] ? r->refused : "-", (unsigned long long)r->refused_time));
}
int at_run_parse(struct at_run *r, const char *text, size_t length)
{
    memset(r, 0, sizeof(*r));
    char line[AT_LINE_MAX], v[AT_TEXT_MAX];
    size_t n = 0;
    while (text && n < length && n + 1 < sizeof(line) && text[n] != '\n') { line[n] = text[n]; n++; }
    line[n] = 0;
    struct at_run p; memset(&p, 0, sizeof(p));
    uint64_t pid = 0;
    if (strncmp(line, "areatest-run ", 13) || !token_value(line, "format", v, sizeof(v)) || strcmp(v, "1")) return -1;
    if (!token_value(line, "id", v, sizeof(v)) || (strcmp(v, "-") && !hex_id(v))) return -1;
    if (strcmp(v, "-")) strcpy(p.id, v);
    if (!token_value(line, "state", v, sizeof(v))) return -1;
    for (p.state = 0; p.state < AT_RUN_STATES && strcmp(v, run_states[p.state]); p.state++) {}
    if (p.state >= AT_RUN_STATES || (p.state != AT_RUN_NONE && !p.id[0])) return -1;
    if (!token_value(line, "pid", v, sizeof(v)) || !decimal(v, &pid) || pid > UINT32_MAX) return -1;
    p.pid = (uint32_t)pid;
    if (!token_value(line, "started", v, sizeof(v)) || !decimal(v, &p.started)) return -1;
    if (!token_value(line, "changed", v, sizeof(v)) || !decimal(v, &p.changed)) return -1;
    if (token_value(line, "refused", v, sizeof(v)) && strcmp(v, "-")) {
        if (!hex_id(v)) return -1;
        strcpy(p.refused, v);
        if (!token_value(line, "refused_time", v, sizeof(v)) || !decimal(v, &p.refused_time)) return -1;
    }
    *r = p;
    return 0;
}
size_t at_cancel_format(char *out, size_t cap, const char *id, uint64_t time)
{
    if (!id || !hex_id(id)) return fit(out, cap, -1);
    return fit(out, cap, snprintf(out, cap, "areatest-cancel format=1 id=%s time=%llu\n", id, (unsigned long long)time));
}
int at_cancel_parse(const char *text, size_t length, char id[16])
{
    char line[AT_LINE_MAX], v[AT_TEXT_MAX];
    size_t n = 0;
    id[0] = 0;
    while (text && n < length && n + 1 < sizeof(line) && text[n] != '\n') { line[n] = text[n]; n++; }
    line[n] = 0;
    if (strncmp(line, "areatest-cancel ", 16) || !token_value(line, "format", v, sizeof(v)) || strcmp(v, "1")) return -1;
    if (!token_value(line, "id", v, sizeof(v)) || !hex_id(v)) return -1;
    strcpy(id, v);
    return 0;
}
int at_run_consumed(const struct at_run *r, const char *id)
{
    return id && id[0] && ((r->state != AT_RUN_NONE && !strcmp(r->id, id)) || !strcmp(r->refused, id));
}
int at_run_adopt(struct at_run *r, uint64_t now)
{
    if (r->state != AT_RUN_RUNNING) return 0;
    r->state = AT_RUN_INTERRUPTED; r->changed = now;
    return 1;
}
int at_watch_decide(const struct at_run *run, int running, const char *trial, size_t trial_length, const char *request,
                    size_t request_length, const char *cancel_id, uint64_t now, struct at_request *out)
{
    struct at_request r;
    if (!at_request_should_launch(trial, trial_length, request, request_length, now, NULL, &r)) return AT_WATCH_IDLE;
    if (at_run_consumed(run, r.id)) return AT_WATCH_IDLE;
    if (out) *out = r;
    if (cancel_id && !strcmp(cancel_id, r.id)) return AT_WATCH_CANCEL;
    if (running) return AT_WATCH_REFUSE;
    return AT_WATCH_LAUNCH;
}

int at_watch_decide_pending(struct at_request *pending, const struct at_run *run, int running,
    const char *trial, size_t trial_length, const char *request, size_t request_length,
    const char *cancel_id, uint64_t now, struct at_request *out)
{
    struct at_request current;
    uint64_t decision_now=now;
    if (pending && pending->id[0]) {
        if (!at_request_parse(&current,request,request_length) && !strcmp(current.id,pending->id) &&
            current.time==pending->time && current.standby==pending->standby && !strcmp(current.only,pending->only))
            decision_now=pending->time;
        else memset(pending,0,sizeof(*pending));
    }
    return at_watch_decide(run,running,trial,trial_length,request,request_length,cancel_id,decision_now,out);
}

/* ---- log slices -------------------------------------------------------- */
static int match_at(const char *pat, const char *s, size_t n, const char *pid, size_t pidn)
{
    while (*pat) {
        if (*pat == '*') {
            while (*pat == '*') pat++;
            if (!*pat) return 1;
            for (size_t k = 0; k <= n; k++) if (match_at(pat, s + k, n - k, pid, pidn)) return 1;
            return 0;
        }
        if (*pat == '{') {   /* filesperf4: "{<=N}" ... a decimal run within the bound */
            const char *q = pat + 1; int op = -1;
            if (!strncmp(q, "<=", 2)) { op = 0; q += 2; } else if (!strncmp(q, ">=", 2)) { op = 1; q += 2; }
            else if (*q == '<') { op = 2; q++; } else if (*q == '>') { op = 3; q++; }
            char *end = NULL; unsigned long long limit = op >= 0 ? strtoull(q, &end, 10) : 0;
            if (op >= 0 && end > q && *end == '}') {
                unsigned long long v = 0; size_t d = 0;
                while (d < n && s[d] >= '0' && s[d] <= '9') { if (d >= 18) return 0; v = v * 10 + (unsigned)(s[d] - '0'); d++; }
                if (!d) return 0;
                int ok = op == 0 ? v <= limit : op == 1 ? v >= limit : op == 2 ? v < limit : v > limit;
                if (!ok) return 0;
                s += d; n -= d; pat = end + 1;
                continue;
            }
        }
        if (!strncmp(pat, "%PID%", 5)) {
            if (n < pidn || memcmp(s, pid, pidn)) return 0;
            s += pidn; n -= pidn; pat += 5;
            /* a pid must end at a non-digit */
            if (n && s[0] >= '0' && s[0] <= '9') return 0;
            continue;
        }
        if (!n || *s != *pat) return 0;
        s++; n--; pat++;
    }
    return 1;
}
/* ---- fx-gamecheck ------------------------------------------------------ */
static const char *const game_names[AT_GAME_COUNT] = AT_GAME_NAMES;
unsigned at_game_recipe(const char *arg)
{
    if (!arg) return AT_GAME_NONE;
    size_t n = strcspn(arg, " ");
    for (unsigned i = 1; i < AT_GAME_COUNT; i++) if (strlen(game_names[i]) == n && !strncmp(arg, game_names[i], n)) return i;
    return AT_GAME_NONE;
}
const char *at_game_recipe_name(unsigned recipe) { return recipe < AT_GAME_COUNT ? game_names[recipe] : "none"; }
/* ---- fx-t23verify ------------------------------------------------------ */
size_t at_q3_keys_cfg(char *out, size_t cap)
{
    /* Quake III key names (cl_keys.c keynames[]: "SPACE", "TAB"; letters by themselves). */
    static const char *const keys[] = {"SPACE", "s", "m", "TAB", "w", "j", "k", "l"};
    size_t at = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        int w = snprintf(out + at, cap - at, "bind %s \"+moveup\"\r\n", keys[i]);
        if (w < 0 || (size_t)w >= cap - at) { out[0] = 0; return 0; }
        at += (size_t)w;
    }
    return at;
}
unsigned at_q3_probe_count(const char *text, size_t length)
{
    static const char probe[] = AT_Q3_PROBE_TEXT;
    unsigned count = 0;
    size_t k = sizeof(probe) - 1;
    for (size_t i = 0; text && i + k <= length; i++)
        if (!memcmp(text + i, probe, k)) { count++; i += k - 1; }
    return count;
}
int at_game_window_pick(const struct at_game_row *rows, unsigned n, uint32_t current)
{
    int kept = -1, focused = -1, shown = -1, any = -1;
    for (unsigned i = 0; rows && i < n; i++) {
        const struct at_game_row *r = &rows[i];
        if (current && r->id == current && kept < 0) kept = (int)i;
        if (!r->member) continue;
        if (any < 0) any = (int)i;
        if (r->hidden) continue;
        if (shown < 0) shown = (int)i;
        if (r->focused && focused < 0) focused = (int)i;
    }
    if (focused >= 0) return focused;
    if (kept >= 0 && !rows[kept].hidden) return kept;
    if (shown >= 0) return shown;
    return kept >= 0 ? kept : any;
}
int at_game_route(const char *arg, char *chords, size_t cap)
{
    const char *p = arg ? strstr(arg, " keys=") : NULL;
    if (!p || !chords || !cap) return -1;
    p += 6;
    size_t n = strcspn(p, " ");
    if (!n || n >= cap) return -1;
    for (size_t i = 0; i < n; i++) {
        char ch = p[i];
        if (!((ch >= '0' && ch <= '9') || ch == '+' || ch == '_')) return -1;
        chords[i] = ch == '_' ? ' ' : ch;
    }
    chords[n] = 0;
    /* every chord: 1..6 codes of 1..767 joined by '+' (send_chords) */
    for (char *q = chords; *q;) {
        unsigned parts = 0;
        for (;;) {
            char *end; unsigned long v = strtoul(q, &end, 10);
            if (end == q || !v || v > 767 || ++parts > 6) return -1;
            q = end;
            if (*q != '+') break;
            q++;
        }
        if (*q == ' ') { q++; if (!*q || *q == ' ') return -1; }
        else if (*q) return -1;
    }
    return 0;
}
static const char *const desk_names[AT_DESK_COUNT] = AT_DESK_RECIPES;
unsigned at_desk_recipe(const char *arg)
{
    for (unsigned i = 1; arg && i < AT_DESK_COUNT; i++) if (!strcmp(arg, desk_names[i])) return i;
    return AT_DESK_NONE;
}
int at_desk_typed(const char *symbolic, char *out, size_t cap)
{
    size_t at = 0;
    if (!symbolic || !out || !cap) return -1;
    out[0] = 0;
    for (const char *p = symbolic; *p;) {
        while (*p == ' ') p++;
        size_t n = strcspn(p, " ");
        if (!n) break;
        if (n == 9 && !strncmp(p, "backspace", 9)) { if (at) out[--at] = 0; }
        else if (n == 1 && ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9'))) {
            if (at + 1 >= cap) return -1;
            out[at++] = *p; out[at] = 0;
        } else return -1;
        p += n;
    }
    return (int)at;
}
unsigned at_kernel_text(unsigned code)
{
    /* src/kernel/drivers/i8042.c `us`, verbatim (tests/host/test_area_selftest.py compares the two tables). */
    static const char us[0x59] = {
        [0x02]='1', [0x03]='2', [0x04]='3', [0x05]='4', [0x06]='5', [0x07]='6',
        [0x08]='7', [0x09]='8', [0x0A]='9', [0x0B]='0', [0x0C]='-', [0x0D]='=',
        [0x0E]='\b', [0x0F]='\t', [0x10]='q', [0x11]='w', [0x12]='e', [0x13]='r',
        [0x14]='t', [0x15]='y', [0x16]='u', [0x17]='i', [0x18]='o', [0x19]='p',
        [0x1A]='[', [0x1B]=']', [0x1C]='\r', [0x1E]='a', [0x1F]='s', [0x20]='d',
        [0x21]='f', [0x22]='g', [0x23]='h', [0x24]='j', [0x25]='k', [0x26]='l',
        [0x27]=';', [0x28]=39, [0x29]='`', [0x2B]=92, [0x2C]='z', [0x2D]='x',
        [0x2E]='c', [0x2F]='v', [0x30]='b', [0x31]='n', [0x32]='m', [0x33]=',',
        [0x34]='.', [0x35]='/', [0x39]=' ',
    };
    return code < sizeof(us) ? (unsigned)(unsigned char)us[code] : 0u;
}
static char lower_ascii(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
int at_game_posix_path(const char *path, char *out, size_t cap)
{
    if (!path || !out || !cap) return -1;
    size_t n = 0; const char *p = path;
    char prefix[8] = "";
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) {
        if (lower_ascii(p[0]) != 'c') snprintf(prefix, sizeof(prefix), "/mnt/%c", lower_ascii(p[0]));
        p += 2;
    } else if (p[0] != '/') return -1;
    size_t k = strlen(prefix);
    if (k + strlen(p) >= cap) return -1;
    memcpy(out, prefix, k); n = k;
    for (; *p; p++) {
        char ch = *p == '\\' ? '/' : *p;
        if (ch == '/' && n && out[n - 1] == '/') continue;   /* doubled separators */
        out[n++] = ch;
    }
    while (n > 1 && out[n - 1] == '/') n--;
    out[n] = 0;
    return 0;
}
int at_game_path_equal(const char *a, const char *b)
{
    char x[260], y[260];
    if (at_game_posix_path(a, x, sizeof(x)) || at_game_posix_path(b, y, sizeof(y))) return 0;
    size_t i = 0;
    for (; x[i] && y[i]; i++) if (lower_ascii(x[i]) != lower_ascii(y[i])) return 0;
    return !x[i] && !y[i];
}
int at_game_same_executable(const char *a, const char *b)
{
    char x[260], y[260];
    if (at_game_posix_path(a, x, sizeof(x)) || at_game_posix_path(b, y, sizeof(y))) return 0;
    const char *p = strrchr(x, '/'), *q = strrchr(y, '/');
    p = p ? p + 1 : x; q = q ? q + 1 : y;
    if (!*p || !*q) return 0;
    for (; *p && *q; p++, q++) if (lower_ascii(*p) != lower_ascii(*q)) return 0;
    return !*p && !*q;
}
int at_dialog_action(const uint32_t *words, unsigned count, const uint32_t *pids, unsigned npids)
{
    if (!words || count < AT_DIALOG_WORDS || (words[0] != 1u && words[0] != 2u) || words[1] || !words[2] || !words[4]) return AT_DIALOG_IGNORE;
    int ours = 0;
    for (unsigned i = 0; pids && i < npids; i++) ours |= pids[i] && pids[i] == words[2];
    if (!ours) return AT_DIALOG_IGNORE;
    if (!words[6]) return AT_DIALOG_NO_KEY;
    return (words[5] & AT_DIALOG_FOCUSED) ? AT_DIALOG_PRESS : AT_DIALOG_FOCUS;
}
int at_game_process_is(const char *program, const char *process_name)
{
    char x[260];
    if (!process_name || !*process_name || at_game_posix_path(program, x, sizeof(x))) return 0;
    const char *p = strrchr(x, '/'), *q = process_name, *slash;
    p = p ? p + 1 : x;
    for (slash = process_name; *slash; slash++) if (*slash == '/' || *slash == '\\') q = slash + 1;
    if (!*p || !*q) return 0;
    size_t n = 0;
    for (; p[n] && q[n]; n++) if (lower_ascii(p[n]) != lower_ascii(q[n])) return 0;
    return !q[n] && (!p[n] || n >= 31);
}
uint64_t at_counter_delta(uint64_t before, uint64_t after, int *went_back)
{
    if (after >= before) return after - before;
    if (went_back) *went_back = 1;
    return 0;
}
/* "%i frames, %3.1f seconds: %3.1f fps" (Quake III cl_main.c CL_DemoCompleted). */
static int decimal_tenths(const char **p, const char *end, unsigned *out)
{
    const char *s = *p; unsigned long long v = 0; int digits = 0;
    while (s < end && *s == ' ') s++;
    while (s < end && *s >= '0' && *s <= '9') { if (++digits > 9) return -1; v = v * 10 + (unsigned)(*s++ - '0'); }
    if (!digits) return -1;
    v *= 10;
    if (s < end && *s == '.') {
        s++;
        if (s < end && *s >= '0' && *s <= '9') v += (unsigned)(*s++ - '0');
        while (s < end && *s >= '0' && *s <= '9') s++;
    }
    *out = (unsigned)v; *p = s;
    return 0;
}
static int literal(const char **p, const char *end, const char *text)
{
    size_t k = strlen(text);
    if ((size_t)(end - *p) < k || memcmp(*p, text, k)) return -1;
    *p += k; return 0;
}
int at_timedemo_line(const char *line, size_t n, unsigned *frames, unsigned *tenths, unsigned *fps10)
{
    const char *p = line, *end = line + n;
    unsigned f10, s10, r10;
    while (p < end && *p == ' ') p++;
    if (decimal_tenths(&p, end, &f10) || f10 % 10 || literal(&p, end, " frames,") ||
        decimal_tenths(&p, end, &s10) || literal(&p, end, " seconds:") ||
        decimal_tenths(&p, end, &r10) || literal(&p, end, " fps")) return -1;
    while (p < end && (*p == ' ' || *p == '\r')) p++;
    if (p != end) return -1;
    *frames = f10 / 10; *tenths = s10; *fps10 = r10;
    return 0;
}
static const char *find_text(const char *line, size_t n, const char *needle);
void at_timedemo_scan(struct at_timedemo *t, const char *text, size_t length)
{
    memset(t, 0, sizeof(*t));
    for (size_t at = 0; at < length;) {
        size_t start = at;
        while (at < length && text[at] != '\n') at++;
        size_t n = at - start; if (at < length) at++;
        const char *line = text + start;
        if (!n) continue;
        t->lines++;
        unsigned frames, tenths, fps10;
        if (!at_timedemo_line(line, n, &frames, &tenths, &fps10)) {
            t->runs++; t->frames = frames; t->tenths = tenths; t->fps10_last = fps10; t->fps10_sum += fps10;
            if (t->runs == 1 || fps10 < t->fps10_min) t->fps10_min = fps10;
            continue;
        }
        if (find_text(line, n, "vm/ui.qvm") || find_text(line, n, "ui.qvm")) t->ui_loaded = 1;
        if (find_text(line, n, "CL_InitCGame:")) t->cgame_loaded = 1;
        if (!t->error[0] && (n >= 6 && (!memcmp(line, "ERROR:", 6) || find_text(line, n, "Sys_Error") || find_text(line, n, "Hunk_Alloc failed")))) {
            size_t k = n < sizeof(t->error) - 1 ? n : sizeof(t->error) - 1;
            memcpy(t->error, line, k); t->error[k] = 0;
            while (k && (t->error[k - 1] == '\r' || t->error[k - 1] == ' ')) t->error[--k] = 0;
        }
    }
}

int at_match(const char *pattern, const char *line, size_t length, uint32_t pid)
{
    char p[16]; int pn = snprintf(p, sizeof(p), "%u", (unsigned)pid);
    if (!pattern || !*pattern) return 0;
    if (strstr(pattern, "%PID%") && !pid) return 0;
    for (size_t k = 0; k < length; k++)
        if (match_at(pattern, line + k, length - k, p, (size_t)pn)) return 1;
    return 0;
}
void at_slice_begin(struct at_slice *s, const char *run)
{
    memset(s, 0, sizeof(*s));
    snprintf(s->run, sizeof(s->run), "%s", run ? run : "");
    s->current = -1;
}
static const char *find_bytes(const char *line, size_t n, const char *needle)
{
    size_t k = strlen(needle);
    for (size_t i = 0; i + k <= n; i++) if (!memcmp(line + i, needle, k)) return line + i;
    return NULL;
}
static const char *find_text(const char *line, size_t n, const char *needle) { return find_bytes(line, n, needle); }
/* fx-gamecheck: the slot of a game check's slice records (-1 when none is free). */
static int game_slot(struct at_slice *s, int check)
{
    for (unsigned k = 0; k < s->games; k++) if (s->game[k].check == check) return (int)k;
    if (s->games >= AT_GAME_SLOTS) return -1;
    struct at_game_slice *g = &s->game[s->games];
    memset(g, 0, sizeof(*g)); g->check = (int16_t)check;
    return (int)s->games++;
}
/* A copy of the record's text from `from`, bounded, for token_value. */
static void record_text(char *out, size_t cap, const char *line, size_t n, const char *from)
{
    size_t len = n - (size_t)(from - line);
    if (len >= cap) len = cap - 1;
    memcpy(out, from, len); out[len] = 0;
}
static int pid_is(const char *text, const char *key, uint32_t pid)
{
    char v[16];
    return pid && token_value(text, key, v, sizeof(v)) && (uint32_t)strtoul(v, NULL, 10) == pid;
}
/* fx-t23verify: the records of a game check other than the frame counters. 1 when the line was one of them. */
static int slice_game_extra(struct at_game_slice *g, const struct at_check *c, uint32_t pid, const char *line, size_t n)
{
    char text[AT_LINE_MAX], v[24];
    const char *at;
    if ((at = find_bytes(line, n, AT_MARK_PREFIX "phase "))) {
        char id[AT_ID_MAX], phase[16];
        record_text(text, sizeof(text), line, n, at);
        if (sscanf(text + strlen(AT_MARK_PREFIX "phase "), "%31s %15s", id, phase) == 2 && !strcmp(id, c->id) && !strcmp(phase, "play") &&
            !g->play_marked) { g->play_marked = 1; g->play_presents_from = g->presents; }
        return 1;
    }
    if ((at = find_bytes(line, n, "[input] lease keys holder="))) {
        record_text(text, sizeof(text), line, n, at);
        if (pid_is(text, "holder", pid)) {
            g->lk_seen = 1;
            g->lk_presses += token_value(text, "presses", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            g->lk_releases += token_value(text, "releases", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            g->lk_held = token_value(text, "held", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;   /* at the lease's end */
        }
        return 1;
    }
    if ((at = find_bytes(line, n, "[desktop] lease keys pid="))) {
        record_text(text, sizeof(text), line, n, at);
        if (pid_is(text, "pid", pid)) {
            g->dk_seen = 1;
            g->dk_released += token_value(text, "released", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            g->dk_owed += token_value(text, "owed", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
        }
        return 1;
    }
    if ((at = find_bytes(line, n, "[win32] display lease=revoke pid="))) {
        record_text(text, sizeof(text), line, n, at);
        if (pid_is(text, "pid", pid) && token_value(text, "result", v, sizeof(v))) {
            if (g->revokes < 65535u) g->revokes++;
            g->revoke_result = (int32_t)strtol(v, NULL, 10);
        }
        return 1;
    }
    if ((at = find_bytes(line, n, "[winmm] cdaudio slot="))) {
        record_text(text, sizeof(text), line, n, at);
        if (!g->cd_track[0] && token_value(text, "track", g->cd_track, sizeof(g->cd_track)) &&
            !token_value(text, "path", g->cd_path, sizeof(g->cd_path))) g->cd_path[0] = 0;
        return 1;
    }
    if ((at = find_bytes(line, n, "[win32] file-fail pid="))) {
        if (g->file_fails < 65535u) g->file_fails++;
        /* An empty physical D: may be probed before a valid image at E:.
         * Only a failure on the disc prepared for this check proves its
         * prerequisite was lost; another process/drive is not that proof. */
        record_text(text,sizeof(text),line,n,at);
        char drive[4], path[12];
        unsigned recipe=at_game_recipe(c->arg);
        if ((recipe==AT_GAME_HL || recipe==AT_GAME_HLNEW) && pid_is(text,"pid",pid) &&
            token_value(c->figures,"disc_drive",drive,sizeof(drive)) && drive[0]>='D' && drive[0]<='Z' && !drive[1] &&
            token_value(text,"api",v,sizeof(v)) && !strcmp(v,"GetVolumeInformation") &&
            token_value(text,"error",v,sizeof(v)) && !strcmp(v,"21") &&
            token_value(text,"path",path,sizeof(path)) && path[0]=='"' && path[1]==drive[0] &&
            path[2]==':' && (path[3]=='\\' || path[3]=='/') && path[4]=='"' && !path[5])
            g->disc_not_ready=1;
        return 1;
    }
    if (at_game_recipe(c->arg) == AT_GAME_SCINSTALL && !g->box[0] && (at = find_bytes(line, n, "[win32] ui pid="))) {
        /* the installer is a child of the launched SETUP.EXE: any process's box in the slice */
        record_text(text, sizeof(text), line, n, at);
        const char *q = strstr(text, " api=MessageBox ") ? strstr(text, " text=\"") : NULL;
        if (q) { q += 7; size_t k = strcspn(q, "\""); if (k >= sizeof(g->box)) k = sizeof(g->box) - 1; memcpy(g->box, q, k); g->box[k] = 0; }
        return 0;   /* the pid-bound dialog rule below still sees it */
    }
    return 0;
}
static void slice_game_line(struct at_slice *s, const struct at_check *c, uint32_t pid, const char *line, size_t n)
{
    const char *second = find_bytes(line, n, "[3d] second pid=");
    const char *present = second ? NULL : find_bytes(line, n, "[display] present at=");
    const char *ui = second || present ? NULL : find_bytes(line, n, "[win32] ui pid=");
    const char *start = second || present || ui ? NULL : find_bytes(line, n, "[win32] start pid=");
    int slot = game_slot(s, s->current);
    if (slot < 0) return;
    struct at_game_slice *g = &s->game[slot];
    if (!second && !present && !start && slice_game_extra(g, c, pid, line, n)) return;
    if (!second && !present && !ui && !start) return;
    char text[AT_LINE_MAX], v[24];
    record_text(text, sizeof(text), line, n, second ? second : present ? present : ui ? ui : start);
    if (second && pid_is(text, "pid", pid)) {
        char a[24], b[24];
        if (g->gl_seconds < 65535u) g->gl_seconds++;
        if (token_value(text, "start_us", a, sizeof(a)) && token_value(text, "end_us", b, sizeof(b)) && token_value(text, "frames", v, sizeof(v))) {
            unsigned long long us = strtoull(b, NULL, 10) - strtoull(a, NULL, 10), frames = strtoull(v, NULL, 10);
            unsigned long long fps = us ? (frames * 1000000ull + us / 2) / us : 0;
            if (fps >= 2) g->hist[fps >= AT_GAME_HIST ? AT_GAME_HIST - 1 : fps]++;
            if (fps >= 2 && g->play_marked && g->play_seconds < 65535u) g->play_seconds++;
        }
    } else if (present && token_value(text, "frames", v, sizeof(v))) {
        unsigned long frames = strtoul(v, NULL, 10);   /* the lease's running count (display_present.c present_account) */
        if (frames > g->presents) g->presents = (uint32_t)frames;
    } else if (ui && !g->dialog[0] && pid_is(text, "pid", pid) && strstr(text, " api=MessageBox ")) {
        const char *q = strstr(text, " text=\"");
        if (q) { q += 7; size_t k = strcspn(q, "\""); if (k >= sizeof(g->dialog)) k = sizeof(g->dialog) - 1; memcpy(g->dialog, q, k); g->dialog[k] = 0; }
    } else if (start && token_value(text, "shims", v, sizeof(v)) && (!g->start_pid || pid_is(text, "pid", pid))) {
        char p[16];   /* resolved against the check's pid when the slice is applied */
        g->start_pid = token_value(text, "pid", p, sizeof(p)) ? (uint32_t)strtoul(p, NULL, 10) : 0;
        snprintf(g->shims, sizeof(g->shims), "%s", v);
    }
}
/* fx-animfluid: the session records of the boot, before and outside every slice. */
static uint32_t token_u32(const char *text, const char *key)
{
    char v[24];
    return token_value(text, key, v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
}
static void count16(uint16_t *n) { if (*n < 65535u) ++*n; }
static void slice_session_line(struct at_slice *s, const char *line, size_t n)
{
    struct at_session_slice *x = &s->session;
    char text[AT_LINE_MAX], v[24];
    const char *stage = find_bytes(line, n, "[launch-stage] name=");
    if (stage) {
        /* fx-animfluid round 4: the kernel's load of a program image; disk_bytes > 0
         * is a cold start (src/kernel/fs/cache.c counts the sectors it had to read). */
        record_text(text, sizeof(text), line, n, stage);
        if (token_value(text, "name", v, sizeof(v)) && (!strcmp(v, "files") || !strcmp(v, "control")) &&
            token_u32(text, "disk_bytes") && token_u32(text, "pid"))
            x->cold_pid[x->cold_next++ % 8u] = token_u32(text, "pid");
        return;
    }
    const char *at = find_bytes(line, n, "[desktop] ");
    if (!at) return;
    record_text(text, sizeof(text), line, n, at);
    const char *body = text + 10;
    if (!strncmp(body, "stall stage=", 12)) {
        uint32_t ms = token_u32(text, "no_frame_ms");
        if (ms > x->stall_max_ms) x->stall_max_ms = ms;
        if (!token_value(text, "stage", v, sizeof(v))) return;
        if (!strcmp(v, "startup")) count16(&x->stalls_startup);
        /* An idle desktop that owes a frame nobody asked for: no input
         * pending and the display its own (a refused display is a
         * full-screen VM's, and that record says so). */
        else if (!strcmp(v, "idle") && !token_u32(text, "input_pending") && !strstr(text, " display=refused")) count16(&x->stalls_idle);
        else count16(&x->stalls_other);
    } else if (!strncmp(body, "startup entry_ms=", 17)) {
        count16(&x->starts); x->start_ms = token_u32(text, "total_ms");
    } else if (!strncmp(body, "session first-frame ms=", 23)) {
        count16(&x->first_frames); x->first_frame_ms = token_u32(text, "ms");
    } else if (!strncmp(body, "wallpaper source=", 17)) {
        uint32_t ms = token_u32(text, "ms");
        count16(&x->wallpapers); if (ms > x->wallpaper_ms_max) x->wallpaper_ms_max = ms;
        if (!token_value(text, "source", x->wallpaper, sizeof(x->wallpaper))) x->wallpaper[0] = 0;
    } else if (!strncmp(body, "registry-daily ms=", 18)) {
        uint32_t ms = token_u32(text, "ms");
        count16(&x->dailies); if (ms > x->daily_ms_max) x->daily_ms_max = ms;
        if (!token_value(text, "thread", v, sizeof(v)) || strcmp(v, "worker")) count16(&x->dailies_blocking);
    } else if (!strncmp(body, "start-menu first-frame ms=", 26)) {
        uint32_t ms = token_u32(text, "ms");
        count16(&x->menus); if (ms > x->menu_ms_max) x->menu_ms_max = ms;
    } else if (!strncmp(body, "first-frame name=", 17) && token_value(text, "name", v, sizeof(v))) {
        uint32_t ms = token_u32(text, "total_ms"), pid = token_u32(text, "pid");
        int cold = 0;
        for (unsigned k = 0; pid && k < 8u; k++) cold |= x->cold_pid[k] == pid;
        if (!strcmp(v, "files")) {
            if (cold) { count16(&x->files_cold); if (ms > x->files_cold_ms_max) x->files_cold_ms_max = ms; }
            else { count16(&x->files); if (ms > x->files_ms_max) x->files_ms_max = ms; }
        } else if (!strcmp(v, "control")) {
            if (cold) { count16(&x->controls_cold); if (ms > x->control_cold_ms_max) x->control_cold_ms_max = ms; }
            else { count16(&x->controls); if (ms > x->control_ms_max) x->control_ms_max = ms; }
        }
    }
}
void at_slice_line(struct at_slice *s, const struct at_manifest *m, const char *line, size_t n)
{
    const char *mark = find_bytes(line, n, AT_MARK_PREFIX);
    if (mark) {
        char text[160]; size_t len = n - (size_t)(mark - line);
        if (len >= sizeof(text)) len = sizeof(text) - 1;
        memcpy(text, mark, len); text[len] = 0;
        char verb[16], id[AT_ID_MAX], extra[40];
        if (sscanf(text + strlen(AT_MARK_PREFIX), "%15s %31s %39s", verb, id, extra) == 3) {
            int i = at_manifest_check_index(m, id);
            char want[24]; snprintf(want, sizeof(want), "run=%s", s->run);
            if (i >= 0 && !strcmp(verb, "begin") && !strcmp(extra, want)) { s->current = i; s->marked[i] |= 1; s->seen_begin++; return; }
            if (i >= 0 && !strcmp(verb, "end") && !strcmp(extra, want)) { if (s->current == i) s->current = -1; s->marked[i] |= 2; s->seen_end++; return; }
            if (i >= 0 && !strcmp(verb, "pid") && s->current == i) { s->pid[i] = (uint32_t)strtoul(extra, NULL, 10); return; }
        }
    }
    /* fx-gamecheck: the last 3D probe verdict of the boot, before and outside every slice. */
    const char *probe = find_bytes(line, n, "[3d] probe ");
    if (probe) {
        char text[AT_LINE_MAX], v[24];
        record_text(text, sizeof(text), line, n, probe);
        if (token_value(text, "result", v, sizeof(v))) {
            s->probe_blocked = !strcmp(v, "blocked");
            if (!token_value(text, "reason", s->probe_reason, sizeof(s->probe_reason))) s->probe_reason[0] = 0;
        }
    }
    /* fx-animfluid: the logon's transitions, before and outside every slice. */
    const char *logon = find_bytes(line, n, "[logon] transition ");
    if (logon) {
        char text[AT_LINE_MAX], v[24];
        record_text(text, sizeof(text), line, n, logon);
        if (token_value(text, "frames", v, sizeof(v))) {
            unsigned long frames = strtoul(v, NULL, 10);
            uint32_t max = token_value(text, "frame_max_us", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            uint32_t first = token_value(text, "first_us", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            int interrupted = token_value(text, "interrupted", v, sizeof(v)) && strcmp(v, "0");
            if (s->logon_transitions < 65535u) s->logon_transitions++;
            if (max > s->logon_frame_max_us) s->logon_frame_max_us = max;
            char kind[8];
            int screen = token_value(text, "kind", kind, sizeof(kind)) && !strcmp(kind, "screen");
            if (screen && first > s->logon_response_us_max) s->logon_response_us_max = first;
            if (!screen && first > s->logon_first_us_max) s->logon_first_us_max = first;
            if (!interrupted) {
                uint16_t f = (uint16_t)(frames > 65535u ? 65535u : frames);
                if (!s->logon_frames_min || f < s->logon_frames_min) s->logon_frames_min = f;
                if (frames < AT_LOGON_FRAMES_MIN && s->logon_short < 65535u) s->logon_short++;
            }
        }
    }
    /* fx-animfluid: the desktop's reveal after the logon's screen (kind logon). */
    const char *reveal = find_bytes(line, n, "[desktop] reveal frames=");
    if (reveal) {
        char text[AT_LINE_MAX];
        record_text(text, sizeof(text), line, n, reveal);
        uint32_t frames = token_u32(text, "frames"), ms = token_u32(text, "ms");
        uint32_t frame = token_u32(text, "frame_max_us"), interval = token_u32(text, "interval_max_us");
        uint16_t f = (uint16_t)(frames > 65535u ? 65535u : frames);
        uint32_t pre = token_u32(text, "precomposed_px");   /* fx-animfluid round 5 (0 on older records) */
        if (!s->reveals || pre < s->reveal_precomposed_min) s->reveal_precomposed_min = pre;
        if (!s->reveals || f < s->reveal_frames_min) s->reveal_frames_min = f;
        if (ms > s->reveal_ms_max) s->reveal_ms_max = ms;
        if (frame > s->reveal_worst_us) s->reveal_worst_us = frame;
        if (interval > s->reveal_worst_us) s->reveal_worst_us = interval;
        if (s->reveals < 65535u) s->reveals++;
    }
    slice_session_line(s, line, n);
    if (s->current < 0) return;
    const struct at_check *c = &m->checks[s->current];
    uint32_t pid = s->pid[s->current] ? s->pid[s->current] : c->pid;
    if (c->kind == AT_KIND_GAME) slice_game_line(s, c, pid, line, n);
    /* fx-deskopen: the desktop's window records inside this check's slice. */
    const char *show = find_bytes(line, n, "[desktop] first-show ");
    const char *anim = show ? NULL : find_bytes(line, n, "[desktop] animate kind=");
    if (show || anim) {
        char text[AT_LINE_MAX], v[24];
        size_t len = n - (size_t)((show ? show : anim) - line);
        if (len >= sizeof(text)) len = sizeof(text) - 1;
        memcpy(text, show ? show : anim, len); text[len] = 0;
        unsigned i = (unsigned)s->current;
        if (show && s->shows[i] < AT_SHOWS && token_value(text, "pid", v, sizeof(v))) {
            struct at_show *w = &s->show[i][s->shows[i]++];
            w->pid = (uint32_t)strtoul(v, NULL, 10);
            w->show_ms = token_value(text, "click_to_show_ms", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            w->partial = token_value(text, "partial_frames", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            w->zoom = token_value(text, "zoom", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            w->zoom_to_show_ms = token_value(text, "zoom_to_show_ms", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            w->placeholder = token_value(text, "placeholder", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
        }
        if (anim && token_value(text, "fps", v, sizeof(v))) {
            unsigned fps = (unsigned)strtoul(v, NULL, 10);
            uint32_t max = token_value(text, "frame_max_us", v, sizeof(v)) ? (uint32_t)strtoul(v, NULL, 10) : 0;
            /* fx-animfluid round 2: cap=0 is a change without a moving image (a window
             * larger than the frame budget: its hold alone); its few frames are slices,
             * not a motion, so only its frame time is judged. */
            char capv[16];
            int imageless = token_value(text, "cap", capv, sizeof(capv)) && strtoul(capv, NULL, 10) == 0;
            /* fx-animfluid round 4: image=0 says it directly (the record prints a cap of 0
             * as 1000); ring_rows > 0 with image=0 is a large close or minimise that kept
             * off-screen rows for its image and still drew none. */
            {
                char iv[8], rv[16];
                int has_image = token_value(text, "image", iv, sizeof(iv)) != NULL;
                unsigned long rows = token_value(text, "ring_rows", rv, sizeof(rv)) ? strtoul(rv, NULL, 10) : 0;
                if (has_image && !strcmp(iv, "0")) {
                    imageless = 1;
                    if (rows && s->anims_ring_noimage[i] < 65535u) s->anims_ring_noimage[i]++;
                }
                if (token_value(text, "ring_px_max", rv, sizeof(rv))) {
                    unsigned long px = strtoul(rv, NULL, 10);
                    if (px > s->anim_ring_px_max[i]) s->anim_ring_px_max[i] = (uint32_t)(px > 0xffffffffu ? 0xffffffffu : px);
                }
                /* fx-anim3d: the 3D path's state (anim3d.h desk_gpu_reason). Refused
                 * (3D not qualified), busy, lease, yield, cursor and off are the
                 * adapter's or the session's state; the others (uncalibrated too:
                 * the session's 3D rate was not measured before the close) left a
                 * window the 3D engine should have carried without its image. */
                char gv[16];
                if (token_value(text, "gpu", gv, sizeof(gv))) {
                    if (!strcmp(gv, "on") && s->anims_gpu[i] < 65535u) s->anims_gpu[i]++;
                    int missed = !strcmp(gv, "slow") || !strcmp(gv, "memory") || !strcmp(gv, "late") || !strcmp(gv, "fault") ||
                                 !strcmp(gv, "disabled") || !strcmp(gv, "unavailable") || !strcmp(gv, "uncalibrated") ||
                                 !strcmp(gv, "load");   /* fx-anim3d round 2: this machine's uploads too slow */
                    if (missed && has_image && !strcmp(iv, "0") && s->anims_gpu_noimage[i] < 65535u) s->anims_gpu_noimage[i]++;
                    if (token_value(text, "gpu_us_max", rv, sizeof(rv))) {
                        unsigned long us = strtoul(rv, NULL, 10);
                        if (us > s->anim_gpu_us_max[i]) s->anim_gpu_us_max[i] = (uint32_t)(us > 0xffffffffu ? 0xffffffffu : us);
                    }
                }
                /* fx-anim3d round 2: click to the first moved frame (figure only). */
                if (has_image && !strcmp(iv, "1") && token_value(text, "start_us", rv, sizeof(rv))) {
                    unsigned long us = strtoul(rv, NULL, 10);
                    if (us > s->anim_start_us_max[i]) s->anim_start_us_max[i] = (uint32_t)(us > 0xffffffffu ? 0xffffffffu : us);
                }
            }
            if (imageless) {
                if (max > s->anim_frame_max_us[i]) s->anim_frame_max_us[i] = max;
                if (!s->anims[i]) s->anim_fps_min[i] = 65535u;
                if (s->anims[i] < 65535u) s->anims[i]++;
                if (!s->anim_cap_min[i] || s->anim_cap_min[i] > 1) s->anim_cap_min[i] = 1;
                goto anim_done;
            }
            if (!s->anims[i] || fps < s->anim_fps_min[i]) s->anim_fps_min[i] = (uint16_t)(fps > 65535u ? 65535u : fps);
            if (max > s->anim_frame_max_us[i]) s->anim_frame_max_us[i] = max;
            if (s->anims[i] < 65535u) s->anims[i]++;
            char kind[16];
            int opening = token_value(text, "kind", kind, sizeof(kind)) &&
                (!strcmp(kind, "open") || !strcmp(kind, "sheet") || !strcmp(kind, "restore") || !strcmp(kind, "maximise"));
            if (opening && token_value(text, "over_window", v, sizeof(v)) && strcmp(v, "0") && s->anims_unheld[i] < 65535u) s->anims_unheld[i]++;
            /* fx-animfluid: the planned duration, when the record names it. */
            if (token_value(text, "duration_ms", v, sizeof(v))) {
                unsigned long duration = strtoul(v, NULL, 10);
                unsigned long frames = token_value(text, "frames", v, sizeof(v)) ? strtoul(v, NULL, 10) : 0;
                uint16_t f = (uint16_t)(frames > 65535u ? 65535u : frames);
                if (!s->anims_timed[i] || f < s->anim_frames_min[i]) s->anim_frames_min[i] = f;
                if (s->anims_timed[i] < 65535u) s->anims_timed[i]++;
                if (duration <= 60000u && frames < AT_ANIM_FRAMES_MIN((unsigned)duration) && s->anims_short[i] < 65535u) s->anims_short[i]++;
            }
            if (token_value(text, "cap", v, sizeof(v))) {
                unsigned long cap = strtoul(v, NULL, 10);
                uint16_t k = (uint16_t)(cap > 1000u ? 1000u : cap);
                if (!s->anim_cap_min[i] || k < s->anim_cap_min[i]) s->anim_cap_min[i] = k ? k : 1;
            }
        }
    anim_done:;
    }
    for (unsigned k = 0; k < AT_PREDICATES; k++) {
        if (c->expect[k][0] && at_match(c->expect[k], line, n, pid)) s->expect_hit[s->current] |= (uint8_t)(1u << k);
        if (c->reject[k][0] && at_match(c->reject[k], line, n, pid)) s->reject_hit[s->current] |= (uint8_t)(1u << k);
    }
}
static int window_kind(unsigned kind)
{
    return kind == AT_KIND_PROGRAM || kind == AT_KIND_INPUT || kind == AT_KIND_FILES || kind == AT_KIND_WIN32 ||
           kind == AT_KIND_DOS || kind == AT_KIND_INSTALLER;
}
/* fx-deskopen: the window figures and the ordering and fluidity verdicts. */
static int slice_windows(const struct at_slice *s, struct at_check *c, unsigned i)
{
    if (!window_kind(c->kind) || (c->status != AT_PASS && c->status != AT_FAIL)) return 0;
    uint32_t pid = s->pid[i] ? s->pid[i] : c->pid;
    const struct at_show *w = NULL;
    for (unsigned k = 0; k < s->shows[i]; k++) if (pid && s->show[i][k].pid == pid) { w = &s->show[i][k]; break; }
    int changed = 0, was = c->status == AT_PASS;
    if (w) {
        at_figure_u(c->figures, sizeof(c->figures), "show_ms", w->show_ms);
        at_figure_u(c->figures, sizeof(c->figures), "partial", w->partial);
        at_figure_u(c->figures, sizeof(c->figures), "zoom", w->zoom);
        if (w->zoom) at_figure_u(c->figures, sizeof(c->figures), "zoom_to_show_ms", w->zoom_to_show_ms);
        if (w->placeholder) at_figure(c->figures, sizeof(c->figures), "placeholder", "1");
        if (w->partial && !w->placeholder) { c->status = AT_FAIL; at_fail_reason(c, "partial_frame"); }
    }
    if (s->anims[i]) {
        at_figure_u(c->figures, sizeof(c->figures), "anim", s->anims[i]);
        if (s->anim_fps_min[i] != 65535u) at_figure_u(c->figures, sizeof(c->figures), "anim_fps", s->anim_fps_min[i]);   /* 65535: only image-less records */
        at_figure_u(c->figures, sizeof(c->figures), "anim_frame_max_us", s->anim_frame_max_us[i]);
        if (s->anims_timed[i]) at_figure_u(c->figures, sizeof(c->figures), "anim_frames", s->anim_frames_min[i]);
        at_figure_u(c->figures, sizeof(c->figures), "anim_cap", s->anim_cap_min[i] ? s->anim_cap_min[i] : 1000u);
        if (s->anim_ring_px_max[i]) at_figure_u(c->figures, sizeof(c->figures), "anim_ring_px", s->anim_ring_px_max[i]);
        if (s->anims_gpu[i]) at_figure_u(c->figures, sizeof(c->figures), "anim_gpu", s->anims_gpu[i]);   /* fx-anim3d */
        if (s->anim_gpu_us_max[i]) at_figure_u(c->figures, sizeof(c->figures), "anim_gpu_us", s->anim_gpu_us_max[i]);
        if (s->anim_start_us_max[i]) at_figure_u(c->figures, sizeof(c->figures), "anim_start_us", s->anim_start_us_max[i]);   /* round 2 */
        if (s->anims_unheld[i]) { c->status = AT_FAIL; at_fail_reason(c, "zoom_over_window"); }
        else if (s->anims_ring_noimage[i]) { c->status = AT_FAIL; at_fail_reason(c, "anim_ring_no_image"); }
        else if (s->anims_gpu_noimage[i]) { c->status = AT_FAIL; at_fail_reason(c, "anim_3d_no_image"); }   /* fx-anim3d */
        else if (s->anim_fps_min[i] < AT_OPEN_FPS_MIN) { c->status = AT_FAIL; at_fail_reason(c, "anim_fps_low"); }
        else if (s->anim_frame_max_us[i] >= AT_OPEN_FRAME_MAX_US) { c->status = AT_FAIL; at_fail_reason(c, "anim_frame_slow"); }
        else if (s->anims_short[i]) { c->status = AT_FAIL; at_fail_reason(c, "anim_frames_low"); }
    }
    if (was && c->status == AT_FAIL) changed = 1;
    return changed;
}
/* fx-gamecheck: the game figures and verdicts of a game check's slice. */
static unsigned hist_rank(const struct at_game_slice *g, unsigned total, unsigned permille)
{
    unsigned want = (unsigned)(((unsigned long long)total * permille + 999u) / 1000u), seen = 0;
    if (!want) want = 1;
    for (unsigned f = 0; f < AT_GAME_HIST; f++) { seen += g->hist[f]; if (seen >= want) return f; }
    return AT_GAME_HIST - 1;
}
/* The dialog figure keeps the first 39 characters of the box text (at_game_slice.dialog[40]). */
static int is_cd_prompt(const char *dialog)
{
    static const char prompt[] = "Please insert the Worms Armageddon CD";
    return !strncmp(dialog, prompt, sizeof(prompt) - 1);
}
static int slice_game(const struct at_slice *s, struct at_check *c, unsigned i)
{
    if (c->kind != AT_KIND_GAME || (c->status != AT_PASS && c->status != AT_FAIL)) return 0;
    const struct at_game_slice *g = NULL;
    for (unsigned k = 0; k < s->games; k++) if (s->game[k].check == (int16_t)i) g = &s->game[k];
    static const struct at_game_slice none = {0};
    if (!g) g = &none;
    unsigned recipe = at_game_recipe(c->arg), counted = 0;
    for (unsigned f = 0; f < AT_GAME_HIST; f++) counted += g->hist[f];
    int was = c->status == AT_PASS, q3 = recipe == AT_GAME_Q3MENU || recipe == AT_GAME_Q3DEMO || recipe == AT_GAME_Q3KEYS;
    unsigned median = counted ? hist_rank(g, counted, 500) : 0;
    at_figure_u(c->figures, sizeof(c->figures), "gl_s", g->gl_seconds);
    if (counted) {
        at_figure_u(c->figures, sizeof(c->figures), "gl_fps", median);
        at_figure_u(c->figures, sizeof(c->figures), "gl_p10", hist_rank(g, counted, 100));
    }
    if (g->presents) at_figure_u(c->figures, sizeof(c->figures), "presents", g->presents);
    uint32_t pid = s->pid[i] ? s->pid[i] : c->pid;
    if (g->shims[0] && g->start_pid == pid) at_figure(c->figures, sizeof(c->figures), "shims", g->shims);
    if (g->dialog[0]) at_figure(c->figures, sizeof(c->figures), "dialog", g->dialog);
    if (q3 && s->probe_blocked) at_figure(c->figures, sizeof(c->figures), "probe", s->probe_reason[0] ? s->probe_reason : "blocked");
    /* fx-t23verify: the lease's release, the key balance, the played seconds, the CD track, the file failures */
    if (g->revokes) { at_figure_u(c->figures, sizeof(c->figures), "revokes", g->revokes); at_figure(c->figures, sizeof(c->figures), "revoke", g->revoke_result ? "failed" : "0"); }
    if (g->lk_seen) {
        at_figure_u(c->figures, sizeof(c->figures), "keys_p", g->lk_presses);
        at_figure_u(c->figures, sizeof(c->figures), "keys_r", g->lk_releases);
        at_figure_u(c->figures, sizeof(c->figures), "keys_held", g->lk_held);
    }
    if (g->dk_seen) {
        at_figure_u(c->figures, sizeof(c->figures), "keys_owed", g->dk_owed);
        at_figure_u(c->figures, sizeof(c->figures), "keys_released", g->dk_released);
    }
    if (g->play_marked && (recipe == AT_GAME_HLNEW || recipe == AT_GAME_WORMSMATCH))
        at_figure_u(c->figures, sizeof(c->figures), "play_s", recipe == AT_GAME_HLNEW ? g->play_seconds :
                    g->presents > g->play_presents_from ? g->presents - g->play_presents_from : 0);
    if (g->cd_track[0]) { at_figure(c->figures, sizeof(c->figures), "cd_track", g->cd_track); if (g->cd_path[0]) at_figure(c->figures, sizeof(c->figures), "cd_path", g->cd_path); }
    if (g->file_fails) at_figure_u(c->figures, sizeof(c->figures), "file_fails", g->file_fails);
    if (g->box[0]) at_figure(c->figures, sizeof(c->figures), "box", g->box);
    /* fx-testsgreen: the game's own "insert the CD" box (the Worms Armageddon CD is not in the drive) is a
     * missing fixture, not a defect: SKIP cd_absent, whether the driver already ended the check at the box
     * (FAIL error_dialog from a window titled "Error") or the slice shows it after a pass. Any other box
     * still fails error_dialog. */
    if (recipe == AT_GAME_WORMS && is_cd_prompt(g->dialog) &&
        (c->status == AT_PASS || (c->status == AT_FAIL && !strcmp(c->reason, "error_dialog")))) {
        c->status = AT_SKIP; at_set_reason(c, "cd_absent"); c->reason_failed = 0;
        return 0;
    }
    /* fx-t23verify: the installer's own "exp1:" box (fx-scinst) names the failure the driver saw as a window titled "Error" */
    if (recipe == AT_GAME_SCINSTALL && !strncmp(g->box, "exp1:", 5) && c->status == AT_FAIL && !strcmp(c->reason, "error_dialog")) {
        at_set_reason(c, "exp1_error");
        return 0;
    }
    if (c->status == AT_PASS) {
        if (g->disc_not_ready) { c->status = AT_FAIL; at_fail_reason(c, "hl_disc_not_ready"); }
        else if (g->dialog[0]) { c->status = AT_FAIL; at_fail_reason(c, "error_dialog"); }
        else if (q3 && s->probe_blocked) { c->status = AT_FAIL; at_fail_reason(c, "probe_blocked"); }
        else if (q3 && !g->gl_seconds) { c->status = AT_FAIL; at_fail_reason(c, "no_3d_frames"); }
        else if (q3 && counted && median < AT_GAME_FPS_FLOOR) { c->status = AT_FAIL; at_fail_reason(c, "fps_low"); }
        else if ((recipe == AT_GAME_WORMS || recipe == AT_GAME_WORMSMATCH) && g->presents < 2) { c->status = AT_FAIL; at_fail_reason(c, "no_presents"); }
        else if (recipe == AT_GAME_Q3KEYS && g->lk_seen && (g->lk_presses != g->lk_releases || g->lk_held)) { c->status = AT_FAIL; at_fail_reason(c, "keys_unbalanced"); }
        else if (recipe == AT_GAME_Q3KEYS && g->dk_released) { c->status = AT_FAIL; at_fail_reason(c, "keys_released"); }
        else if (recipe == AT_GAME_HLNEW && g->play_seconds < AT_GAME_PLAY_S) { c->status = AT_FAIL; at_fail_reason(c, "play_frames_low"); }
        else if (recipe == AT_GAME_WORMSMATCH && (!g->play_marked || g->presents < g->play_presents_from + AT_GAME_PLAY_S)) { c->status = AT_FAIL; at_fail_reason(c, "play_presents_low"); }
        else if (recipe == AT_GAME_SCINSTALL && !strncmp(g->box, "exp1:", 5)) { c->status = AT_FAIL; at_fail_reason(c, "exp1_error"); }
    }
    return was && c->status == AT_FAIL;
}
/* fx-animfluid: a logon check, from the boot's transition records. */
static int slice_logon(const struct at_slice *s, struct at_check *c)
{
    if (c->kind != AT_KIND_LOGON || c->status == AT_SKIP) return 0;   /* filtered out by only= */
    int was = c->status == AT_PASS;
    c->figures[0] = 0; c->reason[0] = 0;
    at_figure_u(c->figures, sizeof(c->figures), "transitions", s->logon_transitions);
    if (s->reveals) {
        at_figure_u(c->figures, sizeof(c->figures), "reveal_frames", s->reveal_frames_min);
        at_figure_u(c->figures, sizeof(c->figures), "reveal_ms", s->reveal_ms_max);
        /* fx-animfluid round 5: the frame composed under LOGON's screen (0: a reveal
         * composed after the activation, as before round 5; a figure, the frame
         * times above are the verdict). */
        at_figure_u(c->figures, sizeof(c->figures), "reveal_precomposed_px", s->reveal_precomposed_min);
    }
    if (!s->logon_transitions) { c->status = AT_FAIL; at_fail_reason(c, "no_transitions"); return was; }
    at_figure_u(c->figures, sizeof(c->figures), "frames_min", s->logon_frames_min);
    at_figure_u(c->figures, sizeof(c->figures), "frame_max_us", s->logon_frame_max_us);
    at_figure_u(c->figures, sizeof(c->figures), "response_ms", s->logon_response_us_max / 1000u);
    at_figure_u(c->figures, sizeof(c->figures), "show_ms", s->logon_first_us_max / 1000u);
    c->status = AT_PASS;
    if (s->logon_short) { c->status = AT_FAIL; at_fail_reason(c, "logon_frames_low"); }
    else if (s->logon_frame_max_us >= AT_LOGON_FRAME_MAX_US) { c->status = AT_FAIL; at_fail_reason(c, "logon_frame_slow"); }
    else if (s->logon_response_us_max >= AT_LOGON_RESPONSE_US) { c->status = AT_FAIL; at_fail_reason(c, "logon_response_slow"); }
    else if (s->reveals && s->reveal_frames_min < AT_REVEAL_FRAMES_MIN) { c->status = AT_FAIL; at_fail_reason(c, "reveal_frames_low"); }
    else if (s->reveals && s->reveal_worst_us >= AT_REVEAL_FRAME_MAX_US) { c->status = AT_FAIL; at_fail_reason(c, "reveal_frame_slow"); }
    return was != (c->status == AT_PASS);
}
/* fx-animfluid: a session check, from the boot's desktop records. */
static int slice_session(const struct at_slice *s, struct at_check *c)
{
    if (c->kind != AT_KIND_SESSION || c->status == AT_SKIP) return 0;   /* filtered out by only= */
    const struct at_session_slice *x = &s->session;
    int was = c->status == AT_PASS;
    c->figures[0] = 0; c->reason[0] = 0;
    at_figure_u(c->figures, sizeof(c->figures), "stalls", x->stalls_idle);
    if (x->stalls_startup) at_figure_u(c->figures, sizeof(c->figures), "stalls_startup", x->stalls_startup);
    if (x->stalls_other) at_figure_u(c->figures, sizeof(c->figures), "stalls_other", x->stalls_other);
    if (x->stall_max_ms) at_figure_u(c->figures, sizeof(c->figures), "stall_max_ms", x->stall_max_ms);
    if (x->starts) at_figure_u(c->figures, sizeof(c->figures), "start_ms", x->start_ms);
    if (x->first_frames) at_figure_u(c->figures, sizeof(c->figures), "first_frame_ms", x->first_frame_ms);
    if (x->wallpapers) {
        at_figure(c->figures, sizeof(c->figures), "wallpaper", x->wallpaper[0] ? x->wallpaper : "-");
        at_figure_u(c->figures, sizeof(c->figures), "wallpaper_ms", x->wallpaper_ms_max);
    }
    if (x->dailies) at_figure_u(c->figures, sizeof(c->figures), "daily_ms", x->daily_ms_max);
    if (x->menus) at_figure_u(c->figures, sizeof(c->figures), "menu_ms", x->menu_ms_max);
    if (x->files) at_figure_u(c->figures, sizeof(c->figures), "files_ms", x->files_ms_max);
    if (x->controls) at_figure_u(c->figures, sizeof(c->figures), "control_ms", x->control_ms_max);
    if (x->files_cold) at_figure_u(c->figures, sizeof(c->figures), "files_cold_ms", x->files_cold_ms_max);   /* fx-animfluid round 4 */
    if (x->controls_cold) at_figure_u(c->figures, sizeof(c->figures), "control_cold_ms", x->control_cold_ms_max);
    c->status = AT_PASS;
    if (!x->starts) { c->status = AT_FAIL; at_fail_reason(c, "no_session_records"); }
    else if (x->stalls_idle) { c->status = AT_FAIL; at_fail_reason(c, "idle_stall"); }
    else if (x->stalls_startup) { c->status = AT_FAIL; at_fail_reason(c, "startup_blocked"); }
    else if (x->dailies_blocking) { c->status = AT_FAIL; at_fail_reason(c, "daily_on_desktop"); }
    else if (x->menus && x->menu_ms_max >= AT_SESSION_MENU_MS) { c->status = AT_FAIL; at_fail_reason(c, "start_menu_slow"); }
    else if (x->files && x->files_ms_max >= AT_SESSION_WINDOW_MS) { c->status = AT_FAIL; at_fail_reason(c, "files_slow"); }
    else if (x->controls && x->control_ms_max >= AT_SESSION_WINDOW_MS) { c->status = AT_FAIL; at_fail_reason(c, "control_slow"); }
    return was != (c->status == AT_PASS);
}
int at_slice_apply(const struct at_slice *s, struct at_manifest *m)
{
    int changed = 0;
    for (unsigned i = 0; i < m->check_count; i++) changed += slice_logon(s, &m->checks[i]);
    for (unsigned i = 0; i < m->check_count; i++) changed += slice_session(s, &m->checks[i]);
    for (unsigned i = 0; i < m->check_count; i++) changed += slice_windows(s, &m->checks[i], i);
    for (unsigned i = 0; i < m->check_count; i++) changed += slice_game(s, &m->checks[i], i);
    for (unsigned i = 0; i < m->check_count; i++) {
        struct at_check *c = &m->checks[i];
        unsigned want = 0, have = s->expect_hit[i], rejected = s->reject_hit[i], predicates = 0;
        for (unsigned k = 0; k < AT_PREDICATES; k++) {
            if (c->expect[k][0]) { want |= 1u << k; predicates = 1; }
            if (c->reject[k][0]) predicates = 1;
        }
        if (!predicates || c->status != AT_PASS) continue;
        char mask[8];
        if ((s->marked[i] & 3) != 3) {
            c->status = AT_FAIL; at_figure(c->figures, sizeof(c->figures), "log_marks", "0");
            at_fail_reason(c, "log_marks_missing"); changed++; continue;
        }
        /* fx-areafix item 4: the first reason stays; a rejected line (a crash) is the cause of an
         * expected line's absence, so it is judged first, as the last-wins reason named it before. */
        if (rejected) {
            c->status = AT_FAIL; at_fail_reason(c, "log_reject_seen");
            snprintf(mask, sizeof(mask), "%u", rejected); at_figure(c->figures, sizeof(c->figures), "log_reject", mask);
            changed++;
        }
        if ((have & want) != want) {
            c->status = AT_FAIL; at_fail_reason(c, "log_expect_missing");
            snprintf(mask, sizeof(mask), "%u", have & want); at_figure(c->figures, sizeof(c->figures), "log_expect", mask);
            changed++;
        }
        if (c->status == AT_PASS) at_figure(c->figures, sizeof(c->figures), "log", "ok");
    }
    return changed;
}

int at_kernel_apply(struct at_manifest *m, const char *text, size_t length)
{
    int resolved = 0;
    size_t at = 0;
    char line[AT_LINE_MAX];
    while (at < length) {
        size_t start = at;
        while (at < length && text[at] != '\n') at++;
        size_t n = at - start; if (at < length) at++;
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, text + start, n); line[n] = 0;
        if (!strncmp(line, "Details:", 8)) break;
        char status[8], id[AT_ID_MAX];
        if (sscanf(line, "%7s %31s", status, id) != 2) continue;
        unsigned s = !strcmp(status, "PASS") ? AT_PASS : !strcmp(status, "FAIL") ? AT_FAIL : !strcmp(status, "SKIP") ? AT_SKIP : 0;
        if (!s) continue;
        for (unsigned i = 0; i < m->check_count; i++) {
            struct at_check *c = &m->checks[i];
            if (c->kind != AT_KIND_KERNEL || strcmp(c->kernel, id)) continue;
            c->status = s; c->figures[0] = 0; c->reason[0] = 0; c->reason_failed = 0;
            at_figure(c->figures, sizeof(c->figures), "source", "SELFTEST.LOG");
            char v[AT_REASON_MAX];
            if (s != AT_PASS && token_value(line, "reason", v, sizeof(v))) at_set_reason(c, v);
            if (s != AT_PASS && !c->reason[0]) at_set_reason(c, s == AT_FAIL ? "kernel_check_failed" : "kernel_check_skipped");
            c->reason_failed = s == AT_FAIL;
            resolved++;
        }
    }
    return resolved;
}

/* ---- Start menu census (shell.menu) ------------------------------------- */
void at_menu_census_init(struct at_menu_census *k) { memset(k, 0, sizeof(*k)); }
static void census_list(char *list, size_t cap, const char *a, const char *b)
{
    size_t n = strlen(list), need = strlen(a) + (b ? strlen(b) + 1 : 0) + (n ? 1 : 0);
    if (n + need + 1 > cap) return;
    if (n) strcat(list, ",");
    strcat(list, a);
    if (b) { strcat(list, "="); strcat(list, b); }
}
int at_menu_census_row(struct at_menu_census *k, int kind, char *row, int *submenu, int *other)
{
    static const char *const class_icons[] = AT_MENU_CLASS_ICONS;
    if (submenu) *submenu = 0;
    if (other) *other = -1;
    char *f[9] = {0}; unsigned nf = 0; char *p = row;
    while (nf < 9) { f[nf++] = p; char *tab = strchr(p, '\t'); if (!tab) break; *tab = 0; p = tab + 1; }
    if (nf < 7) return AT_MENU_ROW_BAD;
    unsigned action = (unsigned)strtoul(f[2], NULL, 10), flags = (unsigned)strtoul(f[4], NULL, 10);
    int arg = (int)strtol(f[3], NULL, 10);
    if (flags & AT_MENU_ITEM_SEPARATOR) return AT_MENU_ROW_IGNORED;
    k->entries++;
    if (action == AT_MENU_ACT_SUBMENU) { if (submenu) *submenu = arg; return AT_MENU_ROW_SUBMENU; }
    if (flags & AT_MENU_ITEM_DISABLED) return AT_MENU_ROW_IGNORED;
    uint32_t h16 = (uint32_t)strtoul(f[5], NULL, 16), h32 = (uint32_t)strtoul(f[6], NULL, 16);
    uint32_t source = nf > 8 ? (uint32_t)strtoul(f[8], NULL, 16) : 0;   /* fx-areafix item 6 */
    if (!h16 && !h32) {
        k->missing++;
        if (kind != AT_MENU_KIND_DOCUMENTS) census_list(k->noicon, sizeof(k->noicon), f[0], NULL);
        return AT_MENU_ROW_MISSING;
    }
    if (kind == AT_MENU_KIND_DOCUMENTS || (nf > 7 && !strcmp(f[7], "document"))) return AT_MENU_ROW_IGNORED;   /* type icons repeat by design */
    if (nf > 7 && !strcmp(f[7], "generic")) { k->generic++; return AT_MENU_ROW_GENERIC; }
    int class_icon = 0;
    for (unsigned i = 0; i < sizeof(class_icons) / sizeof(*class_icons); i++) if (!strcmp(f[1], class_icons[i])) class_icon = 1;
    for (unsigned q = 0; q < k->count; q++) {
        const struct at_menu_entry *e = &k->items[q];
        if (!strcmp(e->label, f[0]) || (e->action == action && e->arg == arg)) { if (other) *other = (int)q; return AT_MENU_ROW_REPEAT; }
    }
    for (unsigned q = 0; q < k->count && !class_icon; q++) {
        const struct at_menu_entry *e = &k->items[q];
        if ((h16 && e->hash16 == h16) || (h32 && e->hash32 == h32)) {
            if (source && e->source == source) {   /* one icon location: Windows 98 shows one picture */
                k->shared++;
                if (other) *other = (int)q;
                return AT_MENU_ROW_SHARED;
            }
            k->duplicates++;
            census_list(k->same, sizeof(k->same), e->label, f[0]);
            if (other) *other = (int)q;
            return AT_MENU_ROW_DUPLICATE;
        }
    }
    if (k->count < AT_MENU_ENTRIES_MAX) {
        struct at_menu_entry *e = &k->items[k->count++];
        snprintf(e->label, sizeof(e->label), "%s", f[0]); snprintf(e->icon, sizeof(e->icon), "%s", f[1]);
        e->hash16 = h16; e->hash32 = h32; e->source = source; e->action = action; e->arg = arg;
    }
    return AT_MENU_ROW_DISTINCT;
}

/* ---- frame-test answer (shell.frames) ------------------------------------ */
size_t at_frames_compact(const char *line, size_t length, char *out, size_t cap)
{
    if (!cap) return 0;
    out[0] = 0;
    size_t n = 0;
    const char *complete = NULL; size_t complete_n = 0;
    for (size_t at = 0; at < length;) {   /* "complete=" first */
        while (at < length && line[at] == ' ') at++;
        size_t start = at;
        while (at < length && line[at] != ' ') at++;
        if (at - start > 9 && !memcmp(line + start, "complete=", 9)) { complete = line + start; complete_n = at - start; }
    }
    if (complete && complete_n < cap) { memcpy(out, complete, complete_n); n = complete_n; out[n] = 0; }
    for (size_t at = 0; at < length;) {
        while (at < length && line[at] == ' ') at++;
        size_t start = at;
        while (at < length && line[at] != ' ') at++;
        size_t k = at - start;
        const char *w = line + start;
        if (!k || !memchr(w, '=', k)) continue;   /* "[selftest]", "desktop_frames" */
        if ((k > 7 && !memcmp(w, "window=", 7)) || (k > 5 && !memcmp(w, "step=", 5)) || (k > 9 && !memcmp(w, "complete=", 9))) continue;
        if (n + (n ? 1 : 0) + k + 1 > cap) break;
        if (n) out[n++] = ' ';
        memcpy(out + n, w, k); n += k; out[n] = 0;
    }
    return n;
}

/* ---- fx-rtfm: scripted user sessions (kind ui) ------------------------- */
static const char *const ui_verbs[AT_UI_VERBS] = {
    "none", "mkdir", "mkfile", "mktext", "binpolicy", "open", "settle", "close",
    "keys", "type", "alt", "letter", "dialog", "gone", "title", "shot",
    "exists", "absent", "size", "text", "readonly", "writable", "count", "dirs",
    "link", "alias", "wait", "run", "contains", "same", "media",
    "remember", "state", "ended", "clipempty", "cliptext", "pointer", "shellkeys", "observe", "settings", "clipformats", "clipimage", "anchor", "dropto", "scope", "peer", "shellletter", "uistate", "hold", "fixture", "path", "printqueue",
    "watch", "adopt", "use", "selected", "marquee", "modifiers", "allended", "dragto", "dragend", "filesview"
};
int at_ui_state_valid(const char *s)
{
    if (s && !strncmp(s, "sized-", 6)) {
        static const char *const edges[] = {"n","ne","e","se","s","sw","w","nw"};
        for (unsigned k=0;k<8;k++) if (!strcmp(s+6,edges[k])) return 1;
    }
    return s && (!strcmp(s, "focused") || !strcmp(s, "unfocused") || !strcmp(s, "minimized") ||
                 !strcmp(s, "normal") || !strcmp(s, "maximized") || !strcmp(s, "restored") ||
                 !strcmp(s, "moved") || !strcmp(s, "resized") || !strcmp(s, "topmost") ||
                 !strcmp(s, "notopmost") || !strcmp(s, "blocked") || !strcmp(s, "unblocked"));
}
int at_ui_state_matches(const char *s, unsigned flags, const int32_t *r, const int32_t *saved)
{
    if (!at_ui_state_valid(s)) return 0;
    if (!strcmp(s, "focused")) return !!(flags & AT_UI_FOCUSED);
    if (!strcmp(s, "unfocused")) return !(flags & AT_UI_FOCUSED);
    if (!strcmp(s, "minimized")) return !!(flags & AT_UI_MINIMIZED);
    if (!strcmp(s, "topmost")) return !!(flags & AT_UI_TOPMOST);
    if (!strcmp(s, "notopmost")) return !(flags & AT_UI_TOPMOST);
    if (!strcmp(s, "blocked")) return !!(flags & AT_UI_BLOCKED);
    if (!strcmp(s, "unblocked")) return !(flags & AT_UI_BLOCKED);
    if (!strcmp(s, "maximized")) return !(flags & AT_UI_MINIMIZED) && (flags & AT_UI_MAXIMIZED);
    if (flags & (AT_UI_MINIMIZED | AT_UI_MAXIMIZED)) return 0;
    if (!strcmp(s, "normal")) return 1;
    if (!r || !saved || r[2] <= 0 || r[3] <= 0 || saved[2] <= 0 || saved[3] <= 0) return 0;
    if (!strcmp(s, "restored")) return !memcmp(r, saved, 4 * sizeof(*r));
    if (!strcmp(s, "moved")) return (r[0] != saved[0] || r[1] != saved[1]) && r[2] == saved[2] && r[3] == saved[3];
    if (!strncmp(s,"sized-",6)) {
        const char *edge=s+6;
        int north=strchr(edge,'n')!=NULL, south=strchr(edge,'s')!=NULL;
        int west=strchr(edge,'w')!=NULL, east=strchr(edge,'e')!=NULL;
        /* Opposite edges must stay put; a moved window is never a resize. */
        return (west ? r[0]!=saved[0] && (int64_t)r[0]+r[2]==(int64_t)saved[0]+saved[2] : r[0]==saved[0]) &&
               (east ? r[2]!=saved[2] : west || r[2]==saved[2]) &&
               (north ? r[1]!=saved[1] && (int64_t)r[1]+r[3]==(int64_t)saved[1]+saved[3] : r[1]==saved[1]) &&
               (south ? r[3]!=saved[3] : north || r[3]==saved[3]);
    }
    return r[2] != saved[2] || r[3] != saved[3];
}
/* fx-rtfm round 3: mktext's escapes, decoded in place: "\n" a CR LF line break, "\\" one backslash; "\q" a quote for script strings; any other
 * backslash stays (a registry path such as Desktop\AreaTest needs none). The text never grows. */
static void ui_unescape(char *s)
{
    char *w = s;
    for (const char *r = s; *r;) {
        if (r[0] == '\\' && r[1] == 'n') { *w++ = '\r'; *w++ = '\n'; r += 2; }
        else if (r[0] == '\\' && r[1] == '\\') { *w++ = '\\'; r += 2; }
        else if (r[0] == '\\' && r[1] == 'q') { *w++ = '"'; r += 2; } /* script string, inside a quoted manifest token */
        else *w++ = *r++;
    }
    *w = 0;
}
const char *at_ui_verb_name(unsigned verb) { return verb < AT_UI_VERBS ? ui_verbs[verb] : "none"; }

int at_char_code(int ch)
{
    static const unsigned char letters[26] = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
    if (ch >= 'A' && ch <= 'Z') ch = ch - 'A' + 'a';
    if (ch >= 'a' && ch <= 'z') return letters[ch - 'a'];
    if (ch >= '1' && ch <= '9') return 2 + (ch - '1');
    if (ch == '0') return 11;
    if (ch == '.') return 52;
    if (ch == ' ') return 57;
    return -1;
}
static int key_code(const char *name, size_t n)
{
    static const struct { const char *name; unsigned code; } keys[] = {
        {"ctrl", 29}, {"shift", 42}, {"alt", 56}, {"enter", 28}, {"esc", 1}, {"tab", 15}, {"space", 57},
        {"backspace", 14}, {"del", 339}, {"delete", 339}, {"ins", 338}, {"home", 327}, {"end", 335},
        {"pgup", 329}, {"pgdn", 337}, {"up", 328}, {"down", 336}, {"left", 331}, {"right", 333},
        {"apps", 349}, {"win", 347}, {"f11", 87}, {"f12", 88}, {"dot", 52},
        /* fx-t23verify: the keypad digits (set 1, NumLock decides digit or navigation) and NumLock */
        {"kp7", 71}, {"kp8", 72}, {"kp9", 73}, {"kp4", 75}, {"kp5", 76}, {"kp6", 77}, {"kp1", 79}, {"kp2", 80},
        /* Keypad minus is '-' on both supported layouts; scan 12 is an
         * apostrophe on Italian keyboards, not Alt+Hyphen. */
        {"kp3", 81}, {"kp0", 82}, {"numlock", 69}, {"minus", 74}, {"printscreen", 311}, {"rshift", 54}};
    if (n == 1) return at_char_code((unsigned char)name[0]);
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (strlen(keys[i].name) == n && !strncmp(keys[i].name, name, n)) return (int)keys[i].code;
    if (n >= 2 && n <= 3 && name[0] == 'f' && name[1] >= '1' && name[1] <= '9') {   /* f1..f10 = 59..68 */
        unsigned v = (unsigned)(name[1] - '0');
        if (n == 3) { if (name[1] != '1' || name[2] != '0') return -1; v = 10; }
        return (int)(58 + v);
    }
    return -1;
}
static int append_code(char *out, size_t cap, size_t *at, const char *sep, int code)
{
    int w = snprintf(out + *at, cap - *at, "%s%d", sep, code);
    if (w < 0 || (size_t)w >= cap - *at) return -1;
    *at += (size_t)w;
    return 0;
}
int at_key_chords(const char *symbolic, char *decimal, size_t cap)
{
    size_t at = 0; unsigned chords = 0;
    if (!symbolic || !cap) return -1;
    decimal[0] = 0;
    for (const char *p = symbolic; *p;) {
        while (*p == ' ') p++;
        if (!*p) break;
        unsigned parts = 0;
        for (;;) {
            const char *end = p;
            while (*end && *end != '+' && *end != ' ') end++;
            if (end == p && *end == '+') end++;   /* a lone '+' is not a key name here */
            int code = end > p ? key_code(p, (size_t)(end - p)) : -1;
            if (code < 0 || parts >= 6 || append_code(decimal, cap, &at, parts ? "+" : chords ? " " : "", code)) return -1;
            parts++; p = end;
            if (*p != '+') break;
            p++;
            if (!*p || *p == ' ') return -1;
        }
        chords++;
    }
    return chords ? (int)at : -1;
}
int at_type_chords(const char *text, char *decimal, size_t cap)
{
    size_t at = 0;
    if (!text || !*text || !cap) return -1;
    decimal[0] = 0;
    for (const char *p = text; *p; p++) {
        int code = at_char_code((unsigned char)*p);
        if (code < 0) return -1;
        if (*p >= 'A' && *p <= 'Z') { if (append_code(decimal, cap, &at, p == text ? "" : " ", 42) || append_code(decimal, cap, &at, "+", code)) return -1; }
        else if (append_code(decimal, cap, &at, p == text ? "" : " ", code)) return -1;
    }
    return (int)at;
}
unsigned at_label_mnemonic(const char *label)
{
    for (const char *s = label; s && *s; s++) {
        if (s[0] == '&' && s[1] == '&') { s++; continue; }
        if (s[0] == '&' && s[1]) { unsigned c = (unsigned char)s[1]; return c >= 'A' && c <= 'Z' ? c + 32 : c; }
    }
    return 0;
}
void at_label_plain(const char *label, char *out, size_t cap)
{
    size_t n = 0;
    if (!cap) return;
    for (const char *s = label; s && *s && n + 1 < cap; s++) {
        if (s[0] == '&') { if (s[1] != '&') continue; s++; }
        out[n++] = *s;
    }
    out[n] = 0;
}
void at_bin_policy(const char *text, size_t length, char drive, int *confirm, int *nuke)
{
    int independent = 0, global_nuke = 0, drive_nuke = 0;
    char want[16];
    snprintf(want, sizeof(want), "drive.%c.nuke", drive >= 'A' && drive <= 'Z' ? drive + 32 : drive);
    *confirm = 1;
    for (size_t at = 0; at < length;) {
        size_t start = at;
        while (at < length && text[at] != '\n') at++;
        char line[64]; size_t n = at - start;
        if (at < length) at++;
        while (n && (text[start + n - 1] == '\r' || text[start + n - 1] == ' ')) n--;
        if (!n || n >= sizeof(line) || text[start] == '#') continue;
        memcpy(line, text + start, n); line[n] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq++ = 0;
        int v = atoi(eq) != 0;
        if (!strcmp(line, "confirm")) *confirm = v;
        else if (!strcmp(line, "independent")) independent = v;
        else if (!strcmp(line, "nuke")) global_nuke = v;
        else if (!strcmp(line, want)) drive_nuke = v;
    }
    *nuke = independent ? drive_nuke : global_nuke;
}
int at_text_equal(const char *data, size_t length, const char *expected)
{
    if (length >= 3 && (unsigned char)data[0] == 0xef && (unsigned char)data[1] == 0xbb && (unsigned char)data[2] == 0xbf) { data += 3; length -= 3; }
    while (length && (data[length - 1] == '\n' || data[length - 1] == '\r')) length--;
    return length == strlen(expected) && !memcmp(data, expected, length);
}
const char *at_ui_private_argument(const char *program, const char *argument)
{
    /* The extraction command has no GUI/Undo history and accepts exactly
     * its archive and destination. Keep its argv identical to a normal launch. */
    if (program && !strcmp(program, "files") && argument &&
        !strncmp(argument, "--extract-zip", 13) && (!argument[13] || argument[13] == ' ')) return NULL;
    if (program && !strcmp(program, "ciuknote")) return "--areatest";
    if(program && (!strcmp(program,"help") || !strcmp(program,"control") || !strcmp(program,"paint") || !strcmp(program,"viewer") || !strcmp(program,"wordpad")))return "--areatest-observe";
    return program && !strcmp(program, "files") ? "--areatest-undo" : NULL;
}

static int rel_valid(const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= AT_UI_OPERAND || s[0] == '/' || s[n - 1] == '/' || strstr(s, "..") || strstr(s, "//")) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') ||
              s[i] == ' ' || s[i] == '.' || s[i] == '_' || s[i] == '-' || s[i] == '/')) return 0;
    return 1;
}
static int domain_valid(const char *s, size_t n)
{
    if (!n || n >= 32) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' || s[i] == '-')) return 0;
    return 1;
}
/* "<domain>|<context>|<msgid>": domain checked, msgid not empty; *msgid set. */
static int translated_valid(const char *s, const char **msgid)
{
    const char *a = strchr(s, '|'), *b = a ? strchr(a + 1, '|') : NULL;
    if (!a || !b || strchr(b + 1, '|') || !domain_valid(s, (size_t)(a - s)) || !b[1]) return 0;
    *msgid = b + 1;
    return 1;
}
static int number_of(const char *s, unsigned long long max, unsigned long long *out)
{
    if (!*s) return 0;
    unsigned long long v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || v > max / 10) return 0;
        v = v * 10 + (unsigned)(*s - '0');
    }
    if (v > max) return 0;
    *out = v;
    return 1;
}
int at_ui_parse(const char *steps, struct at_ui_step *out, unsigned cap, char *error, size_t error_size)
{
    unsigned count = 0; int session = 0, dialog = 0, opened = 0, remembered = 0, clipboard = 0, settings=0, scope=0, anchor=0, printing=0;
    char watching[8]="";unsigned peers=0;int dragging=0,view_saved=0;
    if (error && error_size) error[0] = 0;
    #define UI_FAIL(...) do { if (error && error_size) snprintf(error, error_size, __VA_ARGS__); return -1; } while (0)
    if (!steps || !*steps) UI_FAIL("no steps");
    for (const char *p = steps; *p;) {
        const char *end = strchr(p, ';');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        while (n && *p == ' ') { p++; n--; }
        while (n && p[n - 1] == ' ') n--;
        if (!n) UI_FAIL("step %u: empty", count + 1);
        if (count >= cap) UI_FAIL("more than %u steps", cap);
        char text[AT_UI_OPERAND * 2];
        if (n >= sizeof(text)) UI_FAIL("step %u: too long", count + 1);
        memcpy(text, p, n); text[n] = 0;
        struct at_ui_step *st = &out[count];
        memset(st, 0, sizeof(*st));
        char *colon = strchr(text, ':');
        const char *operand = colon ? colon + 1 : "";
        if (colon) *colon = 0;
        for (unsigned v = 1; v < AT_UI_VERBS; v++) if (!strcmp(text, ui_verbs[v])) st->verb = v;
        if (!st->verb) UI_FAIL("step %u: unknown verb %.24s", count + 1, text);
        if (strlen(operand) >= sizeof(st->operand)) UI_FAIL("step %u: operand too long", count + 1);
        snprintf(st->operand, sizeof(st->operand), "%s", operand);
        unsigned verb = st->verb; unsigned k = count + 1;
        if((*watching || dragging) && (verb==AT_UI_OPEN || verb==AT_UI_PEER || verb==AT_UI_USE || verb==AT_UI_CLOSE || verb==AT_UI_ENDED))
            UI_FAIL("step %u: unfinished watch or drag",k);
        char *eq = strchr(st->operand, '=');
        char decimal[AT_TEXT_MAX];
        const char *msgid;
        switch (verb) {
        case AT_UI_MEDIA:
            if (count || (strcmp(operand,"floppy") && strcmp(operand,"ntfs")))
                UI_FAIL("step %u: media must be first, floppy or ntfs", k);
            break;
        case AT_UI_BINPOLICY: case AT_UI_SETTLE: case AT_UI_CLOSE: case AT_UI_GONE: case AT_UI_SHOT:
        case AT_UI_REMEMBER: case AT_UI_ENDED: case AT_UI_CLIPEMPTY:
            if (*operand) UI_FAIL("step %u: %s takes no operand", k, ui_verbs[verb]);
            if (verb == AT_UI_CLIPEMPTY) {
                if (opened || clipboard) UI_FAIL("step %u: clipempty must precede the session", k);
                clipboard = 1;
            }
            if (verb == AT_UI_REMEMBER) remembered = 1;
            break;
        case AT_UI_CLIPTEXT:
            if (!clipboard || !*operand) UI_FAIL("step %u: cliptext needs clipempty and text", k);
            break;
        case AT_UI_STATE:
            if (!at_ui_state_valid(operand)) UI_FAIL("step %u: unknown window state", k);
            if ((!strcmp(operand, "restored") || !strcmp(operand, "moved") || !strcmp(operand, "resized") || !strncmp(operand,"sized-",6)) && !remembered)
                UI_FAIL("step %u: state needs remember", k);
            break;
        case AT_UI_SAME:
            if (!eq) UI_FAIL("step %u: same needs <path>=<path>", k);
            *eq = 0; snprintf(st->value, sizeof(st->value), "%s", eq + 1);
            if (!rel_valid(st->value) || !strcmp(st->value, ".")) UI_FAIL("step %u: bad path %.40s", k, st->value);
            /* fall through */
        case AT_UI_MKFILE: case AT_UI_MKTEXT: case AT_UI_SIZE: case AT_UI_TEXT: case AT_UI_COUNT: case AT_UI_DIRS: case AT_UI_CONTAINS:
            if (verb == AT_UI_SAME) goto ui_path_check;
            if (eq) { *eq = 0; snprintf(st->value, sizeof(st->value), "%s", eq + 1); }
            if (verb == AT_UI_MKFILE && !eq) st->number = 64;
            else if (!eq) UI_FAIL("step %u: %s needs <path>=<value>", k, ui_verbs[verb]);
            else if (verb == AT_UI_MKFILE || verb == AT_UI_SIZE) { if (!number_of(st->value, AT_UI_MKFILE_MAX, &st->number)) UI_FAIL("step %u: bad size", k); }
            else if (verb == AT_UI_COUNT || verb == AT_UI_DIRS) { if (!number_of(st->value, 100000, &st->number)) UI_FAIL("step %u: bad count", k); }
            else if (!st->value[0] || strchr(st->value, '"')) UI_FAIL("step %u: bad text", k);
            if (verb == AT_UI_MKTEXT) ui_unescape(st->value);
            /* fall through */
        case AT_UI_MKDIR: case AT_UI_EXISTS: case AT_UI_ABSENT: case AT_UI_READONLY: case AT_UI_WRITABLE: case AT_UI_LINK: case AT_UI_ALIAS:
        ui_path_check:
            if(verb==AT_UI_LINK && eq) {
                *eq++=0;
                if(!rel_valid(eq) || !strcmp(eq,"."))UI_FAIL("step %u: bad link target",k);
                snprintf(st->value,sizeof(st->value),"%s",eq);
            }
            if (!rel_valid(st->operand)) UI_FAIL("step %u: bad path %.40s", k, st->operand);
            if (!strcmp(st->operand, ".") && verb != AT_UI_COUNT && verb != AT_UI_DIRS && verb != AT_UI_LINK)
                UI_FAIL("step %u: %s needs a name, not the folder", k, ui_verbs[verb]);
            break;
        case AT_UI_OPEN: case AT_UI_RUN: {
            if (session) UI_FAIL("step %u: %s while a session is open", k, ui_verbs[verb]);
            size_t name = strcspn(operand, " ");
            if (!domain_valid(operand, name)) UI_FAIL("step %u: %s needs a program name", k, ui_verbs[verb]);
            session = verb == AT_UI_OPEN; opened = 1; remembered = 0; anchor=0;view_saved=0;
            break;
        }
        case AT_UI_PRINTQUEUE:
            if(!strcmp(operand,"prepare")) {if(printing || session)UI_FAIL("step %u: print queue already open",k);printing=1;}
            else if(!printing)UI_FAIL("step %u: print queue not prepared",k);
            if(strcmp(operand,"prepare") && strcmp(operand,"drivers") && strcmp(operand,"drain"))UI_FAIL("step %u: bad printqueue",k);
            break;
        case AT_UI_FIXTURE:
            if(strcmp(operand,"wallpaper") && strcmp(operand,"pif") && strcmp(operand,"list") && strcmp(operand,"cdrom") && strcmp(operand,"zip")) UI_FAIL("step %u: unknown fixture",k);
            if(!strcmp(operand,"cdrom") && count) UI_FAIL("step %u: cdrom must be first",k);
            break;
        case AT_UI_PATH:
            if(!clipboard || !rel_valid(operand) || !strcmp(operand,".")) UI_FAIL("step %u: path needs clipempty and scratch name",k);
            break;
        case AT_UI_HOLD:
            if(!eq) UI_FAIL("step %u: hold needs chord=milliseconds",k);
            *eq=0;
            if(strchr(st->operand,' ') || at_key_chords(st->operand,decimal,sizeof(decimal))<0 || !number_of(eq+1,10000,&st->number) || !st->number)
                UI_FAIL("step %u: bad hold",k);
            break;
        case AT_UI_SCOPE:
            if(!strcmp(operand,"begin")) {if(scope || session)UI_FAIL("step %u: scope already open",k);scope=1;}
            else if(!strcmp(operand,"end")) {if(!scope)UI_FAIL("step %u: scope not open",k);scope=0;}
            if(strcmp(operand,"begin") && strcmp(operand,"end")) UI_FAIL("step %u: scope needs begin or end",k);
            break;
        case AT_UI_PEER:
            if(!session || !domain_valid(operand,strcspn(operand," "))) UI_FAIL("step %u: peer needs an open session and program",k);
            if(peers==4) UI_FAIL("step %u: too many peers",k);
            peers++;
            break;
        case AT_UI_WATCH:
            if(*watching || (strcmp(operand,"help") && strcmp(operand,"files") && strcmp(operand,"control")) || (!strcmp(operand,"files") && !scope)) UI_FAIL("step %u: bad watch",k);
            strcpy(watching,operand);
            break;
        case AT_UI_ADOPT:
            if(strcmp(watching,operand) || !*watching || peers==4 || dialog) UI_FAIL("step %u: adopt needs matching watch",k);
            watching[0]=0;peers++;remembered=0;view_saved=0;
            break;
        case AT_UI_USE:
            if(!number_of(operand,3,&st->number) || st->number>=peers || dialog) UI_FAIL("step %u: unknown peer",k);
            session=1;remembered=0;view_saved=0;
            break;
        case AT_UI_SELECTED:
            if(!number_of(operand,10000,&st->number)) UI_FAIL("step %u: selected needs count",k);
            break;
        case AT_UI_MARQUEE:
            if(strcmp(operand,"all")) UI_FAIL("step %u: marquee needs all",k);
            break;
        case AT_UI_MODIFIERS:
            if(strcmp(operand,"none") && strcmp(operand,"ctrl") && strcmp(operand,"shift") && strcmp(operand,"ctrl+shift")) UI_FAIL("step %u: bad modifiers",k);
            break;
        case AT_UI_ALLENDED:
            if(*operand || !peers) UI_FAIL("step %u: allended needs peers and no operand",k);
            break;
        case AT_UI_FILESVIEW:
            if(!strcmp(operand,"remember"))view_saved=1;
            else if(!strcmp(operand,"scrolled")) {if(!view_saved)UI_FAIL("step %u: filesview needs remember",k);}
            else if(strcmp(operand,"highlight")) UI_FAIL("step %u: bad filesview",k);
            break;
        case AT_UI_DRAGTO:
            if(!anchor || dragging || !rel_valid(operand) || !strcmp(operand,".") || strchr(operand,'/')) UI_FAIL("step %u: dragto needs anchor and file name",k);
            anchor=0;dragging=1;
            break;
        case AT_UI_DRAGEND:
            if(*operand || !dragging)UI_FAIL("step %u: dragend needs held drag",k);
            dragging=0;
            break;
        case AT_UI_ANCHOR:
            if(!*operand || !rel_valid(operand) || !strcmp(operand,".") || strchr(operand,'/')) UI_FAIL("step %u: anchor needs a file name",k);
            anchor=1;
            break;
        case AT_UI_DROPTO:
            if(!anchor)UI_FAIL("step %u: dropto needs anchor",k);
            anchor=0;
            if(strncmp(operand,"left,",5) && strncmp(operand,"right,",6)) UI_FAIL("step %u: dropto needs left/right and file name",k);
            { const char *name=strchr(operand,',')+1;
              if(!rel_valid(name) || !strcmp(name,".") || strchr(name,'/')) UI_FAIL("step %u: bad drop file name",k); }
            break;
        case AT_UI_SETTINGS:
            if(!strcmp(operand,"save")) {if(settings || session)UI_FAIL("step %u: settings already open",k);settings=1;}
            else if(!strcmp(operand,"access")) {if(!settings || session)UI_FAIL("step %u: access needs saved settings",k);}
            else if(!strcmp(operand,"restore")) {if(!settings || session)UI_FAIL("step %u: settings not saved or session open",k);settings=0;}
            if(strcmp(operand,"save") && strcmp(operand,"restore") && strcmp(operand,"access")) UI_FAIL("step %u: settings needs save or restore",k);
            break;
        case AT_UI_CLIPFORMATS:
            if(!clipboard || strcmp(operand,"fixture")) UI_FAIL("step %u: clipformats needs clipempty and fixture",k);
            break;
        case AT_UI_CLIPIMAGE:
            if(!clipboard || (strcmp(operand,"screen") && strcmp(operand,"window"))) UI_FAIL("step %u: bad clipimage",k);
            break;
        case AT_UI_POINTER: {
            struct at_pointer pointer;
            if(at_pointer_parse(operand,&pointer)) UI_FAIL("step %u: bad pointer recipe",k);
            break;
        }
        case AT_UI_UISTATE:
            if(strcmp(operand,"tip=1") && strcmp(operand,"tip=0") && strcmp(operand,"help=1") && strcmp(operand,"help=0")) UI_FAIL("step %u: bad UI state",k);
            break;
        case AT_UI_OBSERVE:
            if(!*operand || strspn(operand,"abcdefghijklmnopqrstuvwxyz0123456789=_-")!=strlen(operand) || !strchr(operand,'='))
                UI_FAIL("step %u: bad observation",k);
            break;
        case AT_UI_SHELLKEYS:
        case AT_UI_KEYS:
            if (at_key_chords(operand, decimal, sizeof(decimal)) < 0) UI_FAIL("step %u: bad chords %.40s", k, operand);
            break;
        case AT_UI_TYPE:
            if (at_type_chords(operand, decimal, sizeof(decimal)) < 0) UI_FAIL("step %u: cannot type %.40s", k, operand);
            break;
        case AT_UI_ALT: case AT_UI_LETTER: case AT_UI_SHELLLETTER:
            if (!translated_valid(operand, &msgid) || !at_label_mnemonic(msgid)) UI_FAIL("step %u: %s needs <domain>|<context>|<label with &>", k, ui_verbs[verb]);
            break;
        case AT_UI_DIALOG:
            if (dialog) UI_FAIL("step %u: dialog while another dialog is open", k);
            if (*operand && !(operand[0] == '~' && operand[1]) && !(operand[0] == '@' && translated_valid(operand + 1, &msgid)))
                UI_FAIL("step %u: dialog title must be ~<text> or @<domain>|<context>|<msgid>", k);
            dialog = 1;
            break;
        case AT_UI_TITLE:
            if (!*operand || (operand[0] == '@' ? !translated_valid(operand + 1, &msgid) : strchr(operand, '/') != NULL))
                UI_FAIL("step %u: title needs a folder name or @<domain>|<context>|<msgid>", k);
            break;
        case AT_UI_WAIT:
            if (!number_of(operand, 60000, &st->number) || !st->number) UI_FAIL("step %u: wait needs 1..60000 ms", k);
            break;
        default: break;
        }
        int window = verb == AT_UI_SETTLE || verb == AT_UI_CLOSE || verb == AT_UI_KEYS || verb == AT_UI_TYPE || verb == AT_UI_ALT ||
                     verb == AT_UI_LETTER || verb == AT_UI_DIALOG || verb == AT_UI_GONE || verb == AT_UI_TITLE || verb == AT_UI_SHOT ||
                     verb == AT_UI_REMEMBER || verb == AT_UI_STATE || verb == AT_UI_ENDED ||
                     verb == AT_UI_POINTER || verb == AT_UI_SHELLKEYS || verb == AT_UI_OBSERVE || verb==AT_UI_ANCHOR || verb==AT_UI_DROPTO || verb==AT_UI_HOLD || verb==AT_UI_PATH || verb==AT_UI_UISTATE || verb==AT_UI_SHELLLETTER ||
                     verb==AT_UI_WATCH || verb==AT_UI_ADOPT || verb==AT_UI_USE || verb==AT_UI_SELECTED || verb==AT_UI_MARQUEE || verb==AT_UI_MODIFIERS || verb==AT_UI_DRAGTO || verb==AT_UI_DRAGEND || verb==AT_UI_FILESVIEW;
        if (window && !session) UI_FAIL("step %u: %s needs an open session", k, ui_verbs[verb]);
        if (verb == AT_UI_GONE) { if (!dialog) UI_FAIL("step %u: gone without a dialog", k); dialog = 0; }
        if (verb == AT_UI_CLOSE || verb == AT_UI_ENDED) { if (dialog) UI_FAIL("step %u: close while a dialog is open", k); session = 0; remembered = 0; anchor=0; }
        count++;
        p += n;
        while (*p == ' ') p++;
        if (*p == ';') p++;
        else if (*p) UI_FAIL("step %u: trailing text", k);
    }
    if (!opened) UI_FAIL("no open or run step");
    if(*watching || dragging) UI_FAIL("unfinished watch or drag");
    #undef UI_FAIL
    return (int)count;
}
