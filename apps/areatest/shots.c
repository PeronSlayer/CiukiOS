/* fx-areashots: screenshot request/ack grammar, name sanitising, crop and the
 * BMP writer (shots.h). Portable C. SPDX-License-Identifier: MIT */
#include "shots.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *token(const char *line, const char *key, char *out, size_t cap)
{
    size_t k = strlen(key);
    for (const char *p = line; (p = strstr(p, key)); p += k) {
        if ((p == line || p[-1] == ' ') && p[k] == '=') {
            const char *v = p + k + 1; size_t n = strcspn(v, " \n");
            if (n >= cap) return NULL;
            memcpy(out, v, n); out[n] = 0;
            return out;
        }
    }
    return NULL;
}
static int unsigned_text(const char *s, uint64_t *out)
{
    if (!*s || strspn(s, "0123456789") != strlen(s) || strlen(s) > 19) return -1;
    *out = strtoull(s, NULL, 10);
    return 0;
}
static int name_valid(const char *s, size_t cap)
{
    size_t n = strlen(s);
    if (!n || n >= cap) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return 0;
    }
    return s[0] != '.';
}
/* The line of a text (without its newline), copied and NUL-terminated. */
static int first_line(char *line, size_t cap, const char *text, size_t length)
{
    size_t n = 0;
    while (n < length && text[n] != '\n' && text[n] != '\r') { if (n + 1 >= cap) return -1; line[n] = text[n]; n++; }
    line[n] = 0;
    return 0;
}
static size_t fit(char *out, size_t cap, int n) { return n > 0 && (size_t)n < cap ? (size_t)n : (cap ? (out[0] = 0, 0) : 0); }

size_t at_shot_request_format(char *out, size_t cap, const struct at_shot_request *r)
{
    if (!r->serial || !name_valid(r->name, sizeof(r->name))) return 0;
    for (const char *p = r->run; *p; p++) if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return 0;
    if (!r->full && (r->x < 0 || r->y < 0 || r->w < 1 || r->h < 1)) return 0;
    char rect[64];
    if (r->full) snprintf(rect, sizeof(rect), "full");
    else snprintf(rect, sizeof(rect), "%d,%d,%d,%d", (int)r->x, (int)r->y, (int)r->w, (int)r->h);
    return fit(out, cap, snprintf(out, cap, "areatest-shot format=1 run=%s serial=%u time=%llu name=%s rect=%s\n",
                                  r->run[0] ? r->run : "-", (unsigned)r->serial, (unsigned long long)r->time, r->name, rect));
}
int at_shot_request_parse(struct at_shot_request *r, const char *text, size_t length)
{
    memset(r, 0, sizeof(*r));
    char line[AT_SHOT_LINE_MAX], v[96]; uint64_t n;
    if (first_line(line, sizeof(line), text, length) || strncmp(line, "areatest-shot ", 14)) return -1;
    if (!token(line, "format", v, sizeof(v)) || strcmp(v, "1")) return -1;
    if (!token(line, "serial", v, sizeof(v)) || unsigned_text(v, &n) || !n || n > UINT32_MAX) return -1;
    r->serial = (uint32_t)n;
    if (!token(line, "time", v, sizeof(v)) || unsigned_text(v, &n)) return -1;
    r->time = n;
    if (!token(line, "run", v, sizeof(v))) return -1;
    if (strcmp(v, "-")) {
        if (strlen(v) >= sizeof(r->run) || strspn(v, "0123456789abcdef") != strlen(v)) return -1;
        strcpy(r->run, v);
    }
    if (!token(line, "name", v, sizeof(v)) || !name_valid(v, sizeof(r->name))) return -1;
    strcpy(r->name, v);
    if (!token(line, "rect", v, sizeof(v))) return -1;
    if (!strcmp(v, "full")) { r->full = 1; return 0; }
    char *at = v; long f[4];
    for (unsigned k = 0; k < 4; k++) {
        char *end;
        if (*at == '-' || *at == '+' || *at < '0' || *at > '9') return -1;
        f[k] = strtol(at, &end, 10);
        if (end == at || f[k] > 65535 || (k < 3 ? *end != ',' : *end != 0)) return -1;
        at = end + 1;
    }
    if (f[2] < 1 || f[3] < 1) return -1;
    r->x = (int32_t)f[0]; r->y = (int32_t)f[1]; r->w = (int32_t)f[2]; r->h = (int32_t)f[3];
    return 0;
}

