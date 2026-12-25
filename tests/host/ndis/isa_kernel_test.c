/* fx-ndis round 33 (agent E, lead decision 6): the non-PCI candidates'
 * kernel glue (src/kernel/ndis/isa_kernel.c) with a model resource
 * registry, a model ISA PnP inventory and a model firmware inventory:
 * native priority (a leased card, a card whose current resources another
 * owner holds), ISA PnP resource data to logical configurations (dependent
 * functions, priorities, IRQ2 as line 9), ACPI _CRS as the boot
 * configuration (code 6 when owned), allocation against other owners'
 * claims, root (legacy) devices kept across a re-enumeration, and claim
 * rollback / quarantine. SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/isa_kernel.c"
/* --- model registry --- */
static struct resource regs[32];static unsigned reg_count;static unsigned quarantined,released,activated;static bool fail_activate_at2;
static bool original_claim_race;
unsigned registry_count(void) { return reg_count; }
const struct resource *registry_get(unsigned i) { return i<reg_count?&regs[i]:0; }
bool registry_valid(int h,gen_t g)
{ return h>=0 && (unsigned)h<reg_count && regs[h].generation==g && regs[h].state!=RS_RELEASED && regs[h].state!=RS_QUARANTINED; }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    if(original_claim_race && start==0x2fe && !strcmp(owner,"orderly")) {
        original_claim_race=false;regs[reg_count++]=(struct resource){type,start,end,"racing-owner",1,RS_ACTIVE,false};
    }
    for(unsigned i=0;i<reg_count;i++) {
        const struct resource *r=&regs[i];
        if(r->type==type && r->state!=RS_RELEASED && start<r->end && r->start<end && !(share && r->shareable)) return -16;
    }
    regs[reg_count]=(struct resource){type,start,end,owner,(gen_t)(reg_count+100),RS_CLAIMED,share};
    return (int)reg_count++;
}
int registry_activate(int h,gen_t g)
{
    assert(h>=0 && (unsigned)h<reg_count && regs[h].generation==g);
    if(fail_activate_at2 && activated==2) return -5;
    regs[h].state=RS_ACTIVE;activated++;return 0;
}
int registry_release(int h,gen_t g) { assert(regs[h].generation==g && (regs[h].state==RS_CLAIMED || regs[h].state==RS_QUIESCING));regs[h].state=RS_RELEASED;released++;return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    assert(regs[h].generation==g && regs[h].state==RS_ACTIVE);regs[h].state=RS_QUIESCING;
    if(proof(h,g)) return 0;
    regs[h].state=RS_QUARANTINED;return -EIO;
}
static unsigned idle_calls;static unsigned fail_idle_at;
static bool idle_proof(int h,gen_t g)
{ assert(regs[h].generation==g && regs[h].state==RS_QUIESCING);return ++idle_calls!=fail_idle_at; }
int registry_quarantine(int h,gen_t g) { assert(regs[h].generation==g);regs[h].state=RS_QUARANTINED;quarantined++;return 0; }
static void other(enum res_type type,uint32_t start,uint32_t end,bool shareable)
{ regs[reg_count++]=(struct resource){type,start,end,"other",1,RS_ACTIVE,shareable}; }
/* --- kernel services --- */
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner o) { (void)o;return calloc(1,bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner o) { (void)bytes;(void)o;free(p); }
static unsigned logged;
void klog(const char *f,...) { va_list a;va_start(a,f);vprintf(f,a);va_end(a);printf("\n");logged++; }
int ksnprintf(char *out,size_t capacity,const char *format,...)
{ va_list a;va_start(a,format);int n=vsnprintf(out,capacity,format,a);va_end(a);return n; }
/* keyed_attempt.c's key constructor, as the kernel's (id grammar checked). */
bool kattempt_key_make(struct kattempt_key *k,const char *id,unsigned kind,uint16_t vendor,uint16_t device)
{
    if(!k || !id || !*id || strlen(id)>=KATTEMPT_ID_BYTES || kind!=KATTEMPT_ISAPNP) return false;
    for(const char *c=id;*c;c++) if(!((*c>='a' && *c<='z') || (*c>='0' && *c<='9') || *c=='_' || *c=='-')) return false;
    memset(k,0,sizeof(*k));memcpy(k->id,id,strlen(id));k->kind=(uint8_t)kind;k->vendor=vendor;k->device=device;return true;
}
/* --- a real package from the importer (apps/control/driver_pack.c) --- */
#include "apps/control/driver_pack.h"
static const char legacy_inf[]=
"[version]\nsignature=\"$CHICAGO$\"\nClass=Net\nProvider=%V%\n[Manufacturer]\n%V%=Novell\n"
"[Novell]\n%D%=n.ndi, *pnp80d6\n"
"[n.ndi]\nAddReg=n.reg\nLogConfig=a.lc,b.lc\nCopyFiles=n.files\n"
"[n.reg]\nHKR,,DevLoader,,*ndis\nHKR,,DeviceVxDs,,ne2000.sys\n"
"[a.lc]\nConfigPriority=HARDRECONFIG\nIOConfig=300-31F(3FF::)\nIRQConfig=10\n"
"[b.lc]\nConfigPriority=SUBOPTIMAL\nIOConfig=340-35F(3FF::)\nIRQConfig=11\n"
"[n.files]\nne2000.sys\n[DestinationDirs]\nDefaultDestDir=11\n[SourceDisksNames]\n1=\"Disk\",,\n[SourceDisksFiles]\nne2000.sys=1\n"
"[Strings]\nV=\"Microsoft\"\nD=\"NE2000 Compatible\"\n";
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *n)
{
    (void)ctx;if(strcmp(name,"legacy.inf")) return -ENOENT;
    *n=strlen(legacy_inf);*out=malloc(*n);assert(*out);memcpy(*out,legacy_inf,*n);return 0;
}
static void packages_and_attempts(void)
{
    static struct dp_plan plan;char reason[160];
    reg_count=0;                                              /* a fresh registry: nothing claimed */
    int e=dp_parse_root_media(&plan,"legacy.inf",7,"*PNP80D6","Novell",2,0x0409u,NULL,0,fetch,0,reason);
    if(e) printf("refused: %s\n",reason);
    assert(!e);
    struct ndis_nonpci_package list[1]={{&plan.manifest,""}};
    assert(ndis_isa_roots_from_packages(list,1)==1);
    const struct ndis_isa_device *root=ndis_isa_find("ROOT\\NET\\0007");
    assert(root && root->requirements.configs==2 && root->requirements.config[0].priority==NDIS_LCPRI_HARDRECONFIG);
    unsigned at=0;while(ndis_isa_get(at)!=root) at++;
    /* The LogConfig sections allocate in LCPRI order: SUBOPTIMAL (0x5000)
     * before HARDRECONFIG (0xc000), whatever their INF order. */
    int ae=ndis_isa_allocate(at,0);
    if(ae) printf("allocate %d: code %u %s\n",ae,(unsigned)root->problem,root->why?root->why:"");
    assert(!ae && root->assignment.config==1 && root->assignment.item[0].start==0x340 && root->assignment.item[1].start==11);
    other(RES_IRQ,11,12,false);                               /* another card holds IRQ 11: the HARDRECONFIG one */
    assert(!ndis_isa_allocate(at,0) && root->assignment.config==0 && root->assignment.item[0].start==0x300 &&
           root->assignment.item[1].start==10);
    /* The package is that device's; another root instance has none. */
    assert(ndis_isa_package_for(root,list,1)==0);
    struct ndis_cm_requirements none;ndis_cm_requirements_init(&none);
    assert(!ndis_isa_add_root("*PNP80D6",8,&none));
    assert(ndis_isa_package_for(ndis_isa_find("ROOT\\NET\\0008"),list,1)==-1);
    /* Attempt key: the device identity. */
    struct kattempt_key k;assert(ndis_isa_attempt_key(root,&k) && !strcmp(k.id,"ndisr0007") && k.kind==KATTEMPT_ISAPNP && k.device==0x80d6);
    /* A recorded section that no longer parses is skipped (code 27). */
    static struct dp_plan broken;broken=plan;
    for(unsigned i=0;i<broken.manifest.parameter_count;i++) {
        struct ndp_value_view v;assert(ndp_value_at(&broken.manifest,i,&v));
        if(!strcmp(v.name,"0001")) { char *c=memmem(v.data,v.bytes,"340-35F",7);assert(c);memcpy(c,"340-33F",7); }
    }
    broken.manifest.device.function=9;list[0].package=&broken.manifest;logged=0;
    assert(ndis_isa_roots_from_packages(list,1)==0 && logged==1 && !ndis_isa_find("ROOT\\NET\\0009"));
    printf("PASS round 33 legacy devices from installed packages, LogConfig to the CM, attempt keys\n");
}
/* --- model ISA PnP inventory: an NE2000-class card with two dependent
 * functions and a leased 3C509B --- */
