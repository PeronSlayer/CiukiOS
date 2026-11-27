/* SPDX-License-Identifier: MIT
 * Direct Cable Connection: settings, kernel record, RFC 1002 node status. */
#include "dcc.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const unsigned dcc_bauds[DCC_BAUDS] = { 115200, 57600, 38400, 19200 };
static const char *const ports[DCC_PORTS] = { N_("Serial cable on COM1"), N_("Serial cable on COM2"), N_("Serial cable on COM3"),
                                             N_("Serial cable on COM4"), N_("Parallel cable on LPT1") };
const char *dcc_port_label(unsigned port) { return port < DCC_PORTS ? _(ports[port]) : _("Unknown port"); }
void dcc_settings_default(struct dcc_settings *s) { *s = (struct dcc_settings){ DCC_GUEST, 0, 115200, 0 }; }
static int baud_valid(unsigned baud)
{ for (unsigned i = 0; i < DCC_BAUDS; i++) if (dcc_bauds[i] == baud) return 1; return 0; }
int dcc_settings_parse(const char *text, struct dcc_settings *out)
{
    struct dcc_settings s; dcc_settings_default(&s); unsigned seen = 0;
    while (*text) {
        const char *end = strchr(text, '\n'); size_t n = end ? (size_t)(end - text) : strlen(text);
        char line[64]; if (n >= sizeof(line)) return -EINVAL;
        memcpy(line, text, n); line[n] = 0; text += n + (end ? 1 : 0);
        if (!n) continue;
        char *eq = strchr(line, '='); if (!eq) return -EINVAL;
        *eq = 0; const char *value = eq + 1; char *tail = NULL; unsigned long number = strtoul(value, &tail, 10);
        int numeric = *value >= '0' && *value <= '9' && tail && !*tail;
        if (!strcmp(line, "role")) {
            if (!strcmp(value, "host")) s.role = DCC_HOST; else if (!strcmp(value, "guest")) s.role = DCC_GUEST; else return -EINVAL;
            seen |= 1;
        } else if (!strcmp(line, "port") && numeric && number < DCC_PORTS) { s.port = (unsigned)number; seen |= 2; }
        else if (!strcmp(line, "baud") && numeric && baud_valid((unsigned)number)) { s.baud = (unsigned)number; seen |= 4; }
        else if (!strcmp(line, "password") && numeric && number <= 1) { s.password_on = (unsigned)number; seen |= 8; }
        else return -EINVAL;
    }
    if (seen != 15) return -EINVAL;
    *out = s; return 0;
}
int dcc_settings_format(const struct dcc_settings *s, char *out, size_t cap)
{
    if (s->role > DCC_GUEST || s->port >= DCC_PORTS || !baud_valid(s->baud) || s->password_on > 1) return -EINVAL;
    int n = snprintf(out, cap, "role=%s\nport=%u\nbaud=%u\npassword=%u\n", s->role == DCC_HOST ? "host" : "guest", s->port, s->baud, s->password_on);
    return n < 0 || (size_t)n >= cap ? -ENOSPC : n;
}
int dcc_record(const struct dcc_settings *s, const char *password, uint32_t generation, struct ciuki_dialup *r)
{
    if (s->port == DCC_LPT) return -EOPNOTSUPP;
    if (s->role > DCC_GUEST || s->port > DCC_LPT || !baud_valid(s->baud)) return -EINVAL;
    size_t n = password ? strlen(password) : 0;
    if (n >= sizeof(r->password)) return -EINVAL;
    for (size_t i = 0; i < n; i++) if ((unsigned char)password[i] < 32 || (unsigned char)password[i] > 126) return -EINVAL;
    if (s->role == DCC_HOST && s->password_on && !n) return -EINVAL;
    memset(r, 0, sizeof(*r));
    r->version = CIUKI_DUN_VERSION; r->size = sizeof(*r); r->generation = generation;
    r->port = s->port; r->baud = s->baud;
    r->flags = s->role == DCC_HOST ? CIUKI_DUN_CABLE_HOST : CIUKI_DUN_CABLE_GUEST;
    if (n && (s->role == DCC_GUEST || s->password_on)) memcpy(r->password, password, n);
    return 0;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
size_t dcc_nbstat_query(uint8_t out[50], uint16_t id)
{
    memset(out, 0, 50); put16(out, id); put16(out + 4, 1);
    /* "*" padded with NUL, first-level encoded (RFC 1001 14.1). */
    out[12] = 32;
    for (unsigned i = 0; i < 16; i++) { unsigned c = i ? 0 : '*'; out[13 + i * 2] = (uint8_t)('A' + (c >> 4)); out[14 + i * 2] = (uint8_t)('A' + (c & 15)); }
    put16(out + 46, 0x21); put16(out + 48, 1);
    return 50;
}
int dcc_nbstat_parse(const uint8_t *p, size_t n, uint16_t id, char name[16])
{
    if (n < 12 || get16(p) != id || !(get16(p + 2) & 0x8000) || ((get16(p + 2) >> 11) & 15) || (get16(p + 2) & 15) || get16(p + 6) < 1) return -EPROTO;
    size_t at = 12;
    if (at < n && (p[at] & 0xc0) == 0xc0) at += 2;
    else { if (at + 34 > n || p[at] != 32 || p[at + 33]) return -EPROTO; at += 34; }
    if (at + 10 > n || get16(p + at) != 0x21 || get16(p + at + 2) != 1) return -EPROTO;
    size_t length = get16(p + at + 8); at += 10;
    if (length < 1 || at + length > n) return -EPROTO;
    unsigned count = p[at];
    if (1 + (size_t)count * 18 > length) return -EPROTO;
    int best = -1;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *e = p + at + 1 + i * 18;
        if (get16(e + 16) & 0x8000) continue;                       /* group name */
        if (e[15] == 0x20) { best = (int)i; break; }
        if (e[15] == 0x00 && best < 0) best = (int)i;
    }
    if (best < 0) return -ENOENT;
    const uint8_t *e = p + at + 1 + (unsigned)best * 18; unsigned len = 15;
    while (len && e[len - 1] == ' ') len--;
    if (!len) return -EPROTO;
    for (unsigned i = 0; i < len; i++) if (e[i] < 33 || e[i] > 126) return -EPROTO;
    memcpy(name, e, len); name[len] = 0; return 0;
}
int dcc_host_path(uint32_t address, char *out, size_t cap)
{
    const uint8_t *b = (const uint8_t *)&address;
    int n = snprintf(out, cap, "\\\\%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return n < 0 || (size_t)n >= cap || !address ? -EINVAL : 0;
}
const char *dcc_error_text(int error, char *out, size_t cap, unsigned port)
{
    unsigned com = port + 1;
    switch (-error) {
    case EACCES: snprintf(out, cap, _("The password was not accepted by the host computer.")); break;
    case EPERM: snprintf(out, cap, _("Only an administrator can let another computer connect to this one. Log on as an administrator to be the host, or use this computer as the guest.")); break;
    case ETIMEDOUT: snprintf(out, cap, _("The other computer did not answer. Check the cable and that the host is listening.")); break;
    case EBUSY: snprintf(out, cap, _("COM%u is in use by another program or connection. Close it and try again."), com); break;
    case ENODEV: case ENOENT: case ENXIO: snprintf(out, cap, _("This computer has no COM%u port."), com); break;
    case ENETDOWN: case ECONNRESET: snprintf(out, cap, _("The other computer closed the connection.")); break;
    case EIO: snprintf(out, cap, _("The cable connection on COM%u was lost."), com); break;
    default: snprintf(out, cap, _("The connection could not be made (error %d)."), error); break;
    }
    return out;
}
