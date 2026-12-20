#define _GNU_SOURCE
/* fx-ndis round 11: SetupAPI destination-file semantics (setup_files.c) on
 * a synthesized PE32 image with an RT_VERSION resource, malformed extents,
 * the DIRID map and the CopyFiles/DelFiles decision tables.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/setup_files.h"
static uint8_t image[0x800];
static void p16(uint32_t at,uint16_t v) { image[at]=(uint8_t)v;image[at+1]=(uint8_t)(v>>8); }
static void p32(uint32_t at,uint32_t v) { p16(at,(uint16_t)v);p16(at+2,(uint16_t)(v>>16)); }
/* MZ, PE at 0x40, one section .rsrc (RVA 0x1000, raw 0x400, 0x400 bytes):
 * type 16 -> name 1 -> language 0x409 -> data at RVA 0x1100, then
 * VS_VERSIONINFO with VS_FIXEDFILEINFO (file version ms.ls). */
static void build(uint32_t ms,uint32_t ls)
{
    memset(image,0,sizeof(image));
    image[0]='M';image[1]='Z';p32(60,0x40);
    p32(0x40,0x4550);p16(0x44,0x14c);p16(0x46,1);p16(0x54,224);p16(0x58,0x10b);
    uint32_t opt=0x58;p32(opt+92,16);p32(opt+112,0x1000);p32(opt+116,0x200);
    uint32_t sec=opt+224;memcpy(image+sec,".rsrc",5);p32(sec+8,0x400);p32(sec+12,0x1000);p32(sec+16,0x400);p32(sec+20,0x400);
    uint32_t r=0x400;
    p16(r+14,1);p32(r+16,16);p32(r+20,0x80000018u);          /* root: RT_VERSION -> subdirectory 0x18 */
    p16(r+0x18+14,1);p32(r+0x18+16,1);p32(r+0x18+20,0x80000030u);   /* name 1 -> 0x30 */
    p16(r+0x30+14,1);p32(r+0x30+16,0x409);p32(r+0x30+20,0x48);       /* language -> data entry 0x48 */
    p32(r+0x48,0x1100);p32(r+0x48+4,0x5c);
    uint32_t v=0x400+0x100;
    p16(v,0x5c);p16(v+2,52);p16(v+4,0);
    const char key[]="VS_VERSION_INFO";for(unsigned i=0;i<sizeof(key);i++) p16(v+6+i*2,(uint8_t)key[i]);
    p32(v+40,0xfeef04bdu);p32(v+44,0x10000);p32(v+48,ms);p32(v+52,ls);
}

/* ---- fx-ndis round 30: INI edits (UpdateInis/UpdateIniFields) and their
 * undo, with the forms Windows 98 SE's own INFs use. ---- */
