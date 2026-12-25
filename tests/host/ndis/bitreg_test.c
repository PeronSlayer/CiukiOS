/* Authored BitReg selection, ownership, before-image and restart tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "ndp_views.h"
#include "src/kernel/ndis/reg_effects.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char header[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
    /* Deliberately put BitReg before AddReg in the text. */
    "[Card.NTx86]\nCopyFiles=@mini.sys\nBitReg=Bits\nAddReg=Values\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n"
    "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
static char input[16384];static unsigned checks;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"model.inf")) return -ENOENT;
    *bytes=strlen(input);*out=malloc(*bytes);assert(*out);memcpy(*out,input,*bytes);return 0;
}
static int parse(struct dp_plan *p,const char *values,const char *bits)
{
    char reason[160];const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),"%s[Values]\n%s[Bits]\n%s",header,values,bits)<(int)sizeof(input));checks++;
    if(!*values) { char *at=strstr(input,"AddReg=Values\n");assert(at);memmove(at,at+14,strlen(at+14)+1); }
    return dp_parse(p,"model.inf",&d,2,fetch,NULL,reason);
}
static void seal(struct ndp_manifest *m)
{ for(unsigned i=0;i<m->file_count;i++) m->files[i].bytes=1;ndp_seal(m);assert(ndp_manifest_valid(m)); }
static int staged_read(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    const struct ndp_manifest *m=ctx;const void *data;size_t bytes;*got=0;
    if(!strcmp(name,"model.inf")) { data=input;bytes=strlen(input); }
    else if(!strcmp(name,"mini.sys")) { data="M";bytes=1; }
    else if(!strcmp(name,"registry.ndp")) {
        bytes=ndp_registry_bytes(m);
        if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;assert(ndp_registry_copy(m,off,out,*got)); }
        return 0;
    } else return -ENOENT;
    if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;memcpy(out,(const uint8_t *)data+off,*got); }
    return 0;
}
static void staged(struct dp_plan *p)
{
    assert(!parse(p,"HKR,,Bytes,1,00\n","HKR,,Bytes,1,0x80,0\nHKLM,Software\\Model,Bytes,1,0x80,0\n"));
    struct ndp_manifest *m=&p->manifest;char reason[160];
    for(unsigned i=0;i<m->file_count;i++) {
        const char *data=!strcmp(m->files[i].name,"model.inf")?input:"M";
        m->files[i].bytes=(uint32_t)strlen(data);sha256(data,strlen(data),m->files[i].hash);
    }
    ndp_seal(m);assert(ndp_manifest_valid(m));assert(!dp_verify_staged(m,staged_read,m,reason));
    struct ndp_reg_effect original=ndp_test_reg_effect(ndp_effect_ref(m,0));
    for(unsigned i=0;i<6;i++) {
        struct ndp_reg_effect x=original;
        if(i==0) x.value.data[0]^=1;
        if(i==1) x.value.data[1]++;
        if(i==2) x.flags=0;
        if(i==3) x.root=NDP_HKCU;
        if(i==4) x.line++;
        if(i==5) strcpy(x.section,"Unselected");
        ndp_test_effect_store(m,0,&x);
        ndp_seal(m);assert(ndp_manifest_valid(m) && dp_verify_staged(m,staged_read,m,reason));checks++;
    }
    ndp_test_effect_store(m,0,&original);ndp_test_value_data(m,0)[0]^=1;ndp_seal(m);
    assert(ndp_manifest_valid(m) && dp_verify_staged(m,staged_read,m,reason));checks++;
}
static void parser(struct dp_plan *p)
{
    assert(!parse(p,"HKR,Caf\351,Bytes,1,30,ff,10\n",
        "HKR,CAF\311,bYTES,1,0x01,0\nHKR,Caf\351,Bytes,0x4000,0x80,1\nHKR,Caf\351,Bytes,,0x10,2\n"));
    assert(p->manifest.parameter_count==1 && !memcmp((*ndp_value_ref(&p->manifest,0)).data,"\x31\x7f\x00",3));seal(&p->manifest);
    assert(!parse(p,"","HKR,,absent,1,255,255\n"));assert(!p->manifest.parameter_count);
    const char *bad[]={"HKR,,v,1,0x100,0\n","HKR,,v,1,1,256\n","HKR,,v,2,1,0\n",
        "HKR,,v,0x1000,1,0\n","HKR,,v,0x10001,1,0\n","HKR,,v,1,-1,0\n",
        "HKR,,v,1,,0\n","HKR,,v,1,1,\n","HKR,,v,1,0x,0\n","HKR,,v,1,1,0,extra\n",
        "HKR,\\Bad,v,1,1,0\n","HKR,Bad\\..,v,1,1,0\n","HKU,,v,1,1,0\n",
        "HKR,,UpperFilters,1,1,0\n","HKR,,v,1,1,1\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(parse(p,"HKR,,v,1,00\n",bad[i]));
    assert(parse(p,"HKR,,v,0,not-binary\n","HKR,,v,1,1,0\n"));
    const char *roots[]={"HKLM","HKCU","HKCR"};
    for(unsigned r=0;r<3;r++) {
        char line[160];snprintf(line,sizeof(line),"%s,Software\\Model,Bytes,0x4001,0x80,255\n",roots[r]);
        assert(!parse(p,"",line));const struct ndp_effect_view *e=ndp_effect_ref(&p->manifest,0);
        assert(p->manifest.effect_count==1 && e->operation==NDP_REG_BITS && e->flags==NDP_REG_SETBITS &&
            e->value.type==NDP_BINARY && e->value.bytes==2 && e->value.data[0]==128 && e->value.data[1]==255 &&
            !strcmp(e->inf,"model.inf") && !strcmp(e->section,"Bits") && e->line);seal(&p->manifest);
        /* A BitReg declaration in a v2/v3 file is refused (and accepted
         * from v4 on). */
        struct ndp_manifest_v7 *old=malloc(sizeof(*old));assert(old);
        for(unsigned v=2;v<=4;v++) {
            ndp_test_legacy_image(old,&p->manifest,v);
            assert(old->effect_count==1 && old->effects[0].operation==NDP_REG_BITS && ndp_test_image_valid(old)==(v==4));
        }
        free(old);
        for(unsigned i=0;i<5;i++) {
            struct ndp_reg_effect malformed=ndp_test_reg_effect(e);
            if(i==0) malformed.flags=2;
            if(i==1) malformed.value.type=NDP_DWORD;
            if(i==2) malformed.value.bytes=1;
            if(i==3) malformed.value.bytes=3;
            if(i==4) malformed.operation=NDP_REG_BITS+1;
            assert(!ndp_effect_valid(&malformed));
        }
    }
}
/* fx-ndis round 15: the model keeps the value's bytes inline. */
struct mstate { uint32_t present,type,bytes;uint8_t owner[32];uint8_t data[NDP_DATA]; };
struct model { struct ndp_reg_object object;struct mstate state;unsigned writes;int cut; };
static int same(const struct mstate *a,const struct mstate *b)
{ return a->present==b->present && a->type==b->type && a->bytes==b->bytes && !memcmp(a->owner,b->owner,32) && !memcmp(a->data,b->data,a->bytes); }
static int read_state(void *ctx,const struct ndp_reg_object *o,struct ndp_reg_state *s,uint8_t *buffer)
{
    struct model *m=ctx;memset(s,0,sizeof(*s));s->data=buffer;
    if(o->kind==NDP_OBJECT_KEY) {
        assert(o->root==m->object.root && o->uid==m->object.uid && !o->name[0]);
        s->present=1;return 0;
    }
    assert(ndp_reg_object_equal(o,&m->object));
    s->present=m->state.present;s->type=m->state.type;s->bytes=m->state.bytes;memcpy(s->owner,m->state.owner,32);
    memcpy(buffer,m->state.data,m->state.bytes);return 0;
}
static int exchange(void *ctx,const struct ndp_reg_object *o,const struct ndp_reg_state *before,const struct ndp_reg_state *after)
{
    struct model *m=ctx;assert(ndp_reg_object_equal(o,&m->object));
    struct ndp_reg_state now={m->state.present,m->state.type,m->state.bytes,{0},m->state.data};memcpy(now.owner,m->state.owner,32);
    if(!ndp_reg_state_equal(before,&now)) return -ESTALE;
    if(m->cut==0) return -EIO;
    if(m->cut>0) m->cut--;
    assert(after->bytes<=NDP_DATA);
    memset(&m->state,0,sizeof(m->state));m->state.present=after->present;m->state.type=after->type;m->state.bytes=after->bytes;
    memcpy(m->state.owner,after->owner,32);if(after->bytes) memcpy(m->state.data,after->data,after->bytes);
    m->writes++;return 0;
}
/* v3 plans (round 15): *plan replaced by the new one, NULL on refusal. */
static int prepare(const struct ndp_reg_io *io,const uint8_t who[32],const struct ndp_reg_ledger *old,
                   const struct ndp_reg_effect *e,unsigned n,struct ndp_reg_plan **plan)
{
    struct ndp_reg_ledger *copy=old?ndp_reg_ledger_clone(old):NULL;assert(!old || copy);
    struct ndp_effect_view v=n?ndp_reg_effect_view(e):(struct ndp_effect_view){0};
    struct ndp_reg_plan *fresh=NULL;int r=ndp_reg_prepare(io,100,who,copy,&v,n,&fresh);
    free(copy);free(*plan);*plan=fresh;return r;
}
static void mechanism(struct dp_plan *p)
{
    struct ndp_reg_plan *plan=NULL,*undo=NULL;
    const uint8_t owner[32]={1},other[32]={2},zero[32]={0};
    struct model m={.cut=-1};struct ndp_reg_io io={&m,read_state,NULL,exchange};
    const char *roots[]={"HKLM","HKCU","HKCR"};
    for(unsigned root=0;root<3;root++) {
        char line[160];snprintf(line,sizeof(line),"%s,Software\\Model,Bytes,1,0x80,255\n",roots[root]);
        assert(!parse(p,"",line));seal(&p->manifest);struct ndp_reg_effect e=ndp_test_reg_effect(ndp_effect_ref(&p->manifest,0));
        struct ndp_effect_view ev=ndp_reg_effect_view(&e);assert(!ndp_reg_identity(&ev,100,&m.object));m.state=(struct mstate){.present=1,.type=NDP_BINARY,.bytes=NDP_DATA};
        for(unsigned i=0;i<NDP_DATA;i++) m.state.data[i]=(uint8_t)(i*17+root);
        struct mstate baseline=m.state;
        const uint8_t masks[]={0,1,0x80,0xff};
        for(unsigned index=0;index<NDP_DATA;index++) for(unsigned mask=0;mask<4;mask++) for(unsigned set=0;set<2;set++) {
            /* Cover every index; cover all mask classes at the first byte.
             * Rehashing the same immutable 300 KiB plan for their Cartesian
             * product adds no additional addressing/flag behavior. */
            if(index && mask!=1) continue;
            m.state=baseline;m.writes=0;e.flags=set;e.value.data[0]=masks[mask];e.value.data[1]=(uint8_t)index;
            assert(!prepare(&io,owner,NULL,&e,1,&plan) && !m.writes && same(&m.state,&baseline));
            assert(!ndp_reg_replay(&io,plan,1));
            unsigned expected=set?(baseline.data[index]|masks[mask]):(baseline.data[index]&~masks[mask]&255);
            assert(m.state.data[index]==expected && m.state.bytes==NDP_DATA);
            for(unsigned j=0;j<NDP_DATA;j++) if(j!=index) assert(m.state.data[j]==baseline.data[j]);
            assert(!memcmp(m.state.owner,expected==baseline.data[index]?zero:owner,32));
            assert(!ndp_reg_replay(&io,plan,0) && same(&m.state,&baseline));checks++;
        }
        e.flags=1;e.value.data[0]=0x80;e.value.data[1]=0;m.state=baseline;m.state.data[0]=0;baseline=m.state;
        assert(!prepare(&io,owner,NULL,&e,1,&plan) && ndp_reg_plan_ledger(plan)->count==1);
        ndp_test_effect_store(&p->manifest,0,&e);ndp_seal(&p->manifest);assert(!ndp_reg_bind(&p->manifest,ndp_reg_plan_ledger(plan)));
        for(unsigned cut=0;cut<=plan->count;cut++) for(unsigned forward=0;forward<2;forward++) {
            m.state=baseline;m.cut=(int)cut;(void)ndp_reg_replay(&io,plan,1);m.cut=-1;
            assert(!ndp_reg_replay(&io,plan,forward) && !ndp_reg_replay(&io,plan,forward));
            assert(m.state.data[0]==(forward?128:0));
        }
        m.state=baseline;assert(!ndp_reg_replay(&io,plan,1));
        struct ndp_reg_effect update=e;update.value.data[0]=0x40;
        assert(!prepare(&io,other,ndp_reg_plan_ledger(plan),&update,1,&undo) && !ndp_reg_replay(&io,undo,1));
        assert(m.state.data[0]==0xc0 && !memcmp(m.state.owner,other,32));
        assert(!prepare(&io,owner,ndp_reg_plan_ledger(undo),NULL,0,&plan) && !ndp_reg_replay(&io,plan,1));
        assert(same(&m.state,&baseline));
        m.state=(struct mstate){0};assert(!prepare(&io,owner,NULL,&e,1,&plan) && !ndp_reg_plan_ledger(plan)->count);
        m.state=baseline;m.state.type=NDP_DWORD;m.state.bytes=4;
        assert(prepare(&io,owner,NULL,&e,1,&plan)==-EOPNOTSUPP && !plan);
        m.state=baseline;m.state.bytes=0;assert(prepare(&io,owner,NULL,&e,1,&plan)==-ERANGE && !plan);
        m.state=baseline;memcpy(m.state.owner,other,32);
        assert(prepare(&io,owner,NULL,&e,1,&plan)==-EBUSY && !plan);
        /* An intervening foreign write survives rollback/removal; stale
         * roll-forward cannot take its ownership. */
        m.state=baseline;assert(!prepare(&io,owner,NULL,&e,1,&plan));
        assert(!ndp_reg_replay(&io,plan,1));m.state.data[0]=7;memcpy(m.state.owner,other,32);
        assert(!ndp_reg_replay(&io,plan,0) && m.state.data[0]==7 && !memcmp(m.state.owner,other,32));
        assert(ndp_reg_replay(&io,plan,1)==-ESTALE);
    }
    free(undo);free(plan);
}
int main(void)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);parser(p);staged(p);mechanism(p);free(p);
    printf("PASS BitReg: %u parser/model cases; all byte indices, set/clear masks, ownership, typed refusal and cut/replay\n",checks);
}
