/* fx-wormsw16: every stop of the Win16 host records its step and error.
 * The trial machine's Worms Armageddon stub (D:\Install\install.exe) ended
 * with "[win32] exit pid=29 code=00000008" and no record: the host's LDT
 * CREATE had failed (kernel small-heap limit) and the host exited without
 * naming the step. host_stop() now writes the win16-stop record for every
 * program (":is5" for an admitted InstallShield 5 stub) before it exits or
 * takes the is5boot fallback. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/shell.h>
#define entry ignored_host_entry
static void W32API ignored_host_entry(void) __attribute__((unused));
#include "../../../sdk/win16/host/main.c"
#undef entry
static char records[8][160];
static unsigned record_count;
void w32_diag(const char *event,const char *module,const char *detail) {
    assert(record_count<8);
    snprintf(records[record_count++],sizeof(records[0]),"%s check=%s module=%s",event,detail,module);
}
static jmp_buf exited;
static DWORD exit_code;
void W32API ExitProcess(DWORD code){exit_code=code;longjmp(exited,1);}
static char created_image[260],created_command[512];
static unsigned creates,waits,closes;
/* bootstrap: its process and thread handles are both closed */
BOOL W32API CreateProcessA(const char *image,char *command,SECURITY_ATTRIBUTES *a,SECURITY_ATTRIBUTES *b,BOOL inherit,DWORD flags,void *environment,
                           const char *directory,struct shell_startup *startup,struct shell_process *process) {
    (void)a;(void)b;(void)inherit;(void)flags;(void)environment;(void)directory;(void)startup;
    snprintf(created_image,sizeof created_image,"%s",image?image:"");snprintf(created_command,sizeof created_command,"%s",command);
    creates++;process->process=(HANDLE)0x40;process->thread=(HANDLE)0x44;return 1;
}
DWORD W32API WaitForSingleObject(HANDLE h,DWORD ms){(void)ms;assert(h==(HANDLE)0x40);waits++;return 0;}
DWORD W32API GetExitCodeProcess(HANDLE h,DWORD *code){assert(h==(HANDLE)0x40);*code=0x2a;return 1;}
BOOL W32API CloseHandle(HANDLE h){(void)h;closes++;return 1;}
DWORD W32API GetLastError(void){return 2;}
static void stop(int is5,const char *step,uint32_t error) {
    record_count=0;creates=waits=closes=0;exit_code=0xffffffffu;
    if(!setjmp(exited))host_stop(is5,"D:\\Install\\install.exe","-SMS",step,error);
}
int main(void) {
    /* Any Win16 program: the record, then the error as the exit code. */
    stop(0,"win16-host-init",8);
    assert(exit_code==8 && record_count==1 && !creates);
    assert(!strcmp(records[0],"win16-stop check=win16-host-init:8 module=D:\\Install\\install.exe"));
    /* An admitted IS5 stub: the stop record, the IS5 fallback record, the
     * bootstrap with the stub's path and tail, its exit code. */
    stop(1,"win16-host-init",8);
    assert(record_count==2 && creates==1 && waits==1 && exit_code==0x2a && closes==2);
    assert(!strcmp(records[0],"win16-stop check=win16-host-init:8:is5 module=D:\\Install\\install.exe"));
    assert(!strcmp(records[1],"is5 check=win16-host-init:8 module=D:\\Install\\install.exe"));
    assert(!strcmp(created_image,"C:\\System\\Win32\\is5boot.exe"));
    assert(!strcmp(created_command,"\"D:\\Install\\install.exe\" -SMS"));
    /* Every step keeps its name and number. */
    stop(0,"win16-load-error",4294967295u);
    assert(!strcmp(records[0],"win16-stop check=win16-load-error:4294967295 module=D:\\Install\\install.exe"));
    /* host_record alone (the worker's execute failure, a stub's exit
     * without its engine) is the same record. */
    record_count=0;host_record("D:\\Install\\install.exe","win16-stub-exit",0,1);
    assert(record_count==1 && !strcmp(records[0],"win16-stop check=win16-stub-exit:0:is5 module=D:\\Install\\install.exe"));
    /* fx-wormsinst: an exception inside the host (trial machine upd12a:
     * c0000005 at host offset 0x2d254 while the stub's first 16-bit calls
     * ran). An IS5 stub whose engine is not started takes the bootstrap; the
     * record names the offset; after the engine started, or for another
     * program, only the record is written and the normal report follows. */
    static struct native_host fake;
    struct w32_context context={0};context.Eip=0x42d254u;
    struct w32_exception exception={.ExceptionCode=0xc0000005u};
    struct w32_exception_pointers pointers={&exception,&context};
    crash_state.path="D:\\Install\\install.exe";crash_state.tail="-SMS";crash_state.is5=1;crash_state.host=&fake;crash_state.entered=0;
    trace(0,"KERNEL",23,"LockSegment");
    record_count=0;creates=waits=closes=0;exit_code=0xffffffffu;
    if(!setjmp(exited))host_exception(&pointers);
    assert(record_count==2 && creates==1 && exit_code==0x2a);
    assert(!strcmp(records[0],"win16-stop check=win16-exception:184916:is5 module=D:\\Install\\install.exe"));
    assert(!strcmp(records[1],"is5 check=win16-exception:184916:last-KERNEL.23 module=D:\\Install\\install.exe"));
    assert(!strcmp(created_command,"\"D:\\Install\\install.exe\" -SMS"));
    crash_state.entered=0;fake.launches=1;record_count=0;creates=0;
    assert(host_exception(&pointers)==0 && record_count==1 && !creates);
    crash_state.entered=0;fake.launches=0;crash_state.is5=0;record_count=0;
    assert(host_exception(&pointers)==0 && record_count==1 && !creates);
    assert(!strcmp(records[0],"win16-stop check=win16-exception:184916 module=D:\\Install\\install.exe"));
    exception.ExceptionCode=0xc000001du;crash_state.entered=0;record_count=0;
    assert(host_exception(&pointers)==0 && !strcmp(records[0],"win16-stop check=win16-exception-code:3221225501 module=D:\\Install\\install.exe"));
    puts("PASS win16 host stop records step and error for every program; IS5 stubs keep the bootstrap fallback");
    return 0;
}
