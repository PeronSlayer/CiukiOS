/* Windows 9x printer registry projection. Authored here from the value names
 * written by Wine 10.0 (dlls/localspl/provider.c fpAddPrinterDriverEx, dlls/winspool.drv/info.c
 * AddPrinterW/set_printer_2) and the Windows 98 environment string. SPDX-License-Identifier: MIT */
#include "pointprint_registry.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static int printable(const char *s, size_t cap, size_t min, size_t max, int allow_backslash)
{
    const char *end = memchr(s, 0, cap);
    if (!end) return -EINVAL;
    size_t n = (size_t)(end - s);
    if (n < min || n > max) return -EINVAL;
    for (; s < end; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c >= 127 || (!allow_backslash && c == '\\')) return -EILSEQ;
    }
    return 0;
}
static int add(struct pp_reg_key *k, const char *name, uint32_t type, const void *data, size_t bytes)
{
    if (k->count >= PP_REG_VALUES || bytes > PP_REG_VALUE_BYTES || strlen(name) >= PP_REG_NAME) return -E2BIG;
    struct pp_reg_value *v = &k->values[k->count++];
    strcpy(v->name, name); v->type = type; v->bytes = (uint32_t)bytes;
    if (bytes) memcpy(v->data, data, bytes);
    return 0;
}
static int add_sz(struct pp_reg_key *k, const char *name, const char *s)
{ return add(k, name, PP_REG_SZ, s, strlen(s) + 1); }
static int add_dword(struct pp_reg_key *k, const char *name, uint32_t n)
{
    uint8_t b[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    return add(k, name, PP_REG_DWORD, b, 4);
}
static int path_join(struct pp_reg_key *k, const char *base, const char *leaf)
{
    int n = snprintf(k->path, sizeof(k->path), "%s\\%s", base, leaf);
    return n < 0 || (size_t)n >= sizeof(k->path) ? -ENAMETOOLONG : 0;
}
static int same_file(const char *a, const char *b) { return *a && !strcasecmp(a, b); }

int pp_reg_driver(const struct pp_metadata *m, const char *driver_name, struct pp_reg_key *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    int e = m ? pp_metadata_valid(m) : -EINVAL;
    if (!e && (!driver_name || printable(driver_name, 128, 1, 127, 0))) e = -EINVAL;
    if (!e && strcmp(m->environment, PP_ENVIRONMENT)) e = -EINVAL;
    if (!e) e = path_join(out, PP_REG_DRIVERS, driver_name);
    if (!e) e = add_dword(out, "Version", 0);
    if (!e) e = add_sz(out, "Driver", m->driver);
    if (!e) e = add_sz(out, "Data File", m->data); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_sz(out, "Configuration File", m->config); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_sz(out, "Help File", m->help); /* l10n-ignore: Windows 98 registry value name */
    if (!e) {
        /* REG_MULTI_SZ, each name NUL terminated, final extra NUL ("" is a single NUL). */
        uint8_t multi[PP_REG_VALUE_BYTES]; size_t at = 0;
        for (uint32_t i = 0; i < m->count; i++) {
            const char *f = m->files[i].name;
            if (same_file(m->driver, f) || same_file(m->data, f) || same_file(m->config, f) || same_file(m->help, f)) continue;
            size_t n = strlen(f) + 1;
            if (at + n + 1 > sizeof(multi)) { e = -E2BIG; break; }
            memcpy(multi + at, f, n); at += n;
        }
        if (!e) { multi[at++] = 0; e = add(out, "Dependent Files", PP_REG_MULTI_SZ, multi, at); } /* l10n-ignore: Windows 98 registry value name */
    }
    if (!e) e = add_sz(out, "Monitor", m->monitor);
    if (!e) e = add_sz(out, "Datatype", m->datatype);
    if (!e) e = add(out, "Previous Names", PP_REG_MULTI_SZ, "\0", 1); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_sz(out, "Print Processor", "winprint"); /* l10n-ignore: Windows 98 registry value name */
    if (e) memset(out, 0, sizeof(*out));
    return e;
}
int pp_reg_printer(const struct pp_reg_printer *p, struct pp_reg_key *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    int e = p ? 0 : -EINVAL;
    /* Printer and driver names are registry keys (no backslash); a port is a UNC path or a device. */
    if (!e) e = printable(p->name, sizeof(p->name), 1, 127, 0);
    if (!e) e = printable(p->driver, sizeof(p->driver), 1, 127, 0);
    if (!e) e = printable(p->share, sizeof(p->share), 0, 127, 0);
    if (!e) e = printable(p->port, sizeof(p->port), 1, PP_PATH - 1, 1);
    if (!e) e = printable(p->comment, sizeof(p->comment), 0, 255, 1);
    if (!e) e = printable(p->location, sizeof(p->location), 0, 255, 1);
    if (!e) e = printable(p->datatype, sizeof(p->datatype), 0, 31, 0);
    if (!e) e = printable(p->print_processor, sizeof(p->print_processor), 0, 31, 0);
    if (!e) e = printable(p->parameters, sizeof(p->parameters), 0, 127, 1);
    if (!e) e = printable(p->separator, sizeof(p->separator), 0, PP_NAME - 1, 1);
    if (!e && (p->priority > 99 || p->default_priority > 99 || p->start_time > 1439 || p->until_time > 1439 ||
               p->devmode_bytes > PP_REG_DEVMODE_BYTES)) e = -EINVAL;
    if (!e && p->devmode_bytes && p->devmode_bytes < 4) e = -EINVAL;
    if (!e) e = path_join(out, PP_REG_PRINTERS, p->name);
    /* The order of AddPrinterW's registry writes (alphabetical), then the default DEVMODE. */
    if (!e) e = add_dword(out, "Attributes", p->attributes ? p->attributes : 1u);
    if (!e) e = add_sz(out, "Datatype", p->datatype[0] ? p->datatype : "RAW");
    if (!e) e = add_dword(out, "Default Priority", p->default_priority); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_sz(out, "Description", p->comment);
    if (!e) e = add_dword(out, "dnsTimeout", 0);
    if (!e) e = add_sz(out, "Location", p->location);
    if (!e) e = add_sz(out, "Name", p->name);
    if (!e) e = add_sz(out, "Parameters", p->parameters);
    if (!e) e = add_sz(out, "Port", p->port);
    if (!e) e = add_sz(out, "Print Processor", p->print_processor[0] ? p->print_processor : "winprint"); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_sz(out, "Printer Driver", p->driver); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_dword(out, "Priority", p->priority ? p->priority : 1u);
    if (!e) e = add_sz(out, "Separator File", p->separator); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_sz(out, "Share Name", p->share); /* l10n-ignore: Windows 98 registry value name */
    if (!e) e = add_dword(out, "StartTime", p->start_time);
    if (!e) e = add_dword(out, "Status", p->status);
    if (!e) e = add_dword(out, "txTimeout", 0);
    if (!e) e = add_dword(out, "UntilTime", p->until_time);
    if (!e && p->devmode_bytes) e = add(out, "Default DevMode", PP_REG_BINARY, p->devmode, p->devmode_bytes); /* l10n-ignore: Windows 98 registry value name */
    if (e) memset(out, 0, sizeof(*out));
    return e;
}
int pp_reg_winini_device(const struct pp_reg_printer *p, const char *driver_file, char devices[PP_PATH],
                         char ports[PP_PATH])
{
    if (devices) devices[0] = 0;
    if (ports) ports[0] = 0;
    if (!p || !driver_file || !devices || !ports) return -EINVAL;
    int e = printable(p->name, sizeof(p->name), 1, 127, 0);
    if (!e) e = printable(p->port, sizeof(p->port), 1, PP_PATH - 1, 1);
    if (!e) e = printable(driver_file, PP_NAME, 1, PP_NAME - 1, 0);
    if (e) return e;
    /* WIN.INI: [Devices] name=driver,port ; [PrinterPorts] name=driver,port,15,45 (retry values). */
    char stem[PP_NAME]; snprintf(stem, sizeof(stem), "%s", driver_file);
    char *dot = strrchr(stem, '.'); if (dot) *dot = 0;
    int a = snprintf(devices, PP_PATH, "%s,%s", stem, p->port);
    int b = snprintf(ports, PP_PATH, "%s,%s,15,45", stem, p->port);
    if (a < 0 || b < 0 || a >= (int)PP_PATH || b >= (int)PP_PATH) { devices[0] = ports[0] = 0; return -ENAMETOOLONG; }
    return 0;
}
static void number(struct sha256_ctx *h, uint32_t n)
{
    uint8_t p[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    sha256_update(h, p, 4);
}
int pp_reg_digest(const struct pp_reg_key *k, uint8_t out[32])
{
    if (!out) return -EINVAL;
    memset(out, 0, 32);
    if (!k || k->count > PP_REG_VALUES || !memchr(k->path, 0, sizeof(k->path))) return -EINVAL;
    struct sha256_ctx h; sha256_init(&h);
    static const char domain[] = "CiukiOS Point and Print registry key 1"; /* l10n-ignore: digest domain tag */
    sha256_update(&h, domain, sizeof(domain) - 1);
    number(&h, (uint32_t)strlen(k->path)); sha256_update(&h, k->path, strlen(k->path));
    number(&h, k->count);
    for (uint32_t i = 0; i < k->count; i++) {
        const struct pp_reg_value *v = &k->values[i];
        if (!memchr(v->name, 0, sizeof(v->name)) || v->bytes > PP_REG_VALUE_BYTES) return -EINVAL;
        number(&h, (uint32_t)strlen(v->name)); sha256_update(&h, v->name, strlen(v->name));
        number(&h, v->type); number(&h, v->bytes); sha256_update(&h, v->data, v->bytes);
    }
    sha256_final(&h, out);
    return 0;
}
const struct pp_reg_value *pp_reg_find(const struct pp_reg_key *k, const char *name)
{
    if (!k || !name) return NULL;
    for (uint32_t i = 0; i < k->count && i < PP_REG_VALUES; i++) if (!strcasecmp(k->values[i].name, name)) return &k->values[i];
    return NULL;
}
