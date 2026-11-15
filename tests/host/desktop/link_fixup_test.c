/* fx-layout L5: structured shell link and recent-list fix-up
 * (apps/desktop/link_fixup.h) over the production link codec and the
 * production libdeskui recent-list parser; files in a host directory.
 * SPDX-License-Identifier: MIT */
#include "link_fixup.h"
#include "../../../apps/accounts/profile_fixup.h"
#include "../libdeskui/recent.h"
#include <assert.h>
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); abort(); } } while(0)
static unsigned checks;
static const struct nl_fix_map map[]={
    {"/Windows/Profiles/u00000001/Documents/Desktop","/CiukiOS/Users/Alice/Desktop"},
    {"/Windows/Profiles/u00000001/Application Data","/CiukiOS/Users/Alice/AppData/Roaming"},
    {"/Windows/Profiles/u00000001","/CiukiOS/Users/Alice"},
    {"/Windows/Desktop","/CiukiOS/Shared/Desktop"},
    {"/Windows/Start Menu","/CiukiOS/Shared/Start Menu"},
    {"/Documents","/CiukiOS/Shared/Documents"},
    {"/Programs/viewer","/CiukiOS/System/Applications/viewer"}};
#define MAPS (sizeof(map)/sizeof(*map))
static void path_case(const char *in,int result,const char *expected)
{
    char out[260]; memset(out,'#',sizeof(out));
    int r=nl_fix_path(map,MAPS,in,out,sizeof(out));
    if(r!=result || (r==1 && strcmp(out,expected))) { fprintf(stderr,"path %s: %d %s\n",in,r,r==1?out:""); abort(); }
    checks++;
}
static unsigned make(uint8_t *out,int identity,const char *label,const char *target,const char *arguments,const char *directory,const char *icon)
{
    struct desk_launch_record r; memset(&r,0,sizeof(r));
    strcpy(r.label,label); strcpy(r.target,target); strcpy(r.arguments,arguments); strcpy(r.directory,directory); strcpy(r.icon,icon);
    r.show=3; r.icon_index=-7; r.hotkey=0x341;
    if(identity) { r.target_ino=0x1122334455667788ull; r.target_size=4096; r.target_modified=-5; r.target_dev=9; r.target_type=1; }
    unsigned n=desk_link_encode(&r,out,DESK_LINK_BYTES); CHECK(n); return n;
}
struct notices { unsigned count; char paths[16][512]; int fields[16]; };
static void notice(void *context,const char *path,int fields)
{ struct notices *n=context; CHECK(n->count<16); snprintf(n->paths[n->count],512,"%s",path); n->fields[n->count++]=fields; }
static void put(const char *root,const char *name,const void *bytes,size_t n)
{
    char path[1024]; snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"wb"); CHECK(f); CHECK(fwrite(bytes,1,n,f)==n); CHECK(!fclose(f));
}
static size_t get(const char *root,const char *name,void *bytes,size_t cap)
{
    char path[1024]; snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"rb"); CHECK(f); size_t n=fread(bytes,1,cap,f); CHECK(!fclose(f)); return n;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    CHECK(argc==2);
    /* 1. Paths: whole components, either separator, case-insensitive, the
     *    longest old root, spelling kept; nothing outside the map moves. */
    path_case("/Windows/Profiles/u00000001/Documents/Desktop/Game.lnk",1,"/CiukiOS/Users/Alice/Desktop/Game.lnk");
    path_case("/windows/profiles/U00000001/documents/desktop",1,"/CiukiOS/Users/Alice/Desktop");
    path_case("/Windows/Profiles/u00000001/Documents/Report.txt",1,"/CiukiOS/Users/Alice/Documents/Report.txt");
    path_case("C:\\Windows\\Profiles\\u00000001\\Application Data\\App\\x.ico",1,"C:\\CiukiOS\\Users\\Alice\\AppData\\Roaming\\App\\x.ico");
    path_case("c:/WINDOWS/Desktop/A B.lnk",1,"c:\\CiukiOS\\Shared\\Desktop/A B.lnk");
    path_case("/Documents/Letter.txt",1,"/CiukiOS/Shared/Documents/Letter.txt");
    path_case("/Programs/viewer",1,"/CiukiOS/System/Applications/viewer");
    path_case("/Programs/viewer2",0,0);                       /* not a whole component */
    path_case("/Documents2/x",0,0);
    path_case("/Windows/Profiles/u00000002/Documents/x",0,0);  /* another user's root is not mapped */
    path_case("/CiukiOS/Users/Alice/Desktop/Game.lnk",0,0);    /* already native */
    path_case("C:\\CiukiOS\\Shared\\Documents\\x",0,0);
    path_case("C:\\WINDOWS\\SYSTEM\\SHELL32.DLL",0,0);         /* compatibility path, valid on both layouts */
    path_case("C:\\Program Files\\Game\\GAME.EXE",0,0);
    path_case("E:\\Documents\\x",0,0);                         /* another drive */
    path_case("/mnt/e/Documents/x",0,0);
    path_case("Documents/x",0,0);
    path_case("http://example.invalid/Documents/x",0,0);
    path_case("/Documents/../Windows/x",0,0);                  /* never resolves dot components */
    path_case("",0,0);
    { char small[24]; CHECK(nl_fix_path(map,MAPS,"/Documents/Letter.txt",small,sizeof(small))==-1); }
    /* 2. Link records: v3 and v4, the three path fields only. */
    uint8_t in[DESK_LINK_BYTES],out[DESK_LINK_BYTES]; unsigned n,m=0; struct desk_launch_record r;
    for(int identity=0;identity<2;identity++) {
        n=make(in,identity,"Game","C:\\Windows\\Profiles\\u00000001\\Documents\\Game\\GAME.EXE","-map /Documents/e1m1 \"C:\\Windows\\Desktop\"",
               "C:\\Windows\\Profiles\\u00000001\\Documents\\Game","/Windows/Profiles/u00000001/Documents/Game/game.ico");
        CHECK(nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m)==(NL_FIX_TARGET|NL_FIX_DIRECTORY|NL_FIX_ICON));
        CHECK(desk_link_decode(out,m,&r) && !memcmp(out,identity?"CIUKLNK4":"CIUKLNK3",8));
        CHECK(!strcmp(r.target,"C:\\CiukiOS\\Users\\Alice\\Documents\\Game\\GAME.EXE"));
        CHECK(!strcmp(r.directory,"C:\\CiukiOS\\Users\\Alice\\Documents\\Game"));
        CHECK(!strcmp(r.icon,"/CiukiOS/Users/Alice/Documents/Game/game.ico"));
        CHECK(!strcmp(r.label,"Game") && !strcmp(r.arguments,"-map /Documents/e1m1 \"C:\\Windows\\Desktop\""));
        CHECK(r.show==3 && r.icon_index==-7 && r.hotkey==0x341);
        if(identity) CHECK(r.target_ino==0x1122334455667788ull && r.target_size==4096 && r.target_modified==-5 && r.target_dev==9 && r.target_type==1);
        /* The result is a fixed point. */
        uint8_t again[DESK_LINK_BYTES]; unsigned k=7;
        CHECK(!nl_fix_link(map,MAPS,out,m,again,sizeof(again),&k) && k==7);
    }
    n=make(in,0,"Viewer","/Programs/viewer","","","");
    CHECK(nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m)==NL_FIX_TARGET && desk_link_decode(out,m,&r) &&
          !strcmp(r.target,"/CiukiOS/System/Applications/viewer") && !r.directory[0] && !r.icon[0]);
    n=make(in,0,"Notes","/Programs/ciuknote","/Documents/Notes.txt","/Documents","");
    CHECK(nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m)==NL_FIX_DIRECTORY && desk_link_decode(out,m,&r) &&
          !strcmp(r.target,"/Programs/ciuknote") && !strcmp(r.directory,"/CiukiOS/Shared/Documents") && !strcmp(r.arguments,"/Documents/Notes.txt"));
    /* Unknown, external and already-native links stay untouched. */
    n=make(in,1,"Quake","E:\\QUAKE\\WINQUAKE.EXE","-game hipnotic","E:\\QUAKE","E:\\QUAKE\\QUAKE.ICO"); m=99;
    CHECK(!nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m) && m==99);
    n=make(in,0,"Web","http://example.invalid/Documents/","","","");
    CHECK(!nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m));
    n=make(in,0,"Done","/CiukiOS/Users/Alice/Desktop/x.exe","","/CiukiOS/Users/Alice/Desktop","");
    CHECK(!nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m));
    /* Not this format: a Microsoft shell link header, a PIF, garbage, a
     * truncated or over-long record. */
    static const uint8_t ms[76]={0x4c,0,0,0,1,0x14,2,0,0,0,0,0,0xc0,0,0,0,0,0,0,0x46};
    CHECK(!nl_fix_link(map,MAPS,ms,sizeof(ms),out,sizeof(out),&m));
    uint8_t pif[967]; memset(pif,0,sizeof(pif)); memcpy(pif+0x24,"C:\\WINDOWS\\DESKTOP\\GAME.EXE",27); memcpy(pif+0x171,"MICROSOFT PIFEX",15);
    CHECK(!nl_fix_link(map,MAPS,pif,sizeof(pif),out,sizeof(out),&m));
    n=make(in,0,"Game","/Documents/x.exe","","","");
    CHECK(!nl_fix_link(map,MAPS,in,n-1,out,sizeof(out),&m) && !nl_fix_link(map,MAPS,in,0,out,sizeof(out),&m));
    /* A rewritten field that no longer fits is an error, never a truncation. */
    {
        char target[260]="/Documents/"; memset(target+11,'a',245); target[256]=0;
        n=make(in,0,"Long",target,"","","");
        CHECK(nl_fix_link(map,MAPS,in,n,out,sizeof(out),&m)==-1);
    }
    puts("PASS link fix-up: path mapping, v3/v4 target/directory/icon, labels arguments identity kept, foreign formats and external links untouched");
    /* 3. The recent documents list, checked with the production parser. */
    static const char recent[]="/Windows/Profiles/u00000001/Documents/Report.txt\n/mnt/e/Notes.txt\r\n"
        "/CiukiOS/Users/Alice/Music/a.mp3\nnot a path\n/Documents/Shared.txt";
    char text[2048]; size_t used=0;
    CHECK(nl_fix_recent(map,MAPS,recent,sizeof(recent)-1,text,sizeof(text),&used,DU_RECENT_PATH)==2);
    static const char expected[]="/CiukiOS/Users/Alice/Documents/Report.txt\n/mnt/e/Notes.txt\r\n"
        "/CiukiOS/Users/Alice/Music/a.mp3\nnot a path\n/CiukiOS/Shared/Documents/Shared.txt";
    CHECK(used==sizeof(expected)-1 && !memcmp(text,expected,used));
    struct du_recent list; du_recent_parse(&list,text,used);
    CHECK(list.count==4 && !strcmp(list.paths[0],"/CiukiOS/Users/Alice/Documents/Report.txt") && !strcmp(list.paths[3],"/CiukiOS/Shared/Documents/Shared.txt"));
    used=5; CHECK(!nl_fix_recent(map,MAPS,expected,sizeof(expected)-1,text,sizeof(text),&used,DU_RECENT_PATH) && used==5);
    CHECK(!nl_fix_recent(map,MAPS,"",0,text,sizeof(text),&used,DU_RECENT_PATH));
    CHECK(nl_fix_recent(map,MAPS,recent,sizeof(recent)-1,text,40,&used,DU_RECENT_PATH)==-1);
    puts("PASS recent list fix-up: mapped lines only, order and terminators kept, fixed point");
    /* 4. Files: a Start menu tree with nested groups, a foreign .lnk, an
     *    opaque application database that mentions an old path, a temporary
     *    leftover; modified links are reported, the rest is byte-identical. */
    const char *root=argv[1]; char path[1024];
    snprintf(path,sizeof(path),"%s/Programs",root); CHECK(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Programs/Games",root); CHECK(!mkdir(path,0700));
    uint8_t a[DESK_LINK_BYTES],b[DESK_LINK_BYTES],c[DESK_LINK_BYTES];
    unsigned an=make(a,1,"Game","/Windows/Profiles/u00000001/Documents/Game/GAME.EXE","","/Windows/Profiles/u00000001/Documents/Game","");
    unsigned bn=make(b,0,"Quake","E:\\QUAKE\\WINQUAKE.EXE","","E:\\QUAKE","");
    unsigned cn=make(c,0,"Shared","/Programs/ciuknote","","/Documents","/Windows/Desktop/note.ico");
    put(root,"Programs/Games/Game.lnk",a,an); put(root,"Programs/Games/Quake.LNK",b,bn); put(root,"Programs/Shared.lnk",c,cn);
    put(root,"Programs/Foreign.lnk",ms,sizeof(ms)); put(root,"Programs/GAME.PIF",pif,sizeof(pif));
    static const char database[]="CIUKLNK3 is not at offset 0\n/Windows/Profiles/u00000001/Documents/save.dat\n";
    put(root,"Programs/app.db",database,sizeof(database)-1);
    put(root,"recent.lst",recent,sizeof(recent)-1);
    struct nl_fix_report report={0}; struct notices seen={0};
    CHECK(!nl_fix_tree(map,MAPS,root,0,&report,notice,&seen));
    CHECK(report.examined==4 && report.modified==2 && report.untouched==2 && !report.failed && seen.count==2);
    for(unsigned i=0;i<seen.count;i++) {
        if(strstr(seen.paths[i],"/Programs/Games/Game.lnk")) CHECK(seen.fields[i]==(NL_FIX_TARGET|NL_FIX_DIRECTORY));
        else { CHECK(strstr(seen.paths[i],"/Programs/Shared.lnk")); CHECK(seen.fields[i]==(NL_FIX_DIRECTORY|NL_FIX_ICON)); }
    }
    uint8_t now[DESK_LINK_BYTES+8]; size_t k=get(root,"Programs/Games/Game.lnk",now,sizeof(now));
    CHECK(desk_link_decode(now,(unsigned)k,&r) && !strcmp(r.target,"/CiukiOS/Users/Alice/Documents/Game/GAME.EXE") &&
          !strcmp(r.directory,"/CiukiOS/Users/Alice/Documents/Game") && r.target_ino==0x1122334455667788ull);
    k=get(root,"Programs/Shared.lnk",now,sizeof(now));
    CHECK(desk_link_decode(now,(unsigned)k,&r) && !strcmp(r.target,"/Programs/ciuknote") &&
          !strcmp(r.directory,"/CiukiOS/Shared/Documents") && !strcmp(r.icon,"/CiukiOS/Shared/Desktop/note.ico"));
    k=get(root,"Programs/Games/Quake.LNK",now,sizeof(now)); CHECK(k==bn && !memcmp(now,b,bn));
    k=get(root,"Programs/Foreign.lnk",now,sizeof(now)); CHECK(k==sizeof(ms) && !memcmp(now,ms,k));
    k=get(root,"Programs/GAME.PIF",now,sizeof(now)); CHECK(k==sizeof(pif) && !memcmp(now,pif,k));
    k=get(root,"Programs/app.db",now,sizeof(now)); CHECK(k==sizeof(database)-1 && !memcmp(now,database,k));
    snprintf(path,sizeof(path),"%s/Programs/Games/Game.lnk" NL_FIX_TEMPORARY,root); struct stat st; CHECK(stat(path,&st) && errno==ENOENT);
    /* A second run finds nothing to do and writes nothing. */
    memset(&report,0,sizeof(report)); seen.count=0;
    CHECK(!nl_fix_tree(map,MAPS,root,0,&report,notice,&seen) && report.examined==4 && !report.modified && report.untouched==4 && !seen.count);
    snprintf(path,sizeof(path),"%s/recent.lst",root);
    CHECK(nl_fix_recent_file(map,MAPS,path,DU_RECENT_PATH)==2);
    k=get(root,"recent.lst",text,sizeof(text)); CHECK(k==sizeof(expected)-1 && !memcmp(text,expected,k));
    CHECK(!nl_fix_recent_file(map,MAPS,path,DU_RECENT_PATH));
    snprintf(path,sizeof(path),"%s/absent.lst",root); CHECK(!nl_fix_recent_file(map,MAPS,path,DU_RECENT_PATH));
    snprintf(path,sizeof(path),"%s/absent",root); CHECK(nl_fix_tree(map,MAPS,path,0,&report,notice,&seen)==-ENOENT);
    /* An unwritable folder: the failure is reported, the link is intact. */
    snprintf(path,sizeof(path),"%s/Locked",root); CHECK(!mkdir(path,0700));
    put(root,"Locked/Game.lnk",a,an); CHECK(!chmod(path,0500));
    memset(&report,0,sizeof(report)); seen.count=0;
    if(geteuid()) {
        CHECK(!nl_fix_tree(map,MAPS,path,0,&report,notice,&seen) && report.failed==1 && seen.count==1 && seen.fields[0]==-EACCES);
        k=get(root,"Locked/Game.lnk",now,sizeof(now)); CHECK(k==an && !memcmp(now,a,an));
    }
    CHECK(!chmod(path,0700));
    /* The production ACCOUNT caller parses the sealed map, walks the
     * committed profile and updates its relocated Recent list. */
    snprintf(path,sizeof(path),"%s/Native",root);CHECK(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Native/Desktop",root);CHECK(!mkdir(path,0700));
    snprintf(path,sizeof(path),"%s/Native/Recent",root);CHECK(!mkdir(path,0700));
    put(root,"Native/Desktop/Game.lnk",a,an);put(root,"Native/Recent/recent.lst",recent,sizeof(recent)-1);
    static const char marker[]="CIUKI-NATIVE-LAYOUT 1\n"
        "view\t/Windows/Profiles/u00000001/Documents/Desktop\t/CiukiOS/Users/Alice/Desktop\n"
        "view\t/Windows/Profiles/u00000001\t/CiukiOS/Users/Alice\n"
        "view\t/Documents\t/CiukiOS/Shared/Documents\nend\n";
    snprintf(path,sizeof(path),"%s/Native",root);memset(&report,0,sizeof(report));
    CHECK(!acct_profile_fixup_at(path,"/CiukiOS/Users/Alice",marker,sizeof(marker)-1,&report));
    CHECK(report.modified==2 && !report.failed);
    k=get(root,"Native/Desktop/Game.lnk",now,sizeof(now));
    CHECK(desk_link_decode(now,(unsigned)k,&r) && !strcmp(r.directory,"/CiukiOS/Users/Alice/Documents/Game"));
    k=get(root,"Native/Recent/recent.lst",text,sizeof(text));CHECK(k==sizeof(expected)-1 && !memcmp(text,expected,k));
    CHECK(!acct_profile_fixup_at(path,"/CiukiOS/Users/Alice",marker,sizeof(marker)-1,&report) && !report.modified);
    CHECK(acct_profile_fixup_at(path,"/CiukiOS/Users/Alice",marker,sizeof(marker)-2,&report)==-EINVAL);
    snprintf(path,sizeof(path),"%s/Native/Desktop/Game.lnk",root);CHECK(!unlink(path));
    snprintf(path,sizeof(path),"%s/Native",root);
    CHECK(!acct_profile_fixup_at(path,"/CiukiOS/Users/Alice",marker,sizeof(marker)-1,&report));
    k=get(root,"Native/Desktop/Game.lnk",now,sizeof(now));CHECK(desk_link_decode(now,(unsigned)k,&r));
    CHECK(!strcmp(r.directory,"/CiukiOS/Users/Alice/Documents/Game"));
    snprintf(path,sizeof(path),"%s/Native/Desktop/Game.lnk",root);
    CHECK(!nl_fix_rollback_file(path));k=get(root,"Native/Desktop/Game.lnk",now,sizeof(now));CHECK(k==an && !memcmp(now,a,an));
    CHECK(!nl_fix_rollback_file(path)); /* inverse is idempotent */
    CHECK(nl_fix_link_file(map,MAPS,path)>0);
    put(root,"Native/Desktop/Game.lnk","user edit",9);
    CHECK(nl_fix_rollback_file(path)==-ESTALE);k=get(root,"Native/Desktop/Game.lnk",now,sizeof(now));CHECK(k==9 && !memcmp(now,"user edit",9));
    put(root,"Native/Desktop/Corrupt.lnk",a,an);put(root,"Native/Desktop/Corrupt.lnk.nlb","partial",7);
    snprintf(path,sizeof(path),"%s/Native/Desktop/Corrupt.lnk",root);
    CHECK(nl_fix_link_file(map,MAPS,path)==-EIO);
    k=get(root,"Native/Desktop/Corrupt.lnk",now,sizeof(now));CHECK(k==an && !memcmp(now,a,an));
    printf("PASS link fix-up files: tree walk, retained replacement, reports, opaque files untouched, idempotent; checks=%u\n",checks);
    return 0;
}
