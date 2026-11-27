/* SPDX-License-Identifier: MIT
 * Mail and News line transport (NW-9), private to apps/mail: one TCP
 * connection, plain or TLS (secure.h), CRLF lines with deadlines, dot
 * blocks and the STARTTLS upgrade shared by POP3, IMAP, SMTP and NNTP. */
#ifndef CIUKI_MAIL_CONN_H
#define CIUKI_MAIL_CONN_H
#include "session.h"
#include "secure.h"
#include <stddef.h>
#include <stdint.h>
struct conn { struct mail_net *net; int fd; size_t at, used; struct mail_tls *tls; char host[128]; char in[4096], line[1024]; };
struct mail_buf { char *data; size_t used, cap; };
void mail_erase(void *p, size_t n);
/* Connects; MAIL_SECURITY_SSL starts TLS before the server's greeting. */
int mail_conn_open(struct conn *, struct mail_net *, const char *host, unsigned port, int security);
/* After the server accepted STLS/STARTTLS: refuses plaintext the server sent
 * after its reply (RFC 3207 section 4.2, RFC 2595 section 3.1), then starts TLS. */
int mail_conn_starttls(struct conn *);
void mail_conn_close(struct conn *);
int mail_conn_send(struct conn *, const char *p, size_t n);
int mail_conn_line(struct conn *);                 /* one line into c->line, without CRLF */
/* fx-mail round 2 (IDLE): 1 when input is waiting (buffered, decrypted or on
 * the socket), 0 after ms without any, or -errno. Never reads. */
int mail_conn_wait(struct conn *, unsigned ms);
/* fx-mail round 3 (IDLE on several accounts): the same for up to 32
 * connections at once (fd < 0 entries are skipped); bit i of *ready is set
 * for each with input or a pending error. 1 when any, 0 after ms, or -errno. */
int mail_conn_wait_any(struct conn *const *, unsigned count, unsigned ms, uint32_t *ready);
int mail_conn_bytes(struct conn *, char *out, size_t n);   /* exactly n raw bytes (IMAP literals) */
int mail_sendf(struct conn *, const char *fmt, ...);
void mail_remember_error(struct conn *);
int mail_put(struct mail_buf *, const char *s, size_t n);
int mail_read_block(struct conn *, struct mail_buf *);
int mail_send_block(struct conn *, const char *m, size_t n);
void mail_progress(struct mail_net *, unsigned done, unsigned total);
#endif
