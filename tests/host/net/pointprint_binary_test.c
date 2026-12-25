/* Authored binary fixtures only. No original-driver execution. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_binary.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int seen;
static int visit(void *ctx,const struct pp_binary_import *i)
{
    (void)ctx;
    printf("IMPORT %u %s %s %u\n",i->dependency,i->module,i->name[0] ? i->name : "-",i->ordinal);
    seen++;
    return 0;
}
static int cancel(void *ctx,const struct pp_binary_import *i)
{ (void)i; return *(int *)ctx; }
static void zero(const void *p,size_t n)
{ const unsigned char *s=p; for (size_t i=0;i<n;i++) assert(!s[i]); }
static void success(struct pp_binary *b)
{
    struct pp_binary_info info; assert(!pp_binary_info(b,&info)); char hash[65]; sha256_hex(info.digest,hash);
    printf("INFO %u %u %u %u %s\n",info.kind,info.modules,info.imports,info.exports,hash);
    seen=0; assert(!pp_binary_imports(b,NULL,visit)); assert((unsigned)seen==info.modules+info.imports);
    for (int e=-ECANCELED;e<=1;e+=ECANCELED+1) {
        int r=pp_binary_imports(b,&e,cancel); assert(r==((info.modules+info.imports) ? e>0 ? -EINVAL : e : 0));
    }
    struct pp_binary_export out;
    const char *names[]={"Enable","enable","Missing","Forward","Data","Constant"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        memset(&out,0xa5,sizeof(out)); int e=pp_binary_export(b,names[i],0,&out);
        if (e) { assert(e==-ENOENT); zero(&out,sizeof(out)); }
        printf("EXPORT %s %d %u %u %s\n",names[i],e,out.kind,out.ordinal,out.forwarder[0] ? out.forwarder : "-");
    }
    for (unsigned i=1;i<=5;i++) {
        memset(&out,0xa5,sizeof(out)); int e=pp_binary_export(b,NULL,i,&out);
        if (e) { assert(e==-ENOENT); zero(&out,sizeof(out)); }
        printf("ORDINAL %u %d %u %u\n",i,e,out.kind,out.ordinal);
    }
    assert(pp_binary_export(b,"Enable",1,&out)==-EINVAL); zero(&out,sizeof(out));
    assert(pp_binary_export(b,NULL,0,&out)==-EINVAL); zero(&out,sizeof(out));
}
int main(int argc,char **argv)
{
    assert(argc==3); FILE *f=fopen(argv[1],"rb"); assert(f);
    assert(!fseek(f,0,SEEK_END)); long length=ftell(f); assert(length>0 && length<=PP_FILE_BYTES);
    rewind(f); unsigned char *bytes=malloc((size_t)length); assert(bytes);
    assert(fread(bytes,1,(size_t)length,f)==(size_t)length && !fclose(f));
    struct pp_binary *b=(void *)1; const char *reason=NULL;
    if (!strcmp(argv[2],"fuzz")) {
        uint32_t state=0x203604; unsigned char *mutated=malloc((size_t)length); assert(mutated);
        for (unsigned trial=0;trial<2048;trial++) {
            memcpy(mutated,bytes,(size_t)length); size_t n=(size_t)length;
            if (trial<(unsigned)length) n=trial;
            else for (unsigned j=0;j<1+trial%8;j++) {
                state=state*1664525+1013904223; size_t at=state%n;
                state=state*1664525+1013904223; mutated[at]=(unsigned char)(state>>24);
            }
            int e=pp_binary_open(mutated,n,&b,&reason); assert(e<=0);
            if (e) assert(!b && reason);
            else { assert(!reason && b); assert(!pp_binary_imports(b,&e,cancel)); pp_binary_close(b); }
        }
        free(mutated); puts("PASS 2048 deterministic malformed binaries");
    } else {
        int e=pp_binary_open(bytes,(size_t)length,&b,&reason), expected=atoi(argv[2]);
        if (e!=expected) { fprintf(stderr,"binary got %d (%s) expected %d\n",e,reason ? reason : "ok",expected); abort(); }
        if (e) assert(!b && reason);
        else {
            struct pp_binary_info info; assert(!pp_binary_info(b,&info)); assert(info.view_bytes);
            struct pp_binary *limited=(void *)1;
            assert(pp_binary_open_limit(bytes,(size_t)length,info.view_bytes-1,&limited,&reason)==-EFBIG && !limited);
            assert(pp_binary_open_limit(bytes,(size_t)length,info.view_bytes,&limited,&reason)==0 && limited && !reason);
            pp_binary_close(limited);
            assert(!reason); memset(bytes,0,(size_t)length); /* view must own the original bytes */
            success(b); pp_binary_close(b);
        }
    }
    struct pp_binary_info info; memset(&info,0xa5,sizeof(info)); assert(pp_binary_info(NULL,&info)==-EINVAL); zero(&info,sizeof(info));
    assert(pp_binary_open(bytes,PP_FILE_BYTES+1,&b,&reason)==-EFBIG && !b);
    pp_binary_close(NULL); free(bytes); return 0;
}
