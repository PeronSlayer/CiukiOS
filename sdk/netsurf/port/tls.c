/* BearSSL's generic engine on the native nonblocking sockets. SPDX-License-Identifier: MIT */
#include "tls.h"
#include "l10n.h"
#include "anchors.h"
#include "trust_store.h"
#include "client_identity.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef CIUKI_HOST
/* The host clock has no CiukiOS provenance. Fixtures must provide the native
 * uname result explicitly; an ordinary host run fails closed. */
bool ciuki_host_clock_rtc(void) __attribute__((weak));
#else
#include <sys/utsname.h>
#endif
int getentropy(void *,size_t);
/* Optional browser test inputs: invalidate RTC provenance, return an entropy
 * syscall failure, or change verifier time. Production checks own all verdicts.
 * Normal boots have no armed controller; standalone TLS harnesses need none. */
#ifdef CIUKI_TLS_NO_TEST_HOOKS
/* Programs without the browser's test controller (Mail and News) link no
 * hook at all: the SDK checker refuses undefined weak symbols. */
static void (*const ciuki_test_tls_clock_source)(uint32_t *)=0;
static int (*const ciuki_test_getentropy)(void *,size_t)=0;
static void (*const ciuki_test_tls_time)(uint32_t *,uint32_t *)=0;
#else
void ciuki_test_tls_clock_source(uint32_t *) __attribute__((weak));
int ciuki_test_getentropy(void *,size_t) __attribute__((weak));
void ciuki_test_tls_time(uint32_t *,uint32_t *) __attribute__((weak));
#endif
struct cert_proxy { const br_x509_class *vtable;struct ciuki_tls *owner; };
struct ciuki_tls {
    struct ciuki_identity *identity;
    struct ciuki_trust_cert *roots[CIUKI_TRUST_MAX];
    br_x509_trust_anchor *anchors;
    unsigned root_count;
    struct ciuki_trust_cert *intermediates[CIUKI_TRUST_MAX];
    unsigned intermediate_count;
    br_ssl_client_context client;
    br_x509_minimal_context x509;
    struct cert_proxy proxy;
    unsigned char io[BR_SSL_BUFSIZE_BIDI];
    unsigned char der[32768];
    struct ciuki_tls_cert certs[10];
    size_t der_bytes,expected;
    unsigned depth;
    bool cert_overflow;
    unsigned input_header;
    size_t input_left;
    size_t output_left;
    unsigned char output_type;
    bool handshake_done;
};
static struct ciuki_tls *owner(const br_x509_class **v) { return ((struct cert_proxy *)v)->owner; }
static void chain_start(const br_x509_class **v,const char *host)
{ struct ciuki_tls *t=owner(v);t->der_bytes=0;t->depth=0;t->cert_overflow=false;t->x509.vtable->start_chain(&t->x509.vtable,host); }
static void cert_start(const br_x509_class **v,uint32_t n)
{
    struct ciuki_tls *t=owner(v);t->expected=n;
    if(t->depth==10 || n>sizeof(t->der)-t->der_bytes)t->cert_overflow=true;
    if(!t->cert_overflow)t->certs[t->depth]=(struct ciuki_tls_cert){t->der_bytes,0};
    t->x509.vtable->start_cert(&t->x509.vtable,n);
}
static void cert_append(const br_x509_class **v,const unsigned char *s,size_t n)
{
    struct ciuki_tls *t=owner(v);
    if(n>t->expected)t->cert_overflow=true;else t->expected-=n;
    if(!t->cert_overflow){memcpy(t->der+t->der_bytes,s,n);t->der_bytes+=n;t->certs[t->depth].bytes+=n;}
    t->x509.vtable->append(&t->x509.vtable,s,n);
}
static void cert_end(const br_x509_class **v)
{ struct ciuki_tls *t=owner(v);if(t->expected)t->cert_overflow=true;if(!t->cert_overflow)t->depth++;t->x509.vtable->end_cert(&t->x509.vtable); }
static unsigned chain_end(const br_x509_class **v)
{
    struct ciuki_tls *t=owner(v);unsigned used=0;
    if(!t->cert_overflow && t->depth) {
        const struct ciuki_tls_cert *last=&t->certs[t->depth-1];
        const unsigned char *der=t->der+last->offset;size_t bytes=last->bytes;
        for(unsigned depth=0;depth<CIUKI_TRUST_MAX;depth++) {
            const unsigned char *issuer;size_t issuer_bytes;
            if(!ciuki_trust_issuer(der,bytes,&issuer,&issuer_bytes))break;
            unsigned i;for(i=0;i<t->intermediate_count;i++) {
                struct ciuki_trust_cert *c=t->intermediates[i];
                if(!(used&(1u<<i)) && c->dn_bytes==issuer_bytes && !memcmp(c->dn,issuer,issuer_bytes) &&
                    !(bytes==c->bytes && !memcmp(der,c->der,bytes)) &&
                    ciuki_trust_signed_by(der,bytes,c,t->x509.days,t->x509.seconds))break;
            }
            if(i==t->intermediate_count)break;
            struct ciuki_trust_cert *c=t->intermediates[i];used|=1u<<i;
            t->x509.vtable->start_cert(&t->x509.vtable,(uint32_t)c->bytes);
            t->x509.vtable->append(&t->x509.vtable,c->der,c->bytes);t->x509.vtable->end_cert(&t->x509.vtable);
            der=c->der;bytes=c->bytes;
        }
    }
    unsigned r=t->x509.vtable->end_chain(&t->x509.vtable);return t->cert_overflow?BR_ERR_X509_LIMIT_EXCEEDED:r;
}
static const br_x509_pkey *chain_key(const br_x509_class *const *v,unsigned *uses)
{ struct ciuki_tls *t=((const struct cert_proxy *)v)->owner;return t->x509.vtable->get_pkey((const br_x509_class *const *)&t->x509.vtable,uses); }
static const br_x509_class proxy_class={sizeof(struct cert_proxy),chain_start,cert_start,cert_append,cert_end,chain_end,chain_key};
static void erase(void *buffer,size_t bytes)
{ volatile unsigned char *p=buffer;while(bytes--)*p++=0; }
static enum ciuki_tls_error tls_error(int e)
{
    if(e==BR_ERR_X509_BAD_SERVER_NAME)return CIUKI_TLS_HOST;
    if(e==BR_ERR_X509_EXPIRED)return CIUKI_TLS_DATE;
    if(e>=BR_ERR_X509_INVALID_VALUE && e<=BR_ERR_X509_NOT_TRUSTED)return CIUKI_TLS_CERT;
    return CIUKI_TLS_PROTOCOL;
}
bool ciuki_tls_clock(uint32_t *days,uint32_t *seconds)
{
#ifdef CIUKI_HOST
    uint32_t source=ciuki_host_clock_rtc && ciuki_host_clock_rtc()?1:0;
#else
    struct utsname info;
    /* proc/clock.c selects source 1 only for a qualified, valid RTC sample;
     * source 0 is the build epoch, even when its date looks recent. */
    if(uname(&info))return false;
    uint32_t source=info.realtime_source;
#endif
    if(ciuki_test_tls_clock_source)ciuki_test_tls_clock_source(&source);
    if(source!=1)return false;
    struct timespec now;
    if(clock_gettime(CLOCK_REALTIME,&now) || now.tv_sec<1767225600LL || now.tv_sec>253402300799LL)return false;
    *days=(uint32_t)(now.tv_sec/86400+719528);*seconds=(uint32_t)(now.tv_sec%86400);return true;
}
/* machine (fx-updatedist round 3): the pinned anchors plus the machine
 * trust store (ciuki_trust_machine_path) and its intermediates; never the
 * user's personal roots, intermediates or identity. */
