/* SPDX-License-Identifier: MIT
 * Mail and News secure connections (NW-9): TLS for POP3S/IMAPS/SMTPS/NNTPS
 * (implicit TLS, RFC 8314) and for the STARTTLS upgrades of POP3 (STLS,
 * RFC 2595), IMAP (RFC 3501), SMTP (RFC 3207) and NNTP (RFC 4642). The
 * engine is the browser's BearSSL port (sdk/netsurf/port/tls.c) with the
 * same trust store: the pinned CA anchors, the user's Trusted Roots and
 * intermediate certificates (Internet Properties > Content) and the client
 * certificates installed for a host. */
#ifndef CIUKI_MAIL_SECURE_H
#define CIUKI_MAIL_SECURE_H
#include <stddef.h>
#include <stdint.h>
enum { MAIL_SECURITY_NONE, MAIL_SECURITY_SSL, MAIL_SECURITY_STARTTLS };
struct mail_tls;
struct mail_tls_wait { volatile int *cancel; uint64_t end_ms; char *error; size_t error_cap; };
uint64_t mail_now_ms(void);
/* Handshake on the nonblocking socket fd; 0 and *out, or -errno (TLS
 * refusals are -ECONNABORTED with the reason in wait->error). */
int mail_tls_start(struct mail_tls **out, int fd, const char *host, const struct mail_tls_wait *wait);
int mail_tls_send(struct mail_tls *, int fd, const char *data, size_t length, const struct mail_tls_wait *wait);
/* At least one byte of plaintext, or -errno; never 0. */
long mail_tls_recv(struct mail_tls *, int fd, char *out, size_t capacity, const struct mail_tls_wait *wait);
void mail_tls_free(struct mail_tls *);
int mail_tls_pending(struct mail_tls *);                 /* fx-mail round 2: decrypted bytes not yet read */
/* Port that the "requires a secure connection (SSL)" box selects: the
 * protocol's plain port keeps the connection and upgrades it with STARTTLS,
 * any other port speaks TLS from the first byte. */
int mail_security_for_port(int protocol, unsigned port);
enum { MAIL_PROTO_POP3, MAIL_PROTO_IMAP, MAIL_PROTO_SMTP, MAIL_PROTO_NNTP };
unsigned mail_default_port(int protocol, int secure);
#endif
