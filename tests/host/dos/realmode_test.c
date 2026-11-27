/* Real startup transaction plus executed shell/WIN return code.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/dosbox/realmode.h"
#include <assert.h>
#include <x86emu.h>
/* Fixture FAT metadata: deliberately non-first aliases for long components. */
int ciuki_file_info_get(const char *path,struct ciuki_file_info *out)
{
    const char *leaf=strrchr(path,'/');assert(leaf);leaf++;
    static const struct { const char *long_name,*short_name; } names[]={
        {"Documents","DOCS~7"},{"Start Menu","STMENU~4"},{"Application Data","APPDAT~3"},
        {"Temporary Internet Files","CACHE~6"},{"CiukiAdministrator","CIUKIA~9"}};
    const char *short_name=leaf;
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)if(!strcmp(leaf,names[i].long_name))short_name=names[i].short_name;
    assert(dr_short_component(short_name,strlen(short_name)));
    memset(out,0,sizeof(*out));out->mask=CIUKI_FILE_INFO_SHORT_NAME;
    for(size_t i=0;i<=strlen(short_name);i++)out->short_name[i]=short_name[i]>='a'&&short_name[i]<='z'?(char)(short_name[i]-32):short_name[i];
    return 0;
}
static char *read_text(const char *name)
{
    FILE *f=fopen(name,"rb");assert(f);char *s=calloc(1,40000);assert(s);
    assert(fread(s,1,39999,f)<39999);assert(!ferror(f));assert(!fclose(f));return s;
}
static void write_text(const char *name,const char *s)
{ assert(!dosbox_real_write(name,s,strlen(s))); }
static unsigned char memory[0x20000];
static unsigned flushes,execs,resets,fail_exec,italian_shell;
static unsigned memio(x86emu_t *e,u32 at,u32 *value,unsigned type)
{
    unsigned size=(type&255)==X86EMU_MEMIO_16 ? 2 : (type&255)==X86EMU_MEMIO_32 ? 4 : 1;
    unsigned kind=type&~255u;
    if(kind==X86EMU_MEMIO_I){assert(at==0x64);*value=0;return 0;}
    if(kind==X86EMU_MEMIO_O){assert(at==0x64 && (*value&255)==0xfe && flushes==1);
        assert(memory[0x472]==0x34 && memory[0x473]==0x12);resets++;x86emu_stop(e);return 0;}
    assert(at<=sizeof(memory) && size<=sizeof(memory)-at);
    if(kind==X86EMU_MEMIO_W)memcpy(memory+at,value,size);else{*value=0;memcpy(value,memory+at,size);}return 0;
}
/* fx-gap61 DOS-9: List of Lists with NUL -> CON -> (CIUKDSK unit) chain. */
static int dos_drive_number=-1;
static unsigned lists;
static void device(unsigned at,unsigned next,unsigned attr,const char *name,int drive)
{
    memory[at]=(unsigned char)next;memory[at+1]=(unsigned char)(next>>8);
    memory[at+2]=next==0xffff ? 0xff : 0x00;memory[at+3]=next==0xffff ? 0xff : 0x18;
    memory[at+4]=(unsigned char)attr;memory[at+5]=(unsigned char)(attr>>8);
    memcpy(memory+at+10,name,8);memory[at+18]=(unsigned char)drive;
}
static int interrupt(x86emu_t *e,u8 vector,unsigned type)
{
    (void)type;assert(vector==0x21);
    if(e->x86.R_AH==0x52){
        lists++;
        device(0x18022,0x100,0x8004,"NUL     ",0);
        device(0x18100,dos_drive_number>=0 ? 0x200 : 0xffff,0x8013,"CON     ",0);
        if(dos_drive_number>=0)device(0x18200,0xffff,0x0002,"\x01" "CIUKDSK",dos_drive_number);
        e->x86.seg[R_ES_INDEX].sel=0x1800;e->x86.seg[R_ES_INDEX].base=0x18000;e->x86.R_BX=0;return 1;
    }
    if(e->x86.R_AH==0x4a){e->x86.R_EFLG&=~1u;return 1;}
    if(e->x86.R_AH==0x0d){flushes++;return 1;}
    assert(e->x86.R_AX==0x4b00 && !execs && !flushes);execs++;
    assert(!strcmp((char *)memory+e->x86.R_DS_BASE+e->x86.R_DX,italian_shell ? "C:\\SYSTEM\\DOS\\IT\\COMMAND.COM" : "C:\\SYSTEM\\DOS\\COMMAND.COM"));
    unsigned params=e->x86.R_ES_BASE+e->x86.R_BX;
    unsigned off=memory[params+2]|(unsigned)memory[params+3]<<8;
    unsigned seg=memory[params+4]|(unsigned)memory[params+5]<<8;
    char tail[96];snprintf(tail,sizeof(tail),"%s%s",italian_shell ? " C:\\SYSTEM\\DOS\\IT\\ /E:4096 /K C:\\SYSTEM\\DOS\\AUTOEXEC.BAT" : " C:\\ /E:4096 /K C:\\SYSTEM\\DOS\\AUTOEXEC.BAT",
                                dos_drive_number==3 ? " D:" : "");
    assert(memory[seg*16+off]==strlen(tail));
    assert(!memcmp(memory+seg*16+off+1,tail,strlen(tail)) && memory[seg*16+off+1+strlen(tail)]==13);
    if(fail_exec)e->x86.R_EFLG|=1u;else e->x86.R_EFLG&=~1u;return 1;
}
static void execute(const char *path,int shell,int failure)
{
    memset(memory,0,sizeof(memory));FILE *f=fopen(path,"rb");assert(f);
    assert(fread(memory+0x10100,1,4096,f)>0 && !ferror(f));assert(!fclose(f));
    if(italian_shell)memcpy(memory+0x10080,"\x04 /it\r",6);   /* fx-l10n: SHELL=...REALDOS.COM /IT */
    x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,0);assert(e);
    for(unsigned i=0;i<6;i++){e->x86.seg[i].sel=0x1000;e->x86.seg[i].base=0x10000;e->x86.seg[i].limit=0xffff;e->x86.seg[i].acc=i==R_CS_INDEX ? 0x9b : 0x93;}
    e->x86.R_EIP=0x100;e->x86.R_SP=0xfffe;e->x86.R_EFLG=0x202;e->max_instr=100000;
    flushes=execs=resets=0;fail_exec=(unsigned)failure;
    x86emu_set_memio_handler(e,memio);x86emu_set_intr_handler(e,interrupt);
    lists=0;
    x86emu_run(e,X86EMU_RUN_MAX_INSTR);assert(flushes==1 && execs==(unsigned)shell && resets==1 && lists==(unsigned)shell);x86emu_done(e);
}
int main(int argc,char **argv)
{
    assert(argc==3);
    struct dosbox_profile p;dosbox_profile_default(&p,"C:\\GAMES\\TEST.EXE -x");
    p.dosmode.enabled=p.dosmode.custom=1;
    strcpy(p.dosmode.config,"DEVICE=C:\\DRIVER.SYS\nFILES=45\nBUFFERS=31\nDOS=HIGH,UMB");
    strcpy(p.dosmode.autoexec,"SET SOUND=C:\\SOUND\nC:\\TSR.EXE");
    strcpy(p.directory,"C:\\GAMES");assert(!dosbox_profile_save(&p));
    write_text(DOSBOX_REAL_ROOT "/CONFIG.SYS","FILES=27\r\nDEVICE=C:\\GLOBAL.SYS\r\n");
    write_text(DOSBOX_REAL_ROOT "/AUTOEXEC.BAT","REM keep original\r\n");
    assert(!dosbox_real_prepare("C:\\GAMES\\TEST.EXE -x"));
    char *cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS"),*bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(cfg,"DEVICE=C:\\DRIVER.SYS\r\nFILES=45\r\nBUFFERS=31\r\nDOS=HIGH,UMB"));
    assert(strstr(cfg,"SHELL=C:\\SYSTEM\\DOS\\REALDOS.COM"));
    assert(strstr(bat,"SET SOUND=C:\\SOUND\r\nC:\\TSR.EXE"));
    assert(strstr(bat,"C:\r\nCD C:\\GAMES\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\nCALL C:\\GAMES\\TEST.EXE -x\r\n:CIUKI_RETURN\r\nC:\\SYSTEM\\DOS\\WIN.COM"));
    free(cfg);free(bat);
    FILE *f=fopen(DOSBOX_REAL_SELECT,"rb");assert(f);unsigned char record[513];assert(fread(record,1,513,f)==512);assert(!fclose(f));
    assert(!memcmp(record,"CDOSB0011DOSBOOT",16));
    assert(!dosbox_real_prepare_profile("C:\\GAMES\\TEST~1.EXE -x",p.key));
    cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(cfg,"DRIVER.SYS") && strstr(bat,"CALL C:\\GAMES\\TEST~1.EXE -x"));free(cfg);free(bat);
    /* Explicit Start in beats both the stale saved folder and exe folder;
     * the original long-name profile still supplies custom startup. */
    assert(!dosbox_real_prepare_startup("C:\\TOOLS\\TEST~1.EXE -x",p.key,"C:\\GAMEDATA"));
    cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(cfg,"DRIVER.SYS") && strstr(bat,"C:\r\nCD C:\\GAMEDATA\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\nCALL C:\\TOOLS\\TEST~1.EXE -x"));
    assert(!strstr(bat,"CD C:\\GAMES") && !strstr(bat,"CD C:\\TOOLS"));free(cfg);free(bat);
    assert(!dosbox_real_prepare_startup("C:\\TOOLS\\TEST.EXE",p.key,"D:\\DATA"));
    bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");assert(strstr(bat,"D:\r\nCD D:\\DATA\r\n"));free(bat);
    assert(dosbox_real_prepare_startup("C:\\TOOLS\\TEST.EXE",p.key,"C:\\DATA\r\nERASE *.*")<0 && errno==EINVAL);
    p.directory[0]=0;assert(!dosbox_profile_save(&p));
    assert(!dosbox_real_prepare_profile("C:\\TOOLS\\TEST.EXE",p.key));
    bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");assert(strstr(bat,"C:\r\nCD C:\\TOOLS\\\r\n"));free(bat);
    assert(!dosbox_real_prepare_profile("C:\\TEST.EXE",p.key));
    bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");assert(strstr(bat,"C:\r\nCD C:\\\r\n"));free(bat);
    assert(!dosbox_real_prepare(""));cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(cfg,"FILES=27\r\nDEVICE=C:\\GLOBAL.SYS"));
    assert(strstr(bat,"CALL C:\\WINDOWS\\DOSSTART.BAT") && strstr(bat,"CALL C:\\DOSSTART.BAT"));
    assert(!strstr(bat,"TEST.EXE") && !strstr(bat,"C:\\SYSTEM\\DOS\\WIN.COM"));free(cfg);free(bat);
    cfg=read_text(DOSBOX_REAL_ROOT "/CONFIG.SYS");assert(!strcmp(cfg,"FILES=27\r\nDEVICE=C:\\GLOBAL.SYS\r\n"));free(cfg);
    bat=read_text(DOSBOX_REAL_ROOT "/AUTOEXEC.BAT");assert(!strcmp(bat,"REM keep original\r\n"));free(bat);
    assert(!dosbox_real_selection(0));
    assert(!unlink(DOSBOX_REAL_DIR "/WIN.COM"));assert(dosbox_real_prepare("")<0);
    cfg=read_text(DOSBOX_REAL_SELECT);assert(!memcmp(cfg,"CDOSB0010DOSBOOT",16));free(cfg);
    /* fx-gap61 DOS-9: the user's CiukiDOS drive (the DOS Box C:). */
    {
        assert(!dosbox_real_selection(0));
        FILE *w=fopen(DOSBOX_REAL_DIR "/WIN.COM","wb");assert(w && fputs("fixture",w)>=0 && !fclose(w));
        struct dosbox_real_drive drive={1,0x3e8,{0x33221100u,0x77665544u}};
        struct dosbox_profile g;dosbox_profile_default(&g,"C:\\GAMES\\KEEN\\KEEN1.EXE /x");
        strcpy(g.directory,"C:\\GAMES\\KEEN");assert(!dosbox_profile_save(&g));
        assert(!dosbox_real_prepare_request("C:\\GAMES\\KEEN\\KEEN1.EXE /x",g.key,NULL,1,&drive));
        cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
        const char *device=strstr(cfg,"DEVICE=C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 0011223344556677\r\n");
        assert(device && device<strstr(cfg,"FILES=27") && device<strstr(cfg,"SHELL="));
        assert(strstr(bat,"SET CIUKIDRV=%1\r\n"));
        assert(strstr(bat,"PATH C:\\SYSTEM\\DOS;%PATH%\r\nIF \"%CIUKIDRV%\"==\"\" GOTO CIUKI_NODRIVE\r\n%CIUKIDRV%\r\n"
                          "CD %CIUKIDRV%\\GAMES\\KEEN\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\n"
                          "CALL %CIUKIDRV%\\GAMES\\KEEN\\KEEN1.EXE /x\r\nGOTO CIUKI_RETURN\r\n:CIUKI_NODRIVE\r\nECHO "));
        assert(strstr(bat,"\r\nPAUSE >NUL\r\n:CIUKI_RETURN\r\nC:\\SYSTEM\\DOS\\WIN.COM\r\n"));
        assert(strstr(bat,"SET CIUKIDRV=%1\r\n")<strstr(bat,"IF \"%CIUKIDRV%\""));
        free(cfg);free(bat);
        FILE *f=fopen(DOSBOX_REAL_SELECT,"rb");assert(f);unsigned char armed[512];assert(fread(armed,1,512,f)==512);assert(!fclose(f));
        assert(!memcmp(armed,"CDOSB0011DOSBOOT",16));
        /* The window's D: is this computer's C:; E: has no fixed letter. */
        assert(!dosbox_real_prepare_request("D:\\TOOLS\\EDIT.EXE",NULL,"D:\\WORK",1,&drive));
        bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
        assert(strstr(bat,"C:\r\nCD C:\\WORK\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\nCALL C:\\TOOLS\\EDIT.EXE\r\n"));free(bat);
        assert(!dosbox_real_selection(0));
        assert(dosbox_real_prepare_request("E:\\SETUP.EXE",NULL,NULL,1,&drive)<0 && errno==EXDEV);
        cfg=read_text(DOSBOX_REAL_SELECT);assert(!memcmp(cfg,"CDOSB0010DOSBOOT",16));free(cfg);
        assert(dosbox_real_prepare_request("C:\\GAMES\\KEEN\\KEEN1.EXE /x",g.key,NULL,1,NULL)<0 && errno==ENXIO);
        cfg=read_text(DOSBOX_REAL_SELECT);assert(!memcmp(cfg,"CDOSB0010DOSBOOT",16));free(cfg);
        /* A program on this computer's C: keeps its physical paths; the
         * session still has the CiukiDOS drive. */
        assert(!dosbox_real_prepare_request("C:\\TOOLS\\TEST.EXE",NULL,"C:\\TOOLS",0,&drive));
        cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
        assert(strstr(cfg,"CIUKIDSK.SYS 3E8 0011223344556677") && strstr(bat,"SET CIUKIDRV=%1"));
        assert(strstr(bat,"C:\r\nCD C:\\TOOLS\r\nIF ERRORLEVEL 1 GOTO CIUKI_RETURN\r\nCALL C:\\TOOLS\\TEST.EXE\r\n:CIUKI_RETURN") && !strstr(bat,"CIUKI_NODRIVE"));
        free(cfg);free(bat);
        /* Restart in CiukiDOS mode: the prompt opens on the CiukiDOS drive. */
        assert(!dosbox_real_prepare_request("",NULL,NULL,0,&drive));
        bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
        const char *prompt=strstr(bat,"IF \"%CIUKIDRV%\"==\"\" GOTO CIUKI_PROMPT\r\nECHO %CIUKIDRV% is your CiukiDOS drive");
        assert(prompt && strstr(prompt,"\r\nECHO Type EXIT to return to CiukiOS.\r\n%CIUKIDRV%\r\n:CIUKI_PROMPT\r\n"));
        assert(strstr(bat,"CALL C:\\WINDOWS\\DOSSTART.BAT")<prompt && !strstr(bat,"WIN.COM"));free(bat);
        /* Without the drive (no space): the session is the one before. */
        assert(!dosbox_real_prepare_request("",NULL,NULL,0,NULL));
        cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
        assert(!strstr(cfg,"CIUKIDSK") && !strstr(bat,"CIUKIDRV"));free(cfg);free(bat);
        /* ECHO text in code page 437, batch-safe. */
        char echo[128]={0};struct dosbox_real_text t={echo,0,sizeof(echo)};
        assert(!dr_echo(&t,"\xc3\xa8 l'unit\xc3\xa0 %s al 100% <ok> \xe2\x82\xac"));
        assert(!strcmp(echo,"ECHO \x8a l'unit\x85 %CIUKIDRV% al 100%% ?ok? ?\r\n"));
        assert(!dosbox_real_selection(0));
        puts("PASS fx-gap61 CiukiDOS drive: CIUKIDSK.SYS line first, %1 drive, DOS-window C:/D: mapped, E: and a missing drive refused before arming, prompt on the drive, CP437 ECHO");
    }
    execute(argv[1],1,0);execute(argv[1],1,1);execute(argv[2],0,0);
    /* fx-gap61 DOS-9: CIUKIDSK.SYS as D: gives AUTOEXEC.BAT its %1. */
    dos_drive_number=3;execute(argv[1],1,0);dos_drive_number=-1;
    /* fx-l10n: an Italian UI language boots country 039 and the Italian FreeCOM. */
    assert(!dosbox_real_selection(0));
    FILE *w=fopen(DOSBOX_REAL_DIR "/WIN.COM","wb");assert(w && fputs("fixture",w)>=0 && !fclose(w));
    assert(!ciuki_intl_set_language("it"));
    assert(!dosbox_real_prepare(""));cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(cfg,"\r\nCOUNTRY=039\r\nSHELL=C:\\SYSTEM\\DOS\\REALDOS.COM /IT\r\n"));
    assert(strstr(bat,"SET COMSPEC=C:\\SYSTEM\\DOS\\IT\\COMMAND.COM\r\n"));free(cfg);free(bat);
    assert(!ciuki_intl_set_language("en"));assert(!dosbox_real_selection(0));
    italian_shell=1;execute(argv[1],1,0);dos_drive_number=3;execute(argv[1],1,0);dos_drive_number=-1;italian_shell=0;
    /* fx-layout L5: a native session. COMSPEC, SHELL and PATH stay on the
     * physical DOS anchor C:\\SYSTEM\\DOS; DOSSTART.BAT is looked up in the
     * Windows directory's physical backing folder, 8.3 components only. */
    assert(!dosbox_real_selection(0));
    assert(!setenv("USERPROFILE","/CiukiOS/Users/Alice",1));
    assert(!mkdir(DOSBOX_REAL_ROOT "/System",0700));
    assert(!mkdir(DOSBOX_REAL_ROOT "/System/Update",0700));
    const char *marker=DOSBOX_REAL_ROOT "/System/Update/NATIVE.LAY";
    write_text(marker,"CIUKI-NATIVE-LAYOUT 1\nview\t/PROGRA~1\t/Programs\nview\t/DOCUME~1\t/CiukiOS/Shared/Documents\n"
                      "view\t/Windows/Profiles/U00000~7\t/CiukiOS/Users/Alice\nend\n");
    assert(!dosbox_real_prepare(""));cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(cfg,"\r\nSHELL=C:\\SYSTEM\\DOS\\REALDOS.COM\r\n"));
    assert(strstr(bat,"@ECHO OFF\r\nSET COMSPEC=C:\\SYSTEM\\DOS\\COMMAND.COM\r\nPATH C:\\SYSTEM\\DOS;%PATH%\r\n"));
    assert(strstr(bat,"IF EXIST C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\\DOSSTART.BAT CALL C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\\DOSSTART.BAT\r\n"
                      "IF NOT EXIST C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\\DOSSTART.BAT IF EXIST C:\\DOSSTART.BAT CALL C:\\DOSSTART.BAT\r\n"));
    assert(strstr(bat,"SET TEMP=C:\\WINDOWS\\TEMP\r\nSET TMP=C:\\WINDOWS\\TEMP\r\n"));free(cfg);free(bat);
    cfg=read_text(DOSBOX_REAL_DIR "/CONFIG.SYS");
    assert(strstr(cfg,"CIUKIVIEW=C:\\WINDOWS|C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\r\n"));
    assert(strstr(cfg,"CIUKIVIEW=C:\\PROGRA~1|C:\\PROGRAMS\r\n"));
    assert(strstr(cfg,"CIUKIVIEW=C:\\DOCUME~1|C:\\CIUKIOS\\SHARED\\DOCS~7\r\n"));
    assert(strstr(cfg,"CIUKIVIEW=C:\\WINDOWS\\PROFILES\\U00000~7|C:\\CIUKIOS\\USERS\\ALICE\r\n"));
    assert(strstr(cfg,"CIUKIVIEW=C:\\WINDOWS\\TEMP|C:\\CIUKIOS\\USERS\\ALICE\\APPDATA\\LOCAL\\TEMP\r\n"));
    assert(strstr(cfg,"CIUKIVIEW=")<strstr(cfg,"DEVICE=C:\\GLOBAL.SYS"));free(cfg);
    assert(!unsetenv("USERPROFILE"));
    assert(dosbox_real_prepare("")<0 && errno==EACCES);
    assert(!setenv("USERPROFILE","/CiukiOS/Users/Alice",1));
    /* A malformed or incomplete marker never arms a partial native startup. */
    write_text(marker,"CIUKI-NATIVE-LAYOUT 1\nview\t/PROGRA~1\t/Programs\n");
    assert(dosbox_real_prepare("")<0 && errno==EINVAL);
    cfg=read_text(DOSBOX_REAL_SELECT);assert(!memcmp(cfg,"CDOSB0010DOSBOOT",16));free(cfg);
    assert(!unlink(marker));
    assert(!unsetenv("USERPROFILE"));assert(!dosbox_real_selection(0));
    assert(!dosbox_real_prepare(""));bat=read_text(DOSBOX_REAL_DIR "/AUTOEXEC.BAT");
    assert(strstr(bat,"IF EXIST C:\\WINDOWS\\DOSSTART.BAT CALL C:\\WINDOWS\\DOSSTART.BAT\r\n") && !strstr(bat,"CIUKIOS"));free(bat);
    assert(!dosbox_real_selection(0));
    puts("PASS fx-layout real DOS on a native session: physical DOS anchor kept, DOSSTART in the Windows backing folder, layout 0 unchanged");
    puts("PASS real DOS: custom DEVICE/config/autoexec, global DOSSTART, unchanged root files, one-shot, missing payload, EXIT/program end/WIN flush before BIOS reset; Italian COUNTRY=039 and IT shell");return 0;
}