static unsigned pnp_cards;static bool card_active,card2_leased,card_irq2;
int audiomore_pnp_inventory_describe(unsigned index,struct ciuki_isapnp_logical *out)
{
    if(index>=pnp_cards) return -19;
    memset(out,0,sizeof(*out));out->index=index;
    if(index==0) {
        memcpy(out->card_id,"EDI0216",8);memcpy(out->ids[0],"EDI0216",8);memcpy(out->ids[1],"PNP80D6",8);out->id_count=2;
        out->serial=0x00c0ffee;out->devices_on_card=1;out->dependent_sets=2;
        out->option[out->option_count++]=(struct ciuki_isapnp_option){CIUKI_ISAPNP_IRQ,CIUKI_ISAPNP_INDEPENDENT,0,0,0,0,0,(1u<<2)|(1u<<5)|(1u<<10),1};
        out->option[out->option_count++]=(struct ciuki_isapnp_option){CIUKI_ISAPNP_IO,0,1,0x300,0x300,0x20,0x20,0,1};
        out->option[out->option_count++]=(struct ciuki_isapnp_option){CIUKI_ISAPNP_IO,1,2,0x200,0x3e0,0x20,0x20,0,1};
        out->active=card_active;
        if(card_active) {
            out->current[out->current_count++]=(struct ciuki_isapnp_current){CIUKI_ISAPNP_IO,0x320,0x33f,0};
            unsigned irq=card_irq2?2u:10u;
            out->current[out->current_count++]=(struct ciuki_isapnp_current){CIUKI_ISAPNP_IRQ,irq,irq,0};
        }
    } else {
        memcpy(out->card_id,"TCM5090",8);memcpy(out->ids[0],"TCM5090",8);out->id_count=1;out->devices_on_card=1;
        out->leased=card2_leased;
        out->option[out->option_count++]=(struct ciuki_isapnp_option){CIUKI_ISAPNP_IO,CIUKI_ISAPNP_INDEPENDENT,0,0x210,0x3e0,0x10,0x10,0,1};
    }
    return 0;
}
/* --- model firmware inventory: SMC IrCC (ACPI\SMCF010) and a COM port --- */
static bool firmware_pending;
static bool refresh_model,refresh_missing,original_irq2;
int firmware_isa_resources(unsigned source,struct ndis_cm_requirements *q,struct ndis_cm_assignment *boot)
{
    if(!refresh_model || source!=7) return -ENOENT;
    if(refresh_missing) return -ENODEV;
    ndis_cm_requirements_init(q);assert(ndis_cm_config_begin(q));const char *why=NULL;
    assert(ndis_cm_config_line(q,"IOConfig","8@140-147",&why));
    *boot=(struct ndis_cm_assignment){.count=1,.item={{.type=NDIS_CM_IO,.start=0x140,.length=8}}};return 0;
}
int firmware_isa_original_resources(unsigned source,struct ndis_cm_assignment *a)
{ assert(source==7);*a=(struct ndis_cm_assignment){.count=1,.item={{.type=NDIS_CM_IO,.start=0x2f8,.length=8}}};
  if(original_irq2) a->item[0]=(struct ndis_cm_item){.type=NDIS_CM_IRQ,.start=2,.length=1};return 0; }
