/* fx-pointprint c31: the printer data GDI keeps for Windows 9x printer drivers, GDI.281 DrvSetPrinterData and GDI.282
 * DrvGetPrinterData (Windows 95 DDK; Wine 10.0 dlls/gdi.exe16/printdrv.c DrvSetPrinterData16 / DrvGetPrinterData16, read
 * only; ordinals and argument widths from Wine 10.0 gdi.exe16.spec, "str str long ptr long" and "str str ptr ptr long ptr",
 * which every call site of Windows 98 SE's UNIDRV.DLL and PSCRIPT.DRV matches: 20 and 24 bytes).
 *
 * Where Windows 98 keeps the data. Windows 98 SE's own GDI.EXE (BASE4.CAB) names the locations: the key
 * HKLM\System\CurrentControlSet\Control\Print\Printers\<printer>, its values "Default DevMode" (the printer's default
 * DEVMODE, REG_BINARY) and "Printer Driver" (the driver model), and its subkey "PrinterDriverData" (the driver's own named
 * values). SPOOLSS.DLL of the same media has the same three names. Wine names the model value "Printer Model"; Windows 98's
 * GDI.EXE does not contain that string, so "Printer Driver" is answered for both the integer INT_PD_DEFAULT_MODEL (2) and
 * the name. INT_PD_DEFAULT_DEVMODE is 1 (Wine include/wine/wingdi16.h).
 *
 * CiukiOS keeps the default DEVMODE in the spooler's per-printer record (apps/libprint cp_devmode_get) and hands it to
 * the Win16 host; the PrinterDriverData values live in a record file the host reads at its start and writes back when a
 * driver changed them (w16_pd_load / w16_pd_save; apps/libprint passes it). This unit is the store: freestanding, no
 * libc, bounded (W16_PD_*); the embedder owns its memory.
 *
 * Behaviour (as Wine's, which follows the Windows 95 DDK, except where noted):
 *   Get: no printer, profile or lpNeeded -> ERROR_INVALID_PARAMETER (87); another printer than the one this host serves ->
 *        ERROR_INVALID_PRINTER_NAME (1801). Default DevMode: *lpNeeded = its size; with a buffer smaller than that,
 *        ERROR_MORE_DATA (234); no stored DEVMODE -> ERROR_FILE_NOT_FOUND (2) (Wine answers 1801 there; Windows' registry
 *        answer for an absent value is 2, which is what a driver that falls back to its defaults tests for being nonzero).
 *        Printer Driver: *lpNeeded = 32; no buffer -> 0; a buffer under 32 bytes -> ERROR_MORE_DATA; else the model and
 *        REG_SZ. A named value: RegQueryValueEx's rules (size in *lpNeeded, ERROR_MORE_DATA for a short buffer,
 *        ERROR_FILE_NOT_FOUND when absent). Wine's network-printer quirk (writing -1 for an unknown value) is not copied.
 *   Set: the model -> ERROR_INVALID_PARAMETER; Default DevMode -> stored (REG_BINARY); a named value is set, or deleted when
 *        lpPrinterData is NULL. Over the bounds -> ERROR_NOT_ENOUGH_MEMORY (8).
 * SPDX-License-Identifier: MIT */
#include "prndrv.h"

#define PD_ERROR_FILE_NOT_FOUND 2u
#define PD_ERROR_NOT_ENOUGH_MEMORY 8u
#define PD_ERROR_INVALID_DATA 13u
#define PD_ERROR_INVALID_PARAMETER 87u
#define PD_ERROR_MORE_DATA 234u
#define PD_ERROR_INVALID_PRINTER_NAME 1801u
#define PD_REG_SZ 1u
#define PD_REG_BINARY 3u

