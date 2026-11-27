/* SPDX-License-Identifier: MIT
 * Run actual host children through the production native-command controller;
 * exercise libreg against real scratch roots and G29 format via a fake lease. */
#ifdef TERM_NATIVE_FIXTURE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
int main(int argc,char **argv)
{
    assert(argc==2 && !strcmp(argv[1],"--fixture"));
    assert(!(fcntl(0,F_GETFL)&O_NONBLOCK));
    assert(write(1,"prompt>",7)==7);char line[4096];size_t length=0;char c;
    for(;;) {
        ssize_t n=read(0,&c,1);if(n<0 && errno==EINTR)continue;assert(n>=0);
        if(!n || c=='\n') {
            if(length || n) { assert(write(1,"echo:",5)==5);assert(write(1,line,length)==(ssize_t)length);assert(write(1,"\n",1)==1);length=0; }
            if(!n)break;
        } else { assert(length<sizeof(line));line[length++]=c; }
    }
    assert(write(1,"EOF\n",4)==4);return 0;
}
#else
#include "../../../apps/terminal/terminal.h"
#include "fake_vfs.h"
#include "acc_test.h"
#include <ciuki/spawn.h>
#include "../../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include <ciuki/devices.h>
#include <assert.h>
#include <strings.h>
#include <signal.h>
static struct terminal app;
static struct du_ui ui;
static uint32_t pixels[TERM_WIDTH*TERM_HEIGHT],resized[800*600];
static char output[2*TERM_CAPTURE];static size_t used;
static unsigned pumps,interrupt_at,queries,writes;static int format_error;
static int controller,input_writer=-1,inject_writes,stall_writes,spawn_error,write_failure;
static unsigned closed_pipes;
static unsigned short_writes,would_blocks,write_interrupts,write_calls;
ssize_t __real_write(int,const void *,size_t);
ssize_t __wrap_write(int fd,const void *data,size_t bytes)
{
    if(getpid()==controller && fd==input_writer && write_failure) { errno=write_failure;return -1; }
    if(getpid()==controller && fd==input_writer && inject_writes) {
        write_calls++;
        if(write_calls==1) { write_interrupts++;errno=EINTR;return -1; }
        if(stall_writes || write_calls==2) { would_blocks++;errno=EAGAIN;return -1; }
        if(bytes>7) { bytes=7;short_writes++; }
    }
    ssize_t result=__real_write(fd,data,bytes);
    if(getpid()==controller && fd==input_writer && result<0 && errno==EPIPE)closed_pipes++;
    return result;
}
int ciuki_devices(struct ciuki_devices_info *p) { (void)p;errno=ENOSYS;return -1; }
static const char *fixture_self;
static char pe_command[4096];static unsigned pe_spawns,native_bridge_env;
ciuki_pid_t ciuki_spawn(const char *path,char *const args[],char *const env[],const struct ciuki_spawn_fd *maps,uint32_t count,uint32_t flags)
{
    assert(flags==CIUKI_SPAWN_NEW_GROUP && count==3);
    if(spawn_error) { errno=spawn_error;return -1; }
    unsigned bridge=0;for(unsigned i=0;env[i];i++)if(!strncmp(env[i],"CIUKI_STD_HANDLES=",18)) { bridge++;assert(!strcmp(env[i],"CIUKI_STD_HANDLES=7")); }
    static char fixture_flag[]="--fixture";static char *fixture_args[3];
    if(strlen(path)>4 && !strcasecmp(path+strlen(path)-4,".exe")) {
        /* The PE spawn convention: one complete Windows command line, and the
         * standard descriptors announced to the personality. */
        assert(args[0] && !strcmp(args[0],path) && args[1] && !args[2] && bridge==1);
        snprintf(pe_command,sizeof(pe_command),"%s",args[1]);pe_spawns++;
        struct sigaction pipe_action;assert(!sigaction(SIGPIPE,NULL,&pipe_action) && pipe_action.sa_handler==SIG_IGN);   /* inherited: WriteFile reports ERROR_NO_DATA */
        path=fixture_self;fixture_args[0]=(char *)fixture_self;fixture_args[1]=fixture_flag;fixture_args[2]=NULL;args=fixture_args;
    } else native_bridge_env+=bridge;
    for(unsigned i=0;i<count;i++)assert(maps[i].target==(int)i);
    struct stat info,other;assert(!fstat(maps[0].source,&info));input_writer=-1;
    for(int fd=3;fd<256;fd++)if(fd!=maps[0].source && !fstat(fd,&other) &&
        info.st_dev==other.st_dev && info.st_ino==other.st_ino)input_writer=fd;
    assert(input_writer>=0 && (fcntl(input_writer,F_GETFL)&O_NONBLOCK));
    int pid=fork();
    if(!pid) {
        for(unsigned i=0;i<count;i++)assert(dup2(maps[i].source,maps[i].target)>=0);
        for(int fd=3;fd<256;fd++)close(fd);
        execve(path,args,env);_exit(127);
    }
    return pid;
}
int ciuki_proc_terminate(ciuki_pid_t pid,int signo,int auth)
{ assert(auth==-1);return kill(pid,signo); }
enum { NO_KEYS, LINE_EOF, PARTIAL_EOF, EMPTY_EOF, CANCEL, CLOSE, QUEUE, CLOSED_READER };
static unsigned action,step,idle_pumps;
static uint64_t idle_deadline;
static uint64_t ticks(void)
{ struct timespec now;assert(!clock_gettime(CLOCK_MONOTONIC,&now));return (uint64_t)now.tv_sec*1000000000+now.tv_nsec; }
static void eof_key(void) { at_chord(&ui,DU_KEY_LCTRL,0x2c);at_tap(&ui,DU_KEY_ENTER); }
static void pump(void *arg)
{
    (void)arg;pumps++;assert(pumps<100000);
    if(interrupt_at && pumps>=interrupt_at)at_chord(&ui,DU_KEY_LCTRL,0x2e);
    du_render(&ui);
    if(action==QUEUE) {
        if(!step) {
            char line[DU_TEXT_MAX-1];memset(line,'k',sizeof(line)-1);line[sizeof(line)-1]=0;
            du_clipboard_set(line);
            for(unsigned i=0;i<4;i++) { at_chord(&ui,DU_KEY_LCTRL,0x2f);at_tap(&ui,DU_KEY_ENTER); }
            assert(app.child_length==4*sizeof(line));
            du_clipboard_set("blocked");at_chord(&ui,DU_KEY_LCTRL,0x2f);
            size_t before=app.child_length;at_tap(&ui,DU_KEY_ENTER);
            assert(app.child_length==before && !strcmp(app.input,"blocked"));step++;
        } else if(step==1 && app.child_length+8<=sizeof(app.child_input)) {
            at_tap(&ui,DU_KEY_ENTER);assert(!app.input[0]);step++;
        } else if(step==2) { eof_key();step++; }
        if(pumps>5)stall_writes=0;
        return;
    }
    if(action==CLOSED_READER) {
        if(!step && strstr(output,"ready")) { du_clipboard_set("discarded");at_chord(&ui,DU_KEY_LCTRL,0x2f);at_tap(&ui,DU_KEY_ENTER);step++; }
        return;
    }
    if(action==NO_KEYS || !strstr(app.capture ? app.capture : output,"prompt>"))return;
    assert(app.busy && app.foreground==TERM_FOREGROUND_CHILD);
    if(!idle_deadline)idle_deadline=ticks()+80000000;
    if(ticks()<idle_deadline) { idle_pumps++;return; }
    if(action==CANCEL) { at_chord(&ui,DU_KEY_LCTRL,0x2e);return; }
    if(action==CLOSE) { app.quit=1;return; }
    if(!step) {
        if(action==LINE_EOF) {
            at_tap(&ui,0x1e);at_tap(&ui,0x30);at_tap(&ui,DU_KEY_BACKSPACE);at_tap(&ui,0x2e);
            assert(!strcmp(app.input,"ac"));
            du_window_focus(&ui,0);du_resize(&ui,resized,800,600);du_render(&ui);
            du_window_focus(&ui,1);du_resize(&ui,pixels,TERM_WIDTH,TERM_HEIGHT);
            assert(!strcmp(app.input,"ac") && app.cursor==2);at_tap(&ui,DU_KEY_ENTER);
        } else {
            if(action==PARTIAL_EOF)at_tap(&ui,0x2d);
            eof_key();
        }
        step++;
    } else if(action==LINE_EOF && step==1 && strstr(app.capture ? app.capture : output,"echo:ac\n")) { eof_key();step++; }
}
static int exfat_writes;
static const char *usb_label="Stick";
static uint64_t usb_units=134217728u;
/* fx-usbstick round 4: E:, a 64 GiB USB stick offered FAT32 and exFAT.
 * Round 5: the 104-byte record, as the kernel answers it (sectors saturated,
 * total_sectors, the whole label in long_label); /V: goes in long_label. */
