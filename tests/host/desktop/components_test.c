/* Real catalogue, fake mounted CD and existing uninstall cleanup.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/components.h"
#include "../../../apps/control/programs.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
static int administrator=1;
static unsigned progress;
static unsigned admin_checks, revoke_after;
static int fail_cleanup,fail_restored;
static struct cp_program_store programs;
static int admin(void *ctx) { (void)ctx; return administrator && (!revoke_after || ++admin_checks<=revoke_after); }
static int cleanup(void *ctx,const char *path)
{ (void)ctx; if (fail_cleanup && !strcmp(path,"/Programs/mines")) return -EIO; return !strncmp(path,"/Programs/",10) && !strchr(path+10,'/') ? cp_program_shortcuts(&programs,path) : 0; }
static int restored(void *ctx,const char *path)
{ (void)ctx; if (fail_restored && !strcmp(path,"/Programs/mines")) return -EIO; return cp_program_restore_shortcut(&programs,path); }
static void advanced(void *ctx,unsigned done,unsigned total)
{ (void)ctx; assert(done<=total); progress=done*100/total; }
static void fixture_path(char out[1024],const char *path)
{ int n=snprintf(out,1024,"%s%s",programs.root,path); assert(n>0 && n<1024); }
static int exists(const char *path)
{ char full[1024]; fixture_path(full,path); return !access(full,F_OK); }
/* Fixture SYSTEM job: publish bytes and their verification bit together.
 * The kernel/FAT transaction itself is covered by system_services_test.c. */
static unsigned serviced_user_add,serviced_user_remove;
static int service(void *ctx,const char *id,const char *path,const char *source,int install)
{
    (void)ctx; (void)id; char full[1024],line[1024]; unsigned char state[2080]={0};
    if (!strcmp(path,"/WINDOWS/WIN.INI")) { if (install) serviced_user_add++; else serviced_user_remove++; }
    fixture_path(full,"/System/SFC.CMP"); FILE *f=fopen(full,"rb");
    if (f) { assert(fread(state,1,sizeof(state),f)==sizeof(state) && !fclose(f)); }
    fixture_path(full,CP_COMPONENT_CATALOG); f=fopen(full,"rb"); assert(f);
    struct sha256_ctx sha; sha256_init(&sha); unsigned index=0;
    while (fgets(line,sizeof(line),f)) {
        sha256_update(&sha,line,strlen(line));
        if (!strncmp(line,"F\t",2)) {
            char *entry=strrchr(line,'\t'); assert(entry); entry[strlen(entry)-1]=0;
            if (!strcmp(entry+1,path)) {
                if (install) state[32+index/8]&=(unsigned char)~(1u<<(index%8));
                else state[32+index/8]|=(unsigned char)(1u<<(index%8));
            }
            index++;
        }
    }
    assert(!fclose(f)); sha256_final(&sha,state);
    fixture_path(full,path);
    if (install) {
        FILE *in=fopen(source,"rb"); assert(in); char bytes[4]; assert(fread(bytes,1,4,in)==4 && !fclose(in));
        f=fopen(full,"wb"); assert(f && fwrite(bytes,1,4,f)==4 && !fclose(f));
    } else assert(!unlink(full) || errno==ENOENT);
    fixture_path(full,"/System/SFC.CMP"); f=fopen(full,"wb");
    assert(f && fwrite(state,1,sizeof(state),f)==sizeof(state) && !fclose(f)); return 0;
}
static void link_file(const char *label,const char *target)
{
    struct desk_launch_record r={.show=1}; snprintf(r.label,sizeof(r.label),"%s",label); snprintf(r.target,sizeof(r.target),"%s",target);
    uint8_t *bytes=malloc(DESK_LINK_BYTES); assert(bytes); unsigned n=desk_link_encode(&r,bytes,DESK_LINK_BYTES); assert(n);
    char path[1024],rel[260]; snprintf(rel,sizeof(rel),"/Windows/Start Menu/Programs/%s.lnk",label); fixture_path(path,rel);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(bytes,1,n,f)==n && !fclose(f)); free(bytes);
}
static long read_fixture(const char *path,char *out,size_t cap)
{
    char full[1024]; fixture_path(full,path); FILE *f=fopen(full,"rb"); if (!f) return -1;
    size_t n=fread(out,1,cap,f); assert(!ferror(f) && !fclose(f)); return (long)n;
}
static void write_fixture(const char *path,const char *bytes,size_t n,const char *mode)
{ char full[1024]; fixture_path(full,path); FILE *f=fopen(full,mode); assert(f && fwrite(bytes,1,n,f)==n && !fclose(f)); }
/* A catalogue edit must make the whole catalogue invalid; the original returns. */
static void refused_catalogue(struct cp_component_store *s,const char *saved,size_t n,const char *extra)
{
    struct cp_component rows[CP_COMPONENT_MAX];
    write_fixture(CP_COMPONENT_CATALOG,saved,n,"wb"); write_fixture(CP_COMPONENT_CATALOG,extra,strlen(extra),"ab");
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==-EINVAL);
    assert(cp_components_change(s,"windows",CP_COMPONENT_REMOVE)==-EINVAL && exists("/System/Win32/w32srv"));
    write_fixture(CP_COMPONENT_CATALOG,saved,n,"wb");
}
/* fx-safedisc round 8: WIN.INI is user data, as on Windows 98: installed when
 * absent, never verified, never removed, outside the row's count and state. */
