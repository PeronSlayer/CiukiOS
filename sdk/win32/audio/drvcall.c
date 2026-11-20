/* fx-gap61 w32r4: DriverCallback, the notification an installable driver
 * sends its client (Wine 10.0 dlls/winmm/driver.c). Its own unit: the
 * installable-driver table (drivers.c) is also linked by the Control Panel
 * host fixtures, which model only module loading.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/base.h>
#ifndef W32_HOST_MODEL
#define IMPORT __declspec(dllimport)
#else
#define IMPORT
#endif
IMPORT void *W32API GetModuleHandleA(const char *);
IMPORT void *W32API GetProcAddress(void *,const char *);
IMPORT int W32API SetEvent(void *);
/* DCB_NULL notifies nobody and answers FALSE; DCB_WINDOW posts (hDev, dwParam1) to the
 * window, DCB_TASK to the thread; DCB_FUNCTION calls the procedure with
 * (hDev, msg, dwUser, dwParam1, dwParam2) and answers TRUE; DCB_EVENT sets
 * the event. Any other type is FALSE. USER is bound at first use, as the
 * rest of WinMM binds it. */
typedef int (W32API *post_fn)(uintptr_t,uint32_t,uintptr_t,intptr_t);
static post_fn user_entry(const char *name)
{void *user=GetModuleHandleA("user32.dll");return user ? (post_fn)GetProcAddress(user,name) : NULL;}
int W32API DriverCallback(uintptr_t callback,uint32_t flags,uintptr_t device,uint32_t message,
                          uintptr_t user,uintptr_t p1,uintptr_t p2)
{
    if(!callback)return 0;
    switch(flags&7u) {
    case 1: {post_fn post=user_entry("PostMessageA");return post ? post(callback,message,device,(intptr_t)p1)!=0 : 0;}
    case 2: {post_fn post=user_entry("PostThreadMessageA");return post ? post(callback,message,device,(intptr_t)p1)!=0 : 0;}
    case 3: {typedef void (W32API *function)(uintptr_t,uint32_t,uintptr_t,uintptr_t,uintptr_t);
             ((function)callback)(device,message,user,p1,p2);return 1;}
    case 5: return SetEvent((void *)callback)!=0;
    default: return 0; /* DCB_NULL and unknown types */
    }
}
