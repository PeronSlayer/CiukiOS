/* NDP file versions (fx-ndis round 15): historical v1-v8 manifest.ndp
 * images with independent seal oracles, read and converted to v9 records
 * (origin, version rules, registry.ndp and ownership binding), v1
 * migration, and the native v9 compact record with its variable tail.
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
static int empty(void *ctx,const struct ndp_reg_object *o,struct ndp_reg_state *s,uint8_t *buffer)
{ (void)ctx;(void)o;memset(s,0,sizeof(*s));s->data=buffer;return 0; }
/* The v2 ownership.ndp (rounds 9-14) holding the claims of a v3 ledger. */
static void ledger_v2(const struct ndp_reg_ledger *l,struct ndp_reg_ledger_v2 *v2)
{
    memset(v2,0,sizeof(*v2));assert(l->count<=NDP_REG_V2_RECORDS);
    v2->version=2;v2->size=sizeof(*v2);v2->count=l->count;v2->uid=l->uid;memcpy(v2->owner,l->owner,32);
    for(unsigned i=0;i<l->count;i++) {
        const struct ndp_reg_change *r=&ndp_reg_ledger_records(l)[i];struct ndp_reg_change_v2 *x=&v2->records[i];
        x->object=r->object;
        for(unsigned k=0;k<2;k++) {
            const struct ndp_reg_slot *from=k?&r->after:&r->before;struct ndp_reg_state_v2 *to=k?&x->after:&x->before;
            assert(from->bytes<=NDP_DATA);
            to->present=from->present;to->type=from->type;to->bytes=from->bytes;memcpy(to->owner,from->owner,32);
            memcpy(to->data,ndp_reg_ledger_pool(l)+from->offset,from->bytes);
        }
    }
    sha256(v2,offsetof(struct ndp_reg_ledger_v2,seal),v2->seal);
}
/* An installed package directory: registry.ndp and ownership.ndp bytes. */
struct package { const uint8_t *registry;size_t registry_bytes;const uint8_t *ledger;size_t ledger_bytes;int tamper,extra,missing; };
static int slice(const uint8_t *data,size_t bytes,uint32_t off,void *out,size_t cap,size_t *got)
{ if(off<bytes) { size_t n=bytes-off;if(n>cap) n=cap;memcpy(out,data+off,n);*got=n; } return 0; }
static int package_read(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    struct package *p=ctx;*got=0;
    if(!strcmp(name,"mini.sys")) return slice((const uint8_t *)"MZ!",3,off,out,cap,got);
    if(!strcmp(name,"registry.ndp")) return slice(p->registry,p->registry_bytes,off,out,cap,got);
    if(!strcmp(name,"ownership.ndp") && !p->missing) {
        slice(p->ledger,p->ledger_bytes,off,out,cap,got);
        if(!off && *got && p->tamper) ((uint8_t *)out)[0]^=1;
        if(off==p->ledger_bytes && p->extra && cap) { *(uint8_t *)out=1;*got=1; }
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
/* Read a file image the way every reader does (ndp_load). */
static struct ndp_manifest *load(const void *image,size_t bytes)
{
    struct input in={image,bytes,17,0};int e=0;
    struct ndp_manifest *m=ndp_load_malloc("manifest.ndp",read_bytes,&in,&e);
    assert(m?!e:e<0);
    return m;
}
/* Independent historical oracle: SHA-256 of the v1 prefix up to the seal,
 * then the file from the v1 length on. */
static void oracle_seal(struct ndp_manifest_v7 *L)
{
    struct sha256_ctx hash;sha256_init(&hash);sha256_update(&hash,L,48056);
    if(L->size>48088) sha256_update(&hash,(const uint8_t *)L+48088,L->size-48088);
    sha256_final(&hash,L->seal);
}
static int loads(struct ndp_manifest_v7 *L)
{ oracle_seal(L);struct ndp_manifest *m=load(L,L->size);int ok=m!=NULL;free(m);return ok; }
static void origin_of(const struct ndp_manifest *r,const struct ndp_manifest_v7 *L)
{
    assert(r && r->version==NDP_VERSION && r->origin.version==L->version && r->origin.manifest_bytes==L->size &&
           !memcmp(r->origin.seal,L->seal,32) && ndp_manifest_valid(r) && ndp_rules(r)==L->version);
    assert(r->enabled==L->enabled && r->file_count==L->file_count && !strcmp(r->package,L->package) &&
           !memcmp(r->files,L->files,sizeof(r->files)) && r->parameter_count==L->parameter_count);
    /* Round 27: every v1-v8 package was a Net-class miniport's. */
    assert(!strcmp(r->class_name,"Net") && !strcmp(r->class_guid,NDP_NET_CLASS_GUID) && !r->tail.kind);
}
/* fx-ndis round 27 (lead decision 5): the v9 file of a v10 record (the
 * header without class_name/class_guid, every byte but the seal sealed)
 * converts with origin 9, its kind, media and tail kept, and the class its
 * kind implies: Net for a miniport or child package, none for a bus
 * package (v9 did not keep the INF's class). */
static uint8_t *v9_image(const struct ndp_manifest *m,size_t *bytes)
{
    const size_t prefix=NDP_V9_PREFIX_BYTES,tail=m->size-sizeof(*m);
    *bytes=NDP_V9_HEADER_BYTES+tail;
    uint8_t *image=calloc(1,*bytes);assert(image);
    memcpy(image,m,prefix);
    uint32_t version=9,size=(uint32_t)*bytes;memcpy(image,&version,4);memcpy(image+4,&size,4);
    memcpy(image+prefix+sizeof(struct ndp_origin),&m->tail,sizeof(m->tail));
    memcpy(image+NDP_V9_HEADER_BYTES,NDP_TAIL(m),tail);
    const size_t seal=offsetof(struct ndp_manifest,seal);
    struct sha256_ctx hash;sha256_init(&hash);sha256_update(&hash,image,seal);sha256_update(&hash,image+seal+32,*bytes-seal-32);
    sha256_final(&hash,image+seal);
    return image;
}
static void v9_files(const struct ndp_manifest *m)
{
    size_t bytes;uint8_t *image=v9_image(m,&bytes);
    struct ndp_manifest *r=load(image,bytes);
    assert(r && r->version==NDP_VERSION && r->origin.version==9 && r->origin.manifest_bytes==bytes && ndp_rules(r)==9 &&
           r->size==m->size && !memcmp(r->origin.seal,image+offsetof(struct ndp_manifest,seal),32) &&
           !strcmp(r->class_name,"Net") && !strcmp(r->class_guid,NDP_NET_CLASS_GUID) &&
           !memcmp(NDP_TAIL(r),NDP_TAIL(m),m->size-sizeof(*m)) && r->parameter_count==m->parameter_count &&
           ndp_disk_manifest_bytes(r)==bytes && ndp_disk_registry_bytes(r)==ndp_registry_bytes(m));
    uint8_t digest[32];sha256(NDP_TAIL(m),ndp_registry_bytes(m),digest);assert(!memcmp(digest,r->origin.registry,32));
    struct ndp_manifest *again=load(image,bytes);assert(again && !memcmp(again,r,r->size));free(again);free(r);
    /* A tampered seal, a v9 file carrying an origin, a short file. */
    image[100]^=1;assert(!load(image,bytes));image[100]^=1;
    image[NDP_V9_PREFIX_BYTES]=8;assert(!load(image,bytes));image[NDP_V9_PREFIX_BYTES]=0;
    assert(!load(image,bytes-4));
    free(image);
    /* A v9 bus package with its media: no class, media and kind kept. */
    struct ndp_manifest *bus=malloc(m->size);assert(bus);memcpy(bus,m,m->size);
    strcpy(bus->media,"D:\\UIU");bus->tail.kind=NDP_KIND_BUS;
    memcpy(bus->class_name,"Bus",4);memcpy(bus->class_guid,"{1A3E09BE-1E45-494B-9174-D7385B45BBF5}",39);ndp_seal(bus);
    assert(ndp_manifest_valid(bus));
    image=v9_image(bus,&bytes);r=load(image,bytes);
    assert(r && r->origin.version==9 && r->tail.kind==NDP_KIND_BUS && !r->class_name[0] && !r->class_guid[0] &&
           !strcmp(r->media,"D:\\UIU") && ndp_manifest_valid(r));
    /* Only a converted v9 bus record may lack its class; a native one not. */
    r->origin=(struct ndp_origin){0};ndp_seal(r);assert(!ndp_manifest_valid(r));
    free(r);free(image);free(bus);
    puts("PASS v9 files: converted with origin 9, kind/media/tail kept, Net class for miniports, none for v9 bus records");
}
/* The native v9 record: compact header, values and effects counted
 * dynamically, data up to NDP_VALUE_MAX, one canonical byte image,
 * registry.ndp the value region; and the v8 file image of the same record. */
static void v10_and_setups(const struct ndp_manifest *);
static void native(void)
{
    assert(sizeof(struct ndp_manifest)==NDP_V10_HEADER_BYTES && NDP_V10_HEADER_BYTES<NDP_V7_BYTES/11);
    struct ndp_manifest *h=calloc(1,sizeof(*h));assert(h);ndp_set_net_class(h);
    h->file_count=1;h->language=0x410;
    strcpy(h->package,"big");strcpy(h->inf,"big.inf");strcpy(h->service,"mini");strcpy(h->files[0].name,"mini.sys");h->files[0].bytes=3;
    /* A package without values is exactly its header (13,952 bytes; a v7
     * record was 162,060). */
    struct ndp_build b={0};struct ndp_manifest *m=NULL;
    assert(!ndp_build_finish(&b,h,&m) && m->size==sizeof(*m) && m->version==NDP_VERSION);
    sha256("MZ!",3,m->files[0].hash);ndp_seal(m);assert(ndp_manifest_valid(m));free(m);m=NULL;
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
        assert(ndp_effect_view_valid(&e,9) && !ndp_build_effect(&b,&e));
    }
    assert(!ndp_build_finish(&b,h,&m));
    assert(m->version==NDP_VERSION && m->size==ndp_build_bytes(&b) && m->parameter_count==603 && m->effect_count==130);
    sha256("MZ!",3,m->files[0].hash);ndp_seal(m);assert(ndp_manifest_valid(m));
    const struct ndp_value_view *v=ndp_value_ref(m,600);
    assert(v && v->bytes==4096 && v->data[4094]=='h' && !v->data[4095]);
    v=ndp_value_ref(m,601);assert(v->bytes==NDP_VALUE_MAX && v->data[NDP_VALUE_MAX-1]==(uint8_t)((NDP_VALUE_MAX-1)*7));
    assert(!ndp_value_ref(m,603) && ndp_effect_ref(m,0)->value.bytes==300 && ndp_effect_ref(m,129)->line==130 && !ndp_effect_ref(m,130));
    /* The record is exactly its extent: read back in odd chunks. */
    struct input in={(const uint8_t *)m,m->size,4093,0};int error=0;
    struct ndp_manifest *r=ndp_load_malloc("manifest.ndp",read_bytes,&in,&error);
    assert(r && !error && r->size==m->size && !memcmp(r,m,m->size) && ndp_manifest_extent(m->size));
    free(r);
    assert(!load(m,m->size-4));
    /* registry.ndp: the value records then the value pool, sliced anywhere. */
    size_t bytes=ndp_registry_bytes(m);const uint8_t *region=ndp_registry_tail(m);
    assert(bytes==603u*sizeof(struct ndp_value)+m->tail.value_pool && region==NDP_TAIL(m));
    assert(ndp_disk_registry_bytes(m)==bytes && ndp_disk_manifest_bytes(m)==m->size);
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
    TAMPER(c->tail.reserved[0]=1);
    TAMPER(memcpy(ndp_test_value_record(c,1)->name,"P0",3));                     /* duplicate identity */
    TAMPER(c->version=8);
    TAMPER(c->files[1].bytes=1);                                                 /* unused file slots are zero */
    TAMPER(c->ownership_bytes=4);                                                /* no ledger without its hash */
    TAMPER(c->origin.version=8);                                                 /* not the v8 file's lengths */
    TAMPER(c->origin.reserved=1;c->origin.version=0);
    TAMPER(memset(c->class_name,0,sizeof(c->class_name)));                      /* round 27: a miniport is Net */
    TAMPER(c->class_guid[1]='a');                                                /* not the canonical form */
    TAMPER(memcpy(c->class_name,"System",7));
    TAMPER(c->class_name[NDP_CLASS_NAME-1]='x');
#undef TAMPER
    /* A manifest.ndp of v9 never carries an origin (it is the file). */
    memcpy(c,m,m->size);c->origin.version=8;c->origin.manifest_bytes=NDP_V7_BYTES+sizeof(struct ndp_tail)+(m->size-sizeof(*m));
    c->origin.registry_bytes=(uint32_t)bytes;ndp_seal(c);assert(ndp_manifest_valid(c) && !load(c,c->size));
    memcpy(c,m,m->size);ndp_seal(c);assert(ndp_manifest_valid(c));
    /* Loading a manifest back into a builder is exact. */
    struct ndp_build again={0};assert(!ndp_build_load(&again,m));
    struct ndp_manifest *m2=NULL;assert(!ndp_build_finish(&again,m,&m2));memcpy(m2->seal,m->seal,32);
    assert(m2->size==m->size && !memcmp(m2,m,m->size));
    /* The record bound: a manifest never exceeds one store record. */
    assert(!ndp_manifest_bytes(NDP_VERSION,NDP_MANIFEST_MAX+4) && ndp_manifest_bytes(NDP_VERSION,NDP_MANIFEST_MAX)==NDP_MANIFEST_MAX &&
           !ndp_manifest_bytes(NDP_VERSION,sizeof(*m)-4) && !ndp_manifest_bytes(NDP_VERSION,sizeof(*m)+2) &&
           !ndp_manifest_bytes(8,m->size) && !ndp_manifest_bytes(9,m->size));
    unsigned added=0;int e=0;
    while(!(e=ndp_build_put(&again,again.count,"adapter/","Huge",NDP_BINARY,big,NDP_VALUE_MAX))) added++;
    assert(e==-E2BIG && added>40 && ndp_build_bytes(&again)<=NDP_MANIFEST_MAX);
    v9_files(m);
    v10_and_setups(m);
    /* The v8 file of the same values and effects: the v7 layout with zero
     * arrays, then this tail verbatim; read into the same tail, origin 8. */
    size_t tail=m->size-sizeof(*m),v8_bytes=NDP_V7_BYTES+sizeof(struct ndp_tail)+tail;
    uint8_t *image=calloc(1,v8_bytes);assert(image);
    struct ndp_manifest_v7 *L=(struct ndp_manifest_v7 *)image;
    ndp_test_legacy_image(L,m,7);
    memset(L->parameters,0,sizeof(L->parameters));memset(L->extra_parameters,0,sizeof(L->extra_parameters));
    memset(L->effects,0,sizeof(L->effects));L->parameter_count=m->parameter_count;L->effect_count=m->effect_count;
    L->version=8;L->size=(uint32_t)v8_bytes;
    memcpy(image+NDP_V7_BYTES,&m->tail,sizeof(m->tail));memcpy(image+NDP_V7_BYTES+sizeof(m->tail),NDP_TAIL(m),tail);
    oracle_seal(L);
    r=load(image,v8_bytes);origin_of(r,L);
    assert(r->size==m->size && !memcmp(NDP_TAIL(r),NDP_TAIL(m),tail) && r->tail.value_pool==m->tail.value_pool &&
           r->origin.registry_bytes==bytes && ndp_disk_registry_bytes(r)==bytes && ndp_disk_manifest_bytes(r)==v8_bytes);
    uint8_t digest[32];sha256(NDP_TAIL(m),bytes,digest);assert(!memcmp(digest,r->origin.registry,32));
    struct ndp_manifest *r2=load(image,v8_bytes);assert(r2 && !memcmp(r2,r,r->size));free(r2);
    free(r);
    L->effects[0].line=1;oracle_seal(L);assert(!load(image,v8_bytes));memset(&L->effects[0],0,sizeof(L->effects[0]));   /* v8 arrays stay zero */
    image[v8_bytes-1]^=1;oracle_seal(L);assert(!load(image,v8_bytes));
    ndp_build_free(&again);ndp_build_free(&b);free(image);free(m2);free(c);free(m);free(big);free(h);
}
/* fx-ndis round 30 (v11): a v10 file is the v11 record without setup
 * records; it converts with origin 10 (its own seal checked on the file).
 * A native v11 record carries RenFiles/UpdateInis/UpdateIniFields records
 * in a third tail region, validated field by field. */
static struct ndp_setup *setup_record_mut(struct ndp_manifest *m,unsigned i)
{ struct ndp_tail_layout l;assert(ndp_tail_layout(m,&l));return (struct ndp_setup *)(uintptr_t)&l.setups[i]; }
static uint8_t *setup_pool_mut(struct ndp_manifest *m)
{ struct ndp_tail_layout l;assert(ndp_tail_layout(m,&l));return (uint8_t *)(uintptr_t)l.setup_pool; }
static void v10_and_setups(const struct ndp_manifest *m)
{
    /* The v10 file of m: the same bytes, version 10, sealed as v10 sealed
     * (every byte but the seal). */
    uint8_t *image=malloc(m->size);assert(image);memcpy(image,m,m->size);
    uint32_t ten=10;memcpy(image,&ten,4);
    const size_t seal=offsetof(struct ndp_manifest,seal);
    struct sha256_ctx hash;sha256_init(&hash);sha256_update(&hash,image,seal);sha256_update(&hash,image+seal+32,m->size-seal-32);
    sha256_final(&hash,image+seal);
    struct ndp_manifest *r=load(image,m->size);
    assert(r && r->version==NDP_VERSION && NDP_VERSION==11 && r->origin.version==10 && ndp_rules(r)==10 &&
           r->origin.manifest_bytes==m->size && ndp_disk_manifest_bytes(r)==m->size && !memcmp(r->origin.seal,image+seal,32) &&
           !memcmp(NDP_TAIL(r),NDP_TAIL(m),m->size-sizeof(*m)) && !ndp_setup_count(r) && !ndp_manifest_file_effects(r));
    uint8_t digest[32];sha256(NDP_TAIL(m),ndp_registry_bytes(m),digest);assert(!memcmp(digest,r->origin.registry,32));
    struct ndp_manifest *again=load(image,m->size);assert(again && !memcmp(again,r,r->size));free(again);
    /* A converted v10 record never holds setup records (v10 had none). */
    struct ndp_manifest *c=malloc(m->size);assert(c);
    memcpy(c,r,r->size);c->tail.setup_count=1;ndp_seal(c);assert(!ndp_manifest_valid(c));free(c);free(r);
    /* A tampered v10 file, one carrying an origin, one with its former
     * reserved bytes set. */
    image[200]^=1;assert(!load(image,m->size));image[200]^=1;
    struct ndp_manifest *v=(struct ndp_manifest *)image;
    v->origin.version=9;assert(!load(image,m->size));v->origin.version=0;
    v->tail.setup_pool=4;assert(!load(image,m->size));v->tail.setup_pool=0;
    { struct ndp_manifest *back=load(image,m->size);assert(back);free(back); }
    free(image);
    /* A native v11 record with one record of each kind. */
    struct ndp_build b={0};assert(!ndp_build_load(&b,m));
    struct ndp_setup_view ren={.kind=NDP_SETUP_RENAME,.dirid=11,.line=3,.inf="big.inf",.section="Ren",.subdir="",.name="chipscpl.cp0",
                               .fields=1,.field={"chipscpl.cpl"}};
    struct ndp_setup_view ini={.kind=NDP_SETUP_INI,.flags=1,.dirid=10,.line=4,.inf="big.inf",.section="Inis",.subdir="",.name="SYSTEM.INI",
                               .fields=3,.field={"386Enh","device=old.386","device=new.386"}};
    struct ndp_setup_view fld={.kind=NDP_SETUP_INI_FIELDS,.flags=NDP_DEST_CLASS_INSTALL|2,.dirid=NDP_DIRID_ABSOLUTE,.line=5,.inf="big.inf",
                               .section="Fields",.subdir="",.name="msdos.sys",.fields=4,.field={"Options","Network","","1"}};
    assert(!ndp_build_setup(&b,&ren) && !ndp_build_setup(&b,&ini) && !ndp_build_setup(&b,&fld));
    struct ndp_setup_view bad=ren;bad.kind=9;assert(ndp_build_setup(&b,&bad)==-EINVAL);
    char *huge=malloc(NDP_SETUP_FIELD_MAX+1);assert(huge);memset(huge,'x',NDP_SETUP_FIELD_MAX);huge[NDP_SETUP_FIELD_MAX]=0;
    bad=ini;bad.field[2]=huge;assert(ndp_build_setup(&b,&bad)==-E2BIG);free(huge);
    struct ndp_manifest *n=NULL;assert(!ndp_build_finish(&b,m,&n));
    n->tail.kind=m->tail.kind;ndp_seal(n);
    assert(ndp_manifest_valid(n) && ndp_setup_count(n)==3 && ndp_manifest_file_effects(n) && n->size==ndp_build_bytes(&b));
    struct ndp_setup_view got;
    assert(ndp_setup_at(n,0,&got) && got.kind==NDP_SETUP_RENAME && !strcmp(got.name,"chipscpl.cp0") && !strcmp(got.field[0],"chipscpl.cpl"));
    assert(ndp_setup_at(n,1,&got) && got.flags==1 && !strcmp(got.field[0],"386Enh") && !strcmp(got.field[2],"device=new.386") && got.line==4);
    assert(ndp_setup_at(n,2,&got) && got.fields==4 && !got.field[2][0] && !strcmp(got.field[3],"1") && !ndp_setup_at(n,3,&got));
    /* Exact through the builder; read back from its file. */
    struct ndp_build b2={0};assert(!ndp_build_load(&b2,n));
    struct ndp_manifest *n2=NULL;assert(!ndp_build_finish(&b2,n,&n2));n2->tail.kind=n->tail.kind;memcpy(n2->seal,n->seal,32);
    assert(n2->size==n->size && !memcmp(n2,n,n->size));free(n2);ndp_build_free(&b2);
    r=load(n,n->size);assert(r && !memcmp(r,n,n->size));free(r);
    /* Each corruption breaks validity even after resealing. */
    c=malloc(n->size);assert(c);
#define TAMPER(code) do { memcpy(c,n,n->size);{code;}ndp_seal(c);assert(!ndp_manifest_valid(c)); } while(0)
    TAMPER(setup_record_mut(c,0)->kind=9);
    TAMPER(setup_record_mut(c,0)->flags=1);                                    /* a rename has no flags */
    TAMPER(setup_record_mut(c,1)->flags=4);                                    /* UpdateInis flags are 0-3 */
    TAMPER(setup_record_mut(c,1)->kind=NDP_SETUP_INI_FIELDS);                  /* three fields, not four */
    TAMPER(setup_record_mut(c,0)->offset+=4);                                  /* not canonical */
    TAMPER(setup_record_mut(c,2)->bytes-=1);                                   /* last field unterminated */
    TAMPER(setup_record_mut(c,0)->dirid=2);                                    /* no CiukiOS folder */
    TAMPER(strcpy(setup_record_mut(c,0)->name,"a*b"));                         /* not a Windows name */
    TAMPER(setup_record_mut(c,0)->name[60]='x');                               /* not NUL padded */
    TAMPER(memcpy(setup_pool_mut(c),"chipscpl.cp0",12));                       /* renamed onto itself */
    TAMPER(setup_pool_mut(c)[setup_record_mut(c,1)->offset]=0);                /* an empty INI section */
    TAMPER(setup_pool_mut(c)[setup_record_mut(c,1)->offset+8]='\r');           /* a line break in a field */
    TAMPER(c->tail.setup_count=4);
    TAMPER(c->tail.setup_pool-=4);
    TAMPER(c->tail.reserved[7]=1);
#undef TAMPER
    free(c);free(n);ndp_build_free(&b);
    puts("PASS v10 files and v11 setup records: v10 converted with origin 10 (seal on the file, no setup records), "
         "RenFiles/UpdateInis/UpdateIniFields records round-trip exactly, fifteen corruptions refused");
}
int main(void)
{
    struct ndp_manifest_v7 *L=calloc(1,sizeof(*L));struct ndp_reg_ledger *l=malloc(NDP_REG_LEDGER_EMPTY);
    uint8_t *registry=malloc(NDP_PARAMS*sizeof(struct ndp_parameter));assert(L && l && registry);
    L->version=1;L->size=NDP_V1_BYTES;L->file_count=1;
    strcpy(L->package,"old");strcpy(L->inf,"old.inf");strcpy(L->service,"mini");strcpy(L->files[0].name,"mini.sys");L->files[0].bytes=3;
    L->parameter_count=1;strcpy(L->parameters[0].key,"adapter/");strcpy(L->parameters[0].name,"Count");
    L->parameters[0].type=NDP_DWORD;L->parameters[0].bytes=4;L->parameters[0].data[0]=5;
    sha256(L,48056,L->seal); /* historical independent v1 oracle */
    struct ndp_manifest *r=load(L,NDP_V1_BYTES);origin_of(r,L);
    assert(!r->effect_count && r->size==sizeof(*r)+sizeof(struct ndp_value)+4);
    const struct ndp_value_view *v=ndp_value_ref(r,0);
    assert(v && !strcmp(v->key,"adapter/") && !strcmp(v->name,"Count") && v->type==NDP_DWORD && v->bytes==4 && v->data[0]==5);
    /* registry.ndp of a v1 package: its in-place records, bound by hash. */
    uint8_t digest[32];sha256(L->parameters,sizeof(L->parameters[0]),digest);
    assert(r->origin.registry_bytes==sizeof(struct ndp_parameter) && !memcmp(r->origin.registry,digest,32));
    uint8_t owner[32]={1};assert(!ndp_reg_migrate_v1(r,123,owner,l,NDP_REG_LEDGER_EMPTY) && !l->count && ndp_reg_ledger_valid(l));
    /* Every reader computes the same record and seal. */
    struct ndp_manifest *again=load(L,NDP_V1_BYTES);assert(again && !memcmp(again,r,r->size));free(again);
    /* A converted record keeps the rules of its version: a v1 record has
     * no effects, no ownership, no language. */
    r->language=0x410;ndp_seal(r);assert(!ndp_manifest_valid(r));r->language=0;ndp_seal(r);assert(ndp_manifest_valid(r));
    free(r);
    /* Historical v2 hashes exactly its prefix/suffix, never a v3 tail. */
    L->version=2;L->size=NDP_V2_BYTES;oracle_seal(L);
    uint8_t old_seal[32];memcpy(old_seal,L->seal,32);ndp_legacy_seal(L,L->size);assert(!memcmp(old_seal,L->seal,32));
    r=load(L,NDP_V2_BYTES);origin_of(r,L);assert(ndp_reg_migrate_v1(r,123,owner,l,NDP_REG_LEDGER_EMPTY));free(r);
    L->parameter_count=NDP_LEGACY_PARAMS+1;assert(!loads(L));L->parameter_count=1;
    L->parameters[0].data[4]=1;oracle_seal(L);r=load(L,NDP_V2_BYTES);assert(r);free(r);L->parameters[0].data[4]=0;   /* bytes past the value are not data */
    /* Historical v3 hashes its complete 192-record prefix, without language. */
    L->version=3;L->size=NDP_V3_BYTES;oracle_seal(L);r=load(L,NDP_V3_BYTES);origin_of(r,L);
    r->language=0x409;ndp_seal(r);assert(!ndp_manifest_valid(r));free(r);
    /* Round 11: v4 keeps its exact 152,576-byte extent and seal; v5 adds the
     * file effects, which a v4 record cannot carry. */
    L->version=4;L->size=NDP_V4_BYTES;L->language=0x410;oracle_seal(L);
    r=load(L,NDP_V4_BYTES);origin_of(r,L);assert(r->language==0x410 && !ndp_manifest_file_effects(r));
    r->destinations[0].dirid=12;ndp_seal(r);assert(!ndp_manifest_valid(r));free(r);
    L->language=0;assert(!loads(L));L->language=0x410;
    L->version=7;L->size=NDP_V7_BYTES;
    L->destinations[0].dirid=12;L->destinations[0].flags=NDP_COPYFLG_NOSKIP;oracle_seal(L);
    r=load(L,NDP_V7_BYTES);origin_of(r,L);assert(ndp_manifest_file_effects(r) && r->destinations[0].dirid==12);free(r);
    /* Round 18: 13 (COMMAND) is a destination; 14 (LDID_CPL) has no folder. */
    const struct { uint32_t dirid,flags; const char *subdir; } bad_dest[]={{14,0,""},{12,NDP_COPYFLG_NODECOMP,""},
        {12,NDP_COPYFLG_NO_OVERWRITE|NDP_COPYFLG_NOSKIP,""},{12,0x80,""},{12,0,"..\\x"},{0,1,""},{0,0,"x"}};
    for(unsigned i=0;i<sizeof(bad_dest)/sizeof(bad_dest[0]);i++) {
        L->destinations[0].dirid=bad_dest[i].dirid;L->destinations[0].flags=bad_dest[i].flags;strcpy(L->destinations[0].subdir,bad_dest[i].subdir);
        assert(!loads(L));
    }
    memset(&L->destinations[0],0,sizeof(L->destinations[0]));
    L->destinations[1].dirid=11;assert(!loads(L));L->destinations[1].dirid=0; /* past file_count */
    L->delete_count=1;L->deletes[0].dirid=10;strcpy(L->deletes[0].name,"old.hlp");L->deletes[0].flags=NDP_DELFLG_IN_USE1;
    assert(loads(L));
    L->deletes[0].flags=2;assert(!loads(L));L->deletes[0].flags=0;
    L->service_delete_count=1;strcpy(L->service_deletes[0].name,"mini");assert(!loads(L)); /* own service */
    strcpy(L->service_deletes[0].name,"other");strcpy(L->service_deletes[0].event_type,"Bogus");assert(!loads(L));
    strcpy(L->service_deletes[0].event_type,"system");assert(loads(L));
    /* Round 12: v5 keeps its exact 159,432-byte extent and seal and its
     * strict destination names; v6 adds long destination names. */
    L->destinations[0].dirid=12;
    L->version=5;L->size=NDP_V5_BYTES;oracle_seal(L);
    r=load(L,NDP_V5_BYTES);origin_of(r,L);
    strcpy(r->destination_names[0],"Long Name.sys");ndp_seal(r);assert(!ndp_manifest_valid(r)); free(r); /* past the v5 extent */
    L->version=7;L->size=NDP_V7_BYTES;strcpy(L->destination_names[0],"Long Name.sys");assert(loads(L));
    strcpy(L->destinations[0].subdir,"Vendor Tools");assert(loads(L));
    L->version=5;L->size=NDP_V5_BYTES;memset(L->destination_names[0],0,64);assert(!loads(L)); /* strict v5 names */
    memset(&L->destinations[0],0,sizeof(L->destinations[0]));
    memset(L->deletes,0,sizeof(L->deletes));memset(L->service_deletes,0,sizeof(L->service_deletes));L->delete_count=L->service_delete_count=0;
    L->version=7;L->size=NDP_V7_BYTES;L->language=0x410;assert(loads(L));
    const uint32_t bad_languages[]={0,0x4090409,0x407,0xffff};
    for(unsigned i=0;i<sizeof(bad_languages)/sizeof(bad_languages[0]);i++) { L->language=bad_languages[i];assert(!loads(L)); }
    L->language=0x410;
    L->parameter_count=NDP_PARAMS;
    for(unsigned i=1;i<NDP_PARAMS;i++) {
        struct ndp_parameter *p=ndp_parameter_mut(L,i);strcpy(p->key,"adapter/");
        snprintf(p->name,sizeof(p->name),"P%u",i);p->type=NDP_DWORD;p->bytes=4;p->data[0]=(uint8_t)i;
    }
    oracle_seal(L);r=load(L,NDP_V7_BYTES);origin_of(r,L);
    /* Independent logical-file oracle: concatenate the two actual arrays. */
    memcpy(registry,L->parameters,sizeof(L->parameters));memcpy(registry+sizeof(L->parameters),L->extra_parameters,sizeof(L->extra_parameters));
    size_t total=NDP_PARAMS*sizeof(struct ndp_parameter);
    sha256(registry,total,digest);assert(r->origin.registry_bytes==total && ndp_disk_registry_bytes(r)==total && !memcmp(digest,r->origin.registry,32));
    for(unsigned i=0;i<NDP_PARAMS;i++) {
        const struct ndp_parameter *p=ndp_parameter_at(L,i);v=ndp_value_ref(r,i);
        assert(v && !strcmp(v->key,p->key) && !strcmp(v->name,p->name) && v->type==p->type && v->bytes==p->bytes && !memcmp(v->data,p->data,p->bytes));
    }
    free(r);
    L->extra_parameters[0]=L->parameters[0];assert(!loads(L));                       /* duplicate identity */
    memcpy(&L->extra_parameters[0],registry+sizeof(L->parameters),sizeof(L->extra_parameters[0]));
    L->parameter_count=NDP_PARAMS+1;assert(!loads(L));L->parameter_count=NDP_PARAMS;
    L->effect_count=1;struct ndp_reg_effect *e=&L->effects[0];
    e->root=NDP_HKLM;e->operation=NDP_REG_SET;e->line=1;strcpy(e->inf,"old.inf");strcpy(e->section,"Global");
    strcpy(e->value.key,"Software\\Model");strcpy(e->value.name,"Name");e->value.type=NDP_STRING;e->value.bytes=2;e->value.data[0]='x';
    sha256("MZ!",3,L->files[0].hash);oracle_seal(L);r=load(L,NDP_V7_BYTES);origin_of(r,L);
    assert(r->effect_count==1 && ndp_effect_ref(r,0)->value.data[0]=='x');
    struct ndp_reg_plan *plan=NULL;
    struct ndp_reg_io io={.read=empty};struct ndp_effect_view view=ndp_reg_effect_view(&L->effects[0]);
    assert(!ndp_reg_prepare(&io,123,owner,NULL,&view,1,&plan));
    /* An installed v7 package bound to the v2 ownership.ndp those versions
     * wrote: the converted record's ledger is that file (its hash, its
     * length), its claims are declared, and every byte is verified. */
    struct ndp_reg_ledger_v2 *v2=malloc(sizeof(*v2));assert(v2);ledger_v2(ndp_reg_plan_ledger(plan),v2);
    free(r);sha256(v2,sizeof(*v2),L->ownership_hash);oracle_seal(L);r=load(L,NDP_V7_BYTES);origin_of(r,L);
    assert(r->ownership_bytes==NDP_REG_LEDGER_V2_BYTES && !ndp_manifest_local_only(r));
    size_t n=ndp_reg_ledger_upgrade_bytes(v2,sizeof(*v2));struct ndp_reg_ledger *up=malloc(n);
    assert(n && up && ndp_reg_ledger_upgrade(v2,sizeof(*v2),up,n) && !ndp_reg_declared(r,up));
    struct package pkg={registry,total,(const uint8_t *)v2,sizeof(*v2),0,0,0};
    assert(ndp_verify(r,&r->device,package_read,&pkg));
    pkg.tamper=1;assert(!ndp_verify(r,&r->device,package_read,&pkg));pkg.tamper=0;
    pkg.extra=1;assert(!ndp_verify(r,&r->device,package_read,&pkg));pkg.extra=0;
    pkg.missing=1;assert(!ndp_verify(r,&r->device,package_read,&pkg));pkg.missing=0;
    registry[sizeof(L->parameters)+123]^=1;assert(!ndp_verify(r,&r->device,package_read,&pkg));   /* the file its version wrote */
    registry[sizeof(L->parameters)+123]^=1;
    pkg.registry_bytes--;assert(!ndp_verify(r,&r->device,package_read,&pkg));pkg.registry_bytes++;
    strcpy(ndp_test_effect_record(r,0)->value.name,"Different");ndp_seal(r);assert(ndp_reg_declared(r,up));
    /* A converted record is never bound to a new (v3) ledger. */
    struct ndp_manifest *rebound=load(L,NDP_V7_BYTES);assert(rebound);
    assert(!ndp_reg_bind(rebound,ndp_reg_plan_ledger(plan)) && !ndp_manifest_valid(rebound));
    free(rebound);free(up);free(v2);free(r);free(plan);
    memset(L->ownership_hash,0,32);
    /* Bounded, exact reads. */
    L->effects[0].value.data[0]='y';r=load(L,NDP_V7_BYTES);assert(!r);L->effects[0].value.data[0]='x';
    assert(!load(L,NDP_V7_BYTES-1));
    uint8_t *extra=calloc(1,NDP_V7_BYTES+1);assert(extra);memcpy(extra,L,NDP_V7_BYTES);assert(!load(extra,NDP_V7_BYTES+1));
    struct input in={(const uint8_t *)L,NDP_V7_BYTES,17,1};int error=0;
    assert(!ndp_load_malloc("manifest.ndp",read_bytes,&in,&error) && error);
    L->size=0xffffffff;assert(!load(L,NDP_V7_BYTES));
    L->size=NDP_V7_BYTES;L->version=77;assert(!load(L,NDP_V7_BYTES));
    L->version=1;L->size=NDP_V1_BYTES;L->parameter_count=1;memset(L->extra_parameters,0,sizeof(L->extra_parameters));
    oracle_seal(L);r=load(L,NDP_V1_BYTES);assert(r && !r->effect_count);free(r);   /* the v1 file ends before effect_count */
    /* The in-memory form is never read as a file of another version. */
    assert(!ndp_upgrade_bytes(L,NDP_V1_BYTES,NDP_V1_BYTES));
    free(registry);free(extra);free(l);free(L);
    native();
    puts("PASS NDP versions: historical v1-v8 seals (independent oracle) read and converted to v11 records (origin, version rules, registry.ndp hash, fixed ownership ledger, Net class), v5/v6 destination rules, 192 records, migration, bounded reads; v10 compact record (14,284-byte header, setup class) with variable tail, v9 files converted");return 0;
}
