/* Authored INF bytes arrive from the independent Python fixture.
 * They are never original driver payloads. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_inf.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct pp_inf_plan plan;
static struct pp_metadata metadata;
static struct pp_manifest manifest;
static struct pp_inf_file manifest_file;
static struct pp_stage stage;
static int live;
static uint64_t now(void *c) { (void)c; return 1; }
static int poll(void *c) { (void)c; return 0; }
static int snapshot(void *c,uint64_t end,struct pp_metadata *m)
{ (void)c; assert(end>1); *m=metadata; return 0; }
static int data(unsigned i,char out[128])
{ assert(i<metadata.count); return snprintf(out,128,"AUTHORED:%s\n",metadata.files[i].name); }
static int open_source(void *c,const char *name,uint64_t end,uint32_t *handle,uint32_t *bytes,uint64_t *generation)
{
    (void)c; assert(end>1 && !live);
    for (unsigned i=0;i<metadata.count;i++) if (!strcmp(name,metadata.files[i].name)) {
        char text[128]; *bytes=(unsigned)data(i,text); *generation=42; *handle=i; live=1; return 0;
    }
    return -ENOENT;
}
static int read_source(void *c,uint32_t handle,uint32_t offset,void *out,unsigned bytes,uint64_t end)
{
    (void)c; assert(live && end>1); char text[128]; unsigned n=(unsigned)data(handle,text);
    assert(offset<=n); if (bytes>n-offset) bytes=n-offset;
    memcpy(out,text+offset,bytes); return (int)bytes;
}
static int inspect(void *c,uint32_t handle,uint64_t end,uint32_t *bytes,uint64_t *generation)
{ (void)c; assert(live && end>1); char text[128]; *bytes=(unsigned)data(handle,text); *generation=42; return 0; }
static int close_source(void *c,uint32_t handle)
{ (void)c; assert(live && handle<metadata.count); live=0; return 0; }
static int begin(void *c) { (void)c; return pp_stage_begin(&stage); }
static int sink_open(void *c,const char *name) { (void)c; return pp_stage_open(&stage,name); }
static int sink_write(void *c,const void *p,unsigned n) { (void)c; return pp_stage_write(&stage,p,n); }
static int finish(void *c) { (void)c; return pp_stage_finish(&stage); }
static int seal(void *c,const struct pp_manifest *m) { (void)c; return pp_stage_seal(&stage,m); }
static void abort_copy(void *c) { (void)c; pp_stage_abort(&stage); }
static void *input(const char *path,size_t *bytes)
{
    FILE *f=fopen(path,"rb"); assert(f);
    assert(!fseek(f,0,SEEK_END)); long n=ftell(f); assert(n>=0 && n<=131072);
    rewind(f); void *p=malloc((size_t)n+1); assert(p);
    assert(fread(p,1,(size_t)n,f)==(size_t)n); assert(!fclose(f)); *bytes=(size_t)n; return p;
}
int main(int argc,char **argv)
{
    assert(argc==7);
    struct pp_inf_input inf={.name="printer.inf"}, layout={.name="layout.inf"};
    inf.bytes=input(argv[1],&inf.size);
    if (strcmp(argv[2],"-")) layout.bytes=input(argv[2],&layout.size);
    if (!strcmp(argv[4],"fuzz")) {
        unsigned char *bytes=malloc(inf.size+1); assert(bytes);
        const void *original=inf.bytes; size_t length=inf.size; uint32_t state=0x203604u;
        for (unsigned trial=0;trial<4096;trial++) {
            memcpy(bytes,original,length); inf.bytes=bytes; inf.size=length;
            if (trial<length) inf.size=trial;
            else for (unsigned j=0;j<1+trial%8;j++) {
                state=state*1664525u+1013904223u; size_t at=state%length;
                state=state*1664525u+1013904223u; bytes[at]=(unsigned char)(state>>24);
            }
            memset(&plan,0xa5,sizeof(plan));
            int e=pp_inf_resolve(&inf,NULL,argv[3],&plan); assert(e<=0);
            if (e) { const unsigned char *p=(const void *)&plan; for (size_t i=0;i<sizeof(plan);i++) assert(!p[i]); }
            else {
                uint8_t digest[32];
                assert(plan.count && plan.count<=PP_FILES && memchr(plan.driver,0,sizeof(plan.driver)));
                assert(!pp_inf_registry_digest(&plan,digest));
            }
        }
        free(bytes); free((void *)original); free((void *)layout.bytes);
        puts("PASS 4096 deterministic malformed INF cases"); return 0;
    }
    int expected=atoi(argv[4]); memset(&plan,0xa5,sizeof(plan));
    int e=pp_inf_resolve(&inf,layout.bytes ? &layout : NULL,argv[3],&plan);
    if (e!=expected) { fprintf(stderr,"resolve got %d expected %d\n",e,expected); abort(); }
    if (e) {
        const unsigned char *p=(const void *)&plan;
        for (size_t i=0;i<sizeof(plan);i++) assert(!p[i]);
    } else {
        char hash[65]; sha256_hex(plan.inf_digest,hash); printf("INF %s\n",hash);
        sha256_hex(plan.layout_digest,hash); printf("LAYOUT %s\n",hash);
        printf("MODEL %s\nSECTION %s\nDRIVER %s\nDATA %s\nCONFIG %s\nHELP %s\nTYPE %s\nCAT %s\nCOUNT %u\n",
            plan.model,plan.section,plan.driver,plan.data,plan.config,plan.help,plan.datatype,plan.catalog,plan.count);
        uint8_t registry[32]; assert(!pp_inf_registry_digest(&plan,registry));
        sha256_hex(registry,hash); printf("REGISTRY %u %s\n",plan.registry_count,hash);
        for (unsigned i=0;i<plan.registry_count;i++) {
            const struct pp_inf_reg *v=&plan.registry[i];
            printf("REG %s|%s|%u|%u|%u|",v->subkey,v->name,v->type,v->flags,v->bytes);
            for (unsigned j=0;j<v->bytes;j++) printf("%02x",v->data[j]);
            printf("\n");
        }
        for (unsigned i=0;i<plan.count;i++) {
            const struct pp_inf_file *f=&plan.files[i];
            printf("FILE %s|%s|%s|%u|%u|%u|%s|%s\n",f->destination,f->source,f->subdir,
                f->disk,f->flags,f->declared_bytes,f->description,f->tag);
            printf("DISK %u|%s\n",f->disk,f->disk_path);
        }
        printf("TABLE %u\n",plan.disk_count);
        for (unsigned i=0;i<plan.disk_count;i++) {
            const struct pp_inf_disk *d=&plan.disks[i];
            printf("DISKENT %u|%s|%s|%s|%s\n",d->id,d->description,d->tag,d->disk_path,d->cabinet);
            struct pp_inf_file r; assert(!pp_inf_disk_file(&plan,i,&r));
            assert(r.disk==d->id && !strcmp(r.tag,d->tag) && !strcmp(r.disk_path,d->disk_path) &&
                !strcmp(r.subdir,d->disk_path) && !strcmp(r.cabinet,d->cabinet) && !r.source[0] && !r.destination[0]);
        }
        assert(pp_inf_disk_file(&plan,plan.disk_count,&manifest_file)==-EINVAL);
        int meta=atoi(argv[5]); memset(&metadata,0xa5,sizeof(metadata));
        e=pp_inf_metadata(&plan,PP_WIN98,"\\\\server\\PRINTER$",&metadata);
        assert(e==meta);
        if (e) {
            const unsigned char *p=(const void *)&metadata;
            for (size_t i=0;i<sizeof(metadata);i++) assert(!p[i]);
        } else {
            assert(!pp_metadata_valid(&metadata));
            if (strcmp(argv[6],"-")) {
                const uint8_t nonce[16]={1,2,3,4}; assert(!pp_stage_init(&stage,argv[6],nonce));
                const struct pp_copy_ops ops={NULL,now,poll,snapshot,open_source,read_source,inspect,close_source,
                    begin,sink_open,sink_write,finish,seal,abort_copy};
                assert(!pp_copy_package(&metadata,&ops,&manifest)); assert(!live && stage.sealed);
                for (unsigned i=0;i<manifest.count;i++) {
                    char text[128]; unsigned n=(unsigned)data(i,text); uint8_t digest[32]; sha256(text,n,digest);
                    assert(manifest.files[i].bytes==n && !memcmp(digest,manifest.files[i].digest,32));
                }
                printf("STAGE %s\n",stage.path); /* Python checks actual bytes before cleanup. */
            }
        }
        /* The bridge must reject forged or truncated in-process plan records,
         * without reading through the fixed strings or leaving partial metadata. */
        plan.registry_count=0;
        memset(plan.files[0].source,'a',sizeof(plan.files[0].source));
        assert(pp_inf_metadata(&plan,PP_WIN98,"\\\\server\\PRINTER$",&metadata)==-EINVAL);
    }
    free((void *)inf.bytes); free((void *)layout.bytes); return 0;
}
