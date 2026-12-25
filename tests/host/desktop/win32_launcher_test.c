#include "dos_alias_fixture.h"
/* Isolated cwd and the actual native/PE/DOS spawn arguments. */
#include "win32_adapter.h"
#include <ciuki/spawn.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../../../apps/dosbox/program.h"
int desk_w32_launcher_main(int,char **);
static char path[260],words[34][1600],cwd[512];
static unsigned maps,launched,sent,waits;
static int wait_status,reply_result;
static unsigned show;
pid_t fixture_waitpid(pid_t pid,int *status,int options)
{assert(pid==123 && !options);waits++;*status=wait_status;return pid;}
ciuki_pid_t ciuki_spawn(const char *p,char *const argv[],char *const env[],const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags)
{
    assert(!flags && env && !strcmp(env[0],"LC_ALL=C"));
    assert(env[3] && !strncmp(env[3],"CIUKI_SHELL_SHOW=",17) && !env[3][18]);
    show=(unsigned)(env[3][17]-'0');
    launched++;snprintf(path,sizeof(path),"%s",p);assert(getcwd(cwd,sizeof(cwd)));
    maps=count;if(count)assert(count==1 && fds[0].source==3 && fds[0].target==3);
    memset(words,0,sizeof(words));
    for(unsigned i=0;argv[i];i++){assert(i<34);snprintf(words[i],sizeof(words[i]),"%s",argv[i]);}
    return 123;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{assert(fd==4 && !flags && m->length==8);sent++;reply_result=(int32_t)desk_get32(m->data);return 0;}
int fixture_close(int fd){assert(fd==3 || fd==4);return 0;}
int desk_w32_launch_origin(enum desk_w32_kind k,const struct desk_launch_record *r,unsigned origin)
{(void)origin;return desk_w32_launch(k,r);}

int desk_w32_launch_wait(enum desk_w32_kind k,const struct desk_launch_record *r)
{return desk_w32_launch(k,r);}
int desk_w32_launch(enum desk_w32_kind kind,const struct desk_launch_record *record)
{(void)kind;(void)record;assert(0);return 0;}
int main(int argc,char **argv)
{
    assert(argc==2);char *args[]={"shell-launch","0","C:\\Program Files\\fixture.exe","/remove \"keep spaces\"",argv[1],NULL};
    assert(!desk_w32_launcher_main(5,args));
    assert(!strcmp(path,"/Program Files/fixture.exe") && !maps && launched==1);
    assert(!strcmp(words[0],"C:\\Program Files\\fixture.exe"));   /* fx-autorun: the Windows image name */
    assert(!strcmp(words[1],"\"C:\\Program Files\\fixture.exe\" /remove \"keep spaces\""));assert(!strcmp(cwd,argv[1]));
    assert(show==1);
    char text[]="one \"two words\" empty\\\"quote \"\"";char *native[6]={0};
    assert(desk_w32_arguments(text,native,6)==4);
    assert(!strcmp(native[0],"one") && !strcmp(native[1],"two words") && !strcmp(native[2],"empty\"quote") && !native[3][0]);
    args[1]="2";args[2]="C:\\GAMES\\TEST.COM";args[3]="-fast";
    assert(desk_w32_launcher_main(5,args)==1 && reply_result==-EOPNOTSUPP && launched==1);
    struct desk_launch_record dos={.label="DOS",.show=1};strcpy(dos.target,"/mnt/d/SETUP.EXE");
    char command[260];assert(!desk_w32_dos_command(&dos,command,sizeof(command)) && !strcmp(command,"E:\\SETUP.EXE"));
    strcpy(dos.target,"/mnt/d/INSTALL.BAT");strcpy(dos.arguments,"/fast");
    assert(!desk_w32_dos_command(&dos,command,sizeof(command)) && !strcmp(command,"E:\\INSTALL.BAT /fast"));
    /* fx-dosfull: Files names a DOS program's Screen usage by the profile key
     * of the command this launch types for the same path. */
    static const char *const targets[]={"/mnt/d/SETUP.EXE","/mnt/d/INSTALL.BAT","/GAMES/doom/doom.exe","/TOOLS/x.com","C:\\OLD\\Game.Exe","/GAMES/LongFolder/GAME.EXE","/Program Files/long application.exe"};
    for (unsigned i=0;i<sizeof(targets)/sizeof(*targets);i++) {
        struct desk_launch_record r={.label="DOS",.show=1};strcpy(r.target,targets[i]);strcpy(r.arguments,"-a b");
        char typed[260],a[97],b[97],native[260];
        struct desk_dos_startup plan;assert(!desk_w32_dos_prepare(&r,&plan));
        strcpy(a,plan.profile);
        assert(!desk_w32_native_path(targets[i],native,sizeof(native)) && !dosbox_native_key(native,b) && !strcmp(a,b));
        assert(!desk_w32_dos_command(&r,typed,sizeof(typed)));
    }
    struct desk_dos_startup startup;
    strcpy(dos.target,"D:\\Program Files\\long application.exe");
    strcpy(dos.directory,"C:\\Working Directory");strcpy(dos.arguments,"/keep \"two words\" empty\"\"");
    assert(!desk_w32_dos_prepare(&dos,&startup));
    assert(!strcmp(startup.executable,"E:\\PROGRA~7\\LONGAP~9.EXE") && !strcmp(startup.directory,"D:\\WORKIN~3") && !strcmp(startup.profile,"D:\\PROGRAM FILES\\LONG APPLICATION.EXE"));
    assert(!strcmp(startup.arguments,dos.arguments));
    assert(!startup.physical_executable[0] && !startup.physical_directory[0]);
    /* fx-openwith round 2: Files/the desktop name a document for a DOS program in the record's structured document
     * field (shell_link.h), never as text in the arguments; Windows 98 hands such a program the 8.3 path (KB Q142275),
     * here the FAT alias in the DOS Box's drive mapping (C: is D:, removable E:), at the offset the record gives. */
    dos.arguments[0]=0;desk_launch_clear_documents(&dos);
    assert(!desk_launch_add_document(&dos,"/mnt/d/Program Files/long application.exe"));
    strcat(dos.arguments," /s ");assert(!desk_launch_add_document(&dos,"/Program Files/Working Directory"));
    assert(desk_launch_valid(&dos) && dos.document_count==2 && dos.document_at[0]==0 && dos.document_at[1]==4);
    assert(!desk_w32_dos_prepare(&dos,&startup) && !strcmp(startup.arguments,"E:\\PROGRA~7\\LONGAP~9.EXE /s D:\\PROGRA~7\\WORKIN~3"));
    /* typed text is never a document: the old textual marker is plain text, and a '%' is refused as before */
    desk_launch_clear_documents(&dos);strcpy(dos.arguments,"%[/mnt/d/Program Files/long application.exe%]");
    assert(desk_launch_valid(&dos) && desk_w32_dos_prepare(&dos,&startup)==-EINVAL);
    /* a document that is not there, and a record whose document field is inconsistent */
    dos.arguments[0]=0;desk_launch_clear_documents(&dos);assert(!desk_launch_add_document(&dos,"/missing/x.zip"));
    assert(desk_w32_dos_prepare(&dos,&startup)==-ENOENT);
    desk_launch_clear_documents(&dos);strcpy(dos.documents,"x.zip");dos.document_count=1;
    assert(!desk_launch_valid(&dos) && desk_w32_dos_prepare(&dos,&startup)==-EINVAL);          /* not an absolute path */
    desk_launch_clear_documents(&dos);dos.arguments[0]=0;assert(!desk_launch_add_document(&dos,"/Program Files/a.zip"));
    dos.document_at[0]=1;assert(desk_w32_dos_prepare(&dos,&startup)==-EINVAL);                 /* offset past the arguments */
    desk_launch_clear_documents(&dos);
    /* the same record through the hand-off file Files writes */
    dos.arguments[0]=0;assert(!desk_launch_add_document(&dos,"/Program Files/Working Directory"));strcat(dos.arguments," /q");
    { uint8_t bytes[DESK_LINK_BYTES];
      /* fx-openwith round 3: only the hand-off pair carries the document list; the stored-shortcut encoder writes nothing for such a record
       * and the stored decoder refuses a file whose flags word has bit 18, so no .lnk on disk can hold one. */
      assert(desk_link_encode(&dos,bytes,sizeof(bytes))==0);
      unsigned n=desk_link_encode_handoff(&dos,bytes,sizeof(bytes));assert(n);
      assert(desk_link_get32(bytes+36)&(1u<<18));
      struct desk_launch_record back;
      assert(!desk_link_decode(bytes,n,&back));
      assert(desk_link_decode_handoff(bytes,n,&back) && !strcmp(back.arguments,dos.arguments) && back.document_count==1 && back.document_at[0]==0 &&
             !strcmp(desk_launch_document(&back,0),"/Program Files/Working Directory") && !back.document_at[1]);
      assert(!desk_w32_dos_prepare(&back,&startup) && !strcmp(startup.arguments,"D:\\PROGRA~7\\WORKIN~3 /q"));
      assert(desk_link_decode_handoff(bytes,n-1,&back)==0);                              /* truncated */
      /* a record without documents encodes identically through both writers, and the hand-off decoder reads a stored file */
      struct desk_launch_record plain=dos;desk_launch_clear_documents(&plain);plain.arguments[0]=0;
      uint8_t a[DESK_LINK_BYTES],b[DESK_LINK_BYTES];unsigned na=desk_link_encode(&plain,a,sizeof(a)),nb=desk_link_encode_handoff(&plain,b,sizeof(b));
      assert(na && na==nb && !memcmp(a,b,na) && !(desk_link_get32(a+36)&(1u<<18)) && desk_link_decode_handoff(a,na,&back) && desk_link_decode(a,na,&back));
      /* the bit with nothing behind it, or another undefined bit, is refused by both */
      memcpy(b,a,na);desk_link_put32(b+36,desk_link_get32(b+36)|(1u<<18));assert(!desk_link_decode(b,na,&back) && !desk_link_decode_handoff(b,na,&back));
      memcpy(b,a,na);desk_link_put32(b+36,desk_link_get32(b+36)|(1u<<19));assert(!desk_link_decode(b,na,&back) && !desk_link_decode_handoff(b,na,&back)); }
    desk_launch_clear_documents(&dos);
    strcpy(dos.arguments,"%1");assert(desk_w32_dos_prepare(&dos,&startup)==-EINVAL);
    strcpy(dos.arguments,"%PATH%");assert(desk_w32_dos_prepare(&dos,&startup)==-EINVAL);
    strcpy(dos.arguments,"a;b");assert(desk_w32_dos_prepare(&dos,&startup)==-EINVAL);
    memset(dos.arguments,'a',30);dos.arguments[30]=0;
    for(unsigned i=0;i<DESK_LAUNCH_DOCS;i++)assert(!desk_launch_add_document(&dos,"/mnt/d/Program Files/long application.exe"));
    assert(desk_w32_dos_prepare(&dos,&startup)==-E2BIG);                       /* the expanded tail is longer than 125 */
    desk_launch_clear_documents(&dos);
    memset(dos.arguments,'a',126);dos.arguments[126]=0;assert(desk_w32_dos_prepare(&dos,&startup)==-E2BIG);
    memset(dos.arguments,'a',125);dos.arguments[125]=0;assert(desk_w32_dos_prepare(&dos,&startup)==-E2BIG || !strcmp(startup.arguments,dos.arguments));
    strcpy(dos.arguments,"/keep \"two words\" empty\"\"");
    strcpy(dos.target,"C:\\Program Files\\long application.exe");
    assert(!desk_w32_dos_prepare(&dos,&startup));
    assert(!strcmp(startup.executable,"D:\\PROGRA~7\\LONGAP~9.EXE") && !strcmp(startup.directory,"D:\\WORKIN~3"));
    assert(!strcmp(startup.physical_executable,"C:\\PROGRA~7\\LONGAP~9.EXE") && !strcmp(startup.physical_directory,"C:\\WORKIN~3"));
    assert(!strcmp(startup.profile,"C:\\PROGRAM FILES\\LONG APPLICATION.EXE"));
    dos.directory[0]=0;assert(!desk_w32_dos_prepare(&dos,&startup));
    assert(!strcmp(startup.physical_directory,"C:\\PROGRA~7"));
    assert(!strcmp(startup.directory,"D:\\PROGRA~7"));
    /* fx-doslongpath: an empty Start in (the owner's imported DUKE3D.PIF) starts
     * the program in its own folder, as Windows 98 does; the owner's deep
     * Documents folder is a 65-character 8.3 directory and a 76-character program. */
    {
        struct desk_launch_record deep={.label="DOS",.show=1};
        strcpy(deep.target,"C:\\CiukiOS\\Users\\CiukiUser\\Documents\\RetroRobaCiuki\\RetroRoba Ciuki\\GAMES\\DUKE3D\\DUKE3D.EXE");
        struct desk_dos_startup plan;assert(!desk_w32_dos_prepare(&deep,&plan));
        assert(!strcmp(plan.directory,"D:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D"));
        assert(!strcmp(plan.executable,"D:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D\\DUKE3D.EXE"));
        assert(strlen(plan.directory)==65 && strlen(plan.executable)==76);
        assert(!strcmp(plan.physical_directory,"C:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES\\DUKE3D"));
    }
    /* fx-doslongpath round 2: the working folder fits the 67-byte CDS (66
     * characters, 8.3 names) as on Windows 95/98 (KB Q154059, "by design").
     * The owner's GAMES folder (58 characters in 8.3 form) with one more
     * folder of 7, 8 characters: 66 starts, 67 is refused and the launcher
     * learns why (desk_w32_dos_folder_length); then 128, 259 (MAX_PATH with
     * the NUL) and 260 (an MS-DOS path past MAX_PATH, legal through
     * aliases longer than their names): refused, with the length reported. */
    {
        static const char base[]="C:\\CiukiOS\\Users\\CiukiUser\\Documents\\RetroRobaCiuki\\RetroRoba Ciuki\\GAMES";
        static const char base83[]="C:\\CIUKIOS\\USERS\\CIUKIU~1\\DOCUME~1\\RETROR~1\\RETROR~1\\GAMES";
        assert(strlen(base83)==58);
        /* 259 and 260: "a b" folders (alias AB~1, one character longer), so
         * the long path stays within MAX_PATH (241 and 258 characters). */
        static char tail259[260],tail260[260];
        for(unsigned k=0;k<4;k++)strcat(tail259,"\\ABCDEFGH");
        for(unsigned k=0;k<33;k++)strcat(tail259,"\\a b");
        for(unsigned k=0;k<13;k++)strcat(tail260,"\\ABCDEFGH");
        for(unsigned k=0;k<17;k++)strcat(tail260,"\\a b");
        assert(strlen(base)+strlen(tail259)==241 && strlen(base)+strlen(tail260)==258);
        const struct { const char *tail; unsigned length; } cases[]={
            {"\\DUKE3D",65},{"\\DUKE3D1",66},{"\\DUKE3D12",67},
            {"\\ABCDEFGH\\ABCDEFGH\\ABCDEFGH\\ABCDEFGH\\ABCDEFGH\\ABCDEFGH\\ABCDEFGH\\ABCDEF",128},
            {tail259,259},{tail260,260},
        };
        for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
            struct desk_launch_record deep={.label="DOS",.show=1};
            strcpy(deep.target,"C:\\GAMES\\DUKE3D\\DUKE3D.EXE");
            snprintf(deep.directory,sizeof(deep.directory),"%s%s",base,cases[i].tail);
            char folder[300],expect[300];snprintf(expect,sizeof(expect),"%s",base83);
            for(const char *t=cases[i].tail;*t;) {   /* the expected aliases */
                const char *end=strchr(t+1,'\\');size_t n=end ? (size_t)(end-t) : strlen(t);
                strcat(expect,n==4 && !memcmp(t,"\\a b",4) ? "\\AB~1" : "");
                if(!(n==4 && !memcmp(t,"\\a b",4)))strncat(expect,t,n);
                t+=n;
            }
            assert(strlen(expect)==cases[i].length);
            assert(desk_w32_dos_folder_length(&deep,folder,sizeof(folder))==(int)cases[i].length && !strcmp(folder,expect));
            struct desk_dos_startup plan;int e=desk_w32_dos_prepare(&deep,&plan);
            if(cases[i].length<=DESK_DOS_FOLDER_MAX) {
                assert(!e && strlen(plan.directory)==cases[i].length && plan.directory[0]=='D' && !strcmp(plan.directory+1,expect+1));
            } else assert(e==-ENAMETOOLONG);
        }
        /* The over-long folder does not damage a later, valid launch. */
        struct desk_launch_record ok={.label="DOS",.show=1};
        strcpy(ok.target,"C:\\CiukiOS\\Users\\CiukiUser\\Documents\\RetroRobaCiuki\\RetroRoba Ciuki\\GAMES\\DUKE3D\\DUKE3D.EXE");
        struct desk_dos_startup plan;assert(!desk_w32_dos_prepare(&ok,&plan) && strlen(plan.directory)==65);
        printf("fx-doslongpath round 2 launcher folders 65/66 start, 67/128/259/260 refused with their MS-DOS path length PASS\n");
    }
    strcpy(dos.directory,"E:\\missing");assert(desk_w32_dos_prepare(&dos,&startup)==-ENOENT);
    strcpy(dos.directory,"E:\\denied");assert(desk_w32_dos_prepare(&dos,&startup)==-EACCES);
    strcpy(dos.directory,"E:\\not-directory");assert(desk_w32_dos_prepare(&dos,&startup)==-ENOTDIR);
    args[4]="D:\\bad";assert(desk_w32_launcher_main(5,args)==1 && launched==1);
    assert(sent==3);
    char *wait_args[]={"shell-launch","0","C:\\Program Files\\fixture.exe","/remove",argv[1],"--wait",NULL};
    unsigned before=waits;assert(!desk_w32_launcher_main(6,wait_args) && reply_result==0 && waits==before+1);
    wait_status=3<<8;assert(desk_w32_launcher_main(6,wait_args)==1 && reply_result==-EIO && waits==before+2);
    char *show_args[]={"shell-launch","0","C:\\fixture.exe","",argv[1],"7",NULL};
    assert(!desk_w32_launcher_main(6,show_args) && show==7);
    show_args[5]="3";assert(!desk_w32_launcher_main(6,show_args) && show==3);
    /* f7: no directory: a PE starts in its own folder (Quake III reads demoq3 from its cwd). */
    char *folder_args[]={"shell-launch","0","C:\\tmp\\quake3.exe","+set r_mode 3","",NULL};
    assert(!chdir(argv[1]));
    assert(!desk_w32_launcher_main(5,folder_args) && !strcmp(path,"/tmp/quake3.exe") && !strcmp(cwd,"/tmp"));
    assert(!strcmp(words[1],"\"C:\\tmp\\quake3.exe\" +set r_mode 3"));
    char *root_args[]={"shell-launch","0","C:\\top.exe","","",NULL};
    assert(!desk_w32_launcher_main(5,root_args) && !strcmp(cwd,"/"));
    /* fx-autorun: a program on a disc (native /mnt/d) is started as D:\\..., so
     * the kernel's IS5 admission finds SETUP.INS next to it from any drive. */
    char *disc_args[]={"shell-launch","0","/mnt/d/SETUP.EXE","-s",argv[1],NULL};
    assert(!desk_w32_launcher_main(5,disc_args) && !strcmp(path,"/mnt/d/SETUP.EXE"));
    assert(!strcmp(words[0],"D:\\SETUP.EXE") && !strcmp(words[1],"\"D:\\SETUP.EXE\" -s") && !words[2][0]);
    unsigned saved=launched;show_args[5]="10";
    assert(desk_w32_launcher_main(6,show_args)==1 && reply_result==-EINVAL && launched==saved);
    puts("PASS production PE/DOS launcher and shared native argv parser: full quoted command line, native argv quoting, DOS window, cwd isolation, bad cwd refusal");return 0;
}
