/* Original v1 prefix, streamed reads, migration and v2 extensions.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/reg_effects.h"
#include "ndp_views.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct input { const uint8_t *data;size_t bytes,chunk;int excess; };
static int empty(void *ctx,const struct ndp_reg_object *o,struct ndp_reg_state *s)
{ (void)ctx;(void)o;memset(s,0,sizeof(*s));return 0; }
struct package { struct ndp_manifest *manifest;struct ndp_reg_ledger *ledger;int tamper,extra,missing;uint8_t *registry; };
static int package_read(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    struct package *p=ctx;*got=0;
    if(!strcmp(name,"mini.sys")) { if(off<3) { size_t n=3-off;if(n>cap)n=cap;memcpy(out,&"MZ!"[off],n);*got=n; }return 0; }
    if(!strcmp(name,"registry.ndp")) { size_t n=p->manifest->parameter_count*sizeof(p->manifest->parameters[0]);
        if(off<n) { n-=off;if(n>cap)n=cap;memcpy(out,p->registry+off,n);*got=n; }return 0; }
    if(!strcmp(name,"ownership.ndp") && !p->missing) {
        if(off<sizeof(*p->ledger)) { size_t n=sizeof(*p->ledger)-off;if(n>cap)n=cap;
            memcpy(out,(const uint8_t *)p->ledger+off,n);*got=n;if(!off && p->tamper) ((uint8_t *)out)[0]^=1; }
        else if(off==sizeof(*p->ledger) && p->extra && cap) { *(uint8_t *)out=1;*got=1; }
        return 0;
    }
    return -1;
}
static int read_bytes(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    struct input *s=ctx;assert(!strcmp(name,"manifest.ndp"));*got=0;
    if(s->excess) { *got=cap+1;return 0; }
    if(off<s->bytes) { size_t n=s->bytes-off;if(n>cap)n=cap;if(n>s->chunk)n=s->chunk;memcpy(out,s->data+off,n);*got=n; }
    return 0;
}
/* fx-ndis round 14 (lead decision 6): NDP v8, the v7 header with a
 * variable tail: values and effects counted dynamically, data up to
 * NDP_VALUE_MAX, one canonical byte image, registry.ndp the value region. */