static void user_data_lifecycle(struct cp_component_store *s,unsigned win)
{
    static const char edit[]="[ciuki]\r\nuser=1\r\n";
    static char saved[1<<20]; char buffer[256],line[1024]; struct cp_component rows[CP_COMPONENT_MAX];
    long n=read_fixture(CP_COMPONENT_CATALOG,saved,sizeof(saved)); assert(n>0 && (size_t)n<sizeof(saved));
    unsigned records=0,users=0; char last[260]="";
    { char full[1024]; fixture_path(full,CP_COMPONENT_CATALOG); FILE *f=fopen(full,"rb"); assert(f);
      while (fgets(line,sizeof(line),f)) {
          if (!strncmp(line,"F\t",2)) { assert(!users); records++; char *path=strrchr(line,'\t'); snprintf(last,sizeof(last),"%s",path+1); }
          if (!strncmp(line,"U\t",2)) { users++; assert(!strcmp(line,"U\twindows\t/WINDOWS/WIN.INI\n")); }
      }
      assert(!fclose(f)); }
    assert(users==1 && records && !strcmp(last,"/WINDOWS/WIN.INI\n"));
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10);
    assert(rows[win].files==1 && rows[win].bytes==4 && rows[win].present==1 && !rows[win].pending);
    write_fixture("/WINDOWS/WIN.INI",edit,sizeof(edit)-1,"ab");                 /* a program writes its profile */
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && rows[win].present==1 && !rows[win].pending);
    assert(!cp_components_change(s,"windows",CP_COMPONENT_REMOVE) && progress==100);   /* no -EBUSY */
    assert(!exists("/System/Win32/w32srv"));
    assert(read_fixture("/WINDOWS/WIN.INI",buffer,sizeof(buffer))==(long)(4+sizeof(edit)-1) && !memcmp(buffer+4,edit,sizeof(edit)-1));
    /* Without the SYSTEM job no verification bit is written: w32srv alone
     * disagrees (pending 1); WIN.INI, present or absent, never does. */
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && !rows[win].present && rows[win].pending==1);
    char full[1024]; fixture_path(full,"/WINDOWS/WIN.INI"); assert(!unlink(full));
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && !rows[win].present && rows[win].pending==1);
    assert(!cp_components_change(s,"windows",CP_COMPONENT_ADD) && progress==100);      /* absent: the CD's default */
    assert(exists("/System/Win32/w32srv") && read_fixture("/WINDOWS/WIN.INI",buffer,sizeof(buffer))==4 && !memcmp(buffer,"test",4));
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && rows[win].present==1 && !rows[win].pending);
    write_fixture("/WINDOWS/WIN.INI",edit,sizeof(edit)-1,"ab");
    assert(!cp_components_change(s,"windows",CP_COMPONENT_ADD));                        /* present: the user's stays */
    assert(read_fixture("/WINDOWS/WIN.INI",buffer,sizeof(buffer))==(long)(4+sizeof(edit)-1));
    /* The SYSTEM job: never asked to remove user data, asked to add it only when absent. */
    s->service=service; serviced_user_add=serviced_user_remove=0;
    assert(!cp_components_change(s,"windows",CP_COMPONENT_REMOVE) && !exists("/System/Win32/w32srv"));
    assert(!serviced_user_remove && read_fixture("/WINDOWS/WIN.INI",buffer,sizeof(buffer))==(long)(4+sizeof(edit)-1));
    assert(!cp_components_change(s,"windows",CP_COMPONENT_ADD) && exists("/System/Win32/w32srv") && !serviced_user_add);
    assert(!unlink(full));
    assert(!cp_components_change(s,"windows",CP_COMPONENT_REMOVE) && !cp_components_change(s,"windows",CP_COMPONENT_ADD));
    assert(serviced_user_add==1 && !serviced_user_remove && read_fixture("/WINDOWS/WIN.INI",buffer,sizeof(buffer))==4);
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && rows[win].present==1 && !rows[win].pending);
    s->service=NULL; fixture_path(full,"/System/SFC.CMP"); assert(!unlink(full));
    /* U records: after every F record, one per file, naming that component's file. */
    char bad[1200]; unsigned long size=4;
    refused_catalogue(s,saved,(size_t)n,"U\twindows\t/WINDOWS/OTHER.INI\n");
    refused_catalogue(s,saved,(size_t)n,"U\tgames-native\t/WINDOWS/WIN.INI\n");
    refused_catalogue(s,saved,(size_t)n,"U\tnone\t/WINDOWS/WIN.INI\n");
    refused_catalogue(s,saved,(size_t)n,"U\twindows\t/windows/win.ini\n");
    refused_catalogue(s,saved,(size_t)n,"U\twindows\t/WINDOWS/WIN.INI\textra\n");
    snprintf(bad,sizeof(bad),"F\twindows\tF%07u.BIN\t%lu\t%064d\t/WINDOWS/ZZZ.DLL\n",records,size,0);
    refused_catalogue(s,saved,(size_t)n,bad);
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && rows[win].present==1);
    /* The same F record without the catalogue's U record is valid (the
     * callback intent is bound to the catalogue's hash: drop it first). */
    fixture_path(full,"/Windows/Start Menu/Programs/SETUP.PND"); assert(!unlink(full) || errno==ENOENT);
    write_fixture(CP_COMPONENT_CATALOG,saved,(size_t)n-strlen("U\twindows\t/WINDOWS/WIN.INI\n"),"wb");
    write_fixture(CP_COMPONENT_CATALOG,bad,strlen(bad),"ab");
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && rows[win].files==3);
    write_fixture(CP_COMPONENT_CATALOG,saved,(size_t)n,"wb");
    assert(cp_components_list(s,rows,CP_COMPONENT_MAX)==10 && rows[win].files==1 && rows[win].present==1);
}
static void shared_source_lifecycle(struct cp_component_store *s,const char *id,const char *path)
{
    assert(!cp_components_change(s,id,CP_COMPONENT_REMOVE) && !exists(path));
    char catalogue[1024],line[1024],name[13]={0},source[1024];
    fixture_path(catalogue,CP_COMPONENT_CATALOG); FILE *f=fopen(catalogue,"rb"); assert(f);
    while (fgets(line,sizeof(line),f)) {
        char *destination=strrchr(line,'\t');
        if (!destination) continue;
        destination[strcspn(destination,"\n")]=0;
        if (strcmp(destination+1,path)) continue;
        char *first=strchr(line,'\t'),*second=first ? strchr(first+1,'\t') : NULL;
        assert(second); memcpy(name,second+1,12); break;
    }
    assert(!fclose(f) && name[0]);
    snprintf(source,sizeof(source),"%s/COMPONEN/%s",s->cd,name);
    /* A same-size corrupt alias must fail its catalogue hash before install. */
    f=fopen(source,"r+b"); assert(f && fputc('X',f)!=EOF && !fclose(f));
    assert(cp_components_change(s,id,CP_COMPONENT_ADD)==-EIO && !exists(path));
    f=fopen(source,"r+b"); assert(f && fputc('t',f)!=EOF && !fclose(f));
    assert(!cp_components_change(s,id,CP_COMPONENT_ADD) && exists(path));
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==3); programs.root=argv[1];
    struct cp_component_store s={.root=argv[1],.cd=argv[2],.admin=admin,.cleanup=cleanup,.restored=restored,.progress=advanced};
    struct cp_component rows[CP_COMPONENT_MAX]; int n=cp_components_list(&s,rows,CP_COMPONENT_MAX);
    assert(n==10); unsigned games=CP_COMPONENT_MAX;
    for (int i=0;i<n;i++) { assert(rows[i].present==rows[i].files && rows[i].bytes); if (!strcmp(rows[i].id,"games-native")) games=(unsigned)i; }
    assert(games<CP_COMPONENT_MAX && rows[games].files==2);
    {   /* fx-sshchk decision 1: the CiukiOS system parts (formerly protected Install/Uninstall rows) are
         * required CiukiOS Setup rows when present: always installed, never removed */
        char p[1024]; FILE *f;
        fixture_path(p,"/System"); int made_system=!mkdir(p,0777); assert(made_system || errno==EEXIST);
        fixture_path(p,"/System/DOS"); assert(!mkdir(p,0777));
        fixture_path(p,"/System/fonts"); assert(!mkdir(p,0777));
        fixture_path(p,"/System/DOS/UNIFIED.IMG"); static const char zeros[4096]; f=fopen(p,"wb"); assert(f && fwrite(zeros,1,sizeof(zeros),f)==sizeof(zeros) && !fclose(f));
        fixture_path(p,"/System/fonts/a.fnt"); f=fopen(p,"wb"); assert(f && fputs("0123456789",f)>=0 && !fclose(f));
        fixture_path(p,"/System/fonts/b.fnt"); f=fopen(p,"wb"); assert(f && fputs("01234",f)>=0 && !fclose(f));
        struct cp_component sys[CP_COMPONENT_MAX]; int m=cp_components_list(&s,sys,CP_COMPONENT_MAX);
        /* the kernel image and the Windows service belong to the "dos" and "windows" components: no rows of their own */
        assert(m==11);
        assert(!strcmp(sys[10].id,"system.fonts") && sys[10].required && sys[10].files==2 && sys[10].present==2 && sys[10].bytes==15 && !sys[10].pending);
        assert(!strcmp(sys[10].title,"System fonts"));
        for (int i=0;i<10;i++) assert(!sys[i].required && strcmp(sys[i].id,"system.ciukidos") && strcmp(sys[i].id,"system.win32"));
        assert(cp_components_change(&s,"system.fonts",0)==-EPERM);
        assert(!cp_components_change(&s,"system.fonts",1));
        assert(cp_components_list(&s,sys,10)==10);   /* no room: the catalogue's rows only */
        fixture_path(p,"/System/fonts/a.fnt"); assert(!unlink(p)); fixture_path(p,"/System/fonts/b.fnt"); assert(!unlink(p));
        fixture_path(p,"/System/DOS/UNIFIED.IMG"); assert(!unlink(p));
        fixture_path(p,"/System/fonts"); assert(!rmdir(p)); fixture_path(p,"/System/DOS"); assert(!rmdir(p)); fixture_path(p,"/System"); assert(!made_system || !rmdir(p));
        assert(cp_components_list(&s,sys,CP_COMPONENT_MAX)==10);
        puts("PASS fx-sshchk decision 1: the system fonts a required CiukiOS Setup row; the kernel image and the Windows service stay in their catalogue components");
    }
    unsigned win=CP_COMPONENT_MAX;
    for (int i=0;i<n;i++) {
        assert(!strstr(rows[i].warning,"OPL synthesis"));
        if (!strcmp(rows[i].id,"windows")) win=(unsigned)i;
        assert(strcmp(rows[i].id,"q3a-demo"));
    }
    assert(win<CP_COMPONENT_MAX);
    assert(!cp_components_change(&s,"soundfont",CP_COMPONENT_REMOVE));
    assert(!exists("/system/SoundFonts/FluidR3_GM.sf3") && exists("/system/SoundFonts/FluidR3_Ciuki.sf2"));
    s.cd=NULL;assert(cp_components_change(&s,"soundfont",CP_COMPONENT_ADD)==CP_COMPONENT_NO_CD);s.cd=argv[2];
    administrator=0;assert(cp_components_change(&s,"soundfont",CP_COMPONENT_ADD)==-EPERM);administrator=1;
    assert(!cp_components_change(&s,"soundfont",CP_COMPONENT_ADD));
    assert(exists("/system/SoundFonts/FluidR3_GM.sf3"));
    puts("PASS soundfonts: optional full bank remove/CD add/admin gate; reduced bank retained");
    user_data_lifecycle(&s,win);
    puts("PASS fx-safedisc round 8 user data: WIN.INI installed when absent, never verified, never removed, outside the row's state; U records validated");
    shared_source_lifecycle(&s,"dos","/system/dos/UNIFIED.IMG");
    puts("PASS shared CD sources: DOS remove/add and same-size corrupt-source rejection");
    assert(cp_components_list(&s,rows,1)==-EOVERFLOW);
    link_file("Minesweeper","/Programs/mines"); link_file("Keep","/Programs/control");
    administrator=0;
    assert(cp_components_change(&s,"games-native",CP_COMPONENT_REMOVE)==-EPERM);
    assert(cp_components_change(&s,"games-native",CP_COMPONENT_ADD)==-EPERM);
    assert(exists("/Programs/mines") && exists("/Windows/Start Menu/Programs/Minesweeper.lnk"));
    puts("PASS CP_COMPONENT_REMOVE/CP_COMPONENT_ADD: Standard user refused before file or shortcut changes");
    administrator=1;
    revoke_after=1; admin_checks=0;
    assert(cp_components_change(&s,"games-native",0)==-EPERM && exists("/Programs/mines") && exists("/Programs/hearts"));
    revoke_after=0;
    char target[1024]; fixture_path(target,"/Programs/mines");
    FILE *modified=fopen(target,"ab"); assert(modified && fputs("user modification",modified)>=0 && !fclose(modified));
    assert(cp_components_change(&s,"games-native",0)==-EBUSY);
    assert(exists("/Programs/hearts") && exists("/Windows/Start Menu/Programs/Minesweeper.lnk"));
    assert(!truncate(target,4));
    assert(!cp_components_change(&s,"games-native",0) && progress==100);
    assert(!exists("/Programs/mines") && !exists("/Programs/hearts") && !exists("/Windows/Start Menu/Programs/Minesweeper.lnk") && exists("/Windows/Start Menu/Programs/Keep.lnk"));
    assert(cp_components_list(&s,rows,CP_COMPONENT_MAX)==10 && rows[games].present==0);
    s.cd=NULL; assert(cp_components_change(&s,"games-native",1)==CP_COMPONENT_NO_CD); assert(!exists("/Programs/mines")); s.cd=argv[2];
    assert(!cp_components_change(&s,"games-native",1) && progress==100);
    assert(exists("/Programs/mines") && exists("/Programs/hearts") && exists("/Windows/Start Menu/Programs/Minesweeper.lnk"));
    assert(cp_components_list(&s,rows,CP_COMPONENT_MAX)==10 && rows[games].present==2);
    /* A verification-write failure after ADD must remain retryable in the UI. */
    char catpath[1024],statepath[1024],record[1024]; unsigned char state[2080]={0};
    fixture_path(catpath,CP_COMPONENT_CATALOG); fixture_path(statepath,"/System/SFC.CMP");
    FILE *cf=fopen(catpath,"rb"); assert(cf); struct sha256_ctx sha; sha256_init(&sha); unsigned file_index=0;
    while (fgets(record,sizeof(record),cf)) {
        sha256_update(&sha,record,strlen(record));
        if (!strncmp(record,"F\t",2)) {
            if (strstr(record,"\tgames-native\t")) state[32+file_index/8]|=(unsigned char)(1u<<(file_index%8));
            file_index++;
        }
    }
    assert(!fclose(cf)); sha256_final(&sha,state);
    cf=fopen(statepath,"wb"); assert(cf && fwrite(state,1,sizeof(state),cf)==sizeof(state) && !fclose(cf));
    assert(cp_components_list(&s,rows,CP_COMPONENT_MAX)==10 && rows[games].present==2 && rows[games].pending==2);
    assert(!unlink(statepath));
    puts("PASS component retry: existing file bytes with a removed verification bit remain pending for Apply");
    /* P2: the final file job is complete but the last shortcut callback
     * fails. Reopen the store, then retry with no CD for callback-only work. */
    s.service=service; fail_cleanup=1;
    assert(cp_components_change(&s,"games-native",0)==-EIO);
    assert(!exists("/Programs/mines") && !exists("/Programs/hearts") && exists("/Windows/Start Menu/Programs/Minesweeper.lnk"));
    struct cp_component_store reopened=s;
    assert(cp_components_list(&reopened,rows,CP_COMPONENT_MAX)==10 && !rows[games].present && rows[games].pending && rows[games].retry_action==1);
    fail_cleanup=0;
    /* A different next job also resumes the retained cleanup first. */
    assert(cp_components_change(&reopened,"accessories",1)==0);
    assert(!exists("/Windows/Start Menu/Programs/Minesweeper.lnk"));
    assert(cp_components_list(&reopened,rows,CP_COMPONENT_MAX)==10 && !rows[games].pending && !rows[games].retry_action);
    fail_restored=1;
    assert(cp_components_change(&s,"games-native",1)==-EIO);
    assert(exists("/Programs/mines") && exists("/Programs/hearts"));
    assert(cp_components_list(&reopened,rows,CP_COMPONENT_MAX)==10 && rows[games].present==2 && rows[games].pending && rows[games].retry_action==2);
    fail_restored=0; reopened.cd=NULL;
    /* A restore interrupted after creating its staging link (before the rename) leaves
     * Minesweeper.lnk.cp-new behind; the retry discards it instead of failing with EEXIST. */
    { char stale[1200]; snprintf(stale,sizeof(stale),"%s/Windows/Start Menu/Programs/Minesweeper.lnk.cp-new",argv[1]);
      FILE *f=fopen(stale,"wb"); assert(f); fputs("partial",f); fclose(f); }
    assert(!cp_components_change(&reopened,"games-native",1));
    assert(exists("/Windows/Start Menu/Programs/Minesweeper.lnk") && !exists("/Windows/Start Menu/Programs/Minesweeper.lnk.cp-new"));
    assert(cp_components_list(&reopened,rows,CP_COMPONENT_MAX)==10 && !rows[games].pending && !rows[games].retry_action);
    assert(!unlink(statepath)); s.service=NULL;
    puts("PASS R4 shortcut recovery: final cleanup/restoration failure persists across reopen, unrelated next job resumes cleanup, link restore retries without CD");
    assert(!cp_components_change(&s,"games-native",0));
    /* A corrupt source is refused before any of the group's files is added. */
    char source[1024],line[1024],name[16]={0}; fixture_path(target,CP_COMPONENT_CATALOG);
    FILE *catalog=fopen(target,"rb"); assert(catalog);
    while (fgets(line,sizeof(line),catalog)) if (strstr(line,"\t/Programs/mines\n")) {
        char *first=strchr(line,'\t'),*second=first ? strchr(first+1,'\t') : NULL;
        assert(second); memcpy(name,second+1,12); break;
    }
    assert(!fclose(catalog) && name[0]); snprintf(source,sizeof(source),"%s/COMPONEN/%s",s.cd,name);
    FILE *bad=fopen(source,"ab"); assert(bad && fputs("corruption",bad)>=0 && !fclose(bad));
    assert(cp_components_change(&s,"games-native",1)==-EIO && !exists("/Programs/mines") && !exists("/Programs/hearts"));
    char saved[1024],directory[1024]; fixture_path(directory,"/Programs"); fixture_path(saved,"/SavedPrograms");
    assert(!rename(directory,saved) && !symlink(saved,directory));
    assert(cp_components_list(&s,rows,CP_COMPONENT_MAX)==-EINVAL);
    assert(!unlink(directory) && !rename(saved,directory));
    /* A different CD identity is refused independently of source hashes. */
    snprintf(source,sizeof(source),"%s/COMPONEN/SETUP.LST",s.cd); bad=fopen(source,"ab"); assert(bad && fputs("wrong build\n",bad)>=0 && !fclose(bad));
    assert(cp_components_change(&s,"games-native",1)==CP_COMPONENT_WRONG_CD && !exists("/Programs/mines"));
    /* No traversal or duplicate destination may widen a manifest operation. */
    fixture_path(target,CP_COMPONENT_CATALOG); bad=fopen(target,"ab"); assert(bad);
    assert(fprintf(bad,"F\tgames-native\tF0009999.BIN\t1\t%064d\t/Programs/../control\n",0)>0 && !fclose(bad));
    assert(cp_components_list(&s,rows,CP_COMPONENT_MAX)==-EINVAL);
    puts("PASS optional components: manifest inventory, modified-file preservation, removal/shortcut cleanup, missing-CD refusal, fake-CD re-add, default links, identity and traversal checks");
    return 0;
}
