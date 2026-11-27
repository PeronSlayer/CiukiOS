/* SPDX-License-Identifier: MIT -- Win32 Personal folder reads the native target. */
#include "../../../sdk/win32/shell/folders.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static const char *record="/mnt/d/Documenti caff\xc3\xa8\n";
static DWORD error;
void *w32_copy(void *out,const void *in,uint32_t n) { return memcpy(out,in,n); }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
void W32API SetLastError(DWORD e) { error=e; }
DWORD W32API GetLastError(void) { return error; }
DWORD W32API GetEnvironmentVariableA(const char *key,char *out,DWORD cap)
{
    const char *value=!strcmp(key,"CIUKI_SETTINGS") ? "/Windows/Profiles/u1/desktop.cfg" :
        !strcmp(key,"USERPROFILE") ? "C:\\Windows\\Profiles\\u1" : "";
    size_t n=strlen(value); if (n>=cap) return (DWORD)n+1;
    memcpy(out,value,n+1); return (DWORD)n;
}
HANDLE W32API CreateFileW(const WCHAR *path,DWORD access,DWORD share,SECURITY_ATTRIBUTES *sa,DWORD creation,DWORD flags,HANDLE template)
{
    (void)sa; (void)flags; (void)template; assert(access==0x80000000u && share==7 && creation==3);
    const char expected[]="C:\\Windows\\Profiles\\u1\\documents.target";
    for (unsigned i=0;i<sizeof(expected);i++) assert(path[i]==(unsigned char)expected[i]);
    return (HANDLE)(uintptr_t)123;
}
BOOL W32API ReadFile(HANDLE h,void *out,DWORD cap,DWORD *used,OVERLAPPED *overlapped)
{ (void)overlapped; assert(h==(HANDLE)(uintptr_t)123); *used=(DWORD)strlen(record); assert(*used<cap); memcpy(out,record,*used); return 1; }
BOOL W32API CloseHandle(HANDLE h) { assert(h==(HANDLE)(uintptr_t)123); return 1; }
int W32API WideCharToMultiByte(DWORD cp,DWORD flags,const WCHAR *in,int n,char *out,int cap,const char *def,BOOL *used)
{
    (void)flags; (void)def; assert(cp==1252 && n>0 && n<=cap); *used=0;
    for (int i=0;i<n;i++) { if (in[i]>255) { *used=1; out[i]='?'; } else out[i]=(char)in[i]; }
    return n;
}
LONG W32API RegOpenKeyExA(DWORD root,const char *key,DWORD options,DWORD access,DWORD *h)
{ (void)root;(void)key;(void)options;(void)access;(void)h; return 2; }
LONG W32API RegQueryValueExA(DWORD h,const char *name,void *r,DWORD *type,void *out,DWORD *n)
{ (void)h;(void)name;(void)r;(void)type;(void)out;(void)n; return 2; }
LONG W32API RegCloseKey(DWORD h) { (void)h; return 0; }
BOOL W32API CreateDirectoryA(const char *path,SECURITY_ATTRIBUTES *sa) { (void)path;(void)sa; return 1; }
DWORD W32API GetFileAttributesA(const char *path) { (void)path; return 16; }
BOOL W32API CreateDirectoryW(const WCHAR *path,SECURITY_ATTRIBUTES *sa)
{ (void)sa;assert(path && path[1]==':');SetLastError(183);return 0; }
DWORD W32API GetFileAttributesW(const WCHAR *path) { (void)path; return 16; }
int W32API MultiByteToWideChar(DWORD cp,DWORD flags,const char *in,int n,WCHAR *out,int cap)
{
    (void)flags;assert(cp==1252);int count=n<0 ? (int)strlen(in)+1 : n;assert(count<=cap);
    for(int i=0;i<count;i++)out[i]=(unsigned char)in[i];return count;
}
int main(void)
{
    char out[260]; assert(SHGetSpecialFolderPathA(0,out,5,0));
    assert(!strcmp(out,"d:\\Documenti caff\xe8"));
    record="invalid\n"; assert(SHGetSpecialFolderPathA(0,out,5,0));
    assert(!strcmp(out,"C:\\Windows\\Profiles\\u1\\Documents"));
    record="/Documents\n"; assert(SHGetSpecialFolderPathA(0,out,5,0) && !strcmp(out,"C:\\Documents"));
    record="/Documents/\xce\xa9\n";WCHAR wide[260];
    assert(SHGetSpecialFolderPathW(0,wide,5,1) && wide[13]==0x3a9 && !wide[14]);
    assert(!SHGetSpecialFolderPathA(0,out,5,0) && GetLastError()==1113);
    puts("PASS S02 Win32: CSIDL_PERSONAL uses the native per-profile target, removable drive and UTF-8/ANSI conversion, corrupt-record fallback");
    return 0;
}
