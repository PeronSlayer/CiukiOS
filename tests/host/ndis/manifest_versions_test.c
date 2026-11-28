/* Original v1 prefix, streamed reads, migration and v2 extensions.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/reg_effects.h"
#include <ciuki/sha256.h>
#include <assert.h>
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
    m->version=NDP_VERSION;m->size=sizeof(*m);m->language=0x410;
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
    m->version=NDP_VERSION;m->size=sizeof(*m);ndp_seal(m);assert(ndp_manifest_valid(m));
    strcpy(m->destinations[0].subdir,"Vendor Tools");ndp_seal(m);assert(ndp_manifest_valid(m));
    m->version=5;m->size=NDP_V5_BYTES;memset(m->destination_names[0],0,64);ndp_seal(m);assert(!ndp_manifest_valid(m));
    memset(&m->destinations[0],0,sizeof(m->destinations[0]));
    memset(m->deletes,0,sizeof(m->deletes));memset(m->service_deletes,0,sizeof(m->service_deletes));m->delete_count=m->service_delete_count=0;
    m->version=NDP_VERSION;m->size=sizeof(*m);m->language=0x410;ndp_seal(m);in.bytes=sizeof(*m);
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
    free(registry);free(extra);free(l);free(read);free(m);puts("PASS NDP versions: independent historical v1/v2/v3/v4 seals, v4 captured locale, v5 destination/DelFiles/DelService validation, 192 records, split slices, duplicate/tail/locale corruption, migration and bounded reads");return 0;
}
