/* SPDX-License-Identifier: MIT
 * Quick View model: bounded reading, text normalisation and layout, and the
 * MZ/NE/PE header summary of executables. No drawing here. */
#include "quickview.h"
#include "l10n.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int qv_read_file(const char *path, size_t limit, uint8_t **data, size_t *len, uint64_t *total)
{
    *data = NULL; *len = 0; if (total) *total = 0;
    struct stat st;
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    if (fstat(fileno(f), &st)) { int e = errno; fclose(f); return -e; }
    if (!S_ISREG(st.st_mode)) { int e = S_ISDIR(st.st_mode) ? EISDIR : ENOTSUP; fclose(f); return -e; }
    size_t want = (uint64_t)st.st_size < limit ? (size_t)st.st_size : limit;
    uint8_t *buffer = malloc(want + 1);
    if (!buffer) { fclose(f); return -ENOMEM; }
    size_t n = fread(buffer, 1, want, f);
    int failed = ferror(f);
    fclose(f);
    if (failed) { free(buffer); return -EIO; }
    buffer[n] = 0;
    *data = buffer; *len = n; if (total) *total = (uint64_t)st.st_size;
    return 0;
}

void qv_text_free(struct qv_text *t) { free(t->text); free(t->lines); memset(t, 0, sizeof(*t)); }

int qv_text_set(struct qv_text *t, const uint8_t *data, size_t len, uint64_t file_size)
{
    qv_text_free(t);
    int truncated = file_size > len;
    if (truncated) {                       /* end the preview on a line boundary when it has one */
        size_t cut = len;
        while (cut && data[cut - 1] != '\n') cut--;
        if (cut) len = cut;
    }
    char *out = malloc(len + 1);
    if (!out) return -ENOMEM;
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = data[i];
        if (c == '\r') { if (i + 1 < len && data[i + 1] == '\n') continue; c = '\n'; }
        out[n++] = c ? (char)c : ' ';
    }
    out[n] = 0;
    t->text = out; t->len = n; t->file_size = file_size; t->truncated = truncated;
    int e = qv_text_layout(t, 0);
    if (e) qv_text_free(t);
    return e;
}

static unsigned advance(unsigned col, unsigned char c)
{
    if (c == '\t') return col + (8 - col % 8);
    return (c & 0xc0u) == 0x80u ? col : col + 1;      /* UTF-8 continuation bytes occupy no cell */
}

int qv_text_layout(struct qv_text *t, unsigned wrap)
{
    if (!t->text) return -EINVAL;
    uint32_t *lines = malloc(((size_t)t->len + 2) * sizeof(*lines));
    if (!lines) return -ENOMEM;
    unsigned n = 0, maxcol = 0; size_t p = 0, len = t->len;
    const unsigned char *s = (const unsigned char *)t->text;
    for (;;) {
        size_t e = p;
        while (e < len && s[e] != '\n') e++;
        size_t start = p;
        for (;;) {
            lines[n++] = (uint32_t)start;
            unsigned col = 0; size_t i = start, space = 0;
            while (i < e) {
                unsigned next = advance(col, s[i]);
                if (wrap && next > wrap && i > start) break;
                if (s[i] == ' ' && wrap && col * 2 >= wrap) space = i + 1;
                col = next; i++;
            }
            if (col > maxcol) maxcol = col;
            if (i >= e) break;
            if (space > start) i = space;
            /* a segment never splits a UTF-8 sequence */
            while (i > start + 1 && (s[i] & 0xc0u) == 0x80u) i--;
            start = i;
        }
        if (e >= len) break;
        p = e + 1;
        if (p >= len) break;
    }
    lines[n] = (uint32_t)(len + 1);
    free(t->lines); t->lines = lines; t->count = n; t->wrap = wrap; t->maxcol = maxcol;
    return 0;
}

void qv_text_line(const struct qv_text *t, unsigned i, size_t *start, size_t *end)
{
    if (i >= t->count) { *start = *end = t->len; return; }
    size_t a = t->lines[i], b = i + 1 < t->count ? t->lines[i + 1] : t->len;
    if (b > a && t->text[b - 1] == '\n') b--;
    *start = a; *end = b;
}

/* ---- executables ---- */
static unsigned r16(const uint8_t *p) { return (unsigned)(p[0] | p[1] << 8); }
static uint32_t r32(const uint8_t *p) { return (uint32_t)r16(p) | (uint32_t)r16(p + 2) << 16; }

int qv_exe_parse(const uint8_t dos[64], const uint8_t *nt, size_t nt_len, struct qv_exe *x)
{
    memset(x, 0, sizeof(*x));
    if (dos[0] != 'M' || dos[1] != 'Z') return 0;
    x->valid = 1; x->dos = 1;
    if (!nt || nt_len < 4) return 1;
    if (!memcmp(nt, "PE\0\0", 4) && nt_len >= 24) {
        x->pe = 1; x->dos = 0;
        x->machine = r16(nt + 4); x->sections = r16(nt + 6); x->timestamp = r32(nt + 8);
        unsigned characteristics = r16(nt + 22), optional = r16(nt + 20);
        x->dll = (characteristics & 0x2000u) != 0;
        if (optional >= 70 && nt_len >= 24 + 70) {
            const uint8_t *o = nt + 24; unsigned magic = r16(o);
            x->pe64 = magic == 0x20b;
            x->entry = r32(o + 16);
            x->major_os = r16(o + 40); x->minor_os = r16(o + 42);
            x->major_image = r16(o + 44); x->minor_image = r16(o + 46);
            x->major_sub = r16(o + 48); x->minor_sub = r16(o + 50);
            x->image_size = r32(o + 56);
            x->subsystem = r16(o + 68);
        }
    } else if (nt[0] == 'N' && nt[1] == 'E') x->ne = 1, x->dos = 0;
    else if ((nt[0] == 'L' && (nt[1] == 'E' || nt[1] == 'X'))) x->dos = 0, x->ne = 2;   /* LE/LX: DOS extender or OS/2 */
    return 1;
}

