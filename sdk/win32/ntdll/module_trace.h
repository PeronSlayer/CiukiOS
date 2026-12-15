/* Private module lookup observation; no public ABI or export.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_MODULE_TRACE_H
#define W32_MODULE_TRACE_H
#include <w32/shims.h>
#ifdef W32_HOST_MODEL
extern const struct ciuki_w32_compat *w32_shim_current(void) __attribute__((weak));
extern void w32_diag(const char *, const char *, const char *) __attribute__((weak));
#endif
/* NAME is an already validated API string (or the loader's converted copy).
 * Missing/invalid names have distinct flags; paths never enter the record.
 * Bits: 1 NULL, 2 invalid conversion, 4 shortened, 8 escaped. */
static inline void w32_module_trace(unsigned api, const char *name, ULONG input,
                                    void *handle, ULONG status, unsigned flags) {
#ifdef W32_HOST_MODEL
    if (!w32_shim_current || !w32_diag) return;
#endif
    const struct ciuki_w32_compat *compat = w32_shim_current();
    if (!compat || !(compat->mask & W32_SHIM_BIT(W32_SH_SECDRV))) return;
    struct w32_teb *teb = NtCurrentTeb();
    ULONG saved = teb->LastErrorValue;
    const char *base = name;
    if (name) for (const char *p = name; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    if (!base || !*base) base = "-";
    char token[64]; unsigned n = 0;
    for (; base[n] && n + 1 < sizeof(token); n++) {
        unsigned c = (uint8_t)base[n];
        int valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '~';
        token[n] = valid ? (char)c : '_';
        if (!valid) flags |= 8;
    }
    if (base[n]) flags |= 4;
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
#endif
