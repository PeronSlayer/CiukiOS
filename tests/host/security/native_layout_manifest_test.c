/* Strict private migration parser and old-agent rejection on identical bytes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/update.h>
#include "native_layout_update.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv)
{
    assert(argc==2); setvbuf(stdout,0,_IONBF,0);
    FILE *f=fopen(argv[1],"rb"); assert(f); assert(!fseek(f,0,SEEK_END));
    long size=ftell(f); assert(size>0 && size<16384); rewind(f);
    size_t n=(size_t)size; char *p=calloc(1,n*2+32); assert(p);
    assert(fread(p,1,n,f)==n); assert(!fclose(f));
    struct nl_migration_request r={0},sentinel={0}; struct update_header old;
    assert(!nl_migration_parse(p,n,&r));
    assert(update_manifest_parse(p,n,&old));
    assert(r.volume==77 && r.accounts==8 && r.owners==20);
    assert(!nl_migration_match(&r,&r));
    struct nl_migration_request changed=r; changed.owners++;
    assert(nl_migration_match(&r,&changed)==-ESTALE);
    for(size_t i=0;i<n;i++) {
        struct nl_migration_request before=sentinel;
        assert(nl_migration_parse(p,i,&sentinel)); assert(!memcmp(&sentinel,&before,sizeof(before)));
    }
    memcpy(p+n,p,n); assert(nl_migration_parse(p,2*n,&sentinel));
    p[n]='\n'; assert(nl_migration_parse(p,n+1,&sentinel)); p[n]=0;
    for(size_t i=0;i<n;i++) if(p[i]=='=') {
        char saved=p[i]; p[i]=':'; assert(nl_migration_parse(p,n,&sentinel)); p[i]=saved;
    }
    char *generation=strstr(p,"account_generation=8"); assert(generation);
    generation[strlen("account_generation=")]='0'; assert(nl_migration_parse(p,n,&sentinel));
    free(p);
    puts("migration parser: exact fields/order/extent, stale bindings, all truncations and old cup=1/2 rejection PASS");
    return 0;
}
