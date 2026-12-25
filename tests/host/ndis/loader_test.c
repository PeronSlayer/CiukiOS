/* SPDX-License-Identifier: GPL-2.0-only
 * Only authored synthetic images. These tests never open a driver pack. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/callback.h"
extern int user_accepts(const void *,uint32_t);
#define O 0x98u
#define T (O+224u)
#define BASE 0xc1000000u
static uint8_t raw[0x2400];
static unsigned allocations, frees, live, records, fences, quarantines, entries, exits;
static bool resident_ok=true, allocation_ok=true, fence_ok=true, claims_ok=true;
static uint32_t mapped_base=BASE;
static char last_record[512];
static void put(uint32_t at,uint32_t v) { pe_put32(raw+at,v); }
static uint32_t at(uint32_t rva) { return rva-0x2000+0x400; }
static void dir(unsigned i,uint32_t rva,uint32_t size) { put(O+96+i*8,rva); put(O+100+i*8,size); }
static void fixture(void) {
    memset(raw,0,sizeof(raw)); raw[0]='M';raw[1]='Z';put(60,0x80);put(0x80,0x4550);
    pe_put16(raw+0x84,0x14c);pe_put16(raw+0x86,2);pe_put16(raw+0x94,224);pe_put16(raw+0x96,0x102);
    pe_put16(raw+O,0x10b);put(O+16,0x1000);put(O+28,BASE);put(O+32,4096);put(O+36,512);
    put(O+56,0x4000);put(O+60,512);pe_put16(raw+O+68,1);put(O+92,16);
    put(T+8,512);put(T+12,0x1000);put(T+16,512);put(T+20,512);put(T+36,0x60000020);
    put(T+48,8192);put(T+52,0x2000);put(T+56,8192);put(T+60,1024);put(T+76,0xc0000040);
    memset(raw+512,0x90,512); raw[512]=0xc3;
}
static void import(const char *module,const char *name,uint32_t ordinal,bool fallback,bool bound) {
    dir(1,0x2000,40);put(at(0x2000),fallback?0:0x2100);
    put(at(0x2004),bound?123:0);put(at(0x200c),0x2080);put(at(0x2010),0x2120);
    strcpy((char *)raw+at(0x2080),module);
    uint32_t v=name?0x2140:0x80000000u|ordinal;
    put(at(0x2100),v);put(at(0x2120),bound&&!fallback?0xc1234567:v);
    if(name) strcpy((char *)raw+at(0x2142),name);
}
static void *allocate(void *ctx,uint32_t preferred,uint32_t n,uint32_t *base) {
    (void)ctx;(void)preferred;
    if(!allocation_ok) return 0;
    void *p=malloc(n);assert(p);allocations++;live++;*base=mapped_base;return p;
}
static void release(void *ctx,void *p,uint32_t n) {
    (void)ctx;(void)n;assert(live);live--;frees++;free(p);
}
static int resident(void *ctx,void *p,uint32_t n,uint32_t base) {
    (void)ctx;(void)p;(void)n;(void)base;return resident_ok;
}
static void record(void *ctx,const char *file,const char *module,const char *name,uint16_t ordinal,const char *reason) {
    (void)ctx;records++;
    if(module && name) snprintf(last_record,sizeof(last_record),"[ndis] load refused driver=%s import=%s!%s reason=%s",file,module,name,reason);
    else if(module) snprintf(last_record,sizeof(last_record),"[ndis] load refused driver=%s import=%s!#%u reason=%s",file,module,ordinal,reason);
}
static const struct ndis_export implemented[]={
    {"NDIS.SYS","FixtureFunction",11,8,NDIS_ABI_STDCALL,NDIS_FUNCTION,0xc2001000,true},
    {"NTOSKRNL.EXE","KeTickCount",42,0,NDIS_ABI_DATA,NDIS_DATA,0xc2002000,true},
    {"HAL.DLL","KfRaiseIrql",7,0,NDIS_ABI_FASTCALL,NDIS_FUNCTION,0xc2003000,true}
};
static struct ntimage_platform platform(void) {
    return (struct ntimage_platform){.memory={.allocate=allocate,.release=release},.resident=resident,
        .record=record,.exports=implemented,.export_count=3,.image_budget=65536};
}
static void reject(const char *why) {
    struct ntimage d={0};struct ntimage_platform p=platform();unsigned before=live;
    assert(!ntimage_load(&d,raw,sizeof(raw),"synthetic.sys",&p));
    if(!d.error.reason || strcmp(d.error.reason,why)) fprintf(stderr,"expected %s, got %s\n",why,d.error.reason?d.error.reason:"NULL");
    assert(d.error.reason && !strcmp(d.error.reason,why));assert(live==before && !d.loaded && !d.pe.image);
}
static void policies(void) {
    fixture();assert(!user_accepts(raw,sizeof(raw)));
    struct ntimage d={0};struct ntimage_platform p=platform();
    assert(ntimage_load(&d,raw,sizeof(raw),"synthetic.sys",&p));
    assert(!ndis_execution_available());assert(!ntimage_enter(&d,0,0));assert(!live && !d.loaded);
    pe_put16(raw+O+68,3);put(O+28,0x400000);assert(user_accepts(raw,sizeof(raw)));reject("kernel-requires-native-subsystem");
    fixture();put(O+16,0x2000);reject("driver-entry-not-executable");
    fixture();put(O+16,0x100);reject("driver-entry-not-executable");
    fixture();dir(9,0x2400,24);reject("driver-tls-unsupported");
    fixture();dir(13,0x2400,64);reject("driver-delay-imports-unsupported");
    fixture();put(T+60,0x600);reject("driver-section-truncated");
    fixture();p.image_budget=4096;d=(struct ntimage){0};assert(!ntimage_load(&d,raw,sizeof(raw),"budget.sys",&p));
    assert(!strcmp(d.error.reason,"network-image-budget"));
}
static void hostile(void) {
    fixture();raw[515]=0xfa;
    struct ntimage diagnostic={0};struct ntimage_platform pp=platform();
    assert(ntimage_load(&diagnostic,raw,sizeof(raw),"diagnostic.sys",&pp));
    assert(!diagnostic.scanned && diagnostic.scan_rva==0x1003);
    assert(ntimage_unload(&diagnostic));
    fixture();put(T+52,0x1000);reject("section-virtual-overlap");
    fixture();put(T+60,512);reject("driver-raw-overlap");
    fixture();put(T+20,0);reject("driver-raw-header-overlap");
    fixture();dir(1,0x3ff0,40);reject("directory-image-bounds");
    fixture();dir(3,0x1800,40);reject("rva-unmapped");
    fixture();dir(5,0x2700,12);put(at(0x2700),0xfffff000);put(at(0x2704),12);pe_put16(raw+at(0x2708),0x3fff);
    reject("relocation-target-bounds");
    fixture();dir(5,0x2700,12);put(at(0x2700),0x2000);put(at(0x2704),9);reject("relocation-block-size");
    fixture();import("NDIS.SYS","FixtureFunction",0,false,false);put(at(0x2100),0x8100000b);reject("import-ordinal-reserved-bits");
    fixture();import("NDIS.SYS","FixtureFunction",0,false,false);put(at(0x2100),0x3fff);reject("rva-bounds");
    /* fx-gta3: the directory Size does not bound the descriptor walk (ReactOS sysldr.c
     * MiResolveImageReferences and ldrpe.c ignore it); a list that reaches the image end
     * without a terminator is still refused. */
    fixture();import("NDIS.SYS","FixtureFunction",0,false,false);dir(1,0x2000,20);
    {struct ntimage d={0};struct ntimage_platform pp=platform();assert(ntimage_load(&d,raw,sizeof(raw),"short.sys",&pp));
     assert(pe_u32(d.pe.image+0x2120)==0xc2001000);assert(ntimage_unload(&d));assert(!live);}
    fixture();import("NDIS.SYS","FixtureFunction",0,false,false);dir(1,0x3fec,20);
    put(at(0x3fec),0x2100);put(at(0x3ff8),0x2080);put(at(0x3ffc),0x2120);reject("rva-bounds");
    fixture();allocation_ok=false;reject("image-map-failed");allocation_ok=true;
    fixture();resident_ok=false;reject("image-not-supervisor-pinned");resident_ok=true;
    fixture();mapped_base=0x100000;reject("image-not-supervisor-pinned");mapped_base=BASE;
    fixture();mapped_base=BASE+0x10000;reject("relocation-base-collision");mapped_base=BASE;
    fixture();mapped_base=0xfffff000;reject("image-address-wrap");mapped_base=BASE;
}
static void imports(void) {
    struct ntimage_platform p=platform();
    for(unsigned mode=0;mode<4;mode++) {
        fixture();import("ndis.sys",mode==1?0:"FixtureFunction",11,mode==2,mode==3);
        struct ntimage d={0};assert(ntimage_load(&d,raw,sizeof(raw),"synthetic.sys",&p));
        assert(pe_u32(d.pe.image+0x2120)==0xc2001000);assert(ntimage_unload(&d));assert(!live);
    }
    fixture();import("NTOSKRNL.EXE","KeTickCount",0,false,false);
    struct ntimage d={0};assert(ntimage_load(&d,raw,sizeof(raw),"data.sys",&p));
    assert(pe_u32(d.pe.image+0x2120)==0xc2002000);assert(ntimage_unload(&d));
    fixture();import("NTOSKRNL.EXE",0,42,false,false);d=(struct ntimage){0};
    assert(ntimage_load(&d,raw,sizeof(raw),"ordinal-data.sys",&p));
    assert(pe_u32(d.pe.image+0x2120)==0xc2002000);assert(ntimage_unload(&d));
    fixture();import("HAL.DLL","KfRaiseIrql",0,false,false);d=(struct ntimage){0};
    assert(ntimage_load(&d,raw,sizeof(raw),"fastcall.sys",&p));
    assert(pe_u32(d.pe.image+0x2120)==0xc2003000);assert(ntimage_unload(&d));
    fixture();import("NDIS.SYS","Unknown",0,false,false);reject("unknown-export");
    assert(strstr(last_record,"driver=synthetic.sys import=NDIS.SYS!Unknown reason=unknown-export"));
    fixture();import("NDIS.SYS",0,99,false,false);reject("unknown-export");assert(strstr(last_record,"NDIS.SYS!#99"));
    fixture();import("kernel32.dll","FixtureFunction",0,false,false);reject("unknown-module");
    fixture();import("NDIS.SYS","fixturefunction",0,false,false);reject("unknown-export");
    fixture();import("NDIS.SYS","FixtureFunction",0,true,true);put(at(0x2120),0xc1234567);reject("bound-iat-without-names");
    /* A later bad symbol rolls back even after the first IAT slot was patched. */
    fixture();import("NDIS.SYS","FixtureFunction",0,false,false);put(at(0x2104),0x80000063);put(at(0x2124),0x80000063);
    reject("unknown-export");assert(!live);
    size_t n;const struct ndis_export *table=ndis_exports(&n);assert(n);
    p.exports=0;
    for(size_t i=0;i<n;i++) {
        assert(!table[i].address && !table[i].ordinal);
        fixture();import(table[i].module,table[i].name,0,false,false);d=(struct ntimage){0};
        assert(!ntimage_load(&d,raw,sizeof(raw),"unimplemented.sys",&p));
        assert(!strcmp(d.error.reason,"unimplemented-export"));assert(!live);
    }
    uint16_t routine[]={'K','f','R','a','i','s','e','I','r','q','l'};
    assert(ndis_routine_address(implemented,3,routine,sizeof(routine),false)==0xc2003000);
    assert(!ndis_routine_address(implemented,3,routine,sizeof(routine),true));
    assert(!ndis_mm_get_system_routine_address(routine,sizeof(routine)));
    assert(!ndis_get_routine_address(routine,sizeof(routine)));
    assert(!ndis_routine_address(implemented,3,routine,3,false));
    routine[1]=0x100;assert(!ndis_routine_address(implemented,3,routine,sizeof(routine),false));
}
static int corrupt_next(void *ctx,const struct pe_import *i) {
    struct pe_image *p=ctx;
    /* fx-gta3: an out-of-image OriginalFirstThunk is now ignored for FirstThunk (ReactOS
     * LdrpSnapIAT); the fresh read of a FirstThunk written by a visitor must still fail closed. */
    if(i->descriptor==0) pe_put32(p->image+0x2014+16,0xfffffffcu);
    return 1;
}
static void modified_imports(void) {
    fixture();import("NDIS.SYS","FixtureFunction",0,false,false);
    dir(1,0x2000,60);memcpy(raw+at(0x2014),raw+at(0x2000),20);
    struct pe_image p;struct pe_error error={0};
    assert(pe_parse(&p,raw,sizeof(raw),&error,0));
    void *image=malloc(p.size);assert(image);assert(pe_copy_image(&p,image));
    assert(pe_validate_mechanism(&p));
    assert(!pe_walk_imports(&p,&p,0,corrupt_next));assert(!strcmp(error.reason,"rva-bounds"));
    free(image);
}
static void relocations(void) {
    fixture();dir(5,0x2700,12);put(at(0x2700),0x2000);put(at(0x2704),12);pe_put16(raw+at(0x2708),0x3600);
    put(at(0x2600),BASE+0x1234);mapped_base=BASE+0x10000;
    struct ntimage d={0};struct ntimage_platform p=platform();
    assert(ntimage_load(&d,raw,sizeof(raw),"reloc.sys",&p));
    assert(pe_u32(d.pe.image+0x2600)==mapped_base+0x1234);assert(ntimage_unload(&d));mapped_base=BASE;
    /* Overflow in the requested mapping is distinct from defined PE32 value wrap. */
    fixture();dir(5,0x2700,12);put(at(0x2700),0x2000);put(at(0x2704),12);pe_put16(raw+at(0x2708),0x5600);
    reject("relocation-type");
}
static bool bad_user_import;
static int user_import(void *ctx,const struct ndis_export *e,uint32_t *address)
{
    (void)ctx;
    *address=bad_user_import?e->address:0x500000+(e->address-0xc2000000);
    return 1;
}
static bool seal_ok=true;
static int seal_code(void *ctx,const struct pe_image *p) { (void)ctx;(void)p;return seal_ok; }
static struct ndis_flag_table flag_table;
static struct ndis_flag_workspace flag_workspace;
static unsigned discarded_pages;
static int release_init_page(void *ctx,uint32_t page)
{ (void)ctx;assert(page==0x2000 || page==0x3000);discarded_pages++;return 1; }
static int discard_init_model(void *ctx,struct pe_image *p)
{ return pe_discard(p,ctx,release_init_page); }
static void executable_import_data(void)
{
    for(unsigned fallback=0;fallback<2;fallback++) {
        fixture();import("NDIS.SYS","FixtureFunction",0,fallback,false);
        put(T+76,0xe2000040);raw[512]=0x9c;raw[at(0x2f00)]=0x9d;
        pe_put16(raw+at(0x2140),0x9d9c); /* hint bytes are data even inside executable INIT */
        dir(5,0x2700,12);put(at(0x2700),0x2000);put(at(0x2704),12);
        pe_put16(raw+at(0x2708),0x3600);put(at(0x2600),BASE+0x1234);
        struct ntimage d={0};struct ntimage_platform p=platform();
        p.user_host=true;p.user_import=user_import;mapped_base=0x100000;
        p.flag_table=&flag_table;p.flag_workspace=&flag_workspace;p.seal_code=seal_code;p.discard_init=discard_init_model;
        assert(ntimage_load(&d,raw,sizeof(raw),"imports-in-init.sys",&p));
        assert(d.flags_prepared && flag_table.count==2 && d.pe.image[0x1000]==0xcc && d.pe.image[0x2f00]==0xcc);
        assert(pe_u16(d.pe.image+0x2140)==0x9d9c && pe_u32(d.pe.image+0x2120)==0x501000);
        assert(!strcmp((char *)d.pe.image+0x2142,"FixtureFunction") && !flag_workspace.prepared_image);
        discarded_pages=0;assert(ntimage_discard_init(&d));
        assert(discarded_pages==2 && d.init_discarded && flag_table.count==1 && d.pe.image[0x1000]==0xcc);
        assert(!ntimage_executable(&d,0x102f00) && ndis_flags_valid(&d));
        assert(ntimage_discard_init(&d) && discarded_pages==2 && ntimage_unload(&d));
    }
    mapped_base=BASE;
}
/* fx-ndis round 18: compiler data between functions in a code section
 * (yk51x86.sys: ff ff ff ff ff ff 00 between int3 runs) is data when it
 * follows an int3, ends at the next int3, holds no flag/input opcode and no
 * relocation operand crosses it; otherwise the decoder's refusal stands. */