static int format_usb(void *ctx,int write,struct ciuki_media_format *f)
{
    (void)ctx;assert(f->drive==4 && f->size==sizeof(*f));
    if(!write) { queries++;f->generation=77;f->sectors=usb_units>UINT32_MAX ? UINT32_MAX : (uint32_t)usb_units;f->total_sectors=usb_units;
        f->filesystem=CIUKI_FORMAT_FS_EXFAT;f->supported_filesystems=usb_units>UINT32_MAX ? CIUKI_FORMAT_EXFAT : CIUKI_FORMAT_FAT32|CIUKI_FORMAT_EXFAT;
        strcpy(f->label,"OLD");strcpy(f->long_label,"OLD"); }
    else { exfat_writes++;assert(f->generation==77 && f->flags==(CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL) && !strcmp(f->long_label,usb_label));
        f->cluster_bytes=131072; }
    return 0;
}
static int format(void *ctx,int write,struct ciuki_media_format *f)
{
    (void)ctx;assert(f->drive==0);if(format_error)return format_error;
    if(!write) { queries++;f->generation=55;f->sectors=2880;f->total_sectors=2880;f->filesystem=12;f->supported_filesystems=1;
        strcpy(f->label,"DISK");strcpy(f->long_label,"DISK"); }
    else { writes++;assert(f->generation==55 && f->flags==(CIUKI_FORMAT_QUICK|CIUKI_FORMAT_LONG_LABEL) && !strcmp(f->long_label,"TEST"));
        strcpy(f->long_label,"TEST");f->cluster_bytes=512; }
    return 0;
}
static void clear(void)
{
    used=0;output[0]=0;app.capture=output;app.captured=0;app.capture_error=0;
    pumps=0;step=0;idle_pumps=0;idle_deadline=0;
}
static unsigned descriptors(void)
{ unsigned n=0;for(int fd=0;fd<256;fd++)n+=fcntl(fd,F_GETFD)>=0;return n; }
static int checked_run(int n,char **args)
{
    unsigned before=descriptors(),history=app.history_count;int busy=app.busy;
    int result=term_run_command(&app,n,args);used=app.captured;
    assert(descriptors()==before && app.history_count==history && app.busy==busy);
    assert(!app.foreground && !app.child_length && !app.capture_error);
    int status;assert(waitpid(-1,&status,WNOHANG)==-1 && errno==ECHILD);
    fake_assert_clean();return result;
}
static void run(void)
{
    app.host.pump=pump;
    static char input[200001];memset(input,'a',sizeof(input)-1);app.in_data=input;app.in_length=sizeof(input)-1;
    char *cat[]={"/bin/cat"};clear();assert(!checked_run(1,cat));assert(used==sizeof(input)-1 && pumps>1);
    assert(!memcmp(output,input,used));
    app.in_data=NULL;app.in_length=0;
    char *error[]={"/bin/sh","-c","echo stdout; echo stderr >&2; exit 7"};clear();
    assert(checked_run(3,error)==7 && strstr(output,"stdout") && strstr(output,"stderr"));
    char env[]="G27_NATIVE_TEST=visible";app.env[0]=env;app.env_count=1;
    char *echo[]={"/bin/sh","-c","printf '%s' \"$G27_NATIVE_TEST\""};clear();
    assert(!checked_run(3,echo) && !strcmp(output,"visible"));app.env_count=0;
    char *sleep[]={"/bin/sleep","30"};clear();interrupt_at=5;
    assert(checked_run(2,sleep)==-EINTR);app.interrupted=0;interrupt_at=0;
    assert(checked_run(0,cat)==-EINVAL);
}
static void interactive(const char *self)
{
    char *fixture[]={(char *)self,"--fixture"};
    strcpy(app.input,"saved draft");app.cursor=4;app.anchor=2;
    for(action=LINE_EOF;action<=CLOSE;action++) {
        clear();int expected=action==CANCEL || action==CLOSE ? -EINTR : 0;
        int result=checked_run(2,fixture);
        if(result!=expected)fprintf(stderr,"interactive action %u: status %d expected %d output [%s]\n",action,result,expected,output);
        assert(result==expected);
        assert(idle_pumps>=1 && idle_pumps<50);
        assert(!strcmp(app.input,"saved draft") && app.cursor==4 && app.anchor==2);
        if(action==LINE_EOF)assert(!strcmp(output,"prompt>echo:ac\nEOF\n"));
        if(action==PARTIAL_EOF)assert(!strcmp(output,"prompt>echo:x\nEOF\n"));
        if(action==EMPTY_EOF)assert(!strcmp(output,"prompt>EOF\n"));
        app.interrupted=app.quit=0;
    }
    action=NO_KEYS;char *early[]={"/bin/true"};clear();assert(!checked_run(1,early));
    action=CLOSED_READER;char *closed[]={"/bin/sh","-c","exec 0<&-; echo ready; sleep 0.05; exit 3"};
    clear();assert(checked_run(3,closed)==3 && step==1 && closed_pipes);
    action=QUEUE;inject_writes=stall_writes=1;write_calls=0;
    char *cat[]={"/bin/cat"};clear();assert(!checked_run(1,cat));
    assert(step==3 && short_writes && would_blocks && write_interrupts);
    assert(used==4*(DU_TEXT_MAX-1)+8 && !strcmp(output+used-8,"blocked\n"));
    for(size_t i=0;i<used-8;i++)assert(output[i]==((i+1)%(DU_TEXT_MAX-1) ? 'k' : '\n'));
    action=NO_KEYS;inject_writes=stall_writes=0;
    /* Empty redirected input and pipe stages must close stdin without keys. */
    assert(fake_file("/Documents/empty",0,0)>=0);
    char command[FM_PATH+80];snprintf(command,sizeof(command),"RUN %s --fixture < empty",self);
    clear();unsigned before=descriptors();assert(!term_execute(&app,command));
    assert(!strcmp(output,"prompt>EOF\n") && descriptors()==before && !app.in_finite);
    snprintf(command,sizeof(command),"ECHO pipe | RUN %s --fixture",self);
    clear();assert(!term_execute(&app,command));assert(!strcmp(output,"prompt>echo:pipe\nEOF\n"));
    assert(descriptors()==before && !app.in_finite);fake_assert_clean();
    /* A RUN launched through the actual shell event keeps its busy state,
     * adds only the shell command to history, and accepts child Enter/EOF. */
    action=LINE_EOF;snprintf(command,sizeof(command),"RUN %s --fixture",self);
    clear();strcpy(app.input,command);app.cursor=app.anchor=strlen(command);
    unsigned history=app.history_count;at_tap(&ui,DU_KEY_ENTER);
    assert(!app.busy && !app.foreground && !app.input[0] && app.history_count==history+1);
    assert(strstr(output,"prompt>echo:ac\nEOF\n") && descriptors()==before);
    /* Cancellation must not execute a later stage's file side effect. */
    action=CANCEL;snprintf(command,sizeof(command),"RUN %s --fixture | ECHO bad > after.txt",self);
    clear();assert(term_execute(&app,command)==-EINTR && fake_lookup("/Documents/after.txt")<0);
    app.interrupted=0;assert(descriptors()==before);
    action=LINE_EOF;write_failure=EIO;clear();assert(checked_run(2,fixture)==-EIO);write_failure=0;
    action=NO_KEYS;
    spawn_error=ENOENT;clear();assert(checked_run(2,fixture)==-ENOENT);spawn_error=0;
    app.capture=NULL;
    puts("terminal interactive: PASS keyboard lines, EOF, Ctrl+C, close, early exit/EPIPE, short writes/EAGAIN/EINTR, bounded queue, idle turns, resize/focus, finite stdin and descriptor/reap cleanup");
}

