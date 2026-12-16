/* Real PE resource walker -> NTDLL language policy -> KERNEL32 -> USER
 * LoadStringA/W. Only the platform, locks and unused imports are fixtures.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/user32/internal.h"
#include <w32/ldr.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

_Thread_local struct w32_teb *w32_model_teb;
static DWORD last_error;
static uint16_t language=0x410;
static unsigned locked;
DWORD W32API GetLastError(void){return last_error;}
void W32API SetLastError(DWORD e){last_error=e;}
void u32_lock(void){locked++;}
void u32_unlock(int *unused){(void)unused;assert(locked);locked--;}
void u32_debug_line(const char *line){assert(line);}
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *p){assert(p);return 0;}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *p){assert(p);return 0;}
uint16_t W32API GetUserDefaultUILanguage(void){return language;}
uint16_t W32API GetSystemDefaultUILanguage(void){return 0x409;}
WCHAR W32API RtlUpcaseUnicodeChar(WCHAR c){return c>='a'&&c<='z' ? c-32 : c;}
int W32API MultiByteToWideChar(UINT cp,DWORD flags,const char *s,int n,WCHAR *out,int cap)
{(void)cp;(void)flags;(void)s;(void)n;(void)out;(void)cap;assert(0);return 0;}
int wsprintfA(char *out,const char *format,...)
{va_list a;va_start(a,format);int n=vsnprintf(out,240,format,a);va_end(a);return n;}
void w32_diag(const char *event,const char *module,const char *symbol)
{(void)event;(void)module;(void)symbol;}
/* fx-hlplay-gl: ldr_exports.c w32_ldr_bind installs w32_delay_import. This
 * fixture never delay-loads, so the production sdk/win32/ntdll/delay_import.c
 * (which needs the loader's module table) is not linked; as process_exit_test.c. */
void *w32_delay_import(struct w32_loader *l,const char *module,const char *symbol)
{(void)l;(void)module;(void)symbol;assert(0);return 0;}
DWORD W32API GetCurrentThreadId(void){return 1;}
DWORD W32API GetCurrentProcessId(void){return 1;}
/* u32_resource times each PE resource lookup for its diagnostic. */
DWORD W32API GetTickCount(void){static DWORD tick;return ++tick;}
DWORD w32r_gate(DWORD op,DWORD a,DWORD b,DWORD c)
{(void)op;(void)a;(void)b;(void)c;assert(0);return 0;}
int32_t w32_ciuki_call(void *a,uint32_t n){(void)a;(void)n;assert(0);return 0;}
DWORD w32r_exchange(const void *a,DWORD n,void *out,DWORD cap,DWORD *used)
{(void)a;(void)n;(void)out;(void)cap;(void)used;assert(0);return 0;}
extern HANDLE W32API FindResourceExA(HANDLE,const void *,const void *,uint16_t);
extern HANDLE W32API LoadResource(HANDLE,HANDLE);
extern int W32API LoadStringA(HINSTANCE,UINT,char *,int);
extern int W32API LoadStringW(HINSTANCE,UINT,WCHAR *,int);

int main(int argc,char **argv)
{
    setbuf(stdout,NULL);
    assert(argc==2 || (argc==3&&!strcmp(argv[2],"--audit-help")));
    FILE *f=fopen(argv[1],"rb");assert(f);
    assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0);rewind(f);
    uint8_t *raw=malloc((size_t)n);assert(raw&&fread(raw,1,(size_t)n,f)==(size_t)n);assert(!fclose(f));
    struct w32_module m={0};struct w32_error e={0};
    assert(w32_pe_parse(&m.pe,raw,(ULONG)n,&e));
    void *image=calloc(1,m.pe.size);assert(image&&w32_pe_copy_image(&m.pe,image));
    m.load_flags=W32_LOAD_DATAFILE;
    struct w32_loader loader={.modules=&m,.main=&m};w32_ldr_bind(&loader);
    struct w32_peb peb={.ImageBaseAddress=image};struct w32_teb teb={.ProcessEnvironmentBlock=&peb};w32_model_teb=&teb;
    char text[64];WCHAR wide[64];
    HANDLE datafile=(void *)((uintptr_t)image|1);
    if(argc==3) {
        char help[1024];unsigned count=0;
        for(UINT id=188;id<=198;id++) {
            int length=LoadStringA(datafile,id,help,sizeof(help));
            assert(length>0&&strncmp(help,"IDS_",4));count++;
        }
        assert(!locked);w32_ldr_bind(NULL);free(image);free(raw);
        printf("PASS local resource audit: %u menu-help IDs return text through Italian-to-English datafile fallback; no resource text emitted\n",count);
        return 0;
    }
    SetLastError(0x1234);
    assert(LoadStringA(datafile,188,text,sizeof(text))==15&&!strcmp(text,"Ritorna al test"));
    assert(GetLastError()==0x1234);
    assert(LoadStringA(datafile,204,text,sizeof(text))==16&&!strcmp(text,"English fallback"));
    assert(LoadStringA(datafile,220,text,sizeof(text))==16&&!strcmp(text,"Neutral fallback"));
    assert(LoadStringA(datafile,236,text,sizeof(text))==24&&!strcmp(text,"Italian primary fallback"));
    language=0x409;
    assert(LoadStringA(datafile,188,text,sizeof(text))==14&&!strcmp(text,"Return to test"));
    language=0x410;
    assert(LoadStringA(datafile,188,text,3)==2&&!strcmp(text,"Ri"));
    text[0]='x';assert(!LoadStringA(datafile,188,text,1)&&!text[0]);
    assert(LoadStringW(datafile,188,wide,64)==15&&wide[0]=='R'&&wide[15]==0);
    const WCHAR *pointer=NULL;
    assert(LoadStringW(datafile,188,(WCHAR *)&pointer,0)==15&&pointer&&pointer[0]=='R');
    assert(!LoadStringA(datafile,189,text,sizeof(text))&&!text[0]);
    assert(!LoadStringA(datafile,4000,text,sizeof(text))&&GetLastError()==1814);
    HANDLE resource=FindResourceExA(datafile,(void *)6,(void *)12,0x810);
    assert(resource&&LoadResource(datafile,resource));
    assert(!locked);w32_ldr_bind(NULL);free(image);free(raw);
    puts("PASS fx-hlmode resources: real PE/datafile, Italian, primary Italian, neutral, English, ANSI/Unicode, pointer, short and missing strings");
    return 0;
}
