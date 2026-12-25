/* Private module lookup observation; no public ABI or export.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_MODULE_TRACE_H
#define W32_MODULE_TRACE_H
#include <w32/shims.h>
#ifdef W32_HOST_MODEL
extern const struct ciuki_w32_compat *w32_shim_current(void) __attribute__((weak));
extern void w32_diag(const char *, const char *, const char *) __attribute__((weak));
#endif
/* NAME is a private converted copy, bounded by BYTES (including its NUL).
 * Missing/invalid names have distinct flags; paths never enter the record.
 * Bits: 1 NULL, 2 invalid conversion, 4 shortened, 8 escaped. */
static inline void w32_module_trace(unsigned api, const char *name, unsigned bytes, ULONG input,
                                    void *handle, ULONG status, unsigned flags) {
#ifdef W32_HOST_MODEL
    if (!w32_shim_current || !w32_diag) return;
#endif
    const struct ciuki_w32_compat *compat = w32_shim_current();
    if (!compat || !(compat->mask & W32_SHIM_BIT(W32_SH_SECDRV))) return;
    struct w32_teb *teb = NtCurrentTeb();
    ULONG saved = teb->LastErrorValue;
    unsigned begin = 0, end = 0;
    if (name) for (; end < bytes && name[end]; end++)
        if (name[end] == '/' || name[end] == '\\') begin = end + 1;
    if (name && end == bytes) flags |= 4;
    const char *base = name ? name + begin : "-";
    unsigned length = name ? end - begin : 1;
    if (!length) { base = "-"; length = 1; }
    char token[64]; unsigned n = 0;
    for (; n < length && n + 1 < sizeof(token); n++) {
        unsigned c = (uint8_t)base[n];
        int valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '~';
        token[n] = valid ? (char)c : '_';
        if (!valid) flags |= 8;
    }
    if (n < length) flags |= 4;
    token[n] = 0;
    ULONG values[] = {input, (ULONG)(uintptr_t)handle, status, saved, flags};
    char detail[48]; unsigned at = 0;
    detail[at++] = api == 1 ? 'a' : 'l';
    for (unsigned i = 0; i < 5; i++) {
        detail[at++] = ':';
        for (int shift = 28; shift >= 0; shift -= 4)
            detail[at++] = "0123456789abcdef"[(values[i] >> shift) & 15];
    }
    detail[at] = 0;
    w32_diag("module-handle", token, detail);
    teb->LastErrorValue = saved;
}
/* Only private loader-owned strings enter this helper. Export names are not
 * paths: preserve case and punctuation used by the demand grammar, bounded
 * to the trace's existing module/symbol fields. No application memory reads. */
static inline void w32_proc_trace(const char *module, const char *symbol, ULONG ordinal,
                                  void *base, void *address, ULONG status, ULONG caller,
                                  unsigned flags) {
#ifdef W32_HOST_MODEL
    if (!w32_shim_current || !w32_diag) return;
#endif
    const struct ciuki_w32_compat *compat = w32_shim_current();
    if (!compat || !(compat->mask & W32_SHIM_BIT(W32_SH_SECDRV))) return;
    struct w32_teb *teb = NtCurrentTeb();
    ULONG saved = teb->LastErrorValue;
    char number[12];
    if (!symbol) {
        char reverse[10]; unsigned digits = 0; ULONG value = ordinal;
        do { reverse[digits++] = (char)('0' + value % 10); value /= 10; } while (value);
        number[0] = '#';
        for (unsigned i = 0; i < digits; i++) number[i + 1] = reverse[digits - i - 1];
        number[digits + 1] = 0;
        symbol = number;
        flags |= 1;
    }
    char token[112]; unsigned at = 0;
    const char *part[] = {module ? module : "unknown", symbol};
    for (unsigned i = 0; i < 2; i++) {
        unsigned n = 0, cap = i ? 63 : 47;
        for (; n < cap && part[i][n]; n++) {
            unsigned c = (uint8_t)part[i][n];
            int valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' ||
                        c == '~' || c == '@' || c == '?' || c == '$' || c == ':' || c == '#';
            token[at++] = valid ? (char)c : '_';
            if (!valid) flags |= 8;
        }
        if (part[i][n]) flags |= 4;
        if (!n) token[at++] = '-';
        if (!i) token[at++] = '!';
    }
    token[at] = 0;
    ULONG values[] = {(ULONG)(uintptr_t)base, (ULONG)(uintptr_t)address, status,
                      saved, ordinal, flags, caller};
    char detail[63]; at = 0;
    for (unsigned i = 0; i < 7; i++) {
        if (i) detail[at++] = ':';
        for (int shift = 28; shift >= 0; shift -= 4)
            detail[at++] = "0123456789abcdef"[(values[i] >> shift) & 15];
    }
    detail[at] = 0;
    w32_diag("proc-address", token, detail);
    teb->LastErrorValue = saved;
}
#endif
