/* SPDX-License-Identifier: MIT
 * G27B native execution and libreg CLI. Existing spawn/file/registry ABI only. */
#include <unistd.h>
#include "l10n.h"
#include <sys/wait.h>
#include <signal.h>
#include <fcntl.h>
#include "terminal.h"
#include "../desktop/test_program.h"
#include "../desktop/protocol.h"   /* fx-bc-dospipe: DOS_PIPE limits */
#include <ciuki/spawn.h>
#include <ciuki/proc.h>
#include "../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
extern char **environ;

/* fx-bc-ax8 (AX-17): Win32 console programs in a native command line.
 * Windows 98 COMMAND.COM starts a Win32 console program with the redirected
 * standard handles of its command line, and a pipe is a sequential hand-off of
 * one stage's output to the next. The PE personality reads its standard
 * handles from descriptors 0-2 when the native parent says it mapped them
 * (CIUKI_STD_HANDLES, read by sdk/win32/services/start.c); its command line
 * travels as the single argument of the established PE spawn convention. */
enum term_image { TERM_IMAGE_NATIVE, TERM_IMAGE_PE, TERM_IMAGE_DOS };
static int ends_with(const char *s,const char *suffix)
{ size_t n=strlen(s),k=strlen(suffix);return n>=k && !strcasecmp(s+n-k,suffix); }
static enum term_image image_kind(struct terminal *t,const char *path)
{
    const struct fm_vfs *f=&t->host.fs;
    int fd=f->open ? f->open(f->ctx,path,0) : -ENOSYS;
    if(fd<0)return TERM_IMAGE_NATIVE;   /* the spawn reports a missing program */
    unsigned char head[64];unsigned got=0;enum term_image kind=TERM_IMAGE_NATIVE;
    while(got<sizeof(head)) { int r=f->read(f->ctx,fd,head+got,(unsigned)sizeof(head)-got);if(r<=0)break;got+=(unsigned)r; }
    if(got>=2 && head[0]=='M' && head[1]=='Z') {
        kind=TERM_IMAGE_DOS;
        uint32_t pe=got==sizeof(head) ? head[60]|(uint32_t)head[61]<<8|(uint32_t)head[62]<<16|(uint32_t)head[63]<<24 : 0;
        if(pe>=sizeof(head) && pe<=65536) {
            unsigned char buffer[512];uint32_t at=sizeof(head);int r=1;
            while(r>0 && at<pe) { unsigned take=pe-at<sizeof(buffer) ? pe-at : (unsigned)sizeof(buffer);r=f->read(f->ctx,fd,buffer,take);if(r>0)at+=(unsigned)r; }
            unsigned char sig[4];unsigned have=0;
            while(at==pe && have<4 && (r=f->read(f->ctx,fd,sig+have,4-have))>0)have+=(unsigned)r;
            if(have==4 && !memcmp(sig,"PE\0\0",4))kind=TERM_IMAGE_PE;
        }
    } else if(got && ends_with(path,".com"))kind=TERM_IMAGE_DOS;   /* a .COM image has no header */
    f->close(f->ctx,fd);return kind;
}
/* The Windows path of a native one, as the COM bridge maps drives (C: is the
 * native root, D:-Z: are /mnt/<letter>). */
static int windows_path(const char *in,char *out,size_t cap)
{
    if(!in || in[0]!='/')return -EINVAL;
    char drive='C';const char *rest=in;
    if(!strncmp(in,"/mnt/",5) && in[5]>='a' && in[5]<='z' && in[6]=='/') { drive=(char)(in[5]-'a'+'A');rest=in+6; }
    size_t n=strlen(rest);if(n+3>cap)return -ENAMETOOLONG;
    if(strchr(rest,'\x22'))return -EINVAL;
    out[0]=drive;out[1]=':';for(size_t i=0;i<=n;i++)out[i+2]=rest[i]=='/' ? '\\' : rest[i];
    return 0;
}
/* Quoting that CommandLineToArgvW and the Microsoft C runtime parse back to
 * the same arguments: 2n backslashes + quote -> n backslashes and a quote
 * delimiter; 2n+1 backslashes + quote -> n backslashes and a literal quote. */