size_t at_shot_ack_format(char *out, size_t cap, const struct at_shot_ack *a)
{
    if (!a->serial) return 0;
    if (a->result == 0 ? !name_valid(a->file, sizeof(a->file)) : a->result > 0 || a->result < -4095) return 0;
    return fit(out, cap, snprintf(out, cap, "areatest-shot-ack format=1 serial=%u result=%d file=%s size=%ux%u\n",
                                  (unsigned)a->serial, (int)a->result, a->file[0] && a->result == 0 ? a->file : "-",
                                  (unsigned)a->width, (unsigned)a->height));
}
int at_shot_ack_parse(struct at_shot_ack *a, const char *text, size_t length)
{
    memset(a, 0, sizeof(*a));
    char line[AT_SHOT_LINE_MAX], v[96]; uint64_t n;
    if (first_line(line, sizeof(line), text, length) || strncmp(line, "areatest-shot-ack ", 18)) return -1;
    if (!token(line, "format", v, sizeof(v)) || strcmp(v, "1")) return -1;
    if (!token(line, "serial", v, sizeof(v)) || unsigned_text(v, &n) || !n || n > UINT32_MAX) return -1;
    a->serial = (uint32_t)n;
    if (!token(line, "result", v, sizeof(v))) return -1;
    char *end; long r = strtol(v, &end, 10);
    if (end == v || *end || r > 0 || r < -4095) return -1;
    a->result = (int32_t)r;
    if (!token(line, "file", v, sizeof(v))) return -1;
    if (strcmp(v, "-")) { if (!name_valid(v, sizeof(a->file))) return -1; strcpy(a->file, v); }
    else if (a->result == 0) return -1;
    if (token(line, "size", v, sizeof(v))) {
        unsigned w, h; char junk;
        if (sscanf(v, "%ux%u%c", &w, &h, &junk) != 2) return -1;
        a->width = w; a->height = h;
    }
    return 0;
}
int at_shot_request_fresh(const struct at_shot_request *r, uint64_t now)
{
    if (r->time > now) return r->time - now <= 60;
    return now - r->time <= AT_SHOT_MAX_AGE_S;
}
int at_shot_request_current(const struct at_shot_request *served, const char *text, size_t length)
{
    struct at_shot_request now;
    if (!text || at_shot_request_parse(&now, text, length)) return 0;
    return now.serial == served->serial && !strcmp(now.run, served->run) && !strcmp(now.name, served->name);
}

