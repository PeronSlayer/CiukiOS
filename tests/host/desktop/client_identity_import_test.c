/* Import formats and historical auxiliary CA consumer against OpenSSL.
 * SPDX-License-Identifier: MIT */
#define main existing_identity_main
#include "client_identity_test.c"
#undef main
static void select_file(const char *base,const char *file,unsigned store,unsigned operation)
{
    q=(struct cp_cert_request){.operation=operation,.store=store,.host="fixture.example"};path(q.path,base,file);
}
static void admit(const char *root)
{
    assert(!cp_cert_run(root,&q,&view));strcpy(q.id,view.candidate.id);q.operation=CP_CERT_IMPORT;
    assert(!cp_cert_run(root,&q,&view));
}
static void remove_identity(const char *root)
{
    q.operation=CP_CERT_REMOVE;assert(!cp_cert_run(root,&q,&view) && !view.count);
}
int main(int argc,char **argv)
{
    assert(argc==2);char root[512];path(root,argv[1],"roots");assert(!mkdir(root,0700));
    assert(!setenv("CIUKI_HOST_TRUST_DIR",root,1));
    select_file(argv[1],"ca.pem",CP_CERT_ROOTS,CP_CERT_PREVIEW);admit(root);
    /* First prove importing an encrypted key, before enabling supplemental
     * chains, so the old admission code has its own failing regression. */
    select_file(argv[1],"encrypted.pem",CP_CERT_PERSONAL,CP_CERT_PREVIEW);strcpy(q.password,"wrong");
    assert(cp_cert_run(root,&q,&view)<0);strcpy(q.password,"woof-secret");
    assert(!cp_cert_run(root,&q,&view));strcpy(q.id,view.candidate.id);q.operation=CP_CERT_IMPORT;
    assert(!cp_cert_run(root,&q,&view));
    /* Neither endpoint sends an intermediate. A trusted root is insufficient. */
    assert(!handshake(argv[1],0));
    select_file(argv[1],"impostor.pem",CP_CERT_INTERMEDIATE,CP_CERT_PREVIEW);admit(root);
    assert(!handshake(argv[1],0));
    select_file(argv[1],"intermediate.pem",CP_CERT_INTERMEDIATE,CP_CERT_PREVIEW);admit(root);
    assert(handshake(argv[1],1));
    select_file(argv[1],"encrypted.pem",CP_CERT_PERSONAL,CP_CERT_READ);assert(!cp_cert_run(root,&q,&view) && view.count==1);
    strcpy(q.id,view.rows[0].id);remove_identity(root);
    const char *const formats[]={"modern.p12","legacy.p12","triple-des.p12","sha1-aes.pem","unordered.pem"};
    for(unsigned i=0;i<sizeof(formats)/sizeof(*formats);i++) {
        select_file(argv[1],formats[i],CP_CERT_PERSONAL,CP_CERT_PREVIEW);strcpy(q.password,"wrong");if(i<4)assert(cp_cert_run(root,&q,&view)<0);
        strcpy(q.password,"woof-secret");admit(root);assert(handshake(argv[1],1));remove_identity(root);
    }
    select_file(argv[1],"tampered.p12",CP_CERT_PERSONAL,CP_CERT_PREVIEW);strcpy(q.password,"woof-secret");assert(cp_cert_run(root,&q,&view)==-EACCES);
    /* An auxiliary CA must never authenticate a chain without a root. */
    select_file(argv[1],"ca.pem",CP_CERT_ROOTS,CP_CERT_READ);assert(!cp_cert_run(root,&q,&view) && view.count==1);
    strcpy(q.id,view.rows[0].id);q.operation=CP_CERT_REMOVE;assert(!cp_cert_run(root,&q,&view));
    select_file(argv[1],"encrypted.pem",CP_CERT_PERSONAL,CP_CERT_PREVIEW);strcpy(q.password,"woof-secret");admit(root);
    assert(!handshake(argv[1],0));
    puts("PASS authenticated modern/legacy PFX and encrypted PKCS8: wrong-password/tamper denial, actual mutual TLS/application bytes, supplemental server/client chains and no CA trust escalation");fflush(stdout);return 0;
}
