/* Small Win32 process isolates foreign DriverProc configuration from the
 * native Control Panel. SPDX-License-Identifier: MIT */
#include <w32/base.h>
#define CP_CODEC_IMPORT __declspec(dllimport)
#include "properties.h"
__declspec(dllimport) uintptr_t W32API OpenDriver(const WCHAR *,const WCHAR *,intptr_t);
__declspec(dllimport) intptr_t W32API CloseDriver(uintptr_t,uintptr_t,uintptr_t);
__declspec(dllimport) char *W32API GetCommandLineA(void);
__declspec(dllimport) __attribute__((noreturn)) void W32API ExitProcess(uint32_t);
__declspec(dllimport) int W32API MessageBoxA(uintptr_t,const char *,const char *,unsigned);
void W32API entry(void)
{
    const char *p=GetCommandLineA();char module[260];unsigned n=0;
    /* Skip our own quoted executable; the sole argument is an exact DLL path. */
    if(*p=='"') {p++;while(*p && *p!='"')p++;if(*p)p++;}else while(*p && *p!=' ')p++;
    while(*p==' ')p++;int quoted=*p=='"';if(quoted)p++;
    while(*p && (quoted ? *p!='"' : *p!=' ')) {if(n+1>=sizeof(module))ExitProcess(1);module[n++]=*p++;}module[n]=0;
    if(quoted && *p=='"')p++;while(*p==' ')p++;
    if(*p || !n)ExitProcess(1);
    WCHAR wide[260];if(!cp_codec_utf16(module,wide))ExitProcess(1);
    uintptr_t driver=OpenDriver(wide,NULL,0);int result=-1;
    if(driver) {result=cp_codec_configure(driver,0);
        if(!CloseDriver(driver,0,0))result=-1;}
    if(result==2)MessageBoxA(0,"Restart CiukiOS to use the new driver settings.","Multimedia Properties",0x40);
    if(result<0)MessageBoxA(0,"This multimedia driver does not provide a configuration dialog, or could not be opened.","Multimedia Properties",0x10);
    ExitProcess(result<0 ? 1 : 0);
}
