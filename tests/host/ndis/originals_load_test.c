/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 18: the owner's original NDIS miniports (the local driver
 * pack, read-only, never copied or committed) through the production PE
 * loader in its user-host form, as the driver host loads them: PE policy,
 * relocation to a user VA, every import bound to an implemented NDIS/NT/HAL
 * export, the flag-site patch of IF-changing instructions and the code seal.
 * This is the structural part of the lead's ndis-yk51x86-structural-load
 * run; DriverEntry/MiniportInitialize execution remains QEMU/hardware
 * evidence. Usage: originals_load <pack root> <log file>. Every .sys file
 * importing NDIS.SYS is loaded, one at a time, at most NDIS_IMAGE_LIMIT
 * bytes held; the log keeps the totals, each refusal reason with its count
 * and at most sixteen files per reason. The Marvell/SysKonnect yk51x86.sys
 * must load (Round 10: 76 imports, 0 missing). Round 19: every Realtek
 * RTL8139/810x miniport of the pack (Rtnic.sys, the Windows 98/ME driver
 * round 17 selects, and Rtlnic.sys/Rtlnicxp.sys) must load; the log lists
 * every loaded image and the RVA of each instruction refusal. Round 21: the
 * families data inside code sections refused (round21 below). */
#define _XOPEN_SOURCE 700
#include <assert.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "src/kernel/ndis/ntimage.h"
#include "src/kernel/ndis/flags.h"
static struct ndis_flag_table flag_table;
static struct ndis_flag_workspace flag_workspace;
/* Round 20: relocation tables beyond the initial operand array grow, as
 * the kernel binding grows them (installed.c workspace_allocate). */
static void *grow(void *ctx,uint32_t bytes) { (void)ctx;return malloc(bytes); }
static void shrink(void *ctx,void *p,uint32_t bytes) { (void)ctx;(void)bytes;free(p); }
static void *allocate(void *ctx,uint32_t preferred,uint32_t n,uint32_t *base)
{ (void)ctx;(void)preferred;void *p=calloc(1,n);*base=0x00400000u;return p; }
static void release(void *ctx,void *p,uint32_t n) { (void)ctx;(void)n;free(p); }
static int resident(void *ctx,void *p,uint32_t n,uint32_t base) { (void)ctx;(void)p;(void)n;(void)base;return 1; }
/* The host user host maps each implemented export to a read-only veneer
 * (user_memory.c user_import); here, a distinct user address per export. */
static int user_import(void *ctx,const struct ndis_export *e,uint32_t *address)
{ (void)ctx;*address=0x10000000u+(uint32_t)(e->address&0x0fffffffu);return 1; }
static int seal_code(void *ctx,const struct pe_image *p) { (void)ctx;(void)p;return 1; }
static char refused_import[160];
static void record(void *ctx,const char *file,const char *module,const char *name,uint16_t ordinal,const char *reason)
{
    (void)ctx;(void)file;(void)ordinal;
    if(module && name && !refused_import[0]) snprintf(refused_import,sizeof(refused_import),"%s!%s (%s)",module,name,reason);
}
#define REASONS 64u
static struct { char reason[200]; unsigned count; char files[16][160]; } reasons[REASONS];
static unsigned ndis_files, loaded, refused, skipped, yukon_loaded, yukon_seen, realtek_loaded, realtek_seen;
/* Round 20: the families its exports, switch forms and relocation growth
 * unlocked; every copy must load. */
static const char *const round20[]={"bcmwl5.sys","bcmwl5a.sys","bcm4sbe5.sys","bcm4sbxp.sys","ixgb325.sys","ixgb3251.sys",
                                    "e1e5032.sys","EL99XN51.sys","EL99XND5.sys","nvenet.sys","pcx500.sys"};
static unsigned round20_seen,round20_loaded;
/* Round 21: data inside code sections (strings a relocation targets, the
 * linker's merged read-only block, one more switch form); every copy of
 * these Atheros, Cisco, Intersil and Intel PRO/Wireless miniports must load. */
static const char *const round21[]={"ar5211.sys","ar52119x.sys","csco21.sys","AEIWLNDS.SYS","wl50nd4.sys","wl50nd5.sys",
                                    "w29n50.sys","w29n51.sys","w39n50.sys","w39n51.sys","w70n5.sys","w70n51.sys"};
