/* The text format of <config>/pointprint.bind (continuation 18), shared by the native queue (print.c) and the Win32
 * spooler layer (sdk/win32/gdi32/printing.c), which read and rewrite the file with their own I/O. Pure functions over
 * a buffer: no allocation, no I/O. One line per bound printer:
 *   "<slot> <64 hex digits of the package manifest digest> <model>\t<printer name>\n"
 * The digest names the installed generation (the SYSTEM broker's store), the name keeps a line from following a slot
 * to another printer. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINT_BINDING_H
#define CIUKI_PRINT_BINDING_H
#include <stddef.h>
#include <stdint.h>

#define CP_BIND_FILE "pointprint.bind"
#define CP_BIND_BYTES 8192u
#define CP_BIND_LINE 512u
#ifndef CP_PRINTERS
#error "include print.h first"
#endif
struct cp_binding { uint8_t digest[32]; char model[128]; };
struct cp_bind_line { unsigned slot; uint8_t digest[32]; char model[128], name[64]; };
static inline int cp_bind_hex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static inline size_t cp_bind_len(const char *s, size_t max) { size_t n = 0; while (n < max && s[n]) n++; return n; }
/* A printable, non-empty text shorter than max (spaces allowed when `spaces`). */
static inline int cp_bind_text_ok(const char *s, size_t max, int spaces)
{
    if (!s) return 0;
    size_t n = cp_bind_len(s, max);
    if (!n || n >= max) return 0;
    for (size_t i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; if (c < 32 || c == 127 || (c == ' ' && !spaces)) return 0; }
    return 1;
}
/* One line without its newline (modified in place): 0 parsed, -1 malformed. */
static inline int cp_bind_parse(char *line, struct cp_bind_line *out)
{
    unsigned long slot = 0; char *p = line;
    if (*p < '0' || *p > '9') return -1;
    while (*p >= '0' && *p <= '9') { slot = slot * 10 + (unsigned long)(*p - '0'); if (slot >= CP_PRINTERS) return -1; p++; }
    if (*p != ' ') return -1;
    char *hex = p + 1;
    for (unsigned i = 0; i < 64; i++) if (cp_bind_hex((unsigned char)hex[i]) < 0) return -1;
    if (hex[64] != ' ') return -1;
    for (unsigned i = 0; i < 32; i++) out->digest[i] = (uint8_t)(cp_bind_hex((unsigned char)hex[2 * i]) << 4 | cp_bind_hex((unsigned char)hex[2 * i + 1]));
    char *model = hex + 65, *tab = model; while (*tab && *tab != '\t') tab++;
    if (*tab != '\t') return -1;
    *tab = 0;
    if (!cp_bind_text_ok(model, sizeof(out->model), 1) || !cp_bind_text_ok(tab + 1, sizeof(out->name), 1)) return -1;
    out->slot = (unsigned)slot;
    for (size_t i = 0; i <= cp_bind_len(model, sizeof(out->model)); i++) out->model[i] = model[i];
    for (size_t i = 0; i <= cp_bind_len(tab + 1, sizeof(out->name)); i++) out->name[i] = tab[1 + i];
    return 0;
}
/* The binding of (slot, name) in `text` (n bytes, any content): 0 found (*out), 1 none, -1 the file is damaged (a line that
 * does not parse: the binding is unknown). The last matching line wins. */
static inline int cp_bind_lookup(const char *text, size_t n, unsigned slot, const char *name, struct cp_binding *out)
{
    int found = 0;
    for (size_t at = 0; at < n;) {
        size_t end = at; while (end < n && text[end] != '\n') end++;
        if (end - at >= CP_BIND_LINE) return -1;
        char line[CP_BIND_LINE]; for (size_t i = 0; i < end - at; i++) line[i] = text[at + i];
        line[end - at] = 0;
        struct cp_bind_line b;
        if (cp_bind_parse(line, &b)) return -1;
        if (b.slot == slot) {
            size_t k = 0; while (name[k] && name[k] == b.name[k]) k++;
            if (!name[k] && !b.name[k]) { for (unsigned i = 0; i < 32; i++) out->digest[i] = b.digest[i]; for (size_t i = 0; i < sizeof(out->model); i++) out->model[i] = b.model[i]; found = 1; }
        }
        at = end + 1;
    }
    return found ? 0 : 1;
}
static inline size_t cp_bind_format(char *out, size_t cap, const struct cp_bind_line *b)
{
    static const char digits[] = "0123456789abcdef";
    size_t at = 0; unsigned slot = b->slot, div = 1;
    if (slot >= CP_PRINTERS || at + 4 >= cap) return 0;
    while (slot / div >= 10) div *= 10;
    while (div) { out[at++] = (char)('0' + slot / div % 10); div /= 10; }
    out[at++] = ' ';
    if (at + 66 >= cap) return 0;
    for (unsigned i = 0; i < 32; i++) { out[at++] = digits[b->digest[i] >> 4]; out[at++] = digits[b->digest[i] & 15]; }
    out[at++] = ' ';
    size_t m = cp_bind_len(b->model, sizeof(b->model)), nn = cp_bind_len(b->name, sizeof(b->name));
    if (at + m + 1 + nn + 2 > cap) return 0;
    for (size_t i = 0; i < m; i++) out[at++] = b->model[i];
    out[at++] = '\t';
    for (size_t i = 0; i < nn; i++) out[at++] = b->name[i];
    out[at++] = '\n';
    return at;
}
/* `text` without the lines of `drop_slot` (CP_PRINTERS: none) and without malformed lines, then `add` when given, into out
 * (cap bytes): the number of bytes written, or 0 with *overflow set when out is too small. */
static inline size_t cp_bind_filter(const char *text, size_t n, unsigned drop_slot, const struct cp_bind_line *add, char *out, size_t cap, int *overflow)
{
    size_t o = 0; *overflow = 0;
    for (size_t at = 0; at < n;) {
        size_t end = at; while (end < n && text[end] != '\n') end++;
        char line[CP_BIND_LINE]; struct cp_bind_line b;
        if (end - at < CP_BIND_LINE) {
            for (size_t i = 0; i < end - at; i++) line[i] = text[at + i];
            line[end - at] = 0;
            if (!cp_bind_parse(line, &b) && b.slot != drop_slot && (!add || b.slot != add->slot)) {
                size_t k = cp_bind_format(out + o, cap - o, &b);
                if (!k) { *overflow = 1; return 0; }
                o += k;
            }
        }
        at = end + 1;
    }
    if (add) { size_t k = cp_bind_format(out + o, cap - o, add); if (!k) { *overflow = 1; return 0; } o += k; }
    return o;
}
#endif
