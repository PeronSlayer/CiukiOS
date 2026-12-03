/* fx-ndis round 33 (agent E, lead decision 6): the Windows 98 Configuration
 * Manager model for non-PCI NDIS devices (src/kernel/ndis/isa_cm.c): INF
 * LogConfig parsing (Microsoft "INF LogConfig directive", Windows 98
 * Resource Kit appendix C), allocation against claimed resources (forced,
 * boot, basic configurations by LCPRI_* priority; code 12), the Resources
 * tab's values, "resc" parameters, the CM_RESOURCE_LIST NDIS gives the
 * miniport (checked with pnp_resources.c), the persistent record and the
 * IDs Windows' ISA PnP / ACPI / PnP BIOS / root enumerators report.
 * Usage: isa_cm [inf-folder]...: every LogConfig section the INFs of each
 * folder reference is parsed and allocated alone (the Windows 98 SE network
 * INFs and the owner's pack when present; ignored inputs, read only).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "src/kernel/ndis/isa_cm.h"
#include "src/kernel/ndis/pnp_resources.h"
#include "src/kernel/ndis/package.h"
static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0]|p[1]<<8); }
/* The arbitrator view: claimed ranges of other owners. */
struct held_range { unsigned type;uint32_t start,length;bool shared; };
static struct held_range held[32];static unsigned held_count,busy_calls;
static void hold(unsigned type,uint32_t start,uint32_t length,bool shared) { held[held_count++]=(struct held_range){type,start,length,shared}; }
static int busy(void *c,unsigned type,uint32_t start,uint32_t length,bool shared)
{
    (void)c;busy_calls++;
    for(unsigned i=0;i<held_count;i++) {
        if(held[i].type!=type || !(start<held[i].start+held[i].length && held[i].start<start+length)) continue;
        if(type==NDIS_CM_IRQ && shared && held[i].shared) continue;
        return 1;
    }
    return 0;
}
static const struct ndis_cm_claims claims={busy,0};
static void line(struct ndis_cm_requirements *r,const char *k,const char *v)
{ const char *why=0;int ok=ndis_cm_config_line(r,k,v,&why);if(!ok) fprintf(stderr,"refused %s=%s: %s\n",k,v,why);assert(ok); }
static void parse_and_allocate(void)
{
    /* Windows 98 SE netnovel.inf [*pnp80D6.LogConfig] (NE2000 compatible). */
    static struct ndis_cm_requirements r;ndis_cm_requirements_init(&r);
    assert(ndis_cm_config_begin(&r));
    line(&r,"IRQConfig","3,4,5,6,7,8,9,10,11,12,13,14,15");
    line(&r,"IOConfig","20@200-3FF%FFE0(3FF::)");
    line(&r,"ConfigPriority","HARDRECONFIG");
    assert(r.configs==1 && r.config[0].priority==NDIS_LCPRI_HARDRECONFIG && r.config[0].count==2);
    assert(r.entry[0].type==NDIS_CM_IRQ && r.entry[0].mask==0xfff8u);
    assert(r.entry[1].type==NDIS_CM_IO && r.entry[1].count==1);
    const struct ndis_cm_range *g=&r.range[r.entry[1].first];
    assert(g->min==0x200 && g->max==0x3ff && g->length==0x20 && g->align==0x20 && g->flags==NDIS_CM_DECODE_10);
    /* Nothing claimed: the first value of each entry. */
    held_count=0;struct ndis_cm_assignment a;uint32_t problem=1;const char *why=0;
    assert(ndis_cm_allocate(&r,0,0,&claims,&a,&problem,&why) && !problem && a.config==0 && a.count==2);
    assert(a.item[0].type==NDIS_CM_IRQ && a.item[0].start==3 && a.item[1].type==NDIS_CM_IO && a.item[1].start==0x200 && a.item[1].length==0x20);
    /* COM2/COM1 hold 3 and 4, a game port 0x200-0x207, and a 16-bit
     * decoder sits at 0x620, an alias of 0x220 for a 10-bit card. */
    hold(NDIS_CM_IRQ,3,1,false);hold(NDIS_CM_IRQ,4,1,false);hold(NDIS_CM_IO,0x200,8,false);hold(NDIS_CM_IO,0x620,0x10,false);
    assert(ndis_cm_allocate(&r,0,0,&claims,&a,&problem,&why) && a.item[0].start==5 && a.item[1].start==0x240);
    /* A level, shareable IRQ entry shares with a shareable holder. */
    static struct ndis_cm_requirements s;ndis_cm_requirements_init(&s);assert(ndis_cm_config_begin(&s));
    line(&s,"IRQConfig","LS:3");hold(NDIS_CM_IRQ,3,1,true);held[0].shared=true;
    assert(ndis_cm_allocate(&s,0,0,&claims,&a,&problem,&why) && a.item[0].start==3 && (a.item[0].flags&NDIS_CM_IRQ_SHARE));
    held[0].shared=false;
    assert(!ndis_cm_allocate(&s,0,0,&claims,&a,&problem,&why) && problem==NDIS_CM_PROB_NORMAL_CONFLICT && !strcmp(why,"cm-no-free-configuration"));
    /* Priorities: a SUBOPTIMAL configuration listed first, a DESIRED one
     * second, an IMPOSSIBLE and a DISABLED one never used. */
    static struct ndis_cm_requirements p;ndis_cm_requirements_init(&p);
    assert(ndis_cm_config_begin(&p));line(&p,"ConfigPriority","SUBOPTIMAL");line(&p,"IOConfig","300-31F");
    assert(ndis_cm_config_begin(&p));line(&p,"ConfigPriority","DESIRED");line(&p,"IOConfig","280-29F");
    assert(ndis_cm_config_begin(&p));line(&p,"ConfigPriority","IMPOSSIBLE");line(&p,"IOConfig","2A0-2BF");
    assert(ndis_cm_config_begin(&p));line(&p,"ConfigPriority","DISABLED");line(&p,"IOConfig","2C0-2DF");
    held_count=0;
    assert(ndis_cm_allocate(&p,0,0,&claims,&a,&problem,&why) && a.config==1 && a.item[0].start==0x280);
    hold(NDIS_CM_IO,0x290,1,false);
    assert(ndis_cm_allocate(&p,0,0,&claims,&a,&problem,&why) && a.config==0 && a.item[0].start==0x300);
    hold(NDIS_CM_IO,0x300,1,false);
    assert(!ndis_cm_allocate(&p,0,0,&claims,&a,&problem,&why) && problem==NDIS_CM_PROB_NORMAL_CONFLICT);
    /* Forced: kept as set when it fits and is free; a conflict or a value
     * outside the configuration is code 12, never silently moved. */
    held_count=0;
    struct ndis_cm_assignment f={0,2,{{NDIS_CM_IRQ,0,0,10,1},{NDIS_CM_IO,NDIS_CM_DECODE_10,0,0x300,0x20}}};
    assert(ndis_cm_allocate(&r,&f,0,&claims,&a,&problem,&why) && !memcmp(&a,&f,sizeof(a)));
    hold(NDIS_CM_IRQ,10,1,false);
    assert(!ndis_cm_allocate(&r,&f,0,&claims,&a,&problem,&why) && problem==NDIS_CM_PROB_NORMAL_CONFLICT && !strcmp(why,"cm-forced-configuration-conflict"));
    held_count=0;f.item[1].start=0x310;
    assert(!ndis_cm_allocate(&r,&f,0,&claims,&a,&problem,&why) && problem==NDIS_CM_PROB_NORMAL_CONFLICT && !strcmp(why,"cm-value-outside-configuration"));
    /* Boot configuration: kept when free (its basic configuration named),
     * otherwise the basic configurations decide. */
    struct ndis_cm_assignment b={0,2,{{NDIS_CM_IRQ,0,0,11,1},{NDIS_CM_IO,NDIS_CM_DECODE_10,0,0x340,0x20}}};
    assert(ndis_cm_allocate(&r,0,&b,&claims,&a,&problem,&why) && a.config==0 && a.item[0].start==11 && a.item[1].start==0x340);
    hold(NDIS_CM_IO,0x350,1,false);
    assert(ndis_cm_allocate(&r,0,&b,&claims,&a,&problem,&why) && a.item[0].start==3 && a.item[1].start==0x200);
    /* A boot configuration without basic ones (a firmware device's _CRS)
     * that conflicts: code 6. Without requirements at all: nothing. */
    static struct ndis_cm_requirements none;ndis_cm_requirements_init(&none);
    assert(!ndis_cm_allocate(&none,0,&b,&claims,&a,&problem,&why) && problem==NDIS_CM_PROB_BOOT_CONFIG_CONFLICT);
    assert(ndis_cm_allocate(&none,0,0,&claims,&a,&problem,&why) && !a.count);
    /* Several entries of one type do not take the same value; IRQ 2 is
     * line 9; DMA 4 (cascade) is refused. */
    static struct ndis_cm_requirements two;ndis_cm_requirements_init(&two);assert(ndis_cm_config_begin(&two));
    line(&two,"IRQConfig","2,10");line(&two,"IRQConfig","9,10");line(&two,"DMAConfig","W:5,6");
    line(&two,"MemConfig","8000@C0000-E7FFF%FFFF8000(R)");
    held_count=0;
    assert(ndis_cm_allocate(&two,0,0,&claims,&a,&problem,&why) && a.count==4 && a.item[0].start==9 && a.item[1].start==10 &&
           a.item[2].start==5 && a.item[2].flags==NDIS_CM_DMA_16 && a.item[3].start==0xc0000 && a.item[3].length==0x8000);
    assert(!ndis_cm_config_line(&two,"DMAConfig","4",&why) && !strcmp(why,"logconfig-dma-range"));
    /* Malformed entries are refused with a reason; PC Card overrides belong
     * to fx-cardbus; unknown keys are ignored. */
    assert(!ndis_cm_config_line(&two,"IOConfig","300",&why) && !strcmp(why,"logconfig-range-syntax"));
    assert(!ndis_cm_config_line(&two,"IOConfig","10@300-305",&why) && !strcmp(why,"logconfig-range-bounds"));
    assert(!ndis_cm_config_line(&two,"IOConfig","300-31F(3FE::)",&why) && !strcmp(why,"logconfig-decode-mask"));
    assert(!ndis_cm_config_line(&two,"IOConfig","10000-1001F",&why) && !strcmp(why,"logconfig-range-bounds"));
    assert(!ndis_cm_config_line(&two,"IRQConfig","16",&why) && !strcmp(why,"logconfig-irq-range"));
    assert(!ndis_cm_config_line(&two,"ConfigPriority","SOMETIMES",&why) && !strcmp(why,"logconfig-priority"));
    assert(!ndis_cm_config_line(&two,"PcCardConfig","0(W)",&why) && !strcmp(why,"logconfig-pc-card"));
    assert(ndis_cm_config_line(&two,"****","",&why) && !strcmp(why,"logconfig-key-ignored"));
    line(&two,"ConfigPriority","NORMAL,FORCECONFIG");assert(two.config[0].priority==NDIS_LCPRI_FORCECONFIG);
    line(&two,"IoConfig","0x200-0x21f");line(&two,"I/OConfig","8@300-32F%FF8");line(&two,"MemConfig","C0000-C7FFF, D0000-D7FFF");
    /* Microsoft's Type 2 example: eight bytes at 300, 308, ..., 328. */
    uint32_t at=0,start,length;int conflict;unsigned values=0;
    while(ndis_cm_value(&two,0,5,&claims,&at,&start,&length,&conflict)) { assert(start==0x300+values*8 && length==8 && !conflict);values++; }
    assert(values==6);
    printf("PASS round 33 LogConfig parsing and Configuration Manager allocation\n");
}
static void resources_tab_and_resc(void)
{
    static struct ndis_cm_requirements r;ndis_cm_requirements_init(&r);assert(ndis_cm_config_begin(&r));
    line(&r,"IOConfig","300-30F(3FF::),340-34F(3FF::)");line(&r,"IRQConfig","5,10");line(&r,"MemConfig","4000@C0000-CFFFF%FFFFC000");
    held_count=0;hold(NDIS_CM_IO,0x700,0x10,false);hold(NDIS_CM_IRQ,10,1,false);
    /* '*' (conflict) beside 300-30F (its alias 700 is held) and IRQ 10. */
    uint32_t at=0,start,length;int conflict;
    assert(ndis_cm_value(&r,0,0,&claims,&at,&start,&length,&conflict) && start==0x300 && length==0x10 && conflict);
    assert(ndis_cm_value(&r,0,0,&claims,&at,&start,&length,&conflict) && start==0x340 && !conflict);
    assert(!ndis_cm_value(&r,0,0,&claims,&at,&start,&length,&conflict));
    at=0;assert(ndis_cm_value(&r,0,1,&claims,&at,&start,&length,&conflict) && start==5 && !conflict);
    assert(ndis_cm_value(&r,0,1,&claims,&at,&start,&length,&conflict) && start==10 && conflict);
    at=0;unsigned windows=0;while(ndis_cm_value(&r,0,2,&claims,&at,&start,&length,&conflict)) { assert(length==0x4000);windows++; }
    assert(windows==4);
    assert(!ndis_cm_value(&r,1,0,&claims,&at,&start,&length,&conflict) && !ndis_cm_value(&r,0,3,&claims,&at,&start,&length,&conflict));
    struct ndis_cm_assignment a;uint32_t problem,value;const char *why;
    assert(ndis_cm_allocate(&r,0,0,&claims,&a,&problem,&why) && a.item[0].start==0x340 && a.item[1].start==5 && a.item[2].start==0xc0000);
    /* NdisReadConfiguration of a "resc" parameter: the allocated value. */
    assert(ndis_cm_resc_value(&a,NDIS_CM_IO,0,&value) && value==0x340);
    assert(ndis_cm_resc_value(&a,NDIS_CM_IRQ,0,&value) && value==5);
    assert(ndis_cm_resc_value(&a,NDIS_CM_MEM,0,&value) && value==0xc0000);
    assert(!ndis_cm_resc_value(&a,NDIS_CM_DMA,0,&value) && !ndis_cm_resc_value(&a,NDIS_CM_IO,1,&value));
    printf("PASS round 33 Resources tab values and resc parameters\n");
}
static void resource_lists(void)
{
    struct ndis_cm_assignment a={0,4,{{NDIS_CM_IO,NDIS_CM_DECODE_10,0,0x300,0x20},{NDIS_CM_IRQ,0,0,10,1},
                                     {NDIS_CM_DMA,NDIS_CM_DMA_16,0,5,1},{NDIS_CM_MEM,NDIS_CM_MEM_READONLY,0,0xd0000,0x4000}}};
    uint8_t list[256],translated[256],partial[256];uint32_t bytes=0,size=0,offset=0,n=0;
    assert(ndis_cm_resource_list(&a,list,sizeof(list),&bytes) && bytes==12+8+4*16);
    assert(g32(list)==1 && g32(list+4)==NDIS_CM_INTERFACE_ISA && g32(list+8)==0 && g16(list+12)==1 && g16(list+14)==1 && g32(list+16)==4);
    const uint8_t *d=list+20;
    assert(d[0]==1 && d[1]==1 && g16(d+2)==(0x1|0x4) && g32(d+4)==0x300 && g32(d+8)==0 && g32(d+12)==0x20);   /* PORT_IO|10-bit */
    d+=16;assert(d[0]==2 && d[1]==1 && g16(d+2)==1 && g32(d+4)==10 && g32(d+8)==10 && g32(d+12)==0xffffffffu); /* latched */
    d+=16;assert(d[0]==4 && d[1]==1 && g16(d+2)==1 && g32(d+4)==5);                                          /* DMA_16 */
    d+=16;assert(d[0]==3 && d[1]==1 && g16(d+2)==(0x10|0x1) && g32(d+4)==0xd0000 && g32(d+12)==0x4000);     /* MEMORY_24|RO */
    /* pnp_resources.c accepts it and translates line 10 as the x86 HAL. */
    assert(ndis_pnp_cm_valid(list,bytes,&size) && size==bytes && ndis_pnp_translate(list,bytes,translated));
    assert(g32(translated+20+16+4)==27-10 && g32(translated+20+16+8)==0x30+10);
    assert(ndis_pnp_partial_of(list,bytes,&offset,&size) && offset==12 && size==bytes-12);
    assert(ndis_cm_partial_list(&a,partial,sizeof(partial),&n) && n==size && !memcmp(partial,list+12,n));
    assert(!ndis_cm_resource_list(&a,list,40,&bytes));
    /* A level, shareable interrupt is CmResourceShareShared and level. */
    struct ndis_cm_assignment l={0,1,{{NDIS_CM_IRQ,NDIS_CM_IRQ_LEVEL|NDIS_CM_IRQ_SHARE,0,11,1}}};
    assert(ndis_cm_partial_list(&l,partial,sizeof(partial),&n) && partial[8]==2 && partial[9]==3 && !g16(partial+10));
    printf("PASS round 33 ISA resource lists\n");
}
static void dma_channel_widths(void)
{
    struct ndis_cm_requirements r;ndis_cm_requirements_init(&r);assert(ndis_cm_config_begin(&r));
    assert(ndis_cm_add_mask(&r,NDIS_CM_DMA,NDIS_CM_DMA_CHANNEL_WIDTH,(1u<<1)|(1u<<5)));
    struct ndis_cm_item low,high;
    assert(ndis_cm_choice(&r,0,0,0,&low) && low.start==1 && low.flags==NDIS_CM_DMA_8);
    assert(ndis_cm_choice(&r,0,0,1,&high) && high.start==5 && high.flags==NDIS_CM_DMA_16);
    assert(!ndis_cm_choice(&r,0,0,2,&high));
    struct ndis_cm_assignment a={.config=0,.count=1};a.item[0]=high;
    assert(ndis_cm_fits(&r,&a,NULL));a.item[0].flags=NDIS_CM_DMA_8;
    assert(!ndis_cm_fits(&r,&a,NULL));a.item[0]=low;assert(ndis_cm_fits(&r,&a,NULL));
    puts("PASS ISA PnP channel-dependent DMA width and forced-tuple validation");
}
static void records(void)
{
    struct ndis_cm_assignment a={2,2,{{NDIS_CM_IO,NDIS_CM_DECODE_10,0,0x300,0x20},{NDIS_CM_IRQ,0,0,10,1}}},b;
    uint8_t rec[NDIS_CM_RECORD_BYTES];char id[64];uint32_t flags=0;
    assert(ndis_cm_record_write("ROOT\\NET\\0000",NDIS_CM_RECORD_FORCED,&a,rec));
    assert(ndis_cm_record_read(rec,sizeof(rec),id,&flags,&b) && !strcmp(id,"ROOT\\NET\\0000") && flags==NDIS_CM_RECORD_FORCED &&
           b.config==2 && b.count==2 && b.item[0].start==0x300 && b.item[1].start==10);
    for(unsigned i=0;i<sizeof(rec);i++) {                    /* any changed byte is refused */
        uint8_t c[NDIS_CM_RECORD_BYTES];memcpy(c,rec,sizeof(c));c[i]^=0x5a;
        assert(!ndis_cm_record_read(c,sizeof(c),id,&flags,&b));
    }
    assert(!ndis_cm_record_read(rec,sizeof(rec)-1,id,&flags,&b));
    assert(!ndis_cm_record_write("",0,&a,rec) && !ndis_cm_record_write("A\x01",0,&a,rec) && !ndis_cm_record_write("ROOT\\NET\\0000",2,&a,rec));
    printf("PASS round 33 persistent configuration record\n");
}
static int multi_has(const char *m,const char *id,unsigned index)
{
    for(unsigned at=0,i=0;m[at];at+=strlen(m+at)+1,i++) if(i==index) return !strcmp(m+at,id);
    return 0;
}
static void identities(void)
{
    char text[8];
    const uint8_t tcm[4]={0x50,0x6d,0x50,0x90};               /* 3Com 3C509B: TCM5090 */
    assert(ndis_isa_eisa_text(tcm,text) && !strcmp(text,"TCM5090"));
    const uint8_t bad[4]={0x80,0,0,0};assert(!ndis_isa_eisa_text(bad,text));
    assert(ndis_isa_eisa_valid("PNP80d6") && !ndis_isa_eisa_valid("PNP80G6") && !ndis_isa_eisa_valid("PN80D6") && !ndis_isa_eisa_valid("1NP80D6"));
    struct ndis_isa_identity d;
    const char compatible[1][8]={"PNP80D6"};
    assert(ndis_isa_pnp_identity(&d,"TCM5090",0,false,0x1234abcd,"TCM5090",0,0));
    assert(d.origin==NDIS_ISA_PNP && !strcmp(d.device_id,"ISAPNP\\TCM5090") && !strcmp(d.instance,"1234ABCD"));
    assert(multi_has(d.hardware_ids,"ISAPNP\\TCM5090",0) && multi_has(d.hardware_ids,"*TCM5090",1) && !d.compatible_ids[0]);
    assert(ndis_isa_id_rank(&d,"isapnp\\tcm5090")==31 && ndis_isa_id_rank(&d,"*TCM5090")==30 && !ndis_isa_id_rank(&d,"ISAPNP\\TCM5091"));
    /* Adaptec's multi-function card in the Windows 98 SE INFs. */
    assert(ndis_isa_pnp_identity(&d,"ADP1522",1,true,7,"ADP1522",compatible,1));
    assert(!strcmp(d.device_id,"ISAPNP\\ADP1522_DEV0001") && multi_has(d.compatible_ids,"*PNP80D6",0));
    assert(ndis_isa_id_rank(&d,"ISAPNP\\ADP1522_DEV0001")==31 && ndis_isa_id_rank(&d,"*PNP80D6")==15);
    assert(ndis_isa_id_rank(&d,"ISAPNP\\ADP1522_DEV0001")>ndis_isa_id_rank(&d,"*ADP1522") &&
           ndis_isa_id_rank(&d,"*ADP1522")>ndis_isa_id_rank(&d,"*PNP80D6"));
    assert(!ndis_isa_pnp_identity(&d,"TCM509",0,false,0,"TCM5090",0,0));
    /* smcirda.sys's SMC IrCC: ACPI and PnP BIOS forms. */
    const char cid[1][32]={"PNP0510"};
    assert(ndis_isa_firmware_identity(&d,true,"SMCF010",cid,1,3));
    assert(d.origin==NDIS_ISA_ACPI && !strcmp(d.device_id,"ACPI\\SMCF010") && !strcmp(d.instance,"0003"));
    assert(multi_has(d.hardware_ids,"ACPI\\SMCF010",0) && multi_has(d.hardware_ids,"*SMCF010",1) &&
           multi_has(d.compatible_ids,"ACPI\\PNP0510",0) && multi_has(d.compatible_ids,"*PNP0510",1));
    assert(ndis_isa_id_rank(&d,"*SMCF010")==30 && ndis_isa_id_rank(&d,"*PNP0510")==14);
    assert(ndis_isa_firmware_identity(&d,false,"SMCF010",0,0,12) && !strcmp(d.device_id,"BIOS\\*SMCF010") &&
           multi_has(d.hardware_ids,"*SMCF010",0) && ndis_isa_id_rank(&d,"*SMCF010")==31);
    assert(!ndis_isa_firmware_identity(&d,true,"SMC\\F010",0,0,0) && !ndis_isa_firmware_identity(&d,true,"",0,0,0));
    /* A legacy card installed from netnovel.inf's NE2000 Compatible model. */
    assert(ndis_isa_root_identity(&d,"*pnp80d6",0) && !strcmp(d.device_id,"ROOT\\NET\\0000") && !strcmp(d.instance,"0000") &&
           ndis_isa_id_rank(&d,"*PNP80D6")==31);
    assert(ndis_isa_root_identity(&d,"*PNP80D6",42) && !strcmp(d.device_id,"ROOT\\NET\\0042"));
    /* The package device record of each (package.h ndp_device order),
     * accepted by the manifest's validation, never a PCI function. */
    uint32_t key[8];struct ndp_device nd;
    assert(ndis_isa_pnp_identity(&d,"TCM5090",0,false,0x1234abcd,"TCM5090",0,0) && ndis_isa_device_key(&d,key));
    assert(key[0]==NDIS_ISA_DEVICE_BUS && key[1]==NDIS_ISA_PNP && key[2]==0 && key[3]==0x506d && key[4]==0x5090 &&
           key[5]==0x1234 && key[6]==0xabcd && !key[7]);
    memcpy(&nd,key,sizeof(nd));assert(ndp_device_valid(&nd) && ndp_device_nonpci(&nd) && NDP_DEVICE_NONPCI==NDIS_ISA_DEVICE_BUS);
    assert(ndis_isa_pnp_identity(&d,"ADP1522",1,true,7,"ADP1522",compatible,1) && ndis_isa_device_key(&d,key) && key[2]==1 && !key[5] && key[6]==7);
    assert(ndis_isa_firmware_identity(&d,true,"SMCF010",cid,1,3) && ndis_isa_device_key(&d,key) && key[1]==NDIS_ISA_ACPI && key[2]==3 &&
           key[3]==(('S'-'A'+1u)<<10|('M'-'A'+1u)<<5|('C'-'A'+1u)) && key[4]==0xf010);
    memcpy(&nd,key,sizeof(nd));assert(ndp_device_valid(&nd));
    assert(ndis_isa_firmware_identity(&d,true,"ACPI0003",0,0,9) && ndis_isa_device_key(&d,key) && key[3]==0xffff && key[4]==0xffff);
    assert(ndis_isa_root_identity(&d,"*PNP80D6",42) && ndis_isa_device_key(&d,key) && key[1]==NDIS_ISA_ROOT && key[2]==42 && key[4]==0x80d6);
    memcpy(&nd,key,sizeof(nd));assert(ndp_device_valid(&nd));
    nd.slot=5;assert(ndp_device_valid(&nd));nd.slot=6;assert(!ndp_device_valid(&nd));nd.slot=4;nd.revision=1;assert(!ndp_device_valid(&nd));
    struct ndp_device pci={0,3,0,0x10ec,0x8139,0,0,0x10};assert(ndp_device_valid(&pci) && !ndp_device_nonpci(&pci));
    pci.bus=256;assert(!ndp_device_valid(&pci));
    struct ndis_isa_identity forged=d;forged.instance[0]='x';assert(!ndis_isa_device_key(&forged,key));
    /* Attempt-record keys: the device's identity, never a slot. */
    char aid[16];uint16_t av=0,ap=0;
    assert(ndis_isa_attempt_id(&d,aid,&av,&ap) && !strcmp(aid,"ndisr0042") && av==0x41d0 && ap==0x80d6);   /* *PNP80D6: PNP=0x41d0 */
    assert(ndis_isa_pnp_identity(&d,"TCM5090",3,true,0x1234abcd,"TCM5090",0,0) && ndis_isa_attempt_id(&d,aid,&av,&ap) &&
           !strcmp(aid,"ndisp031234abcd") && strlen(aid)==15 && av==0x506d && ap==0x5090);
    assert(ndis_isa_firmware_identity(&d,true,"SMCF010",cid,1,3) && ndis_isa_attempt_id(&d,aid,&av,&ap) && !strcmp(aid,"ndisa0003"));
    assert(ndis_isa_pnp_identity(&d,"TCM5090",0x100,true,1,"TCM5090",0,0) && !ndis_isa_attempt_id(&d,aid,&av,&ap));
    printf("PASS round 33 non-PCI device identities and ranking\n");
}
/* --- The INF corpora (ignored inputs) --- */
static unsigned corpus_sections,corpus_refused,corpus_unallocated,corpus_files,corpus_pc_card;
static char *load(const char *path,size_t *n)
{
    FILE *f=fopen(path,"rb");if(!f) return 0;
    fseek(f,0,SEEK_END);long size=ftell(f);fseek(f,0,SEEK_SET);
    if(size<0 || size>(4l<<20)) { fclose(f);return 0; }
    char *d=malloc((size_t)size+1);
    if(d && fread(d,1,(size_t)size,f)!=(size_t)size) { free(d);d=0; }
    fclose(f);if(d) d[size]=0;*n=(size_t)size;return d;
}
/* ANSI INFs only (the corpora's LogConfig INFs are; UTF-16 ones skipped). */
static void inf_file(const char *path)
{
    size_t n;char *d=load(path,&n);if(!d) return;
    if(n>=2 && (((uint8_t)d[0]==0xff && (uint8_t)d[1]==0xfe) || ((uint8_t)d[0]==0xfe && (uint8_t)d[1]==0xff))) { free(d);return; }
    corpus_files++;
    /* Lines: comments stripped (outside quotes), CR removed. */
    char **lines=calloc(n+1,sizeof(char *));unsigned count=0;
    for(char *p=d;*p;) {
        char *e=p;while(*e && *e!='\n') e++;
        char *next=*e?e+1:e;*e=0;
        bool quoted=false;for(char *q=p;*q;q++) { if(*q=='"') quoted=!quoted;if(*q==';' && !quoted) { *q=0;break; } if(*q=='\r') *q=0; }
        lines[count++]=p;p=next;
    }
    /* Every LogConfig= value names sections. */
    for(unsigned i=0;i<count;i++) {
        char *l=lines[i];while(*l==' ' || *l=='\t') l++;
        if(strncasecmp(l,"LogConfig",9)) continue;
        char *eq=strchr(l,'=');if(!eq) continue;
        char *k=l;char *ke=eq;while(ke>k && (ke[-1]==' ' || ke[-1]=='\t')) ke--;
        if(ke-k!=9) continue;
        char names[512];snprintf(names,sizeof(names),"%s",eq+1);
        for(char *name=strtok(names,",");name;name=strtok(0,",")) {
            while(*name==' ' || *name=='\t') name++;
            char *ne=name+strlen(name);while(ne>name && (ne[-1]==' ' || ne[-1]=='\t')) *--ne=0;
            char header[160];snprintf(header,sizeof(header),"[%s]",name);
            for(unsigned j=0;j<count;j++) {
                char *h=lines[j];while(*h==' ' || *h=='\t') h++;
                char *he=h+strlen(h);while(he>h && (he[-1]==' ' || he[-1]=='\t')) he--;
                if((size_t)(he-h)!=strlen(header) || strncasecmp(h,header,strlen(header))) continue;
                static struct ndis_cm_requirements r;ndis_cm_requirements_init(&r);assert(ndis_cm_config_begin(&r));
                bool refused=false,pc_card=false;
                for(unsigned k2=j+1;k2<count;k2++) {
                    char *x=lines[k2];while(*x==' ' || *x=='\t') x++;
                    if(*x=='[') break;
                    char *e2=strchr(x,'=');if(!*x || !e2) continue;
                    char key[64],value[512];size_t kn=(size_t)(e2-x);
                    while(kn && (x[kn-1]==' ' || x[kn-1]=='\t')) kn--;
                    if(kn>=sizeof(key)) continue;
                    memcpy(key,x,kn);key[kn]=0;snprintf(value,sizeof(value),"%s",e2+1);
                    const char *why=0;
                    if(!ndis_cm_config_line(&r,key,value,&why)) {
                        /* PC Card overrides (PcCardConfig/MfCardConfig) are
                         * fx-cardbus's: counted apart. */
                        if(!strcmp(why,"logconfig-pc-card")) { pc_card=true;continue; }
                        refused=true;if(corpus_refused<16) printf("refused %s [%s] %s=%s: %s\n",path,name,key,value,why);
                    }
                }
                corpus_sections++;
                if(pc_card) { corpus_pc_card++;break; }
                if(refused) { corpus_refused++;break; }
                struct ndis_cm_assignment a;uint32_t problem;const char *why=0;held_count=0;
                if(r.config[0].priority<NDIS_LCPRI_IMPOSSIBLE && !ndis_cm_allocate(&r,0,0,&claims,&a,&problem,&why)) {
                    corpus_unallocated++;printf("unallocated %s [%s]: %s\n",path,name,why);
                }
                if(r.config[0].priority<NDIS_LCPRI_IMPOSSIBLE && r.config[0].count) {
                    uint8_t list[512];uint32_t bytes,size;
                    assert(ndis_cm_resource_list(&a,list,sizeof(list),&bytes) && ndis_pnp_cm_valid(list,bytes,&size) && size==bytes);
                }
                break;
            }
        }
    }
    free(lines);free(d);
}
static void corpus(const char *folder)
{
    DIR *dir=opendir(folder);if(!dir) { printf("corpus %s absent (ignored input)\n",folder);return; }
    unsigned before_sections=corpus_sections,before_files=corpus_files,before_refused=corpus_refused,before_un=corpus_unallocated,
             before_pc=corpus_pc_card;
    struct dirent *e;
    while((e=readdir(dir))) {
        size_t n=strlen(e->d_name);
        if(n<5 || strcasecmp(e->d_name+n-4,".inf")) continue;
        char path[1024];snprintf(path,sizeof(path),"%s/%s",folder,e->d_name);inf_file(path);
    }
    closedir(dir);
    printf("corpus %s: %u INF files, %u LogConfig sections, %u refused, %u without a free configuration, %u PC Card overrides (fx-cardbus)\n",
           folder,corpus_files-before_files,corpus_sections-before_sections,corpus_refused-before_refused,corpus_unallocated-before_un,
           corpus_pc_card-before_pc);
}
int main(int argc,char **argv)
{
    parse_and_allocate();resources_tab_and_resc();resource_lists();dma_channel_widths();records();identities();
    for(int i=1;i<argc;i++) corpus(argv[i]);
    assert(!corpus_refused && !corpus_unallocated);
    printf("PASS round 33 LogConfig corpora (%u sections)\n",corpus_sections);
    printf("busy checks %u\n",busy_calls);
    return 0;
}