static unsigned round21_seen,round21_loaded;
#define LOADED_LINES 128u
static char loaded_names[LOADED_LINES][160];
static FILE *log_file;
static int imports_ndis(const uint8_t *bytes,size_t n)
{
    for(size_t i=0;i+8<=n;i++) if(!strncasecmp((const char *)bytes+i,"NDIS.SYS",8)) return 1;
    return 0;
}
static void note(const char *reason,const char *path,uint32_t rva)
{
    unsigned i=0;
    while(i<REASONS && reasons[i].count && strcmp(reasons[i].reason,reason)) i++;
    if(i==REASONS) i=REASONS-1;
    if(!reasons[i].count) snprintf(reasons[i].reason,sizeof(reasons[i].reason),"%s",reason);
    const char *leaf=strstr(path,"third_party/");leaf=leaf?leaf:path;
    if(reasons[i].count<16) {
        if(rva) snprintf(reasons[i].files[reasons[i].count],sizeof(reasons[i].files[0]),"%.140s RVA 0x%x",leaf,(unsigned)rva);
        else snprintf(reasons[i].files[reasons[i].count],sizeof(reasons[i].files[0]),"%.159s",leaf);
    }
    reasons[i].count++;
}
static int visit(const char *path,const struct stat *st,int type,struct FTW *ftw)
{
    (void)ftw;
    if(type!=FTW_F) return 0;
    size_t len=strlen(path);
    if(len<4 || strcasecmp(path+len-4,".sys")) return 0;
    if(st->st_size<=0 || st->st_size>(off_t)NDIS_IMAGE_LIMIT) { skipped++;return 0; }
    FILE *f=fopen(path,"rb");if(!f) { skipped++;return 0; }
    uint8_t *bytes=malloc((size_t)st->st_size);
    size_t n=bytes?fread(bytes,1,(size_t)st->st_size,f):0;fclose(f);
    if(!bytes || n!=(size_t)st->st_size || !imports_ndis(bytes,n)) { free(bytes);return 0; }
    ndis_files++;
    const char *leaf=strrchr(path,'/');leaf=leaf?leaf+1:path;
    int yukon=!strcasecmp(leaf,"yk51x86.sys");yukon_seen+=yukon;
    int realtek=!strcasecmp(leaf,"Rtnic.sys") || !strcasecmp(leaf,"Rtlnic.sys") || !strcasecmp(leaf,"Rtlnicxp.sys");realtek_seen+=realtek;
    int unlocked=0;for(unsigned i=0;i<sizeof(round20)/sizeof(round20[0]);i++) unlocked|=!strcasecmp(leaf,round20[i]);
    round20_seen+=(unsigned)unlocked;
    int data21=0;for(unsigned i=0;i<sizeof(round21)/sizeof(round21[0]);i++) data21|=!strcasecmp(leaf,round21[i]);
    round21_seen+=(unsigned)data21;
    struct ntimage d={0};
    struct ntimage_platform p={.memory={.allocate=allocate,.release=release},.resident=resident,.record=record,
        .image_budget=NDIS_IMAGE_LIMIT,.user_host=true,.user_import=user_import,.flag_table=&flag_table,
        .flag_workspace=&flag_workspace,.seal_code=seal_code};
    refused_import[0]=0;
    if(ntimage_load(&d,bytes,(uint32_t)n,leaf,&p)) {
        if(loaded<LOADED_LINES) { const char *rel=strstr(path,"third_party/");rel=rel?rel:path;
            const char *pack_rel=strchr(rel,')');snprintf(loaded_names[loaded],sizeof(loaded_names[0]),"%.159s",pack_rel?pack_rel+2:rel); }
        loaded++;yukon_loaded+=yukon;realtek_loaded+=realtek;round20_loaded+=(unsigned)unlocked;round21_loaded+=(unsigned)data21;
        assert(ntimage_unload(&d));
    } else {
        refused++;
        char why[200];
        snprintf(why,sizeof(why),"%s%s%s",d.error.reason?d.error.reason:"load-refused",refused_import[0]?": ":"",refused_import);
        note(why,path,!strncmp(why,"instruction-",12)?(uint32_t)d.scan_rva:0);
        if(realtek) fprintf(log_file,"Realtek miniport refused: %s (%s)\n",why,path);
        if(yukon) fprintf(log_file,"yk51x86.sys refused: %s at RVA 0x%x (%s)\n",why,(unsigned)d.scan_rva,path);
        if(unlocked) fprintf(log_file,"round 20 family refused: %s (%s)\n",why,path);
        if(data21) fprintf(log_file,"round 21 family refused: %s at RVA 0x%x (%s)\n",why,(unsigned)d.scan_rva,path);
    }
    free(bytes);
    return 0;
}
int main(int argc,char **argv)
{
    assert(argc==3);
    flag_workspace.allocate=grow;flag_workspace.release=shrink;
    log_file=fopen(argv[2],"w");assert(log_file);
    assert(!nftw(argv[1],visit,16,FTW_PHYS));
    fprintf(log_file,"NDIS miniports (.sys importing NDIS.SYS): %u; loaded: %u; refused: %u; unreadable or over %u bytes: %u\n",
            ndis_files,loaded,refused,NDIS_IMAGE_LIMIT,skipped);
    for(unsigned i=0;i<REASONS && reasons[i].count;i++) {
        fprintf(log_file,"%4u  %s\n",reasons[i].count,reasons[i].reason);
        for(unsigned k=0;k<reasons[i].count && k<16;k++) fprintf(log_file,"        %s\n",reasons[i].files[k]);
    }
    for(unsigned i=0;i<loaded && i<LOADED_LINES;i++) fprintf(log_file,"loaded: %s\n",loaded_names[i]);
    assert(!fclose(log_file));
    printf("original miniports: %u NDIS images, %u loaded, %u refused; yk51x86.sys %u of %u loaded; Realtek Rtnic/Rtlnic/Rtlnicxp %u of %u loaded\n",
           ndis_files,loaded,refused,yukon_loaded,yukon_seen,realtek_loaded,realtek_seen);
    assert(yukon_seen && yukon_loaded==yukon_seen);
    assert(realtek_seen>=5 && realtek_loaded==realtek_seen);
    printf("round 20 families (Broadcom bcmwl5/bcm4sbe5/bcm4sbxp, Intel ixgb325/e1e5032, 3Com EL99XN51/EL99XND5, NVIDIA nvenet, Cisco pcx500): %u of %u loaded\n",
           round20_loaded,round20_seen);
    assert(round20_seen>=20 && round20_loaded==round20_seen);
    printf("round 21 families (Atheros ar5211/ar52119x, Cisco csco21, Intersil AEIWLNDS, wl50nd4/5, Intel PRO/Wireless w29n5x/w39n5x/w70n5x): %u of %u loaded\n",
           round21_loaded,round21_seen);
    assert(round21_seen>=25 && round21_loaded==round21_seen);
    printf("PASS original miniports structural load\n");
    return 0;
}