int term_windows_command_line(const char *program,int n,char *const *a,char *out,size_t cap)
{
    char path[FM_PATH];int e=windows_path(program,path,sizeof(path));if(e)return e;
    size_t at=0;
#define PUT(c) do { if(at+1>=cap)return -E2BIG;out[at++]=(c); } while(0)
    PUT('\x22');for(const char *p=path;*p;p++)PUT(*p);PUT('\x22');   /* the program name is quoted as is */
    for(int i=1;i<n;i++) {
        const char *s=a[i];PUT(' ');
        int quote=!*s || strpbrk(s," \t\n\v\x22");
        if(!quote) { for(;*s;s++)PUT(*s);continue; }
        PUT('\x22');
        for(;;) {
            size_t slashes=0;while(*s=='\\') { slashes++;s++; }
            if(!*s) { for(size_t k=0;k<2*slashes;k++)PUT('\\');break; }
            if(*s=='\x22') { for(size_t k=0;k<2*slashes+1;k++)PUT('\\');PUT('\x22'); }
            else { for(size_t k=0;k<slashes;k++)PUT('\\');PUT(*s); }
            s++;
        }
        PUT('\x22');
    }
#undef PUT
    out[at]=0;return 0;
}

/* fx-bc-dospipe: the DOS argument text of a command line (COMMAND.COM's
 * tail, at most 125 characters; the pipe's own redirections follow it). */
