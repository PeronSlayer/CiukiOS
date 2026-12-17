/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_TLS_H
#define CIUKI_TLS_H
#include <bearssl.h>
#include <stddef.h>
#include <stdbool.h>
enum ciuki_tls_error { CIUKI_TLS_OK,CIUKI_TLS_MEMORY,CIUKI_TLS_CLOCK,CIUKI_TLS_ENTROPY,
    CIUKI_TLS_HOST,CIUKI_TLS_CERT,CIUKI_TLS_DATE,CIUKI_TLS_PROTOCOL,CIUKI_TLS_IO,CIUKI_TLS_EOF,
    CIUKI_TLS_NOT_READY };
struct ciuki_tls_cert { size_t offset,bytes; };
struct ciuki_tls;
bool ciuki_tls_clock(uint32_t *,uint32_t *);
struct ciuki_tls *ciuki_tls_create(const char *,const br_x509_trust_anchor *,size_t,enum ciuki_tls_error *);
/* Private port API for reporting: identical server verification/trust, but
 * never load a personal identity or install a client-certificate handler. */
struct ciuki_tls *ciuki_tls_create_anonymous(const char *,const br_x509_trust_anchor *,size_t,enum ciuki_tls_error *);
/* fx-updatedist round 3: the machine trust store only, as Windows XP's
 * Automatic Updates (LocalSystem, the Local Computer store): the pinned
 * anchors plus the roots and intermediates an administrator installed in
 * C:\SYSTEM\SETTINGS\Trusted Roots (trust_store.h); never a user's personal
 * roots, intermediates or client identity. */
struct ciuki_tls *ciuki_tls_create_system(const char *,enum ciuki_tls_error *);
void ciuki_tls_free(struct ciuki_tls *);
/* Nonblocking record movement: at most *budget bytes, no waits. Set the
 * optional flag only on an application-data record's positive socket send;
 * reject post-handshake input while this request's flag is still false. */
enum ciuki_tls_error ciuki_tls_pump(struct ciuki_tls *,int,size_t *,bool *);
unsigned ciuki_tls_state(struct ciuki_tls *);
int ciuki_tls_engine_error(struct ciuki_tls *);
/* Includes partial ciphertext headers/bodies, even with no readable plaintext. */
bool ciuki_tls_pending_input(struct ciuki_tls *);
/* Ciphertext held outside the engine; always false: unread input stays in
 * the socket so that POLLIN wakes the UI loop. */
bool ciuki_tls_buffered(struct ciuki_tls *);
const unsigned char *ciuki_tls_read(struct ciuki_tls *,size_t *);
void ciuki_tls_read_ack(struct ciuki_tls *,size_t);
unsigned char *ciuki_tls_write(struct ciuki_tls *,size_t *);
void ciuki_tls_write_ack(struct ciuki_tls *,size_t);
void ciuki_tls_flush(struct ciuki_tls *);
/* The DER of the certificates the server presented, as received (also after
 * a refused handshake): *der and certs[0..count-1] (offset, bytes), leaf first. */
unsigned ciuki_tls_certificates(struct ciuki_tls *,const unsigned char **,const struct ciuki_tls_cert **);
const char *ciuki_tls_message(enum ciuki_tls_error);
/* Caller-owned storage keeps concurrent readiness pages independent. */
const char *ciuki_tls_describe(enum ciuki_tls_error,char *,size_t);
#endif