static void v8(void)
{
    struct ndp_manifest *h=calloc(1,sizeof(*h));assert(h);
    h->version=7;h->size=NDP_V7_BYTES;h->file_count=1;h->language=0x410;
    strcpy(h->package,"big");strcpy(h->inf,"big.inf");strcpy(h->service,"mini");strcpy(h->files[0].name,"mini.sys");h->files[0].bytes=3;
    struct ndp_build b={0};
    /* 600 values (the v7 bound was 192), a 4,096-character string (Microsoft:
     * an INF string is at most 4,096 characters with its NUL), a 64 KiB
     * binary value, and a private key. */
    char name[64];uint8_t *big=malloc(NDP_VALUE_MAX);assert(big);
    for(unsigned i=0;i<600;i++) {
        uint8_t v[4]={(uint8_t)i,(uint8_t)(i>>8),0,0};snprintf(name,sizeof(name),"P%u",i);
        assert(!ndp_build_put(&b,b.count,"adapter/",name,NDP_DWORD,v,4));
    }
    memset(big,'h',4095);big[4095]=0;assert(!ndp_build_put(&b,b.count,"adapter/Ndi\\Params\\X","MiniHelp",NDP_STRING,big,4096));
    for(unsigned i=0;i<NDP_VALUE_MAX;i++) big[i]=(uint8_t)(i*7);
    assert(!ndp_build_put(&b,b.count,"adapter/","Blob",NDP_BINARY,big,NDP_VALUE_MAX));
    assert(ndp_build_put(&b,b.count,"adapter/","TooBig",NDP_BINARY,big,NDP_VALUE_MAX+1)==-E2BIG);
    assert(!ndp_build_put(&b,b.count,"adapter/Empty","",NDP_PRIVATE_KEY,NULL,0));
    /* 130 effects (the v7 bound was 96), one with a 300-byte value. */
    for(unsigned i=0;i<130;i++) {
        snprintf(name,sizeof(name),"E%u",i);memset(big,'e',299);big[299]=0;
        struct ndp_effect_view e={NDP_HKLM,NDP_REG_SET,0,i+1,"big.inf","Global",{"Software\\Big",name,NDP_STRING,i?2u:300u,big}};
        if(i) big[1]=0;
        assert(ndp_effect_view_valid(&e,8) && !ndp_build_effect(&b,&e));
    }
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,h,&m));
    assert(m->version==8 && m->size==ndp_build_bytes(&b) && m->parameter_count==603 && m->effect_count==130);
    sha256("MZ!",3,m->files[0].hash);ndp_seal(m);assert(ndp_manifest_valid(m));
    const struct ndp_value_view *v=ndp_value_ref(m,600);
    assert(v && v->bytes==4096 && v->data[4094]=='h' && !v->data[4095]);
    v=ndp_value_ref(m,601);assert(v->bytes==NDP_VALUE_MAX && v->data[NDP_VALUE_MAX-1]==(uint8_t)((NDP_VALUE_MAX-1)*7));
    assert(!ndp_value_ref(m,603) && ndp_effect_ref(m,0)->value.bytes==300 && ndp_effect_ref(m,129)->line==130 && !ndp_effect_ref(m,130));
    /* The record is exactly its extent: read back in odd chunks, and the
     * size word bounds the allocation. */
    struct input in={(const uint8_t *)m,m->size,4093,0};
    assert(ndp_read_size("manifest.ndp",read_bytes,&in)==m->size && ndp_manifest_extent(m->size));
    struct ndp_manifest *r=malloc(m->size);assert(r);
    assert(ndp_read_manifest_into(r,m->size,"manifest.ndp",read_bytes,&in) && !memcmp(r,m,m->size));
    assert(!ndp_read_manifest_into(r,m->size-4,"manifest.ndp",read_bytes,&in));
    assert(!ndp_read_manifest(r,"manifest.ndp",read_bytes,&in));   /* a v7-sized holder never takes v8 */
    /* registry.ndp: the value records then the value pool, sliced anywhere. */
    size_t bytes=ndp_registry_bytes(m);const uint8_t *region=ndp_registry_tail(m);
    assert(bytes==603u*sizeof(struct ndp_value)+((const struct ndp_tail *)NDP_TAIL(m))->value_pool && region);
    uint8_t part[777];
    for(size_t off=0;off<bytes;off+=4099) { size_t n=bytes-off<sizeof(part)?bytes-off:sizeof(part);
        assert(ndp_registry_copy(m,off,part,n) && !memcmp(part,region+off,n)); }
    assert(!ndp_registry_copy(m,bytes-1,part,2) && ndp_registry_copy(m,bytes,NULL,0));
    /* Corruption: each breaks validity even after resealing. */
    struct ndp_manifest *c=malloc(m->size);assert(c);
#define TAMPER(code) do { memcpy(c,m,m->size);{code;}ndp_seal(c);assert(!ndp_manifest_valid(c)); } while(0)
    TAMPER(ndp_test_value_record(c,5)->offset+=4);                               /* not canonical */
    TAMPER(ndp_test_value_record(c,5)->reserved=1);
    TAMPER(ndp_test_value_data(c,600)[4095]='x');                                /* string without NUL */
    TAMPER(ndp_test_effect_record(c,3)->value.bytes=5);                          /* pool no longer exact */
    TAMPER(ndp_test_value_data(c,602)[0]=0;ndp_test_value_data(c,0)[4]=1);       /* padding byte of a DWORD */
    TAMPER(c->parameter_count=604);
    TAMPER(c->effect_count=131);
    TAMPER(c->size-=4);
    TAMPER(((struct ndp_tail *)NDP_TAIL_MUT(c))->reserved[0]=1);
    TAMPER(c->parameters[0].type=NDP_DWORD);                                     /* in-place arrays stay zero */
    TAMPER(c->effects[0].line=1);
    TAMPER(memcpy(ndp_test_value_record(c,1)->name,"P0",3));                     /* duplicate identity */
    TAMPER(c->version=7);