static int dos_argument_text(int n,char **a,char *out,size_t cap)
{
    size_t at=0;out[0]=0;
    for (int i=1;i<n;i++) {
        size_t k=strlen(a[i]);
        if (strpbrk(a[i],"<>|&%\x22") || strpbrk(a[i],"\r\n"))return -EINVAL;
        if (at+(at ? 1 : 0)+k>DESK_DOS_PIPE_ARGS || at+(at ? 1 : 0)+k>=cap)return -E2BIG;
        if (at)out[at++]=' ';
        memcpy(out+at,a[i],k+1);at+=k;
    }
    return 0;
}
int term_run_command(struct terminal *t,int n,char **a)
{
    if (n<1 || n>=TERM_ARGS) return -EINVAL;
    if (t->foreground) return -EBUSY;
    int interactive=!t->in_finite && !t->in_data;
    if (interactive && !t->host.pump) return -ENOSYS;
    char path[FM_PATH]; int e=0;
    if (!strpbrk(a[0],"/\\:")) {
        const char *test_path=desk_test_program_path(a[0]);
        int len=test_path ? snprintf(path,sizeof(path),"%s",test_path) :
                           snprintf(path,sizeof(path),"/Programs/%s",a[0]);
        if (len<0 || (size_t)len>=sizeof(path)) return -ENAMETOOLONG;
    } else if ((e=term_path(t,a[0],path))) return e;
    enum term_image kind=image_kind(t,path);
    int dos=kind==TERM_IMAGE_DOS;
    char dos_arguments[DESK_DOS_PIPE_ARGS+1];
    if (dos && (!t->host.dos_run || !t->host.dos_poll)) {
        term_write(t,_("This is a DOS program. Start it from a CiukiDOS window: its standard input and output cannot be connected to this command line.\n"));
        return -ENOEXEC;
    }
    if (dos && (e=dos_argument_text(n,a,dos_arguments,sizeof(dos_arguments)))) {
        term_write(t,e==-E2BIG ? _("The DOS command line is too long (at most 125 characters).\n") :
                   _("A DOS command line cannot contain < > | & % or quotation marks.\n"));
        return e;
    }
    char *args[TERM_ARGS],*command=NULL;
    if (kind==TERM_IMAGE_PE) {
        command=malloc(TERM_LINE*4);if(!command)return -ENOMEM;
        if((e=term_windows_command_line(path,n,a,command,TERM_LINE*4))) { free(command);return e; }
        args[0]=path;args[1]=command;args[2]=NULL;
    } else {
        for (int i=0;i<n;i++) args[i]=a[i];
        args[n]=NULL;
    }
    static char bridged[]="CIUKI_STD_HANDLES=7";
    unsigned inherited=0; while (environ && environ[inherited]) inherited++;
    char **env=calloc((size_t)inherited+t->env_count+2,sizeof(*env));
    if (!env) { free(command);return -ENOMEM; }
    unsigned count=0;
    for (unsigned i=0;i<inherited;i++) {
        const char *eq=strchr(environ[i],'='); int override=0;
        for (unsigned j=0;eq && j<t->env_count;j++) {
            size_t len=(size_t)(eq-environ[i]);
            if (!strncasecmp(environ[i],t->env[j],len) && t->env[j][len]=='=') override=1;
        }
        if (!strncmp(environ[i],"CIUKI_STD_HANDLES=",18)) override=1;   /* only this launch's own mapping */
        if (!override) env[count++]=environ[i];
    }
    for (unsigned i=0;i<t->env_count;i++) if (strncasecmp(t->env[i],"CIUKI_STD_HANDLES=",18)) env[count++]=t->env[i];
    if (kind==TERM_IMAGE_PE) env[count++]=bridged;
    int input[2]={-1,-1},output[2]={-1,-1};
    if (pipe(input) || pipe(output)) { e=-errno; goto done; }
    if (fcntl(input[1],F_SETFL,O_NONBLOCK)<0 || fcntl(output[0],F_SETFL,O_NONBLOCK)<0 ||
        fcntl(input[1],F_SETFD,FD_CLOEXEC)<0 || fcntl(output[0],F_SETFD,FD_CLOEXEC)<0) { e=-errno; goto done; }
    struct ciuki_spawn_fd maps[]={{input[0],0},{output[1],1},{output[1],2}};
    /* A Win32 program learns of a reader that went away from WriteFile
     * (ERROR_NO_DATA), never from a signal: it inherits SIGPIPE ignored. */
    void (*old_pipe)(int)=kind==TERM_IMAGE_PE ? signal(SIGPIPE,SIG_IGN) : SIG_ERR;
    /* fx-bc-dospipe: a DOS program runs in the desktop's DOS Box (DOS_PIPE);
     * the desktop holds our ends only once the request has started. */
    int pid=-1,token=0,started=0,dos_status=0;uint32_t dos_pid=0;
    if (dos) {
        const int fds[3]={input[0],output[1],output[1]};
        token=t->host.dos_run(t->host.ctx,fds,path,dos_arguments,t->cwd[0]=='/' ? t->cwd : "");
        if (token<=0) { e=token<0 ? token : -EIO; goto done; }
    } else {
        pid=ciuki_spawn(path,args,env,maps,3,CIUKI_SPAWN_NEW_GROUP);
        if (pid<0) { e=-errno; if (old_pipe!=SIG_ERR) signal(SIGPIPE,old_pipe); goto done; }
        close(input[0]);input[0]=-1;close(output[1]);output[1]=-1;
    }
    size_t sent=0; int exited=0,eof=0,status=0,killed=0;
    if (kind!=TERM_IMAGE_PE) old_pipe=signal(SIGPIPE,SIG_IGN);
    int old_busy=t->busy;t->busy=1;
    if (interactive) { t->busy=old_busy;term_foreground_begin(t,TERM_FOREGROUND_CHILD); }
    while (!exited || !eof) {
        int progress=0;
        if (t->host.pump) t->host.pump(t->host.ctx);
        if ((t->interrupted || t->quit || e) && !killed && !exited && (!dos || started)) {
            /* The DOS Box is the desktop's child: End Task through the desktop. */
            if (dos) { if (t->host.kill && dos_pid) (void)t->host.kill(t->host.ctx,dos_pid); }
            else if (ciuki_proc_terminate(pid,SIGKILL,-1)<0 && errno!=ESRCH && !e) e=-errno;
            killed=1;
        }
        if (input[1]>=0) {
            size_t available=interactive ? t->child_length : t->in_length-sent;
            if (available && !killed && !e && !exited) {
                const char *data=interactive ? t->child_input : t->in_data+sent;
                ssize_t written=write(input[1],data,available);
                if (written>0) {
                    progress=1;
                    if (interactive) {
                        t->child_length-=(size_t)written;
                        memmove(t->child_input,t->child_input+written,t->child_length);
                    } else sent+=(size_t)written;
                } else if (written<0 && errno==EPIPE) {
                    /* Closing stdin early is legal; preserve the child status. */
                    close(input[1]);input[1]=-1;
                    if (interactive) { t->child_eof=1;t->child_length=0; }
                } else if (written<0 && errno!=EAGAIN && errno!=EINTR) e=-errno;
            }
            int drained=interactive ? t->child_eof && !t->child_length : sent==t->in_length;
            if (input[1]>=0 && (drained || killed || e || exited)) {
                close(input[1]);input[1]=-1;
            }
        }
        char buffer[1025];ssize_t got=read(output[0],buffer,sizeof(buffer)-1);
        int would_block=got<0 && errno==EAGAIN;
        if (got>0) { buffer[got]=0;term_write(t,buffer); }
        else if (!got) eof=1;
        else if (errno!=EAGAIN && errno!=EINTR) { eof=1;if(!e)e=-errno; }
        if (!exited && dos) {
            int r=t->host.dos_poll(t->host.ctx,token,&started,&dos_pid,&dos_status);
            if (started && input[0]>=0) { close(input[0]);input[0]=-1;close(output[1]);output[1]=-1; }
            if (r) { exited=1;if(r<0 && !e)e=r; }
            if (exited && input[0]>=0) { close(input[0]);input[0]=-1;close(output[1]);output[1]=-1; }
        } else if (!exited) {
            int r=waitpid(pid,&status,WNOHANG);
            if (r==pid) exited=1;
            else if (r<0 && errno!=EINTR) { exited=1;if(!e)e=-errno; }
        }
        /* A descendant may retain stdout after the direct child exits. Drain
         * available bytes but never wait indefinitely for an unrelated writer. */
        if (exited && would_block) eof=1;
        if (!exited && got<=0 && !progress) { struct timespec pause={.tv_sec=0,.tv_nsec=10000000};nanosleep(&pause,NULL); }
    }
    if (interactive) term_foreground_end(t); else t->busy=old_busy;
    if (old_pipe!=SIG_ERR)signal(SIGPIPE,old_pipe);
    /* A DOS program's ERRORLEVEL is AL of its INT 21h/4Dh word. */
    if (!e && dos) e=killed ? -EINTR : dos_status<0 ? dos_status : dos_status&255;
    if (!e) e=killed ? -EINTR : (status & 0x7f) ? 128+(status & 0x7f) : (status>>8)&255;
    /* Positive child exit status is a shell result, not a native errno. */
    if (e>0) { t->errorlevel=e;if(!t->console)term_printf(t,_("Process exited with code %d.\n"),e); }   /* fx-sshcmd: cmd.exe prints nothing; the status is ERRORLEVEL */
 done:
    for (unsigned i=0;i<2;i++) { if(input[i]>=0)close(input[i]);if(output[i]>=0)close(output[i]); }
    free(env); free(command); return e;
}