/* fx-bc-ax8: a Win32 console program inside a native command line. */
static int pe_image(const char *path,int pe)
{
    int index=fake_file(path,128,0);assert(index>=0);unsigned char *d=fake_nodes[index].data;
    memset(d,0,128);d[0]='M';d[1]='Z';
    if(pe) { d[60]=64;memcpy(d+64,"PE\0\0",4); }
    return index;
}
static void win32_bridge(void)
{
    char line[512];
    char *quoted[]={"tool","two words","q\"x","tr\\","","end\\\\\"x"};
    assert(!term_windows_command_line("/Documents/tool.exe",6,quoted,line,sizeof(line)));
    assert(!strcmp(line,"\"C:\\Documents\\tool.exe\" \"two words\" \"q\\\"x\" tr\\ \"\" \"end\\\\\\\\\\\"x\""));
    assert(!term_windows_command_line("/mnt/d/Games/run.exe",1,quoted,line,sizeof(line)) && !strcmp(line,"\"D:\\Games\\run.exe\""));
    assert(term_windows_command_line("/Documents/tool.exe",2,quoted,line,12)==-E2BIG);
    pe_image("/Documents/tool.exe",1);pe_image("/Documents/upper.EXE",1);pe_image("/Documents/old.exe",0);
    assert(fake_file("/Documents/plain.com",16,1)>=0);
    unsigned before=descriptors();action=NO_KEYS;
    char env[]="CIUKI_STD_HANDLES=1";app.env[0]=env;app.env_count=1;   /* never forwarded as typed */
    clear();assert(!term_execute(&app,"ECHO pipe | tool.exe \"two words\""));
    assert(pe_spawns==1 && !strcmp(pe_command,"\"C:\\Documents\\tool.exe\" \"two words\""));
    assert(!strcmp(output,"prompt>echo:pipe\nEOF\n") && descriptors()==before);
    clear();assert(!term_execute(&app,"ECHO first | upper > out.txt"));
    assert(pe_spawns==2 && !strcmp(pe_command,"\"C:\\Documents\\upper.EXE\"") && fake_lookup("/Documents/out.txt")>=0);
    clear();assert(!term_execute(&app,"RUN /Documents/tool.exe < out.txt"));
    assert(pe_spawns==3 && !strcmp(output,"prompt>echo:prompt>echo:first\necho:EOF\nEOF\n"));
    clear();assert(term_execute(&app,"old.exe")==-ENOEXEC && strstr(output,"CiukiDOS window") && pe_spawns==3);
    clear();assert(term_execute(&app,"plain.com")==-ENOEXEC && pe_spawns==3);
    clear();assert(term_execute(&app,"missing.exe")==-ENOSYS && pe_spawns==3);
    char *shell[]={"/bin/sh","-c","printf '[%s]' \"$CIUKI_STD_HANDLES\""};clear();
    assert(!checked_run(3,shell) && !strcmp(output,"[]") && !native_bridge_env);
    app.env_count=0;assert(descriptors()==before);fake_assert_clean();
    puts("terminal win32 bridge: PASS PE detection, CommandLineToArgvW quoting, CIUKI_STD_HANDLES, pipes and redirection, DOS refusal");
}
/* fx-bc-dospipe (AX-17): a DOS program in a native command line runs in the
 * desktop's DOS Box (DOS_PIPE). The fake desktop starts the fixture child
 * with the three descriptors as its 0, 1 and 2 and reports its end as the
 * program's INT 21h/4Dh word (AL exit code, AH termination type). */
