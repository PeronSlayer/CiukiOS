/* SPDX-License-Identifier: MIT
 * Dial-Up Server: settings, kernel record and status wording. */
#include "dunsrv.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const unsigned dunsrv_bauds[DUNSRV_BAUDS] = { 115200, 57600, 38400, 19200, 9600 };
static const char *const types[DUNSRV_TYPES] = { N_("Default"), N_("PPP: Internet, Windows NT Server, Windows 98"),
                                                N_("Windows for Workgroups and Windows NT 3.1") };
const char *dunsrv_type_label(unsigned type) { return type < DUNSRV_TYPES ? _(types[type]) : ""; }
void dunsrv_settings_default(struct dunsrv_settings *s)
{
    /* Windows 98: No caller access, Default server type, Require encrypted
     * password on (Server Types dialog default). */
    *s = (struct dunsrv_settings){ .allow = 0, .port = 0, .baud = 57600, .type = DUNSRV_TYPE_DEFAULT, .encrypted = 1, .password_on = 1 };
}
static int baud_valid(unsigned baud)
{ for (unsigned i = 0; i < DUNSRV_BAUDS; i++) if (dunsrv_bauds[i] == baud) return 1; return 0; }
static int comment_valid(const char *s)
{ for (const unsigned char *p = (const void *)s; *p; p++) if (*p < 32 || *p == 127) return 0; return 1; }
int dunsrv_settings_parse(const char *text, struct dunsrv_settings *out)
{
    struct dunsrv_settings s; dunsrv_settings_default(&s); unsigned seen = 0;
    while (*text) {
        const char *end = strchr(text, '\n'); size_t n = end ? (size_t)(end - text) : strlen(text);
        char line[96]; if (n >= sizeof(line)) return -EINVAL;
        memcpy(line, text, n); line[n] = 0; text += n + (end ? 1 : 0);
        if (!n) continue;
        char *eq = strchr(line, '='); if (!eq) return -EINVAL;
        *eq = 0; const char *value = eq + 1; char *tail = NULL; unsigned long number = strtoul(value, &tail, 10);
        int numeric = *value >= '0' && *value <= '9' && tail && !*tail;
        if (!strcmp(line, "comment")) { if (strlen(value) >= sizeof(s.comment) || !comment_valid(value)) return -EINVAL; strcpy(s.comment, value); seen |= 64; }
        else if (!numeric) return -EINVAL;
        else if (!strcmp(line, "allow") && number <= 1) { s.allow = (unsigned)number; seen |= 1; }
        else if (!strcmp(line, "port") && number < DUNSRV_PORTS) { s.port = (unsigned)number; seen |= 2; }
        else if (!strcmp(line, "baud") && baud_valid((unsigned)number)) { s.baud = (unsigned)number; seen |= 4; }
        else if (!strcmp(line, "type") && number < DUNSRV_TYPES) { s.type = (unsigned)number; seen |= 8; }
        else if (!strcmp(line, "encrypted") && number <= 1) { s.encrypted = (unsigned)number; seen |= 16; }
        else if (!strcmp(line, "password") && number <= 1) { s.password_on = (unsigned)number; seen |= 32; }
        else return -EINVAL;
    }
    if (seen != 127) return -EINVAL;
    *out = s; return 0;
}
int dunsrv_settings_format(const struct dunsrv_settings *s, char *out, size_t cap)
{
    if (s->allow > 1 || s->port >= DUNSRV_PORTS || !baud_valid(s->baud) || s->type >= DUNSRV_TYPES || s->encrypted > 1 ||
        s->password_on > 1 || !memchr(s->comment, 0, sizeof(s->comment)) || !comment_valid(s->comment)) return -EINVAL;
    int n = snprintf(out, cap, "allow=%u\nport=%u\nbaud=%u\ntype=%u\nencrypted=%u\npassword=%u\ncomment=%s\n",
                     s->allow, s->port, s->baud, s->type, s->encrypted, s->password_on, s->comment);
    return n < 0 || (size_t)n >= cap ? -ENOSPC : n;
}
int dunsrv_record(const struct dunsrv_settings *s, const char *password, uint32_t generation, struct ciuki_dialup *r)
{
    if (s->type == DUNSRV_TYPE_RAS) return -EOPNOTSUPP;
    if (s->port >= DUNSRV_PORTS || !baud_valid(s->baud) || s->type >= DUNSRV_TYPES) return -EINVAL;
    size_t n = password ? strlen(password) : 0;
    if (n >= sizeof(r->password) || (s->password_on && !n)) return -EINVAL;
    for (size_t i = 0; i < n; i++) if ((unsigned char)password[i] < 32 || (unsigned char)password[i] > 126) return -EINVAL;
    memset(r, 0, sizeof(*r));
    r->version = CIUKI_DUN_VERSION; r->size = sizeof(*r); r->generation = generation;
    /* COM1..COM4 are kernel ports 0..3, as the DCC window uses them. */
    r->port = s->port; r->baud = s->baud;
    /* The Windows 98 Dial-Up Server supports software compression (Resource Kit ch. 19): MPPC is always offered. */
    r->flags = CIUKI_DUN_ANSWER | CIUKI_DUN_COMPRESS | (s->encrypted ? CIUKI_DUN_ENCRYPTED_PASSWORD : 0);
    if (s->password_on) memcpy(r->password, password, n);
    return 0;
}
static int answering(const struct ciuki_dialup *d)
{ return (d->flags & CIUKI_DUN_ANSWER) && d->state >= CIUKI_DUN_DIALING && d->state <= CIUKI_DUN_CONNECTED; }
const char *dunsrv_status(const struct ciuki_dialup *d, char *out, size_t cap)
{
    if (!answering(d)) {
        if ((d->flags & CIUKI_DUN_ANSWER) && d->state == CIUKI_DUN_FAILED) return dunsrv_error_text(d->error, out, cap, d->port);
        snprintf(out, cap, "%s", _("Idle")); return out;
    }
    const uint8_t *b = (const uint8_t *)&d->peer;
    switch (d->state) {
    case CIUKI_DUN_DIALING: snprintf(out, cap, "%s", _("Monitoring")); break;
    case CIUKI_DUN_NEGOTIATING: snprintf(out, cap, "%s", _("Answering: verifying the caller's password...")); break;
    default: snprintf(out, cap, _("Connected: caller %u.%u.%u.%u"), b[0], b[1], b[2], b[3]); break;
    }
    return out;
}
const char *dunsrv_error_text(int error, char *out, size_t cap, unsigned port)
{
    unsigned com = port + 1;
    switch (-error) {
    case EPERM: snprintf(out, cap, "%s", _("Only an administrator can allow callers to dial in to this computer.")); break;
    case EBUSY: snprintf(out, cap, _("COM%u is in use by another connection. Disconnect it first."), com); break;
    case ENODEV: snprintf(out, cap, _("The modem on COM%u does not respond. Check that it is connected and turned on."), com); break;
    case ENOENT: case ENXIO: snprintf(out, cap, _("This computer has no COM%u port."), com); break;
    case EOPNOTSUPP: snprintf(out, cap, "%s", _("Windows for Workgroups and Windows NT 3.1 callers use the NetBEUI RAS protocol, which CiukiOS does not provide. Choose a PPP server type.")); break;
    default: snprintf(out, cap, _("The Dial-Up Server could not start (error %d)."), error); break;
    }
    return out;
}
