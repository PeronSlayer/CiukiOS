/* Actual BearSSL client authentication against independent OpenSSL TLS 1.2.
 * SPDX-License-Identifier: MIT */
#include "certificates.h"
#include <assert.h>
#include <fcntl.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <sys/socket.h>
#include <sys/stat.h>
#ifndef CP_TLS_SOURCE
#define CP_TLS_SOURCE "../../../sdk/netsurf/port/tls.c"
#endif
/* The managed host forbids sendto/recvfrom even for AF_UNIX. The fixture
 * supplies equivalent stream I/O; production TLS parsing/signing is intact. */
#include <unistd.h>
static ssize_t transport_send(int fd,const void *p,size_t n,int flags)
{(void)flags;return write(fd,p,n);}
static ssize_t transport_recv(int fd,void *p,size_t n,int flags)
{(void)flags;return read(fd,p,n);}
#define send transport_send
#define recv transport_recv
#include CP_TLS_SOURCE
#undef send
#undef recv
bool ciuki_host_clock_rtc(void) {return true;}
static struct cp_cert_request q;
static struct cp_cert_view view;
static void path(char out[512],const char *base,const char *leaf)
{assert(snprintf(out,512,"%s/%s",base,leaf)<512);}
static int handshake(const char *base,int authenticated)
{
    char cert[512],key[512],ca[512];path(cert,base,"server.pem");path(key,base,"leaf.key");path(ca,base,"ca.pem");
    SSL_CTX *ctx=SSL_CTX_new(TLS_server_method());assert(ctx);
    assert(SSL_CTX_set_min_proto_version(ctx,TLS1_2_VERSION) && SSL_CTX_set_max_proto_version(ctx,TLS1_2_VERSION));
    assert(SSL_CTX_use_certificate_file(ctx,cert,SSL_FILETYPE_PEM)==1 && SSL_CTX_use_PrivateKey_file(ctx,key,SSL_FILETYPE_PEM)==1);
    assert(SSL_CTX_load_verify_locations(ctx,ca,NULL)==1);
    SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER|SSL_VERIFY_FAIL_IF_NO_PEER_CERT,NULL);
    int fd[2];assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fd));
    assert(!fcntl(fd[0],F_SETFL,O_NONBLOCK) && !fcntl(fd[1],F_SETFL,O_NONBLOCK));
    SSL *server=SSL_new(ctx);assert(server && SSL_set_fd(server,fd[1]));SSL_set_accept_state(server);
    enum ciuki_tls_error error;struct ciuki_tls *client=ciuki_tls_create("fixture.example",NULL,0,&error);assert(client);
    int success=0;
    for(unsigned i=0;i<1000;i++) {
        size_t budget=65536;error=ciuki_tls_pump(client,fd[0],&budget,NULL);
        if(error!=CIUKI_TLS_OK) {fprintf(stderr,"TLS client: %u engine=%d errno=%d state=%u\n",error,ciuki_tls_engine_error(client),errno,ciuki_tls_state(client));break;}
        int result=SSL_do_handshake(server);
        if(result==1 && (ciuki_tls_state(client)&BR_SSL_SENDAPP)) {success=1;break;}
        if(result!=1) {int e=SSL_get_error(server,result);if(e!=SSL_ERROR_WANT_READ && e!=SSL_ERROR_WANT_WRITE) {if(authenticated) {fprintf(stderr,"TLS server: %d\n",e);ERR_print_errors_fp(stderr);}else ERR_clear_error();break;}}
    }
    if(success) {
        X509 *peer=SSL_get1_peer_certificate(server);assert(peer && SSL_get_verify_result(server)==X509_V_OK);X509_free(peer);
        size_t n;unsigned char *p=ciuki_tls_write(client,&n);assert(n>=4);memcpy(p,"woof",4);ciuki_tls_write_ack(client,4);ciuki_tls_flush(client);
        char text[4];int got=0;
        for(unsigned i=0;i<100 && got!=4;i++) {
            size_t budget=65536;assert(ciuki_tls_pump(client,fd[0],&budget,NULL)==CIUKI_TLS_OK);
            got=SSL_read(server,text,4);if(got<=0) {int e=SSL_get_error(server,got);assert(e==SSL_ERROR_WANT_READ || e==SSL_ERROR_WANT_WRITE);}
        }
        assert(got==4 && !memcmp(text,"woof",4));
    }
    ciuki_tls_free(client);SSL_free(server);SSL_CTX_free(ctx);close(fd[0]);close(fd[1]);
    assert(success==authenticated);return success;
}
int main(int argc,char **argv)
{
    assert(argc==2);char root[512],identity[512],wrong[512];path(root,argv[1],"roots");path(identity,argv[1],"identity.pem");path(wrong,argv[1],"wrong.pem");
    assert(!mkdir(root,0700));assert(!setenv("CIUKI_HOST_TRUST_DIR",root,1));
    path(q.path,argv[1],"ca.pem");q.operation=CP_CERT_PREVIEW;assert(!cp_cert_run(root,&q,&view));
    strcpy(q.id,view.candidate.id);q.operation=CP_CERT_IMPORT;assert(!cp_cert_run(root,&q,&view));
    assert(!handshake(argv[1],0));
    q=(struct cp_cert_request){.operation=CP_CERT_PREVIEW,.store=CP_CERT_PERSONAL,.host="fixture.example"};strcpy(q.path,identity);
    assert(!cp_cert_run(root,&q,&view));strcpy(q.id,view.candidate.id);
    q.operation=CP_CERT_IMPORT;assert(!cp_cert_run(root,&q,&view) && view.count==1);
    assert(handshake(argv[1],1));
    /* No identity is selected for another host; key/cert mismatch is refused. */
    enum ciuki_tls_error e;struct ciuki_tls *other=ciuki_tls_create("other.example",NULL,0,&e);assert(other);
    assert(!other->client.client_auth_vtable);ciuki_tls_free(other);
    q.operation=CP_CERT_PREVIEW;strcpy(q.path,wrong);assert(cp_cert_run(root,&q,&view)==-EINVAL);
    strcpy(q.path,identity);strcpy(q.host,"../fixture.example");assert(cp_cert_run(root,&q,&view)==-EINVAL);
    q.store=CP_CERT_PEOPLE;path(q.path,argv[1],"leaf.der");q.operation=CP_CERT_PREVIEW;assert(!cp_cert_run(root,&q,&view));
    strcpy(q.id,view.candidate.id);q.operation=CP_CERT_IMPORT;assert(!cp_cert_run(root,&q,&view) && view.count==1);
    q.store=CP_CERT_ROOTS;q.operation=CP_CERT_READ;assert(!cp_cert_run(root,&q,&view) && view.count==1);
    q.store=CP_CERT_PERSONAL;q.operation=CP_CERT_READ;assert(!cp_cert_run(root,&q,&view) && view.count==1);
    strcpy(q.id,view.rows[0].id);q.operation=CP_CERT_REMOVE;assert(!cp_cert_run(root,&q,&view) && !view.count);
    other=ciuki_tls_create("fixture.example",NULL,0,&e);assert(other && !other->client.client_auth_vtable);ciuki_tls_free(other);
    assert(!handshake(argv[1],0));
    puts("PASS mutual TLS: independent OpenSSL requires/verifies real client certificate and application bytes; explicit host binding, key mismatch/path refusal, removal and independent stores");fflush(stdout);return 0;
}
