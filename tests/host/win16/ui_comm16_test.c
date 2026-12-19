/* fx-win16beta: oracles for the Windows 3.x communications functions of comm16.c (USER.200-215, 245). A guest of
 * one selector (87h) with a model KERNEL global heap, a model COM driver behind the KERNEL32 serial calls (line
 * settings, queues, errors, modem lines, the events WaitCommEvent reports) and a recording PostMessageA. The
 * notifier thread's procedure is run on the test thread with a scripted event sequence. Expected values come from
 * the Windows 3.1 SDK (DCB16, COMSTAT, IE_ and CE_ codes, WM_COMMNOTIFY), Wine 10.0 user.exe16/comm.c and Windows 98
 * SE's COMM.DRV (GETMAXCOM, GETMAXLPT). SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SEL 0x87u
#define FAR(o) ((SEL<<16)|(uint32_t)(o))

static struct w16ui ui;static uint8_t memory[65536];static unsigned live;
static int read_guest(void *o,uint32_t p,void *out,uint32_t n){(void)o;if(p>>16!=SEL || n>65536u-(p&65535))return 0;memcpy(out,memory+(p&65535),n);return 1;}
static int write_guest(void *o,uint32_t p,const void *in,uint32_t n){(void)o;if(p>>16!=SEL || n>65536u-(p&65535))return 0;memcpy(memory+(p&65535),in,n);return 1;}
static void *allocate(void *o,uint32_t n){(void)o;void *p=malloc(n?n:1);if(p)live++;return p;}
static void release(void *o,void *p){(void)o;assert(live);live--;free(p);}
static uint32_t temp_next=0xc000,temp_live;
static int temporary(void *o,uint32_t n,uint32_t *p){(void)o;assert(temp_next+n<0xff00);*p=FAR(temp_next);temp_next+=(n+15)&~15u;temp_live++;return 1;}
static void free_temporary(void *o,uint32_t p){(void)o;assert(p>>16==SEL && temp_live);if(!--temp_live)temp_next=0xc000;}

/* ----------------------------------------------------------------- the task's KERNEL global heap */
static struct {int used;uint32_t at,size;} blocks[16];static unsigned guest_live;
static int kernel(void *o,unsigned ordinal,const uint32_t *a,uint32_t *out){
    (void)o;*out=0;
    if(ordinal==15) {
        for(unsigned h=1;h<16;h++)if(!blocks[h].used) {
            assert(a[1]<=0x100);blocks[h].used=1;blocks[h].at=0x8000+h*0x100;blocks[h].size=a[1];
            memset(memory+blocks[h].at,0x5a,a[1]);if(a[0]&0x40)memset(memory+blocks[h].at,0,a[1]);
            guest_live++;*out=h*8+6;return 1;
        }
        return 1;
    }
    if(ordinal==17){unsigned h=a[0]/8;if(a[0]%8==6 && h && h<16 && blocks[h].used){blocks[h].used=0;guest_live--;}else *out=a[0];return 1;}
    assert(!"unexpected KERNEL ordinal");return 0;
}
static int global_lock(void *o,uint16_t handle,uint32_t *far,uint32_t *bytes){
    (void)o;unsigned h=handle/8;if(handle%8!=6 || !h || h>=16 || !blocks[h].used)return 0;*far=FAR(blocks[h].at);*bytes=blocks[h].size;return 1;}
static void global_unlock(void *o,uint16_t handle){(void)o;(void)handle;}
static int identity32(void *o,unsigned kind,uint16_t h,uintptr_t *out){(void)o;(void)kind;(void)h;(void)out;return 0;}
static int identity16(void *o,unsigned kind,uintptr_t n,uint16_t *out){(void)o;(void)kind;(void)n;(void)out;return 0;}

/* ----------------------------------------------------------------- the model COM driver */
struct line {uint32_t baud,flags;uint8_t size,parity,stop,xon,xoff,eof,evt;};
static struct device {int open;struct line line;uint32_t errors,modem,mask,timeouts[5],in_queue,out_queue,purged,escapes[8],breaks;
    char rx[64],tx[64];unsigned rx_n,tx_n;char immediate;} devices[3];   /* COM1, COM2, LPT1 */
