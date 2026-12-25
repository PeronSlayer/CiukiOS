/* SPDX-License-Identifier: MIT -- private output boundaries, never identity. */
#ifndef CIUKI_DEVICE_TEXT_H
#define CIUKI_DEVICE_TEXT_H
#include <stddef.h>
/* All callers supply the identity field's bound; no unbounded reads. */
static inline void device_text_display(char *out, size_t cap, const char *in, size_t bound)
{
    size_t n = 0;
    if (!cap) return;
    while (n + 1 < cap && n < bound && in[n]) {
        unsigned char c = (unsigned char)in[n];
        out[n++] = c >= 32 && c < 127 ? (char)c : '?';
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
/* Fixed-width printable fields (Win32 INQUIRY fallback): blank padded. */
static inline void device_text_field(char *out, size_t width, const char *in, size_t bound)
{
    size_t i = 0;
    for (; i < width && i < bound && in[i]; i++) {
        unsigned char c = (unsigned char)in[i];
        out[i] = c >= 32 && c < 127 ? (char)c : ' ';
    }
    for (; i < width; i++) out[i] = ' ';
    out[width] = 0;
}
static inline void device_text_report(char *out, size_t cap, const char *in, size_t bound)
{
    device_text_display(out, cap, in, bound);
    for (size_t i = 0; cap && out[i]; i++)
        if (out[i] == '"' || out[i] == '\\') out[i] = '?';
}
static inline void device_text_token(char *out, size_t cap, const char *in, size_t bound)
{
    size_t n = 0;
    if (!cap) return;
    while (n + 1 < cap && n < bound && in[n]) {
        unsigned char c = (unsigned char)in[n];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == ':' || c == '.' ||
            c == ',' || c == '/' || c == '+' || c == '\\' || c == '-';
        out[n++] = ok ? (char)c : '_';
    }
    if (!n && cap > 1) out[n++] = '-';
    out[n] = 0;
}
#endif