int firmware_inventory_page(struct ciuki_firmware_page *p)
{
    if(firmware_pending) { p->flags=CIUKI_FIRMWARE_PENDING;return 0; }
    p->count=2;p->total=2;p->next=0;
    struct ciuki_firmware_record *r=&p->records[0];memset(r,0,sizeof(p->records));
    r->id=7;r->origin=CIUKI_FIRMWARE_ACPI;strcpy(r->hid,"SMCF010");strcpy(r->cid[0],"PNP0510");r->cid_count=1;
    r->resources[0]=(struct ciuki_firmware_resource){0,0,0x2f8,0x300};r->resources[1]=(struct ciuki_firmware_resource){1,1|2,3,4};
    r->resources[2]=(struct ciuki_firmware_resource){0,0,0x130,0x138};r->resources[3]=(struct ciuki_firmware_resource){2,0,1,2};
    r->resource_count=4;r->state=CIUKI_FIRMWARE_ROUTING_UNQUALIFIED;
    r=&p->records[1];r->id=8;r->origin=CIUKI_FIRMWARE_ACPI;strcpy(r->hid,"PNP0501");r->resource_count=1;
    r->resources[0]=(struct ciuki_firmware_resource){0,0,0x3f8,0x400};
    return 0;
}
static void round34_exclusive_irq(void)
{
    reg_count=0;
    struct ndis_cm_requirements r;ndis_cm_requirements_init(&r);
    const char *why=NULL;
    assert(ndis_cm_config_begin(&r) && ndis_cm_config_line(&r,"IRQConfig","LS:5,7",&why));
    assert(!ndis_isa_add_root("*XYZ0001",12,&r));
    const struct ndis_isa_device *d=ndis_isa_find("ROOT\\NET\\0012");assert(d);
    unsigned at=0;while(ndis_isa_get(at)!=d) at++;
    other(RES_IRQ,5,6,true);
    assert(!ndis_isa_allocate(at,NULL) && d->assignment.item[0].start==5 && (d->assignment.item[0].flags&NDIS_CM_IRQ_SHARE));
    assert(!ndis_isa_allocate_exclusive(at,NULL) && d->assignment.item[0].start==7 && !(d->assignment.item[0].flags&NDIS_CM_IRQ_SHARE));
    struct ciuki_isa_resources page={.index=at,.action=CIUKI_ISA_RES_STATE};
    assert(ndis_isa_device_key(&d->id,page.key) && !ndis_isa_resources(&page));
    assert(page.count==1 && page.item[0].flags==(NDIS_CM_IRQ_LEVEL|NDIS_CM_IRQ_SHARE));
    other(RES_IRQ,7,8,true);
    assert(ndis_isa_allocate_exclusive(at,NULL)==-EBUSY && d->problem==NDIS_CM_PROB_NORMAL_CONFLICT);
    puts("PASS round 34 exclusive ISA IRQ arbitration preserves another owner's shared line");
}
static struct ndis_cm_assignment saved_assignment;
static bool saved_forced,saved_present;static int save_error,load_error;
int ndis_isa_settings_load(const struct ndis_isa_identity *id,uint32_t *flags,struct ndis_cm_assignment *a)
{
    if(!saved_present || strcmp(id->device_id,"ROOT\\NET\\0013")) return -ENOENT;
    if(load_error) return load_error;
    *flags=saved_forced?NDIS_CM_RECORD_FORCED:0;*a=saved_assignment;return 0;
}
int ndis_isa_settings_save(const struct ndis_isa_identity *id,uint32_t flags,const struct ndis_cm_assignment *a)
{
    assert(!strcmp(id->device_id,"ROOT\\NET\\0013"));
    if(save_error) return save_error;
    saved_assignment=*a;saved_forced=!!flags;saved_present=true;load_error=0;return 0;
}
static void round34_resources(void)
{
    reg_count=0;
    struct ndis_cm_requirements q;ndis_cm_requirements_init(&q);const char *why=NULL;
    assert(ndis_cm_config_begin(&q) && ndis_cm_config_line(&q,"IOConfig","20@300-37F%20(FFFF::)",&why) &&
           ndis_cm_config_line(&q,"IRQConfig","5,10",&why));
    assert(!ndis_isa_add_root("*XYZ0002",13,&q));
    const struct ndis_isa_device *d=ndis_isa_find("ROOT\\NET\\0013");assert(d);
    unsigned at=0;while(ndis_isa_get(at)!=d) at++;
    assert(!ndis_isa_allocate_exclusive(at,NULL));
    struct ndis_cm_assignment original=d->assignment;
    struct ciuki_isa_resources r={.index=at,.action=CIUKI_ISA_RES_STATE};
    assert(ndis_isa_device_key(&d->id,r.key));
    r.key[2]++;assert(ndis_isa_resources(&r)==-ESTALE);r.key[2]--;
    assert(!ndis_isa_resources(&r) && r.configs==1 && r.count==2 && !(r.flags&CIUKI_ISA_RES_FORCED));
    r.action=CIUKI_ISA_RES_CONFIG;r.config=0;assert(!ndis_isa_resources(&r));
    r.action=CIUKI_ISA_RES_VALUE;r.entry=0;r.cursor=1;
    assert(!ndis_isa_resources(&r) && r.item[0].start==0x320 && r.next==2 && !r.conflict);
    r.action=CIUKI_ISA_RES_SAVE;save_error=-EIO;
    assert(ndis_isa_resources(&r)==-EIO && !d->forced && !d->restart);
    save_error=0;other(RES_PORT,0x320,0x340,false);
    assert(ndis_isa_resources(&r)==-EBUSY && r.problem==12 && !d->forced);
    reg_count=0;assert(!ndis_isa_resources(&r) && d->forced && d->restart && saved_forced);
    assert(!memcmp(&d->assignment,&original,sizeof(original))); /* no live retune */
    struct ciuki_isa_resources current=r;current.action=CIUKI_ISA_RES_CURRENT;
    assert(!ndis_isa_resources(&current) && current.item[0].start==0x300 && r.item[0].start==0x320);
    /* Simulate reboot: only the durable record survives. */
    struct ndis_isa_device *mutable=devices[at];mutable->settings_loaded=false;mutable->forced=false;mutable->restart=false;
    assert(!ndis_isa_allocate_exclusive(at,NULL) && d->assignment.item[0].start==0x320);
    other(RES_PORT,0x320,0x340,false);assert(ndis_isa_allocate_exclusive(at,NULL)==-EBUSY); /* no silent move */
    r.action=CIUKI_ISA_RES_AUTOMATIC;assert(!ndis_isa_resources(&r) && !saved_forced);
    mutable->settings_loaded=false;reg_count=0;
    assert(!ndis_isa_allocate_exclusive(at,NULL) && d->assignment.item[0].start==0x300);
    mutable->settings_loaded=false;load_error=-EILSEQ;
    assert(ndis_isa_allocate_exclusive(at,NULL)==-EILSEQ && d->problem==27);
    r.action=CIUKI_ISA_RES_STATE;assert(!ndis_isa_resources(&r) && r.problem==27);
    r.action=CIUKI_ISA_RES_AUTOMATIC;assert(!ndis_isa_resources(&r) && !d->problem && !load_error);
    ndis_isa_stopped(&d->id);unsigned total=ndis_isa_count();
    save_error=-EIO;assert(ndis_isa_retire(at)==-EIO && ndis_isa_get(at)==d);
    save_error=0;assert(!ndis_isa_retire(at) && !saved_forced && !ndis_isa_get(at));
    assert(ndis_isa_resources(&r)==-ENODEV && ndis_isa_allocate_exclusive(at,NULL)==-ENODEV);
    assert(!ndis_isa_add_root("*XYZ0002",13,&q) && ndis_isa_get(at)==d && ndis_isa_count()==total);
    puts("PASS round 34 editable Resources, stale keys, conflicts, failed persistence, forced boot and automatic settings");
}
int main(void)
{
    /* Two ISA PnP cards (the second leased by a native client), the
     * firmware's SMC IrCC and COM1 (COM1's port held by the serial driver). */
    pnp_cards=2;card2_leased=true;other(RES_PORT,0x3f8,0x400,false);other(RES_IRQ,4,5,false);
    firmware_pending=true;
    assert(ndis_isa_enumerate()==-EAGAIN);                    /* the firmware walk still runs */
    assert(ndis_isa_count()==1);
    firmware_pending=false;
    assert(!ndis_isa_enumerate() && ndis_isa_count()==2);
    const struct ndis_isa_device *card=ndis_isa_find("isapnp\\edi0216"),*ir=ndis_isa_find("ACPI\\SMCF010");
    assert(card && ir && !ndis_isa_find("ISAPNP\\TCM5090") && !ndis_isa_find("ACPI\\PNP0501"));
    assert(ndis_isa_id_rank(&card->id,"*PNP80D6")==15 && ndis_isa_id_rank(&ir->id,"*SMCF010")==30);
    /* Two configurations, the good one first; IRQ2 is line 9. */
    const struct ndis_cm_requirements *r=&card->requirements;
    assert(r->configs==2 && r->config[0].priority==NDIS_LCPRI_NORMAL && r->config[1].priority==NDIS_LCPRI_SUBOPTIMAL);
    assert(r->config[0].count==2 && r->entry[r->config[0].first].mask==((1u<<9)|(1u<<5)|(1u<<10)));
    const struct ndis_cm_range *g=&r->range[r->entry[r->config[0].first+1].first];
    assert(g->min==0x300 && g->max==0x31f && g->length==0x20 && g->align==0x20 && g->flags==NDIS_CM_DECODE_16);
    assert(!card->has_boot && ir->has_boot && ir->boot.count==4 && ir->boot.item[1].type==NDIS_CM_IRQ && ir->boot.item[1].start==3 &&
           ir->boot.item[3].type==NDIS_CM_DMA && ir->boot.item[3].start==1);
    /* Allocation against the registry: IRQ 5 free, I/O 300 free. */
    unsigned ci=card==ndis_isa_get(0)?0:1,ii=1-ci;
    assert(!ndis_isa_allocate(ci,0) && card->allocated && card->assignment.config==0 &&
           card->assignment.item[0].start==5 && card->assignment.item[1].start==0x300);
    other(RES_PORT,0x300,0x310,false);
    assert(!ndis_isa_allocate(ci,0) && card->assignment.config==1 && card->assignment.item[1].start==0x200);
    assert(!ndis_isa_allocate(ii,0) && ir->assignment.count==4);
    /* The serial driver takes IRQ 3: the IrCC's only configuration (its
     * _CRS) conflicts: code 6. */
    other(RES_IRQ,3,4,false);
    assert(ndis_isa_allocate(ii,0)==-EBUSY && ir->problem==NDIS_CM_PROB_BOOT_CONFIG_CONFLICT && logged);
    /* An active card whose current resources another owner holds is that
     * owner's (audio, a native driver): not a candidate. */
    card_active=true;other(RES_IRQ,10,11,false);
    assert(!ndis_isa_enumerate() && !ndis_isa_find("ISAPNP\\EDI0216"));
    regs[reg_count-1].state=RS_RELEASED;
    uint32_t boot_base=0;
    assert(!ndis_isa_enumerate() && (card=ndis_isa_find("ISAPNP\\EDI0216")) && card->has_boot &&
           ndis_cm_resc_value(&card->boot,NDIS_CM_IO,0,&boot_base) && boot_base==0x320);
    card_irq2=true;
    assert(!ndis_isa_enumerate() && (card=ndis_isa_find("ISAPNP\\EDI0216")) && card->has_boot &&
           ndis_cm_resc_value(&card->boot,NDIS_CM_IRQ,0,&boot_base) && boot_base==9);
    other(RES_IRQ,9,10,false);
    assert(!ndis_isa_enumerate() && !ndis_isa_find("ISAPNP\\EDI0216"));
    regs[reg_count-1].state=RS_RELEASED;card_irq2=false;
    /* A legacy card installed from an INF stays across re-enumerations. */
    static struct ndis_cm_requirements legacy;ndis_cm_requirements_init(&legacy);assert(ndis_cm_config_begin(&legacy));
    const char *why;assert(ndis_cm_config_line(&legacy,"IOConfig","20@200-3FF%FFE0(3FF::)",&why));
    assert(!ndis_isa_add_root("*PNP80D6",0,&legacy) && ndis_isa_add_root("*PNP80D6",0,&legacy)==-EEXIST);
    /* The IrCC is gone too: its _CRS now overlaps the serial driver's IRQ 3
     * (an SMC IrCC's SIR port is a UART a native COM driver may own). */
    assert(!ndis_isa_enumerate() && ndis_isa_find("ROOT\\NET\\0000") && ndis_isa_count()==2 && !ndis_isa_find("ACPI\\SMCF010"));
    card=ndis_isa_find("ISAPNP\\EDI0216");assert(card);
    unsigned pinned=0;while(ndis_isa_get(pinned)!=card) pinned++;
    ndis_isa_pin(pinned);
    assert(!ndis_isa_enumerate() && ndis_isa_count()==2 && ndis_isa_find("ISAPNP\\EDI0216")==card);
    assert(card->boot.count==2 && card->boot.item[1].length==0x20);
    /* Claims: all or nothing. */
    struct ndis_cm_assignment a={0,2,{{NDIS_CM_IO,NDIS_CM_DECODE_10,0,0x280,0x20},{NDIS_CM_IRQ,0,0,11,1}}};
    struct ndis_isa_claims c;
    assert(!ndis_isa_claim(&a,"ndis-isa-0",&c) && c.count==2 && regs[c.handle[0]].state==RS_ACTIVE && regs[c.handle[1]].type==RES_IRQ);
    /* The registry view ignores the owner's own claims only when asked. */
    assert(ndis_isa_registry_busy(0,NDIS_CM_IO,0x280,1,false) && !ndis_isa_registry_busy((void *)"ndis-isa-0",NDIS_CM_IO,0x280,1,false));
    ndis_isa_quarantine(&c);assert(quarantined==2 && regs[c.handle[0]].state==RS_QUARANTINED);
    struct ndis_cm_assignment clash={0,2,{{NDIS_CM_IO,0,0,0x2a0,0x20},{NDIS_CM_IRQ,0,0,4,1}}};   /* IRQ 4 is COM1's */
    assert(ndis_isa_claim(&clash,"ndis-isa-1",&c)==-16 && !c.count && released==1);
    struct ndis_cm_assignment three={0,3,{{NDIS_CM_IO,0,0,0x2c0,0x20},{NDIS_CM_IRQ,0,0,12,1},{NDIS_CM_DMA,0,0,6,1}}};
    fail_activate_at2=true;activated=2;
    assert(ndis_isa_claim(&three,"ndis-isa-2",&c)==-5 && quarantined==5);   /* an activation failed: all quarantined */
    printf("PASS round 33 non-PCI candidates, allocation and claims\n");
    packages_and_attempts();
    round34_exclusive_irq();
    round34_resources();
    /* Whole-device release: an idle failure on the last resource cannot
     * expose an earlier range to another driver. Quarantine is terminal. */
    reg_count=0;fail_activate_at2=false;idle_calls=0;fail_idle_at=0;
    assert(!ndis_isa_claim(&a,"orderly-isa",&c));unsigned before=released;
    assert(!ndis_isa_release(&c,idle_proof) && !c.count && idle_calls==2 && released==before+2);
    reg_count=0;idle_calls=0;fail_idle_at=2;
    assert(!ndis_isa_claim(&a,"failed-isa",&c));before=released;
    assert(ndis_isa_release(&c,idle_proof)==-EIO && c.count==2 && released==before);
    assert(regs[c.handle[0]].state==RS_QUARANTINED && regs[c.handle[1]].state==RS_QUARANTINED);
    const struct ndis_isa_device *root=ndis_isa_find("ROOT\\NET\\0007");assert(root);
    assert(!ndis_isa_restore(&root->id));ndis_isa_stopped(&root->id);assert(!root->allocated && !root->assignment.count);
    puts("PASS round 34 whole-device orderly ISA release and failed-proof quarantine");
    reg_count=0;assert(!ndis_isa_enumerate());
    ir=ndis_isa_find("ACPI\\SMCF010");assert(ir);
    unsigned stable=0;while(ndis_isa_get(stable)!=ir) stable++;
    ndis_isa_pin(stable);assert(ndis_isa_get(pinned)==card);
    refresh_model=true;
    assert(!ndis_isa_requery_cached(NDIS_ISA_ACPI,7) && ndis_isa_get(stable)==ir && !ir->missing && ir->boot.item[0].start==0x140);
    assert(!ndis_isa_allocate(stable,NULL) && ir->allocated);
    assert(ndis_isa_requery_cached(NDIS_ISA_ACPI,7)==-EBUSY); /* live assignment is immutable */
    ndis_isa_stopped(&ir->id);refresh_missing=true;
    assert(!ndis_isa_requery_cached(NDIS_ISA_ACPI,7) && ir->missing && !ir->has_boot && ir->problem==24);
    assert(ndis_isa_allocate(stable,NULL)==-ENODEV);
    refresh_missing=false;
    assert(!ndis_isa_requery_cached(NDIS_ISA_ACPI,UINT32_MAX) && !ir->missing && !ir->problem && ndis_isa_get(stable)==ir);
    struct ndis_cm_assignment original;
    assert(!ndis_isa_restore_resources(&ir->id,"orderly",&original) && original.item[0].start==0x2f8);
    other(RES_PORT,0x2f8,0x300,false);
    assert(ndis_isa_restore_resources(&ir->id,"orderly",&original)==-EBUSY);
    assert(!ndis_isa_enumerate() && ndis_isa_get(stable)==ir && ndis_isa_get(pinned)==card);
    /* A firmware request sleeps: old tuple gaps must be real registry
     * reservations until both original/current IRQ and DMA are fenced. */
    reg_count=0;fail_idle_at=0;idle_calls=0;
    struct ndis_cm_assignment middle={.count=1,.item={{.type=NDIS_CM_IO,.start=0x2fc,.length=2}}};
    assert(!ndis_isa_claim(&middle,"orderly",&c));
    struct ndis_isa_restore_guard *guards=NULL;
    assert(!ndis_isa_restore_reserve(&ir->id,"orderly",&c,&original,&guards) && guards && guards->next && !guards->next->next);
    assert(registry_claim(RES_PORT,0x2f8,0x2f9,"other",false)==-EBUSY);
    assert(!ndis_isa_release(&c,idle_proof) && !ndis_isa_restore_release(&guards,idle_proof) && !guards);
    reg_count=0;assert(!ndis_isa_claim(&middle,"orderly",&c));original_claim_race=true;
    assert(ndis_isa_restore_reserve(&ir->id,"orderly",&c,&original,&guards)==-EBUSY && !guards && regs[c.handle[0]].state==RS_ACTIVE);
    assert(regs[1].state==RS_RELEASED && regs[2].state==RS_ACTIVE && !strcmp(regs[2].owner,"racing-owner"));
    original_irq2=true;other(RES_IRQ,9,10,false);
    assert(ndis_isa_restore_resources(&ir->id,"orderly",&original)==-EBUSY && original.item[0].start==9);
    puts("PASS round 34 stable CM indices, live-resource exclusion, missing/reappeared firmware resources and original-owner guard");
    return 0;
}
