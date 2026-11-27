/* SPDX-License-Identifier: MIT
 * TLS transport of Mail and News over the browser's BearSSL port (NW-9).
 * The pump moves records on the nonblocking socket; this file waits with
 * poll between turns, honours the job's cancel flag and the reply deadline,
 * and turns the port's verdicts into Mail and News messages. */
#include "secure.h"
#include "l10n.h"
#include "../../sdk/netsurf/port/tls.h"
#include <errno.h>
#ifdef __CIUKIOS__
#include <ciuki/abi.h>
#endif
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct mail_tls { struct ciuki_tls *engine; };
uint64_t mail_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }

static const char *reason(enum ciuki_tls_error e)
{
    switch (e) {
    case CIUKI_TLS_MEMORY: return _("There is not enough memory for a secure connection.");
    case CIUKI_TLS_CLOCK: return _("Secure connections need a correct system date and time (2026 or later). Set the clock in Control Panel > Date/Time.");
    case CIUKI_TLS_ENTROPY: case CIUKI_TLS_NOT_READY: return _("Secure connections are not available yet: the system has no random data. Try again in a minute.");
    case CIUKI_TLS_HOST: return _("The server's certificate is not issued for this server name. Secure connections need the server's name, not its numeric address.");
    case CIUKI_TLS_CERT: return _("The server's certificate is not trusted. Install its root certificate in Internet Properties > Content > Certificates.");
    case CIUKI_TLS_DATE: return _("The server's certificate has expired or is not yet valid.");
    case CIUKI_TLS_PROTOCOL: return _("The server does not support TLS 1.2 with a cipher this computer offers.");
    default: return _("The secure connection was closed by the server.");
    }
}
static int refuse(const struct mail_tls_wait *w, enum ciuki_tls_error e)
{
    if (w->error && w->error_cap) snprintf(w->error, w->error_cap, "%s", reason(e));
    if (e == CIUKI_TLS_MEMORY) return -ENOMEM;
    if (e == CIUKI_TLS_IO || e == CIUKI_TLS_EOF) return -ECONNRESET;
    return -ECONNABORTED;
}
enum want { WANT_SENT, WANT_DATA };
/* Pumps until the engine has flushed its records (WANT_SENT) or holds
 * plaintext for the caller (WANT_DATA). */
static int run(struct mail_tls *m, int fd, enum want want, const struct mail_tls_wait *w)
{
    for (;;) {
        if (w->cancel && *w->cancel) return -ECANCELED;
        unsigned state = ciuki_tls_state(m->engine);
        if (want == WANT_DATA && (state & BR_SSL_RECVAPP)) return 0;
        if (want == WANT_SENT && (state & BR_SSL_SENDAPP) && !(state & BR_SSL_SENDREC)) return 0;
        size_t budget = 65536;
        enum ciuki_tls_error e = ciuki_tls_pump(m->engine, fd, &budget, NULL);
        if (e) return refuse(w, e);
        if (budget != 65536) continue;
        state = ciuki_tls_state(m->engine);
        if (state & BR_SSL_CLOSED) { int k = ciuki_tls_engine_error(m->engine); return k ? refuse(w, CIUKI_TLS_PROTOCOL) : -ECONNRESET; }
        uint64_t now = mail_now_ms(); if (now >= w->end_ms) return -ETIMEDOUT;
        struct pollfd p = {fd, (short)(state & BR_SSL_SENDREC ? POLLOUT : POLLIN), 0};
        int n = poll(&p, 1, (int)(w->end_ms - now > 100 ? 100 : w->end_ms - now));
        if (n < 0 && errno != EINTR) return -errno;
        if (n > 0 && (p.revents & (POLLERR | POLLNVAL)) && !(p.revents & (POLLIN | POLLOUT | POLLHUP))) return -ECONNRESET;
    }
}
int mail_tls_start(struct mail_tls **out, int fd, const char *host, const struct mail_tls_wait *w)
{
    *out = NULL;
    struct mail_tls *m = calloc(1, sizeof(*m)); if (!m) return -ENOMEM;
    enum ciuki_tls_error e;
    m->engine = ciuki_tls_create(host, NULL, 0, &e);
    if (!m->engine) { free(m); return refuse(w, e); }
    int r = run(m, fd, WANT_SENT, w);
    if (r) { mail_tls_free(m); return r; }
    *out = m; return 0;
}
int mail_tls_send(struct mail_tls *m, int fd, const char *p, size_t n, const struct mail_tls_wait *w)
{
    while (n) {
        size_t room; unsigned char *buffer = ciuki_tls_write(m->engine, &room);
        if (!buffer || !room) { int e = run(m, fd, WANT_SENT, w); if (e) return e; continue; }
        size_t k = n < room ? n : room; memcpy(buffer, p, k); ciuki_tls_write_ack(m->engine, k); p += k; n -= k;
    }
    ciuki_tls_flush(m->engine);
    return run(m, fd, WANT_SENT, w);
}
long mail_tls_recv(struct mail_tls *m, int fd, char *out, size_t cap, const struct mail_tls_wait *w)
{
    int e = run(m, fd, WANT_DATA, w); if (e) return e;
    size_t n; const unsigned char *data = ciuki_tls_read(m->engine, &n);
    if (!data || !n) return -EPROTO;
    if (n > cap) n = cap;
    memcpy(out, data, n); ciuki_tls_read_ack(m->engine, n); return (long)n;
}
int mail_tls_pending(struct mail_tls *m) { size_t n = 0; return m && ciuki_tls_read(m->engine, &n) && n; }
void mail_tls_free(struct mail_tls *m) { if (m) { ciuki_tls_free(m->engine); free(m); } }

int mail_security_for_port(int protocol, unsigned port)
{
    unsigned plain = mail_default_port(protocol, 0);
    return port == plain || (protocol == MAIL_PROTO_SMTP && port == 587) ? MAIL_SECURITY_STARTTLS : MAIL_SECURITY_SSL;
}
unsigned mail_default_port(int protocol, int secure)
{
    static const unsigned ports[4][2] = {{110, 995}, {143, 993}, {25, 465}, {119, 563}};
    return protocol >= 0 && protocol < 4 ? ports[protocol][secure != 0] : 0;
}
