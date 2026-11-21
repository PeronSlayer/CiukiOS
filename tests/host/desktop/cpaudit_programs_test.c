/* SPDX-License-Identifier: MIT
 * cpaudit: Add/Remove Programs inventory cost on a populated system.
 * Fixture: an Uninstall registry with InstallShield, Windows Installer (MSI
 * product codes), NSIS and Inno Setup keys (HKLM and HKCU), the bundled
 * games, DOS Box programs, the image's in-box /Programs, user programs, DOS
 * games under /Games and a Start menu of program groups. Every registry
 * enumeration costs 13 simulated round trips per key, as the desktop adapter
 * (apps/desktop/win32_registry.c: ENUM_KEY, OPEN, six string and four DWORD
 * queries, CLOSE) costs against the registry service.
 * The trial machine's panel never finished this inventory: each /Games and
 * /Programs folder without an uninstall key enumerated the whole registry
 * again (registry_contains). Built with -DCPAUDIT_BASELINE against the
 * previous programs.c, the first assertion block fails ("CPAUDIT-1"). */
#include "../../../apps/control/programs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define KEYS 48
static struct desk_uninstall_entry registry_keys[KEYS];
static unsigned enumerations,simulated_rpcs;
static char root[512];
static void cost(void)
{
    /* 13 round trips per key at 40 us each: the fixture's stand-in for the
     * service's per-call account checks (6 ms typical, 300-500 ms worst on
     * the trial machine's log). */
    simulated_rpcs+=13u*KEYS;
    struct timespec t={0,(long)KEYS*13L*40000L};while(nanosleep(&t,&t)){}
}
static int registry_list(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;enumerations++;cost();
    unsigned n=0;
    for(unsigned i=0;i<KEYS && n<cap;i++)out[n++]=registry_keys[i];
    if(n)out[0].inventory_more=KEYS>cap;
    return (int)n;
}
static int registry_page(void *ctx,struct desk_uninstall_entry *out,unsigned cap,const struct desk_uninstall_entry *after)
{
    (void)ctx;enumerations++;cost();
    unsigned count=0,more=0;
    for(unsigned i=0;i<KEYS;i++)desk_program_offer(out,cap,&count,&more,after,&registry_keys[i]);
    if(count)out[0].inventory_more=more;
    return (int)count;
}
static int registry_check(void *ctx,const char *key)
{
    (void)ctx;for(unsigned i=0;i<KEYS;i++)if(!strcmp(registry_keys[i].key,key))return 1;
    return 0;
}
static int game(void *ctx,unsigned id,int remove,uint32_t *bytes)
{ (void)ctx;assert(!remove && id && id<=5);*bytes=4u<<20;return 1; }
static int dos_titles(void *ctx,char *text,unsigned cap)
{ (void)ctx;snprintf(text,cap,"KEEN\t512\nPRINCE\t96\nOWN:TETRIS\t40\n");return 3; }
static void file(const char *rel,const void *bytes,size_t n)
{
    char path[1024];snprintf(path,sizeof(path),"%s%s",root,rel);
    char dir[1024];snprintf(dir,sizeof(dir),"%s",path);
    for(char *p=dir+strlen(root)+1;*p;p++)if(*p=='/'){*p=0;mkdir(dir,0755);*p='/';}
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(bytes,1,n,f)==n);assert(!fclose(f));
}
static void link_file(const char *rel,const char *label,const char *target)
{
    struct desk_launch_record r={.show=1};snprintf(r.label,sizeof(r.label),"%s",label);snprintf(r.target,sizeof(r.target),"%s",target);
    uint8_t b[4096];unsigned n=desk_link_encode(&r,b,sizeof(b));assert(n);file(rel,b,n);
}
static uint64_t now_ms(void)
{ struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u; }
static void fixture(void)
{
    static const char *const publishers[]={"InstallShield","Windows Installer","Nullsoft","Inno Setup"};   /* l10n-ignore */
    for(unsigned i=0;i<KEYS;i++){
        struct desk_uninstall_entry *e=&registry_keys[i];memset(e,0,sizeof(*e));
        unsigned kind=i%4;char folder[64];snprintf(folder,sizeof(folder),"App%02u",i);
        if(kind==0)snprintf(e->key,sizeof(e->key),"InstallShield_{%08X-1111-2222-3333-444455556666}",i);
        else if(kind==1)snprintf(e->key,sizeof(e->key),"{%08X-AAAA-BBBB-CCCC-DDDDEEEEFFFF}",i);
        else if(kind==2)snprintf(e->key,sizeof(e->key),"%sApp %02u",i%8==2 ? "HKCU/" : "",i);
        else snprintf(e->key,sizeof(e->key),"App%02u_is1",i);
        snprintf(e->name,sizeof(e->name),"Installed %s %02u",publishers[kind],i);
        snprintf(e->publisher,sizeof(e->publisher),"%s Fixture",publishers[kind]);
        snprintf(e->version,sizeof(e->version),"%u.%u",1+i%3,i);
        e->estimated_kb=100u+i;
        if(kind==1)snprintf(e->command,sizeof(e->command),"MsiExec.exe /X{%08X-AAAA-BBBB-CCCC-DDDDEEEEFFFF}",i);
        else snprintf(e->command,sizeof(e->command),"\"C:\\Program Files\\%s\\uninst.exe\"",folder);
        snprintf(e->location,sizeof(e->location),"C:\\Program Files\\%s",folder);
        if(i%5==0)snprintf(e->icon,sizeof(e->icon),"\"C:\\Program Files\\%s\\app.exe\",0",folder);
        char rel[260];snprintf(rel,sizeof(rel),"/Program Files/%s/app.exe",folder);file(rel,"MZ",2);
        snprintf(rel,sizeof(rel),"/Windows/Start Menu/Programs/%s/%s.lnk",publishers[kind],folder);
        char target[260];snprintf(target,sizeof(target),"C:\\Program Files\\%s\\app.exe",folder);link_file(rel,e->name,target);
    }
    /* The image's in-box programs and user programs. */
    static const char *const inbox[]={"desktop","files","tasks","ciuknote","ciukide","control","terminal","regedit","hwreport","resmeter",
        "schedtask","sysinfo","sysmon","logview","calc","charmap","clock","help","mixer","music","paint","viewer","wordpad","lua",
        "quickview","diskmaint","printspool","tcc","setup","netsurf","mail","mplayer","dosbox","demo","gfxdemo"};
    for(unsigned i=0;i<sizeof(inbox)/sizeof(*inbox);i++){char rel[128];snprintf(rel,sizeof(rel),"/Programs/%s",inbox[i]);file(rel,"\177ELF",4);}
    for(unsigned i=0;i<12;i++){char rel[128];snprintf(rel,sizeof(rel),"/Programs/UserTool%02u",i);file(rel,"\177ELF",4);}
    for(unsigned i=0;i<10;i++){
        char rel[160],target[160],label[64];
        snprintf(rel,sizeof(rel),"/Games/Game%02u/GAME.EXE",i);file(rel,"MZ",2);
        snprintf(rel,sizeof(rel),"/Games/Game%02u/DATA/LEVEL.DAT",i);file(rel,"data",4);
        snprintf(rel,sizeof(rel),"/Games/Game%02u.ciuki",i);snprintf(target,sizeof(target),"C:\\Games\\Game%02u\\GAME.EXE",i);
        snprintf(label,sizeof(label),"DOS Game %02u",i);link_file(rel,label,target);
    }
    for(unsigned i=0;i<40;i++){
        char rel[160],target[160],label[64];snprintf(rel,sizeof(rel),"/Windows/Start Menu/Programs/Accessories/Tool %02u.lnk",i);
        snprintf(target,sizeof(target),"/Programs/UserTool%02u",i%12);snprintf(label,sizeof(label),"Tool %02u",i);link_file(rel,label,target);
    }
    file("/Windows/Desktop/.keep","",0);file("/Documents/Desktop/.keep","",0);file("/System/fonts/a.ttf","f",1);
    file("/Windows/Profiles/u000003e8/Start Menu/Programs/.keep","",0);file("/Windows/Profiles/u000003e8/Documents/Desktop/.keep","",0);
}
/* fx-sshchk: 64 rows, so the 81-row inventory still takes two pages. */
#define PAGE 64
static unsigned find(const struct desk_uninstall_entry *e,int n,const char *name)
{ for(int i=0;i<n;i++)if(!strcmp(e[i].name,name))return 1;return 0; }
int main(int argc,char **argv)
{
    assert(argc==2);snprintf(root,sizeof(root),"%s",argv[1]);
    fixture();
    struct cp_program_store store={.root=root,.registry_list=registry_list,.registry_page=registry_page,.registry_check=registry_check,
        .game=game,.dos_titles=dos_titles,.profile="/Windows/Profiles/u000003e8"};
    struct desk_uninstall_entry *all=calloc(512,sizeof(*all));assert(all);
    /* CPAUDIT-1: one listing reads the registry once, within a second. */
    enumerations=0;uint64_t start=now_ms();
    int n=cp_program_list(&store,all,512);
    uint64_t elapsed=now_ms()-start;
    fprintf(stderr,"cpaudit listing: entries=%d enumerations=%u simulated_rpcs=%u ms=%llu\n",n,enumerations,simulated_rpcs,(unsigned long long)elapsed);
    /* The listing itself, for the differential check against the previous
     * engine (test_cpaudit.py runs both on the same tree). */
    if(getenv("CPAUDIT_DUMP"))for(int i=0;i<n;i++)printf("ENTRY %s|%s|%s|%u|%u|%u|%llu|%s\n",all[i].name,all[i].key,all[i].location,all[i].kind,
        all[i].no_remove,all[i].system_component,(unsigned long long)all[i].disk_bytes,all[i].icon);
    if(enumerations!=1 || elapsed>=1000){fprintf(stderr,"CPAUDIT-1 registry enumerated %u times in one listing (%llu ms)\n",enumerations,(unsigned long long)elapsed);return 1;}
    /* fx-sshchk: the 35 in-box /Programs entries are Windows Setup components, not rows. */
    for(int i=0;i<n;i++)assert(strncmp(all[i].location,"/Programs/",10) || !all[i].system_component);
#ifdef CPAUDIT_BASELINE
    assert(n==KEYS+5+3+35+12+10+3);
#else
    assert(n==KEYS+5+3+12+10);   /* fx-sshchk decision 1: the 3 protected CiukiOS rows are CiukiOS Setup components */
#endif
    for(unsigned i=0;i<KEYS;i++)assert(find(all,n,registry_keys[i].name));
    assert(find(all,n,"DOOM (shareware)") && find(all,n,"KEEN (MS-DOS program)") && find(all,n,"TETRIS (MS-DOS program)"));
    assert(find(all,n,"DOS Game 03"));
    for(int i=0;i<n;i++)if(!strcmp(all[i].location,"/Programs/UserTool07"))   /* its Start menu shortcut names it */
        assert(!strcmp(all[i].name,"Tool 07") || !strcmp(all[i].name,"Tool 19") || !strcmp(all[i].name,"Tool 31"));
    for(int i=0;i<n;i++)if(!strcmp(all[i].name,"Installed Windows Installer 01"))
        assert(!strcmp(all[i].icon,"/Windows/Start Menu/Programs/Windows Installer/App01.lnk"));
    for(int i=0;i<n;i++)if(!strcmp(all[i].name,"Installed InstallShield 00"))assert(!strcmp(all[i].icon,"/Program Files/App00/app.exe|0"));
    puts("PASS cpaudit Add/Remove: one registry enumeration per listing on a populated system (48 keys, 81 entries), under 1 s");
    /* CPAUDIT-2: the first page reads the registry once as well. */
    struct desk_uninstall_entry *page=calloc(96,sizeof(*page));assert(page);
    enumerations=0;start=now_ms();
    int first=cp_program_page(&store,page,PAGE,NULL);
    elapsed=now_ms()-start;
    if(enumerations!=1){fprintf(stderr,"CPAUDIT-2 first page enumerated the registry %u times\n",enumerations);return 1;}
    assert(first==PAGE && page[0].inventory_more);
    puts("PASS cpaudit Add/Remove: the first page reads the registry once");
#ifndef CPAUDIT_BASELINE
    /* The scan's inventory: one enumeration, then every page and the focus
     * search are slices of it, identical to the bounded paged path. */
    struct cp_program_store scan=store;scan.registry_reads=0;
    enumerations=0;start=now_ms();
    int loaded=cp_program_inventory_load(&scan);
    elapsed=now_ms()-start;
    assert(loaded==n && scan.inventory && enumerations==1 && scan.registry_reads==1 && elapsed<1000);
    struct desk_uninstall_entry *legacy=calloc(96,sizeof(*legacy)),*cursor=calloc(1,sizeof(*cursor));assert(legacy && cursor);
    unsigned pages=0,total=0;int have=0;
    for(;;){
        unsigned before=enumerations;
        int a=cp_program_page(&scan,page,PAGE,have ? cursor : NULL);
        assert(enumerations==before);   /* a slice of the inventory */
        before=enumerations;
        int b=cp_program_page(&store,legacy,PAGE,have ? cursor : NULL);
        /* The bounded paged path: its page, and on a later page one paged
         * pass for the claimed directories (never one per folder). */
        assert(enumerations-before==(have ? 1u+2u : 1u));
        assert(a==b && a>0);
        for(int i=0;i<a;i++)assert(desk_program_identity(&page[i],&legacy[i]) && !strcmp(page[i].name,legacy[i].name) && !strcmp(page[i].icon,legacy[i].icon));
        assert(!!page[0].inventory_more==!!legacy[0].inventory_more);
        pages++;total+=(unsigned)a;
        if(!page[0].inventory_more)break;
        *cursor=page[a-1];have=1;
    }
    assert(pages==2 && total==(unsigned)n);
    cp_program_inventory_release(&scan);assert(!scan.inventory && !scan.shortcut_index);
    puts("PASS cpaudit Add/Remove: one inventory per scan; its pages equal the bounded paged path without another enumeration");
    /* A closed panel ends the scan at the next entry. */
    volatile int cancel=1;struct cp_program_store closing=store;closing.cancel=&cancel;
    enumerations=0;assert(cp_program_inventory_load(&closing)==-ECANCELED && !closing.inventory && !enumerations);
    puts("PASS cpaudit Add/Remove: a cancelled scan stops before reading the registry");
    free(legacy);free(cursor);
#endif
    free(page);free(all);
    return 0;
}
