/* fx-bc-dos2 host tests, included by dosbox_properties_test.c (its stubs,
 * key/text/event helpers and DOSBOX_PIF_ROOT fixture tree): DFPB profiles,
 * Protected in CREATE, every Windows 9x PIF section with round-trip
 * preservation, the private AUTOEXEC PATH, the Configuration options and
 * the launch-time CiukiDOS mode suggestion. Every case fails on the code
 * before fx-bc-dos2 (missing behaviour or interface).
 * SPDX-License-Identifier: MIT */
#define DOS2_PRIVATE DOSBOX_PIF_ROOT "/private"
/* The private C: of the fixture: case-insensitive components below
 * DOS2_PRIVATE, as the kernel's dos_titles_read resolves 8.3 names. */
static int dos2_busy;   /* a DOS window holds the journal */
static int dos2_private_file(struct ciuki_dosvm_command *c)
{
    if (dos2_busy) { errno=EBUSY; return -1; }
    assert(c->version==1 && c->size==sizeof(*c) && !c->id && !c->generation && !c->focused && !c->name[0]);
    assert(c->text.capacity>=16 && c->text.capacity<=CIUKI_DOSVM_PRIVATE_FILE_MAX);
    assert(dosbox_private_buffer && c->text.buffer==(uint32_t)(uintptr_t)dosbox_private_buffer);
    char *buffer=dosbox_private_buffer, path[CIUKI_DOSVM_PRIVATE_PATH_MAX];
    assert(memchr(buffer,0,sizeof(path))); strcpy(path,buffer);
    if ((path[0]!='C' && path[0]!='c') || path[1]!=':' || path[2]!='\\') { errno=EINVAL; return -1; }
    char native[512]; snprintf(native,sizeof(native),"%s",DOS2_PRIVATE);
    for (char *s=path+3;*s;) {
        size_t n=strcspn(s,"\\"); char part[16];
        if (!n || n>12) { errno=EINVAL; return -1; }
        memcpy(part,s,n); part[n]=0;
        DIR *dir=opendir(native); if (!dir) { errno=ENOENT; return -1; }
        struct dirent *e; int found=0;
        while ((e=readdir(dir))) if (!strcasecmp(e->d_name,part)) {
            size_t at=strlen(native); snprintf(native+at,sizeof(native)-at,"/%s",e->d_name); found=1; break;
        }
        closedir(dir);
        if (!found) { errno=ENOENT; return -1; }
        s+=n; if (*s) s++;
    }
    struct stat st; if (stat(native,&st)) { errno=ENOENT; return -1; }
    if (S_ISDIR(st.st_mode)) { errno=EISDIR; return -1; }
    if ((uint64_t)st.st_size>c->text.capacity) { errno=EFBIG; return -1; }
    FILE *f=fopen(native,"rb"); assert(f);
    size_t got=fread(buffer,1,c->text.capacity,f); assert(!fclose(f));
    c->changed=(uint32_t)got; c->state=1; return 0;
}
static void dos2_write(const char *path,const char *text) { write_record(path,text,strlen(text)); }
static void dos2_rm(const char *path) { assert(!unlink(path) || errno==ENOENT); }

/* DFPA -> DFPB keeps every DFPA field and adds Protected off, Suggest on. */
static void dos2_profile_tests(void)
{
    struct dosbox_profile p,read; char path[192];
    dosbox_profile_default(&p,"C:\\DOS2\\PROT.EXE");
    assert(p.magic==0x42504644u && !p.protect && p.suggest && !p.realmode && dosbox_profile_valid(&p));
    p.magic=DOSBOX_PROFILE_MAGIC_VA; p.zoom=2; p.placement_valid=1; p.placement.normal_x=33;
    assert(!dosbox_profile_path(p.key,path,sizeof(path))); write_record(path,&p,DOSBOX_PROFILE_VA_BYTES);
    dosbox_profile_default(&read,"C:\\DOS2\\PROT.EXE");
    assert(dosbox_profile_load(&read)==1 && read.magic==DOSBOX_PROFILE_MAGIC && read.zoom==2 && read.placement.normal_x==33 &&
           !read.protect && read.suggest && !read.realmode);
    read.protect=2; assert(!dosbox_profile_valid(&read)); read.protect=1;
    read.realmode=0x20; assert(!dosbox_profile_valid(&read)); read.realmode=DOSBOX_RMOPT_MASK;
    assert(!dosbox_profile_save(&read));
    dosbox_profile_default(&p,"C:\\DOS2\\PROT.EXE"); assert(dosbox_profile_load(&p)==1 && p.protect && p.realmode==DOSBOX_RMOPT_MASK);
    struct ciuki_dosvm_command c; memset(&c,0,sizeof(c));
    dosbox_profile_cpu(&p,&c); assert(c.boot.flags==CIUKI_DOSVM_BOOT_PROTECT && (c.boot.flags&~CIUKI_DOSVM_BOOT_FLAGS)==0);
    p.protect=0; dosbox_profile_cpu(&p,&c); assert(!(c.boot.flags&CIUKI_DOSVM_BOOT_PROTECT));
    assert(!unlink(path));
    puts("PASS fx-bc-dos2 profile: DFPA migrates to DFPB (Protected off, Suggest on), bounds, CREATE PROTECT flag");
}
/* A Windows 98 PIF as PIFMGR writes it, with the sections CiukiOS does not
 * edit: an NT 3.1 section, a COMMENT and unknown bits. */
