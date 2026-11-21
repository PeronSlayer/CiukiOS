/* fx-sshchk: the Add/Remove Programs inventory on the trial machine's real
 * layout (upd12m, 2026-11-21: PROGRAMS listed Readme.htm, Common Files,
 * Sierra On-Line, areatest and Installers, and missed Half-Life, Worms
 * Armageddon and the Quake III demo). The production provider
 * (apps/control/programs.c) is read the way both front-ends read it:
 * cp_program_inventory_load then cp_program_page, as the PROGRAMS command
 * (apps/terminal/admin_users_native.c programs_list) and the Control Panel's
 * scan (apps/control/main.c scan_programs) do.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/programs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
static struct cp_program_store store;
static int registry_error;
/* The keys the installers write (HKLM\Software\Microsoft\Windows\
 * CurrentVersion\Uninstall): InstallShield 5 (Half-Life, Worms Armageddon)
 * registers DisplayName and UninstallString "<WINDOWS>\IsUninst.exe
 * -f"<folder>\Uninst.isu"", VISE (the Quake III Arena demo) "uninstal.exe
 * <folder>\INSTALL.LOG"; neither writes InstallLocation or EstimatedSize.
 * A runtime registers itself as SystemComponent=1. */
static int registry(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;assert(cap>=4);
    if(registry_error)return registry_error;
    memset(out,0,4*sizeof(*out));
    strcpy(out[0].key,"Half-Life");strcpy(out[0].name,"Half-Life");
    strcpy(out[0].command,"C:\\WINDOWS\\IsUninst.exe -f\"C:\\SIERRA\\Half-Life\\Uninst.isu\" -c\"C:\\SIERRA\\Half-Life\\UNINST.DLL\"");
    strcpy(out[1].key,"Worms Armageddon");strcpy(out[1].name,"Worms Armageddon");
    strcpy(out[1].command,"C:\\WINDOWS\\IsUninst.exe -f\"C:\\Team17\\Worms Armageddon\\Uninst.isu\"");
    strcpy(out[2].key,"Quake III Arena Demo");strcpy(out[2].name,"Quake III Arena Demo");
    strcpy(out[2].command,"C:\\WINDOWS\\uninstal.exe C:\\Q3Ademo\\INSTALL.LOG");
    strcpy(out[3].key,"{4A03706F-666A-4037-7777-5F2748764D10}");strcpy(out[3].name,"Runtime support");
    strcpy(out[3].command,"MsiExec.exe /I{4A03706F-666A-4037-7777-5F2748764D10}");out[3].system_component=1;
    return 4;
}
static int game(void *ctx,unsigned id,int remove,uint32_t *bytes)
{(void)ctx;(void)remove;*bytes=4096;return id==2;} /* DOOM only */
static void file(const char *rel,const void *bytes,size_t count)
{
    char path[1024];snprintf(path,sizeof(path),"%s%s",store.root,rel);
    for(char *p=path+strlen(store.root)+1;*p;p++)if(*p=='/'){*p=0;mkdir(path,0700);*p='/';}
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(bytes,1,count,f)==count);assert(!fclose(f));
}
static void sized(const char *rel,size_t count)
{char *b=calloc(1,count);assert(b);file(rel,b,count);free(b);}
static void pe(const char *rel)
{
    unsigned char h[256]={'M','Z'};h[60]=128;memcpy(h+128,"PE\0\0",4);file(rel,h,sizeof(h));
}
static void link_file(const char *rel,const char *name,const char *target)
{
    struct desk_launch_record r={.show=1};strcpy(r.label,name);strcpy(r.target,target);
    uint8_t b[4096];unsigned n=desk_link_encode(&r,b,sizeof(b));assert(n);file(rel,b,n);
}
/* fx-sshchk decision 5: an in-memory ARPCache. */
static struct { char key[260]; int64_t stamp; uint64_t bytes; } cache[8];
static unsigned cached; static int cache_refuse;
static int cache_get(void *ctx,const char *key,int64_t stamp,uint64_t *bytes)
{
    (void)ctx;for(unsigned i=0;i<8;i++)if(cache[i].key[0] && !strcmp(cache[i].key,key)){if(cache[i].stamp!=stamp)return -ESTALE;*bytes=cache[i].bytes;return 0;}
    return -ENOENT;
}
static void cache_put(void *ctx,const char *key,int64_t stamp,uint64_t bytes)
{
    (void)ctx;if(cache_refuse)return;
    for(unsigned i=0;i<8;i++)if(!cache[i].key[0] || !strcmp(cache[i].key,key)){
        if(!cache[i].key[0])cached++;
        snprintf(cache[i].key,sizeof(cache[i].key),"%s",key);cache[i].stamp=stamp;cache[i].bytes=bytes;return;}
}
static struct desk_uninstall_entry entries[64];
static int inventory(void)
{
    int loaded=cp_program_inventory_load(&store);
    int count=loaded<0 && loaded!=-ENOMEM ? loaded : cp_program_page(&store,entries,64,NULL);
    cp_program_inventory_release(&store);return count;
}
static const struct desk_uninstall_entry *named(int n,const char *name)
{for(int i=0;i<n;i++)if(!strcmp(entries[i].name,name))return &entries[i];return NULL;}
int main(int argc,char **argv)
{
    assert(argc==2);
    store=(struct cp_program_store){.root=argv[1],.registry_list=registry,.game=game,.profile="/Windows/Profiles/u000003e8"};
    /* /Programs as the trial machine has it (ProgramFilesDir C:\Programs). */
    pe("/Programs/Common Files/Microsoft Shared/MSVCRT.DLL");
    pe("/Programs/Sierra On-Line/WON/WONSWAP.EXE");
    link_file("/Windows/Start Menu/Programs/Sierra/Sierra Utilities/Register.lnk","Sierra Utilities","C:\\Programs\\Sierra On-Line\\WON\\WONSWAP.EXE");
    file("/Programs/areatest","\177ELF",4);
    pe("/Programs/Installers/Q3ADemo.exe");
    sized("/Programs/Readme.htm",4096);
    link_file("/Windows/Start Menu/Programs/Readme.htm.lnk","Readme.htm","C:\\Programs\\Readme.htm");
    file("/Programs/MyTool","\177ELF native tool",16);                 /* a native program: listed */
    file("/Programs/Docs/manual.txt","text",4);                         /* a folder of documents: never */
    link_file("/Windows/Start Menu/Programs/Manual.lnk","Manual","C:\\Programs\\Docs\\manual.txt");
    /* The installed games, outside /Programs. */
    pe("/SIERRA/Half-Life/hl.exe");file("/SIERRA/Half-Life/Uninst.isu","isu",3);sized("/SIERRA/Half-Life/valve/pak0.pak",200000);
    link_file("/Windows/Start Menu/Programs/Sierra/Half-Life/Half-Life.lnk","Half-Life","C:\\SIERRA\\Half-Life\\hl.exe");
    link_file("/Windows/Start Menu/Programs/Sierra/Half-Life/Readme.lnk","Readme","C:\\SIERRA\\Half-Life\\readme.txt");
    pe("/Team17/Worms Armageddon/WA.exe");file("/Team17/Worms Armageddon/Uninst.isu","isu",3);sized("/Team17/Worms Armageddon/Data/gfx.dir",150000);
    pe("/Q3Ademo/quake3.exe");file("/Q3Ademo/INSTALL.LOG","log",3);sized("/Q3Ademo/demoq3/pak0.pk3",300000);
    for(unsigned pass=0;pass<2;pass++){
        /* pass 0: the store as both front-ends hold it; pass 1: the same
         * through cp_program_list, the bounded paged provider's base. */
        int n=pass ? cp_program_list(&store,entries,64) : inventory();
        assert(n>0 && !store.registry_state);
        static const char *const never[]={"Common Files","Sierra On-Line","Sierra Utilities","areatest","Installers","Readme.htm","Docs","Manual","Runtime support"};
        for(unsigned k=0;k<sizeof(never)/sizeof(*never);k++)
            if(named(n,never[k])){fprintf(stderr,"unexpected row: %s\n",never[k]);assert(0);}
        const struct desk_uninstall_entry *hl=named(n,"Half-Life"),*worms=named(n,"Worms Armageddon"),*q3=named(n,"Quake III Arena Demo");
        assert(hl && worms && q3 && named(n,"MyTool") && named(n,"DOOM (shareware)") && !named(n,"System fonts") && !named(n,"CiukiDOS kernel"));   /* decision 1 */
        assert(hl->kind==DESK_PROGRAM_WIN32 && !strcmp(hl->location,"/SIERRA/Half-Life") && hl->disk_bytes>=200000 && !hl->no_remove);
        assert(!strcmp(worms->location,"/Team17/Worms Armageddon") && worms->disk_bytes>=150000);
        assert(!strcmp(q3->location,"/Q3Ademo") && q3->disk_bytes>=300000);
        for(int i=1;i<n;i++)assert(strcasecmp(entries[i-1].name,entries[i].name)<=0);
    }
    puts("PASS fx-sshchk inventory on the trial machine's layout: registered Half-Life/Worms/Quake III demo with their folders' sizes; no shared folder, document, unregistered Windows folder, in-box program or system component");
    /* The registry service unreachable (the SSH session's EPIPE): the
     * native rows stay and the state says the Windows rows are missing. */
    registry_error=-EPIPE;
    int n=inventory();assert(n>0 && store.registry_state==-EPIPE && !named(n,"Half-Life") && named(n,"MyTool"));
    registry_error=0;n=inventory();assert(store.registry_state==0 && named(n,"Half-Life"));
    puts("PASS fx-sshchk an unreachable Uninstall registry is reported (registry_state), never passed off as no Windows programs");
    /* fx-sshchk decision 5: the ARPCache. A second scan reads the sizes from the cache;
     * a changed install folder is walked again; an unwritable cache (a standard user) still sizes. */
    store.size_cache_get=cache_get;store.size_cache_put=cache_put;
    store.size_walks=0;n=inventory();
    unsigned first=store.size_walks;assert(first>=3 && cached>=3);
    const struct desk_uninstall_entry *hl=named(n,"Half-Life");assert(hl);uint64_t hl_bytes=hl->disk_bytes;assert(hl_bytes>=200000);
    store.size_walks=0;n=inventory();assert(store.size_walks==0);
    hl=named(n,"Half-Life");assert(hl && hl->disk_bytes==hl_bytes);
    sized("/SIERRA/Half-Life/update.pak",50000);   /* an update writes into the folder */
    store.size_walks=0;n=inventory();assert(store.size_walks==1);
    hl=named(n,"Half-Life");assert(hl && hl->disk_bytes>=hl_bytes+50000);
    cache_refuse=1;cached=0;for(unsigned i=0;i<sizeof(cache)/sizeof(*cache);i++)cache[i].key[0]=0;
    store.size_walks=0;n=inventory();assert(store.size_walks>=3 && !cached && named(n,"Worms Armageddon")->disk_bytes>=150000);
    puts("PASS fx-sshchk decision 5: program sizes cached (ARPCache) and walked again when the install folder changes");
    return 0;
}