size_t at_shot_name(char *out, size_t cap, const char *check, const char *label)
{
    if (!cap) return 0;
    size_t n = 0; int dash = 0;
    const char *parts[2] = {check, label};
    for (unsigned k = 0; k < 2; k++) {
        if (!parts[k] || !*parts[k]) continue;
        if (n) dash = 1;   /* the parts are separated by one '-' */
        for (const char *p = parts[k]; *p; p++) {
            char c = *p;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            int keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_';
            if (!keep && c != '-') c = '-';
            if (c == '-') { dash = n != 0; continue; }
            if (dash) { if (n + 1 >= cap || n + 1 >= AT_SHOT_NAME_MAX) goto done; out[n++] = '-'; dash = 0; }
            if (n + 1 >= cap || n + 1 >= AT_SHOT_NAME_MAX) goto done;
            out[n++] = c;
        }
    }
done:
    while (n && (out[n - 1] == '-' || out[n - 1] == '.')) n--;
    size_t lead = 0;
    while (lead < n && out[lead] == '.') lead++;
    if (lead) { memmove(out, out + lead, n - lead); n -= lead; }
    out[n] = 0;
    return n;
}
static int ends_with_ci(const char *s, const char *suffix)
{
    size_t n = strlen(s), k = strlen(suffix);
    if (n < k) return 0;
    for (size_t i = 0; i < k; i++) {
        char a = s[n - k + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}
size_t at_shot_program_label(char *out, size_t cap, const char *program)
{
    if (!cap) return 0;
    out[0] = 0;
    if (!program) return 0;
    const char *base = program;
    for (const char *p = program; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    size_t n = strlen(base);
    if (ends_with_ci(base, ".exe") || ends_with_ci(base, ".com")) n -= 4;
    if (n >= cap) n = cap - 1;
    memcpy(out, base, n); out[n] = 0;
    return n;
}

int at_shot_crop(const struct at_shot_request *r, uint32_t width, uint32_t height, struct at_shot_rect *out)
{
    if (!width || !height) return -1;
    if (r->full || r->w < 1 || r->h < 1) { *out = (struct at_shot_rect){0, 0, width, height}; return 0; }
    int64_t x0 = r->x < 0 ? 0 : r->x, y0 = r->y < 0 ? 0 : r->y;
    int64_t x1 = (int64_t)r->x + r->w, y1 = (int64_t)r->y + r->h;
    if (x1 > (int64_t)width) x1 = width;
    if (y1 > (int64_t)height) y1 = height;
    if (x1 <= x0 || y1 <= y0) return -1;
    *out = (struct at_shot_rect){(uint32_t)x0, (uint32_t)y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0)};
    return 0;
}

static void put32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
size_t at_bmp_row_bytes(uint32_t width) { return ((size_t)width * 3 + 3) & ~(size_t)3; }
size_t at_bmp_size(const struct at_shot_rect *r) { return 54 + at_bmp_row_bytes(r->w) * r->h; }
int at_bmp_write(const uint8_t *pixels, uint32_t pitch, const struct at_shot_rect *r, uint8_t *scratch, size_t scratch_size,
                 at_bmp_sink write, void *context)
{
    size_t row = at_bmp_row_bytes(r->w);
    if (!pixels || !r->w || !r->h || scratch_size < row || pitch < (size_t)(r->x + r->w) * 4) return -1;
    uint8_t header[54];
    memset(header, 0, sizeof(header));
    header[0] = 'B'; header[1] = 'M';
    put32(header + 2, (uint32_t)(54 + row * r->h)); put32(header + 10, 54);
    put32(header + 14, 40); put32(header + 18, r->w); put32(header + 22, r->h);
    put16(header + 26, 1); put16(header + 28, 24); put32(header + 34, (uint32_t)(row * r->h));
    put32(header + 38, 2835); put32(header + 42, 2835);
    if (write(context, header, sizeof(header))) return -1;
    for (uint32_t y = r->h; y-- > 0;) {
        const uint8_t *src = pixels + (size_t)(r->y + y) * pitch + (size_t)r->x * 4;
        memset(scratch + (size_t)r->w * 3, 0, row - (size_t)r->w * 3);
        for (uint32_t x = 0; x < r->w; x++) { scratch[x * 3] = src[x * 4]; scratch[x * 3 + 1] = src[x * 4 + 1]; scratch[x * 3 + 2] = src[x * 4 + 2]; }
        if (write(context, scratch, row)) return -1;
    }
    return 0;
}

static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
int at_bmp_read_header(const uint8_t *h, size_t n, uint32_t *width, uint32_t *height)
{
    if (!h || n < 54 || h[0] != 'B' || h[1] != 'M' || get32(h + 10) != 54 || get32(h + 14) != 40) return -1;
    uint32_t w = get32(h + 18), hh = get32(h + 22);
    if (!w || !hh || w > AT_SHOT_SCREEN_MAX || hh > AT_SHOT_SCREEN_MAX || (h[26] | h[27] << 8) != 1 || (h[28] | h[29] << 8) != 24 ||
        get32(h + 30) != 0) return -1;
    if (width) *width = w;
    if (height) *height = hh;
    return 0;
}
void at_screen_cmp_begin(struct at_screen_cmp *c, uint32_t width, uint32_t height)
{
    memset(c, 0, sizeof(*c));
    c->width = width; c->height = height;
    c->band = height / 4 < AT_SCREEN_BAND_ROWS ? height / 4 : AT_SCREEN_BAND_ROWS;
}
void at_screen_cmp_row(struct at_screen_cmp *c, uint32_t file_row, const uint8_t *a, const uint8_t *b)
{
    if (!c->width || file_row >= c->height) return;
    uint32_t same = 0;
    for (uint32_t x = 0; x < c->width; x++) same += !memcmp(a + x * 3, b + x * 3, 3);
    c->rows++;
    if ((uint64_t)same * 1000u < (uint64_t)c->width * AT_SCREEN_ROW_PERMILLE) return;
    c->rows_same++;
    uint32_t top_row = c->height - 1 - file_row;   /* bottom-up file */
    if (top_row < c->band) c->top_same++;
    if (file_row < c->band) c->bottom_same++;
}
int at_screen_cmp_verdict(const struct at_screen_cmp *c)
{
    if (!c->width || c->rows != c->height) return -1;
    if ((uint64_t)c->rows_same * 1000u < (uint64_t)c->height * AT_SCREEN_SAME_PERMILLE) return -1;
    if ((uint64_t)c->top_same * 1000u < (uint64_t)c->band * AT_SCREEN_BAND_PERMILLE) return -1;
    if ((uint64_t)c->bottom_same * 1000u < (uint64_t)c->band * AT_SCREEN_BAND_PERMILLE) return -1;
    return 0;
}
size_t at_report_shot(char *out, size_t cap, const char *check, const char *file)
{
    if (!check || !file || !name_valid(check, AT_SHOT_NAME_MAX) || !name_valid(file, AT_SHOT_FILE_MAX)) return 0;
    return fit(out, cap, snprintf(out, cap, "SHOT %s %s\n", check, file));
}
size_t at_report_shot_lines(char *out, size_t cap, const char *text, size_t length, unsigned *count)
{
    size_t w = 0, at = 0;
    unsigned lines = 0;
    while (at < length) {
        size_t start = at;
        while (at < length && text[at] != '\n') at++;
        size_t n = at - start; if (at < length) at++;
        if (n < 8 || n >= AT_SHOT_LINE_MAX || strncmp(text + start, "SHOT ", 5)) continue;
        char line[AT_SHOT_LINE_MAX], check[AT_SHOT_NAME_MAX], file[AT_SHOT_FILE_MAX], extra;
        memcpy(line, text + start, n); line[n] = 0;
        if (sscanf(line + 5, "%71s %79s%c", check, file, &extra) != 2) continue;
        char one[AT_SHOT_LINE_MAX];
        size_t k = at_report_shot(one, sizeof(one), check, file);
        if (!k) continue;                       /* not a valid SHOT line: dropped */
        if (k >= cap - w) break;                /* no room for it: the rest is dropped */
        memcpy(out + w, one, k + 1); w += k; lines++;
    }
    if (count) *count = lines;
    return w;
}
