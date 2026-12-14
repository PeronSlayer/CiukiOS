/* SPDX-License-Identifier: MIT
 * Real BearSSL chain/name/time verification through the existing TLS port. */
#include "sdk/netsurf/port/tls.c"
#include <assert.h>
bool ciuki_host_clock_rtc(void) { return true; }
int main(int argc,char **argv)
{
    assert(argc==2);char path[1024];
    struct ciuki_trust_cert *ca=malloc(sizeof(*ca));assert(ca);
    snprintf(path,sizeof(path),"%s/ca.pem",argv[1]);assert(!ciuki_trust_read(path,ca));
    const struct { const char *leaf; unsigned expected; } cases[]={
        {"valid",0},{"wrong",BR_ERR_X509_BAD_SERVER_NAME},{"expired",BR_ERR_X509_EXPIRED},
        {"future",BR_ERR_X509_EXPIRED},{"self",BR_ERR_X509_NOT_TRUSTED}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        snprintf(path,sizeof(path),"%s/%s.der",argv[1],cases[i].leaf);
        unsigned char der[16384];FILE *f=fopen(path,"rb");assert(f);
        size_t n=fread(der,1,sizeof(der),f);assert(n && n<sizeof(der) && !ferror(f));fclose(f);
        enum ciuki_tls_error error;struct ciuki_tls *t=ciuki_tls_create("fixture.example",&ca->anchor,1,&error);assert(t && !error);
        chain_start(&t->proxy.vtable,"fixture.example");cert_start(&t->proxy.vtable,(uint32_t)n);
        cert_append(&t->proxy.vtable,der,n);cert_end(&t->proxy.vtable);
        unsigned e=chain_end(&t->proxy.vtable);assert(e==cases[i].expected);
        ciuki_tls_free(t);
    }
    free(ca);puts("PASS logupload real TLS verifier: valid CA chain, wrong hostname, expired, future and untrusted certificates");return 0;
}