static struct ciuki_tls *tls_create(const char *host,const br_x509_trust_anchor *anchors,size_t count,
                                    enum ciuki_tls_error *error,bool client_identity,bool machine)
{
    uint32_t days,seconds;struct in_addr numeric;
    *error=CIUKI_TLS_CLOCK;
    if(!ciuki_tls_clock(&days,&seconds))return NULL;
    if(ciuki_test_tls_time)ciuki_test_tls_time(&days,&seconds);
    *error=CIUKI_TLS_HOST;if(inet_pton(AF_INET,host,&numeric)==1)return NULL;
    /* A fresh kernel seed is mandatory for each connection, before reset can
     * generate ClientHello. Never wait on the browser thread or let BearSSL's
     * optional OS seeder bypass a failed syscall. Erase even partial output. */
    unsigned char seed[32]={0};*error=CIUKI_TLS_ENTROPY;
    int entropy_result=ciuki_test_getentropy?ciuki_test_getentropy(seed,sizeof(seed)):getentropy(seed,sizeof(seed));
    if(entropy_result){
        if(errno==EAGAIN)*error=CIUKI_TLS_NOT_READY;
        erase(seed,sizeof(seed));return NULL;
    }
    struct ciuki_tls *t=calloc(1,sizeof(*t));
    if(t){
        if(!anchors) {
            char root[256];int e=0;
            if(!(machine ? ciuki_trust_machine_path(root) : ciuki_trust_path(root,0)))e=ciuki_trust_load(root,t->roots,&t->root_count);
            /* A missing profile has no personal trust. A malformed existing
             * store refuses the handshake instead of accepting a partial set. */
            if(e) { ciuki_tls_free(t);erase(seed,sizeof(seed));*error=CIUKI_TLS_CERT;return NULL; }
            if(t->root_count) {
                t->anchors=malloc((CIUKI_ANCHOR_COUNT+t->root_count)*sizeof(*t->anchors));
                if(!t->anchors) { ciuki_tls_free(t);erase(seed,sizeof(seed));*error=CIUKI_TLS_MEMORY;return NULL; }
                memcpy(t->anchors,ciuki_anchors,sizeof(ciuki_anchors));
                for(unsigned i=0;i<t->root_count;i++)t->anchors[CIUKI_ANCHOR_COUNT+i]=t->roots[i]->anchor;
                anchors=t->anchors;count=CIUKI_ANCHOR_COUNT+t->root_count;
            }
        }
        char chain_root[256],chain_directory[512];int chain_error=0;
        if(!(machine ? ciuki_trust_machine_path(chain_root) : ciuki_trust_path(chain_root,0))) {
            if(snprintf(chain_directory,sizeof(chain_directory),"%s/Intermediate",chain_root)>=(int)sizeof(chain_directory))chain_error=-ENAMETOOLONG;
            else chain_error=ciuki_trust_load_kind(chain_directory,t->intermediates,&t->intermediate_count,1);
        }
        if(chain_error) {ciuki_tls_free(t);erase(seed,sizeof(seed));*error=CIUKI_TLS_CERT;return NULL;}
        static const uint16_t suites[]={BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
            BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256};
        br_ssl_client_init_full(&t->client,&t->x509,anchors?anchors:ciuki_anchors,anchors?count:CIUKI_ANCHOR_COUNT);
        char identity_root[256];
        /* Reporting clients must not disclose a browser identity outside
         * their scrubbed archive, even when the peer requests a certificate. */
        int identity_error=!client_identity || machine || ciuki_trust_path(identity_root,0) ? 0 : ciuki_identity_load(identity_root,host,&t->identity);
        if(identity_error) {ciuki_tls_free(t);erase(seed,sizeof(seed));*error=CIUKI_TLS_CERT;return NULL;}
        if(t->identity) {
            struct ciuki_identity *id=t->identity;
            if(ciuki_identity_complete(id,t->intermediates,t->intermediate_count,days,seconds)) {ciuki_tls_free(t);erase(seed,sizeof(seed));*error=CIUKI_TLS_CERT;return NULL;}
            if(id->key_type==BR_KEYTYPE_RSA)br_ssl_client_set_single_rsa(&t->client,id->chain,id->count,
                br_skey_decoder_get_rsa(&id->key),br_rsa_pkcs1_sign_get_default());
            else br_ssl_client_set_single_ec(&t->client,id->chain,id->count,br_skey_decoder_get_ec(&id->key),
                BR_KEYTYPE_SIGN,BR_KEYTYPE_EC,br_ec_get_default(),br_ecdsa_sign_asn1_get_default());
            /* Only the parsed key/chain must survive the handshake. */
            ciuki_identity_erase(id->pem,sizeof(id->pem));
        }
        br_ssl_engine_set_all_flags(&t->client.eng,BR_OPT_NO_RENEGOTIATION);
        br_ssl_engine_set_versions(&t->client.eng,BR_TLS12,BR_TLS12);
        br_ssl_engine_set_suites(&t->client.eng,suites,sizeof(suites)/sizeof(*suites));
        br_ssl_engine_set_buffer(&t->client.eng,t->io,sizeof(t->io),1);
        br_ssl_engine_inject_entropy(&t->client.eng,seed,sizeof(seed));
        br_x509_minimal_set_time(&t->x509,days,seconds);
        t->proxy.vtable=&proxy_class;t->proxy.owner=t;
        br_ssl_engine_set_x509(&t->client.eng,&t->proxy.vtable);
        *error=CIUKI_TLS_PROTOCOL;
        if(!br_ssl_client_reset(&t->client,host,0)){ciuki_tls_free(t);t=NULL;}
        else *error=CIUKI_TLS_OK;
    } else *error=CIUKI_TLS_MEMORY;
    erase(seed,sizeof(seed));
    return t;
}
struct ciuki_tls *ciuki_tls_create(const char *host,const br_x509_trust_anchor *anchors,size_t count,enum ciuki_tls_error *error)
{ return tls_create(host,anchors,count,error,true,false); }
struct ciuki_tls *ciuki_tls_create_anonymous(const char *host,const br_x509_trust_anchor *anchors,size_t count,enum ciuki_tls_error *error)
{ return tls_create(host,anchors,count,error,false,false); }
struct ciuki_tls *ciuki_tls_create_system(const char *host,enum ciuki_tls_error *error)
{ return tls_create(host,NULL,0,error,false,true); }
void ciuki_tls_free(struct ciuki_tls *t)
{ if(t){ciuki_identity_free(t->identity);for(unsigned i=0;i<t->root_count;i++)free(t->roots[i]);for(unsigned i=0;i<t->intermediate_count;i++)free(t->intermediates[i]);free(t->anchors);volatile unsigned char *p=(void *)t;for(size_t i=0;i<sizeof(*t);i++)p[i]=0;free(t);} }
unsigned ciuki_tls_state(struct ciuki_tls *t) { return br_ssl_engine_current_state(&t->client.eng); }
int ciuki_tls_engine_error(struct ciuki_tls *t) { return br_ssl_engine_last_error(&t->client.eng); }
/* Track only TLS record boundaries (RFC 5246 section 6.2.3). BearSSL owns
 * validation/decryption; recvrec may consume a partial header or ciphertext
 * without exposing RECVAPP. Do this before ack can overwrite the input. */
