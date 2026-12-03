/* Native server streams: platform handles never escape this instance.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_io.h"
#include <stdarg.h>
#include <string.h>
struct xddx_file { void *handle; unsigned long owner; unsigned slot; };
static struct xddx_file *file_at(int fd)
{
    return xddx_current && fd >= 4 && fd < 12 ? xddx_current->files[fd - 4] : NULL;
}
int xddx_file_open(const char *path, int flags, ...)
{
    struct xddx *p = xddx_current;
    if (!p || !p->sv || !path || !*path || flags || !p->sv->file_open ||
        !p->sv->file_read || !p->sv->file_close) return -1;
    unsigned slot;
    for (slot = 0; slot < 8 && p->files[slot]; slot++) {}
    if (slot == 8) return -1;
    struct xddx_file *f = xcalloc(1, sizeof(*f));
    if (!f) return -1;
    if (p->sv->file_open(p->sv->ctx, path, &f->handle) < 0) { xfree(f); return -1; }
    f->owner = p->alloc_owner; f->slot = slot; p->files[slot] = f;
    return (int)slot + 4;
}
long xddx_file_read(int fd, void *buffer, size_t bytes)
{
    struct xddx_file *f = file_at(fd);
    if (!f || (bytes && !buffer) || bytes > 0x1000000u) return -1;
    if (!bytes) return 0;
    long got = xddx_current->sv->file_read(xddx_current->sv->ctx, f->handle, buffer, bytes);
    return got < 0 || (size_t)got > bytes ? -1 : got;
}
int xddx_file_close(int fd)
{
    struct xddx_file *f = file_at(fd);
    if (!f) return -1;
    xddx_current->files[fd - 4] = NULL;
    int result = xddx_current->sv->file_close(xddx_current->sv->ctx, f->handle);
    xfree(f);
    return result < 0 ? -1 : 0;
}
static int stream_fd(struct xddx_file *stream)
{
    if (xddx_current && stream)
        for (unsigned i = 0; i < 8; i++) if (xddx_current->files[i] == stream) return (int)i + 4;
    return -1;
}
struct xddx_file *xddx_fopen(const char *path, const char *mode)
{
    if (!mode || (strcmp(mode, "r") && strcmp(mode, "rb"))) return NULL;
    return file_at(xddx_file_open(path, 0));
}
size_t xddx_fread(void *buffer, size_t size, size_t count, struct xddx_file *stream)
{
    int fd = stream_fd(stream);
    if (fd < 0 || !size || !count || count > 0x1000000u / size || !buffer) return 0;
    size_t total = size * count, done = 0;
    while (done < total) {
        long got = xddx_file_read(fd, (unsigned char *)buffer + done, total - done);
        if (got <= 0) break;
        done += (size_t)got;
    }
    return done / size;
}
char *xddx_fgets(char *buffer, int size, struct xddx_file *stream)
{
    int fd = stream_fd(stream), n = 0;
    if (fd < 0 || !buffer || size <= 0) return NULL;
    if (size == 1) { buffer[0] = 0; return buffer; }
    while (n < size - 1) {
        long got = xddx_file_read(fd, buffer + n, 1);
        if (got < 0) return NULL;
        if (!got) break;
        if (buffer[n++] == '\n') break;
    }
    buffer[n] = 0;
    return n ? buffer : NULL;
}
int xddx_fclose(struct xddx_file *stream) { return xddx_file_close(stream_fd(stream)); }
void xddx_io_release(unsigned long owner)
{
    if (xddx_current)
        for (unsigned i = 0; i < 8; i++) {
            struct xddx_file *f = xddx_current->files[i];
            if (f && (owner == ~0ul || f->owner == owner)) xddx_file_close((int)i + 4);
        }
}
static int space(unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static unsigned digit(unsigned char c)
{ return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 255; }
unsigned long xddx_strtoul(const char *text, char **end, int base)
{
    const char *start = text; unsigned long value = 0; int negative = 0, overflow = 0;
    if (end) *end = (char *)start;
    if (!text || (base && (base < 2 || base > 36))) return 0;
    while (space((unsigned char)*text)) text++;
    if (*text == '-' || *text == '+') negative = *text++ == '-';
    if ((base == 0 || base == 16) && text[0] == '0' && (text[1] == 'x' || text[1] == 'X') && digit(text[2]) < 16) {
        base = 16; text += 2;
    }
    if (!base) base = *text == '0' ? 8 : 10;
    const char *first = text;
    while (digit((unsigned char)*text) < (unsigned)base) {
        unsigned n = digit((unsigned char)*text++);
        if (value > (~0ul - n) / (unsigned)base) overflow = 1;
        else value = value * (unsigned)base + n;
    }
    if (text == first) return 0;
    if (end) *end = (char *)text;
    return overflow ? ~0ul : negative ? 0ul - value : value;
}
/* Exact Radeon consumers use only %d and %u with literal separators.
 * Refuse unsupported formats and numeric overflow instead of writing UB. */
int xddx_scan_integers(const char *input, const char *format, ...)
{
    if (!input || !format) return -1;
    int count = 0, input_failure = 0; va_list args; va_start(args, format);
    while (*format) {
        if (space((unsigned char)*format)) {
            while (space((unsigned char)*format)) format++;
            while (space((unsigned char)*input)) input++;
        } else if (*format != '%') {
            if (*format++ != *input) { input_failure = !*input; break; } input++;
        }
        else {
            format++;
            if (*format == '%') { format++; if (*input != '%') { input_failure = !*input; break; } input++; continue; }
            int signed_value = *format == 'd';
            if (!signed_value && *format != 'u') break;
            format++;
            while (space((unsigned char)*input)) input++;
            if (!*input) { input_failure = 1; break; }
            int negative = 0;
            if (*input == '+' || *input == '-') negative = *input++ == '-';
            if (*input < '0' || *input > '9') break;
            unsigned value = 0, limit = signed_value ? (negative ? 0x80000000u : 0x7fffffffu) : ~0u;
            int overflow = 0;
            do { unsigned n = (unsigned)(*input++ - '0');
                if (value > (limit - n) / 10) overflow = 1; else value = value * 10 + n;
            } while (*input >= '0' && *input <= '9');
            if (overflow) break;
            if (signed_value) *va_arg(args, int *) = negative ? (int)(0u - value) : (int)value;
            else *va_arg(args, unsigned *) = negative ? 0u - value : value;
            count++;
        }
    }
    va_end(args); return count ? count : input_failure ? -1 : 0;
}
