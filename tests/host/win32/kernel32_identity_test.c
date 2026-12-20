/* Production Toolhelp and process parameters on H0, without an i386 adapter.
 * The transport copies synthetic IDs; the kernel path has a separate RAM test.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <w32/kernel32.h>
#include "../../../sdk/win32/kernel32/toolhelp_types.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define CHECK(c) do { if(!(c)){fprintf(stderr,"identity line %u: %s\n",__LINE__,#c);abort();} } while(0)
_Thread_local struct w32_teb *w32_model_teb;
static struct w32_teb teb;
static struct w32_peb peb;
static struct w32_process_parameters parameters;
static RTL_CRITICAL_SECTION lock;
static unsigned locked,allocations,notes,mappings;
static char last_site[32];
static DWORD values[4];
void *k32_alloc(DWORD bytes) {
    void *p=mmap(0,(bytes+4095u)&~4095u,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
    CHECK(p!=MAP_FAILED && (uintptr_t)p<=UINT32_MAX);allocations++;mappings++;return p;
}
void k32_free(void *p,DWORD bytes) {CHECK(!munmap(p,(bytes+4095u)&~4095u));allocations--;}
DWORD W32API GetLastError(void){return teb.LastErrorValue;}
void W32API SetLastError(DWORD error){teb.LastErrorValue=error;}
DWORD W32API GetCurrentProcessId(void){return (DWORD)(uintptr_t)teb.ClientId.UniqueProcess;}
HANDLE W32API GetProcessHeap(void){return peb.ProcessHeap;}
int k32_status(int32_t status){if(status)SetLastError(87);return !status;}
int k32_protect_on(void){return 1;}
void k32_protect_hex(const char *site,unsigned count,...) {
    CHECK(!locked && count<=4);notes++;snprintf(last_site,sizeof(last_site),"%s",site);
    va_list ap;va_start(ap,count);
    for(unsigned i=0;i<count;i++){CHECK(va_arg(ap,const char *)!=0);values[i]=va_arg(ap,DWORD);}
    va_end(ap);
}
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *cs){CHECK(cs==&lock && !locked);locked=1;return 0;}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *cs){CHECK(cs==&lock && locked);locked=0;return 0;}
void *w32_copy(void *d,const void *s,uint32_t n){return memmove(d,s,n);}
void *w32_fill(void *d,uint8_t v,uint32_t n){return memset(d,v,n);}
uint32_t w32_strlen(const char *s){return s?(uint32_t)strlen(s):0;}
void w32_diag(const char *event,const char *module,const char *detail) {
    (void)event;(void)module;(void)detail;
    abort(); /* The fixture uses supported CP1252 conversions only. */
}
int32_t w32_ciuki_call(void *record,uint32_t bytes) {
    struct ciuki_w32_snapshot_args *a=record;
    CHECK(a->header.operation==W32_SNAPSHOT && bytes==sizeof(*a) && a->action==2 && !a->flags);
    CHECK(a->bytes==sizeof(struct ciuki_w32_snapshot_entry));
    struct ciuki_w32_snapshot_entry *e=(void *)(uintptr_t)a->buffer;
    *e=(struct ciuki_w32_snapshot_entry){.id=35,.parent=34,.threads=1,.priority=8};
    memcpy(e->name,"fixture.exe",12);return 0;
}
extern BOOL W32API Process32First(HANDLE,struct process_entry *);
extern char *W32API GetCommandLineA(void);
extern char *W32API GetEnvironmentStringsA(void);
extern BOOL W32API FreeEnvironmentStringsA(char *);
extern DWORD W32API GetEnvironmentVariableA(const char *,char *,DWORD);
int main(void) {
    WCHAR command[64]={0},environment[64]={0};
    static const char text[]="\"C:\\fixture.exe\" 00000022";
    static const char env[]="PARENT_PID=34\0OTHER=unchanged\0";
    for(unsigned i=0;i<sizeof(text);i++)command[i]=(unsigned char)text[i];
    for(unsigned i=0;i<sizeof(env);i++)environment[i]=(unsigned char)env[i];
    parameters.CommandLine.Buffer=command;parameters.CommandLine.Length=(sizeof(text)-1)*2;
    parameters.Environment=environment;
    peb.ProcessParameters=&parameters;peb.FastPebLock=&lock;peb.ProcessHeap=(void *)0x777;
    teb.ProcessEnvironmentBlock=&peb;teb.ClientId.UniqueProcess=(void *)35;w32_model_teb=&teb;
    SetLastError(0x1234);
    char *line=GetCommandLineA();CHECK(line && !strcmp(line,text) && GetLastError()==0x1234);
    CHECK(!strcmp(last_site,"GetCommandLine") && values[0]==sizeof(text)-1 && values[1]==1);
    char *block=GetEnvironmentStringsA();CHECK(block && !memcmp(block,env,sizeof(env)) && GetLastError()==0x1234);
    CHECK(!strcmp(last_site,"GetEnvironmentStrings") && values[0]==sizeof(env) && values[1]==1);
    CHECK(FreeEnvironmentStringsA(block));
    char value[16];CHECK(GetEnvironmentVariableA("PARENT_PID",value,sizeof(value))==2 && !strcmp(value,"34"));
    CHECK(!strcmp(last_site,"GetEnvironmentVariable") && values[0]==2 && GetLastError()==0x1234);
    struct process_entry entry={.size=sizeof(entry)};
    CHECK(Process32First((HANDLE)0x40,&entry) && entry.pid==35 && entry.parent==34 &&
        entry.threads==1 && entry.priority==8 && !strcmp(entry.exe,"fixture.exe"));
    CHECK(!strcmp(last_site,"Process32First") && values[0]==35 && values[1]==34 && GetLastError()==0x1234);
    CHECK(notes==4 && !locked && allocations==1); /* process-lifetime ANSI command-line cache */
    /* fx-hlperf3 item 2: a value is read in the stack; a long one (700
     * characters here) maps a buffer of its own size, once. Before, every
     * call mapped and released 64 KiB (a W32_VM_ALLOC, a demand-zero fault
     * and a W32_VM_FREE); gdi32 asks for USERPROFILE once a second. */
    {
        static WCHAR big[800];
        static const char head[]="USERPROFILE=C:\\Users\\Ciuki\0LONG=";
        unsigned at=0;
        for(unsigned i=0;i<sizeof(head)-1;i++)big[at++]=(unsigned char)head[i];
        for(unsigned i=0;i<700;i++)big[at++]='x';
        big[at++]=0;big[at++]=0;
        parameters.Environment=big;
        unsigned before=mappings,before_notes=notes;
        char path[64];
        for(unsigned i=0;i<10;i++)
            CHECK(GetEnvironmentVariableA("USERPROFILE",path,sizeof(path))==14 && !strcmp(path,"C:\\Users\\Ciuki"));
        unsigned short_maps=mappings-before;
        static char longer[701];
        before=mappings;
        CHECK(GetEnvironmentVariableA("LONG",longer,sizeof(longer))==700 && longer[699]=='x' && !longer[700]);
        CHECK(GetEnvironmentVariableA("LONG",longer,100)==701);
        unsigned long_maps=mappings-before;
        printf("COST fx-hlperf3 GetEnvironmentVariableA: 10 short reads map %u pages (before 10 of 64 KiB), "
               "2 reads of a 700-character value map %u (before 2)\n",short_maps,long_maps);
        CHECK(!short_maps && long_maps==2 && allocations==1 && !locked && notes==before_notes+12);
        puts("PASS fx-hlperf3 GetEnvironmentVariableA: values in the stack, a long one in a buffer of its size");
    }
    puts("PASS fx-safedisc round 11 Toolhelp facade and process parameters: parent ID, command/environment unchanged, numeric records only");
    return 0;
}
