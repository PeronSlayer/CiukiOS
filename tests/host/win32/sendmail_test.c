/* SPDX-License-Identifier: MIT -- actual helper, mocked Win32 and MAPI DLL. */
#include "sendmail_private.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned char manifest[9000];
static DWORD manifest_size,last_error;
static unsigned manifest_live,deleted,loads,unloads,calls,allocations,open_handles,reg_handles;
static unsigned fail_alloc,alloc_call,fail_read,read_call,fail_close,fail_delete,fail_load,no_export,no_default,no_dll,expand_dll,personal_default;
static DWORD mapi_result,attributes_error;
static struct {unsigned live,node,offset;} fds[16];
static const char *native_name="/system/settings/selection-17.dat";
static const char *dos_name="C:\\system\\settings\\selection-17.dat";
static const char *const attachment_paths[]={"C:\\work\\a.txt","D:\\word notes.bin","A:\\caf\xe9.txt"};
static const unsigned char attachment_data[][5]={{'f','i','r','s','t'},{0,255,1,2,3},{'t','h','i','r','d'}};
static unsigned expected_files;
static void put32(unsigned char *p,DWORD n) { for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(n>>(8*i)); }
static void selection(const char *const *paths,unsigned count)
{
    memcpy(manifest,"CIUKSEL1",8);put32(manifest+8,count);manifest_size=12;
    for(unsigned i=0;i<count;i++) { unsigned n=(unsigned)strlen(paths[i]);put32(manifest+manifest_size,n);manifest_size+=4;memcpy(manifest+manifest_size,paths[i],n);manifest_size+=n; }
    expected_files=count;
}
static void reset(void)
{
    assert(!allocations && !open_handles && !reg_handles && loads==unloads);
    memset(fds,0,sizeof(fds));last_error=0;manifest_live=1;deleted=loads=unloads=calls=0;
    fail_alloc=alloc_call=fail_read=read_call=fail_close=fail_delete=fail_load=no_export=no_default=no_dll=expand_dll=personal_default=0;mapi_result=attributes_error=0;
    const char *paths[]={"/work/a.txt","/mnt/d/word notes.bin","/mnt/a/caf\xc3\xa9.txt"};selection(paths,3);
}
DWORD W32API GetLastError(void) { return last_error; }
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE heap,DWORD flags,DWORD bytes)
{ assert(heap==(HANDLE)1);if(fail_alloc && ++alloc_call==fail_alloc)return 0;void *p=flags&8?calloc(1,bytes):malloc(bytes);assert(p);allocations++;return p; }
BOOL W32API HeapFree(HANDLE heap,DWORD flags,void *p)
{ assert(heap==(HANDLE)1 && !flags && p && allocations);free(p);allocations--;return 1; }
HANDLE W32API CreateFileA(const char *path,DWORD access,DWORD share,SECURITY_ATTRIBUTES *security,DWORD create,DWORD flags,HANDLE template)
{
    assert(access==0x80000000u && share==1 && !security && create==3 && !flags && !template);
    unsigned node=0;if(!strcmp(path,dos_name) && manifest_live)node=1;
    for(unsigned i=0;i<3;i++)if(!strcmp(path,attachment_paths[i]))node=i+2;
    if(!node) { last_error=2;return K32_INVALID; }
    for(unsigned i=1;i<16;i++)if(!fds[i].live) { fds[i].live=1;fds[i].node=node;fds[i].offset=0;open_handles++;return (HANDLE)(uintptr_t)i; }
    assert(0);return K32_INVALID;
}
DWORD W32API GetFileSize(HANDLE h,DWORD *high)
{ unsigned n=(unsigned)(uintptr_t)h;assert(n<16 && fds[n].live);*high=0;return fds[n].node==1?manifest_size:5; }
BOOL W32API ReadFile(HANDLE h,void *out,DWORD cap,DWORD *got,OVERLAPPED *overlap)
{
    unsigned n=(unsigned)(uintptr_t)h;assert(n<16 && fds[n].live && !overlap);*got=0;
    if(fail_read && ++read_call==fail_read) { last_error=30;return 0; }
    const unsigned char *data=fds[n].node==1?manifest:attachment_data[fds[n].node-2];unsigned length=fds[n].node==1?manifest_size:5;
    unsigned left=length-fds[n].offset;if(cap>left)cap=left;if(cap>3)cap=3;memcpy(out,data+fds[n].offset,cap);fds[n].offset+=cap;*got=cap;return 1;
}
BOOL W32API CloseHandle(HANDLE h)
{
    unsigned n=(unsigned)(uintptr_t)h;assert(n<16 && fds[n].live && open_handles);fds[n].live=0;open_handles--;
    if(fail_close) { fail_close=0;last_error=6;return 0; }return 1;
}
BOOL W32API DeleteFileA(const char *path)
{ assert(!strcmp(path,dos_name));deleted++;if(fail_delete) { last_error=5;return 0; }if(!manifest_live) { last_error=2;return 0; }manifest_live=0;return 1; }
DWORD W32API GetFileAttributesA(const char *path)
{
    if(attributes_error) { last_error=attributes_error;return 0xffffffffu; }
    for(unsigned i=0;i<3;i++)if(!strcmp(path,attachment_paths[i]))return 0;
    if(!strcmp(path,"C:\\work"))return 16;last_error=2;return 0xffffffffu;
}
LONG W32API RegOpenKeyExA(DWORD root,const char *key,DWORD reserved,DWORD access,DWORD *handle)
{
    assert(!reserved && access==0x20019);
    if(!strcmp(key,"Software\\Clients\\Mail")) {
        if(no_default || (root==0x80000001u && !personal_default))return 2;
        *handle=root==0x80000001u?10:11;reg_handles++;return 0;
    }
    if(!strcmp(key,personal_default?"Software\\Clients\\Mail\\Personal Mail":"Software\\Clients\\Mail\\Installed Mail") && root==0x80000002u && !no_dll) {
        *handle=12;reg_handles++;return 0;
    }
    return 2;
}
LONG W32API RegQueryValueExA(DWORD handle,const char *value,DWORD *reserved,DWORD *type,void *out,DWORD *bytes)
{
    assert(!reserved && reg_handles);const char *text;
    if(handle==10 || handle==11) { assert(!value[0]);text=personal_default?"Personal Mail":"Installed Mail";*type=1; }
    else { assert(handle==12 && !strcmp(value,"DLLPath"));text=expand_dll?"%MAILROOT%\\mapi.dll":"D:\\Mail\\mapi.dll";*type=expand_dll?2:1; }
    unsigned n=(unsigned)strlen(text)+1;if(*bytes<n)return 234;memcpy(out,text,n);*bytes=n;return 0;
}
LONG W32API RegCloseKey(DWORD key) { assert(key>=10 && key<=12 && reg_handles);reg_handles--;return 0; }
DWORD W32API ExpandEnvironmentStringsA(const char *source,char *out,DWORD cap)
{ assert(!strcmp(source,"%MAILROOT%\\mapi.dll"));const char text[]="D:\\Mail\\mapi.dll";if(cap>=sizeof(text))memcpy(out,text,sizeof(text));return sizeof(text); }
int W32API WideCharToMultiByte(DWORD cp,DWORD flags,const WCHAR *wide,int n,char *out,int cap,const char *fallback,BOOL *lossy)
{
    assert(!cp && flags==0x400 && !fallback && n>0 && cap>=n);*lossy=0;
    for(int i=0;i<n;i++) { if(wide[i]>255) { out[i]='?';*lossy=1; }else out[i]=(char)wide[i]; }return n;
}
HANDLE W32API LoadLibraryA(const char *path)
{ assert(!strcmp(path,"D:\\Mail\\mapi.dll"));if(fail_load) { last_error=193;return 0; }loads++;return (HANDLE)20; }
BOOL W32API FreeLibrary(HANDLE module) { assert(module==(HANDLE)20);unloads++;return 1; }
static DWORD W32API mapi_send(uintptr_t session,uintptr_t ui,struct sm_mapi_message *message,DWORD flags,DWORD reserved)
{
    assert(!session && !ui && flags==(SM_MAPI_DIALOG|SM_MAPI_LOGON_UI) && !reserved);
    assert(!manifest_live && !message->ulReserved && !message->lpszMessageType && !message->lpszDateReceived && !message->lpszConversationID && !message->flFlags);
    assert(!message->lpOriginator && !message->nRecipCount && !message->lpRecips && message->nFileCount==expected_files);
    for(unsigned i=0;i<expected_files;i++) {
        struct sm_mapi_file *file=&message->lpFiles[i];assert(!file->ulReserved && !file->flFlags && file->nPosition==0xffffffffu && !file->lpFileType);
        assert(!strcmp(file->lpszPathName,attachment_paths[i]));assert(!strcmp(file->lpszFileName,strrchr(attachment_paths[i],'\\')+1));
        HANDLE fd=CreateFileA(file->lpszPathName,0x80000000u,1,0,3,0,0);assert(fd!=K32_INVALID);
        unsigned char bytes[5];DWORD at=0;while(at<5) { DWORD got=0;assert(ReadFile(fd,bytes+at,5-at,&got,0) && got);at+=got; }
        assert(!memcmp(bytes,attachment_data[i],5));assert(CloseHandle(fd));
    }
    calls++;return mapi_result;
}
void *W32API GetProcAddress(HANDLE module,const char *name)
{ assert(module==(HANDLE)20 && !strcmp(name,"MAPISendMail"));if(no_export) { last_error=127;return 0; }return (void *)mapi_send; }
static void run(DWORD expected,DWORD mapi)
{
    DWORD domain=99,result=sendmail_run(native_name,&domain);if(result!=expected)fprintf(stderr,"sendmail result=%u expected=%u domain=%u\n",result,expected,domain);
    assert(result==expected && domain==mapi);assert(!allocations && !open_handles && !reg_handles && loads==unloads);if(!fail_delete)assert(!manifest_live && deleted);
}
int main(void)
{
    reset();run(0,0);assert(calls==1);
    reset();personal_default=1;expand_dll=1;run(0,0);assert(calls==1);
    reset();mapi_result=1;run(1,1);assert(calls==1);
    reset();mapi_result=26;run(26,1);assert(calls==1 && strstr(sendmail_error(26,1),"does not support"));
    reset();mapi_result=11;run(11,1);assert(strstr(sendmail_error(11,1),"attachment"));
    reset();no_default=1;run(2,0);assert(!calls);
    reset();no_dll=1;run(126,0);assert(!calls);
    reset();fail_load=1;run(193,0);assert(!calls);
    reset();no_export=1;run(127,0);assert(!calls && strstr(sendmail_error(127,0),"does not export"));
    reset();attributes_error=5;run(5,0);assert(!calls);
    reset();fail_read=1;run(30,0);assert(!calls);
    reset();fail_close=1;run(6,0);assert(!calls);
    reset();fail_delete=1;run(5,0);assert(manifest_live && !calls);
    for(unsigned allocation=1;allocation<=4;allocation++) { reset();fail_alloc=allocation;run(8,0);assert(!calls); }
    reset();manifest[0]='!';run(13,0);
    reset();manifest_size=10;run(13,0);
    reset();put32(manifest+8,0);run(13,0);
    reset();put32(manifest+8,4097);run(13,0);
    reset();put32(manifest+12,0xffffffffu);run(13,0);
    reset();manifest[16]=0;run(13,0);
    reset();manifest[manifest_size++]=1;run(13,0);
    reset();const char *traversal[]={"/work/../a.txt"};selection(traversal,1);run(13,0);
    reset();const char *relative[]={"work/a.txt"};selection(relative,1);run(13,0);
    reset();const char *folder[]={"/work"};selection(folder,1);run(267,0);
    reset();const char *unicode[]={"/work/\xe4\xb8\xad.txt"};selection(unicode,1);run(1113,0);
    reset();DWORD domain=9;assert(sendmail_run("/work/a.txt",&domain)==87 && !deleted && !calls);manifest_live=0;
    /* fx-settings-save-2: Files writes the selection in the session's
     * personal directory; other shapes stay refused. */
    static const char *const refused[]={"/Windows/Profiles/../Settings/selection-1.dat","/Windows/Profiles//Settings/selection-1.dat",
        "/Windows/Profiles/u/Documents/selection-1.dat","/Windows/Profiles/u/Settings/x/selection-1.dat","/Windows/Profiles/u/Settings/selection-.dat"};
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++) { reset();assert(sendmail_run(refused[i],&domain)==87 && !deleted && !calls);manifest_live=0; }
    native_name="/Windows/Profiles/Ciuki User/Settings/selection-4.dat";dos_name="C:\\Windows\\Profiles\\Ciuki User\\Settings\\selection-4.dat";
    reset();run(0,0);assert(calls==1);
    puts("PASS Simple MAPI helper: PE32 records; HKCU/HKLM DLLPath and expansion; real multi-file descriptors/bytes; C:/D:/A: UTF-8-to-ACP paths; modal compose flags; cancellation, unsupported API, missing provider/export, I/O/allocation/validation/cleanup failures");return 0;
}
