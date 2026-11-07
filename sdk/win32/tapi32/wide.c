/* tapi32.dll Unicode entry points: the ANSI result is rebuilt with UTF-16
 * strings (STRINGFORMAT_UNICODE), as TAPI 2.x W functions return them.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <stddef.h>

void tapi_fill_secret(void *p, DWORD n) { volatile uint8_t *b = p; while (n--) *b++ = 0; }

struct saved { DWORD field; uint8_t *data; DWORD size; };
static int save_strings(void *base, const DWORD *fields, unsigned count, DWORD entry, struct saved *out, unsigned *n)
{
    uint8_t *b = base;
    for (unsigned i = 0; i < count; i++) {
        DWORD *size = (DWORD *)(b + entry + fields[i]), *offset = size + 1;
        out[*n].field = entry + fields[i]; out[*n].data = 0; out[*n].size = 0;
        if (*size && *offset) {
            out[*n].data = tapi_alloc(*size);
            if (!out[*n].data) return 0;
            w32_copy(out[*n].data, b + *offset, *size); out[*n].size = *size;
        }
        (*n)++;
    }
    return 1;
}
static void restore_wide(void *base, struct saved *s, unsigned n)
{
    uint8_t *b = base;
    for (unsigned i = 0; i < n; i++) {
        DWORD *size = (DWORD *)(b + s[i].field), *offset = size + 1;
        *size = *offset = 0;
        if (!s[i].data) continue;
        WCHAR *w = tapi_alloc(s[i].size * 2 + 2);
        if (w) {
            int k = MultiByteToWideChar(1252, 0, (const char *)s[i].data, (int)s[i].size, w, (int)s[i].size);
            if (k > 0) tapi_var_add(base, size, offset, w, (DWORD)k * 2);
            tapi_free(w);
        }
        tapi_free(s[i].data);
    }
}
LONG tapi_widen(void *base, DWORD fixed, const DWORD *fields, unsigned count)
{
    DWORD *d = base;
    if (d[2] < d[1]) { d[1] *= 2; return 0; }   /* did not fit: report an upper bound */
    struct saved s[16]; unsigned n = 0;
    if (count > 16 || !save_strings(base, fields, count, 0, s, &n)) { for (unsigned i = 0; i < n; i++) tapi_free(s[i].data); return LINEERR_NOMEM; }
    /* strings are the only variable data of these structures */
    d[1] = d[2] = fixed;
    restore_wide(base, s, n);
    return 0;
}
LONG tapi_widen_entries(void *base, DWORD off1, DWORD n1, DWORD size1, const DWORD *f1, unsigned k1,
                        DWORD off2, DWORD n2, DWORD size2, const DWORD *f2, unsigned k2)
{
    DWORD *d = base;
    if (d[2] < d[1]) { d[1] *= 2; return 0; }
    unsigned total = n1 * k1 + n2 * k2, n = 0;
    struct saved *s = tapi_alloc(sizeof(*s) * (total ? total : 1));
    if (!s) return LINEERR_NOMEM;
    int ok = 1;
    for (DWORD i = 0; ok && i < n1; i++) ok = save_strings(base, f1, k1, off1 + i * size1, s, &n);
    for (DWORD i = 0; ok && i < n2; i++) ok = save_strings(base, f2, k2, off2 + i * size2, s, &n);
    if (!ok) { for (unsigned i = 0; i < n; i++) tapi_free(s[i].data); tapi_free(s); return LINEERR_NOMEM; }
    DWORD end = 0;
    if (n1 && off1 + n1 * size1 > end) end = off1 + n1 * size1;
    if (n2 && off2 + n2 * size2 > end) end = off2 + n2 * size2;
    if (end) { d[1] = d[2] = end; }
    restore_wide(base, s, n);
    tapi_free(s);
    return 0;
}

LONG W32API lineGetDevCapsA(HLINEAPP, DWORD, DWORD, DWORD, LINEDEVCAPS *);
LONG W32API lineGetDevCapsW(HLINEAPP h, DWORD device, DWORD version, DWORD ext, LINEDEVCAPS *caps)
{
    LONG e = lineGetDevCapsA(h, device, version, ext, caps);
    if (e) return e;
    /* the DevSpecific key stays ANSI, as Unimodem returns it */
    uint8_t *spec = 0; DWORD spec_size = caps->dwDevSpecificSize;
    if (spec_size && caps->dwDevSpecificOffset && (spec = tapi_alloc(spec_size))) w32_copy(spec, (uint8_t *)caps + caps->dwDevSpecificOffset, spec_size);
    DWORD fields[3] = {offsetof(LINEDEVCAPS, dwProviderInfoSize), offsetof(LINEDEVCAPS, dwLineNameSize), offsetof(LINEDEVCAPS, dwDeviceClassesSize)};
    DWORD fixed = version >= 0x00020000u ? sizeof(*caps) : offsetof(LINEDEVCAPS, dwSettableDevStatus);
    int fit = caps->dwUsedSize >= caps->dwNeededSize;
    e = tapi_widen(caps, fixed, fields, version >= 0x00020000u ? 3 : 2);
    if (fit && spec) tapi_var_add(caps, &caps->dwDevSpecificSize, &caps->dwDevSpecificOffset, spec, spec_size);
    else if (spec_size) caps->dwNeededSize += spec_size;
    tapi_free(spec);
    caps->dwStringFormat = STRINGFORMAT_UNICODE;
    return e;
}
LONG W32API lineGetCallInfoA(HCALL, LINECALLINFO *);
LONG W32API lineGetCallInfoW(HCALL h, LINECALLINFO *info)
{
    LONG e = lineGetCallInfoA(h, info);
    if (e) return e;
    static const DWORD f[] = {offsetof(LINECALLINFO, dwCalledIDSize), offsetof(LINECALLINFO, dwAppNameSize),
        offsetof(LINECALLINFO, dwCalledPartySize), offsetof(LINECALLINFO, dwCommentSize)};
    struct tapi_call *c;
    EnterCriticalSection(&tapi_lock);
    c = tapi_call_get(h);
    DWORD version = c && c->line ? c->line->version : TAPI_LOW_VERSION;
    LeaveCriticalSection(&tapi_lock);
    return tapi_widen(info, version >= 0x00020000u ? sizeof(*info) : offsetof(LINECALLINFO, dwCallTreatment), f, 4);
}
