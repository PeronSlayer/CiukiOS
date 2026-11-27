/* SPDX-License-Identifier: MIT
 * Telnet session (NW-10). Sources: RFC 854 (NVT, IAC commands, CR LF and
 * CR NUL), RFC 855 (option negotiation and subnegotiation), RFC 1143 (the Q
 * method: no negotiation loops, WANTYES/WANTNO states), RFC 857 (ECHO),
 * RFC 858 (SUPPRESS-GO-AHEAD), RFC 1091 (TERMINAL-TYPE IS/SEND), RFC 1073
 * (NAWS); Microsoft Telnet help (TELNET.HLP of the Windows 95/98 era client:
 * Preferences, Buffer Size 25-399, VT-52 and VT-100/ANSI, VT100 Arrows). */
#include "telnet.h"
#include "l10n.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

enum { IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240, O_ECHO = 1, O_SGA = 3, O_TTYPE = 24, O_NAWS = 31 };
void telnet_prefs_default(struct telnet_prefs *p)
{
    memset(p, 0, sizeof(*p)); p->blink = 1; p->vt100_arrows = 1; p->buffer = 25; p->emulation = SCREEN_VT100;
    /* Windows 98 Telnet: black text on a white window in the default fixed face. */
    p->font_points = TELNET_FONT_DEFAULT_POINTS; p->text_color = 0x000000u; p->background = 0xffffffu;
}
void telnet_init(struct telnet_session *s)
{
    memset(s, 0, sizeof(*s)); s->fd = -1; telnet_prefs_default(&s->prefs); strcpy(s->term_type, "vt100");
    screen_init(&s->screen, SCREEN_VT100); s->screen.form_feed_line = 1; s->screen.history_limit = 25;
}
void telnet_apply_prefs(struct telnet_session *s)
{
    if (s->prefs.buffer < 25) s->prefs.buffer = 25; if (s->prefs.buffer > 399) s->prefs.buffer = 399;
    s->screen.history_limit = (unsigned)s->prefs.buffer;
    if (s->state != TELNET_ONLINE) s->screen.ansi = s->prefs.emulation;
}
#define PREFS_HEADER "CiukiOS Telnet 1\n"   /* l10n-ignore */
int telnet_prefs_load(struct telnet_prefs *p, const char *path)
{
    telnet_prefs_default(p);
    FILE *f = fopen(path, "r"); if (!f) return errno == ENOENT ? 0 : -errno;
    char line[256]; int e = 0, recent = 0;
    if (!fgets(line, sizeof(line), f) || strcmp(line, PREFS_HEADER)) e = -EINVAL;
    while (!e && fgets(line, sizeof(line), f)) {
        char *nl = strchr(line, '\n'); if (!nl) { e = -EINVAL; break; } *nl = 0;
        char *eq = strchr(line, '='); if (!eq) { e = -EINVAL; break; } *eq++ = 0;
        int v = atoi(eq);
        if (!strcmp(line, "local_echo")) p->local_echo = v != 0; else if (!strcmp(line, "blink")) p->blink = v != 0;
        else if (!strcmp(line, "block")) p->block_cursor = v != 0; else if (!strcmp(line, "arrows")) p->vt100_arrows = v != 0;
        else if (!strcmp(line, "buffer")) p->buffer = v < 25 ? 25 : v > 399 ? 399 : v;
        else if (!strcmp(line, "emulation")) p->emulation = v == SCREEN_VT52 ? SCREEN_VT52 : SCREEN_VT100;
        else if (!strcmp(line, "font")) { if (strlen(eq) < sizeof(p->font)) strcpy(p->font, eq); }
        else if (!strcmp(line, "font_points")) p->font_points = v >= TELNET_FONT_MIN_POINTS && v <= TELNET_FONT_MAX_POINTS ? (unsigned)v : TELNET_FONT_DEFAULT_POINTS;
        else if (!strcmp(line, "font_style")) p->font_style = v >= 0 && v <= 3 ? (unsigned)v : 0;
        else if (!strcmp(line, "text_color")) p->text_color = (uint32_t)strtoul(eq, NULL, 16) & 0xffffffu;
        else if (!strcmp(line, "background")) p->background = (uint32_t)strtoul(eq, NULL, 16) & 0xffffffu;
        else if (!strcmp(line, "recent") && recent < TELNET_RECENT && strlen(eq) < sizeof(p->recent[0])) {
            char host[128], type[16]; unsigned port;
            if (!telnet_parse_recent(eq, host, sizeof(host), &port, type, sizeof(type))) strcpy(p->recent[recent++], eq);
        }
    }
    fclose(f);
    if (e) telnet_prefs_default(p);
    return e;
}
int telnet_prefs_save(const struct telnet_prefs *p, const char *path)
{
    char tmp[600]; if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return -ENAMETOOLONG;
    FILE *f = fopen(tmp, "w"); if (!f) return -errno;
    int e = fprintf(f, "%slocal_echo=%d\nblink=%d\nblock=%d\narrows=%d\nbuffer=%d\nemulation=%d\n", PREFS_HEADER, p->local_echo, p->blink,
                    p->block_cursor, p->vt100_arrows, p->buffer, p->emulation) < 0 ? -EIO : 0;
    if (!e && fprintf(f, "font=%s\nfont_points=%u\nfont_style=%u\ntext_color=%06x\nbackground=%06x\n", p->font, p->font_points, p->font_style,
                      (unsigned)p->text_color, (unsigned)p->background) < 0) e = -EIO;
    for (int i = 0; !e && i < TELNET_RECENT; i++) if (p->recent[i][0] && fprintf(f, "recent=%s\n", p->recent[i]) < 0) e = -EIO;
    if (!e && fflush(f)) e = -errno;
    if (!e && fsync(fileno(f))) e = -errno;
    if (fclose(f) && !e) e = -errno;
    if (!e && rename(tmp, path)) e = -errno;
    if (e) unlink(tmp);
    return e;
}
static int host_ok(const char *h) { if (!*h || strlen(h) >= 128) return 0; for (; *h; h++) if ((unsigned char)*h <= 32 || *h == 127 || *h == '/') return 0; return 1; }
static int term_ok(const char *t) { return !strcasecmp(t, "vt100") || !strcasecmp(t, "ansi") || !strcasecmp(t, "vt52"); }
int telnet_parse_recent(const char *entry, char *host, size_t cap, unsigned *port, char *type, size_t type_cap)
{
    char h[160], t[32]; unsigned p;
    if (sscanf(entry, "%159s %u %31s", h, &p, t) != 3 || !host_ok(h) || !p || p > 65535 || !term_ok(t) || strlen(h) >= cap || strlen(t) >= type_cap) return -EINVAL;
    strcpy(host, h); *port = p; strcpy(type, t); return 0;
}
void telnet_remember(struct telnet_prefs *p, const char *host, unsigned port, const char *type)
{
    char entry[160]; snprintf(entry, sizeof(entry), "%s %u %s", host, port, type);
    int at = TELNET_RECENT - 1;
    for (int i = 0; i < TELNET_RECENT; i++) if (!strcmp(p->recent[i], entry)) at = i;
    memmove(p->recent[1], p->recent[0], sizeof(p->recent[0]) * (size_t)at);
    strcpy(p->recent[0], entry);
}
unsigned telnet_port_number(const char *text)
{
    static const struct { const char *name; unsigned port; } services[] = {{"telnet", 23}, {"daytime", 13}, {"echo", 7}, {"qotd", 17}, {"chargen", 19}};   /* l10n-ignore */
    for (unsigned i = 0; i < 5; i++) if (!strcasecmp(text, services[i].name)) return services[i].port;
    char *end; unsigned long v = strtoul(text, &end, 10);
    return *text && !*end && v && v < 65536 ? (unsigned)v : 0;
}
static void queue(struct telnet_session *s, const void *data, size_t n)
{
    if (s->tx_used + n > TELNET_TX) { snprintf(s->message, sizeof(s->message), "%s", _("The connection is not accepting data.")); return; }
    memcpy(s->tx + s->tx_used, data, n); s->tx_used += (unsigned)n;
}
static void command(struct telnet_session *s, int verb, int option) { unsigned char b[3] = {IAC, (unsigned char)verb, (unsigned char)option}; queue(s, b, 3); }
static void send_naws(struct telnet_session *s)
{ static const unsigned char naws[] = {IAC, SB, O_NAWS, 0, SCREEN_COLS, 0, SCREEN_ROWS, IAC, SE}; queue(s, naws, sizeof(naws)); }
static int him_accepts(int option) { return option == O_ECHO || option == O_SGA; }
static int us_supports(int option) { return option == O_TTYPE || option == O_NAWS || option == O_SGA; }
int telnet_start(struct telnet_session *s, int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) { int e = -errno; close(fd); return e; }
    s->fd = fd; s->state = TELNET_ONLINE; s->tx_used = 0; s->iac = s->verb = s->sub_length = s->cr = 0;
    memset(s->us, 0, sizeof(s->us)); memset(s->him, 0, sizeof(s->him)); s->received = s->sent = 0;
    int emulation = !strcasecmp(s->term_type, "vt52") ? SCREEN_VT52 : SCREEN_VT100;
    screen_init(&s->screen, emulation); s->screen.form_feed_line = 1; s->screen.history_limit = (unsigned)s->prefs.buffer; s->scroll_back = 0;
    if (s->port == 23) {                      /* the Telnet port: offer the options a terminal client uses */
        s->him[O_SGA] = TELNET_WANTYES; command(s, DO, O_SGA);
        s->us[O_TTYPE] = TELNET_WANTYES; command(s, WILL, O_TTYPE);
        s->us[O_NAWS] = TELNET_WANTYES; command(s, WILL, O_NAWS);
    }
    s->message[0] = 0; return 0;
}
static void negotiate(struct telnet_session *s, int verb, int option)
{
    unsigned char *state = verb == WILL || verb == WONT ? &s->him[option] : &s->us[option];
    if (verb == WILL || verb == DO) {
        int ok = verb == WILL ? him_accepts(option) : us_supports(option);
        if (*state == TELNET_NO) {
            if (ok) { *state = TELNET_YES; command(s, verb == WILL ? DO : WILL, option); if (verb == DO && option == O_NAWS) send_naws(s); }
            else command(s, verb == WILL ? DONT : WONT, option);
        } else if (*state == TELNET_WANTYES) { *state = TELNET_YES; if (verb == DO && option == O_NAWS) send_naws(s); }
        else if (*state == TELNET_WANTNO) *state = TELNET_NO;
    } else {
        if (*state == TELNET_YES) { *state = TELNET_NO; command(s, verb == WONT ? DONT : WONT, option); }
        else *state = TELNET_NO;
    }
}
static void subnegotiation(struct telnet_session *s)
{
    if (s->sub_length == 2 && s->sub[0] == O_TTYPE && s->sub[1] == 1 && s->us[O_TTYPE] == TELNET_YES) {
        unsigned char reply[32]; size_t n = 0; reply[n++] = IAC; reply[n++] = SB; reply[n++] = O_TTYPE; reply[n++] = 0;
        for (const char *t = s->term_type; *t && n < 24; t++) reply[n++] = (unsigned char)(*t >= 'a' && *t <= 'z' ? *t - 32 : *t);
        reply[n++] = IAC; reply[n++] = SE; queue(s, reply, n);
    }
}
static void log_bytes(struct telnet_session *s, const uint8_t *p, size_t n)
{
    if (!s->log) return;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (s->log_escape == 1) { s->log_escape = c == '[' ? 2 : 0; continue; }
        if (s->log_escape == 2) { if (c >= 0x40 && c <= 0x7e) s->log_escape = 0; continue; }
        if (c == 0x1b) { s->log_escape = 1; continue; }
        if (c == '\r' || c == '\n' || c == '\t' || c == '\b' || (c >= 32 && c != 127)) fputc(c, s->log);
    }
    fflush(s->log);
}
void telnet_receive(struct telnet_session *s, const uint8_t *p, size_t n)
{
    uint8_t shown[512]; size_t used = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned c = p[i];
        if (s->iac == 0) {
            if (c == IAC) { s->iac = 1; continue; }
            if (s->cr && c == 0) { s->cr = 0; continue; }        /* CR NUL is a bare carriage return */
            s->cr = c == '\r';
            shown[used++] = (uint8_t)c;
        } else if (s->iac == 1) {
            if (c == IAC) { shown[used++] = IAC; s->iac = 0; }
            else if (c >= WILL && c <= DONT) { s->verb = (int)c; s->iac = 2; }
            else if (c == SB) { s->iac = 3; s->sub_length = 0; }
            else s->iac = 0;                                    /* NOP, GA, DM and the other commands */
        } else if (s->iac == 2) { negotiate(s, s->verb, (int)c); s->iac = 0; }
        else if (s->iac == 3) { if (c == IAC) s->iac = 4; else if (s->sub_length < (int)sizeof(s->sub)) s->sub[s->sub_length++] = (unsigned char)c; }
        else { if (c == SE) { subnegotiation(s); s->iac = 0; } else { if (c == IAC && s->sub_length < (int)sizeof(s->sub)) s->sub[s->sub_length++] = IAC; s->iac = 3; } }
        if (used == sizeof(shown)) { screen_feed(&s->screen, shown, used); log_bytes(s, shown, used); used = 0; }
    }
    if (used) { screen_feed(&s->screen, shown, used); log_bytes(s, shown, used); }
    if (s->screen.reply_length) { queue(s, s->screen.reply, s->screen.reply_length); s->screen.reply_length = 0; }
    s->received += n;
}
size_t telnet_send_text(struct telnet_session *s, const char *text, size_t n)
{
    if (s->state != TELNET_ONLINE) return 0;
    size_t sent = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\n') { if (i && text[i - 1] == '\r') continue; queue(s, "\r\n", 2); }
        else if (c == '\r') queue(s, "\r\n", 2);
        else if (c == IAC) queue(s, "\xff\xff", 2);
        else queue(s, &c, 1);
        sent++;
    }
    if (s->prefs.local_echo && s->him[O_ECHO] != TELNET_YES) {
        for (size_t i = 0; i < n; i++) { uint8_t c = (uint8_t)text[i]; if (c == '\r' || c == '\n') screen_feed(&s->screen, (const uint8_t *)"\r\n", 2); else screen_feed(&s->screen, &c, 1); }
    }
    s->scroll_back = 0; return sent;
}
size_t telnet_key(struct telnet_session *s, unsigned key, unsigned ch, unsigned modifiers)
{
    if (s->state != TELNET_ONLINE) return 0;
    static const char qrow[] = "qwertyuiop", arow[] = "asdfghjkl", zrow[] = "zxcvbnm";
    char out[8]; size_t n = 0;
    if (key == DU_KEY_ENTER || key == 0x11c) return telnet_send_text(s, "\r", 1);
    if (key == DU_KEY_BACKSPACE) out[n++] = 0x08;
    else if (key == DU_KEY_TAB) out[n++] = 0x09;
    else if (key == DU_KEY_ESC) out[n++] = 0x1b;
    else if (key == DU_KEY_DELETE) out[n++] = 0x7f;
    else if (key == DU_KEY_UP || key == DU_KEY_DOWN || key == DU_KEY_RIGHT || key == DU_KEY_LEFT || (key >= DU_KEY_F1 && key <= DU_KEY_F1 + 3)) {
        int k = key == DU_KEY_UP ? SCREEN_KEY_UP : key == DU_KEY_DOWN ? SCREEN_KEY_DOWN : key == DU_KEY_RIGHT ? SCREEN_KEY_RIGHT : key == DU_KEY_LEFT ? SCREEN_KEY_LEFT : SCREEN_KEY_PF1 + (int)(key - DU_KEY_F1);
        n = screen_key(&s->screen, k, out);
        /* Telnet's "VT100 Arrows": selected, the arrows use cursor-key mode; cleared, application mode (TELNET.HLP). */
        if (n == 3 && k <= SCREEN_KEY_LEFT && !s->screen.cursor_keys) out[1] = s->prefs.vt100_arrows ? '[' : 'O';
        if (!n) return 0;
        queue(s, out, n); s->scroll_back = 0; return n;
    } else if (modifiers & DU_CTRL) {
        int letter = -1;
        if (key >= 0x10 && key <= 0x19) letter = qrow[key - 0x10]; else if (key >= 0x1e && key <= 0x26) letter = arow[key - 0x1e];
        else if (key >= 0x2c && key <= 0x32) letter = zrow[key - 0x2c];
        if (letter < 0) return 0;
        out[n++] = (char)(letter & 0x1f);
    } else if (ch >= 32 && ch < 127) out[n++] = (char)ch;
    else if (ch >= 0xa0 && ch <= 0xff) out[n++] = (char)ch;
    else return 0;
    return telnet_send_text(s, out, n);
}
static void connect_work(void *arg)
{
    struct telnet_session *s = arg; int fd = -1;
    s->job_error = s->connect ? s->connect(s->connect_ctx, s->host, s->port, &fd) : -ENOSYS;
    s->job_fd = s->job_error ? -1 : fd;
}
int telnet_connect(struct telnet_session *s, const char *host, unsigned port, const char *term_type)
{
    if (s->state != TELNET_IDLE) return -EBUSY;
    if (!host_ok(host) || !port || port > 65535 || !term_ok(term_type)) return -EINVAL;
    strcpy(s->host, host); s->port = port; snprintf(s->term_type, sizeof(s->term_type), "%s", term_type);
    for (char *p = s->term_type; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
    s->cancel = 0; s->state = TELNET_CONNECTING; s->message[0] = 0;
    int e = cp_job_start(&s->job, connect_work, s, NULL, NULL);
    if (e) s->state = TELNET_IDLE;
    return e;
}
void telnet_disconnect(struct telnet_session *s)
{
    if (s->state == TELNET_CONNECTING) { s->cancel = 1; cp_job_finish(&s->job); if (s->job_fd >= 0) close(s->job_fd); s->job_fd = -1; }
    if (s->fd >= 0) close(s->fd);
    s->fd = -1; s->state = TELNET_IDLE; s->tx_used = 0;
}
void telnet_pump(struct telnet_session *s)
{
    if (s->state == TELNET_CONNECTING && cp_job_ready(&s->job)) {
        cp_job_finish(&s->job);
        if (s->job_error) {
            s->state = TELNET_IDLE;
            snprintf(s->message, sizeof(s->message), _("Could not open a connection to %s: %s"), s->host, ciuki_strerror(-s->job_error));
        } else {
            int e = telnet_start(s, s->job_fd); s->job_fd = -1;
            if (e) { s->state = TELNET_IDLE; snprintf(s->message, sizeof(s->message), "%s", ciuki_strerror(-e)); }
            else telnet_remember(&s->prefs, s->host, s->port, s->term_type);
        }
    }
    if (s->state != TELNET_ONLINE) return;
    uint8_t buffer[2048];
    for (int rounds = 0; rounds < 32; rounds++) {
        ssize_t r = recv(s->fd, buffer, sizeof(buffer), 0);
        if (r > 0) { telnet_receive(s, buffer, (size_t)r); continue; }
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
        telnet_disconnect(s); snprintf(s->message, sizeof(s->message), "%s", _("Connection to host lost.")); return;
    }
    while (s->tx_used) {
        ssize_t w = send(s->fd, s->tx, s->tx_used, MSG_NOSIGNAL);
        if (w < 0) { if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break; telnet_disconnect(s); snprintf(s->message, sizeof(s->message), "%s", _("Connection to host lost.")); return; }
        memmove(s->tx, s->tx + w, s->tx_used - (size_t)w); s->tx_used -= (unsigned)w; s->sent += (uint64_t)w;
    }
}
int telnet_log_start(struct telnet_session *s, const char *path)
{
    if (s->log) return -EBUSY;
    FILE *f = fopen(path, "a"); if (!f) return -errno;
    s->log = f; s->log_escape = 0; snprintf(s->log_path, sizeof(s->log_path), "%s", path); return 0;
}
void telnet_log_stop(struct telnet_session *s) { if (s->log) fclose(s->log); s->log = NULL; }
