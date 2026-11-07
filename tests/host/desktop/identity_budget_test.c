/* Import resource policy with actual, merely observed BearSSL HMAC calls.
 * SPDX-License-Identifier: MIT */
#include <bearssl.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned hmac_calls;
static void observe_hmac(br_hmac_context *ctx,const br_hmac_key_context *key,size_t bytes)
{ hmac_calls++;br_hmac_init(ctx,key,bytes); }
#define br_hmac_init observe_hmac
#ifndef CIUKI_IDENTITY_SOURCE
#define CIUKI_IDENTITY_SOURCE "../../../sdk/netsurf/port/client_identity.h"
#endif
#include CIUKI_IDENTITY_SOURCE
#undef br_hmac_init
static unsigned char input[4096];
static struct ciuki_asn read_input(const char *root,const char *name)
{
    char path[512];assert(snprintf(path,sizeof(path),"%s/%s",root,name)<(int)sizeof(path));FILE *f=fopen(path,"rb");assert(f);
    size_t n=fread(input,1,sizeof(input),f);assert(!ferror(f) && fgetc(f)==EOF && !fclose(f));return (struct ciuki_asn){input,n};
}
int main(int argc,char **argv)
{
    assert(argc==3);struct ciuki_identity *id=calloc(1,sizeof(*id));assert(id);const char *mode=argv[2];
    if(!strcmp(mode,"cipher")) {
        struct ciuki_asn algorithm=read_input(argv[1],"algorithm.bin");unsigned char one=0,*plain=NULL;size_t bytes=0;
#ifdef CIUKI_IMPORT_WORK_LIMIT
        int e=ciuki_import_decrypt(id,algorithm,(struct ciuki_asn){&one,1},"pw",&plain,&bytes);
#else
        int e=ciuki_import_decrypt(algorithm,(struct ciuki_asn){&one,1},"pw",&plain,&bytes);
#endif
        assert(e==-EINVAL && !hmac_calls && "malformed_cipher_rejected_before_kdf");assert(!plain);
    } else if(!strcmp(mode,"duplicate") || !strcmp(mode,"nested")) {
        struct ciuki_asn bags=read_input(argv[1],!strcmp(mode,"nested")?"nested.der":"duplicate.der");
        int e=ciuki_import_bags(id,bags,"pw");assert(e==-EINVAL && !hmac_calls && "duplicate_private_key_refused_before_kdf");
    } else if(!strcmp(mode,"budget")) {
        unsigned char output[32];const unsigned char salt[]={1,2,3};
#ifdef CIUKI_IMPORT_WORK_LIMIT
        _Static_assert(CIUKI_IMPORT_KDF_ROUNDS==1000000u,"retain 1M transfer compatibility");
        assert(CIUKI_IMPORT_WORK_LIMIT>=7000000u);id->import_work=CIUKI_IMPORT_WORK_LIMIT-4;
        int e=ciuki_import_pbkdf(id,&br_sha256_vtable,"pw",(struct ciuki_asn){salt,sizeof(salt)},5,output,sizeof(output));
#else
        int e=ciuki_import_pbkdf(&br_sha256_vtable,"pw",(struct ciuki_asn){salt,sizeof(salt)},5,output,sizeof(output));
#endif
        assert(e==-EOVERFLOW && !hmac_calls && "aggregate_budget_refused_before_kdf");
#ifdef CIUKI_IMPORT_WORK_LIMIT
        id->import_work=0;
        assert(!ciuki_import_pbkdf(id,&br_sha256_vtable,"pw",(struct ciuki_asn){salt,sizeof(salt)},3,output,sizeof(output)));
        assert(!ciuki_import_p12kdf(id,&br_sha1_vtable,"pw",(struct ciuki_asn){salt,sizeof(salt)},2,1,output,24));
        assert(id->import_work==7 && hmac_calls==3); /* 3 PBKDF2 + 2x2 P12 output-block rounds */
#endif
    } else if(!strcmp(mode,"crosssafe")) {
        struct ciuki_asn file=read_input(argv[1],"two-safes.p12");int e=ciuki_import_pfx(id,file,"pw");
        assert(e==-EINVAL && hmac_calls==1 && "authenticated_safes_share_duplicate_key_budget");
    } else {
        assert(!strcmp(mode,"million"));char path[512];assert(snprintf(path,sizeof(path),"%s/million.p12",argv[1])<(int)sizeof(path));
        assert(!ciuki_identity_read_password(path,id,"pw"));assert(id->count==1);
#ifdef CIUKI_IMPORT_WORK_LIMIT
        assert(id->import_work>=3000000 && id->import_work<CIUKI_IMPORT_WORK_LIMIT && id->import_keys==1);
#endif
    }
    ciuki_identity_free(id);printf("PASS encrypted import resource policy: %s\n",mode);fflush(stdout);return 0;
}
