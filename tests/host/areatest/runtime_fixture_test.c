/* Execute the actual authored fixture procedures with an independent USER
 * transport double; omitted events must fail. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define W32API
typedef uint32_t DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef unsigned UINT;
typedef intptr_t LPARAM;
typedef uintptr_t WPARAM;
static DWORD failed;
static const char *mode_name;
static unsigned missing,quit_flag,event_index,allocated;
static char *append(char *out,size_t cap,const char *text) {size_t n=strlen(out);snprintf(out+n,cap-n,"%s",text);return out;}
static char *append_number(char *out,size_t cap,DWORD n) {char text[16];snprintf(text,sizeof(text),"%u",n);return append(out,cap,text);}
static void stderr_line(const char *text) {(void)text;}
static void report(unsigned bit,unsigned step) {if(step)failed|=1u<<bit;}
static HANDLE GetModuleHandleA(const char *name) {(void)name;return (HANDLE)1;}
#if RTFM_MODE==13
static int sample(const char *name,const void *data,DWORD size,char *path,size_t cap) {
    assert(!strcmp(name,"clip.txt") && size==17 && !memcmp(data,"Clipboard file 42",17));
    snprintf(path,cap,"C:\\Temp\\RTFM42\\clip.txt");return 1;
}
#endif
#define RTFM_HOST 1
#include "../../../src/probes/win32_rtfm/runtime.inc"
uint16_t RegisterClassA(const runtime_class *c) {assert(c->proc && c->name);return 1;}
HANDLE CreateWindowExA(DWORD ex,const char *c,const char *title,DWORD style,int x,int y,int w,int h,HANDLE parent,HANDLE menu,HANDLE instance,void *p) {
    (void)ex;(void)title;(void)style;(void)x;(void)y;(void)w;(void)h;(void)parent;(void)menu;(void)instance;(void)p;
    static uintptr_t next=20;assert(c);return (HANDLE)++next;
}
BOOL DestroyWindow(HANDLE h) {assert(h);return 1;}
BOOL ShowWindow(HANDLE h,int show) {(void)show;assert(h);return 1;}
intptr_t DefWindowProcA(HANDLE h,UINT m,WPARAM w,LPARAM l) {(void)h;(void)m;(void)w;(void)l;return 0;}
void PostQuitMessage(int result) {assert(!result);quit_flag=1;}
uintptr_t SetTimer(HANDLE h,uintptr_t id,UINT ms,void *proc) {assert(h && ms<=45000 && !proc);return id;}
BOOL KillTimer(HANDLE h,uintptr_t id) {assert(h && id);return 1;}
BOOL TranslateMessage(const runtime_message *m) {(void)m;return 1;}
#if RTFM_MODE==15
BOOL GetWindowRect(HANDLE h,void *out) {
    assert(h==runtime_frame);int *r=out;r[0]=180;r[1]=140;
    r[2]=r[0]+(event_index==2 ? 220+(missing==3):460+(missing==4));
    r[3]=r[1]+(event_index==2 ? 160:320);return 1;
}
BOOL GetMessageA(runtime_message *m,HANDLE h,UINT a,UINT b) {
    assert(!h && !a && !b);if(quit_flag)return 0;memset(m,0,sizeof(*m));m->window=runtime_frame;
    static int bounds[10];
    unsigned k=event_index++;
    if(k==0) {m->message=0x24;m->lp=(intptr_t)bounds;if(missing==1)m->message=0;}
    else if(k<3) {m->message=5;if(missing==2)m->message=0;}
    else m->message=0x10;
    return 1;
}
intptr_t DispatchMessageA(const runtime_message *m) {
    intptr_t result=runtime_window(m->window,m->message,m->wp,m->lp);
    if(m->message==0x24) {const int *p=(const int *)m->lp;assert(p[6]==220 && p[7]==160 && p[8]==460 && p[9]==320);}
    return result;
}
#elif RTFM_MODE==11
static HANDLE active;
intptr_t DefFrameProcA(HANDLE h,HANDLE client,UINT m,WPARAM w,LPARAM l) {(void)client;return DefWindowProcA(h,m,w,l);}
intptr_t DefMDIChildProcA(HANDLE h,UINT m,WPARAM w,LPARAM l) {return DefWindowProcA(h,m,w,l);}
HANDLE CreateMDIWindowA(const char *c,const char *title,DWORD style,int x,int y,int w,int h,HANDLE parent,HANDLE instance,LPARAM param) {
    (void)param;active=CreateWindowExA(0,c,title,style,x,y,w,h,parent,0,instance,0);return active;
}
BOOL SetForegroundWindow(HANDLE h) {assert(h);return 1;}
intptr_t SendMessageA(HANDLE h,UINT m,WPARAM w,LPARAM l) {(void)h;(void)w;(void)l;assert(m==0x229);return (intptr_t)active;}
BOOL TranslateMDISysAccel(HANDLE h,runtime_message *m) {
    assert(h);
    if(m->message==0x100 && m->wp==0x75) {if(missing!=1)active=(HANDLE)100;return 1;}
    if(m->message==0x100 && m->wp==0x73) {if(missing!=2)mdi_child(active,0x10,0,0);return 1;}
    return 0;
}
BOOL GetMessageA(runtime_message *m,HANDLE h,UINT a,UINT b) {
    assert(!h && !a && !b);if(quit_flag)return 0;memset(m,0,sizeof(*m));m->window=runtime_frame;
    switch(event_index++) {
    case 0:m->message=0x117;m->wp=42;m->lp=1u<<16;break;
    case 1:m->message=0x117;m->wp=43;m->lp=1u<<16;m->window=active;break;
    case 2:m->message=0x100;m->wp=0x75;break;
    case 3:m->message=0x100;m->wp=0x73;break;
    case 4:m->message=6;m->wp=1;m->window=mdi_peer;break;
    default:m->message=0x10;break;
    } return 1;
}
intptr_t DispatchMessageA(const runtime_message *m) {
    if(m->message==0x117 && m->window==active) {if(missing!=3)return mdi_child(m->window,m->message,m->wp,m->lp);return 0;}
    if(m->message==0x117 && m->window==runtime_frame && missing==4)return 0;
    if(m->message==6 && missing==5)return 0;
    return runtime_window(m->window,m->message,m->wp,m->lp);
}
#elif RTFM_MODE==12
BOOL Shell_NotifyIconA(DWORD op,void *data) {runtime_notify *n=data;assert(n->id==42 && op<=2);return 1;}
HANDLE LoadIconA(HANDLE instance,const char *name) {assert(!instance && (uintptr_t)name==32512);return (HANDLE)55;}
BOOL FlashWindow(HANDLE h,BOOL on) {assert(h);(void)on;return 0;}
HANDLE CreatePopupMenu(void) {return (HANDLE)77;}
BOOL AppendMenuA(HANDLE h,UINT f,uintptr_t id,const char *s) {assert(h && !f && id==1 && s);return 1;}
BOOL TrackPopupMenu(HANDLE menu,UINT f,int x,int y,int reserved,HANDLE owner,const void *r) {
    assert(menu && !f && x==42 && y==43 && !reserved && owner && !r);
    if(missing!=3)runtime_window(owner,0x117,(WPARAM)menu,0);return 0;
}
BOOL DestroyMenu(HANDLE h) {assert(h);return 1;}
BOOL GetCursorPos(void *p) {int *v=p;v[0]=42;v[1]=43;return 1;}
BOOL GetMessageA(runtime_message *m,HANDLE h,UINT a,UINT b) {
    assert(!h && !a && !b);if(quit_flag)return 0;memset(m,0,sizeof(*m));m->window=runtime_frame;
    unsigned i=event_index++;
    if(i<2) {m->message=0x8001;m->wp=42;m->lp=i==0 ? 0x202:0x205;if(missing==i+1)m->message=0;}
    else m->message=0x10;
    return 1;
}
intptr_t DispatchMessageA(const runtime_message *m) {return runtime_window(m->window,m->message,m->wp,m->lp);}
#elif RTFM_MODE==13
static struct {unsigned format;HANDLE handle;} blocks[32];static unsigned block_count;
static HANDLE alloc(unsigned n) {void *p=calloc(1,n?n:1);assert(p);allocated++;return p;}
HANDLE GlobalAlloc(UINT flags,DWORD bytes) {assert(flags==0x42);return alloc(bytes);}
HANDLE GlobalFree(HANDLE h) {if(h){assert(allocated);allocated--;free(h);}return NULL;}
void *GlobalLock(HANDLE h) {return h;}
BOOL GlobalUnlock(HANDLE h) {assert(h);return 1;}
BOOL OpenClipboard(HANDLE h) {assert(h);return 1;}
BOOL CloseClipboard(void) {return 1;}
BOOL EmptyClipboard(void) {
    for(unsigned i=0;i<block_count;i++) {
        if(blocks[i].format==0x200)continue;
        if(blocks[i].format==3 && blocks[i].handle) {
            struct {int mode,x,y;HANDLE metafile;} *p=blocks[i].handle;
            GlobalFree(p->metafile);
        }
        GlobalFree(blocks[i].handle);
    }
    block_count=0;runtime_window(runtime_frame,0x307,0,0);return 1;
}
HANDLE SetClipboardData(UINT format,HANDLE h) {assert(block_count<32);blocks[block_count].format=format;blocks[block_count++].handle=h;return h;}
UINT RegisterClipboardFormatA(const char *s) {assert(!strcmp(s,"CiukiOS.Area.Formats"));return 0xc001;}
HANDLE CreateDIBSection(HANDLE dc,const void *info,UINT usage,void **pixels,HANDLE section,DWORD off) {
    assert(!dc && info && !usage && !section && !off);*pixels=alloc(16);return *pixels;
}
BOOL DeleteObject(HANDLE h) {GlobalFree(h);return 1;}
HANDLE CreatePalette(const void *p) {assert(p);return alloc(1);}
HANDLE CreateMetaFileA(const char *s) {assert(!s);return alloc(1);}
HANDLE CloseMetaFile(HANDLE h) {return h;}
BOOL DeleteMetaFile(HANDLE h) {GlobalFree(h);return 1;}
BOOL Rectangle(HANDLE dc,int x,int y,int w,int h) {assert(dc && !x && !y && w==20 && h==20);return 1;}
BOOL GetMessageA(runtime_message *m,HANDLE h,UINT a,UINT b) {
    assert(!h && !a && !b);if(quit_flag)return 0;memset(m,0,sizeof(*m));m->window=runtime_frame;
    if(!event_index++ && !missing) {m->message=0x305;m->wp=7;}else m->message=0x10;return 1;
}
intptr_t DispatchMessageA(const runtime_message *m) {return runtime_window(m->window,m->message,m->wp,m->lp);}
#endif
int main(int argc,char **argv) {
    assert(argc==2);missing=(unsigned)atoi(argv[1]);run();
    assert(!allocated);assert(missing ? failed!=0:failed==0);
    printf("PASS runtime fixture %u omitted=%u verdict=%08x\n",RTFM_MODE,missing,failed);
}