static uint8_t ini_data[4096],ini_log[8192];
static struct ndp_ini_buffer ini_file,ini_changes;
static void ini_set(const char *text)
{
    memset(ini_data,0xcc,sizeof(ini_data));memcpy(ini_data,text,strlen(text));
    ini_file=(struct ndp_ini_buffer){ini_data,strlen(text),sizeof(ini_data)};
    ini_changes=(struct ndp_ini_buffer){ini_log,0,sizeof(ini_log)};
}
static int ini_edit(unsigned kind,uint32_t flags,const char *a,const char *b,const char *c,const char *d)
{
    struct ndp_setup_view v={.kind=kind,.flags=flags,.fields=kind==NDP_SETUP_INI?3u:4u};
    v.field[0]=a;v.field[1]=b;v.field[2]=c;v.field[3]=d;
    assert(ndp_ini_file_room(&v,ini_file.bytes)<=sizeof(ini_data) && ndp_ini_log_room(&v,ini_file.bytes)<=sizeof(ini_log));
    return ndp_ini_apply(&ini_file,&v,&ini_changes);
}
static int ini_is(const char *text)
{
    int same=ini_file.bytes==strlen(text) && !memcmp(ini_data,text,ini_file.bytes);
    if(!same) printf("INI is <%.*s>\nwanted <%s>\n",(int)ini_file.bytes,(const char *)ini_data,text);
    return same;
}
static void ini_tests(void)
{
    const char *base="[boot]\r\ndrivers=mmsystem.dll msmixmgr.dll power.drv ; comment\r\nnetwork.drv=\r\n\r\n"
                     "[386Enh]\r\ndevice=vtbd.386\r\ndevice=wsssb16.386\r\nNetwork=*vnetsup\r\nTimerCriticalSection=5000\r\n";
    /* UpdateInis, flag 0: add (old omitted), replace by key, delete by key. */
    ini_set(base);
    assert(!ini_edit(NDP_SETUP_INI,0,"386Enh","","NetHeapSize=42",0));        /* nettrans.inf DEC40NDIS.Inis */
    assert(!ini_edit(NDP_SETUP_INI,0,"386Enh","","NetHeapSize=42",0));        /* the same line again: no duplicate */
    assert(!ini_edit(NDP_SETUP_INI,0,"386Enh","TimerCriticalSection=","TimerCriticalSection=10000",0));
    assert(!ini_edit(NDP_SETUP_INI,0,"386Enh","Network=","",0));             /* net.inf NET_BASE.Inis */
    assert(!ini_edit(NDP_SETUP_INI,0,"Options","","Network=0",0));          /* a new section (net.inf ANYNET.rmv) */
    assert(ini_is("[boot]\r\ndrivers=mmsystem.dll msmixmgr.dll power.drv ; comment\r\nnetwork.drv=\r\n\r\n"
                  "[386Enh]\r\ndevice=vtbd.386\r\ndevice=wsssb16.386\r\nTimerCriticalSection=10000\r\nNetHeapSize=42\r\n"
                  "[Options]\r\nNetwork=0\r\n"));
    /* Flag 1: key and value must match; a wild card value matches any. */
    assert(!ini_edit(NDP_SETUP_INI,1,"386Enh","device=nothere.386","device=x.386",0));
    assert(!ini_edit(NDP_SETUP_INI,1,"386Enh","device=wsssb16.386","device=sb16.386",0));
    assert(!ini_edit(NDP_SETUP_INI,1,"386Enh","NetHeap*=*","",0));
    assert(ini_is("[boot]\r\ndrivers=mmsystem.dll msmixmgr.dll power.drv ; comment\r\nnetwork.drv=\r\n\r\n"
                  "[386Enh]\r\ndevice=vtbd.386\r\ndevice=sb16.386\r\nTimerCriticalSection=10000\r\n"
                  "[Options]\r\nNetwork=0\r\n"));
    /* UpdateIniFields: delete a field (sb16awe.inf Drivers.fields; the
     * comment goes, as the Resource Kit says), add one (space; bit 1: a
     * comma), replace one, a wild card with bit 0 only. */
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,0,"boot","drivers","msmixmgr.dll",""));
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,0,"boot","drivers","","mmmixer.dll"));
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,0,"boot","drivers","","mmmixer.dll"));   /* present: unchanged */
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,2,"boot","network.drv","","netware.drv"));
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,0,"boot","drivers","power.*","x.drv"));     /* a literal asterisk: no match */
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,1,"boot","drivers","power.*","pwr.drv"));
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,0,"boot","drivers","mmsystem.dll",""));  /* the first field */
    assert(!ini_edit(NDP_SETUP_INI_FIELDS,0,"windows","load","","wdls"));         /* a missing line is created */
    assert(ini_is("[boot]\r\ndrivers=pwr.drv mmmixer.dll\r\nnetwork.drv=netware.drv\r\n\r\n"
                  "[386Enh]\r\ndevice=vtbd.386\r\ndevice=sb16.386\r\nTimerCriticalSection=10000\r\n"
                  "[Options]\r\nNetwork=0\r\n[windows]\r\nload=wdls\r\n"));
    /* Undo restores the original exactly, while another change stays. */
    assert(ndp_ini_log_valid(ini_log,ini_changes.bytes) && ndp_ini_undo_room(ini_log,ini_changes.bytes)<sizeof(ini_data));
    assert(!ndp_ini_undo(&ini_file,ini_log,ini_changes.bytes) && ini_is(base));
    /* A line the package replaced and the user changed again stays the
     * user's; another package's line in the same section stays. */
    ini_set(base);
    assert(!ini_edit(NDP_SETUP_INI,0,"386Enh","TimerCriticalSection=","TimerCriticalSection=10000",0));
    assert(!ini_edit(NDP_SETUP_INI,0,"386Enh","","device=pkg.386",0));
    size_t log_bytes=ini_changes.bytes;
    { uint8_t *at=memmem(ini_data,ini_file.bytes,"=10000",6);assert(at);memcpy(at,"=20000",6); }
    struct ndp_ini_buffer other=ini_file,other_log={ini_log+log_bytes,0,sizeof(ini_log)-log_bytes};
    struct ndp_setup_view add={.kind=NDP_SETUP_INI,.fields=3,.field={"386Enh","","device=other.386"}};
    assert(!ndp_ini_apply(&other,&add,&other_log));ini_file=other;
    assert(!ndp_ini_undo(&ini_file,ini_log,log_bytes));
    assert(ini_is("[boot]\r\ndrivers=mmsystem.dll msmixmgr.dll power.drv ; comment\r\nnetwork.drv=\r\n\r\n"
                  "[386Enh]\r\ndevice=vtbd.386\r\ndevice=wsssb16.386\r\nNetwork=*vnetsup\r\nTimerCriticalSection=20000\r\ndevice=other.386\r\n"));
    /* Flags 2 and 3 (Microsoft's table): the old key renamed keeping its
     * value; with the new key present the old line becomes the new entry
     * and the other line goes; an absent old key does nothing. */
    ini_set("[s]\nA=1\nB=2\n");
    assert(!ini_edit(NDP_SETUP_INI,2,"s","A=","C=9",0) && ini_is("[s]\nC=1\nB=2\n"));
    assert(!ini_edit(NDP_SETUP_INI,2,"s","C=","B=7",0) && ini_is("[s]\nB=7\n"));
    assert(!ini_edit(NDP_SETUP_INI,3,"s","B=8","Z=1",0) && ini_is("[s]\nB=7\n"));
    assert(!ini_edit(NDP_SETUP_INI,3,"s","B=7","Z=1",0) && ini_is("[s]\nZ=7\n"));
    assert(!ndp_ini_undo(&ini_file,ini_log,ini_changes.bytes) && ini_is("[s]\nA=1\nB=2\n"));
    /* LF files keep LF; a file without a final line ending; an empty file. */
    ini_set("[a]\nk=v");
    assert(!ini_edit(NDP_SETUP_INI,0,"a","","n=1",0) && ini_is("[a]\nk=v\nn=1"));
    ini_set("");
    assert(!ini_edit(NDP_SETUP_INI,0,"Rename","","NUL=C:\\WINDOWS\\netware.drv",0) && ini_is("[Rename]\r\nNUL=C:\\WINDOWS\\netware.drv\r\n"));
    assert(!ndp_ini_undo(&ini_file,ini_log,ini_changes.bytes) && ini_is(""));
    /* Room exhausted; malformed records and logs. */
    ini_set("[a]\r\n");ini_file.capacity=ini_file.bytes+3;
    assert(ini_edit(NDP_SETUP_INI,0,"a","","long=entry",0)==-28);
    ini_set("[a]\r\n");
    assert(ini_edit(NDP_SETUP_INI,4,"a","","x=1",0)==-22);
    struct ndp_setup_view bad={.kind=NDP_SETUP_RENAME,.fields=1,.field={"x"}};assert(ndp_ini_apply(&ini_file,&bad,0)==-22);
    uint32_t forged[5]={9,1,0,0,0};assert(!ndp_ini_log_valid((const uint8_t *)forged,20));
    uint32_t short_log[5]={NDP_INI_ADDED,1,0,50,0};assert(!ndp_ini_log_valid((const uint8_t *)short_log,20));
    assert(ndp_ini_undo(&ini_file,(const uint8_t *)forged,20)==-22 && ndp_ini_log_valid(0,0));
    puts("PASS round 30 INI edits: UpdateInis flags 0-3 with wild cards and omitted entries, UpdateIniFields delete/add/replace "
         "with separators, comments and wild cards, new sections and lines, line endings, exact undo keeping foreign changes, refusals");
}
int main(void)
{
    char leaf[96];
    /* fx-ndis round 18 (lead decision 3): the path below the volume root. */
    assert(!ndp_dirid_leaf(11,0,"Prounstl.exe",leaf,sizeof(leaf)) && !strcmp(leaf,"WINDOWS\\SYSTEM\\Prounstl.exe"));
    assert(!ndp_dirid_leaf(12,"",  "EL99XRUN.OUT",leaf,sizeof(leaf)) && !strcmp(leaf,"WINDOWS\\SYSTEM32\\DRIVERS\\EL99XRUN.OUT"));
    assert(!ndp_dirid_leaf(10,"\\Help/Sub","a.hlp",leaf,sizeof(leaf)) && !strcmp(leaf,"WINDOWS\\Help\\Sub\\a.hlp"));
    assert(!ndp_dirid_leaf(17,0,"oem1.inf",leaf,sizeof(leaf)) && !strcmp(leaf,"WINDOWS\\INF\\oem1.inf"));
    assert(!ndp_dirid_leaf(18,0,"x.hlp",leaf,sizeof(leaf)) && !ndp_dirid_leaf(20,0,"x.ttf",leaf,sizeof(leaf)));
    assert(!ndp_dirid_leaf(13,0,"x.com",leaf,sizeof(leaf)) && !strcmp(leaf,"WINDOWS\\COMMAND\\x.com"));
    assert(!ndp_dirid_leaf(24,0,"x.ini",leaf,sizeof(leaf)) && !strcmp(leaf,"x.ini"));
    assert(!ndp_dirid_leaf(30,"Vendor","x.ini",leaf,sizeof(leaf)) && !strcmp(leaf,"Vendor\\x.ini"));
    assert(!ndp_dirid_leaf(16422,"Intel","x.exe",leaf,sizeof(leaf)) && !strcmp(leaf,"Program Files\\Intel\\x.exe"));
    assert(!ndp_dirid_leaf(16427,0,"x.dll",leaf,sizeof(leaf)) && !strcmp(leaf,"Program Files\\Common Files\\x.dll"));
    assert(!ndp_dirid_leaf(51,0,"x.spl",leaf,sizeof(leaf)) && !strcmp(leaf,"WINDOWS\\SPOOL\\x.spl"));
    assert(!ndp_dirid_leaf(NDP_DIRID_ABSOLUTE,"Tools","x.exe",leaf,sizeof(leaf)) && !strcmp(leaf,"Tools\\x.exe"));
    assert(ndp_dirid_leaf(1,0,"x.sys",leaf,sizeof(leaf))==-2 && ndp_dirid_leaf(14,0,"x.sys",leaf,sizeof(leaf))==-2);
    assert(ndp_dirid_leaf(0,0,"x.sys",leaf,sizeof(leaf))==-2 && ndp_dirid_leaf(65535,0,"x.sys",leaf,sizeof(leaf))==-2);
    assert(ndp_dirid_leaf(11,"..","x.sys",leaf,sizeof(leaf))==-22);
    assert(ndp_dirid_leaf(11,0,"..\\x",leaf,sizeof(leaf))==-22 && ndp_dirid_leaf(11,"a\\\\b","x",leaf,sizeof(leaf))==-22);
    assert(ndp_dirid_leaf(12,0,"x.sys",leaf,30)==-36 && ndp_dirid_leaf(12,0,"x.sys",leaf,31)==0); /* 30 characters and NUL */
    uint32_t ms=0,ls=0;
    build(0x00050002,0x00010003);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==1 && ms==0x00050002 && ls==0x00010003);
    assert(ndp_file_version(image,0x400,&ms,&ls)==-1);                 /* resource beyond the file */
    image[0x500+6]='X';assert(ndp_file_version(image,sizeof(image),&ms,&ls)==-1); /* wrong key */
    build(1,2);p32(0x500+40,0x12345678);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==-1); /* signature */
    build(1,2);p16(0x500+2,0);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==0);     /* no fixed info */
    build(1,2);p32(0x400+16,6);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==0);      /* no RT_VERSION */
    build(1,2);p16(0x400+14,0xffff);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==-1); /* entry count */
    build(1,2);p32(0x58+116,0);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==0);       /* no resources */
    build(1,2);image[0]='Z';assert(ndp_file_version(image,sizeof(image),&ms,&ls)==0);          /* not an image */
    build(1,2);p32(0x400+0x48,0x1500);assert(ndp_file_version(image,sizeof(image),&ms,&ls)==-1); /* data outside */
    /* CopyFiles decisions. */
    struct ndp_copy_target t={0};
    assert(ndp_copy_decide(0,&t)==NDP_COPY_REPLACE && ndp_copy_decide(NDP_COPYFLG_REPLACEONLY,&t)==NDP_COPY_KEEP);
    t.exists=true;
    assert(ndp_copy_decide(0,&t)==NDP_COPY_REPLACE);                  /* no version data: target older */
    assert(ndp_copy_decide(NDP_COPYFLG_NO_OVERWRITE,&t)==NDP_COPY_KEEP);
    assert(ndp_copy_decide(NDP_COPYFLG_NO_OVERWRITE|NDP_COPYFLG_NOSKIP,&t)==NDP_COPY_REFUSE); /* not combinable */
    assert(ndp_copy_decide(0x80,&t)==NDP_COPY_REFUSE);                 /* unknown flag */
    t.source_versioned=t.target_versioned=true;t.source_ms=5;t.source_ls=1;t.target_ms=5;t.target_ls=2;
    assert(ndp_copy_decide(0,&t)==NDP_COPY_KEEP && ndp_copy_decide(NDP_COPYFLG_NO_VERSION_DIALOG,&t)==NDP_COPY_KEEP);
    assert(ndp_copy_decide(NDP_COPYFLG_NOVERSIONCHECK,&t)==NDP_COPY_REPLACE);
    t.target_ls=1;assert(ndp_copy_decide(0,&t)==NDP_COPY_REPLACE && ndp_copy_decide(NDP_COPYFLG_OVERWRITE_OLDER_ONLY,&t)==NDP_COPY_KEEP);
    t.target_ms=4;t.target_ls=9;assert(ndp_copy_decide(NDP_COPYFLG_OVERWRITE_OLDER_ONLY,&t)==NDP_COPY_REPLACE);
    t.target_versioned=false;t.target_ms=9;assert(ndp_copy_decide(0,&t)==NDP_COPY_REPLACE); /* one side unversioned */
    t.in_use=true;assert(ndp_copy_decide(0,&t)==NDP_COPY_AT_RESTART && ndp_copy_decide(NDP_COPYFLG_FORCE_FILE_IN_USE,&t)==NDP_COPY_AT_RESTART);
    t.target_versioned=true;assert(ndp_copy_decide(0,&t)==NDP_COPY_KEEP); /* a newer open target is simply kept */
    assert(ndp_copy_decide(0,NULL)==NDP_COPY_REFUSE);
    struct ndp_copy_target boot={.exists=true};
    assert(ndp_copy_decide(NDP_COPYFLG_REPLACE_BOOT_FILE,&boot)==NDP_COPY_AT_RESTART);
    boot.exists=false;assert(ndp_copy_decide(NDP_COPYFLG_REPLACE_BOOT_FILE,&boot)==NDP_COPY_REPLACE);
    /* DelFiles decisions. */
    assert(ndp_delete_decide(0,false,false)==NDP_DELETE_ABSENT && ndp_delete_decide(0,true,false)==NDP_DELETE_NOW);
    assert(ndp_delete_decide(0,true,true)==NDP_DELETE_KEEP && ndp_delete_decide(NDP_DELFLG_IN_USE,true,true)==NDP_DELETE_AT_RESTART);
    assert(ndp_delete_decide(NDP_DELFLG_IN_USE1,true,true)==NDP_DELETE_AT_RESTART);
    /* Round 12 decision 2: Windows long names, and their UTF-8 path text. */
    assert(!ndp_dirid_leaf(10,"\\Program Files\\Intel PRO","PROSet Help (v2).exe",leaf,sizeof(leaf)) &&
           !strcmp(leaf,"WINDOWS\\Program Files\\Intel PRO\\PROSet Help (v2).exe"));
    assert(ndp_dirid_leaf(10,"A B\\..","x",leaf,sizeof(leaf))==-22 && ndp_dirid_leaf(10,0,"nul.txt",leaf,sizeof(leaf))==-22);
    assert(ndp_dirid_leaf(10,"x.","y",leaf,sizeof(leaf))==-22 && ndp_dirid_leaf(10,0,"a*b",leaf,sizeof(leaf))==-22);
    char utf8[64];
    assert(!ndp_ansi_utf8(1252,"Caf\351 \200 \223x\224",utf8,sizeof(utf8)));
    assert(!strcmp(utf8,"Caf\303\251 \342\202\254 \342\200\234x\342\200\235"));
    assert(ndp_ansi_utf8(1252,"\351",utf8,3)==0 && ndp_ansi_utf8(1252,"\351",utf8,2)==-36); /* 2 bytes and NUL */
    assert(ndp_ansi_utf8(0,"x",utf8,sizeof(utf8))==-84 && ndp_ansi_utf8(1252,0,utf8,sizeof(utf8))==-22);
    assert(!ndp_ansi_utf8(1252,"",utf8,1) && !utf8[0]);
    ini_tests();
    puts("PASS setup files: DIRID 10/11/12/17/18/20 leaves, VS_FIXEDFILEINFO and nine malformed/absent forms, "
         "CopyFiles version/flag/in-use decisions, DelFiles in-use decisions, round 12 long-name leaves and ANSI-to-UTF-8 path text");
    return 0;
}