const char *qv_machine_name(unsigned m)
{
    switch (m) {
    case 0x14c: return "Intel 386 (x86)"; case 0x8664: return "x64 (AMD64)"; case 0x1c0: return "ARM"; /* l10n-ignore: CPU names */
    case 0x1c4: return "ARM Thumb-2"; case 0xaa64: return "ARM64"; case 0x200: return "Intel Itanium"; /* l10n-ignore */
    case 0x166: return "MIPS R4000"; case 0x184: return "Alpha"; case 0x1f0: return "PowerPC"; case 0x1a2: return "Hitachi SH3"; /* l10n-ignore */
    default: return _("unknown");
    }
}
const char *qv_subsystem_name(unsigned s)
{
    switch (s) {
    case 1: return _("Native (no subsystem)"); case 2: return _("Windows graphical (GUI)"); case 3: return _("Windows console (CUI)");
    case 5: return _("OS/2 console"); case 7: return _("POSIX console"); case 9: return _("Windows CE graphical");
    case 10: return _("EFI application"); case 11: return _("EFI boot service driver"); case 12: return _("EFI runtime driver");
    default: return _("unknown");
    }
}

static void put(char *out, size_t cap, const char *format, ...) __attribute__((format(printf, 3, 4)));
static void put(char *out, size_t cap, const char *format, ...)
{
    size_t used = strlen(out);
    if (used + 1 >= cap) return;
    va_list ap; va_start(ap, format); vsnprintf(out + used, cap - used, format, ap); va_end(ap);
}

void qv_exe_format(const struct qv_exe *x, const char *name, uint64_t file_size, const char *version, char *out, size_t cap)
{
    if (!cap) return;
    out[0] = 0;
    put(out, cap, _("File:\t%s\nSize:\t%llu bytes\n"), name, (unsigned long long)file_size);
    if (!x->valid) {
        put(out, cap, _("\nThis file does not begin with an MZ header, so it is not a DOS or Windows executable.\n"));
        return;
    }
    if (x->pe) {
        put(out, cap, "%s", x->pe64 ? (x->dll ? _("Type:\tWin64 (PE32+) dynamic-link library\n") : _("Type:\tWin64 (PE32+) program\n"))
                              : (x->dll ? _("Type:\tWin32 (PE) dynamic-link library\n") : _("Type:\tWin32 (PE) program\n")));
        put(out, cap, _("Machine:\t%s (0x%04x)\n"), qv_machine_name(x->machine), x->machine);
        if (x->major_sub || x->minor_sub) put(out, cap, _("Subsystem:\t%s, version %u.%u\n"), qv_subsystem_name(x->subsystem), x->major_sub, x->minor_sub);
        else put(out, cap, _("Subsystem:\t%s\n"), qv_subsystem_name(x->subsystem));
        put(out, cap, _("Image version:\t%u.%u\nRequired OS version:\t%u.%u\nSections:\t%u\nEntry point:\t0x%08x\nImage size:\t%u bytes\n"),
            x->major_image, x->minor_image, x->major_os, x->minor_os, x->sections, (unsigned)x->entry, (unsigned)x->image_size);
    } else if (x->ne == 1) put(out, cap, _("Type:\tWindows 16-bit (NE) program or library\n"));
    else if (x->ne == 2) put(out, cap, _("Type:\tLE/LX executable (DOS extender or OS/2)\n"));
    else put(out, cap, _("Type:\tMS-DOS executable (MZ)\n"));
    if (version && version[0]) put(out, cap, _("\nVersion information:\n%s\n"), version[0] == '\n' ? version + 1 : version);
    else if (x->pe) put(out, cap, _("\nThis file has no readable version resource.\n"));
}

int qv_exe_summary(const char *path, int (*version)(const char *, char *, size_t), char *out, size_t cap)
{
    uint8_t *data; size_t n; uint64_t total;
    int e = qv_read_file(path, QV_EXE_HEAD, &data, &n, &total);
    if (e) return e;
    uint8_t dos[64] = {0}; memcpy(dos, data, n < 64 ? n : 64);
    struct qv_exe x; uint8_t nt[512] = {0}; size_t nt_n = 0;
    if (n >= 64 && data[0] == 'M' && data[1] == 'Z') {
        uint32_t at = r32(data + 60);
        if (at && at < total && at + 4 <= total) {
            if (at < n) { nt_n = n - at < sizeof(nt) ? n - at : sizeof(nt); memcpy(nt, data + at, nt_n); }
            else {                         /* the new header lies past the bytes read: fetch it */
                FILE *f = fopen(path, "rb");
                if (f && !fseek(f, (long)at, SEEK_SET)) nt_n = fread(nt, 1, sizeof(nt), f);
                if (f) fclose(f);
            }
        }
    }
    qv_exe_parse(dos, nt, nt_n, &x);
    free(data);
    char text[640]; text[0] = 0;
    if (x.pe && version && version(path, text, sizeof(text))) text[0] = 0;
    qv_exe_format(&x, acc_basename(path), total, text, out, cap);
    return 0;
}