static void data_islands(void)
{
    static const struct { const char *name; uint8_t before, poison; bool reloc, ok; } cases[]={
        {"island.sys",0xcc,0,false,true},{"island-popf.sys",0xcc,0x9d,false,false},
        {"island-pushf.sys",0xcc,0x9c,false,false},{"island-iret.sys",0xcc,0xcf,false,false},
        {"island-ins.sys",0xcc,0x6d,false,false},{"island-no-int3.sys",0x90,0,false,false},
        {"island-reloc.sys",0xcc,0,true,false}};
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        fixture();
        raw[512]=0xc3;raw[513]=cases[i].before;                 /* ret; int3 (or nop) */
        memset(raw+514,0xff,6);raw[520]=0;raw[521]=0xcc;        /* the island, then int3 */
        if(cases[i].poison) raw[517]=cases[i].poison;
        /* The user host maps the image elsewhere: a data relocation, and
         * for the last case an operand at 0x1004 inside the island. */
        dir(5,0x2700,cases[i].reloc?24:12);put(at(0x2700),0x2000);put(at(0x2704),12);
        pe_put16(raw+at(0x2708),0x3600);put(at(0x2600),BASE+0x1234);
        if(cases[i].reloc) { put(at(0x270c),0x1000);put(at(0x2710),12);pe_put16(raw+at(0x2714),0x3004);put(516,BASE+0x1000); }
        struct ntimage d={0};struct ntimage_platform p=platform();
        p.user_host=true;p.user_import=user_import;mapped_base=0x100000;
        p.flag_table=&flag_table;p.flag_workspace=&flag_workspace;p.seal_code=seal_code;
        int loaded=ntimage_load(&d,raw,sizeof(raw),cases[i].name,&p);
        if(loaded!=cases[i].ok) fprintf(stderr,"%s: loaded=%d reason=%s rva=0x%x\n",cases[i].name,loaded,d.error.reason?d.error.reason:"",d.scan_rva);
        assert(loaded==cases[i].ok);
        if(loaded) { assert(d.flags_prepared && !flag_table.count && d.pe.image[0x1002]==0xff);assert(ntimage_unload(&d)); }
        else assert(d.scan_rva==0x1002 && !strncmp(d.error.reason,"instruction-",12) && !live && !flag_table.sealed);
    }
}
static void user_policy(void)
{
    struct ntimage d={0};struct ntimage_platform p=platform();
    p.user_host=true;p.user_import=user_import;mapped_base=0x100000;
    p.flag_table=&flag_table;p.flag_workspace=&flag_workspace;p.seal_code=seal_code;
    fixture();import("NTOSKRNL.EXE","KeTickCount",0,false,false);
    dir(5,0x2700,12);put(at(0x2700),0x2000);put(at(0x2704),12);
    pe_put16(raw+at(0x2708),0x3600);put(at(0x2600),BASE+0x1234);
    raw[512]=0xfa; /* admitted diagnostically, never executed by this model */
    assert(ntimage_load(&d,raw,sizeof(raw),"user.sys",&p));
    assert(d.pe.base==0x100000 && pe_u32(d.pe.image+0x2600)==0x101234);
    assert(pe_u32(d.pe.image+0x2120)==0x502000 && !d.scanned);
    assert(ntimage_unload(&d));
    bad_user_import=true;d=(struct ntimage){0};
    assert(!ntimage_load(&d,raw,sizeof(raw),"kernel-import.sys",&p));
    assert(!strcmp(d.error.reason,"user-import-unavailable") && !live);
    bad_user_import=false;mapped_base=BASE;d=(struct ntimage){0};
    assert(!ntimage_load(&d,raw,sizeof(raw),"kernel-va.sys",&p));
    assert(!strcmp(d.error.reason,"image-not-user-pinned") && !live);
    mapped_base=0x100000;fixture();dir(5,0x2700,12);
    put(at(0x2700),0x2000);put(at(0x2704),12);pe_put16(raw+at(0x2708),0x3600);
    put(at(0x2600),BASE+0x1234);
    raw[512]=0x9c;raw[1023]=0x66;d=(struct ntimage){0};
    assert(!ntimage_load(&d,raw,sizeof(raw),"truncated-flags.sys",&p));
    assert(!strcmp(d.error.reason,"instruction-truncated") && d.scan_rva==0x11ff);
    assert(!live && !d.flags_prepared && !flag_table.count && !flag_table.sealed);
    raw[1023]=0;d=(struct ntimage){0};
    assert(ntimage_load(&d,raw,sizeof(raw),"padded-flags.sys",&p));
    assert(flag_table.count==1 && d.pe.image[0x1000]==0xcc && !d.pe.image[0x11ff]);
    assert(ntimage_unload(&d) && !live && !flag_table.sealed && !flag_table.count);
    seal_ok=false;d=(struct ntimage){0};
    assert(!ntimage_load(&d,raw,sizeof(raw),"seal-failure.sys",&p));
    assert(!strcmp(d.error.reason,"flag-code-seal-failed") && !live);
    assert(!d.flags_prepared && !flag_table.count && !flag_table.sealed);
    seal_ok=true;put(T+36,0xe0000020);d=(struct ntimage){0};
    assert(ntimage_load(&d,raw,sizeof(raw),"writable-init.sys",&p));
    assert(d.flags_prepared && flag_table.count==1 && d.pe.image[0x1000]==0xcc);
    assert(ntimage_unload(&d) && !live);
    executable_import_data();
    data_islands();
    mapped_base=BASE;
}
bool registry_valid(int handle,gen_t generation) { return claims_ok && handle==7 && generation==11; }
int registry_quarantine(int handle,gen_t generation) { assert(handle==7 && generation==11);quarantines++;return 0; }
static bool fence(void *ctx,const char *why) { (void)ctx;assert(why);fences++;return fence_ok; }
static void trace(void *ctx,const char *event,const char *why,uint8_t level) {
    (void)ctx;(void)why;(void)level;if(!strcmp(event,"entry")) entries++;if(!strcmp(event,"exit")) exits++;
}
static struct ndis_callback boundary(struct ntimage *d) {
    return (struct ndis_callback){.image=d,.ops={.fence=fence,.record=trace},
        .claims={7},.generations={11},.claim_count=1,.dirql=5};
}
static int32_t NDIS_STDCALL sum(uint32_t a,uint32_t b) { return (int32_t)(a+b); }
static void callbacks(void) {
    fixture();struct ntimage d={0};struct ntimage_platform p=platform();
    assert(ntimage_load(&d,raw,sizeof(raw),"model.sys",&p));
    struct ndis_callback c=boundary(&d);int32_t result=0;
    assert(ndis_callback_model_call2(&c,BASE+0x1000,sum,3,4,0,10,20,&result));assert(result==7);
    assert(entries==1 && exits==1 && c.irql==0);
    assert(ndis_callback_begin(&c,BASE+0x1000,0,10,20));uint8_t old=99;
    assert(ndis_irql_raise(&c,1,&old)&&old==0);assert(ndis_irql_wait(&c));
    assert(ndis_irql_lower(&c,0));assert(ndis_irql_raise(&c,2,&old)&&old==0);
    assert(ndis_callback_begin(&c,BASE+0x1000,5,11,5));assert(ndis_callback_end(&c)&&c.irql==2);
    assert(ndis_irql_lower(&c,0));assert(ndis_callback_end(&c));assert(c.irql==0);
    /* Nonreturn is delivered independently while ACTIVE, with no end call. */
    assert(ndis_callback_begin(&c,BASE+0x1000,2,20,10));ndis_callback_watchdog(&c,29);assert(!d.quarantined);
    ndis_callback_watchdog(&c,30);assert(d.quarantined && fences==1 && quarantines==1 && c.fence_idle);
    assert(!ndis_callback_end(&c));assert(!ndis_callback_begin(&c,BASE+0x1000,0,40,10));
    assert(!ntimage_unload(&d)&&live==1);ndis_callback_fault(&c,"again");assert(fences==1);
    /* Fixture teardown only: foreign code was never executed or given DMA. */
    release(0,d.pe.image,d.pe.size);d.pe.image=0;
    for(unsigned mode=0;mode<5;mode++) {
        d=(struct ntimage){0};assert(ntimage_load(&d,raw,sizeof(raw),"fault-model.sys",&p));c=boundary(&d);
        assert(ndis_callback_begin(&c,BASE+0x1000,2,0,10));fence_ok=false;
        if(mode==0) ndis_callback_fault(&c,"synthetic-exception");
        if(mode==1) assert(!ndis_irql_wait(&c));
        if(mode==2) assert(!ndis_irql_raise(&c,0,&old));
        if(mode==3) assert(!ndis_irql_lower(&c,0));
        if(mode==4) assert(!ndis_callback_begin(&c,BASE+0x1000,2,1,10));
        assert(d.quarantined && !c.fence_idle && !ntimage_unload(&d));
        release(0,d.pe.image,d.pe.size);fence_ok=true;
    }
}
/* fx-ndis round 22 (lead decision 2): kernel export drivers. An exporter
 * (DllInitialize, a decorated stdcall name, a gap, a forwarder), imports bound
 * to it by name and ordinal through the host's module set, the refusals, the
 * raw dependency walk and the dependency-first load plan (cycle, missing,
 * limit, malformed). */