static char dos_program[512],dos_arguments[256],dos_directory[512];
static unsigned dos_runs,dos_kills,dos_al,dos_ah;static int dos_child=-1,dos_token,dos_refuse;
static int fake_dos_run(void *ctx,const int fds[3],const char *program,const char *arguments,const char *directory)
{
    (void)ctx;if(dos_refuse)return dos_refuse;
    snprintf(dos_program,sizeof(dos_program),"%s",program);snprintf(dos_arguments,sizeof(dos_arguments),"%s",arguments);
    snprintf(dos_directory,sizeof(dos_directory),"%s",directory);dos_runs++;
    assert(fds[1]==fds[2] && !(fcntl(fds[0],F_GETFL)&O_NONBLOCK));
    int pid=fork();
    if(!pid) {
        for(int i=0;i<3;i++)assert(dup2(fds[i],i)>=0);
        for(int fd=3;fd<256;fd++)close(fd);
        execl(fixture_self,fixture_self,"--fixture",(char *)NULL);_exit(127);
    }
    assert(pid>0);dos_child=pid;return ++dos_token;
}
static int fake_dos_poll(void *ctx,int token,int *started,uint32_t *pid,int *status)
{
    (void)ctx;assert(token==dos_token && dos_child>0);*started=1;*pid=(uint32_t)dos_child;
    int st;int r=waitpid(dos_child,&st,WNOHANG);
    if(r!=dos_child)return 0;
    dos_child=-1;*status=WIFEXITED(st) ? (int)((dos_ah<<8)|(WEXITSTATUS(st) ? WEXITSTATUS(st) : dos_al)) : -EINTR;
    return 1;
}
static int fake_end_task(void *ctx,uint32_t pid) { (void)ctx;dos_kills++;return kill((pid_t)pid,SIGKILL) ? -errno : 0; }
static void dos_bridge(void)
{
    unsigned before=descriptors();action=NO_KEYS;
    app.host.dos_run=fake_dos_run;app.host.dos_poll=fake_dos_poll;app.host.kill=fake_end_task;
    /* old.exe is MZ without PE: before this lane, "-ENOEXEC, start it from a
     * CiukiDOS window"; now its stdin and stdout are the pipeline's. */
    clear();assert(!term_execute(&app,"ECHO pipe | old.exe /a b"));
    assert(dos_runs==1 && !strcmp(dos_program,"/Documents/old.exe") && !strcmp(dos_arguments,"/a b"));
    assert(!strcmp(dos_directory,app.cwd) && !strcmp(output,"prompt>echo:pipe\nEOF\n") && descriptors()==before && pe_spawns==3);
    /* ERRORLEVEL is AL of the 4Dh word; a .COM without a header is DOS too. */
    dos_al=7;dos_ah=0;app.in_data="";app.in_length=0;app.in_finite=1;
    char *com[]={"/Documents/plain.com"};clear();
    assert(checked_run(1,com)==7 && app.errorlevel==7 && strstr(output,"EOF") && dos_runs==2);
    dos_al=0x2a;dos_ah=1;   /* Ctrl+C termination: still AL */
    clear();assert(checked_run(1,com)==0x2a);dos_al=dos_ah=0;
    /* Redirection into a file through the same pipes. */
    clear();assert(!term_execute(&app,"ECHO first | old.exe > dosout.txt") && fake_lookup("/Documents/dosout.txt")>=0 && dos_runs==4);
    app.in_data=NULL;app.in_finite=0;
    /* COMMAND.COM syntax stays the DOS Box's: no redirection, separators or
     * variables inside the argument text; the tail is at most 125 bytes. */
    char *bad[]={"/Documents/old.exe","50%"};clear();
    assert(term_run_command(&app,2,bad)==-EINVAL && strstr(output,"cannot contain") && dos_runs==4);
    static char longer[140];memset(longer,'x',sizeof(longer)-1);char *big[]={"/Documents/old.exe",longer};clear();
    assert(term_run_command(&app,2,big)==-E2BIG && dos_runs==4 && descriptors()==before);
    /* The desktop refused (first reply negative): nothing runs or leaks. */
    dos_refuse=-ENOEXEC;clear();assert(checked_run(1,com)==-ENOEXEC && dos_runs==4);dos_refuse=0;
    /* Ctrl+C ends the DOS Box through the desktop (End Task of its PID). */
    char *wait[]={"/Documents/old.exe"};clear();interrupt_at=5;
    assert(checked_run(1,wait)==-EINTR && dos_kills==1);app.interrupted=0;interrupt_at=0;
    app.host.dos_run=NULL;app.host.dos_poll=NULL;app.host.kill=NULL;
    clear();assert(term_execute(&app,"old.exe")==-ENOEXEC && strstr(output,"CiukiDOS window"));
    assert(descriptors()==before);fake_assert_clean();
    puts("terminal dos bridge: PASS DOS_PIPE request (program, argument text, directory), pipes and redirection, ERRORLEVEL from AL, argument rules, refusal, Ctrl+C End Task, no hooks");
}
static void formats(void)
{
    app.host.format=format;char *args[]={"FORMAT","A:","/Q","/V:TEST","YES"};
    assert(term_format_command(&app,4,args)==-ECANCELED && queries==1 && !writes);
    app.capture=output;assert(term_format_command(&app,5,args)==-ECANCELED && !writes);app.capture=NULL;
    assert(!term_format_command(&app,5,args) && writes==1);
    args[1]="C:";assert(term_format_command(&app,5,args)==-EINVAL && writes==1);args[1]="A:";
    args[2]="/S";assert(term_format_command(&app,5,args)==-EINVAL);args[2]="/Q";
    format_error=-EAGAIN;assert(term_format_command(&app,5,args)==-EAGAIN && writes==1);format_error=0;
    /* /FS:EXFAT on a USB stick; /FS:EXFAT where only FAT is offered is refused. */
    app.host.format=format_usb;char *usb[]={"FORMAT","E:","/Q","/fs:exfat","/V:Stick","YES"};
    clear();assert(term_format_command(&app,6,usb)==-ECANCELED && !exfat_writes && strstr(output,"68719476736 bytes  exFAT"));
    app.capture=NULL;assert(!term_format_command(&app,6,usb) && exfat_writes==1);
    usb[3]="/FS:FAT16";assert(term_format_command(&app,6,usb)==-EINVAL && exfat_writes==1);
    usb[3]="/FS:EXFAT32";assert(term_format_command(&app,6,usb)==-EINVAL);
    /* fx-usbstick round 5: an 11-character accented label (13 UTF-8 bytes,
     * more than label[] holds) on a 3 TiB disk (over 2^32 sectors: exFAT only,
     * capacity from total_sectors); without /V: the volume's own label. */
    usb_label="Ciuki \u00d1and\u00fa";usb_units=3ull<<31;usb[3]="/FS:EXFAT";usb[4]="/V:Ciuki \u00d1and\u00fa";
    clear();app.capture=output;assert(term_format_command(&app,6,usb)==-ECANCELED && exfat_writes==1 && strstr(output,"3298534883328 bytes  exFAT"));
    app.capture=NULL;assert(!term_format_command(&app,6,usb) && exfat_writes==2);
    char *keep[]={"FORMAT","E:","/Q","YES"};usb_label="OLD";
    assert(!term_format_command(&app,4,keep) && exfat_writes==3);
    char long_text[64];memset(long_text,'x',sizeof(long_text));memcpy(long_text,"/V:",3);long_text[3+44]=0;usb[4]=long_text;
    assert(term_format_command(&app,6,usb)==-EINVAL && exfat_writes==3);
    usb_label="Stick";usb_units=134217728u;
    app.host.format=format;char *floppy[]={"FORMAT","A:","/Q","/FS:EXFAT","/V:TEST","YES"};
    assert(term_format_command(&app,6,floppy)==-EINVAL && writes==1);
}
static void registry(const char *scratch)
{
    char directory[1024];snprintf(directory,sizeof(directory),"%s/registry",scratch);assert(!mkdir(directory,0700));
    char *add[]={"REG","ADD","System\\G27","Number","42"};clear();
    assert(!term_registry_at(&app,5,add,directory));
    char *query[]={"REG","QUERY","System\\G27","Number"};clear();
    assert(!term_registry_at(&app,4,query,directory) && strstr(output,"42"));
    char *string[]={"REG","ADD","System\\G27","Text","STRING","hello world"};assert(!term_registry_at(&app,6,string,directory));
    clear();assert(!term_registry_at(&app,3,query,directory) && strstr(output,"hello world"));
    char *del[]={"REG","DELETE","System\\G27","Number","/F"};
    assert(term_registry_at(&app,4,del,directory)==-EINVAL);assert(!term_registry_at(&app,5,del,directory));
    assert(term_registry_at(&app,4,query,directory)==-ENOENT);
    char path[1024];snprintf(path,sizeof(path),"%s/export.reg",scratch);
    char *export[]={"REG","EXPORT","System\\G27",path};assert(!term_registry_at(&app,4,export,directory));
    char *import[]={"REG","IMPORT","System",path};assert(!term_registry_at(&app,4,import,directory));
    add[4]="bad literal";assert(term_registry_at(&app,5,add,directory)<0);
}
int main(int argc,char **argv)
{
    assert(argc==3);controller=getpid();setvbuf(stdout,NULL,_IONBF,0);
    fake_reset();assert(fake_create("/Documents",FM_DIR)>=0);
    struct term_host host={.fs=fake_vfs,.pump=pump,.run=term_run_command};
    du_init(&ui,pixels,TERM_WIDTH,TERM_HEIGHT);assert(!term_attach(&app,&ui,&host));
    fixture_self=argv[2];run();interactive(argv[2]);win32_bridge();dos_bridge();formats();registry(argv[1]);
    app.capture=NULL;term_detach(&app);fake_assert_clean();du_release(&ui);
    puts("terminal-native: PASS (child streams, exit code, environment, cancellation, format confirmation/generation, registry CRUD/import/export)");
}

#endif
