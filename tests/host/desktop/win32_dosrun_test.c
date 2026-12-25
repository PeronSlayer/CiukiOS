/* fx-dosfromwin: DOS_RUN's DOS Box arguments (apps/desktop/win32_launch.c
 * desk_dos_run_launch): a program, a batch file (a secondary COMMAND.COM /C,
 * Wine create_cmd_process), the interpreter (--shell), a .PIF target (its
 * program, parameters and Start in, and --pif), pipe mode, and refusals.
 * SPDX-License-Identifier: MIT */
#include "win32_adapter.h"
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
struct desktop { int unused; };
/* FAT metadata: every component exists; its alias is the 8.3 truncation in
 * upper case (a directory has no dot). */
int ciuki_file_info_get(const char *name,struct ciuki_file_info *out)
{
    memset(out,0,sizeof(*out));
    if(strstr(name,"missing")){errno=ENOENT;return -1;}
    out->mask=CIUKI_FILE_INFO_SHORT_NAME;
    const char *base=strrchr(name,'/');base=base ? base+1 : name;
    const char *dot=strrchr(base,'.');
    if(!dot || !*base)out->attributes=CIUKI_ATTR_DIRECTORY;
    size_t stem=dot ? (size_t)(dot-base) : strlen(base),n=0;
    for(size_t i=0;i<stem && n<8;i++)if(base[i]!=' ')out->short_name[n++]=(char)toupper((unsigned char)base[i]);
    if(dot)for(size_t i=0;i<4 && dot[i];i++)out->short_name[n++]=(char)toupper((unsigned char)dot[i]);
    out->short_name[n]=0;
    return 0;
}
int desk_w32_dos_media(void) { return 3; }
int desk_w32_launch(enum desk_w32_kind k,const struct desk_launch_record *r) { (void)k;(void)r;assert(0);return 0; }
int desk_w32_launch_origin(enum desk_w32_kind k,const struct desk_launch_record *r,unsigned o) { (void)k;(void)r;(void)o;assert(0);return 0; }
int desk_w32_launch_wait(enum desk_w32_kind k,const struct desk_launch_record *r) { (void)k;(void)r;assert(0);return 0; }
static char seen[16][300];static unsigned seen_count;static int launch_result=777;
int desk_task_launch_args(struct desktop *d,const char *name,const char *const *args,unsigned count)
{
    assert(d && !strcmp(name,"dosbox") && count<16);
    for(unsigned i=0;i<count;i++)snprintf(seen[i],sizeof(seen[i]),"%s",args[i]);
    seen_count=count;return launch_result;
}
static int has(const char *option,const char *value)
{
    for(unsigned i=0;i<seen_count;i++)if(!strcmp(seen[i],option))
        return !value || (i+1<seen_count && !strcmp(seen[i+1],value));
    return 0;
}
int main(int argc,char **argv)
{
    assert(argc==2);
    struct desktop d={0};
    /* A program: the shortcut path's aliases and drive mapping, its own profile. */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Games\\Doom2\\DOOM2.EXE","-warp 1","C:\\Games\\Doom2")==777);
    assert(has("--waited",0) && !has("--pipe",0) && !has("--shell",0) && !has("--pif",0));
    assert(has("--executable","D:\\GAMES\\DOOM2\\DOOM2.EXE") && has("--arguments","-warp 1") && has("--directory","D:\\GAMES\\DOOM2"));
    assert(has("--profile-key","C:\\GAMES\\DOOM2\\DOOM2.EXE"));
    /* Native names (a native spawn's argv[0]) and the program's folder when no directory is given. */
    assert(desk_dos_run_launch(&d,0,1,"/Tools/EDIT.COM","","")==777 && has("--pipe",0));
    assert(has("--executable","D:\\TOOLS\\EDIT.COM") && has("--directory","D:\\TOOLS"));
    /* A batch file: COMMAND.COM /C, the batch's own profile. */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Setup\\INSTALL.BAT","/Q","C:\\Setup")==777);
    assert(has("--shell",0) && has("--executable","C:\\COMMAND.COM") && has("--arguments","/C D:\\SETUP\\INSTALL.BAT /Q"));
    assert(has("--profile-key","C:\\SETUP\\INSTALL.BAT") && has("--directory","D:\\SETUP"));
    /* The interpreter: the caller's line verbatim (redirection is the shell's),
     * the MS-DOS Prompt profile, the caller's directory. */
    assert(desk_dos_run_launch(&d,DESK_DOS_RUN_SHELL,0,"C:\\WINDOWS\\COMMAND.COM","/c post.bat > log.txt","C:\\Setup")==777);
    assert(has("--shell",0) && has("--executable","C:\\COMMAND.COM") && has("--arguments","/c post.bat > log.txt"));
    assert(has("--profile-key","@PROMPT") && has("--directory","D:\\SETUP"));
    assert(desk_dos_run_launch(&d,DESK_DOS_RUN_SHELL,0,"C:\\WINDOWS\\COMMAND.COM","","")==777 && has("--directory","D:\\"));
    assert(desk_dos_run_launch(&d,DESK_DOS_RUN_SHELL,0,"C:\\WINDOWS\\COMMAND.COM","/c a\nb","")==-EINVAL);
    /* A program's arguments keep the shortcut rules (no redirection typed at the prompt). */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Games\\GAME.EXE","> nul","")==-EINVAL);
    assert(desk_dos_run_launch(&d,4,0,"C:\\Games\\GAME.EXE","","")==-EINVAL);
    assert(desk_dos_run_launch(&d,0,0,"C:\\missing\\GAME.EXE","","")==-ENOENT);
    /* A .PIF: the program it names beside it, its parameters when the caller
     * gave none, its Start in, and --pif with its native path. */
    char pif[512];snprintf(pif,sizeof(pif),"%s/GAME.PIF",argv[1]);
    uint8_t data[0x171+16];memset(data,0,sizeof(data));
    memcpy(data+0x24,"GAME.EXE",8);memcpy(data+0x65,"C:\\SAVES",8);memcpy(data+0xA5,"/fast  ",7);
    data[0x63]=0x10;
    FILE *f=fopen(pif,"wb");assert(f && fwrite(data,1,sizeof(data),f)==sizeof(data) && !fclose(f));
    char program[260],args[126],dir[260];
    assert(!desk_dos_pif_target(pif,"","",program,sizeof(program),args,sizeof(args),dir,sizeof(dir)));
    char expected[600];snprintf(expected,sizeof(expected),"%s/GAME.EXE",argv[1]);
    assert(!strcmp(program,expected) && !strcmp(args,"/fast") && !strcmp(dir,"/SAVES"));
    assert(!desk_dos_pif_target(pif,"/own","/Work",program,sizeof(program),args,sizeof(args),dir,sizeof(dir)));
    assert(!strcmp(args,"/own") && !strcmp(dir,"/Work"));
    memcpy(data+0x24,"D:\\INSTALL\\SETUP.EXE",20);
    f=fopen(pif,"wb");assert(f && fwrite(data,1,sizeof(data),f)==sizeof(data) && !fclose(f));
    assert(!desk_dos_pif_target(pif,"","",program,sizeof(program),args,sizeof(args),dir,sizeof(dir)));
    assert(!strcmp(program,"/mnt/d/INSTALL/SETUP.EXE"));
    assert(desk_dos_run_launch(&d,0,0,pif,"","")==777);
    assert(has("--pif",pif) && has("--executable","E:\\INSTALL\\SETUP.EXE") && has("--arguments","/fast") && has("--directory","D:\\SAVES"));
    /* The PIF's parameters end in "?": asked for when the caller gave none (KB Q84668), never for a pipe or a caller's own line. */
    memset(data+0xA5,0,64);memcpy(data+0xA5,"/fast ?",7);
    f=fopen(pif,"wb");assert(f && fwrite(data,1,sizeof(data),f)==sizeof(data) && !fclose(f));
    assert(desk_dos_run_launch(&d,0,0,pif,"","")==777 && has("--arguments","/fast ?") && has("--ask-parameters",0));
    assert(desk_dos_run_launch(&d,0,0,pif,"/own","")==777 && has("--arguments","/own") && !has("--ask-parameters",0));
    assert(desk_dos_run_launch(&d,0,1,pif,"","")==777 && has("--pipe",0) && !has("--ask-parameters",0));
    memcpy(data+0xA5,"/fast",5);data[0xA5+5]=0;
    f=fopen(pif,"wb");assert(f && fwrite(data,1,sizeof(data),f)==sizeof(data) && !fclose(f));
    assert(desk_dos_run_launch(&d,0,0,pif,"","")==777 && !has("--ask-parameters",0));
    memset(data+0x24,0,63);f=fopen(pif,"wb");assert(f && fwrite(data,1,sizeof(data),f)==sizeof(data) && !fclose(f));
    assert(desk_dos_pif_target(pif,"","",program,sizeof(program),args,sizeof(args),dir,sizeof(dir))==-ENOEXEC);
    f=fopen(pif,"wb");assert(f && fwrite(data,1,100,f)==100 && !fclose(f));           /* shorter than the basic section */
    assert(desk_dos_pif_target(pif,"","",program,sizeof(program),args,sizeof(args),dir,sizeof(dir))==-ENOEXEC);
    remove(pif);
    /* fx-openwith round 3: the files a Win32 caller names are given as the DOS VM sees them (host C: is D:, the removable
     * volume E:, FAT aliases); other words and unreachable paths stay as written. */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","C:\\Docs\\LETTER~1.TXT /p d:/x/y.txt other C:\\missing\\f.txt /c:C:\\Docs\\a.txt","")==777);
    assert(has("--arguments","D:\\DOCS\\LETTER~1.TXT /p E:\\X\\Y.TXT other C:\\missing\\f.txt /c:D:\\DOCS\\A.TXT"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","C:\\Documenti\\Cartella lunga\\Lettera.txt","")==777);   /* a blank splits the word: no guess */
    assert(has("--arguments","D:\\DOCUMENT\\CARTELLA lunga\\Lettera.txt"));
    /* Round 4: a switch glued to a path, quoted paths with blanks, and quoted switches. */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","/f:C:\\Docs\\a.txt -o=d:/x/y.txt","")==777 && has("--arguments","/f:D:\\DOCS\\A.TXT -o=E:\\X\\Y.TXT"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","\"C:\\Documenti\\Cartella lunga\\Lettera.txt\" /p","")==777 && has("--arguments","D:\\DOCUMENT\\CARTELLA\\LETTERA.TXT /p"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","/f:\"C:\\Documenti\\Cartella lunga\\Lettera.txt\" x","")==777 && has("--arguments","/f:D:\\DOCUMENT\\CARTELLA\\LETTERA.TXT x"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","\"/f:C:\\a b\\c.txt\"","")==777 && has("--arguments","/f:D:\\AB\\C.TXT"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","\"C:\\missing\\a b.txt\" /q","")==777 && has("--arguments","\"C:\\missing\\a b.txt\" /q"));      /* unmappable: as written, quotes kept */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","\"C:\\Docs\\a b.txt","")==777 && has("--arguments","\"C:\\Docs\\a b.txt"));          /* unterminated quote */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","/s \"x y\" /f:Z","")==777 && has("--arguments","/s \"x y\" /f:Z"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","C:\\Docs","")==777 && has("--arguments","D:\\DOCS"));
    assert(desk_dos_run_launch(&d,0,0,"C:\\Tools\\EDIT.COM","-warp 1","")==777 && has("--arguments","-warp 1") && !has("--ask-parameters",0));
    /* The batch file's /C line carries the mapped words, the interpreter's line is the caller's own. */
    assert(desk_dos_run_launch(&d,0,0,"C:\\Setup\\INSTALL.BAT","C:\\Docs\\a.txt","C:\\Setup")==777 && has("--arguments","/C D:\\SETUP\\INSTALL.BAT D:\\DOCS\\A.TXT"));
    assert(desk_dos_run_launch(&d,DESK_DOS_RUN_SHELL,0,"C:\\WINDOWS\\COMMAND.COM","/c type C:\\Docs\\a.txt","")==777 && has("--arguments","/c type C:\\Docs\\a.txt"));
    /* Window state for wShowWindow. */
    assert(desk_dos_run_show(1)==1 && desk_dos_run_show(3)==3 && desk_dos_run_show(0)==7 && desk_dos_run_show(7)==7 &&
           desk_dos_run_show(2)==7 && desk_dos_run_show(6)==7 && desk_dos_run_show(5)==1);
    puts("PASS fx-dosfromwin DOS_RUN launch: program aliases, batch through COMMAND.COM /C, interpreter line and @PROMPT, PIF program/parameters/Start in, pipe mode, refusals, show states");
    return 0;
}
