/* SPDX-License-Identifier: MIT
 * Control Panel exports/imports actual DER certificates, without a browser. */
#include "../../../apps/control/certificates.h"
#include "../../../sdk/netsurf/port/trust_store.h"
#include <assert.h>
int main(int argc,char **argv)
{
    assert(argc==3);char root[512],path[512];
    assert(snprintf(root,sizeof(root),"%s/trust",argv[1])<(int)sizeof(root));assert(!mkdir(root,0700));
    assert(snprintf(path,sizeof(path),"%s/Certificato città.cer",argv[1])<(int)sizeof(path));
    struct cp_cert_request q={.operation=CP_CERT_PREVIEW,.store=CP_CERT_ROOTS};struct cp_cert_view v;
    assert(strlen(argv[2])<sizeof(q.path));strcpy(q.path,argv[2]);assert(!cp_cert_run(root,&q,&v));
    char id[65];strcpy(id,v.candidate.id);strcpy(q.id,id);q.operation=CP_CERT_IMPORT;assert(!cp_cert_run(root,&q,&v) && v.count==1);
    q.operation=CP_CERT_EXPORT;strcpy(q.path,path);assert(!cp_cert_run(root,&q,&v));
    struct ciuki_trust_cert *original=malloc(sizeof(*original)),*copy=malloc(sizeof(*copy));assert(original && copy);
    assert(!ciuki_trust_read(argv[2],original) && !ciuki_trust_read(path,copy));
    assert(original->bytes==copy->bytes && !memcmp(original->der,copy->der,original->bytes));
    free(original);free(copy);q.operation=CP_CERT_REMOVE;assert(!cp_cert_run(root,&q,&v) && !v.count);
    q.operation=CP_CERT_PREVIEW;assert(!cp_cert_run(root,&q,&v) && !strcmp(v.candidate.id,id));
    q.operation=CP_CERT_IMPORT;assert(!cp_cert_run(root,&q,&v) && v.count==1 && !strcmp(v.rows[0].id,id));
    puts("PASS Control Panel: PEM import/DER export/delete/reimport with exact certificate bytes and identity, accented path");
    fflush(stdout);return 0;
}
