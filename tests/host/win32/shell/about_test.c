/* fx-aboutui: shell32 ShellAboutA/W forward to USER's private request and return TRUE/FALSE
 * (Microsoft ShellAboutW: "TRUE if successful; otherwise, FALSE"); hIcon is passed on.
 * SPDX-License-Identifier: MIT */
#include <w32/user32.h>
#include <w32/shell.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
extern int W32API ShellAboutA(HWND,const char *,const char *,HICON);
extern int W32API ShellAboutW(HWND,const WCHAR *,const WCHAR *,HICON);
static HWND seen_window;static const void *seen_app,*seen_other;static int wide_calls,ansi_calls,result;
static HICON seen_icon;
BOOL W32API CiukiShellAboutA(HWND h,const char *app,const char *other,HICON icon){seen_window=h;seen_app=app;seen_other=other;seen_icon=icon;ansi_calls++;return result;}
BOOL W32API CiukiShellAboutW(HWND h,const WCHAR *app,const WCHAR *other,HICON icon){seen_window=h;seen_app=app;seen_other=other;seen_icon=icon;wide_calls++;return result;}
int main(void){
    const WCHAR wide[]={'W',0};
    HWND window=(HWND)(uintptr_t)0x1234;
    result=1;
    assert(ShellAboutA(window,"App#x","Other",(HICON)(uintptr_t)0x55)==1 && seen_window==window &&
           seen_app && !strcmp(seen_app,"App#x") && !strcmp(seen_other,"Other") && ansi_calls==1 && !wide_calls && seen_icon==(HICON)(uintptr_t)0x55);   /* hIcon is passed through */
    assert(ShellAboutA(0,0,0,0)==1 && !seen_window && !seen_app && !seen_other);
    assert(ShellAboutW(window,wide,wide,0)==1 && seen_app==wide && seen_other==wide && wide_calls==1 && ansi_calls==2 && !seen_icon);
    assert(ShellAboutW(window,wide,0,(HICON)(uintptr_t)0x66)==1 && seen_icon==(HICON)(uintptr_t)0x66);
    result=5;   /* any non-zero success is a plain TRUE */
    assert(ShellAboutA(window,"a","b",0)==1 && ShellAboutW(window,wide,0,0)==1);
    result=0;
    assert(ShellAboutA(window,"a","b",0)==0 && ShellAboutW(window,wide,0,0)==0);
    puts("PASS fx-aboutui shell32 ShellAboutA/W forwarding and TRUE/FALSE result");
    return 0;
}