static uint32_t last_error,closes[8];static unsigned close_count;
static struct device *dev(uintptr_t h){assert(h>=0x100 && h<0x103 && devices[h-0x100].open);return &devices[h-0x100];}
static uintptr_t W32API create_file(const char *name,uint32_t access,uint32_t share,void *sa,uint32_t how,uint32_t flags,uintptr_t t){
    assert(access==0xc0000000u && share==3 && !sa && how==3 && !flags && !t);
    int i=!strcmp(name,"COM1")?0:!strcmp(name,"COM2")?1:!strcmp(name,"LPT1")?2:-1;
    if(i<0){last_error=2;return (uintptr_t)-1;}
    devices[i].open=1;devices[i].line=(struct line){9600,0x1011,8,0,0,0x11,0x13,0,0};devices[i].modem=0x30;return 0x100+(uintptr_t)i;
}
static int W32API close_handle(uintptr_t h){assert(close_count<8);closes[close_count++]=(uint32_t)h;if(h>=0x100 && h<0x103)devices[h-0x100].open=0;return 1;}
static int W32API setup_comm(uintptr_t h,uint32_t in,uint32_t out){dev(h)->in_queue=in;dev(h)->out_queue=out;return 1;}
static int W32API set_timeouts(uintptr_t h,const void *t){memcpy(dev(h)->timeouts,t,20);return 1;}
static int W32API get_state(uintptr_t h,void *dcb){
    uint8_t *d=dcb;assert(d[0]==28);const struct line *l=&dev(h)->line;memset(d+1,0,27);
    memcpy(d+4,&l->baud,4);memcpy(d+8,&l->flags,4);d[18]=l->size;d[19]=l->parity;d[20]=l->stop;d[21]=l->xon;d[22]=l->xoff;d[24]=l->eof;d[25]=l->evt;return 1;
}
static int W32API set_state(uintptr_t h,const void *dcb){   /* the COM driver ABI v1 rules of KERNEL32 SetCommState */
    const uint8_t *d=dcb;uint32_t f;memcpy(&f,d+8,4);
    if(d[0]!=28 || d[18]<5 || d[18]>8 || d[19]>4 || d[20]>2 || d[21]==d[22] || !(f&1)){last_error=87;return 0;}
    if((f&~0x1013u) || ((f>>4)&3)>1 || ((f>>12)&3)>1 || d[20]==1){last_error=50;return 0;}
    struct line *l=&dev(h)->line;memcpy(&l->baud,d+4,4);l->flags=f;l->size=d[18];l->parity=d[19];l->stop=d[20];l->xon=d[21];l->xoff=d[22];l->eof=d[24];l->evt=d[25];return 1;
}
static uint32_t W32API get_last_error(void){return last_error;}
static int W32API clear_error(uintptr_t h,uint32_t *errors,uint32_t *stat){
    struct device *d=dev(h);if(errors)*errors=d->errors;d->errors=0;if(stat){stat[0]=0;stat[1]=d->rx_n;stat[2]=d->tx_n>4?d->tx_n-4:0;}return 1;}
static int W32API modem_status(uintptr_t h,uint32_t *s){*s=dev(h)->modem;return 1;}
static int W32API escape(uintptr_t h,uint32_t action){struct device *d=dev(h);if(action==1 || action==2){last_error=50;return 0;}d->escapes[action]++;return 1;}
static int W32API set_break(uintptr_t h){dev(h)->breaks|=1;return 1;}
static int W32API clear_break(uintptr_t h){dev(h)->breaks|=2;return 1;}
static int W32API purge(uintptr_t h,uint32_t flags){struct device *d=dev(h);d->purged=flags;if(flags&8)d->rx_n=0;if(flags&4)d->tx_n=0;return 1;}
static int W32API transmit(uintptr_t h,char ch){dev(h)->immediate=ch;return 1;}
static int W32API build_dcb(const char *device,void *dcb){
    uint8_t *d=dcb;assert(d[0]==28);if(strcmp(device,"COM2:96,n,8,1"))return 0;
    uint32_t baud=9600,f=0x1011;memcpy(d+4,&baud,4);memcpy(d+8,&f,4);d[18]=8;d[19]=0;d[20]=0;return 1;
}
static int W32API read_file(uintptr_t h,void *out,uint32_t n,uint32_t *done,void *ov){
    struct device *d=dev(h);assert(!ov && d->timeouts[0]==0xffffffffu);uint32_t k=n<d->rx_n?n:d->rx_n;
    memcpy(out,d->rx,k);memmove(d->rx,d->rx+k,d->rx_n-k);d->rx_n-=k;*done=k;return 1;
}
static int W32API write_file(uintptr_t h,const void *in,uint32_t n,uint32_t *done,void *ov){
    struct device *d=dev(h);assert(!ov && d->tx_n+n<=sizeof(d->tx));memcpy(d->tx+d->tx_n,in,n);d->tx_n+=n;*done=n;return 1;}
