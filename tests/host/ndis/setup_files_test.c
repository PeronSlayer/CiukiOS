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
    puts("PASS setup files: DIRID 10/11/12/17/18/20 leaves, VS_FIXEDFILEINFO and nine malformed/absent forms, "
         "CopyFiles version/flag/in-use decisions, DelFiles in-use decisions, round 12 long-name leaves and ANSI-to-UTF-8 path text");
    return 0;
}
