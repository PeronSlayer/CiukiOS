/* SPDX-License-Identifier: MIT
 * Real BearSSL chain/name/time verification through the existing TLS port. */
#include "sdk/netsurf/port/tls.c"
#include <assert.h>
bool ciuki_host_clock_rtc(void) { return true; }
/* Move real TLS records directly between engines; no sandbox sockets or
 * fake certificate verdicts. Fragment every record to exercise both peers. */
static int move_records(br_ssl_engine_context *from,br_ssl_engine_context *to)
{
    size_t n,room;
    unsigned char *src=br_ssl_engine_sendrec_buf(from,&n);
    unsigned char *dst=br_ssl_engine_recvrec_buf(to,&room);
    if (!src || !dst || !n || !room) return 0;
    if (n>room) n=room;
    if (n>17) n=17;
    memcpy(dst,src,n);br_ssl_engine_sendrec_ack(from,n);br_ssl_engine_recvrec_ack(to,n);
    return 1;
}
static void requested_identity(struct ciuki_tls *t,const struct ciuki_identity *id,const struct ciuki_trust_cert *ca)
{
    br_ssl_server_context *server=calloc(1,sizeof(*server));assert(server);
    unsigned char *io=malloc(BR_SSL_BUFSIZE_BIDI);assert(io);
    br_x509_minimal_context verifier;
    br_ssl_server_init_full_ec(server,id->chain,id->count,BR_KEYTYPE_EC,br_skey_decoder_get_ec(&id->key));
    br_x509_minimal_init_full(&verifier,&ca->anchor,1);
    br_x509_minimal_set_time(&verifier,t->x509.days,t->x509.seconds);
    br_ssl_engine_set_x509(&server->eng,&verifier.vtable);
    br_ssl_server_set_trust_anchor_names_alt(server,&ca->anchor,1);
    br_ssl_engine_add_flags(&server->eng,BR_OPT_TOLERATE_NO_CLIENT_AUTH);
    br_ssl_engine_set_buffer(&server->eng,io,BR_SSL_BUFSIZE_BIDI,1);
    unsigned char seed[32];assert(!getentropy(seed,sizeof(seed)));
    br_ssl_engine_inject_entropy(&server->eng,seed,sizeof(seed));
    assert(br_ssl_server_reset(server));
    unsigned turn;
    for (turn=0;turn<10000;turn++) {
        assert(!(ciuki_tls_state(t)&BR_SSL_CLOSED));
        assert(!(br_ssl_engine_current_state(&server->eng)&BR_SSL_CLOSED));
        if ((ciuki_tls_state(t)&BR_SSL_SENDAPP) && (br_ssl_engine_current_state(&server->eng)&BR_SSL_SENDAPP)) break;
        int moved=move_records(&t->client.eng,&server->eng);
        moved|=move_records(&server->eng,&t->client.eng);
        assert(moved);
    }
    assert(turn<10000 && !verifier.num_certs);
    assert(!t->identity && !t->client.client_auth_vtable);
    free(io);free(server);
}
int main(int argc,char **argv)
{
    assert(argc==2);char path[1024];
    struct ciuki_trust_cert *ca=malloc(sizeof(*ca));assert(ca);
    snprintf(path,sizeof(path),"%s/ca.pem",argv[1]);assert(!ciuki_trust_read(path,ca));
    char root[256];assert(snprintf(root,sizeof(root),"%s/trust",argv[1])<(int)sizeof(root));
    assert(!mkdir(root,0700));assert(!setenv("CIUKI_HOST_TRUST_DIR",root,1));
    assert(!ciuki_trust_install(root,ca));
    struct ciuki_identity *id=calloc(1,sizeof(*id));assert(id);
    snprintf(path,sizeof(path),"%s/identity.pem",argv[1]);assert(!ciuki_identity_read(path,id));
    assert(!ciuki_identity_install(root,"fixture.example",id));
    assert(!ciuki_identity_install(root,"ciukios.com",id));
    enum ciuki_tls_error error;
    struct ciuki_tls *browser=ciuki_tls_create("fixture.example",NULL,0,&error);
    assert(browser && !error && browser->identity && browser->client.client_auth_vtable);
    ciuki_tls_free(browser);
    const struct { const char *leaf; unsigned expected; } cases[]={
        {"valid",0},{"wrong",BR_ERR_X509_BAD_SERVER_NAME},{"expired",BR_ERR_X509_EXPIRED},
        {"future",BR_ERR_X509_EXPIRED},{"self",BR_ERR_X509_NOT_TRUSTED}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        snprintf(path,sizeof(path),"%s/%s.der",argv[1],cases[i].leaf);
        unsigned char der[16384];FILE *f=fopen(path,"rb");assert(f);
        size_t n=fread(der,1,sizeof(der),f);assert(n && n<sizeof(der) && !ferror(f));fclose(f);
        struct ciuki_tls *t=ciuki_tls_create_anonymous("fixture.example",NULL,0,&error);assert(t && !error);
        assert(t->root_count==1 && !t->identity && !t->client.client_auth_vtable);
        chain_start(&t->proxy.vtable,"fixture.example");cert_start(&t->proxy.vtable,(uint32_t)n);
        cert_append(&t->proxy.vtable,der,n);cert_end(&t->proxy.vtable);
        unsigned e=chain_end(&t->proxy.vtable);assert(e==cases[i].expected);
        ciuki_tls_free(t);
    }
    struct ciuki_tls *t=ciuki_tls_create_anonymous("fixture.example",NULL,0,&error);assert(t && !error);
    requested_identity(t,id,ca);ciuki_tls_free(t);
    /* A damaged personal binding must not even be consulted by upload. */
    snprintf(path,sizeof(path),"%s/Personal/ciukios.com.id",root);
    FILE *f=fopen(path,"wb");assert(f);assert(fputs("invalid identity",f)>=0);assert(!fclose(f));
    assert(!ciuki_tls_create("ciukios.com",NULL,0,&error) && error==CIUKI_TLS_CERT);
    t=ciuki_tls_create_anonymous("ciukios.com",NULL,0,&error);assert(t && !error);
    assert(t->root_count==1 && !t->identity && !t->client.client_auth_vtable);ciuki_tls_free(t);
    /* fx-updatedist round 3: CiukiOS Update and Automatic Updates trust the machine store only (the Windows XP
     * Local Computer store): the personal root installed above is never consulted, nor a personal identity. */
    char machine[256];assert(snprintf(machine,sizeof(machine),"%s/machine",argv[1])<(int)sizeof(machine));
    assert(!mkdir(machine,0700));assert(!setenv("CIUKI_HOST_MACHINE_TRUST_DIR",machine,1));
    for(int installed=0;installed<2;installed++) {
        if(installed)assert(!ciuki_trust_install(machine,ca));
        for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
            snprintf(path,sizeof(path),"%s/%s.der",argv[1],cases[i].leaf);
            unsigned char der[16384];FILE *g=fopen(path,"rb");assert(g);
            size_t n=fread(der,1,sizeof(der),g);assert(n && n<sizeof(der) && !ferror(g));fclose(g);
            t=ciuki_tls_create_system("fixture.example",&error);assert(t && !error);
            assert(t->root_count==(unsigned)installed && !t->identity && !t->client.client_auth_vtable);
            chain_start(&t->proxy.vtable,"fixture.example");cert_start(&t->proxy.vtable,(uint32_t)n);
            cert_append(&t->proxy.vtable,der,n);cert_end(&t->proxy.vtable);
            unsigned e=chain_end(&t->proxy.vtable);
            /* without the machine root every chain is untrusted (the personal root does not count); a name or
             * date failure still comes first from the minimal verifier when the chain is otherwise trusted */
            assert(installed ? e==cases[i].expected : (e==BR_ERR_X509_NOT_TRUSTED || e==BR_ERR_X509_BAD_SERVER_NAME ||
                                                       e==BR_ERR_X509_EXPIRED));
            /* the server's certificates stay readable after a failure: the update client's own date check */
            const unsigned char *seen;const struct ciuki_tls_cert *certs;
            assert(ciuki_tls_certificates(t,&seen,&certs)==1 && certs[0].bytes==n && !memcmp(seen+certs[0].offset,der,n));
            ciuki_tls_free(t);
        }
    }
    t=ciuki_tls_create_system("ciukios.com",&error);   /* the damaged personal binding above is not read */
    assert(t && !error && t->root_count==1 && !t->identity && !t->client.client_auth_vtable);ciuki_tls_free(t);
    assert(!unsetenv("CIUKI_HOST_TRUST_DIR"));      /* no personal store at all: the machine store still answers */
    t=ciuki_tls_create_system("fixture.example",&error);assert(t && !error && t->root_count==1);ciuki_tls_free(t);
    ciuki_identity_free(id);free(ca);
    puts("PASS logupload real TLS: system trust, valid chain, wrong hostname, expired/future/untrusted, bound browser identity retained, CertificateRequest gets no client certificate, damaged personal binding ignored; "
         "update machine store: personal roots ignored, machine root trusted, certificates kept after a failure");return 0;
}
