/* fx-pointprint c30: the cached answer "is this installed driver a PostScript driver?" (GETTECHNOLOGY, Windows 3.1 DDK
 * printesc), kept per user in <queue>/pointprint.tech so that a document for a printer bound to a non-PostScript driver does
 * not start the Win16 host once per document only to learn "not PostScript" (c29 decision 2, accepted in c30).
 *
 * Windows keeps data it learned from a printer driver until the driver changes: the spooler's driver-information cache and
 * the per-printer "PrinterDriverData" are rebuilt when a new driver is installed (AddPrinterDriver replaces the driver files
 * and the printer's driver data). Here the key is the installed generation itself: the 32-byte manifest digest of the sealed
 * driver package (pointprint_store) plus the model (device) name Enable receives. Any change of the driver files makes a new
 * generation with a new digest, and rebinding the printer to another driver changes the binding's digest, so a stale answer
 * can never be looked up for a changed driver (the invalidation is by construction, no timestamp).
 *
 * The cache only ever saves a host start: an "other" answer skips the application-side PostScript render (the EMF is queued
 * and the spooler plays it through the driver, the accepted fallback of c30 decision 1); a "PostScript" answer still starts
 * the render, which asks the driver again. A forged or damaged file therefore cannot change any output.
 *
 * Pure functions over a buffer, shared by print.c and sdk/win32/gdi32/printing.c (no allocation, no I/O). One line per entry:
 *   "<64 hex digits of the generation digest> <P|O> <model>\n"
 * A line that does not parse is ignored (the file is a cache, not an authority) and dropped by the next rewrite.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINT_DRVTECH_H
#define CIUKI_PRINT_DRVTECH_H
#include <stddef.h>
#include <stdint.h>

#define CP_TECH_FILE "pointprint.tech"
#define CP_TECH_ENTRIES 64u        /* the newest 64 (generation, model) answers; older ones are dropped first */
#define CP_TECH_LINE 200u          /* 64 + 1 + 1 + 1 + 127 + 1 + NUL */
#define CP_TECH_BYTES (CP_TECH_ENTRIES * CP_TECH_LINE)

static inline int cp_tech_hex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
/* A model name as the binding keeps it: printable, 1..127 bytes, no newline. */
static inline int cp_tech_model_ok(const char *m)
{
    size_t n = 0;
    if (!m) return 0;
    for (; m[n]; n++) if (n >= 127 || (unsigned char)m[n] < 32 || (unsigned char)m[n] == 127) return 0;
    return n > 0;
}
/* Line [at, end) of text: 0 parsed (*digest, *answer 'P'/'O', model at text+*model_at, *model_len), -1 malformed. */
static inline int cp_tech_parse(const char *text, size_t at, size_t end, uint8_t digest[32], char *answer, size_t *model_at, size_t *model_len)
{
    if (end - at < 68 || end - at >= CP_TECH_LINE) return -1;
    for (unsigned i = 0; i < 32; i++) {
        int h = cp_tech_hex((unsigned char)text[at + 2 * i]), l = cp_tech_hex((unsigned char)text[at + 2 * i + 1]);
        if (h < 0 || l < 0) return -1;
        digest[i] = (uint8_t)(h << 4 | l);
    }
    if (text[at + 64] != ' ' || (text[at + 65] != 'P' && text[at + 65] != 'O') || text[at + 66] != ' ') return -1;
    for (size_t k = at + 67; k < end; k++) if ((unsigned char)text[k] < 32 || (unsigned char)text[k] == 127) return -1;
    *answer = text[at + 65]; *model_at = at + 67; *model_len = end - at - 67;
    return *model_len ? 0 : -1;
}
static inline int cp_tech_same(const char *text, size_t at, size_t len, const char *model)
{
    size_t k = 0;
    for (; k < len; k++) if (text[at + k] != model[k]) return 0;
    return model[k] == 0;
}
static inline int cp_tech_digest_eq(const uint8_t a[32], const uint8_t b[32])
{
    unsigned d = 0;
    for (unsigned i = 0; i < 32; i++) d |= (unsigned)(a[i] ^ b[i]);
    return d == 0;
}
/* The cached answer for (digest, model) in text (n bytes, any content): 1 PostScript, 0 not PostScript, -1 unknown.
 * The last matching line wins. */
static inline int cp_tech_lookup(const char *text, size_t n, const uint8_t digest[32], const char *model)
{
    int r = -1;
    if (!text || !digest || !cp_tech_model_ok(model)) return -1;
    for (size_t at = 0; at < n;) {
        size_t end = at; while (end < n && text[end] != '\n') end++;
        uint8_t d[32]; char answer; size_t m, len;
        if (end < n && !cp_tech_parse(text, at, end, d, &answer, &m, &len) && cp_tech_digest_eq(d, digest) && cp_tech_same(text, m, len, model))
            r = answer == 'P';
        at = end + 1;
    }
    return r;
}
/* The rewritten file: every well-formed line of text except those for (digest, model), the oldest dropped first so that at
 * most CP_TECH_ENTRIES remain with the new answer last. out holds CP_TECH_BYTES. Returns the length, or 0 when the arguments
 * are invalid. */
static inline size_t cp_tech_update(const char *text, size_t n, const uint8_t digest[32], const char *model, int postscript, char *out)
{
    if (!digest || !cp_tech_model_ok(model) || !out) return 0;
    unsigned keep = 0;
    for (int pass = 0; pass < 2; pass++) {
        unsigned seen = 0; size_t o = 0;
        for (size_t at = 0; text && at < n;) {
            size_t end = at; while (end < n && text[end] != '\n') end++;
            uint8_t d[32]; char answer; size_t m, len;
            if (end < n && !cp_tech_parse(text, at, end, d, &answer, &m, &len) && !(cp_tech_digest_eq(d, digest) && cp_tech_same(text, m, len, model))) {
                if (pass == 0) keep++;
                else if (seen++ + CP_TECH_ENTRIES >= keep + 1) {      /* keep the newest CP_TECH_ENTRIES - 1 old lines */
                    for (size_t k = at; k <= end; k++) out[o++] = text[k];
                }
            }
            at = end + 1;
        }
        if (pass == 1) {
            static const char digits[] = "0123456789abcdef";
            for (unsigned i = 0; i < 32; i++) { out[o++] = digits[digest[i] >> 4]; out[o++] = digits[digest[i] & 15]; }
            out[o++] = ' '; out[o++] = postscript ? 'P' : 'O'; out[o++] = ' ';
            for (size_t k = 0; model[k]; k++) out[o++] = model[k];
            out[o++] = '\n';
            return o;
        }
    }
    return 0;
}
#endif