static size_t dos2_foreign_pif(uint8_t *f,const char *config,const char *autoexec)
{
    memset(f,0,DOSBOX_PIF_MAX);
    size_t base=fixture_pif(f,1);
    /* Unknown bits in known sections: PfW386Flags fVMLocked (40000h) and
     * fAmbiguousPIF (40000000h), MSflags fCOM1, the VMM window position. */
    uint8_t *r386=f+0x171+0x16+0x16;
    dosbox_pif_w32(r386+0x10,dosbox_pif_u32(r386+0x10)|0x40000u|0x40000000u|DOSBOX_PIF_REALMODE|DOSBOX_PIF_GLOBAL_PROTECT);
    f[0x63]|=0x80; dosbox_pif_w16(r386+2,128);   /* PfW386minmem, not a CiukiOS field */
    unsigned vmm_head=0x171+0x16+0x16+0x68; uint8_t *v=f+vmm_head+0x16;
    dosbox_pif_w16(v+0x142,111); dosbox_pif_w16(v+0x144,222);
    unsigned at=(unsigned)base;
    dosbox_pif_w16(f+vmm_head+16,at);
    static const char nt_name[]="WINDOWS NT  3.1";
    memcpy(f+at,nt_name,16); dosbox_pif_w16(f+at+18,at+0x16); dosbox_pif_w16(f+at+20,0x8C);
    uint8_t *nt=f+at+0x16; for (unsigned i=0;i<12;i++) nt[i]=(uint8_t)(0xA0+i);
    memcpy(nt+0x0C,"%SystemRoot%\\SYSTEM32\\AUTOEXEC.NT",33); memcpy(nt+0x4C,"%SystemRoot%\\SYSTEM32\\CONFIG.NT",31);
    unsigned next=at+0x16+0x8C;
    dosbox_pif_w16(f+at+16,next); at=next;
    memcpy(f+at,"COMMENT",8); dosbox_pif_w16(f+at+18,at+0x16); dosbox_pif_w16(f+at+20,9);
    memcpy(f+at+0x16,"keep me!",9);
    next=at+0x16+9; unsigned last=at;
    if (config) {
        dosbox_pif_w16(f+last+16,next); at=next;
        memcpy(f+at,DOSBOX_PIF_SIG_CONFIG,16); size_t n=strlen(config)+1;
        dosbox_pif_w16(f+at+18,at+0x16); dosbox_pif_w16(f+at+20,(unsigned)n); memcpy(f+at+0x16,config,n);
        last=at; next=at+0x16+(unsigned)n;
        dosbox_pif_w16(f+last+16,next); at=next;
        memcpy(f+at,DOSBOX_PIF_SIG_AUTOEXEC,16); n=strlen(autoexec)+1;
        dosbox_pif_w16(f+at+18,at+0x16); dosbox_pif_w16(f+at+20,(unsigned)n); memcpy(f+at+0x16,autoexec,n);
        last=at; next=at+0x16+(unsigned)n;
    }
    dosbox_pif_w16(f+last+16,0xFFFF);
    return next;
}
static const uint8_t *dos2_section(const uint8_t *f,size_t n,const char *name,unsigned *size)
{
    struct dosbox_pif_doc doc; assert(!dosbox_pif_parse(f,n,&doc));
    const struct dosbox_pif_record *r=dosbox_pif_find(&doc,name,0);
    if (!r) return NULL;
    *size=r->size; return f+r->start;
}
static void dos2_pif_tests(void)
{
    uint8_t *f=calloc(1,DOSBOX_PIF_MAX),*out=calloc(1,DOSBOX_PIF_MAX),*again=calloc(1,DOSBOX_PIF_MAX);
    assert(f && out && again);
    struct dosbox_profile p,q;
    /* 1. Every 4.0 flag and the MS-DOS mode files are read. */
    size_t n=dos2_foreign_pif(f,"DEVICE=C:\\DOS\\HIMEM.SYS\r\nDEVICE=C:\\DOS\\EMM386.EXE RAM\r\n",
                              "C:\\MOUSE\\MOUSE.COM\r\nSET BLASTER=A220 I5 D1 T6\r\n");
    dosbox_profile_default(&p,"C:\\WOLF3D\\WOLF3D.EXE"); unsigned kept=9;
    assert(!dosbox_pif_import_report(f,n,&p,&kept) && !kept);
    assert(p.protect && p.dosmode.enabled && p.dosmode.warn && p.suggest && p.dosmode.custom);
    assert(!strcmp(p.dosmode.config,"DEVICE=C:\\DOS\\HIMEM.SYS\nDEVICE=C:\\DOS\\EMM386.EXE RAM"));
    assert(!strcmp(p.dosmode.autoexec,"C:\\MOUSE\\MOUSE.COM\nSET BLASTER=A220 I5 D1 T6"));
    /* 2. Unchanged settings write the same PIF byte for byte. */
    int m=dosbox_pif_build(&p,NULL,f,n,out,DOSBOX_PIF_MAX);
    assert(m==(int)n && !memcmp(out,f,n));
    /* 3. One changed setting changes only its bytes; NT 3.1, COMMENT, unknown
     * bits, PfW386minmem and the window position survive. */
    p.idle=20; p.protect=0; p.suggest=0; p.dosmode.warn=0;
    m=dosbox_pif_build(&p,NULL,f,n,out,DOSBOX_PIF_MAX); assert(m==(int)n);
    unsigned a,b; const uint8_t *s1=dos2_section(f,n,"WINDOWS NT  3.1",&a),*s2=dos2_section(out,(size_t)m,"WINDOWS NT  3.1",&b);
    assert(s1 && s2 && a==0x8C && b==a && !memcmp(s1,s2,a));
    s1=dos2_section(out,(size_t)m,"COMMENT",&a); assert(s1 && a==9 && !memcmp(s1,"keep me!",9));
    const uint8_t *r386=dos2_section(out,(size_t)m,DOSBOX_PIF_SIG_386,&a),*vmm=dos2_section(out,(size_t)m,DOSBOX_PIF_SIG_VMM,&b);
    uint32_t flags=dosbox_pif_u32(r386+0x10);
    assert((flags&0x40000u) && (flags&0x40000000u) && !(flags&DOSBOX_PIF_GLOBAL_PROTECT) && (flags&DOSBOX_PIF_NO_SUGGEST) &&
           (flags&DOSBOX_PIF_REALMODE) && (flags&DOSBOX_PIF_REALMODE_SILENT) && dosbox_pif_u16(r386+2)==128 && (out[0x63]&0x80));
    assert(dosbox_pif_u16(vmm+0xB6)==20 && dosbox_pif_u16(vmm+0x142)==111 && dosbox_pif_u16(vmm+0x144)==222);
    for (size_t i=0;i<n;i++) {
        size_t r=(size_t)(r386-out),v=(size_t)(vmm-out);
        int edited=(i>=r+0x10 && i<r+0x14) || (i>=v+0xB6 && i<v+0xB8);
        if (!edited) assert(out[i]==f[i]);
    }
    dosbox_profile_default(&q,p.key); assert(!dosbox_pif_import(out,(size_t)m,&q) && !q.protect && !q.suggest && !q.dosmode.warn && q.idle==20);
    /* 4. New MS-DOS mode files replace the 4.0 sections; current
     * configuration removes them; foreign sections stay. */
    strcpy(p.dosmode.config,"FILES=30"); strcpy(p.dosmode.autoexec,"CD \\GAME");
    m=dosbox_pif_build(&p,NULL,f,n,out,DOSBOX_PIF_MAX); assert(m>0);
    s1=dos2_section(out,(size_t)m,DOSBOX_PIF_SIG_CONFIG,&a); assert(s1 && a==11 && !memcmp(s1,"FILES=30\r\n",11));
    s1=dos2_section(out,(size_t)m,DOSBOX_PIF_SIG_AUTOEXEC,&a); assert(s1 && a==11 && !memcmp(s1,"CD \\GAME\r\n",11));
    assert(dos2_section(out,(size_t)m,"WINDOWS NT  3.1",&a) && dos2_section(out,(size_t)m,"COMMENT",&a));
    p.dosmode.custom=0; m=dosbox_pif_build(&p,NULL,f,n,out,DOSBOX_PIF_MAX); assert(m>0);
    assert(!dos2_section(out,(size_t)m,DOSBOX_PIF_SIG_CONFIG,&a) && !dos2_section(out,(size_t)m,DOSBOX_PIF_SIG_AUTOEXEC,&a));
    dosbox_profile_default(&q,p.key); assert(!dosbox_pif_import(out,(size_t)m,&q) && !q.dosmode.custom && q.dosmode.enabled);
    /* 5. Files beyond the editable bounds are kept as written (report). */
    char *big=calloc(1,DOSBOX_PIF_TEXT_MAX); assert(big);
    for (unsigned i=0;i<30;i++) strcat(big,"REM a line among thirty\r\n");
    n=dos2_foreign_pif(f,big,"WIN\r\n");
    dosbox_profile_default(&p,"C:\\WOLF3D\\WOLF3D.EXE"); assert(!dosbox_pif_import_report(f,n,&p,&kept) && kept==DOSBOX_PIF_KEPT_CONFIG);
    assert(!p.dosmode.custom && !p.dosmode.config[0]);
    m=dosbox_pif_build(&p,NULL,f,n,out,DOSBOX_PIF_MAX); assert(m==(int)n && !memcmp(out,f,n));
    free(big);
    /* 6. A new PIF is the canonical layout plus the 4.0 files; it reads back. */
    dosbox_profile_default(&p,"C:\\WOLF3D\\WOLF3D.EXE"); p.dosmode.enabled=1; p.dosmode.custom=1; p.protect=1;
    strcpy(p.dosmode.config,"DOS=HIGH"); strcpy(p.dosmode.autoexec,"PATH C:\\DOS");
    m=dosbox_pif_build(&p,"Wolf",NULL,0,out,DOSBOX_PIF_MAX);
    assert(m==(int)DOSBOX_PIF_BYTES+2*0x16+11+14 && !memcmp(out+2,"Wolf",4));
    dosbox_profile_default(&q,p.key); assert(!dosbox_pif_import(out,(size_t)m,&q));
    assert(q.protect && q.dosmode.enabled && q.dosmode.custom && !strcmp(q.dosmode.config,"DOS=HIGH") && !strcmp(q.dosmode.autoexec,"PATH C:\\DOS"));
    /* 7. A Windows 286-only PIF supplies its XMS limit. */
    memset(f,0,DOSBOX_PIF_MAX); memcpy(f+0x24,"C:\\WOLF3D\\WOLF3D.EXE",20); memcpy(f+0x171,"MICROSOFT PIFEX",16);
    dosbox_pif_w16(f+0x171+16,0x187); dosbox_pif_w16(f+0x171+20,0x171);
    memcpy(f+0x187,"WINDOWS 286 3.0",16); dosbox_pif_w16(f+0x187+16,0xFFFF); dosbox_pif_w16(f+0x187+18,0x19D); dosbox_pif_w16(f+0x187+20,6);
    dosbox_pif_w16(f+0x19D,2100);
    dosbox_profile_default(&p,"C:\\WOLF3D\\WOLF3D.EXE"); assert(!dosbox_pif_import(f,0x1A3,&p) && p.xms==2048);
    /* 8. Malformed: a section over the basic section or past the end. */
    dosbox_pif_w16(f+0x187+18,0x100); assert(dosbox_pif_import(f,0x1A3,&p)<0 && errno==EINVAL);
    dosbox_pif_w16(f+0x187+18,0x19D); dosbox_pif_w16(f+0x187+20,600); assert(dosbox_pif_import(f,0x1A3,&p)<0 && errno==EINVAL);
    free(f); free(out); free(again);
    puts("PASS fx-bc-dos2 PIF sections: 4.0 flags and CONFIG/AUTOEXEC sections read, byte-identical round trip, "
         "only edited fields change, NT 3.1/COMMENT/unknown bits kept, oversized files kept, 286-only XMS, bounds");
}
/* Apps.inf: gmp, the real-mode options, Disable=ems, and the suggestion. */
static void dos2_inf_tests(void)
{
    struct dosbox_profile p,before; uint32_t realmode=9;
    dosbox_profile_default(&p,"C:\\GAMES\\DOOM.EXE");
    assert(dosbox_inf_import("[PIF95]\nDOOM.EXE=%d%,,0,0,doom\n[doom]\nEnable=dos,mse,cdr,gmp,ems\nDisable=net,awc,rwp\n",&p)==1);
    assert(p.protect && p.dosmode.enabled && p.realmode==(DOSBOX_RMOPT_MOUSE|DOSBOX_RMOPT_CDROM|DOSBOX_RMOPT_EMS) && !p.ems);
    assert(dosbox_inf_import("[PIF95]\nDOOM.EXE=%d%,,0,0,doom\n[doom]\nDisable=ems,gmp\nEnable=dsk,net\n",&p)==1);
    assert(!p.protect && p.ems==DOSBOX_MEMORY_NONE && p.realmode==(DOSBOX_RMOPT_MOUSE|DOSBOX_RMOPT_CDROM|DOSBOX_RMOPT_DISKLOCK|DOSBOX_RMOPT_NETWORK));
    before=p; assert(dosbox_inf_import("[PIF95]\nDOOM.EXE=%d%,,0,0,doom\n[doom]\nEnable=zzz\n",&p)<0 && errno==ENOTSUP && !memcmp(&p,&before,sizeof(p)));
    mkpath(DOSBOX_PIF_ROOT); mkpath(DOSBOX_PIF_ROOT "/Windows"); mkpath(DOSBOX_PIF_ROOT "/Windows/Inf");
    dos2_write(DOSBOX_PIF_ROOT "/Windows/Inf/APPS.INF","[PIF95]\r\ndoom.exe=%d%,,0,0,doom\r\nkeen.exe=%k%,,0,0,keen\r\n"
               "[doom]\r\nEnable=dos,cdr\r\n[keen]\r\nEnable=cwe\r\n");
    dosbox_profile_default(&p,"C:\\GAMES\\DOOM.EXE");
    assert(dosbox_suggest_dosmode(&p,&realmode)==1 && realmode==DOSBOX_RMOPT_CDROM);
    p.suggest=0; assert(!dosbox_suggest_dosmode(&p,&realmode) && !realmode);
    p.suggest=1; p.dosmode.enabled=1; assert(!dosbox_suggest_dosmode(&p,&realmode));
    dosbox_profile_default(&p,"C:\\GAMES\\KEEN.EXE"); assert(!dosbox_suggest_dosmode(&p,&realmode));
    dosbox_profile_default(&p,""); assert(!dosbox_suggest_dosmode(&p,&realmode));
    dos2_rm(DOSBOX_PIF_ROOT "/Windows/Inf/APPS.INF");
    assert(!rmdir(DOSBOX_PIF_ROOT "/Windows/Inf") && !rmdir(DOSBOX_PIF_ROOT "/Windows"));
    puts("PASS fx-bc-dos2 Apps.inf: gmp Protected, mse/ems/cdr/net/dsk real-mode options, Disable=ems, ignored awc/rwp, suggestion only for dos entries");
}
/* The session PATH from the private C:\FDAUTO.BAT, and the PIF along it. */
static void dos2_path_tests(void)
{
    char path[DOSBOX_ENV_VALUE];
    mkpath(DOSBOX_PIF_ROOT); mkpath(DOS2_PRIVATE);
    assert(dosbox_session_path(path,sizeof(path))==0 && !strcmp(path,"."));   /* K2043 master environment */
    mkpath(DOS2_PRIVATE "/utils"); mkpath(DOS2_PRIVATE "/bin"); mkpath(DOS2_PRIVATE "/sub");
    dos2_write(DOS2_PRIVATE "/fdauto.bat","@echo off\r\nSET PATH=C:\\SYSTEM;C:\\D48;C:\\\r\nset dosdir=C:\\BIN\r\n"
        "if exist C:\\UTILS\\NUL set PATH=%path%;C:\\Utils\r\nIF NOT EXIST C:\\NOPE\\NUL GOTO skip\r\nPATH C:\\NEVER\r\n:skip\r\n"
        "if errorlevel 1 PATH C:\\NEVER2\r\nrem PATH C:\\REM\r\ncall C:\\SUB\\MORE.BAT\r\nPATH %PATH%;%DOSDIR%;D:\\TOOLS\r\n\x1a garbage\r\n");
    dos2_write(DOS2_PRIVATE "/sub/more.bat","path=%path%;C:\\SUB\r\nexit\r\nPATH C:\\AFTER_EXIT\r\n");
    assert(dosbox_session_path(path,sizeof(path))==1);
    assert(!strcmp(path,"C:\\SYSTEM;C:\\D48;C:\\;C:\\Utils;C:\\SUB;C:\\BIN;D:\\TOOLS"));
    dos2_write(DOS2_PRIVATE "/fdauto.bat","PATH ;\r\nGOTO loop\r\n:loop\r\nGOTO loop\r\n");   /* bounded */
    assert(dosbox_session_path(path,sizeof(path))==1 && !path[0]);
    dos2_write(DOS2_PRIVATE "/fdauto.bat","SET PATH=C:\\UTILS;E:\\GAMES;RELATIVE;D:\\TOOLS\\;C:\\BIN\r\n");
    /* The PIF of a program outside those folders: private C:\UTILS first. */
    mkpath(DOSBOX_PIF_ROOT "/games"); write_record(DOSBOX_PIF_ROOT "/games/tool.exe","MZ",2);
    uint8_t *f=calloc(1,DOSBOX_PIF_MAX); assert(f);
    size_t n=fixture_pif(f,1);
    memcpy(f+0x24,"C:\\GAMES\\TOOL.EXE\0\0\0",20);
    write_record(DOS2_PRIVATE "/utils/Tool.pif",f,n);
    mkpath(DOSBOX_PIF_ROOT "/tools"); write_record(DOSBOX_PIF_ROOT "/tools/TOOL.PIF",f,n);
    struct dosbox_pif_source src;
    dos2_busy=1; assert(!dosbox_pif_lookup("C:\\GAMES\\TOOL.EXE",&src)); dos2_busy=0;   /* a running window: no PATH step */
    assert(dosbox_pif_lookup("C:\\GAMES\\TOOL.EXE",&src)==1 && src.kind==DOSBOX_PIF_PRIVATE && !strcmp(src.path,"C:\\UTILS\\TOOL.PIF"));
    struct dosbox_profile p; char name[32];
    dosbox_profile_default(&p,"C:\\GAMES\\TOOL.EXE");
    assert(dosbox_pif_adopt(&p,name,sizeof(name))==1 && !strcmp(name,"TOOL.PIF") && p.idle==75 && p.hotkey==('W'|0x600u));
    char profile[192]; assert(!dosbox_profile_path(p.key,profile,sizeof(profile)) && !unlink(profile));
    /* Saving writes beside the program, merging the private PIF's sections;
     * the private copy and the D: one are never written. */
    p.idle=33; assert(!dosbox_pif_save(&p,NULL,name,sizeof(name)) && !strcmp(name,"TOOL.PIF"));
    int bytes=dosbox_pif_read(DOSBOX_PIF_ROOT "/games/TOOL.PIF",f,DOSBOX_PIF_MAX); assert(bytes==(int)n);
    struct dosbox_profile q; dosbox_profile_default(&q,p.key); assert(!dosbox_pif_import(f,(size_t)bytes,&q) && q.idle==33);
    bytes=dosbox_pif_read(DOS2_PRIVATE "/utils/Tool.pif",f,DOSBOX_PIF_MAX);
    dosbox_profile_default(&q,p.key); assert(!dosbox_pif_import(f,(size_t)bytes,&q) && q.idle==75);
    dos2_rm(DOSBOX_PIF_ROOT "/games/TOOL.PIF");
    /* The D: entry (native C:\TOOLS) when the private one is absent. */
    dos2_rm(DOS2_PRIVATE "/utils/Tool.pif");
    assert(dosbox_pif_lookup("C:\\GAMES\\TOOL.EXE",&src)==1 && src.kind==DOSBOX_PIF_NATIVE && !strcmp(src.path,DOSBOX_PIF_ROOT "/tools/TOOL.PIF"));
    dos2_rm(DOSBOX_PIF_ROOT "/tools/TOOL.PIF");
    assert(!dosbox_pif_lookup("C:\\GAMES\\TOOL.EXE",&src) && src.kind==DOSBOX_PIF_NONE);
    /* No private C: yet (never opened a DOS window): nothing, no error. */
    dos2_rm(DOS2_PRIVATE "/fdauto.bat");
    assert(!dosbox_pif_lookup("C:\\GAMES\\TOOL.EXE",&src));
    free(f);
    dos2_rm(DOS2_PRIVATE "/sub/more.bat");
    assert(!rmdir(DOS2_PRIVATE "/sub") && !rmdir(DOS2_PRIVATE "/bin") && !rmdir(DOS2_PRIVATE "/utils") && !rmdir(DOS2_PRIVATE));
    dos2_rm(DOSBOX_PIF_ROOT "/games/tool.exe");
    assert(!rmdir(DOSBOX_PIF_ROOT "/games") && !rmdir(DOSBOX_PIF_ROOT "/tools"));
    puts("PASS fx-bc-dos2 private PATH: FDAUTO.BAT PATH/SET/%VAR%/IF EXIST/GOTO/CALL/EXIT/Ctrl+Z, bounded loops, "
         "private C: and D: PIF lookup in PATH order, adopt, adjacent save merging the private PIF");
}
/* Configuration options from this machine's files. */
static void dos2_wizard_tests(void)
{
    struct dosbox_machine mc; struct dosbox_dosmode m;
    mkpath(DOSBOX_PIF_ROOT); mkpath(DOSBOX_PIF_ROOT "/fdos"); mkpath(DOSBOX_PIF_ROOT "/fdos/bin");
    dosbox_machine_scan(&mc); assert(!mc.available);
    /* Driver files only: the FreeDOS 1.3 template lines. */
    static const char *const files[]={"himemx.exe","jemm386.exe","ctmouse.exe","udvd2.sys","shsucdx.com","lbacache.com","doskey.com"};
    for (unsigned i=0;i<sizeof(files)/sizeof(*files);i++) { char p[256]; snprintf(p,sizeof(p),DOSBOX_PIF_ROOT "/fdos/bin/%s",files[i]); write_record(p,"MZ",2); }
    dosbox_machine_scan(&mc);
    assert(mc.available==(DW_ALL&~(1u<<DW_SOUND)) && mc.source[DW_EMS]==DW_SOURCE_FILES);
    assert(!strcmp(mc.config[DW_EMS][0],"DEVICE=C:\\FDOS\\BIN\\HIMEMX.EXE") &&
           !strcmp(mc.config[DW_EMS][1],"DEVICE=C:\\FDOS\\BIN\\JEMM386.EXE X=TEST NOVME NOINVLPG") && !strcmp(mc.config[DW_EMS][2],"DOS=HIGH,UMB"));
    assert(!strcmp(mc.config[DW_CDROM][0],"DEVICE=C:\\FDOS\\BIN\\UDVD2.SYS /D:CIUKICD1") && !strcmp(mc.autoexec[DW_CDROM][0],"C:\\FDOS\\BIN\\SHSUCDX.COM /D:CIUKICD1"));
    assert(!strcmp(mc.autoexec[DW_MOUSE][0],"C:\\FDOS\\BIN\\CTMOUSE.EXE") && !strcmp(mc.autoexec[DW_CACHE][0],"C:\\FDOS\\BIN\\LBACACHE.COM"));
    /* The machine's own configuration wins, sound included; a CD-ROM needs
     * both of its lines, EMS its manager. */
    dos2_write(DOSBOX_PIF_ROOT "/Config.sys","DEVICE=C:\\DOS\\HIMEM.SYS\r\nDEVICEHIGH=C:\\DOS\\EMM386.EXE RAM\r\nDOS=HIGH,UMB\r\n"
               "DEVICE=C:\\SB16\\DRV\\CTSB16.SYS /UNIT=0 /BLASTER=A:220 I:5 D:1 H:5\r\nDEVICE=C:\\CDROM\\OAKCDROM.SYS /D:MSCD001\r\nFILES=30\r\n");
    dos2_write(DOSBOX_PIF_ROOT "/autoexec.bat","@ECHO OFF\r\nSET BLASTER=A220 I5 D1 H5 P330 T6\r\nC:\\SB16\\DIAGNOSE /S\r\n"
               "LH C:\\MOUSE\\MOUSE.COM\r\nPATH C:\\DOS\r\n");
    dosbox_machine_scan(&mc);
    assert(mc.source[DW_EMS]==DW_SOURCE_CONFIG && !strcmp(mc.config[DW_EMS][1],"DEVICEHIGH=C:\\DOS\\EMM386.EXE RAM"));
    assert(mc.source[DW_SOUND]==DW_SOURCE_CONFIG && !strcmp(mc.autoexec[DW_SOUND][0],"SET BLASTER=A220 I5 D1 H5 P330 T6") &&
           !strcmp(mc.autoexec[DW_SOUND][1],"C:\\SB16\\DIAGNOSE /S") && !strncmp(mc.config[DW_SOUND][0],"DEVICE=C:\\SB16\\DRV\\CTSB16.SYS",29));
    assert(!strcmp(mc.autoexec[DW_MOUSE][0],"LH C:\\MOUSE\\MOUSE.COM") && mc.source[DW_MOUSE]==DW_SOURCE_CONFIG);
    /* OAKCDROM without MSCDEX in AUTOEXEC: the files supply the CD-ROM pair. */
    assert(mc.source[DW_CDROM]==DW_SOURCE_FILES);
    /* Proposal: what the program needs, plus this machine's sound. */
    assert(dosbox_wizard_proposal(&mc,DOSBOX_RMOPT_MOUSE|DOSBOX_RMOPT_NETWORK)==((1u<<DW_MOUSE)|(1u<<DW_SOUND)));
    assert(dosbox_wizard_proposal(&mc,DOSBOX_RMOPT_EMS|DOSBOX_RMOPT_CDROM)==((1u<<DW_EMS)|(1u<<DW_CDROM)|(1u<<DW_SOUND)));
    dosbox_dosmode_default(&m,"C:\\GAMES\\DOOM.EXE"); strcpy(m.config,"FILES=30"); strcpy(m.autoexec,"CD \\GAMES");
    assert(!dosbox_wizard_state(&m,&mc));
    assert(!dosbox_wizard_apply(&m,&mc,(1u<<DW_EMS)|(1u<<DW_SOUND)|(1u<<DW_MOUSE)));
    static const char cfg[]="DEVICE=C:\\DOS\\HIMEM.SYS\nDEVICEHIGH=C:\\DOS\\EMM386.EXE RAM\nDOS=HIGH,UMB\nFILES=30\nDEVICE=C:\\SB16";
    assert(!strncmp(m.config,cfg,sizeof(cfg)-1));
    assert(!strcmp(m.autoexec,"CD \\GAMES\nLH C:\\MOUSE\\MOUSE.COM\nSET BLASTER=A220 I5 D1 H5 P330 T6\nC:\\SB16\\DIAGNOSE /S"));
    assert(dosbox_wizard_state(&m,&mc)==((1u<<DW_EMS)|(1u<<DW_SOUND)|(1u<<DW_MOUSE)));
    /* Applying again changes nothing; deselecting removes exactly its lines. */
    struct dosbox_dosmode same=m; assert(!dosbox_wizard_apply(&m,&mc,dosbox_wizard_state(&m,&mc)) && !memcmp(&same,&m,sizeof(m)));
    assert(!dosbox_wizard_apply(&m,&mc,1u<<DW_SOUND));
    assert(!strncmp(m.config,"FILES=30\nDEVICE=C:\\SB16",sizeof("FILES=30\nDEVICE=C:\\SB16")-1) && !strcmp(m.autoexec,"CD \\GAMES\nSET BLASTER=A220 I5 D1 H5 P330 T6\nC:\\SB16\\DIAGNOSE /S"));
    assert(dosbox_dosmode_valid(&m));
    /* A selection that would overflow the 24-line bound changes nothing. */
    for (unsigned i=0;i<23;i++) strcat(m.autoexec,"\nREM");
    same=m; assert(dosbox_wizard_apply(&m,&mc,DW_ALL)<0 && errno==E2BIG && !memcmp(&same,&m,sizeof(m)));
    /* Unavailable options are never added. */
    struct dosbox_machine none; memset(&none,0,sizeof(none));
    dosbox_dosmode_default(&m,"C:\\X.EXE"); assert(!dosbox_wizard_apply(&m,&none,DW_ALL) && !m.config[0] && !m.autoexec[0]);
    dos2_rm(DOSBOX_PIF_ROOT "/Config.sys"); dos2_rm(DOSBOX_PIF_ROOT "/autoexec.bat");
    for (unsigned i=0;i<sizeof(files)/sizeof(*files);i++) { char p[256]; snprintf(p,sizeof(p),DOSBOX_PIF_ROOT "/fdos/bin/%s",files[i]); dos2_rm(p); }
    assert(!rmdir(DOSBOX_PIF_ROOT "/fdos/bin") && !rmdir(DOSBOX_PIF_ROOT "/fdos"));
    puts("PASS fx-bc-dos2 Configuration options: machine CONFIG.SYS/AUTOEXEC.BAT lines, FreeDOS driver-file fallback, "
         "complete pairs only, program proposal, apply/state/remove idempotent, bounds refusal");
}
static unsigned dos2_scans;
static void dos2_scan(struct dosbox_machine *mc)
{
    dos2_scans++; memset(mc,0,sizeof(*mc));
    dosbox_machine_add(mc,DW_SOUND,0,"SET BLASTER=A220 I5 D1"); mc->source[DW_SOUND]=DW_SOURCE_CONFIG;
    dosbox_machine_add(mc,DW_MOUSE,0,"C:\\MOUSE\\MOUSE.COM"); mc->source[DW_MOUSE]=DW_SOURCE_FILES;
}
/* Advanced: Suggest and Configuration...; the Configuration dialog; the
 * launch-time suggestion; Memory Protected. */