static int W32API set_mask(uintptr_t h,uint32_t mask){dev(h)->mask=mask;return 1;}
/* WaitCommEvent: the scripted events, each with the input queue it leaves; the end of the script ends the wait */
struct step {uint32_t events,rx;};static struct step script[8];static unsigned script_n,script_at;
static int W32API wait_event(uintptr_t h,uint32_t *events,void *ov){
    struct device *d=dev(h);assert(!ov && d->mask==0x1ff);
    if(script_at>=script_n)return 0;
    *events=script[script_at].events;d->rx_n=script[script_at].rx;script_at++;return 1;
}
static struct {uint32_t (W32API *proc)(void *);void *parameter;unsigned created,waited;} thread;
static uintptr_t W32API create_thread(void *sa,uint32_t stack,uint32_t (W32API *proc)(void *),void *parameter,uint32_t flags,uint32_t *id){
    assert(!sa && !stack && !flags && id);thread.proc=proc;thread.parameter=parameter;thread.created++;*id=9;return 0x7000+thread.created;}
static uint32_t W32API wait_object(uintptr_t h,uint32_t ms){assert(h>0x7000 && h<=0x7000+thread.created && ms);thread.waited++;return 0;}
static struct {uintptr_t window;unsigned message;uintptr_t wparam;intptr_t lparam;unsigned count;} posted;
static int W32API post(uintptr_t window,unsigned message,uintptr_t wparam,intptr_t lparam){
    posted.window=window;posted.message=message;posted.wparam=wparam;posted.lparam=lparam;posted.count++;return 1;}
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;(void)module;
    static const struct {const char *name;void *fn;} table[]={
        {"CreateFileA",(void *)create_file},{"CloseHandle",(void *)close_handle},{"SetupComm",(void *)setup_comm},
        {"SetCommTimeouts",(void *)set_timeouts},{"GetCommState",(void *)get_state},{"SetCommState",(void *)set_state},
        {"GetLastError",(void *)get_last_error},{"ClearCommError",(void *)clear_error},{"GetCommModemStatus",(void *)modem_status},
        {"EscapeCommFunction",(void *)escape},{"SetCommBreak",(void *)set_break},{"ClearCommBreak",(void *)clear_break},
        {"PurgeComm",(void *)purge},{"TransmitCommChar",(void *)transmit},{"BuildCommDCBA",(void *)build_dcb},
        {"ReadFile",(void *)read_file},{"WriteFile",(void *)write_file},{"SetCommMask",(void *)set_mask},
        {"WaitCommEvent",(void *)wait_event},{"CreateThread",(void *)create_thread},{"WaitForSingleObject",(void *)wait_object},
        {"PostMessageA",(void *)post},
    };
    for(unsigned i=0;i<sizeof(table)/sizeof(*table);i++)if(!strcmp(table[i].name,name))return (uintptr_t)table[i].fn;
    return 0;
}