#undef TAMPER
    memcpy(c,m,m->size);ndp_seal(c);assert(ndp_manifest_valid(c));
    /* Loading a manifest of any version back into a builder is exact. */
    struct ndp_build again={0};assert(!ndp_build_load(&again,m));
    struct ndp_manifest *m2=NULL;assert(!ndp_build_finish(&again,m,&m2));memcpy(m2->seal,m->seal,32);
    assert(m2->size==m->size && !memcmp(m2,m,m->size));
    /* The record bound: a manifest never exceeds one store record. */
    assert(!ndp_manifest_bytes(8,NDP_MANIFEST_MAX+4) && ndp_manifest_bytes(8,NDP_MANIFEST_MAX)==NDP_MANIFEST_MAX &&
           !ndp_manifest_bytes(8,NDP_V7_BYTES) && !ndp_manifest_bytes(8,NDP_V7_BYTES+34));
    unsigned added=0;int e=0;
    while(!(e=ndp_build_put(&again,again.count,"adapter/","Huge",NDP_BINARY,big,NDP_VALUE_MAX))) added++;
    assert(e==-E2BIG && added>40 && ndp_build_bytes(&again)<=NDP_MANIFEST_MAX);
    ndp_build_free(&again);ndp_build_free(&b);free(m2);free(c);free(r);free(m);free(big);free(h);
}
int main(void)
{
    struct ndp_manifest *m=calloc(1,sizeof(*m)),*read=malloc(sizeof(*read));
    struct ndp_reg_ledger *l=malloc(sizeof(*l));assert(m && read && l);
    m->version=1;m->size=NDP_V1_BYTES;m->file_count=1;
    strcpy(m->package,"old");strcpy(m->inf,"old.inf");strcpy(m->service,"mini");strcpy(m->files[0].name,"mini.sys");m->files[0].bytes=3;
    m->parameter_count=1;strcpy(m->parameters[0].key,"adapter/");strcpy(m->parameters[0].name,"Count");
    m->parameters[0].type=NDP_DWORD;m->parameters[0].bytes=4;m->parameters[0].data[0]=5;
    sha256(m,48056,m->seal); /* historical independent v1 oracle */
    struct input in={(const uint8_t *)m,NDP_V1_BYTES,17,0};
    memset(read,0xa5,sizeof(*read));assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));
    assert(read->version==1 && !read->effect_count && ndp_manifest_valid(read));
    assert(!memcmp(m,read,sizeof(*m)));
    uint8_t owner[32]={1};assert(!ndp_reg_migrate_v1(read,123,owner,l) && !l->count && ndp_reg_ledger_valid(l));
    assert(read->parameter_count==1 && read->parameters[0].data[0]==5);
    /* Historical v2 hashes exactly its prefix/suffix, never a v3 tail. */
    m->version=2;m->size=NDP_V2_BYTES;
    struct sha256_ctx hash;sha256_init(&hash);sha256_update(&hash,m,48056);
    sha256_update(&hash,(const uint8_t *)m+48088,108796-48088);sha256_final(&hash,m->seal);
    in.bytes=NDP_V2_BYTES;assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in) && !memcmp(m,read,sizeof(*m)));
    uint8_t old_seal[32];memcpy(old_seal,m->seal,32);ndp_seal(m);assert(!memcmp(old_seal,m->seal,32));
    m->extra_parameters[0].data[0]=1;assert(!ndp_manifest_valid(m));m->extra_parameters[0].data[0]=0;
    m->parameter_count=NDP_LEGACY_PARAMS+1;ndp_seal(m);assert(!ndp_manifest_valid(m));m->parameter_count=1;
    /* Historical v3 hashes its complete 192-record prefix, without language. */
    m->version=3;m->size=NDP_V3_BYTES;
    sha256_init(&hash);sha256_update(&hash,m,48056);
    sha256_update(&hash,(const uint8_t *)m+48088,152572-48088);sha256_final(&hash,m->seal);
    in.bytes=NDP_V3_BYTES;assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in) && !memcmp(m,read,sizeof(*m)));
    memcpy(old_seal,m->seal,32);ndp_seal(m);assert(!memcmp(old_seal,m->seal,32));
    m->language=0x409;assert(!ndp_manifest_valid(m));m->language=0;
    /* Updating an old private package changes the schema without inventing
     * claims over same-spelling global keys, service entries or files. */
    /* Round 11: v4 keeps its exact 152,576-byte extent and seal; v5 adds the
     * file effects, which a v4 record cannot carry. */
    m->version=4;m->size=NDP_V4_BYTES;m->language=0x410;
    sha256_init(&hash);sha256_update(&hash,m,48056);
    sha256_update(&hash,(const uint8_t *)m+48088,NDP_V4_BYTES-48088);sha256_final(&hash,m->seal);
    in.bytes=NDP_V4_BYTES;assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in) && !memcmp(m,read,sizeof(*m)));
    assert(!ndp_manifest_file_effects(m));
    m->destinations[0].dirid=12;ndp_seal(m);assert(!ndp_manifest_valid(m));m->destinations[0].dirid=0;
    m->version=7;m->size=sizeof(*m);m->language=0x410;
    m->destinations[0].dirid=12;m->destinations[0].flags=NDP_COPYFLG_NOSKIP;ndp_seal(m);
    assert(ndp_manifest_valid(m) && ndp_manifest_file_effects(m));
    const struct { uint32_t dirid,flags; const char *subdir; } bad_dest[]={{13,0,""},{12,NDP_COPYFLG_NODECOMP,""},
        {12,NDP_COPYFLG_NO_OVERWRITE|NDP_COPYFLG_NOSKIP,""},{12,0x80,""},{12,0,"..\\x"},{0,1,""},{0,0,"x"}};
    for(unsigned i=0;i<sizeof(bad_dest)/sizeof(bad_dest[0]);i++) {
        m->destinations[0].dirid=bad_dest[i].dirid;m->destinations[0].flags=bad_dest[i].flags;strcpy(m->destinations[0].subdir,bad_dest[i].subdir);
        ndp_seal(m);assert(!ndp_manifest_valid(m));
    }
    memset(&m->destinations[0],0,sizeof(m->destinations[0]));
    m->destinations[1].dirid=11;ndp_seal(m);assert(!ndp_manifest_valid(m));m->destinations[1].dirid=0; /* past file_count */
    m->delete_count=1;m->deletes[0].dirid=10;strcpy(m->deletes[0].name,"old.hlp");m->deletes[0].flags=NDP_DELFLG_IN_USE1;ndp_seal(m);
    assert(ndp_manifest_valid(m) && ndp_manifest_file_effects(m));
    m->deletes[0].flags=2;ndp_seal(m);assert(!ndp_manifest_valid(m));m->deletes[0].flags=0;
    m->service_delete_count=1;strcpy(m->service_deletes[0].name,"mini");ndp_seal(m);assert(!ndp_manifest_valid(m)); /* own service */
    strcpy(m->service_deletes[0].name,"other");strcpy(m->service_deletes[0].event_type,"Bogus");ndp_seal(m);assert(!ndp_manifest_valid(m));
    strcpy(m->service_deletes[0].event_type,"system");ndp_seal(m);assert(ndp_manifest_valid(m));
    /* Round 12: v5 keeps its exact 159,432-byte extent and seal and its
     * strict destination names; v6 adds long destination names. */
    m->destinations[0].dirid=12;
    m->version=5;m->size=NDP_V5_BYTES;
    sha256_init(&hash);sha256_update(&hash,m,48056);
    sha256_update(&hash,(const uint8_t *)m+48088,NDP_V5_BYTES-48088);sha256_final(&hash,m->seal);
    in.bytes=NDP_V5_BYTES;assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in) && !memcmp(m,read,sizeof(*m)));
    memcpy(old_seal,m->seal,32);ndp_seal(m);assert(!memcmp(old_seal,m->seal,32));
    strcpy(m->destination_names[0],"Long Name.sys");ndp_seal(m);assert(!ndp_manifest_valid(m)); /* past the v5 extent */
    m->version=7;m->size=sizeof(*m);ndp_seal(m);assert(ndp_manifest_valid(m));
    strcpy(m->destinations[0].subdir,"Vendor Tools");ndp_seal(m);assert(ndp_manifest_valid(m));
    m->version=5;m->size=NDP_V5_BYTES;memset(m->destination_names[0],0,64);ndp_seal(m);assert(!ndp_manifest_valid(m));
    memset(&m->destinations[0],0,sizeof(m->destinations[0]));
    memset(m->deletes,0,sizeof(m->deletes));memset(m->service_deletes,0,sizeof(m->service_deletes));m->delete_count=m->service_delete_count=0;
    m->version=7;m->size=sizeof(*m);m->language=0x410;ndp_seal(m);in.bytes=sizeof(*m);
    assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));
    m->language=0x409;assert(!ndp_manifest_valid(m));m->language=0x410;
    const uint32_t bad_languages[]={0,0x4090409,0x407,0xffff};
    for(unsigned i=0;i<sizeof(bad_languages)/sizeof(bad_languages[0]);i++) {
        m->language=bad_languages[i];ndp_seal(m);assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));
    }
    m->language=0x410;ndp_seal(m);
    assert(ndp_reg_migrate_v1(read,123,owner,l));
    m->parameter_count=NDP_PARAMS;
    for(unsigned i=1;i<NDP_PARAMS;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(m,i);strcpy(p->key,"adapter/");
        snprintf(p->name,sizeof(p->name),"P%u",i);p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)i;
    }
    ndp_seal(m);assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in) && !memcmp(m,read,sizeof(*m)));
    uint8_t *registry=malloc(NDP_PARAMS*sizeof(struct ndp_parameter));assert(registry);
    /* Independent logical-file oracle: concatenate the two actual arrays. */
    memcpy(registry,m->parameters,sizeof(m->parameters));memcpy(registry+sizeof(m->parameters),m->extra_parameters,sizeof(m->extra_parameters));
    size_t total=NDP_PARAMS*sizeof(struct ndp_parameter);uint8_t part[512];
    for(size_t offset=0;offset<total;offset+=137) {
        size_t n=total-offset;if(n>sizeof(part)) n=sizeof(part);
        assert(ndp_registry_copy(m,offset,part,n) && !memcmp(part,registry+offset,n));
    }
    memset(part,0x5a,sizeof(part));assert(!ndp_registry_copy(m,total-1,part,2) && part[0]==0x5a);
    assert(ndp_registry_copy(m,total,NULL,0) && !ndp_registry_copy(m,SIZE_MAX,part,1));
    m->extra_parameters[0].data[0]^=1;assert(!ndp_manifest_valid(m));m->extra_parameters[0].data[0]^=1;
    m->extra_parameters[0]=m->parameters[0];ndp_seal(m);assert(!ndp_manifest_valid(m));
    memcpy(&m->extra_parameters[0],registry+sizeof(m->parameters),sizeof(m->extra_parameters[0]));ndp_seal(m);
    m->parameter_count=NDP_PARAMS+1;ndp_seal(m);assert(!ndp_manifest_valid(m));m->parameter_count=NDP_PARAMS;ndp_seal(m);
    m->effect_count=1;struct ndp_reg_effect *e=&m->effects[0];
    e->root=NDP_HKLM;e->operation=NDP_REG_SET;e->line=1;strcpy(e->inf,"old.inf");strcpy(e->section,"Global");
    strcpy(e->value.key,"Software\\Model");strcpy(e->value.name,"Name");e->value.type=NDP_STRING;e->value.bytes=2;e->value.data[0]='x';
    ndp_seal(m);assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));
    struct ndp_reg_plan *plan=calloc(1,sizeof(*plan));assert(plan);
    struct ndp_reg_io io={.read=empty};
    assert(!ndp_reg_prepare(&io,123,owner,NULL,m->effects,m->effect_count,plan));
    sha256("MZ!",3,m->files[0].hash);ndp_seal(m);
    assert(!ndp_reg_bind(m,&plan->owned) && !ndp_manifest_local_only(m));
    struct package pkg={m,&plan->owned,0,0,0,registry};
    assert(ndp_verify(m,&m->device,package_read,&pkg));
    pkg.tamper=1;assert(!ndp_verify(m,&m->device,package_read,&pkg));pkg.tamper=0;
    pkg.extra=1;assert(!ndp_verify(m,&m->device,package_read,&pkg));pkg.extra=0;
    pkg.missing=1;assert(!ndp_verify(m,&m->device,package_read,&pkg));pkg.missing=0;
    strcpy(m->effects[0].value.name,"Different");ndp_seal(m);assert(ndp_reg_bind(m,&plan->owned));
    strcpy(m->effects[0].value.name,"Name");ndp_seal(m);
    registry[sizeof(m->parameters)+123]^=1;assert(!ndp_verify(m,&m->device,package_read,&pkg));
    registry[sizeof(m->parameters)+123]^=1;
    free(plan);
    m->effects[0].value.data[0]='y';assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));m->effects[0].value.data[0]='x';
    in.bytes--;assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));in.bytes++;
    uint8_t *extra=calloc(1,sizeof(*m)+1);assert(extra);memcpy(extra,m,sizeof(*m));in.data=extra;in.bytes++;
    assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));in.data=(const uint8_t *)m;in.bytes--;
    in.excess=1;assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));in.excess=0;
    m->size=0xffffffff;assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));
    m->size=sizeof(*m);m->version=77;assert(!ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));
    m->parameter_count=1;memset(m->extra_parameters,0,sizeof(m->extra_parameters));
    m->version=1;m->size=NDP_V1_BYTES;sha256(m,48056,m->seal);assert(!ndp_manifest_valid(m));
    in.bytes=NDP_V1_BYTES;assert(ndp_read_manifest(read,"manifest.ndp",read_bytes,&in));assert(!read->effect_count);
    free(registry);free(extra);free(l);free(read);free(m);
    v8();
    puts("PASS NDP versions: independent historical v1/v2/v3/v4 seals, v4 captured locale, v5 destination/DelFiles/DelService validation, 192 records, split slices, duplicate/tail/locale corruption, migration and bounded reads; v8 variable tail");return 0;
}