static void exports_fixture(void) {
    fixture();
    dir(0,0x2200,0x100);
    put(at(0x2200+12),0x22a0);put(at(0x2200+16),1);put(at(0x2200+20),4);put(at(0x2200+24),3);
    put(at(0x2200+28),0x2240);put(at(0x2200+32),0x2250);put(at(0x2200+36),0x2260);
    put(at(0x2240),0x1000);put(at(0x2244),0x1010);put(at(0x2248),0);put(at(0x224c),0x2280); /* ordinal 4: a forwarder */
    put(at(0x2250),0x2270);put(at(0x2254),0x2290);put(at(0x2258),0x22b0);
    pe_put16(raw+at(0x2260),0);pe_put16(raw+at(0x2262),1);pe_put16(raw+at(0x2264),3);
    strcpy((char *)raw+at(0x2270),"DllInitialize");strcpy((char *)raw+at(0x2280),"OTHER.Thing");
    strcpy((char *)raw+at(0x2290),"_Helper@4");strcpy((char *)raw+at(0x22a0),"EXPORT.SYS");
    strcpy((char *)raw+at(0x22b0),"Forwarded");
    put(O+28,0xc5000000u);   /* its own preferred base: no relocation directory */
}
static uint8_t *chain_file(const char *const *modules,unsigned count,uint32_t *bytes) {
    fixture();
    dir(1,0x2000,20u*(count+1u));
    for(unsigned i=0;i<count;i++) {
        uint32_t d=0x2000+20*i,name=0x2180+32*i;
        put(at(d),0x2100);put(at(d+12),name);put(at(d+16),0x2120);
        strcpy((char *)raw+at(name),modules[i]);
    }
    put(at(0x2100),0x2140);put(at(0x2120),0x2140);strcpy((char *)raw+at(0x2142),"Anything");
    uint8_t *copy=malloc(sizeof(raw));assert(copy);memcpy(copy,raw,sizeof(raw));*bytes=sizeof(raw);return copy;
}
struct plan_files { const char *name[NDIS_HOST_MODULES+2]; uint8_t *file[NDIS_HOST_MODULES+2]; uint32_t bytes[NDIS_HOST_MODULES+2]; unsigned count,fetches; };
static int plan_fetch(void *ctx,const char *module,const void **file,uint32_t *bytes) {
    struct plan_files *f=ctx;f->fetches++;
    for(unsigned i=0;i<f->count;i++) if(!strcmp(f->name[i],module)) { *file=f->file[i];*bytes=f->bytes[i];return 1; }
    return 0;
}
static void plan_add(struct plan_files *f,const char *name,const char *const *imports,unsigned count) {
    f->name[f->count]=name;f->file[f->count]=chain_file(imports,count,&f->bytes[f->count]);f->count++;
}
static void plan_free(struct plan_files *f) { for(unsigned i=0;i<f->count;i++) free(f->file[i]);memset(f,0,sizeof(*f)); }
static int collect(void *ctx,const char *module) {
    char *out=ctx;strcat(out,module);strcat(out,";");return 1;
}
static void modules(void) {
    char name[NDIS_MODULE_NAME];
    assert(ndis_module_name("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\nvnrm.sys",name) && !strcmp(name,"NVNRM.SYS"));
    assert(ndis_module_name("drivers/NvSnpu.Sys",name) && !strcmp(name,"NVSNPU.SYS"));
    assert(!ndis_module_name("dir/",name) && !ndis_module_name("0123456789012345678901234567890123.sys",name));
    /* The exporter. */
    exports_fixture();mapped_base=0xc5000000u;
    struct ntimage_platform p=platform();struct ntimage exporter={0};
    assert(ntimage_load(&exporter,raw,sizeof(raw),"export.sys",&p));
    uint32_t a=0;const char *why=0;
    assert(ntimage_export(&exporter,"_Helper@4",0,&a,&why) && a==0xc5001010u && !why);
    assert(ntimage_export(&exporter,0,1,&a,&why) && a==0xc5001000u);
    assert(ntimage_export(&exporter,0,2,&a,&why) && a==0xc5001010u);
    assert(!ntimage_export(&exporter,0,3,&a,&why) && !strcmp(why,"module-export-missing") && !a);   /* a gap */
    assert(!ntimage_export(&exporter,0,5,&a,&why) && !strcmp(why,"module-export-missing"));
    assert(!ntimage_export(&exporter,0,0,&a,&why) && !strcmp(why,"module-export-missing"));        /* below Base */
    assert(!ntimage_export(&exporter,"Forwarded",0,&a,&why) && !strcmp(why,"module-export-forwarder"));
    assert(!ntimage_export(&exporter,"dllinitialize",0,&a,&why) && !strcmp(why,"module-export-missing")); /* case-sensitive */
    assert(!ntimage_export(&exporter,"Missing",0,&a,&why) && !strcmp(why,"module-export-missing"));
    assert(ntimage_dll_initialize(&exporter)==0xc5001000u && !ntimage_dll_unload(&exporter));
    struct ndis_module_set set={0};
    assert(ndis_module_add(&set,&exporter,"C:\\drivers\\export.sys") && set.count==1 && !strcmp(set.module[0].name,"EXPORT.SYS"));
    assert(!ndis_module_add(&set,&exporter,"EXPORT.SYS") && set.count==1);                         /* already present */
    struct ntimage absent={0};assert(!ndis_module_add(&set,&absent,"OTHER.SYS"));                 /* not loaded */
    /* Imports bound to it: by name, by ordinal, refused. */
    const struct { const char *name; uint32_t ordinal,expect; const char *reason; } cases[]={
        {"_Helper@4",0,0xc5001010u,0},{0,1,0xc5001000u,0},{"Missing",0,0,"module-export-missing"},
        {0,3,0,"module-export-missing"},{"Forwarded",0,0,"module-export-forwarder"}};
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        fixture();import("export.sys",cases[i].name,cases[i].ordinal,false,false);
        mapped_base=BASE;struct ntimage importer={0};struct ntimage_platform q=platform();q.modules=&set;
        last_record[0]=0;int loaded=ntimage_load(&importer,raw,sizeof(raw),"importer.sys",&q);
        if(cases[i].expect) {
            assert(loaded && pe_u32(importer.pe.image+0x2120)==cases[i].expect);
            /* The host's code: the importer's and the export driver's sections. */
            assert(ntimage_executable(&importer,BASE+0x1000) && ntimage_executable(&importer,0xc5001010u) &&
                   !ntimage_executable(&importer,0xc5002000u) && !ntimage_executable(&exporter,BASE+0x1000));
            assert(ntimage_unload(&importer));
        }
        else assert(!loaded && strstr(last_record,cases[i].reason) && strstr(last_record,"import=export.sys!"));
    }
    /* Without the set, the module is unknown to the host. */
    fixture();import("EXPORT.SYS","_Helper@4",0,false,false);
    { struct ntimage importer={0};struct ntimage_platform q=platform();assert(!ntimage_load(&importer,raw,sizeof(raw),"importer.sys",&q)); }
    mapped_base=BASE;assert(ntimage_unload(&exporter));
    /* The raw dependency walk, in import-directory order. */
    { const char *const list[]={"NTOSKRNL.EXE","nvnrm.sys","HAL.DLL"};uint32_t n=0;uint8_t *f=chain_file(list,3,&n);
      char seen[128]="";assert(ntimage_dependencies(f,n,collect,seen) && !strcmp(seen,"NTOSKRNL.EXE;nvnrm.sys;HAL.DLL;"));
      assert(!ntimage_dependencies(f,100,collect,seen));                                            /* truncated */
      pe_put16(f+0x84,0x200);assert(!ntimage_dependencies(f,n,collect,seen));free(f); }               /* not i386 */
    /* The plan: nvefd -> NVNRM -> NVSNPU, with NDIS/NT/HAL from the host. */
    struct plan_files files={0};struct ndis_module_plan plan;
    { const char *const root[]={"NDIS.SYS","NTOSKRNL.EXE","NVNRM.SYS"};
      const char *const nrm[]={"HAL.DLL","NTOSKRNL.EXE","NVSNPU.SYS"};const char *const snpu[]={"NTOSKRNL.EXE"};
      plan_add(&files,"NVNRM.SYS",nrm,3);plan_add(&files,"NVSNPU.SYS",snpu,1);plan_add(&files,"ROOT.SYS",root,3);
      assert(ndis_module_plan("nvefd2k.sys",files.file[2],files.bytes[2],plan_fetch,&files,&plan,&why));
      assert(plan.count==2 && !strcmp(plan.name[0],"NVSNPU.SYS") && !strcmp(plan.name[1],"NVNRM.SYS") && files.fetches==2);
      /* A module two images import is planned once. */
      const char *const both[]={"NVSNPU.SYS","nvnrm.sys"};files.fetches=0;
      plan_add(&files,"BOTH.SYS",both,2);
      assert(ndis_module_plan("both.sys",files.file[3],files.bytes[3],plan_fetch,&files,&plan,&why) && plan.count==2 &&
             !strcmp(plan.name[0],"NVSNPU.SYS") && !strcmp(plan.name[1],"NVNRM.SYS") && files.fetches==2);
      /* No export driver needed. */
      assert(ndis_module_plan("root.sys",files.file[1],files.bytes[1],plan_fetch,&files,&plan,&why) && !plan.count);
      plan_free(&files); }
    { const char *const a[]={"B.SYS"};const char *const b[]={"A.SYS"};const char *const root[]={"A.SYS"};
      plan_add(&files,"A.SYS",a,1);plan_add(&files,"B.SYS",b,1);plan_add(&files,"R.SYS",root,1);
      assert(!ndis_module_plan("r.sys",files.file[2],files.bytes[2],plan_fetch,&files,&plan,&why) && !strcmp(why,"module-import-cycle") &&
             !strcmp(plan.failed,"A.SYS") && !plan.count);
      plan_free(&files); }
    { const char *const root[]={"NTOSKRNL.EXE","ABSENT.SYS"};plan_add(&files,"R.SYS",root,2);
      assert(!ndis_module_plan("r.sys",files.file[0],files.bytes[0],plan_fetch,&files,&plan,&why) && !strcmp(why,"module-not-found") &&
             !strcmp(plan.failed,"ABSENT.SYS"));
      const char *const self[]={"R.SYS"};plan_add(&files,"S.SYS",self,1);
      assert(!ndis_module_plan("r.sys",files.file[1],files.bytes[1],plan_fetch,&files,&plan,&why) && !strcmp(why,"module-import-cycle"));
      const char *const folder[]={"..\\X.SYS"};plan_add(&files,"F.SYS",folder,1);
      assert(!ndis_module_plan("f.sys",files.file[2],files.bytes[2],plan_fetch,&files,&plan,&why) && !strcmp(why,"module-name"));
      plan_free(&files); }
    { char text[NDIS_HOST_MODULES+1][16];const char *names[NDIS_HOST_MODULES+1];
      for(unsigned i=0;i<=NDIS_HOST_MODULES;i++) { snprintf(text[i],sizeof(text[i]),"M%u.SYS",i);names[i]=text[i]; }
      for(unsigned i=0;i<=NDIS_HOST_MODULES;i++) plan_add(&files,names[i],i<NDIS_HOST_MODULES?&names[i+1]:0,i<NDIS_HOST_MODULES);
      const char *const root[]={"M1.SYS"};plan_add(&files,"R.SYS",root,1);
      assert(!ndis_module_plan("m0.sys",files.file[0],files.bytes[0],plan_fetch,&files,&plan,&why) && !strcmp(why,"module-limit"));
      /* The capacity boundary follows the host's supported image count. */
      assert(ndis_module_plan("m1.sys",files.file[2],files.bytes[2],plan_fetch,&files,&plan,&why) && plan.count==NDIS_HOST_MODULES-2 &&
             !strcmp(plan.name[0],names[NDIS_HOST_MODULES]) && !strcmp(plan.name[NDIS_HOST_MODULES-3],"M3.SYS"));
      files.bytes[3]=64;
      assert(!ndis_module_plan("m1.sys",files.file[2],files.bytes[2],plan_fetch,&files,&plan,&why) && !strcmp(why,"module-malformed") &&
             !strcmp(plan.failed,"M3.SYS"));
      plan_free(&files); }
    puts("PASS round 22 export drivers: exports by name/ordinal (gap, forwarder, case), module-set binding and refusals, dependency walk, load plan (shared, cycle, missing, folder, limit, malformed)");
}
int main(void) {
    policies();hostile();imports();modified_imports();relocations();user_policy();callbacks();modules();
    assert(!live && allocations==frees && records && quarantines==6);
    puts("PASS shared PE/kernel policy imports ordinals data rollback fault nonreturn IRQL model");fflush(stdout);return 0;
}
