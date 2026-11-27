/* WSH per-user options and bounded execution. Private host inclusion.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static LONG ciuki_timeout;
static BOOL ciuki_logo=TRUE,ciuki_save_options;
static WCHAR ciuki_engine[128];
/* fx-bc-net7: switches given on the command line win over a .wsh file's
 * [Options]; //H:host re-registers the default host, //? shows the usage,
 * //D and //X are accepted (no script debugger is registered, so scripts
 * run normally, as on a machine without one). */
enum { CIUKI_SET_TIMEOUT=1, CIUKI_SET_LOGO=2, CIUKI_SET_INTERACTIVE=4 };
static unsigned ciuki_explicit;
static int ciuki_default_host; /* 0 unchanged, 1 WScript, 2 CScript */
static BOOL ciuki_usage,ciuki_debug;
/* fx-bc-net7 round 4: //Job:id picks the job of a .wsf file (wsh_wsf.inc);
 * cscript //U writes redirected output as Unicode (UTF-16LE, host.c). */
static WCHAR ciuki_job[64];
#ifdef CIUKI_WSH_OPTIONS_HOST
static BOOL ciuki_unicode_output;
#else
BOOL ciuki_unicode_output;
#endif
#ifndef CIUKI_WSH_OPTIONS_HOST
static HANDLE ciuki_watch_stop;
static DWORD ciuki_watch_start;
#endif
static const WCHAR ciuki_options_key[]=L"Software\\Microsoft\\Windows Script Host\\Settings";
static HRESULT ciuki_timeout_set(LONG seconds)
{
    if(seconds<0||seconds>32767)return E_INVALIDARG;
    InterlockedExchange(&ciuki_timeout,seconds);
    return S_OK;
}
static BOOL ciuki_number(const WCHAR *text,LONG *out)
{
    if(!text||!*text)return FALSE;
    LONG value=0;
    for(;*text;text++) {
        if(*text<L'0'||*text>L'9')return FALSE;
        value=value*10+*text-L'0';if(value>32767)return FALSE;
    }
    *out=value;return TRUE;
}
static void ciuki_options_load(void)
{
    HKEY key;if(RegOpenKeyExW(HKEY_CURRENT_USER,ciuki_options_key,0,KEY_QUERY_VALUE,&key))return;
    const WCHAR *names[]={L"Timeout",L"Interactive",L"DisplayLogo"};
    for(unsigned i=0;i<3;i++) {
        DWORD type,value,bytes=sizeof(value);
        if(!RegQueryValueExW(key,names[i],NULL,&type,(BYTE*)&value,&bytes) && type==REG_DWORD && bytes==4) {
            if(i==0 && value<=32767)ciuki_timeout=(LONG)value;
            if(i==1)wshInteractive=value?VARIANT_TRUE:VARIANT_FALSE;
            if(i==2)ciuki_logo=value!=0;
        }
    }
    RegCloseKey(key);
}
static BOOL ciuki_options_save(void)
{
    HKEY key;DWORD disposition;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,ciuki_options_key,0,NULL,0,KEY_SET_VALUE,NULL,&key,&disposition))return FALSE;
    const WCHAR *names[]={L"Timeout",L"Interactive",L"DisplayLogo"};
    DWORD values[]={(DWORD)ciuki_timeout,wshInteractive!=VARIANT_FALSE,ciuki_logo};LONG error=0;
    for(unsigned i=0;i<3&&!error;i++)error=RegSetValueExW(key,names[i],0,REG_DWORD,(BYTE*)&values[i],sizeof(DWORD));
    RegCloseKey(key);return !error;
}
static BOOL ciuki_option(const WCHAR *prop)
{
    while(*prop==L'/'||*prop==L'-')prop++;
    if(!wcsicmp(prop,L"i"))wshInteractive=VARIANT_TRUE,ciuki_explicit|=CIUKI_SET_INTERACTIVE;
    else if(!wcsicmp(prop,L"b"))wshInteractive=VARIANT_FALSE,ciuki_explicit|=CIUKI_SET_INTERACTIVE;
    else if(!wcsicmp(prop,L"logo"))ciuki_logo=TRUE,ciuki_explicit|=CIUKI_SET_LOGO;
    else if(!wcsicmp(prop,L"nologo"))ciuki_logo=FALSE,ciuki_explicit|=CIUKI_SET_LOGO;
    else if(!wcsicmp(prop,L"s"))ciuki_save_options=TRUE;
    else if(!wcsicmp(prop,L"?"))ciuki_usage=TRUE;
    else if(!wcsicmp(prop,L"d")||!wcsicmp(prop,L"x"))ciuki_debug=TRUE;
    else if(!wcsicmp(prop,L"h:wscript"))ciuki_default_host=1;
    else if(!wcsicmp(prop,L"h:cscript"))ciuki_default_host=2;
#ifdef CSCRIPT_BUILD
    else if(!wcsicmp(prop,L"u"))ciuki_unicode_output=TRUE;
#endif
    else if((prop[0]==L'j'||prop[0]==L'J')&&(prop[1]==L'o'||prop[1]==L'O')&&(prop[2]==L'b'||prop[2]==L'B')&&prop[3]==L':'&&prop[4]) {
        size_t n=wcslen(prop+4);if(n>=ARRAY_SIZE(ciuki_job))return FALSE;
        memcpy(ciuki_job,prop+4,(n+1)*sizeof(WCHAR));
    }
    else if((prop[0]==L't'||prop[0]==L'T')&&prop[1]==L':') {
        LONG value;if(!ciuki_number(prop+2,&value))return FALSE;ciuki_timeout_set(value);ciuki_explicit|=CIUKI_SET_TIMEOUT;
    } else if((prop[0]==L'e'||prop[0]==L'E')&&prop[1]==L':'&&prop[2]) {
        size_t n=wcslen(prop+2);if(n>=ARRAY_SIZE(ciuki_engine))return FALSE;
        memcpy(ciuki_engine,prop+2,(n+1)*sizeof(WCHAR));
    } else return FALSE;
    return TRUE;
}
#ifndef CIUKI_WSH_OPTIONS_HOST
/* Host_get/put_Timeout are in host.c; keep the cross-unit interface private. */
LONG ciuki_wsh_get_timeout(void){return InterlockedCompareExchange(&ciuki_timeout,0,0);}
HRESULT ciuki_wsh_set_timeout(LONG value){return ciuki_timeout_set(value);}
static DWORD WINAPI ciuki_watchdog(void *unused)
{
    (void)unused;
    for(;;) {
        DWORD wait=WaitForSingleObject(ciuki_watch_stop,50);
        if(wait==WAIT_OBJECT_0)return 0;
        if(wait==WAIT_FAILED)ExitProcess(1);
        LONG seconds=ciuki_wsh_get_timeout();
        if(seconds>0 && GetTickCount()-ciuki_watch_start>=(DWORD)seconds*1000u) {
            static const char message[]="Windows Script Host: script execution time exceeded.\r\n";DWORD wrote;
            WriteFile(GetStdHandle(STD_ERROR_HANDLE),message,sizeof(message)-1,&wrote,NULL);
            /* A non-yielding ActiveScript engine must not defeat //T. */
            ExitProcess(1);
        }
    }
}
static HANDLE ciuki_watch_begin(void)
{
    ciuki_watch_stop=CreateEventW(NULL,TRUE,FALSE,NULL);if(!ciuki_watch_stop)return NULL;
    ciuki_watch_start=GetTickCount();HANDLE thread=CreateThread(NULL,0,ciuki_watchdog,NULL,0,NULL);
    if(!thread){CloseHandle(ciuki_watch_stop);ciuki_watch_stop=NULL;}return thread;
}
static void ciuki_watch_end(HANDLE thread)
{
    SetEvent(ciuki_watch_stop);WaitForSingleObject(thread,INFINITE);CloseHandle(thread);
    CloseHandle(ciuki_watch_stop);ciuki_watch_stop=NULL;
}
#endif