/* The bridge's USER32 imports (native.c), unused here and counted. */
static unsigned stray;
DWORD W32API GetLastError(void){return 0;}
BOOL W32API GetClassInfoA(HINSTANCE i,const char *n,WNDCLASSA *w){(void)i;(void)n;(void)w;stray++;return 0;}
LONG W32API GetWindowLongA(HWND h,int i){(void)h;(void)i;stray++;return 0;}
LRESULT W32API CallWindowProcA(WNDPROC p,HWND h,UINT m,WPARAM w,LPARAM l){(void)p;(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
BOOL W32API PostMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
LRESULT W32API SendMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
BOOL W32API PeekMessageA(MSG *m,HWND h,UINT a,UINT b,UINT f){(void)m;(void)h;(void)a;(void)b;(void)f;stray++;return 0;}
BOOL W32API GetMessageA(MSG *m,HWND h,UINT a,UINT b){(void)m;(void)h;(void)a;(void)b;stray++;return 0;}
LRESULT W32API DispatchMessageA(const MSG *m){(void)m;stray++;return 0;}
HANDLE W32API GetModuleHandleA(const char *n){(void)n;stray++;return 0;}
HANDLE W32API LoadLibraryA(const char *n){(void)n;stray++;return 0;}
void *W32API GetProcAddress(HANDLE h,const char *n){(void)h;(void)n;stray++;return 0;}

static uint32_t call(unsigned ordinal,const uint32_t *a) {
    const struct w16ui_export *e=w16ui_find_export("USER",ordinal,0);assert(e);
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t out=0x5a5a5a5a;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    int ok=w16ui_special(&ui,e,a,&scope,&out);
    if(!ok){fprintf(stderr,"USER.%u failed: %s %u\n",ordinal,ui.reason?ui.reason:"?",ui.error);assert(ok);}
    w16ui_cancel(&ui,&scope);assert(!temp_live);return (uint32_t)out;
}
static int16_t s16(uint32_t v){return (int16_t)(uint16_t)v;}
static void text(unsigned at,const char *s){memcpy(memory+at,s,strlen(s)+1);}
static uint16_t get16(unsigned at){uint16_t v;memcpy(&v,memory+at,2);return v;}

static void open_and_state(void) {
    uint32_t a[4];
    text(0x100,"COM1");a[0]=FAR(0x100);a[1]=1024;a[2]=256;
    assert(call(200,a)==0 && devices[0].in_queue==1024 && devices[0].out_queue==256);
    assert(devices[0].timeouts[0]==0xffffffffu && !devices[0].timeouts[1] && !devices[0].timeouts[2]);   /* reads return at once */
    assert(thread.created==1 && devices[0].mask==0x1ff);                                                /* the notifier waits */
    assert(s16(call(200,a))==-2);                                      /* IE_OPEN */
    text(0x100,"COM3");assert(s16(call(200,a))==-10);                  /* IE_HARDWARE: no such device */
    text(0x100,"XYZ1");assert(s16(call(200,a))==-1);text(0x100,"COM0");assert(s16(call(200,a))==-1);
    text(0x100,"COM1X");assert(s16(call(200,a))==-1);                  /* IE_BADID */
    text(0x100,"lpt1:");assert(call(200,a)==0x80 && thread.created==1);   /* LPT: no events, no notifier */
    /* GetCommState16: the DCB16 of the line, Id first, XON/XOFF characters, Wine's limits and timeouts */
    memset(memory+0x200,0xee,32);a[0]=0;a[1]=FAR(0x200);
    assert(call(202,a)==0);
    const uint8_t want[25]={0,0x80,0x25,8,0,0,50,0,50,0,50,0,0x01,0x00,0x11,0x13,10,0,10,0,0,0,0,0,0};
    assert(!memcmp(memory+0x200,want,25) && memory[0x219]==0xee);
    /* SetCommState16: CBR_19200 and even parity reach the driver; the Id names the port */
    memory[0x201]=0x18;memory[0x202]=0xff;memory[0x204]=2;memory[0x20c]|=0x04;memory[0x216]='!';a[0]=FAR(0x200);
    assert(call(201,a)==0 && devices[0].line.baud==19200 && devices[0].line.parity==2 && (devices[0].line.flags&0x3013u)==0x1013u &&
           devices[0].line.evt=='!');
    a[0]=0;a[1]=FAR(0x220);assert(call(202,a)==0 && memory[0x220+22]=='!' && get16(0x221)==19200 && (memory[0x22c]&0x04));
    memory[0x203]=3;a[0]=FAR(0x200);assert(s16(call(201,a))==-11);    /* IE_BYTESIZE */
    memory[0x203]=8;memory[0x20d]|=0x01;assert(s16(call(201,a))==-5);  /* XON/XOFF output: the driver refuses it, IE_DEFAULT */
    a[0]=0;a[1]=0;assert(call(203,a)==0x8000);                          /* CE_MODE recorded, then cleared */
    assert(call(203,a)==0);
    memory[0x20d]&=0xfe;memory[0x200]=5;a[0]=FAR(0x200);assert(s16(call(201,a))==-3);   /* COM6 is not open: IE_NOPEN */
    memory[0x200]=0;
    /* BuildCommDCB16: the old style only */
    text(0x300,"COM2:96,n,8,1");a[0]=FAR(0x300);a[1]=FAR(0x320);
    assert(call(213,a)==0 && memory[0x320]==1 && get16(0x321)==9600 && memory[0x323]==8 && (memory[0x32c]&1));
    text(0x300,"COM2:baud=96");assert(s16(call(213,a))==-1);text(0x300,"LPT1");assert(s16(call(213,a))==-1);
}
static void data(void) {
    uint32_t a[4];
    text(0x400,"ATZ\r");a[0]=0;a[1]=FAR(0x400);a[2]=4;
    assert(call(205,a)==4 && devices[0].tx_n==4 && !memcmp(devices[0].tx,"ATZ\r",4));
    memcpy(devices[0].rx,"OK\r\n",4);devices[0].rx_n=4;
    memset(memory+0x500,0,16);a[1]=FAR(0x500);a[2]=2;assert(call(204,a)==2 && !memcmp(memory+0x500,"OK",2));
    a[1]='K';assert(call(212,a)==0);a[1]='Q';assert(s16(call(212,a))==-1);   /* one character back at most: CE_RXOVER */
    a[1]=FAR(0x500);a[2]=10;assert(call(204,a)==3 && !memcmp(memory+0x500,"K\r\n",3));
    assert(call(204,a)==0);
    devices[0].errors=0x08;memcpy(devices[0].rx,"xyz",3);devices[0].rx_n=3;a[1]=FAR(0x600);
    assert(call(203,a)==(0x08|0x01) && memory[0x600]==0 && get16(0x601)==3 && get16(0x603)==0);   /* CE_FRAME, CE_RXOVER */
    a[1]=0x1b;assert(call(206,a)==0 && devices[0].immediate==0x1b);
    /* break: transmission suspended until ClearCommBreak */
    assert(call(210,a)==0 && devices[0].breaks==1);a[1]=FAR(0x400);a[2]=4;assert(s16(call(205,a))==-1);
    assert(s16(call(204,a))==-1);a[1]=0;assert(call(203,a)==0x8000);
    assert(call(211,a)==0 && devices[0].breaks==3);a[1]=FAR(0x400);assert(call(205,a)==4);
    /* FlushComm16: 0 transmit (TXABORT|TXCLEAR), 1 receive (RXABORT|RXCLEAR) */
    a[1]=1;assert(call(215,a)==0 && devices[0].purged==0x0a && !devices[0].rx_n);
    a[1]=0;assert(call(215,a)==0 && devices[0].purged==0x05);a[1]=2;assert(s16(call(215,a))==-1);
    /* EscapeCommFunction16 */
    a[1]=9;assert(call(214,a)==3);a[1]=8;assert(call(214,a)==0x82);
    a[0]=1;a[1]=10;assert(call(214,a)==0x000302f8u);a[0]=0x80;assert(call(214,a)==0x00070378u);
    a[0]=0;a[1]=5;assert(call(214,a)==0 && devices[0].escapes[5]==1);
    a[1]=2;assert(call(214,a)==0xffffffffu);a[1]=7;assert(call(214,a)==0);a[0]=0x80;assert(call(214,a)==0xffffffffu);
    a[0]=4;a[1]=5;assert(call(214,a)==0xffffffffu);   /* not open */
    /* the parallel port */
    a[0]=0x80;a[1]=0;assert(call(203,a)==0x8000);
    a[1]=FAR(0x400);a[2]=1;assert(call(205,a)==1 && devices[2].tx_n==1);assert(call(204,a)==0);
    a[1]=1;assert(call(208,a)==0);a[1]=0x2a4;a[2]=1;a[3]=1;assert(call(245,a)==0);
}
static void events_and_notification(void) {
    uint32_t a[4]={0,0x0009,0,0};   /* EV_RXCHAR | EV_CTS */
    uint32_t block=call(208,a);assert(block>>16==SEL && guest_live==1);
    unsigned at=block&65535;assert(memory[at+35]==0x30 && get16(at)==0);   /* the modem status byte (KB Q101417) */
    a[1]=0xffff;assert(call(209,a)==0);
    /* the notifier records events; the next 16-bit call brings the word up to date */
    script[0]=(struct step){0x0001,2};script[1]=(struct step){0x0004,2};script_n=2;script_at=0;
    assert(thread.proc(thread.parameter)==0 && script_at==2 && !posted.count);
    devices[0].modem=0x10;assert(w16ui_comm_poll_hook && w16ui_comm_poll_hook(&ui));
    assert(get16(at)==0x0001 && memory[at+35]==0x10);   /* EV_TXEMPTY is not in the mask */
    a[1]=0x0008;assert(call(209,a)==0);a[1]=0x0001;assert(call(209,a)==1 && get16(at)==0);
    /* WM_COMMNOTIFY: CN_RECEIVE once the queue reaches cbWriteNotify, again only after a ReadComm */
    a[1]=0x2a4;a[2]=4;a[3]=2;assert(call(245,a)==1);
    script[0]=(struct step){0x0001,3};script[1]=(struct step){0x0001,5};script[2]=(struct step){0x0001,6};
    script_n=3;script_at=0;posted.count=0;
    assert(thread.proc(thread.parameter)==0 && posted.count==3);
    uintptr_t window;assert(w16ui_window32(&ui,0x2a4,&window));   /* the native window of HWND16 2A4h */
    assert(posted.window==window && posted.message==0x44 && posted.wparam==0 && posted.lparam==4);   /* CN_EVENT only */
    memcpy(devices[0].rx,"abcdef",6);devices[0].rx_n=6;
    uint32_t r[3]={0,FAR(0x700),6};assert(call(204,r)==6);
    script[0]=(struct step){0x0001,4};script_n=1;script_at=0;posted.count=0;
    assert(thread.proc(thread.parameter)==0 && posted.count==1 && posted.lparam==(4|1));   /* CN_EVENT | CN_RECEIVE */
    /* CN_TRANSMIT: below cbOutQueue after a write */
    devices[0].tx_n=0;posted.count=0;uint32_t w[3]={0,FAR(0x400),4};
    assert(call(205,w)==4 && posted.count==1 && posted.lparam==2);
    /* hwnd 0 stops the messages */
    a[1]=0;assert(call(245,a)==1);script[0]=(struct step){0x0001,9};script_n=1;script_at=0;posted.count=0;
    assert(thread.proc(thread.parameter)==0 && !posted.count);
}
static void closing(void) {
    uint32_t a[2]={0,0};close_count=0;
    devices[0].line.baud=300;
    assert(call(207,a)==0 && thread.waited==1 && devices[0].mask==0 && guest_live==0);
    assert(close_count==2 && closes[0]==0x7001 && closes[1]==0x100);   /* the notifier, then the port */
    assert(devices[0].line.baud==9600);   /* the line as OpenComm found it, restored before the close (Wine) */
    assert(s16(call(207,a))==-1);
    a[0]=0x80;assert(call(207,a)==0);
    text(0x100,"COM1");uint32_t o[3]={FAR(0x100),64,64};assert(call(200,o)==0 && thread.created==2);
    /* a port left open closes with the bridge */
    close_count=0;text(0x100,"COM2");assert(call(200,o)==1);
}
int main(void) {
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve,
        .temporary=temporary,.free_temporary=free_temporary,.identity32=identity32,.identity16=identity16,
        .kernel=kernel,.global_lock=global_lock,.global_unlock=global_unlock};
    w16ui_init(&ui,&ops,0,1);ui.group_handles=1;
    open_and_state();data();events_and_notification();closing();
    assert(!ui.depth && !ui.copies && !stray);
    w16ui_shutdown(&ui);assert(!live && !devices[0].open && !devices[1].open);
    puts("PASS fx-win16beta comm16.c OpenComm/CloseComm, GetCommState/SetCommState DCB16 both ways, BuildCommDCB, IE_ answers");
    puts("PASS fx-win16beta comm16.c ReadComm/WriteComm/UngetCommChar/TransmitCommChar, GetCommError COMSTAT, break, FlushComm, EscapeCommFunction");
    puts("PASS fx-win16beta comm16.c SetCommEventMask/GetCommEventMask event block, EnableCommNotification WM_COMMNOTIFY, close and shutdown");
    return 0;
}