static unsigned pd_len(const char *s, unsigned cap) { unsigned n = 0; while (n < cap && s[n]) n++; return n; }
static int pd_same(const char *a, const char *b)            /* case-insensitive (the registry's rule for key and value names) */
{
    for (;; a++, b++) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
void w16_pd_init(struct w16_printer_data *d, const char *printer, const char *model)
{
    w16_zero(d, sizeof(*d));
    unsigned n = printer ? pd_len(printer, sizeof(d->printer) - 1) : 0; w16_copy(d->printer, printer ? printer : "", n);
    n = model ? pd_len(model, sizeof(d->model) - 1) : 0; w16_copy(d->model, model ? model : "", n);
}
uint32_t w16_pd_set_devmode(struct w16_printer_data *d, const uint8_t *bytes, uint32_t n)
{
    if (n > W16_PD_DEVMODE_MAX || (n && !bytes)) return PD_ERROR_NOT_ENOUGH_MEMORY;
    if (n) w16_copy(d->devmode, bytes, n);
    d->devmode_bytes = n; return 0;
}
static int pd_find(const struct w16_printer_data *d, const char *name)
{
    for (unsigned k = 0; k < W16_PD_VALUES; k++) if (d->values[k].used && pd_same(d->values[k].name, name)) return (int)k;
    return -1;
}
static void pd_remove(struct w16_printer_data *d, int k)      /* the pool stays packed */
{
    uint32_t at = d->values[k].offset, n = d->values[k].bytes;
    for (uint32_t j = at; j + n < d->pool_used; j++) d->pool[j] = d->pool[j + n];
    d->pool_used -= n;
    for (unsigned j = 0; j < W16_PD_VALUES; j++) if (d->values[j].used && d->values[j].offset > at) d->values[j].offset -= n;
    w16_zero(&d->values[k], sizeof(d->values[k]));
}
/* A named value (PrinterDriverData): data NULL deletes it. 0 or a Win32 error. */
uint32_t w16_pd_put(struct w16_printer_data *d, const char *name, uint32_t type, const uint8_t *data, uint32_t n)
{
    unsigned length = pd_len(name, W16_PD_NAME);
    if (!length || length >= W16_PD_NAME) return PD_ERROR_INVALID_PARAMETER;
    int k = pd_find(d, name);
    if (!data) { if (k < 0) return PD_ERROR_FILE_NOT_FOUND; pd_remove(d, k); d->changed = 1; return 0; }
    uint32_t keep = k >= 0 ? d->values[k].bytes : 0;
    if (n > W16_PD_DATA_MAX || n > W16_PD_POOL - (d->pool_used - keep)) return PD_ERROR_NOT_ENOUGH_MEMORY;
    if (k < 0) { for (unsigned j = 0; j < W16_PD_VALUES && k < 0; j++) if (!d->values[j].used) k = (int)j; }
    else pd_remove(d, k);
    if (k < 0) return PD_ERROR_NOT_ENOUGH_MEMORY;
    w16_copy(d->values[k].name, name, length + 1);
    d->values[k].type = type; d->values[k].offset = d->pool_used; d->values[k].bytes = n; d->values[k].used = 1;
    if (n) w16_copy(d->pool + d->pool_used, data, n);
    d->pool_used += n; d->changed = 1;
    return 0;
}
/* DrvGetPrinterData: profile_id is the integer form (1, 2) when profile is NULL. data NULL asks only for the size. */
uint32_t w16_pd_get(const struct w16_printer_data *d, const char *printer, uint16_t profile_id, const char *profile,
                    uint32_t *type, uint8_t *data, uint32_t capacity, uint32_t *needed)
{
    if (!d || !printer || (!profile && !profile_id) || !needed) return PD_ERROR_INVALID_PARAMETER;
    if (!d->printer[0] || !pd_same(d->printer, printer)) return PD_ERROR_INVALID_PRINTER_NAME;
    if (profile_id == W16_PD_DEFAULT_DEVMODE || (profile && pd_same(profile, "Default DevMode"))) {
        if (!d->devmode_bytes) return PD_ERROR_FILE_NOT_FOUND;
        *needed = d->devmode_bytes;
        if (!data) return 0;
        if (capacity < d->devmode_bytes) return PD_ERROR_MORE_DATA;
        w16_copy(data, d->devmode, d->devmode_bytes);
        if (type) *type = PD_REG_BINARY;
        return 0;
    }
    if (profile_id == W16_PD_DEFAULT_MODEL || (profile && pd_same(profile, "Printer Driver"))) {
        *needed = 32;
        if (!data) return 0;
        if (capacity < 32) return PD_ERROR_MORE_DATA;
        w16_zero(data, 32); w16_copy(data, d->model, pd_len(d->model, 31));
        if (type) *type = PD_REG_SZ;
        return 0;
    }
    if (!profile) return PD_ERROR_INVALID_PARAMETER;                 /* another integer: no such value */
    int k = pd_find(d, profile);
    if (k < 0) return PD_ERROR_FILE_NOT_FOUND;
    *needed = d->values[k].bytes;
    if (type) *type = d->values[k].type;
    if (!data) return 0;
    if (capacity < d->values[k].bytes) return PD_ERROR_MORE_DATA;
    w16_copy(data, d->pool + d->values[k].offset, d->values[k].bytes);
    return 0;
}
/* DrvSetPrinterData. */
uint32_t w16_pd_set(struct w16_printer_data *d, const char *printer, uint16_t profile_id, const char *profile, uint32_t type,
                    const uint8_t *data, uint32_t n)
{
    if (!d || !printer || (!profile && !profile_id) || profile_id == W16_PD_DEFAULT_MODEL ||
        (profile && pd_same(profile, "Printer Driver"))) return PD_ERROR_INVALID_PARAMETER;
    if (!d->printer[0] || !pd_same(d->printer, printer)) return PD_ERROR_INVALID_PRINTER_NAME;
    if (profile_id == W16_PD_DEFAULT_DEVMODE || (profile && pd_same(profile, "Default DevMode"))) {
        if (!data) return PD_ERROR_INVALID_PARAMETER;
        uint32_t e = w16_pd_set_devmode(d, data, n);
        if (!e) d->devmode_changed = 1;
        return e;
    }
    if (!profile) return PD_ERROR_INVALID_PARAMETER;
    return w16_pd_put(d, profile, type, data, n);
}

/* The record file of the named values: "W16PD1\0\0", a 32-bit count, then per value a 16-bit name length (1..63), the
 * name, the 32-bit type and size, the data. Anything else (a short file, a bad length, a duplicate, over the bounds) is
 * refused whole: ERROR_INVALID_DATA, and the store is left empty. */
static uint32_t pd_g32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void pd_p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static const uint8_t pd_magic[8] = {'W', '1', '6', 'P', 'D', '1', 0, 0};
uint32_t w16_pd_load(struct w16_printer_data *d, const uint8_t *bytes, uint32_t n)
{
    for (unsigned k = 0; k < W16_PD_VALUES; k++) w16_zero(&d->values[k], sizeof(d->values[k]));
    d->pool_used = 0;
    uint32_t at = 12, count;
    if (n < 12) goto bad;
    for (unsigned k = 0; k < 8; k++) if (bytes[k] != pd_magic[k]) goto bad;
    count = pd_g32(bytes + 8);
    if (count > W16_PD_VALUES) goto bad;
    for (uint32_t k = 0; k < count; k++) {
        if (n - at < 2) goto bad;
        uint32_t length = (uint32_t)bytes[at] | (uint32_t)bytes[at + 1] << 8; at += 2;
        if (!length || length >= W16_PD_NAME || n - at < length + 8) goto bad;
        char name[W16_PD_NAME]; w16_copy(name, bytes + at, length); name[length] = 0; at += length;
        for (uint32_t j = 0; j < length; j++) if (!name[j]) goto bad;
        uint32_t type = pd_g32(bytes + at), size = pd_g32(bytes + at + 4); at += 8;
        if (size > n - at || pd_find(d, name) >= 0 || w16_pd_put(d, name, type, bytes + at, size)) goto bad;
        at += size;
    }
    if (at != n) goto bad;
    d->changed = 0;
    return 0;
bad:
    for (unsigned k = 0; k < W16_PD_VALUES; k++) w16_zero(&d->values[k], sizeof(d->values[k]));
    d->pool_used = 0; d->changed = 0;
    return PD_ERROR_INVALID_DATA;
}
/* The record file of the values; *n its length. ERROR_MORE_DATA when out is too small (W16_PD_FILE_MAX always fits). */
uint32_t w16_pd_save(const struct w16_printer_data *d, uint8_t *out, uint32_t capacity, uint32_t *n)
{
    uint32_t at = 12, count = 0;
    if (capacity < 12) return PD_ERROR_MORE_DATA;
    for (unsigned k = 0; k < W16_PD_VALUES; k++) {
        if (!d->values[k].used) continue;
        uint32_t length = pd_len(d->values[k].name, W16_PD_NAME);
        if (capacity - at < 2 + length + 8 + d->values[k].bytes) return PD_ERROR_MORE_DATA;
        out[at] = (uint8_t)length; out[at + 1] = (uint8_t)(length >> 8); at += 2;
        w16_copy(out + at, d->values[k].name, length); at += length;
        pd_p32(out + at, d->values[k].type); pd_p32(out + at + 4, d->values[k].bytes); at += 8;
        w16_copy(out + at, d->pool + d->values[k].offset, d->values[k].bytes); at += d->values[k].bytes;
        count++;
    }
    w16_copy(out, pd_magic, 8); pd_p32(out + 8, count);
    *n = at; return 0;
}