static void dos2_ui_tests(void)
{
    memset(&window,0,sizeof(window));
    dosbox_profile_default(&window.profile,"C:\\GAMES\\DOOM.EXE");
    window.machine_scan=dos2_scan;   /* read on demand, once */
    db_properties(&window); assert(!dos2_scans && !window.machine.available);
    /* Memory page: Protected is a real check box of the draft. */
    db_page(&window,2);
    unsigned protect=DB_FIELD_COUNT;
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if (db_fields[i].offset==offsetof(struct dosbox_profile,protect)) protect=i;
    assert(protect<DB_FIELD_COUNT && db_fields[protect].page==2 && db_kind(protect)==DB_KIND_CHECK);
    window.field=(int)protect; key(CIUKI_KEY_SPACE); assert(window.draft.protect && !window.profile.protect);
    db_page(&window,0);
    db_advanced_open(&window); assert(window.advanced_field==DB_ADV_MODE && window.suggest_draft);
    key(CIUKI_KEY_TAB); key(CIUKI_KEY_TAB); key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_CANCEL);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_SUGGEST);
    key(CIUKI_KEY_SPACE); assert(!window.suggest_draft);
    key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_MODE); key(CIUKI_KEY_SPACE);
    assert(!db_adv_enabled(&window,DB_ADV_SUGGEST) && !db_adv_enabled(&window,DB_ADV_WIZARD));
    window.advanced_field=DB_ADV_CUSTOM; key(CIUKI_KEY_SPACE); assert(db_adv_enabled(&window,DB_ADV_WIZARD));
    window.advanced_field=DB_ADV_AUTOEXEC; key(CIUKI_KEY_TAB); assert(window.advanced_field==DB_ADV_WIZARD);
    text("CD \\DOOM"); assert(!strcmp(window.dosmode_draft.autoexec,""));     /* a button takes no text */
    key(CIUKI_KEY_ENTER); assert(window.wizard && window.wizard_field==DW_MOUSE && !window.wizard_selected && dos2_scans==1);
    /* Unavailable options are skipped; Space toggles; OK writes the lines. */
    key(CIUKI_KEY_TAB); assert(window.wizard_field==DW_SOUND);
    key(CIUKI_KEY_SPACE); key(CIUKI_KEY_UP); assert(window.wizard_field==DW_MOUSE); key(CIUKI_KEY_SPACE);
    static uint32_t guest[640*480],pixels[640*480];
    struct du_canvas canvas={pixels,640,480,{0,0,640,480}};
    db_paint(&window,&canvas,guest);
    struct du_rect r=db_wiz_rect(DB_WIZ_OK);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    assert(!window.wizard && window.advanced && !strcmp(window.dosmode_draft.autoexec,"C:\\MOUSE\\MOUSE.COM\nSET BLASTER=A220 I5 D1"));
    assert(window.draft.realmode==DOSBOX_RMOPT_MOUSE);
    /* Reopened, the marks follow the text; Esc cancels only the options. */
    key(CIUKI_KEY_ENTER); assert(window.wizard && window.wizard_selected==((1u<<DW_MOUSE)|(1u<<DW_SOUND)) && dos2_scans==1);
    key(CIUKI_KEY_SPACE); key(CIUKI_KEY_ESCAPE); assert(!window.wizard && window.advanced && strstr(window.dosmode_draft.autoexec,"MOUSE"));
    r=db_adv_rect(DB_ADV_WIZARD); event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(window.wizard);
    r=db_wiz_rect(DW_EMS); event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);
    assert(!(window.wizard_selected&(1u<<DW_EMS)));                              /* not installed: no mark */
    r=db_wiz_rect(DB_WIZ_CANCEL); event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); assert(!window.wizard);
    db_paint(&window,&canvas,guest); assert(!window.dirty);
    window.advanced_field=DB_ADV_OK; key(CIUKI_KEY_ENTER);
    assert(!window.advanced && window.draft.dosmode.enabled && window.draft.dosmode.custom && !window.draft.suggest);
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_APPLY && window.profile.protect && !window.profile.suggest);
    struct dosbox_profile saved; dosbox_profile_default(&saved,"C:\\GAMES\\DOOM.EXE");
    assert(dosbox_profile_load(&saved)==1 && saved.protect && !saved.suggest && saved.realmode==DOSBOX_RMOPT_MOUSE &&
           !strcmp(saved.dosmode.autoexec,"C:\\MOUSE\\MOUSE.COM\nSET BLASTER=A220 I5 D1"));
    char profile[192]; assert(!dosbox_profile_path(saved.key,profile,sizeof(profile)) && !unlink(profile));
    /* The launch-time suggestion: Run in a window, Don't suggest again, Set up. */
    memset(&window,0,sizeof(window)); dosbox_profile_default(&window.profile,"C:\\GAMES\\DOOM.EXE");
    dosbox_machine_add(&window.machine,DW_SOUND,0,"SET BLASTER=A220 I5 D1");
    dosbox_machine_add(&window.machine,DW_MOUSE,0,"C:\\MOUSE\\MOUSE.COM");
    db_offer_open(&window,DOSBOX_RMOPT_MOUSE);
    assert(event(CIUKI_INPUT_MOTION,0,10,10)==DB_NONE && window.offer);
    key(CIUKI_KEY_RIGHT); assert(window.offer_field==DB_OFFER_WINDOW);
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_OFFER_RUN && !window.offer && window.profile.suggest);
    db_offer_open(&window,DOSBOX_RMOPT_MOUSE); r=db_offer_rect(DB_OFFER_NEVER);
    event(CIUKI_INPUT_MOTION,0,r.x+3,r.y+3); assert(event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0)==DB_OFFER_RUN && !window.profile.suggest);
    window.profile.suggest=1; db_offer_open(&window,DOSBOX_RMOPT_MOUSE);
    db_paint(&window,&canvas,guest);
    assert(event(CIUKI_INPUT_KEY,CIUKI_KEY_ENTER,1,0)==DB_OFFER_SETUP && !window.offer && window.properties && window.advanced);
    assert(window.dosmode_draft.enabled && window.dosmode_draft.custom && window.draft.realmode==DOSBOX_RMOPT_MOUSE);
    assert(!strcmp(window.dosmode_draft.autoexec,"C:\\MOUSE\\MOUSE.COM\nSET BLASTER=A220 I5 D1") && !window.profile.dosmode.enabled);
    key(CIUKI_KEY_ESCAPE); key(CIUKI_KEY_ESCAPE); assert(!window.properties && !window.profile.dosmode.enabled);
    puts("PASS fx-bc-dos2 sheet: Memory Protected, Advanced Suggest/Configuration... Tab order and greying, "
         "Configuration dialog keys/mouse/unavailable options, sheet OK stores DFPB, suggestion Set up/Run/Don't suggest");
}
static void dos2_tests(void) { dos2_profile_tests(); dos2_pif_tests(); dos2_inf_tests(); dos2_path_tests(); dos2_wizard_tests(); dos2_ui_tests(); }