static void record_input(struct ciuki_tls *t,const unsigned char *p,size_t n)
{
    while(n){
        if(t->input_header<5){
            unsigned char byte=*p++;n--;
            if(t->input_header>=3)t->input_left=(t->input_left<<8)|byte;
            if(++t->input_header<5)continue;
        }
        size_t count=n<t->input_left?n:t->input_left;
        t->input_left-=count;p+=count;n-=count;
        if(!t->input_left)t->input_header=0;
    }
}
bool ciuki_tls_pending_input(struct ciuki_tls *t)
{ return t->input_header!=0 || (ciuki_tls_state(t)&BR_SSL_RECVAPP)!=0; }
/* No ciphertext is held outside BearSSL: unread input stays in the socket,
 * whose POLLIN wakes the UI loop (img41: the fx-chunked read-ahead drained
 * the socket, so buffered records waited for a timer and HTTPS downloads
 * fell from ~400 to ~74 KB/s). */
bool ciuki_tls_buffered(struct ciuki_tls *t) { (void)t; return false; }
enum ciuki_tls_error ciuki_tls_pump(struct ciuki_tls *t,int fd,size_t *budget,bool *transmitted)
{
    bool unexpected=false;
    for(unsigned steps=0;steps<16 && *budget;steps++){
        unsigned state=ciuki_tls_state(t);size_t n;ssize_t r;unsigned char *buffer;
        /* BearSSL's first SENDAPP marks the end of the initial handshake.
         * Subsequent input before this request is sent cannot be its response.
         * Finish at most the current record, allowing a no-renegotiation alert
         * to leave, then fail closed even if BearSSL has no plaintext pending. */
        if(state&BR_SSL_SENDAPP)t->handshake_done=true;
        if(unexpected && !(state&BR_SSL_SENDREC) && !t->input_header)return CIUKI_TLS_PROTOCOL;
        if(state&BR_SSL_CLOSED){int e=br_ssl_engine_last_error(&t->client.eng);return e?tls_error(e):CIUKI_TLS_EOF;}
        if(state&BR_SSL_SENDREC){
            buffer=br_ssl_engine_sendrec_buf(&t->client.eng,&n);
            /* The pinned engine exposes one record at a time. Remember its
             * wire ContentType across partial sends, before ack can advance
             * the engine. Handshake/alert output never sends a request. */
            if(!t->output_left){t->output_left=n;t->output_type=buffer[0];}
            if(unexpected && t->output_type!=21)return CIUKI_TLS_PROTOCOL;
            if(n>*budget)n=*budget;
            r=send(fd,buffer,n,MSG_NOSIGNAL);
            if(r>0){
                if(transmitted && t->output_type==23)*transmitted=true;
                t->output_left-=(size_t)r;br_ssl_engine_sendrec_ack(&t->client.eng,(size_t)r);*budget-=(size_t)r;continue;
            }
        } else if(state&BR_SSL_RECVREC){
            buffer=br_ssl_engine_recvrec_buf(&t->client.eng,&n);if(n>*budget)n=*budget;
            r=recv(fd,buffer,n,0);
            if(r>0){
                if(transmitted && !*transmitted && t->handshake_done)unexpected=true;
                record_input(t,buffer,(size_t)r);br_ssl_engine_recvrec_ack(&t->client.eng,(size_t)r);*budget-=(size_t)r;continue;
            }
            if(!r){errno=ECONNRESET;return CIUKI_TLS_IO;}
        } else return unexpected?CIUKI_TLS_PROTOCOL:CIUKI_TLS_OK;
        if(r<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR))return unexpected?CIUKI_TLS_PROTOCOL:CIUKI_TLS_OK;
        return CIUKI_TLS_IO;
    }
    return unexpected?CIUKI_TLS_PROTOCOL:CIUKI_TLS_OK;
}
const unsigned char *ciuki_tls_read(struct ciuki_tls *t,size_t *n) { return br_ssl_engine_recvapp_buf(&t->client.eng,n); }
void ciuki_tls_read_ack(struct ciuki_tls *t,size_t n) { br_ssl_engine_recvapp_ack(&t->client.eng,n); }
unsigned char *ciuki_tls_write(struct ciuki_tls *t,size_t *n) { return br_ssl_engine_sendapp_buf(&t->client.eng,n); }
void ciuki_tls_write_ack(struct ciuki_tls *t,size_t n) { br_ssl_engine_sendapp_ack(&t->client.eng,n); }
void ciuki_tls_flush(struct ciuki_tls *t) { br_ssl_engine_flush(&t->client.eng,0); }
unsigned ciuki_tls_certificates(struct ciuki_tls *t,const unsigned char **der,const struct ciuki_tls_cert **certs)
{ *der=t->der;*certs=t->certs;return t->depth; }
const char *ciuki_tls_message(enum ciuki_tls_error e)
{
    static const char *const text[]={"", N_("Unable to allocate TLS connection."),
        N_("HTTPS requires a qualified RTC clock and a correct date (2026 or later). Please set the system clock."),
        N_("HTTPS is unavailable: secure system entropy is not available."),
        N_("TLS certificate hostname verification failed (numeric HTTPS hosts are unsupported)."),
        N_("TLS certificate validation failed: untrusted, malformed, or unsupported certificate."),
        N_("TLS certificate has expired or is not yet valid."),
        N_("TLS protocol failed. This browser requires TLS 1.2."),N_("TLS connection closed or was truncated."),
        N_("TLS connection closed or was truncated."),N_("Secure connections are not ready yet.")};
    return e?_(text[e]):text[e];
}
const char *ciuki_tls_describe(enum ciuki_tls_error e,char *buffer,size_t bytes)
{
    if(e!=CIUKI_TLS_NOT_READY)return ciuki_tls_message(e);
    struct timespec now;
    const char *message=ciuki_tls_message(e);
    if(clock_gettime(CLOCK_MONOTONIC,&now) || now.tv_sec<0)
        snprintf(buffer,bytes,_("%s Estimated wait unavailable. Reload to retry."),message);
    else if(now.tv_sec<60)
        snprintf(buffer,bytes,_("%s Estimated initial wait remaining: up to %u seconds. Reload to retry."),message,60-(unsigned)now.tv_sec);
    else snprintf(buffer,bytes,_("%s The initial one-minute estimate has elapsed; readiness is not guaranteed. Reload to retry."),message);
    return buffer;
}
