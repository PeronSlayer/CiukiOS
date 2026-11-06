/* Unreachable native USER endpoints in the CRT-only execution oracle.
 * The separate production USER replay exercises these services.
 * SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <w32/controls.h>
BOOL W32API GetClassInfoA(HINSTANCE i,const char *n,WNDCLASSA *c){(void)i;(void)n;(void)c;abort();}
LONG W32API GetWindowLongA(HWND h,int i){(void)h;(void)i;abort();}
LRESULT W32API SendMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;abort();}
BOOL W32API PostMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;abort();}
LRESULT W32API CallWindowProcA(WNDPROC p,HWND h,UINT m,WPARAM w,LPARAM l){(void)p;(void)h;(void)m;(void)w;(void)l;abort();}
LRESULT W32API DispatchMessageA(const MSG *m){(void)m;abort();}
BOOL W32API PeekMessageA(MSG *m,HWND h,UINT f,UINT l,UINT r){(void)m;(void)h;(void)f;(void)l;(void)r;abort();}
BOOL W32API GetMessageA(MSG *m,HWND h,UINT f,UINT l){(void)m;(void)h;(void)f;(void)l;abort();}
DWORD W32API GetLastError(void){abort();}
HANDLE W32API GetModuleHandleA(const char *m){(void)m;abort();}
HANDLE W32API LoadLibraryA(const char *m){(void)m;abort();}
void *W32API GetProcAddress(HANDLE m,const char *n){(void)m;(void)n;abort();}
