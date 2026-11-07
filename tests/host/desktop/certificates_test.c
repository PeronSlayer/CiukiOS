/* Real certificate store and the production TLS verifier. SPDX-License-Identifier: MIT */
#include "certificates.h"
#include <assert.h>
#include "../../../sdk/netsurf/port/trust_store.h"
#ifndef CP_TLS_SOURCE
#define CP_TLS_SOURCE "../../../sdk/netsurf/port/tls.c"
#endif
#include CP_TLS_SOURCE
bool ciuki_host_clock_rtc(void) { return true; }
static struct cp_cert_request request;
static struct cp_cert_view view;
static void path(char out[512],const char *root,const char *name) { assert(snprintf(out,512,"%s/%s",root,name)<512); }
static unsigned validate(struct ciuki_tls *tls,const char *leaf,const char *host)
{
    FILE *f=fopen(leaf,"rb");assert(f);unsigned char der[4096];size_t n=fread(der,1,sizeof(der),f);assert(n && fgetc(f)==EOF && !fclose(f));
    const br_x509_class **v=&tls->x509.vtable;
    (*v)->start_chain(v,host);(*v)->start_cert(v,(uint32_t)n);(*v)->append(v,der,n);(*v)->end_cert(v);return (*v)->end_chain(v);
}
int main(int argc,char **argv)
{
    assert(argc==2);char root[512],ca[512],leaf[512],exported[512],bad[512];
    path(root,argv[1],"roots");assert(!mkdir(root,0700));assert(!setenv("CIUKI_HOST_TRUST_DIR",root,1));
    path(ca,argv[1],"ca.pem");path(leaf,argv[1],"leaf.der");path(exported,argv[1],"exported.cer");path(bad,argv[1],"invalid.cer");
    enum ciuki_tls_error error;struct ciuki_tls *tls=ciuki_tls_create("fixture.example",NULL,0,&error);assert(tls);
    assert(validate(tls,leaf,"fixture.example")!=0);ciuki_tls_free(tls);
    request=(struct cp_cert_request){.operation=CP_CERT_PREVIEW};strcpy(request.path,ca);
    assert(!cp_cert_run(root,&request,&view));assert(!view.count && !strcmp(view.candidate.name,"Ciuki Test CA"));
    strcpy(request.id,view.candidate.id);request.operation=CP_CERT_IMPORT;
    assert(!cp_cert_run(root,&request,&view) && view.count==1);
    assert(cp_cert_run(root,&request,&view)==-EEXIST);
    tls=ciuki_tls_create("fixture.example",NULL,0,&error);assert(tls);
    assert(validate(tls,leaf,"fixture.example")==0);
    assert(validate(tls,leaf,"wrong.example")!=0);ciuki_tls_free(tls);
    request.operation=CP_CERT_EXPORT;strcpy(request.path,exported);assert(!cp_cert_run(root,&request,&view));
    assert(cp_cert_run(root,&request,&view)==-EEXIST);
    struct ciuki_trust_cert *c=malloc(sizeof(*c));assert(c && !ciuki_trust_read(exported,c) && !strcmp(c->id,request.id));
    FILE *f=fopen(bad,"wb");assert(f && fwrite(c->der,1,c->bytes,f)==c->bytes && fputc(0,f)==0 && !fclose(f));
    assert(ciuki_trust_read(bad,c)==-EINVAL);free(c);
    request.operation=CP_CERT_PREVIEW;strcpy(request.path,leaf);assert(cp_cert_run(root,&request,&view)==-EINVAL); /* end entity is not a CA */
    request.operation=CP_CERT_IMPORT;strcpy(request.path,ca);request.id[0]=request.id[0]=='a' ? 'b' : 'a';
    assert(cp_cert_run(root,&request,&view)==-EAGAIN);
    request.operation=CP_CERT_READ;assert(!cp_cert_run(root,&request,&view) && view.count==1);
    strcpy(request.id,view.rows[0].id);request.operation=CP_CERT_REMOVE;assert(!cp_cert_run(root,&request,&view) && !view.count);
    tls=ciuki_tls_create("fixture.example",NULL,0,&error);assert(tls);
    assert(validate(tls,leaf,"fixture.example")!=0);ciuki_tls_free(tls);
    request.operation=CP_CERT_REMOVE;strcpy(request.id,"../../bad");assert(cp_cert_run(root,&request,&view)==-EINVAL);
    puts("PASS certificates: real TLS default-store denial/import acceptance/hostname rejection/removal denial, DER/PEM, CA-only, identity/stale/duplicate refusal and independent export readback");
}