static int fail(void) { return errno ? -errno : -EIO; }
int term_registry_at(struct terminal *t,int n,char **a,const char *directory)
{
    if (n<3) { term_write(t,_("REG QUERY root\\key [name]\nREG ADD root\\key [name literal | name STRING text]\nREG DELETE root\\key [name] /F\nREG IMPORT root file\nREG EXPORT root\\key file\nLiteral: quoted string, integer, true/false, or hex:bytes.\n")); return n==1 ? 0 : -EINVAL; }
    char *key=malloc(strlen(a[2])+1);if(!key)return -ENOMEM;
    strcpy(key,a[2]);char *sep=strchr(key,'\\');if(!sep)sep=strchr(key,'/');
    if(sep)*sep=0;
    struct reg_root *root=directory ? reg_open_root_at(key,directory) : reg_open_root(key);
    if(sep)*sep='\\';
    if(!root) { free(key);return fail(); }
    int e=0;
    if (!strcasecmp(a[1],"QUERY")) {
        if(n==4) {
            char *text=malloc(REG_DATA_MAX*4+32);size_t size=REG_DATA_MAX*4+32;
            if(!text)e=-ENOMEM;else if(reg_get_text(root,key,a[3],text,&size))e=fail();
            else term_printf(t,"%s\\%s = %s\n",key,a[3],text);
            free(text);
        } else if(n==3) {
            char *child=malloc(REG_NAME_BYTES+1),*text=malloc(REG_DATA_MAX*4+32);
            if(!child || !text)e=-ENOMEM;
            for(unsigned i=0;!e;i++) {
                if(reg_enum_keys(root,key,i,child,REG_NAME_BYTES+1)) { if(errno!=ENOENT)e=fail();break; }
                term_printf(t,"%s\\%s\n",key,child);
            }
            for(unsigned i=0;!e;i++) {
                struct reg_value_info info;size_t size=REG_DATA_MAX*4+32;
                if(reg_enum_values(root,key,i,&info)) { if(errno!=ENOENT)e=fail();break; }
                if(reg_get_text(root,key,info.name,text,&size))e=fail();
                else term_printf(t,"  %s = %s\n",info.name,text);
            }
            free(child);free(text);
        } else e=-EINVAL;
    } else if (!strcasecmp(a[1],"ADD")) {
        if(n!=3 && n!=5 && n!=6)e=-EINVAL;
        else if(n==6 && strcasecmp(a[4],"STRING"))e=-EINVAL;
        else if(reg_create_key(root,key))e=fail();
        else if(n==5 && reg_set_text(root,key,a[3],a[4]))e=fail();
        else if(n==6 && reg_set_string(root,key,a[3],a[5]))e=fail();
    } else if (!strcasecmp(a[1],"DELETE")) {
        if((n!=4 && n!=5) || strcasecmp(a[n-1],"/F"))e=-EINVAL;
        else if(reg_delete(root,key,n==5 ? a[3] : NULL))e=fail();
    } else if (!strcasecmp(a[1],"IMPORT") || !strcasecmp(a[1],"EXPORT")) {
        char file[FM_PATH];e=n==4 ? term_path(t,a[3],file) : -EINVAL;
        if(!e && (!strcasecmp(a[1],"IMPORT") ? reg_import(root,file) : reg_export(root,key,file)))e=fail();
    } else e=-EINVAL;
    if(!e && strcasecmp(a[1],"QUERY"))term_write(t,_("Registry operation completed.\n"));
    reg_close_root(root);free(key);return e;
}
int term_registry_command(struct terminal *t,int n,char **a)
{ return term_registry_at(t,n,a,NULL); }
