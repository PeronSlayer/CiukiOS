/* Authored indexed fullscreen acceptance peer. Only the runner supplies input.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "scene.h"
#define IMPORT __declspec(dllimport)
#define API W32API
typedef intptr_t(API *PROC)(uintptr_t,DWORD,uintptr_t,intptr_t);
struct window_class {
  DWORD style; PROC procedure; int class_bytes,window_bytes;
  void *instance,*icon,*cursor,*brush; const char *menu,*name;
};
struct message { uintptr_t hwnd; DWORD message; uintptr_t wparam; intptr_t lparam; DWORD time; POINT point; };
IMPORT uint16_t API RegisterClassA(const struct window_class *);
IMPORT uintptr_t API CreateWindowExA(DWORD,const char *,const char *,DWORD,int,int,int,int,uintptr_t,void *,void *,void *);
IMPORT intptr_t API DefWindowProcA(uintptr_t,DWORD,uintptr_t,intptr_t);
IMPORT BOOL API DestroyWindow(uintptr_t);
IMPORT BOOL API PeekMessageA(struct message *,uintptr_t,DWORD,DWORD,DWORD);
IMPORT intptr_t API DispatchMessageA(const struct message *);
IMPORT void API Sleep(DWORD);
IMPORT DWORD API GetTickCount(void);
IMPORT const char *API GetCommandLineA(void);
IMPORT void API ExitProcess(DWORD);
static DWORD inactive,active,space,finish;
static void record(const char *event,DWORD round) {
  char text[120]; DWORD n=0;
  const char *prefix="[dd8] "; while (*prefix) text[n++]=*prefix++;
  while (*event) text[n++]=*event++;
  text[n++]=' '; text[n++]='r'; text[n++]='o'; text[n++]='u'; text[n++]='n'; text[n++]='d'; text[n++]='=';
  if (round>=10) text[n++]=(char)('0'+round/10);
  text[n++]=(char)('0'+round%10);
  unsigned result;
  __asm__ volatile("int $0x80":"=a"(result):"a"(2),"b"(text),"c"(n):"memory","cc");
}
#define CHECK(e) do { if (!(e)) { record("FAIL",__LINE__); ExitProcess(1); } } while (0)
static intptr_t API procedure(uintptr_t h,DWORD m,uintptr_t w,intptr_t l) {
  if (m==28) { if (w) active++; else inactive++; }
  if (m==0x100 && w==32) space++;
  if (m==0x100 && w==27) finish=1;
  return DefWindowProcA(h,m,w,l);
}
void API entry(void) {
  const char *cmd=GetCommandLineA(); BOOL large=0;
  for (DWORD i=0;cmd[i];i++) if (cmd[i]=='6' && cmd[i+1]=='4' && cmd[i+2]=='0') large=1;
  struct window_class c={.procedure=procedure,.name="CiukiIndexedDDraw"};
  CHECK(RegisterClassA(&c));
  uintptr_t hwnd=CreateWindowExA(0,c.name,"CiukiOS indexed DirectDraw",0x10cf0000,32,32,640,480,0,0,0,0);
  CHECK(hwnd);
  struct dd8_scene s;
  CHECK(dd8_open(&s,hwnd,large?640:320,large?480:200,large?7:1)==0);
  DWORD round=0,deadline=GetTickCount()+300000,loss_active=0;
  BOOL cycling=0,lost=0;
  record("initial",0);
  while (!finish && (int32_t)(GetTickCount()-deadline)<0) {
    struct message m;
    while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
    if (space && !cycling) {
      CHECK(dd8_cycle(&s,1)==0); cycling=1; record("cycled",0);
    }
    if (!lost && DD8_LOST(s.primary)==DDERR_SURFACELOST) {
      CHECK(cycling && round<10 && inactive>round);
      CHECK(dd8_loss(&s)==0); lost=1; loss_active=active; record("lost",round+1);
    }
    if (lost && active>loss_active) {
      int restored=dd8_restore(&s);
      CHECK(restored==0 || restored==-1);
      if (!restored) { lost=0; round++; record("restored",round); }
    }
    Sleep(5);
  }
  CHECK(finish && cycling && round==10 && !lost && inactive>=10);
  CHECK(dd8_close(&s)==0);
  CHECK(DestroyWindow(hwnd));
  record("done",round);
  ExitProcess(0);
}
