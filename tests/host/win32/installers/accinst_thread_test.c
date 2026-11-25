/* Schedule the wizard's sender after EndDialog returned, as on the real
 * preemptive kernel. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#define entry accinst_entry
#include "../../../win32/fixtures/installers/dlgthread.c"
#undef entry
static DWORD (W32API *pending_worker)(void *);
static char report_bytes[16];
static DWORD exit_code=99;
char *W32API GetCommandLineA(void) { return "dlgthread.exe"; }
void W32API ExitProcess(DWORD code) { exit_code=code; }
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *a,DWORD n,DWORD (W32API *fn)(void *),void *p,DWORD flags,DWORD *id) {
    (void)a;(void)n;(void)p;(void)flags;(void)id;pending_worker=fn;return (HANDLE)7;
}
DWORD W32API WaitForSingleObject(HANDLE h,DWORD ms) {
    assert(h==(HANDLE)7 && ms==60000 && pending_worker);pending_worker(0);pending_worker=0;return 0;
}
BOOL W32API CloseHandle(HANDLE h) { assert(h==(HANDLE)7 || h==(HANDLE)8);return 1; }
HANDLE W32API CreateFileA(const char *name,DWORD access,DWORD share,SECURITY_ATTRIBUTES *sa,DWORD create,DWORD attrs,HANDLE t) {
    (void)access;(void)share;(void)sa;(void)create;(void)attrs;(void)t;
    return strstr(name,"DLGTHREAD.TXT") ? (HANDLE)8 : K32_INVALID;
}
BOOL W32API WriteFile(HANDLE h,const void *data,DWORD n,DWORD *done,OVERLAPPED *ov) {
    (void)ov;assert(h==(HANDLE)8 && n==8);memcpy(report_bytes,data,n);*done=n;return 1;
}
HWND W32API CreateDialogIndirectParamA(HANDLE a,const DLGTEMPLATE *t,HWND p,DLGPROC fn,LPARAM v) {
    (void)a;(void)t;(void)p;(void)fn;(void)v;return (HWND)2;
}
intptr_t W32API DialogBoxIndirectParamA(HANDLE a,const DLGTEMPLATE *t,HWND p,DLGPROC fn,LPARAM v) {
    (void)a;(void)t;(void)p;(void)v;fn((HWND)1,WM_INITDIALOG,0,0);return 7;
}
LRESULT W32API SendMessageA(HWND h,UINT m,WPARAM w,LPARAM l) {
    return h==(HWND)1 ? outer_proc(h,m,w,l) : inner_proc(h,m,w,l);
}
BOOL W32API DestroyWindow(HWND h) { assert(h==(HWND)2);return 1; }
BOOL W32API EndDialog(HWND h,intptr_t result) { assert(h==(HWND)1 && result==7);return 1; }
int main(void) {
    accinst_entry();assert(exit_code==0 && !pending_worker && !memcmp(report_bytes,"OK 7 1\r\n",8));
    puts("PASS wizard report waits for the synchronous sender's completion");
}
