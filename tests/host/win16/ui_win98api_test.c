/* fx-win16beta: oracles for the Windows 98 SE exports added in win98api.c and the KERNEL registry functions of
 * shell.c. A guest of one selector (87h), a model DOS session (the task's INT 21h), mocked USER32/GDI32/KERNEL32/
 * ADVAPI32/SHELL32 natives and a recording 16-bit callback entry. Expected values come from the Wine 10.0 16-bit
 * modules and Windows 98 SE's binaries named in win98api.c. SPDX-License-Identifier: MIT */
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
static uint32_t refuse_from;   /* when set, the group's heap refuses blocks of this many bytes or more */
static void *allocate(void *o,uint32_t n){(void)o;if(refuse_from && n>=refuse_from)return 0;void *p=malloc(n?n:1);if(p)live++;return p;}
static void release(void *o,void *p){(void)o;assert(live);live--;free(p);}
/* Temporary guest blocks: a bump region from 0xc000, all freed by the end of each call. */
static uint32_t temp_next=0xc000,temp_live;
static int temporary(void *o,uint32_t n,uint32_t *p){(void)o;assert(temp_next+n<0xff00);*p=FAR(temp_next);temp_next+=(n+15)&~15u;temp_live++;return 1;}
static void free_temporary(void *o,uint32_t p){(void)o;assert(p>>16==SEL && temp_live);if(!--temp_live)temp_next=0xc000;}
static uint32_t last_error;
static void W32API set_last_error(uint32_t e){last_error=e;}
/* The ANSI <-> OEM pair of the fixture: only U+00FC (ANSI FCh, OEM 81h) differs. */
static int W32API to_oem(const char *in,char *out,uint32_t n){for(uint32_t i=0;i<n;i++)out[i]=(uint8_t)in[i]==0xfc?(char)0x81:in[i];return 1;}
static int W32API to_ansi(const char *in,char *out,uint32_t n){for(uint32_t i=0;i<n;i++)out[i]=(uint8_t)in[i]==0x81?(char)0xfc:in[i];return 1;}

/* ----------------------------------------------------------------- the model DOS session of the calling task */
struct file {const char *path;uint8_t attr;const uint8_t *data;uint32_t size;int live;};
static uint8_t pe_image[128],ne_image[128];
static struct file files[8]={
    {"C:\\WIN\\NOTE.TXT",0x20,(const uint8_t *)"hello",5,1},{"C:\\WIN\\M\x81SIC.TXT",0x01,0,0,1},
    {"C:\\WIN\\SYSTEM",0x10,0,0,1},{"C:\\WIN\\APP.EXE",0x20,pe_image,sizeof(pe_image),1},
    {"C:\\WIN\\OLD.EXE",0x20,ne_image,sizeof(ne_image),1},
};
static char created_dirs[4][64];static unsigned created_count;
static unsigned drive=2;static char cwd[26][64]={[2]="WIN",[3]="GAMES"};
static struct {int used;unsigned next;char dir[64],pattern[16];} searches[4];
static struct {int used;unsigned file;uint32_t at;} handles[4];
static unsigned dos_calls;
static int guest_text(uint16_t ds,uint16_t dx,char *out,unsigned cap){
    assert(ds==SEL);unsigned n=0;while(n+1<cap && memory[(uint16_t)(dx+n)]){out[n]=(char)memory[(uint16_t)(dx+n)];n++;}out[n]=0;return 1;
}
static void full(const char *in,char *out){   /* X:\DIR\NAME from a relative or absolute name */
    char d=(char)('A'+drive);const char *p=in;
    if(in[0] && in[1]==':'){d=(char)(in[0]&~0x20);p=in+2;}
    if(p[0]=='\\')snprintf(out,64,"%c:%s",d,p);
    else if(cwd[d-'A'][0])snprintf(out,64,"%c:\\%s\\%s",d,cwd[d-'A'],p);
    else snprintf(out,64,"%c:\\%s",d,p);
}
static int match(const char *pattern,const char *name){
    if(!*pattern)return !*name;
    if(*pattern=='*')return match(pattern+1,name) || (*name && match(pattern,name+1));
    return *name && (*pattern=='?' || *pattern==*name) && match(pattern+1,name+1);
}
static int find_file(const char *name){for(int i=0;i<8;i++)if(files[i].live && !strcmp(files[i].path,name))return i;return -1;}
static int next_match(unsigned s,struct w16ui_dos_regs *r){
    for(unsigned i=searches[s].next;i<8;i++) {
        if(!files[i].live)continue;
        const char *slash=strrchr(files[i].path,'\\');
        if((size_t)(slash-files[i].path)!=strlen(searches[s].dir) || strncmp(files[i].path,searches[s].dir,strlen(searches[s].dir)) ||
           !match(searches[s].pattern,slash+1))continue;
        searches[s].next=i+1;
        uint8_t rec[318]={0};rec[0]=files[i].attr;memcpy(rec+0x20,&files[i].size,4);strcpy((char *)rec+0x2c,slash+1);
        assert(r->es==SEL && r->si==0);memcpy(memory+r->di,rec,318);return 1;
    }
    return 0;
}
static int task_dos(void *o,struct w16ui_dos_regs *r){
    (void)o;dos_calls++;char name[64],path[64];int i;r->flags&=~1u;
    switch(r->ax>>8) {
    case 0x19:r->ax=(uint16_t)(0x1900|drive);return 1;
    case 0x0e:if(r->dx<26)drive=r->dx;return 1;
    case 0x47:assert(r->ds==SEL);strcpy((char *)memory+r->si,cwd[drive]);return 1;
    case 0x3b:guest_text(r->ds,r->dx,name,64);full(name,path);
        if(strcmp(path,"D:\\GAMES") && strcmp(path,"C:\\WIN")){r->flags|=1;r->ax=3;return 1;}
        strcpy(cwd[path[0]-'A'],path+3);return 1;
    case 0x39:case 0x3a:case 0x41:guest_text(r->ds,r->dx,name,64);full(name,path);
        if((r->ax>>8)==0x39){assert(created_count<4);strcpy(created_dirs[created_count++],path);return 1;}
        if((i=find_file(path))<0 || ((r->ax>>8)==0x3a)!=!!(files[i].attr&0x10)){r->flags|=1;r->ax=(r->ax>>8)==0x3a?3:2;return 1;}
        files[i].live=0;return 1;
    case 0x43:guest_text(r->ds,r->dx,name,64);full(name,path);
        if((i=find_file(path))<0){r->flags|=1;r->ax=2;return 1;}
        if((r->ax&255)==0)r->cx=files[i].attr;else files[i].attr=(uint8_t)r->cx;return 1;
    case 0x36:if(r->dx==5){r->ax=0xffff;return 1;}r->ax=8;r->bx=1000;r->cx=512;r->dx=4000;return 1;
    case 0x3d:guest_text(r->ds,r->dx,name,64);full(name,path);
        if((i=find_file(path))<0){r->flags|=1;r->ax=2;return 1;}
        for(unsigned h=0;h<4;h++)if(!handles[h].used){handles[h].used=1;handles[h].file=(unsigned)i;handles[h].at=0;r->ax=(uint16_t)(5+h);return 1;}
        r->flags|=1;r->ax=4;return 1;
    case 0x3e:assert(r->bx>=5 && r->bx<9 && handles[r->bx-5].used);handles[r->bx-5].used=0;return 1;
    case 0x42:assert(r->bx>=5 && r->bx<9 && handles[r->bx-5].used && (r->ax&255)==0);handles[r->bx-5].at=(uint32_t)r->cx<<16|r->dx;return 1;
    case 0x3f:{assert(r->bx>=5 && r->bx<9 && handles[r->bx-5].used && r->ds==SEL);
        const struct file *f=&files[handles[r->bx-5].file];uint32_t at=handles[r->bx-5].at,n=at<f->size?f->size-at:0;
        if(n>r->cx)n=r->cx;memcpy(memory+r->dx,f->data+at,n);handles[r->bx-5].at+=n;r->ax=(uint16_t)n;return 1;}
    case 0x71:
        if(r->ax==0x714e) {
            assert(r->cx==0x0037);guest_text(r->ds,r->dx,name,64);full(name,path);
            char *slash=strrchr(path,'\\');unsigned s=0;while(s<4 && searches[s].used)s++;assert(s<4);
            *slash=0;strcpy(searches[s].dir,path);strcpy(searches[s].pattern,slash+1);searches[s].next=0;
            if(!next_match(s,r)){r->flags|=1;r->ax=18;return 1;}
            searches[s].used=1;r->ax=(uint16_t)(s+1);return 1;
        }
        if(r->ax==0x714f){if(!r->bx || r->bx>4 || !searches[r->bx-1].used){r->flags|=1;r->ax=6;return 1;}
            if(!next_match(r->bx-1u,r)){r->flags|=1;r->ax=18;}return 1;}
        if(r->ax==0x71a1){if(!r->bx || r->bx>4 || !searches[r->bx-1].used){r->flags|=1;r->ax=6;return 1;}searches[r->bx-1].used=0;return 1;}
        break;
    }
    assert(!"unexpected DOS call");return 0;
}
static uint32_t task_environment(void *o){(void)o;return FAR(0x2000);}

/* ----------------------------------------------------------------- 16-bit callbacks */
static struct {uint32_t proc;uint16_t words[8];unsigned count,calls;uint32_t answer;} callback;
static uint16_t words_log[16][4];
/* An installable driver's DriverProc (win31api.c): the messages it got, the DRV_OPEN parameters text, its answers. */
#define DRIVER_PROC 0x77000010u
static struct {uint16_t message[16],handle[16];uint32_t id[16],p1[16],p2[16];unsigned count;uint32_t load_answer,open_answer;
    char parameters[32];} driver;
static uint32_t far_offset(uint32_t far);
static int invoke_words(void *o,uint32_t proc,uint16_t instance,const uint16_t *words,unsigned count,unsigned returns,uint32_t *out){
    if(proc==DRIVER_PROC) {
        (void)o;(void)instance;assert(count==8 && returns==2 && driver.count<16);unsigned n=driver.count++;
        driver.id[n]=(uint32_t)words[0]<<16|words[1];driver.handle[n]=words[2];driver.message[n]=words[3];
        driver.p1[n]=(uint32_t)words[4]<<16|words[5];driver.p2[n]=(uint32_t)words[6]<<16|words[7];
        if(words[3]==3 && driver.p1[n])strcpy(driver.parameters,(const char *)memory+far_offset(driver.p1[n]));
        *out=words[3]==1?driver.load_answer:words[3]==3?driver.open_answer:words[3]==0x800?0x12345678u:0;return 1;
    }
    (void)o;(void)instance;(void)returns;assert(count<=8);
    callback.proc=proc;callback.count=count;for(unsigned i=0;i<count;i++)callback.words[i]=words[i];
    if(callback.calls<16)for(unsigned i=0;i<count && i<4;i++)words_log[callback.calls][i]=words[i];
    callback.calls++;*out=callback.answer;return 1;
}
/* tasks map to threads; an instance is its own handle on both sides, as the runtime binding's are */
static int identity32(void *o,unsigned kind,uint16_t h,uintptr_t *out){(void)o;if(kind==W16UI_TASK && h==0x2345){*out=77;return 1;}
    if(kind==W16UI_INSTANCE && h){*out=h;return 1;}return 0;}
static int identity16(void *o,unsigned kind,uintptr_t n,uint16_t *out){(void)o;if(kind==W16UI_TASK && n==77){*out=0x2345;return 1;}
    if(kind==W16UI_INSTANCE && n && n<65536){*out=(uint16_t)n;return 1;}return 0;}

/* ----------------------------------------------------------------- natives */
static struct {uintptr_t a[10];int calls;POINT p[8];int ints[8];char text[64];} rec;
static HWND W32API window_from_point(POINT p){rec.p[0]=p;return (HWND)0x5001;}
/* DragObject (win31api.c): scope window 7001h, client 0-99 x 0-99 at the screen origin, holds child 7002h on its right
 * half (x 50-99); 7003h is the source; 7004h a native window with WS_EX_ACCEPTFILES. 7001h-7003h have 16-bit window
 * procedures (relays 9001h-9003h of 1111:0000, 2222:0000, 3333:0000). The child accepts once child_accepts is set. */
static struct {unsigned count;uint16_t hwnd[32],message[32],wparam[32],scope[32];uint32_t lparam[32],proc[32];int16_t pt[32][2];
    int child_accepts;unsigned next,steps;MSG script[8];uintptr_t cursors[16];unsigned cursor_count;uintptr_t captured;
    unsigned released;int shows[4];unsigned show_count;} drag;
static int drag_window(HWND h){return (uintptr_t)h>=0x7001 && (uintptr_t)h<=0x7004;}
static HWND W32API drag_child(HWND h,POINT p,unsigned f){
    assert(f==1);if((uintptr_t)h!=0x7001)return h;
    if(p.x<0 || p.y<0 || p.x>=100 || p.y>=100)return 0;return (HWND)(uintptr_t)(p.x>=50?0x7002:0x7001);}
static LONG W32API drag_long(HWND h,int offset){
    if(offset==-4)return (uintptr_t)h==0x7004?0x4321:(LONG)(0x9000+((uintptr_t)h&0xf));
    assert(offset==-20);return (uintptr_t)h==0x7004?0x10:0;}
static BOOL W32API drag_enabled(HWND h){assert(drag_window(h));return 1;}
static BOOL W32API drag_to_client(HWND h,POINT *p){assert(drag_window(h));if((uintptr_t)h==0x7002)p->x-=50;return 1;}
static BOOL W32API drag_client_rect(HWND h,RECT *r){r->left=r->top=0;r->right=(uintptr_t)h==0x7002?50:100;r->bottom=100;return 1;}
static HCURSOR W32API drag_load_cursor(HINSTANCE i,const char *name){assert(!i && (uintptr_t)name==32648);return (HCURSOR)(uintptr_t)0xb000;}
static HCURSOR W32API drag_set_cursor(HCURSOR h){assert(drag.cursor_count<16);drag.cursors[drag.cursor_count++]=(uintptr_t)h;return (HCURSOR)(uintptr_t)0xa999;}
static HWND W32API drag_capture(HWND h){drag.captured=(uintptr_t)h;return 0;}
static BOOL W32API drag_release(void){drag.released++;return 1;}
static int W32API drag_show(BOOL on){assert(drag.show_count<4);drag.shows[drag.show_count++]=on;return on;}
static BOOL W32API drag_get_message(MSG *m,HWND h,UINT first,UINT last){
    assert(!h && first==0x200 && last==0x20d);if(drag.next==drag.steps)return 0;*m=drag.script[drag.next++];return 1;}
static void drag_step(unsigned message,int x,int y){assert(drag.steps<8);MSG m={0};m.message=message;m.pt.x=x;m.pt.y=y;drag.script[drag.steps++]=m;}
static int enter16_typed(void *o,uint32_t proc,uint16_t instance,unsigned kind,const struct w16ui_message *m,uint32_t *out){
    (void)o;assert(kind==W16UI_PROC_WINDOW && instance==0x0457 && drag.count<32);unsigned n=drag.count++;
    drag.hwnd[n]=m->hwnd;drag.message[n]=m->message;drag.wparam[n]=m->wparam;drag.lparam[n]=m->lparam;drag.proc[n]=proc;
    memcpy(&drag.scope[n],memory+(m->lparam&0xffff)+2,2);memcpy(drag.pt[n],memory+(m->lparam&0xffff)+10,4);
    *out=m->message==0x22b?(uint32_t)(proc==0x22220000u && drag.child_accepts):m->message==0x22a?0x1234u:0;return 1;
}
static HWND W32API child_from_point(HWND h,POINT p,unsigned f){if(drag_window(h))return drag_child(h,p,f);rec.a[0]=(uintptr_t)h;rec.p[0]=p;rec.a[1]=f;return (HWND)0x5002;}
static int W32API map_points(HWND a,HWND b,POINT *p,unsigned n){rec.a[0]=(uintptr_t)a;rec.a[1]=(uintptr_t)b;for(unsigned i=0;i<n;i++){p[i].x+=100;p[i].y-=100;}return 0x00640000;}
static int W32API post_thread(uint32_t t,unsigned m,uintptr_t wp,intptr_t lp){rec.a[0]=t;rec.a[1]=m;rec.a[2]=wp;rec.a[3]=(uintptr_t)lp;rec.calls++;return 1;}
static int W32API create_caret(HWND h,uintptr_t b,int w,int ht){rec.a[0]=(uintptr_t)h;rec.a[1]=b;rec.a[2]=(uintptr_t)w;rec.a[3]=(uintptr_t)ht;return 1;}
typedef BOOL (W32API *gray_fn)(HDC,LPARAM,int);
static int W32API gray_string(uintptr_t dc,uintptr_t br,void *proc,intptr_t data,int n,int x,int y,int cx,int cy){
    rec.a[0]=dc;rec.a[1]=br;rec.a[2]=(uintptr_t)n;rec.a[3]=(uintptr_t)x;rec.a[4]=(uintptr_t)y;rec.a[5]=(uintptr_t)cx;rec.a[6]=(uintptr_t)cy;
    if(!proc){memcpy(rec.text,(const char *)data,(size_t)n);rec.text[n]=0;return 1;}
    if(!cx || !cy){memcpy(rec.text,(const char *)data,(size_t)n);rec.text[n]=0;}
    return ((gray_fn)proc)((HDC)0x9999,data,n);   /* USER32's memory DC */
}
static int32_t W32API tabbed_out(uintptr_t dc,int x,int y,const char *s,int n,int tabs,const int *stops,int origin){
    rec.a[0]=dc;rec.a[1]=(uintptr_t)x;rec.a[2]=(uintptr_t)y;memcpy(rec.text,s,(size_t)n);rec.text[n]=0;rec.a[3]=(uintptr_t)tabs;
    for(int i=0;i<tabs;i++)rec.ints[i]=stops[i];rec.a[4]=(uintptr_t)origin;return 0x00100020;
}
static uint32_t W32API tabbed_extent(uintptr_t dc,const char *s,int n,int tabs,const int *stops){(void)dc;(void)s;rec.a[3]=(uintptr_t)tabs;rec.a[2]=(uintptr_t)n;for(int i=0;i<tabs;i++)rec.ints[i]=stops[i];return 0x000c0030;}
typedef BOOL (W32API *enum_fn)(HWND,LPARAM);
static int W32API enum_thread(uint32_t t,enum_fn f,LPARAM p){rec.a[0]=t;for(uintptr_t w=0x6001;w<0x6004;w++)if(!f((HWND)w,p))return 0;return 1;}
static uintptr_t W32API begin_defer(int n){rec.a[0]=(uintptr_t)n;return 0xab000;}
static uintptr_t W32API defer_pos(uintptr_t d,HWND h,HWND after,int x,int y,int cx,int cy,unsigned f){
    rec.a[0]=d;rec.a[1]=(uintptr_t)h;rec.a[2]=(uintptr_t)after;rec.a[3]=(uintptr_t)x;rec.a[4]=(uintptr_t)cy;rec.a[5]=f;(void)y;(void)cx;return d+1;}
static int W32API end_defer(uintptr_t d){rec.a[0]=d;return 1;}
static uintptr_t W32API copy_icon(uintptr_t i){return i+0x100;}
static uintptr_t W32API create_icon(uintptr_t inst,int w,int h,uint8_t planes,uint8_t bits,const void *and_bits,const void *xor_bits){
    (void)inst;rec.a[0]=(uintptr_t)w;rec.a[1]=(uintptr_t)h;rec.a[2]=planes;rec.a[3]=bits;rec.a[4]=((const uint8_t *)and_bits)[0];rec.a[5]=((const uint8_t *)xor_bits)[127];return 0x7777;}
static int W32API set_scroll(HWND h,int bar,uint32_t *info,int redraw){rec.a[0]=(uintptr_t)h;rec.a[1]=(uintptr_t)bar;rec.a[2]=info[5];rec.a[3]=(uintptr_t)redraw;return 42;}
static int W32API get_scroll(HWND h,int bar,uint32_t *info){(void)h;(void)bar;assert(info[0]==28);info[5]=7;return 1;}
static LRESULT W32API def_frame(HWND h,HWND client,UINT m,WPARAM wp,LPARAM lp){rec.a[0]=(uintptr_t)h;rec.a[1]=(uintptr_t)client;rec.a[2]=m;rec.a[3]=wp;rec.a[4]=(uintptr_t)lp;return 0x1234;}
static LRESULT W32API def_child(HWND h,UINT m,WPARAM wp,LPARAM lp){rec.a[0]=(uintptr_t)h;rec.a[1]=0xc1;rec.a[2]=m;rec.a[3]=wp;rec.a[4]=(uintptr_t)lp;return 0x2345;}
static LRESULT W32API def_dlg(HWND h,UINT m,WPARAM wp,LPARAM lp){rec.a[0]=(uintptr_t)h;rec.a[1]=0xd1;rec.a[2]=m;rec.a[3]=wp;rec.a[4]=(uintptr_t)lp;return 0x3456;}
static int W32API delete_menu(uintptr_t m,unsigned pos,unsigned f){rec.a[0]=m;rec.a[1]=pos;rec.a[2]=f;rec.a[3]=0xde;return 1;}
static int W32API remove_menu(uintptr_t m,unsigned pos,unsigned f){rec.a[0]=m;rec.a[1]=pos;rec.a[2]=f;rec.a[3]=0x4e;return 1;}
static int W32API dp_to_lp(uintptr_t dc,POINT *p,int n){(void)dc;for(int i=0;i<n;i++){p[i].x*=2;p[i].y*=2;}return 1;}
static int W32API dc_org(uintptr_t dc,POINT *p){(void)dc;p->x=-3;p->y=9;return 1;}
typedef void (W32API *dda_fn)(int,int,LPARAM);
static int W32API line_dda(int x1,int y1,int x2,int y2,dda_fn f,LPARAM p){f(x1,y1,p);f(x2,y2,p);return 1;}
static int W32API abc_widths(uintptr_t dc,unsigned first,unsigned last,int32_t *abc){(void)dc;for(unsigned i=0;i<=last-first;i++){abc[3*i]=-(int32_t)i;abc[3*i+1]=(int32_t)(10+i);abc[3*i+2]=(int32_t)i;}return 1;}
static int W32API poly_polygon(uintptr_t dc,const POINT *p,const int *counts,int n){(void)dc;rec.a[0]=(uintptr_t)n;rec.ints[0]=counts[0];rec.ints[1]=counts[1];rec.p[0]=p[0];rec.p[1]=p[4];return 1;}
static uint32_t W32API object_type(uintptr_t h){return h==0xb001?1u:h==0xb002?3u:0u;}   /* OBJ_PEN, OBJ_DC */
static unsigned W32API set_colors(uintptr_t dc,unsigned start,unsigned n,uint32_t *c){(void)dc;rec.a[0]=start;rec.a[1]=n;rec.a[2]=c[1];return n;}
static unsigned W32API get_colors(uintptr_t dc,unsigned start,unsigned n,uint32_t *c){(void)dc;(void)start;for(unsigned i=0;i<n;i++)c[i]=0x00102030u+i;return n;}
static uintptr_t find_answer;
static uintptr_t W32API find_executable(const char *f,const char *d,char *out){(void)d;assert(!strcmp(f,"NOTE.TXT"));strcpy(out,"C:\\WIN\\NOTEPAD.EXE");return find_answer;}
static int W32API version_ex(void *block){uint32_t *info=block;assert(info[0]==148);info[1]=4;info[2]=10;info[3]=0x040a08ae;info[4]=1;strcpy((char *)(info+5)," A ");return 1;}
/* advapi32 */
static uint32_t W32API reg_query_ex(uint32_t key,const char *name,uint32_t *reserved,uint32_t *type,uint8_t *data,uint32_t *size){
    assert(key==0x80000000u && !reserved && !strcmp(name,"Shell"));if(type)*type=1;
    if(!data){*size=6;return 0;}if(*size<6){*size=6;return 234;}memcpy(data,"prog\0\0",6);*size=6;return 0;}
static uint32_t W32API reg_set_ex(uint32_t key,const char *name,uint32_t reserved,uint32_t type,const uint8_t *data,uint32_t size){
    rec.a[0]=key;rec.a[1]=reserved;rec.a[2]=type;rec.a[3]=size;memcpy(rec.text,data,size);rec.text[size]=0;assert(!strcmp(name,"Opt"));return 0;}
static uint32_t W32API reg_enum_value(uint32_t key,uint32_t index,char *name,uint32_t *name_size,uint32_t *reserved,uint32_t *type,uint8_t *data,uint32_t *size){
    assert(key==0x4321 && !reserved);if(index>0)return 259;assert(*name_size>=5);strcpy(name,"Left");*name_size=4;
    if(type)*type=4;if(data){assert(*size>=4);memcpy(data,"\x10\0\0\0",4);}if(size)*size=4;return 0;}
static uint32_t W32API reg_flush(uint32_t key){rec.a[0]=key;return 0;}
/* USER32's class longs for USER.131/132: one class, atom C123h, a native WNDPROC, a cursor and an icon */
static struct {uintptr_t proc,cursor,icon;uint32_t set_value;int set_offset;} cls={0x00401000,0xc001,0xc002,0,0};
static uint32_t W32API get_class_long(HWND h,int offset){
    assert((uintptr_t)h==0x6001);
    switch(offset){case -32:return 0xc123;case -24:return (uint32_t)cls.proc;case -12:return (uint32_t)cls.cursor;case -14:return (uint32_t)cls.icon;case -8:return 0;}
    return 0x5555;
}
static uint32_t W32API set_class_long(HWND h,int offset,uint32_t value){
    assert((uintptr_t)h==0x6001);uint32_t old=get_class_long(h,offset);cls.set_offset=offset;cls.set_value=value;
    if(offset==-24)cls.proc=value;if(offset==-14)cls.icon=value;return old;
}
static int W32API class_name(HWND h,char *out,int n){(void)h;assert(n>=8);strcpy(out,"CiukiCls");return 8;}
static LONG W32API window_long(HWND h,int offset){if(drag_window(h))return drag_long(h,offset);assert((uintptr_t)h==0x6001 && offset==-6);return 0x10;}
static int callback_native(void *o,uint32_t farproc,uint16_t instance,uintptr_t *native){(void)o;(void)instance;*native=0x00500000u|(farproc&0xffff);return 1;}
static void callback_revoke(void *o,uintptr_t native){(void)o;(void)native;}
static int stub_native(void *o,uintptr_t native,uint32_t *stub){(void)o;*stub=FAR(0xe000)|(uint32_t)(native&0xff);return 1;}
static void stub_free(void *o,uint32_t stub){(void)o;(void)stub;}
/* KERNEL32/USER32 for DlgDirList (the process's current directory) and the drive types */
static char process_dir[64]="Z:\\";
static int W32API set_current(const char *path){strcpy(process_dir,path);return 1;}
static uint32_t W32API get_current(uint32_t n,char *out){uint32_t k=(uint32_t)strlen(process_dir);if(k+1>n)return k+1;strcpy(out,process_dir);return k;}
static struct {char seen_dir[64],seen_spec[64];unsigned attributes;int list,path,combo;} dirs;
static int dir_list_native(int combo,HWND h,char *spec,int list,int path,unsigned attributes){
    assert((uintptr_t)h==0x6001);strcpy(dirs.seen_dir,process_dir);strcpy(dirs.seen_spec,spec?spec:"");
    dirs.attributes=attributes;dirs.list=list;dirs.path=path;dirs.combo=combo;
    if(spec && !strcmp(spec,"D:\\GAMES\\*.EXE")){strcpy(process_dir,"D:\\GAMES");strcpy(spec,"*.EXE");}   /* as user32 wide.c dir_list */
    return 1;
}
static int W32API dir_list_a(HWND h,char *spec,int list,int path,unsigned attributes){return dir_list_native(0,h,spec,list,path,attributes);}
static int W32API dir_list_combo_a(HWND h,char *spec,int list,int path,unsigned attributes){return dir_list_native(1,h,spec,list,path,attributes);}
static int W32API dir_select_native(HWND h,char *out,int n,int id){assert((uintptr_t)h==0x6001 && id==0x65);const char *v="NOTES\\";
    int k=(int)strlen(v);if(k>n-1)k=n-1;memcpy(out,v,(size_t)k);out[k]=0;return 1;}
static unsigned W32API drive_type(const char *root){
    if(!root)return 3;
    assert(strlen(root)==3 && root[1]==':' && root[2]=='\\');
    return root[0]=='C'?3:root[0]=='E'?5:root[0]=='N'?4:1;
}
/* SystemParametersInfoA for USER.483 (inst16.c): 32-bit answers as USER32 gives them */
static struct {unsigned action,param,calls;int32_t ints[3];RECT rect;int32_t border;} spi_seen;
static int W32API spi_native(unsigned action,unsigned param,void *pv,unsigned ini){
    (void)ini;spi_seen.action=action;spi_seen.param=param;spi_seen.calls++;
    int32_t *v=pv;
    switch(action) {
    case 0x38:*v=1;return 1;
    case 0x68:*(uint32_t *)pv=0xffffffffu;return 1;   /* WHEEL_PAGESCROLL */
    case 3:v[0]=6;v[1]=10;v[2]=-1;return 1;
    case 4:memcpy(spi_seen.ints,pv,12);return 1;
    case 0x2f:spi_seen.rect=*(RECT *)pv;return 1;
    case 0x73:{const char *w="C:\\WIN\\CIUKI.BMP";size_t n=strlen(w);if(n+1>param)n=param-1;memcpy(pv,w,n);((char *)pv)[n]=0;return 1;}
    case 41:{assert(v[0]==340);v[1]=1;v[2]=16;v[3]=16;v[4]=18;v[5]=18;int32_t h=-11;memcpy((uint8_t *)pv+24,&h,4);memcpy((uint8_t *)pv+52,"Tahoma",7);return 1;}
    case 0x2a:{assert(v[0]==340);spi_seen.border=v[1];int32_t h;memcpy(&h,(uint8_t *)pv+24,4);spi_seen.ints[0]=h;return 1;}
    case 0x48:assert(v[0]==8);v[1]=1;return 1;
    }
    return 0;
}

/* ----------------------------------------------------------------- fx-win16beta win31api.c natives */
static struct {uintptr_t a[8];int calls;char text[2][64];uint8_t keys[256];} w31;
static int W32API local_time(const uint32_t *utc,uint32_t *local){uint64_t t=(uint64_t)utc[1]<<32|utc[0];if(t<36000000000ull)return 0;
    t-=36000000000ull;local[0]=(uint32_t)t;local[1]=(uint32_t)(t>>32);return 1;}   /* UTC+1 */
static uint16_t W32API cascade(uintptr_t h,unsigned how,const void *r,unsigned n,const uintptr_t *kids){
    w31.a[0]=h;w31.a[1]=how;w31.a[2]=(uintptr_t)r;w31.a[3]=n;w31.a[4]=(uintptr_t)kids;w31.a[5]=0xca;return 3;}
static uint16_t W32API tile(uintptr_t h,unsigned how,const void *r,unsigned n,const uintptr_t *kids){
    w31.a[0]=h;w31.a[1]=how;w31.a[2]=(uintptr_t)r;w31.a[3]=n;w31.a[4]=(uintptr_t)kids;w31.a[5]=0x7e;return 3;}
static int W32API get_keys(uint8_t *k){for(unsigned i=0;i<256;i++)k[i]=(uint8_t)(i^0x80);return 1;}
static int W32API set_keys(uint8_t *k){memcpy(w31.keys,k,256);return 1;}
static int box_answer;
static int W32API message_box(uintptr_t owner,const char *text,const char *caption,unsigned style){
    w31.a[0]=owner;w31.a[1]=style;strcpy(w31.text[0],text);strcpy(w31.text[1],caption);w31.calls++;return box_answer;}
static uintptr_t W32API icon_from_resource(const uint8_t *bits,uint32_t size,int icon,uint32_t version,int cx,int cy,unsigned flags){
    w31.a[0]=size;w31.a[1]=(uintptr_t)icon;w31.a[2]=version;w31.a[3]=(uintptr_t)cx;w31.a[4]=(uintptr_t)cy;w31.a[5]=flags;w31.a[6]=bits[0];
    return 0xc101;}
static int32_t W32API broadcast(uint32_t flags,uint32_t *recipients,unsigned m,uintptr_t wp,intptr_t lp){
    w31.a[0]=flags;w31.a[1]=recipients?*recipients:0xdead;w31.a[2]=m;w31.a[3]=wp;w31.a[4]=(uintptr_t)lp;
    if(recipients)*recipients=0x10;return 1;}
static uintptr_t W32API extract_icon(uintptr_t inst,const char *file,unsigned index){
    (void)inst;w31.a[7]=index;return !strcmp(file,"C:\\WIN\\NOTEPAD.EXE")?0xc201:!strcmp(file,"C:\\WIN\\PROGMAN.EXE")?0xc301+index:0;}
static uintptr_t W32API load_icon(uintptr_t inst,uintptr_t id){assert(!inst && id==32512);return 0xc401;}
static int W32API metrics(int index){assert(index==11 || index==12);return 32;}
static unsigned W32API private_icons(const char *file,int index,int cx,int cy,uintptr_t *icons,unsigned *ids,unsigned n,unsigned flags){
    assert(!ids && !flags);if(strcmp(file,"C:\\WIN\\PROGMAN.EXE"))return 0;
    if(!icons){assert(!cx && !cy && !n);return 9;}
    assert(cx==32 && cy==32);w31.a[0]=(uintptr_t)index;for(unsigned i=0;i<n;i++)icons[i]=0xc500+i;return n;}
static int W32API destroy_icon(uintptr_t icon){(void)icon;assert(!"no icon left over");return 1;}
static int W32API animate(uintptr_t palette,unsigned start,unsigned n,const uint8_t *entries){
    w31.a[0]=palette;w31.a[1]=start;w31.a[2]=n;memcpy(w31.text[0],entries,n*4u);return 1;}
static uint32_t W32API mmio_rename(const char *from,const char *to,const void *info,uint32_t flags){
    const uint32_t *mmio=info;assert(mmio && !mmio[0]);strcpy(w31.text[0],from);strcpy(w31.text[1],to);w31.a[0]=flags;w31.a[1]=mmio[1];return 0;}
static uint32_t W32API net_user(const char *name,char *user,uint32_t *size){
    assert(!name);if(*size<11){*size=11;return 234;}strcpy(user,"CiukiUser");*size=10;return 0;}
/* the task's global heap (KERNEL.15/17) and a locked resource (LoadIconHandler) */
static struct {uint16_t h;uint32_t at,size;} blocks[4];
static struct {uint32_t flags,bytes;unsigned live,allocs,frees;} local16;
static int kernel_op(void *o,unsigned ordinal,const uint32_t *a,uint32_t *out){
    (void)o;
    if(ordinal==15) {
        for(unsigned i=0;i<4;i++)if(!blocks[i].h) {
            assert(a[1]<=0x400);blocks[i].h=(uint16_t)(0x0a06+i*8);blocks[i].at=0xa000+i*0x400;blocks[i].size=a[1];
            if(a[0]&0x40)memset(memory+blocks[i].at,0,a[1]);
            *out=blocks[i].h;return 1;
        }
        return 0;
    }
    if(ordinal==17){for(unsigned i=0;i<4;i++)if(blocks[i].h==(uint16_t)a[0]){blocks[i].h=0;*out=0;return 1;}*out=a[0];return 1;}
    /* the caller's local heap: one fixed block at DS:9C00h (USER.606 FormatMessage's FORMAT_MESSAGE_ALLOCATE_BUFFER) */
    if(ordinal==5){assert(!local16.live && a[1]<=0x400);local16.flags=a[0];local16.bytes=a[1];local16.live=1;local16.allocs++;
        memset(memory+0x9c00,a[0]&0x40?0:0xee,a[1]);*out=0x9c00;return 1;}
    if(ordinal==8){assert(a[0]==0x9c00 && local16.live);*out=FAR(0x9c00);return 1;}
    if(ordinal==9){assert(a[0]==0x9c00);*out=0;return 1;}
    if(ordinal==7){assert(a[0]==0x9c00 && local16.live);local16.live=0;local16.frees++;*out=0;return 1;}
    return 0;
}
/* module 1230h's RT_STRING resource 6 (ids 50h-5Fh): 51h is a message, 52h empty (LoadString16 through ops.resource) */
static const uint8_t string_block[]={0,14,'D','i','s','k',' ','%','1',' ','f','u','l','l','\r','\n',0};
static int resource(void *o,uint16_t module,uint16_t type,uint32_t id,const uint8_t **bytes,uint32_t *size){
    (void)o;if(module!=0x1230 || type!=6 || id!=6)return 0;*bytes=string_block;*size=sizeof(string_block);return 1;}
static int global_lock(void *o,uint16_t h,uint32_t *far,uint32_t *size){
    (void)o;if(h==0x0b06){*far=FAR(0x3000);*size=40;return 1;}
    for(unsigned i=0;i<4;i++)if(blocks[i].h==h){*far=FAR(blocks[i].at);*size=blocks[i].size;return 1;}return 0;}
static void global_unlock(void *o,uint16_t h){(void)o;(void)h;}
static uint32_t far_offset(uint32_t far){assert(far>>16==SEL);return far&0xffffu;}
/* the driver modules: SNDDRV.DRV has a DriverProc, NODRV.DLL none; every other name is not found */
static struct {unsigned loads,frees;char last[32];} modules16;
static uint32_t driver_load(void *o,const char *file,uint16_t *module,uint32_t *proc){
    (void)o;assert(strlen(file)<sizeof(modules16.last));strcpy(modules16.last,file);
    if(!strcmp(file,"NODRV.DLL"))return 127;
    if(strcmp(file,"SNDDRV.DRV"))return 2;
    modules16.loads++;*module=0x1230;*proc=DRIVER_PROC;return 0;
}
static uint32_t driver_free(void *o,uint16_t module){(void)o;assert(module==0x1230 && modules16.frees<modules16.loads);modules16.frees++;return 0;}
static uint32_t W32API profile_string(const char *section,const char *key,const char *fallback,char *out,uint32_t size,const char *file){
    assert(!strcmp(file,"SYSTEM.INI") && !strcmp(fallback,"") && size==128);
    const char *value=!strcmp(section,"Drivers") && !strcmp(key,"Wave")?"SNDDRV.DRV  opt=1":!strcmp(section,"Boot.Description") &&
        !strcmp(key,"Midi")?"SNDDRV.DRV":"";
    strcpy(out,value);return (uint32_t)strlen(value);
}
/* the fixture's ANSI code page: U+0000-00FF map to themselves, any other character is the default character */
static int W32API wide_to_multi(unsigned page,uint32_t flags,const uint16_t *in,int n,char *out,int size,const char *fallback,int *used){
    assert(!page && !flags && n>0 && n<=256 && size>=n && fallback && fallback[0]==0x1f && !used);
    for(int i=0;i<n;i++)out[i]=in[i]<256?(char)in[i]:fallback[0];
    return n;
}
/* ----------------------------------------------------------------- fx-win16beta round 3: SHELL.400/401 natives */
/* CreateProcessA starts the fake child 9001h (thread 9002h); MsgWaitForMultipleObjects reports messages while the
 * script holds some (two per wake) and the child's end after; EnableWindow keeps one disabled state per root. */
static struct {char command[200];unsigned creates,closes,waits,peeks,translated,dispatched,enables,polls,quits,exits,diagnostics;
    uint32_t exit_code,create_error,wait_error,error,diagnostic_code;int quit_code,escape_after,escaping,poll_fails,disabled,quit_enabled;
    uintptr_t closed[4],enabled[4];int enable_value[4];MSG queue[8];unsigned queued,next,window;uint16_t seen[8];
    char diagnostic[48];} sh;
/* win98api.c's STARTUPINFOA and PROCESS_INFORMATION layouts, under its tags (the function type the bridge calls) */
struct shell_child { void *process,*thread; uint32_t pid,tid; };
struct shell_startup16 {
    uint32_t size; char *reserved,*desktop,*title;
    uint32_t x,y,width,height,chars_x,chars_y,fill,flags;
    uint16_t show,reserved_bytes; uint8_t *reserved2; void *input,*output,*error;
};
static BOOL W32API sh_create(const char *app,char *command,void *pa,void *ta,BOOL inherit,uint32_t flags,void *env,const char *dir,
                             struct shell_startup16 *startup,struct shell_child *out){
    assert(!app && command && !pa && !ta && !inherit && !flags && !env && !dir && startup->size==sizeof(*startup) && out);
    assert(!startup->flags && !startup->title && !startup->desktop);
    assert(strlen(command)<sizeof(sh.command));strcpy(sh.command,command);sh.creates++;
    if(sh.create_error){sh.error=sh.create_error;return 0;}
    out->process=(void *)0x9001;out->thread=(void *)0x9002;out->pid=0x41;out->tid=0x42;return 1;
}
static BOOL W32API sh_close(void *h){assert(sh.closes<4);sh.closed[sh.closes++]=(uintptr_t)h;return 1;}
static BOOL W32API sh_exit_code(void *h,uint32_t *code){assert((uintptr_t)h==0x9001 && sh.closes==1);sh.exits++;*code=sh.exit_code;return 1;}
static uint32_t W32API sh_last(void){return sh.error;}
static uint32_t W32API sh_wait(uint32_t n,void *const *h,BOOL all,uint32_t ms,uint32_t mask){
    assert(n==1 && (uintptr_t)h[0]==0x9001 && !all && ms==0xffffffffu && mask==0xff);sh.waits++;
    if(sh.wait_error){sh.error=sh.wait_error;return 0xffffffffu;}
    if(sh.next<sh.queued){sh.window=sh.next+2;return 1;}
    return 0;
}
static BOOL W32API sh_peek(MSG *m,HWND h,UINT first,UINT last,UINT flags){
    assert(!h && !first && !last && flags==1);sh.peeks++;
    if(sh.next>=sh.queued || sh.next>=sh.window)return 0;
    *m=sh.queue[sh.next++];return 1;
}
static BOOL W32API sh_translate(const MSG *m){(void)m;sh.translated++;return 0;}
static LRESULT W32API sh_dispatch(const MSG *m){assert(sh.dispatched<8);sh.seen[sh.dispatched++]=(uint16_t)m->message;
    if(sh.escape_after && sh.dispatched==(unsigned)sh.escape_after)sh.escaping=1;return 0;}
static BOOL W32API sh_enable(HWND h,BOOL on){assert(sh.enables<4 && (uintptr_t)h==0x6001);sh.enabled[sh.enables]=(uintptr_t)h;
    sh.enable_value[sh.enables++]=on;int previous=sh.disabled;sh.disabled=!on;return previous;}
static HWND W32API sh_ancestor(HWND h,UINT flags){assert(flags==2 && ((uintptr_t)h==0x6002 || (uintptr_t)h==0x6001));return (HWND)0x6001;}
static void W32API sh_quit(int code){sh.quits++;sh.quit_code=code;sh.quit_enabled=!sh.disabled;}
static int sh_poll(void *o){(void)o;sh.polls++;return !sh.poll_fails;}
static int sh_escaping(void *o){(void)o;return sh.escaping;}
static void sh_diagnostic(void *o,const char *what,uint32_t code){(void)o;assert(strlen(what)<sizeof(sh.diagnostic));
    strcpy(sh.diagnostic,what);sh.diagnostic_code=code;sh.diagnostics++;}
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;(void)module;
    static const struct {const char *name;void *fn;} table[]={
        {"SetLastError",(void *)set_last_error},{"CharToOemBuffA",(void *)to_oem},{"OemToCharBuffA",(void *)to_ansi},
        {"WindowFromPoint",(void *)window_from_point},{"ChildWindowFromPointEx",(void *)child_from_point},
        {"MapWindowPoints",(void *)map_points},{"PostThreadMessageA",(void *)post_thread},{"CreateCaret",(void *)create_caret},
        {"GrayStringA",(void *)gray_string},{"TabbedTextOutA",(void *)tabbed_out},{"GetTabbedTextExtentA",(void *)tabbed_extent},
        {"EnumThreadWindows",(void *)enum_thread},{"BeginDeferWindowPos",(void *)begin_defer},{"DeferWindowPos",(void *)defer_pos},
        {"EndDeferWindowPos",(void *)end_defer},{"CopyIcon",(void *)copy_icon},{"CreateIcon",(void *)create_icon},
        {"SetScrollInfo",(void *)set_scroll},{"GetScrollInfo",(void *)get_scroll},{"DefFrameProcA",(void *)def_frame},
        {"DefMDIChildProcA",(void *)def_child},{"DefDlgProcA",(void *)def_dlg},{"DeleteMenu",(void *)delete_menu},
        {"RemoveMenu",(void *)remove_menu},{"DPtoLP",(void *)dp_to_lp},{"LPtoDP",(void *)dp_to_lp},{"GetDCOrgEx",(void *)dc_org},
        {"LineDDA",(void *)line_dda},{"GetCharABCWidthsA",(void *)abc_widths},{"PolyPolygon",(void *)poly_polygon},
        {"GetObjectType",(void *)object_type},{"SetDIBColorTable",(void *)set_colors},{"GetDIBColorTable",(void *)get_colors},
        {"FindExecutableA",(void *)find_executable},{"GetVersionExA",(void *)version_ex},
        {"RegQueryValueExA",(void *)reg_query_ex},{"RegSetValueExA",(void *)reg_set_ex},{"RegEnumValueA",(void *)reg_enum_value},
        {"RegFlushKey",(void *)reg_flush},{"SystemParametersInfoA",(void *)spi_native},
        {"GetClassLongA",(void *)get_class_long},{"SetClassLongA",(void *)set_class_long},{"GetClassNameA",(void *)class_name},
        {"GetWindowLongA",(void *)window_long},{"SetCurrentDirectoryA",(void *)set_current},{"GetCurrentDirectoryA",(void *)get_current},
        {"DlgDirListA",(void *)dir_list_a},{"DlgDirListComboBoxA",(void *)dir_list_combo_a},{"DlgDirSelectExA",(void *)dir_select_native},
        {"DlgDirSelectComboBoxExA",(void *)dir_select_native},{"GetDriveTypeA",(void *)drive_type},
        {"FileTimeToLocalFileTime",(void *)local_time},{"CascadeWindows",(void *)cascade},{"TileWindows",(void *)tile},
        {"GetKeyboardState",(void *)get_keys},{"SetKeyboardState",(void *)set_keys},{"MessageBoxA",(void *)message_box},
        {"CreateIconFromResourceEx",(void *)icon_from_resource},{"BroadcastSystemMessageA",(void *)broadcast},
        {"ExtractIconA",(void *)extract_icon},{"LoadIconA",(void *)load_icon},{"GetSystemMetrics",(void *)metrics},
        {"PrivateExtractIconsA",(void *)private_icons},{"DestroyIcon",(void *)destroy_icon},{"AnimatePalette",(void *)animate},
        {"mmioRenameA",(void *)mmio_rename},{"WNetGetUserA",(void *)net_user},
        {"GetPrivateProfileStringA",(void *)profile_string},{"WideCharToMultiByte",(void *)wide_to_multi},
        {"IsWindowEnabled",(void *)drag_enabled},{"ScreenToClient",(void *)drag_to_client},{"GetClientRect",(void *)drag_client_rect},
        {"LoadCursorA",(void *)drag_load_cursor},{"SetCursor",(void *)drag_set_cursor},{"SetCapture",(void *)drag_capture},
        {"ReleaseCapture",(void *)drag_release},{"ShowCursor",(void *)drag_show},{"GetMessageA",(void *)drag_get_message},
        {"CreateProcessA",(void *)sh_create},{"CloseHandle",(void *)sh_close},{"GetExitCodeProcess",(void *)sh_exit_code},
        {"GetLastError",(void *)sh_last},{"MsgWaitForMultipleObjects",(void *)sh_wait},{"PeekMessageA",(void *)sh_peek},
        {"TranslateMessage",(void *)sh_translate},{"DispatchMessageA",(void *)sh_dispatch},{"EnableWindow",(void *)sh_enable},
        {"GetAncestor",(void *)sh_ancestor},{"PostQuitMessage",(void *)sh_quit},
    };
    for(unsigned i=0;i<sizeof(table)/sizeof(*table);i++)if(!strcmp(table[i].name,name))return (uintptr_t)table[i].fn;
    return 0;
}

/* The bridge's USER32 imports (native.c). Only CallWindowProcA is reached here (w16ui_send with an explicit procedure);
 * the others answer as an empty USER32 would and are counted so a stray use shows. */
static unsigned stray;
DWORD W32API GetLastError(void){return last_error;}
BOOL W32API GetClassInfoA(HINSTANCE i,const char *n,WNDCLASSA *w){(void)i;(void)n;(void)w;stray++;return 0;}
LONG W32API GetWindowLongA(HWND h,int i){(void)h;(void)i;stray++;return 0;}
LRESULT W32API CallWindowProcA(WNDPROC p,HWND h,UINT m,WPARAM w,LPARAM l){return p(h,m,w,l);}
BOOL W32API PostMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
LRESULT W32API SendMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
BOOL W32API PeekMessageA(MSG *m,HWND h,UINT a,UINT b,UINT f){(void)m;(void)h;(void)a;(void)b;(void)f;stray++;return 0;}
BOOL W32API GetMessageA(MSG *m,HWND h,UINT a,UINT b){(void)m;(void)h;(void)a;(void)b;stray++;return 0;}
LRESULT W32API DispatchMessageA(const MSG *m){(void)m;stray++;return 0;}
HANDLE W32API GetModuleHandleA(const char *n){(void)n;stray++;return 0;}
HANDLE W32API LoadLibraryA(const char *n){(void)n;stray++;return 0;}
void *W32API GetProcAddress(HANDLE h,const char *n){(void)h;(void)n;stray++;return 0;}

static uintptr_t call(const char *module,unsigned ordinal,const uint32_t *a) {
    const struct w16ui_export *e=w16ui_find_export(module,ordinal,0);assert(e);
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t out=0x5a5a5a5a;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    int ok=w16ui_special(&ui,e,a,&scope,&out);
    if(!ok){fprintf(stderr,"%s.%u failed: %s %u\n",module,ordinal,ui.reason?ui.reason:"?",ui.error);assert(ok);}
    w16ui_cancel(&ui,&scope);assert(!temp_live);return out;
}
static uint16_t handle(unsigned kind,uintptr_t native){uint16_t g;assert(w16ui_handle16(&ui,kind,native,&g));return g;}
static void put(unsigned at,const void *v,unsigned n){memcpy(memory+at,v,n);}
static uint32_t get32(unsigned at){uint32_t v;memcpy(&v,memory+at,4);return v;}
static int16_t get16(unsigned at){int16_t v;memcpy(&v,memory+at,2);return v;}

static void kernel_files(void) {
    /* GetCurrentDirectory: "C:\WIN" (6) in a large buffer; the size with the NUL (7) and the buffer untouched for 6 bytes */
    uint32_t a[8]={64,FAR(0x100)};
    assert(call("KERNEL",411,a)==6 && !strcmp((char *)memory+0x100,"C:\\WIN"));
    memset(memory+0x100,'#',8);a[0]=6;assert(call("KERNEL",411,a)==7 && memory[0x100]=='#');
    /* SetCurrentDirectory "D:\GAMES": INT 21h 3Bh, then drive D: current; a missing directory is ERROR_PATH_NOT_FOUND */
    put(0x200,"D:\\GAMES",9);a[0]=FAR(0x200);assert(call("KERNEL",412,a)==1 && drive==3);
    a[0]=64;a[1]=FAR(0x100);assert(call("KERNEL",411,a)==8 && !strcmp((char *)memory+0x100,"D:\\GAMES"));
    put(0x200,"C:\\NOWHERE",11);a[0]=FAR(0x200);assert(call("KERNEL",412,a)==0 && last_error==3 && drive==3);
    put(0x200,"C:\\WIN",7);assert(call("KERNEL",412,a)==1 && drive==2);
    /* CreateDirectory (the reserved pointer is ignored), DeleteFile, RemoveDirectory on the task's session */
    put(0x200,"NEW",4);a[0]=FAR(0x200);a[1]=FAR(0x300);assert(call("KERNEL",144,a)==1 && !strcmp(created_dirs[0],"C:\\WIN\\NEW"));
    put(0x200,"NOTE.TXT",9);a[0]=FAR(0x200);assert(call("KERNEL",146,a)==1 && !files[0].live);
    assert(call("KERNEL",146,a)==0 && last_error==2);
    put(0x200,"SYSTEM",7);assert(call("KERNEL",145,a)==1 && !files[2].live);files[0].live=files[2].live=1;
    /* a NULL or over-long name fails as KERNEL32 does, without ending the program */
    a[0]=0;assert(call("KERNEL",146,a)==0 && last_error==3);
    memset(memory+0x400,'A',300);memory[0x400+300]=0;a[0]=FAR(0x400);assert(call("KERNEL",144,a)==0 && last_error==206);
    /* GetFileAttributes / SetFileAttributes: FILE_ATTRIBUTE_NORMAL means none; INVALID_FILE_ATTRIBUTES on failure */
    put(0x200,"M\xfcSIC.TXT",10);a[0]=FAR(0x200);assert(call("KERNEL",420,a)==0x01);   /* the ANSI name reaches DOS in OEM */
    a[1]=0x80|0x02|0x100;assert(call("KERNEL",421,a)==1 && files[1].attr==0x02);files[1].attr=1;
    put(0x200,"NONE.TXT",9);assert(call("KERNEL",420,a)==0xffffffffu && last_error==2);
    /* FindFirstFile / FindNextFile / FindClose: WIN32_FIND_DATA with ANSI names, then ERROR_NO_MORE_FILES */
    put(0x200,"C:\\WIN\\*.TXT",13);a[0]=FAR(0x200);a[1]=FAR(0x800);
    uintptr_t h=call("KERNEL",413,a);assert(h==1 && get32(0x800)==0x20 && !strcmp((char *)memory+0x82c,"NOTE.TXT") && get32(0x820)==5);
    a[0]=(uint32_t)h;assert(call("KERNEL",414,a)==1 && !strcmp((char *)memory+0x82c,"M\xfcSIC.TXT"));
    assert(call("KERNEL",414,a)==0 && last_error==18);
    assert(call("KERNEL",415,a)==1 && call("KERNEL",415,a)==0 && last_error==6);
    a[0]=0xffff;assert(call("KERNEL",414,a)==0 && last_error==6);
    put(0x200,"*.BMP",6);a[0]=FAR(0x200);a[1]=FAR(0x800);assert(call("KERNEL",413,a)==0xffff && last_error==2);
    /* GetDiskFreeSpace: the four DWORDs of INT 21h 36h; NULL outputs are skipped; a bad drive fails */
    put(0x200,"C:\\",4);a[0]=FAR(0x200);a[1]=FAR(0x900);a[2]=FAR(0x904);a[3]=0;a[4]=FAR(0x90c);
    assert(call("KERNEL",422,a)==1 && get32(0x900)==8 && get32(0x904)==512 && get32(0x90c)==4000);
    put(0x200,"E:\\",4);assert(call("KERNEL",422,a)==0 && last_error==15);
    /* IsPeFormat: by name (opened and closed again) and by an open handle */
    put(0x200,"APP.EXE",8);a[0]=FAR(0x200);a[1]=0xffff;assert(call("KERNEL",431,a)==1 && !handles[0].used);
    put(0x200,"OLD.EXE",8);assert(call("KERNEL",431,a)==0);
    a[0]=0;a[1]=0xffff;assert(call("KERNEL",431,a)==0);
    handles[1].used=1;handles[1].file=3;a[1]=6;assert(call("KERNEL",431,a)==1 && handles[1].used);handles[1].used=0;
}
static void kernel_other(void) {
    uint32_t a[4]={FAR(0x100)};
    unsigned before=dos_calls;
    assert(call("KERNEL",130,a)==0 && dos_calls==before);   /* FileCDR: Windows 98 SE answers NULL without a DOS call */
    uint32_t size=20;put(0x100,&size,4);assert(call("KERNEL",149,a)==0 && last_error==122);
    size=148;put(0x100,&size,4);
    assert(call("KERNEL",149,a)==1 && get32(0x100)==148 && get32(0x104)==4 && get32(0x108)==10 && get32(0x110)==1 && !strcmp((char *)memory+0x114," A "));
    put(0x200,"abc",4);put(0x300,"defgh",6);a[0]=FAR(0x200);a[1]=FAR(0x300);a[2]=6;
    assert(call("KERNEL",352,a)==FAR(0x200) && !strcmp((char *)memory+0x200,"abcde"));
    a[2]=3;assert(call("KERNEL",352,a)==FAR(0x200) && !strcmp((char *)memory+0x200,"abcde"));
}
static void registry(void) {
    /* RegQueryValueEx16 on key 0 (HKEY_CLASSES_ROOT), RegSetValueEx16 measuring a REG_SZ of size 0, RegEnumValue16 */
    uint32_t a[8];uint32_t size=4;put(0x100,"Shell",6);put(0x110,&size,4);memset(memory+0x120,'#',8);
    a[0]=0;a[1]=FAR(0x100);a[2]=0;a[3]=FAR(0x118);a[4]=FAR(0x120);a[5]=FAR(0x110);
    assert(call("KERNEL",225,a)==234 && get32(0x110)==6 && memory[0x120]=='#' && get32(0x118)==1);
    size=16;put(0x110,&size,4);assert(call("KERNEL",225,a)==0 && !strcmp((char *)memory+0x120,"prog") && get32(0x110)==6);
    put(0x100,"Opt",4);put(0x140,"value",6);a[0]=1;a[2]=0;a[3]=1;a[4]=FAR(0x140);a[5]=0;
    assert(call("KERNEL",226,a)==0 && rec.a[0]==0x80000000u && rec.a[2]==1 && rec.a[3]==5 && !strcmp(rec.text,"value"));
    size=16;put(0x110,&size,4);size=8;put(0x114,&size,4);
    a[0]=0x4321;a[1]=0;a[2]=FAR(0x180);a[3]=FAR(0x110);a[4]=0;a[5]=FAR(0x118);a[6]=FAR(0x1a0);a[7]=FAR(0x114);
    assert(call("KERNEL",223,a)==0 && !strcmp((char *)memory+0x180,"Left") && get32(0x110)==4 && get32(0x118)==4 && get32(0x1a0)==0x10 && get32(0x114)==4);
    a[1]=1;assert(call("KERNEL",223,a)==259);
    a[0]=0x4321;assert(call("KERNEL",227,a)==0 && rec.a[0]==0x4321);
}
static void user(void) {
    uint16_t w=handle(W16UI_WINDOW,0x6001),client=handle(W16UI_WINDOW,0x6002);
    uint32_t a[10];
    a[0]=(uint32_t)(uint16_t)-5|(uint32_t)7<<16;
    uint16_t found=(uint16_t)call("USER",30,a);assert(rec.p[0].x==-5 && rec.p[0].y==7 && ui.handles[found].native==0x5001);
    a[0]=w;a[1]=(uint32_t)3|(uint32_t)(uint16_t)-4<<16;
    found=(uint16_t)call("USER",191,a);assert(rec.a[0]==0x6001 && rec.p[0].x==3 && rec.p[0].y==-4 && !rec.a[1] && ui.handles[found].native==0x5002);
    int16_t pts[6]={1,2,-3,4,5,-6};put(0x100,pts,12);a[0]=w;a[1]=0;a[2]=FAR(0x100);a[3]=3;
    assert(call("USER",258,a)==0 && rec.a[0]==0x6001 && rec.a[1]==0 && get16(0x100)==101 && get16(0x102)==-98 && get16(0x104)==97 && get16(0x10a)==-106);
    /* PostAppMessage16: a scalar message to the task's thread; a pointer message is ERROR_MESSAGE_SYNC_ONLY */
    a[0]=0x2345;a[1]=0x0400+7;a[2]=0xfffe;a[3]=0x80000001u;rec.calls=0;
    assert(call("USER",116,a)==1 && rec.a[0]==77 && rec.a[1]==0x407 && rec.a[2]==0xfffe && rec.a[3]==(uintptr_t)(intptr_t)(int32_t)0x80000001u);
    a[1]=0x000c;assert(call("USER",116,a)==0 && last_error==1159 && rec.calls==1);
    a[0]=w;a[1]=1;a[2]=(uint16_t)-2;a[3]=16;assert(call("USER",163,a)==0 && rec.a[0]==0x6001 && rec.a[1]==1 && (int)rec.a[2]==-2);
    /* GrayString16: text without a procedure; with one, the procedure gets USER32's memory DC under a handle that is
     * forgotten afterwards, and the 16-bit lParam */
    uint16_t dc=handle(W16UI_DC,0xd001);put(0x200,"Gray",5);
    a[0]=dc;a[1]=0;a[2]=0;a[3]=FAR(0x200);a[4]=0;a[5]=1;a[6]=2;a[7]=0;a[8]=0;
    assert(call("USER",185,a)==1 && !strcmp(rec.text,"Gray") && rec.a[2]==4);
    callback.answer=1;callback.calls=0;a[2]=0x11112222;a[3]=0x00ab00cd;a[4]=(uint16_t)-1;a[7]=40;a[8]=10;
    assert(call("USER",185,a)==1 && callback.proc==0x11112222 && callback.count==4 && callback.words[1]==0x00ab && callback.words[2]==0x00cd &&
           callback.words[3]==0xffff && ui.handles[callback.words[0]].used!=1);
    a[3]=FAR(0x200);a[4]=0;a[7]=0;callback.calls=0;
    assert(call("USER",185,a)==1 && !strcmp(rec.text,"Gray") && callback.words[1]==SEL && callback.words[2]==0x200 && callback.words[3]==4);
    /* TabbedTextOut16 / GetTabbedTextExtent16: INT16 stops widened */
    int16_t tabs[2]={8,-24};put(0x300,tabs,4);put(0x200,"a\tb",4);
    a[0]=dc;a[1]=(uint16_t)-1;a[2]=2;a[3]=FAR(0x200);a[4]=3;a[5]=2;a[6]=FAR(0x300);a[7]=(uint16_t)-5;
    assert(call("USER",196,a)==0x00100020 && !strcmp(rec.text,"a\tb") && rec.a[3]==2 && rec.ints[0]==8 && rec.ints[1]==-24 && (int)rec.a[4]==-5 && (int)rec.a[1]==-1);
    a[1]=FAR(0x200);a[2]=3;a[3]=1;a[4]=FAR(0x300);assert(call("USER",197,a)==0x000c0030 && rec.a[3]==1 && rec.ints[0]==8);
    /* EnumTaskWindows16: the thread's windows until the procedure answers 0 */
    callback.calls=0;callback.answer=1;a[0]=0x2345;a[1]=0x33334444;a[2]=0x55556666;
    assert(call("USER",225,a)==1 && callback.calls==3 && rec.a[0]==77 && callback.words[1]==0x5555 && callback.words[2]==0x6666);
    callback.calls=0;callback.answer=0;assert(call("USER",225,a)==0 && callback.calls==1);
    /* BeginDeferWindowPos16 .. EndDeferWindowPos16: HWND_TOPMOST is not a handle; a stale HDWP16 is refused */
    a[0]=2;uint16_t hdwp=(uint16_t)call("USER",259,a);assert(hdwp);
    a[0]=hdwp;a[1]=w;a[2]=0xffff;a[3]=(uint16_t)-10;a[4]=0;a[5]=0;a[6]=50;a[7]=0x14;
    assert(call("USER",260,a)==hdwp && rec.a[0]==0xab000 && (intptr_t)rec.a[2]==-1 && (int)rec.a[3]==-10 && rec.a[5]==0x14);
    a[2]=client;assert(call("USER",260,a)==hdwp && rec.a[0]==0xab001 && rec.a[2]==0x6002);
    a[0]=hdwp;assert(call("USER",261,a)==1 && rec.a[0]==0xab002 && call("USER",261,a)==0 && last_error==6);
    a[0]=w;assert(call("USER",188,a)==0);a[0]=client;assert(call("USER",188,a)==w);
    uint16_t icon=handle(W16UI_ICON,0x4400);a[0]=0x10;a[1]=icon;
    uint16_t copy=(uint16_t)call("USER",368,a);assert(ui.handles[copy].native==0x4500 && ui.handles[copy].kind==W16UI_ICON);
    /* CreateIcon16: word-aligned rows; 32x32 at 4 bits: AND 128 bytes, XOR 512 bytes */
    memset(memory+0x1000,0x5a,128);memset(memory+0x1100,0,512);memory[0x1100+127]=0x77;
    a[0]=0x10;a[1]=32;a[2]=32;a[3]=1;a[4]=4;a[5]=FAR(0x1000);a[6]=FAR(0x1100);
    copy=(uint16_t)call("USER",407,a);assert(ui.handles[copy].native==0x7777 && rec.a[4]==0x5a && rec.a[5]==0x77 && rec.a[3]==4);
    /* SetScrollInfo16 / GetScrollInfo16: the 28-byte SCROLLINFO of 32-bit fields */
    uint32_t info[7]={28,4,0,100,10,33,0};put(0x1400,info,28);a[0]=w;a[1]=1;a[2]=FAR(0x1400);a[3]=1;
    assert(call("USER",475,a)==42 && rec.a[2]==33 && rec.a[3]==1);
    assert(call("USER",476,a)==1 && get32(0x1400+20)==7);
    /* DefFrameProc16 gives USER32 the MDI client; DefMDIChildProc16 and DefDlgProc16 reach theirs */
    a[0]=w;a[1]=client;a[2]=0x0005;a[3]=1;a[4]=0x00200010;
    assert(call("USER",445,a)==0x1234 && rec.a[0]==0x6001 && rec.a[1]==0x6002 && rec.a[2]==5 && rec.a[3]==1 && rec.a[4]==0x00200010);
    a[1]=0x0005;a[2]=2;a[3]=0x00300040;
    assert(call("USER",447,a)==0x2345 && rec.a[1]==0xc1 && rec.a[2]==5 && rec.a[4]==0x00300040);
    assert(call("USER",308,a)==0x3456 && rec.a[1]==0xd1);
    /* ChangeMenu16 MF_DELETE / MF_REMOVE (MF_BYPOSITION picks the position, else the id) */
    uint16_t menu=handle(W16UI_MENU,0x8800);a[0]=menu;a[1]=3;a[2]=0;a[3]=0x77;a[4]=0x0200;
    assert(call("USER",153,a)==1 && rec.a[3]==0xde && rec.a[1]==3 && !rec.a[2]);
    a[4]=0x1000;assert(call("USER",153,a)==1 && rec.a[3]==0x4e && rec.a[1]==0x77);
    a[4]=0x1400;assert(call("USER",153,a)==1 && rec.a[1]==3 && rec.a[2]==0x400);
}
static void gdi(void) {
    uint16_t dc=handle(W16UI_DC,0xd001);uint32_t a[8];
    int16_t pts[4]={3,-4,100,200};put(0x100,pts,8);a[0]=dc;a[1]=FAR(0x100);a[2]=2;
    assert(call("GDI",67,a)==1 && get16(0x100)==6 && get16(0x102)==-8 && get16(0x106)==400);
    assert(call("GDI",99,a)==1 && get16(0x100)==12);
    a[0]=dc;assert(call("GDI",79,a)==(0xfffdu|9u<<16));
    callback.calls=0;a[0]=1;a[1]=2;a[2]=(uint16_t)-3;a[3]=4;a[4]=0x12340000;a[5]=0xabcd0001;
    assert(call("GDI",100,a)==0 && callback.calls==2 && words_log[1][0]==0xfffd && words_log[1][1]==4 && words_log[1][2]==0xabcd && words_log[1][3]==1);
    a[0]=dc;a[1]=65;a[2]=67;a[3]=FAR(0x200);
    assert(call("GDI",307,a)==1 && get16(0x200)==0 && get16(0x206)==-1 && get16(0x208)==11 && get16(0x20a)==1 && get16(0x20c)==-2);
    int16_t counts[2]={3,2};int16_t poly[10]={0,0,1,1,2,0,7,7,8,9};put(0x300,counts,4);put(0x400,poly,20);
    a[0]=dc;a[1]=FAR(0x400);a[2]=FAR(0x300);a[3]=2;
    assert(call("GDI",450,a)==1 && rec.a[0]==2 && rec.ints[0]==3 && rec.ints[1]==2 && rec.p[1].x==8 && rec.p[1].y==9);
    uint16_t pen=handle(W16UI_GDI,0xb001),object_dc=handle(W16UI_DC,0xb002);
    a[0]=pen;assert(call("GDI",462,a)==1);a[0]=object_dc;assert(call("GDI",462,a)==7);a[0]=0x700;assert(call("GDI",462,a)==0);
    a[0]=pen;a[1]=0x2345;assert(call("GDI",461,a)==0);
    uint32_t colors[2]={1,0x00a0b0c0};put(0x500,colors,8);a[0]=dc;a[1]=4;a[2]=2;a[3]=FAR(0x500);
    assert(call("GDI",602,a)==2 && rec.a[0]==4 && rec.a[2]==0x00a0b0c0);
    assert(call("GDI",603,a)==2 && get32(0x504)==0x00102031);
}
static void shell(void) {
    uint32_t a[4];put(0x100,"NOTE.TXT",9);a[0]=FAR(0x100);a[1]=0;a[2]=FAR(0x200);
    find_answer=0x0002005a;assert(call("SHELL",21,a)==0x5a && !strcmp((char *)memory+0x200,"C:\\WIN\\NOTEPAD.EXE"));
    find_answer=0x00020010;assert(call("SHELL",21,a)==33);
    find_answer=31;assert(call("SHELL",21,a)==31);
    /* DoEnvironmentSubst16: the task's environment block; an unknown name stays; too long a result fails */
    memcpy(memory+0x2000,"PATH=C:\\WIN\0WINDIR=C:\\WIN\0TEMP=C:\\T\0EMPTY\0\0",43);
    put(0x300,"%windir%\\X;%NONE%;%TEMP%%EMPTY%",32);a[0]=FAR(0x300);a[1]=64;
    uint32_t r=(uint32_t)call("SHELL",37,a);
    assert(!strcmp((char *)memory+0x300,"C:\\WIN\\X;%NONE%;C:\\T") && r==(1u<<16|21u));   /* names without case; a bare EMPTY is "" */
    put(0x300,"%WINDIR%%WINDIR%",17);a[1]=10;r=(uint32_t)call("SHELL",37,a);
    assert(r==10 && !strcmp((char *)memory+0x300,"%WINDIR%%WINDIR%"));
}
static void class_longs(void) {
    /* USER.131/132 (Wine 10.0 window.c Get/SetClassLong16): GCL_WNDPROC as a 16-bit procedure both ways, icons as
     * 16-bit handles, GCL_MENUNAME from the bridge's class ledger, other offsets as USER32 answers them */
    uint16_t w=handle(W16UI_WINDOW,0x6001);uint32_t a[4]={w,(uint32_t)(uint16_t)-24,0,0};
    uint32_t proc16=(uint32_t)call("USER",131,a);assert(proc16==(FAR(0xe000)|0x00));   /* a W16NAT stub of 401000h */
    a[0]=w;a[1]=(uint16_t)-24;a[2]=0x01230456;
    assert(call("USER",132,a)==proc16 && cls.set_offset==-24 && cls.set_value==0x00500456);
    a[1]=(uint16_t)-24;assert(call("USER",131,a)==0x01230456);   /* the 16-bit procedure the program set */
    a[1]=(uint16_t)-12;uint16_t cursor=(uint16_t)call("USER",131,a);assert(ui.handles[cursor].native==0xc001 && ui.handles[cursor].kind==W16UI_CURSOR);
    uint16_t icon=handle(W16UI_ICON,0xc0de);a[1]=(uint16_t)-14;a[2]=icon;
    uint16_t old=(uint16_t)call("USER",132,a);assert(ui.handles[old].native==0xc002 && cls.set_value==0xc0de);
    a[1]=4;assert(call("USER",131,a)==0x5555);
    /* GCL_MENUNAME: none yet; set a string, read back its far pointer; set an integer resource, read the id back */
    a[1]=(uint16_t)-8;assert(call("USER",131,a)==0);
    put(0x600,"MAINMENU",9);a[2]=FAR(0x600);assert(call("USER",132,a)==0);
    unsigned slot=64;for(unsigned k=0;k<64;k++)if(ui.class_menus[k].atom==0xc123)slot=k;
    assert(slot<64 && !strcmp(ui.class_menus[slot].menu,"MAINMENU") && !strcmp(ui.class_menus[slot].name,"CiukiCls") &&
           ui.class_menus[slot].instance==0x10);   /* the window's module loads it */
    assert(call("USER",131,a)==FAR(0x600));
    a[2]=0x0065;assert(call("USER",132,a)==FAR(0x600) && ui.class_menus[slot].menu_id==0x65 && !ui.class_menus[slot].menu[0]);
    assert(call("USER",131,a)==0x65);
}
static void directories_and_network(void) {
    uint16_t w=handle(W16UI_WINDOW,0x6001);
    /* DlgDirList16: the task's directory (C:\WIN, its DOS session) is the process's for the call; the directory USER32
     * leaves current (D:\GAMES) goes back to the session; the file part comes back in the caller's buffer */
    assert(drive==2 && !strcmp(cwd[2],"WIN"));
    put(0x700,"D:\\GAMES\\*.EXE",15);uint32_t a[6]={w,FAR(0x700),0x10,0x11,0x4000,0};
    assert(call("USER",100,a)==1 && !strcmp(dirs.seen_dir,"C:\\WIN") && !strcmp(dirs.seen_spec,"D:\\GAMES\\*.EXE") &&
           dirs.attributes==0xc000 && dirs.list==0x10 && dirs.path==0x11 && !dirs.combo);
    assert(!strcmp((char *)memory+0x700,"*.EXE") && drive==3 && !strcmp(cwd[3],"GAMES"));
    a[1]=0;a[4]=0x0010;strcpy(process_dir,"Z:\\");
    assert(call("USER",195,a)==1 && dirs.combo && !strcmp(dirs.seen_dir,"D:\\GAMES") && dirs.attributes==0x10 && drive==3);
    drive=2;
    /* DlgDirSelect16: 128 bytes; the Ex form's own length */
    memset(memory+0x800,'#',16);a[0]=w;a[1]=FAR(0x800);a[2]=0x65;
    assert(call("USER",99,a)==1 && !strcmp((char *)memory+0x800,"NOTES\\"));
    memset(memory+0x800,'#',16);a[2]=4;a[3]=0x65;
    assert(call("USER",423,a)==1 && !strcmp((char *)memory+0x800,"NOT") && memory[0x804]=='#');
    /* the network interface without a 16-bit network driver */
    a[0]=1;assert(call("USER",513,a)==0x30a);a[0]=6;assert(call("USER",513,a)==4);a[0]=2;assert(call("USER",513,a)==0);
    a[0]=w;a[1]=1;assert(call("USER",525,a)==1 && call("USER",527,a)==1);
    a[0]=5;a[1]=FAR(0x800);a[2]=16;assert(call("USER",499,a)==0);
    put(0x700,"C:\\WIN",7);a[0]=FAR(0x700);a[1]=FAR(0x710);memset(memory+0x710,0x55,4);
    assert(call("USER",530,a)==0 && get16(0x710)==0 && memory[0x712]==0x55);
    put(0x700,"N:\\SHARE",9);assert(call("USER",530,a)==0 && get16(0x710)==1);
    put(0x700,"SUB",4);assert(call("USER",530,a)==0 && get16(0x710)==0);   /* no drive: the current drive */
    /* DumpIcon16: 32x32, 4 bytes per XOR row: AND 128, XOR 128 bytes */
    uint16_t info[6]={0,0,32,32,4,0x0401};put(0x900,info,12);a[0]=FAR(0x900);a[1]=FAR(0x920);a[2]=FAR(0x924);a[3]=FAR(0x928);
    assert(call("USER",459,a)==0x00800080u && get16(0x920)==268 && get32(0x924)==FAR(0x900+140) && get32(0x928)==FAR(0x900+12));
    /* DriveType16: a CD-ROM is DRIVE_REMOTE and a missing root DRIVE_UNKNOWN in Win16 */
    a[0]=2;assert(call("SHELL",262,a)==3);a[0]=4;assert(call("SHELL",262,a)==4);a[0]=25;assert(call("SHELL",262,a)==0);a[0]=30;assert(call("SHELL",262,a)==0);
}
static void system_parameters(void) {
    /* USER.483: Windows 95/98 BOOL/UINT answers as 16-bit values, three INT16 for the mouse, RECT16, the wallpaper
     * name, NONCLIENTMETRICS in the 16-bit and the 32-bit (cbSize 340) forms, a raw cbSize record, unknown sizes FALSE */
    uint32_t a[4]={0x38,0,FAR(0x100),0};memset(memory+0x100,0x77,8);
    assert(call("USER",483,a)==1 && get16(0x100)==1 && memory[0x102]==0x77);
    a[0]=0x68;assert(call("USER",483,a)==1 && (uint16_t)get16(0x100)==0xffff && memory[0x102]==0x77);
    a[0]=3;assert(call("USER",483,a)==1 && get16(0x100)==6 && get16(0x102)==10 && get16(0x104)==-1 && memory[0x106]==0x77);
    int16_t mouse[3]={-1,2,3};put(0x100,mouse,6);a[0]=4;
    assert(call("USER",483,a)==1 && spi_seen.ints[0]==-1 && spi_seen.ints[2]==3);
    int16_t area[4]={0,0,800,-570};put(0x100,area,8);a[0]=0x2f;
    assert(call("USER",483,a)==1 && spi_seen.rect.right==800 && spi_seen.rect.bottom==-570);
    memset(memory+0x100,'#',32);a[0]=0x73;a[1]=8;
    assert(call("USER",483,a)==1 && !strcmp((char *)memory+0x100,"C:\\WIN\\") && memory[0x108]=='#');
    a[1]=64;assert(call("USER",483,a)==1 && !strcmp((char *)memory+0x100,"C:\\WIN\\CIUKI.BMP"));
    /* NONCLIENTMETRICS16: cbSize 270 (2 + 5 INT16 + LOGFONT16 + 2 INT16 + LOGFONT16 + 2 INT16 + 3 LOGFONT16) */
    memset(memory+0x200,0,400);uint16_t cb16=270;put(0x200,&cb16,2);a[0]=41;a[1]=0;a[2]=FAR(0x200);
    assert(call("USER",483,a)==1 && get16(0x200)==270 && get16(0x202)==1 && get16(0x204)==16 && get16(0x20c)==-11 &&
           !strcmp((char *)memory+0x200+30,"Tahoma"));
    uint32_t cb32=340;memset(memory+0x200,0,400);put(0x200,&cb32,4);
    assert(call("USER",483,a)==1 && get32(0x200)==340 && get32(0x204)==1 && (int32_t)get32(0x200+24)==-11 && !strcmp((char *)memory+0x200+52,"Tahoma"));
    unsigned calls=spi_seen.calls;cb32=100;put(0x200,&cb32,4);
    assert(call("USER",483,a)==0 && spi_seen.calls==calls);   /* an unknown cbSize: FALSE, as USER32 */
    memset(memory+0x200,0,400);put(0x200,&cb16,2);int16_t border=3,height=-13;put(0x202,&border,2);put(0x20c,&height,2);a[0]=0x2a;
    assert(call("USER",483,a)==1 && spi_seen.border==3 && spi_seen.ints[0]==-13);
    /* ANIMATIONINFO: cbSize 8 reaches USER32 as Wine passes it; a 16-bit cbSize 4 is not a size USER32 knows */
    cb32=8;put(0x300,&cb32,4);a[0]=0x48;a[2]=FAR(0x300);assert(call("USER",483,a)==1 && get32(0x304)==1);
    cb32=4;put(0x300,&cb32,4);calls=spi_seen.calls;assert(call("USER",483,a)==0 && spi_seen.calls==calls);
}

/* fx-win16beta win31api.c and the WNet rows: the imports the closure scan of Windows 3.1's and Windows 98 SE's own
 * 16-bit programs found unbound */
static void win31(void) {
    uint32_t a[6];
    /* KERNEL.76 DeletePathName: INT 21h 41h on the OEM name; 0, then HFILE_ERROR once the file is gone */
    files[5]=(struct file){"C:\\WIN\\~WRI0001.TMP",0x20,0,0,1};
    put(0x100,"C:\\WIN\\~WRI0001.TMP",20);a[0]=FAR(0x100);
    assert(call("KERNEL",76,a)==0 && !files[5].live);assert(call("KERNEL",76,a)==0xffff);
    files[1].live=1;put(0x100,"C:\\WIN\\M\xfcSIC.TXT",17);assert(call("KERNEL",76,a)==0 && !files[1].live);   /* ANSI u-umlaut reaches DOS as OEM 81h */
    files[1].live=1;
    /* KERNEL.319 FlushCachedFileHandle: no handle kept; KERNEL.432 FileTimeToLocalFileTime through KERNEL32 */
    a[0]=0x1234;call("KERNEL",319,a);
    uint32_t utc[2]={0x2ac18000u,0x01d4f6b0u};put(0x200,utc,8);memset(memory+0x208,0,8);a[0]=FAR(0x200);a[1]=FAR(0x208);
    assert(call("KERNEL",432,a)==1);uint64_t t=(uint64_t)get32(0x20c)<<32|get32(0x208);
    assert(t==((uint64_t)utc[1]<<32|utc[0])-36000000000ull);
    memset(memory+0x200,0,8);assert(call("KERNEL",432,a)==0);a[1]=0;assert(call("KERNEL",432,a)==0);
    /* USER.198/199 Cascade/TileChildWindows: every child of the parent, no rectangle */
    uint16_t w=handle(W16UI_WINDOW,0x6001);a[0]=w;a[1]=2;
    call("USER",198,a);assert(w31.a[0]==0x6001 && w31.a[1]==2 && !w31.a[2] && !w31.a[3] && !w31.a[4] && w31.a[5]==0xca);
    a[1]=1;call("USER",199,a);assert(w31.a[1]==1 && w31.a[5]==0x7e);
    /* USER.222/223 Get/SetKeyboardState: 256 bytes both ways */
    memset(memory+0x400,0,258);a[0]=FAR(0x400);assert(call("USER",222,a)==1 && memory[0x400]==0x80 && memory[0x4ff]==0x7f && !memory[0x500]);
    memory[0x441]=0x81;assert(call("USER",223,a)==1 && w31.keys[0x41]==0x81 && w31.keys[0xff]==0x7f);
    assert(call("USER",231,a)==0);   /* GetSystemDebugState: no SDS_* state */
    /* USER.320 SysErrorBox: a system-modal stop box with the set holding the buttons; the answer is the button's place */
    put(0x100,"Cannot read drive A:",21);put(0x140,"System Error",13);
    a[0]=FAR(0x100);a[1]=FAR(0x140);a[2]=5;a[3]=0x8002;a[4]=0;box_answer=4;   /* Retry, Cancel (default) */
    assert(call("USER",320,a)==1 && w31.a[1]==(0x1000u|0x10u|5u|0x100u) && !strcmp(w31.text[0],"Cannot read drive A:") && !strcmp(w31.text[1],"System Error"));
    box_answer=2;assert(call("USER",320,a)==2);
    a[2]=6;a[3]=5;a[4]=7;box_answer=5;   /* Abort, Retry, Ignore */
    assert(call("USER",320,a)==3 && (w31.a[1]&15u)==2u);
    a[2]=1;a[3]=a[4]=0;box_answer=1;assert(call("USER",320,a)==1 && (w31.a[1]&15u)==0);
    /* USER.372 GetInternalIconHeader: 12 bytes, or 0 for an animated cursor */
    put(0x500,"\x10\x00\x10\x00\x20\x00\x20\x00\x04\x00\x01\x04",12);memset(memory+0x520,0,12);a[0]=FAR(0x500);a[1]=FAR(0x520);
    assert(call("USER",372,a)==1 && !memcmp(memory+0x500,memory+0x520,12));
    put(0x500,"anih",4);memset(memory+0x520,0,12);assert(call("USER",372,a)==0 && !memory[0x520]);
    /* USER.456 LoadIconHandler: the locked resource as a 3.0 (new) or 2.0 icon */
    memory[0x3000]=0x28;a[0]=0x0b06;a[1]=1;uint16_t icon=(uint16_t)call("USER",456,a);
    uintptr_t native=0;assert(icon && w16ui_handle32(&ui,W16UI_ICON,icon,&native) && native==0xc101);
    assert(w31.a[0]==40 && w31.a[1]==1 && w31.a[2]==0x00030000u && !w31.a[3] && !w31.a[4] && !w31.a[5] && w31.a[6]==0x28);
    a[1]=0;call("USER",456,a);assert(w31.a[2]==0x00020000u);
    /* USER.604 BroadcastSystemMessage: the recipients DWORD goes in and comes back */
    uint32_t recipients=0x18;put(0x600,&recipients,4);a[0]=0x10;a[1]=FAR(0x600);a[2]=0x1a;a[3]=0;a[4]=0x12345678;
    assert(call("USER",604,a)==1 && w31.a[0]==0x10 && w31.a[1]==0x18 && w31.a[2]==0x1a && w31.a[4]==0x12345678 && get32(0x600)==0x10);
    a[1]=0;assert(call("USER",604,a)==1 && w31.a[1]==0xdead);
    /* USER.501-511/533/534: print jobs and logon without a network driver; USER.516 WNetGetUser through MPR */
    for(unsigned o=501;o<=511;o++){a[0]=FAR(0x100);a[1]=FAR(0x140);a[2]=1;a[3]=FAR(0x180);assert(call("USER",o,a)==1);}
    assert(call("USER",533,a)==1 && call("USER",534,a)==1);
    int16_t size=64;put(0x700,&size,2);memset(memory+0x710,'#',16);a[0]=FAR(0x710);a[1]=FAR(0x700);
    assert(call("USER",516,a)==0 && !strcmp((char *)memory+0x710,"CiukiUser") && get16(0x700)==10);
    size=4;put(0x700,&size,2);memset(memory+0x710,'#',16);
    assert(call("USER",516,a)==3 && get16(0x700)==11 && memory[0x710]=='#');   /* WN_MORE_DATA and the size needed */
    a[0]=0;assert(call("USER",516,a)==4);   /* WN_BAD_POINTER */
    /* SHELL.36 ExtractAssociatedIcon: the document's program's first icon, its path and index written back */
    put(0x800,"NOTE.TXT",9);uint16_t index=3;put(0x880,&index,2);a[0]=0;a[1]=FAR(0x800);a[2]=FAR(0x880);find_answer=42;
    icon=(uint16_t)call("SHELL",36,a);assert(w16ui_handle32(&ui,W16UI_ICON,icon,&native) && native==0xc201);
    assert(!strcmp((char *)memory+0x800,"C:\\WIN\\NOTEPAD.EXE") && get16(0x880)==0);
    put(0x800,"C:\\WIN\\PROGMAN.EXE",19);index=2;put(0x880,&index,2);
    icon=(uint16_t)call("SHELL",36,a);assert(w16ui_handle32(&ui,W16UI_ICON,icon,&native) && native==0xc303 && get16(0x880)==2);
    put(0x800,"NOTE.TXT",9);find_answer=2;icon=(uint16_t)call("SHELL",36,a);
    assert(w16ui_handle32(&ui,W16UI_ICON,icon,&native) && native==0xc401 && !strcmp((char *)memory+0x800,"NOTE.TXT"));
    /* SHELL.38 FindEnvironmentString: the value's far address in the task's environment, names without case */
    memcpy(memory+0x2000,"PATH=C:\\WIN\0WINDIR=C:\\WIN\0TEMP=C:\\T\0EMPTY\0\0",43);
    put(0x100,"windir",7);a[0]=FAR(0x100);assert(call("SHELL",38,a)==FAR(0x2013));
    put(0x100,"EMPTY",6);assert(call("SHELL",38,a)==FAR(0x2029));
    put(0x100,"PAT",4);assert(call("SHELL",38,a)==0);put(0x100,"NONE",5);assert(call("SHELL",38,a)==0);
    /* SHELL.39 InternalExtractIcon: a fixed block of HICON16s; -1 is the count; a file without icons is no block */
    put(0x800,"C:\\WIN\\PROGMAN.EXE",19);a[0]=0;a[1]=FAR(0x800);a[2]=1;a[3]=3;
    uint16_t block=(uint16_t)call("SHELL",39,a);assert(block==0x0a06 && w31.a[0]==1);
    for(unsigned i=0;i<3;i++){uint16_t h;memcpy(&h,memory+0xa000+i*2,2);assert(w16ui_handle32(&ui,W16UI_ICON,h,&native) && native==0xc500+i);}
    a[2]=0xffff;a[3]=1;uint16_t count=(uint16_t)call("SHELL",39,a);assert(count==0x0a0e && get16(0xa400)==9);
    a[2]=0;a[3]=0;assert(call("SHELL",39,a)==0);
    put(0x800,"NOTE.TXT",9);a[3]=2;assert(call("SHELL",39,a)==0);
    a[0]=block;uint32_t r;assert(kernel_op(0,17,a,&r));a[0]=count;assert(kernel_op(0,17,a,&r));
    a[0]=w;a[1]=2;assert(call("SHELL",102,a)==0);   /* RegisterShellHook: no WH_SHELL hook */
    /* GDI.367 AnimatePalette: the PALETTEENTRY run; MMSYSTEM.1226 mmioRename */
    uint16_t palette=handle(W16UI_GDI,0xd001);put(0x900,"\x01\x02\x03\x01\x04\x05\x06\x01",8);a[0]=palette;a[1]=10;a[2]=2;a[3]=FAR(0x900);
    call("GDI",367,a);assert(w31.a[0]==0xd001 && w31.a[1]==10 && w31.a[2]==2 && !memcmp(w31.text[0],"\x01\x02\x03\x01\x04\x05\x06\x01",8));
    put(0x100,"OLD.WAV",8);put(0x140,"NEW.WAV",8);a[0]=FAR(0x100);a[1]=FAR(0x140);a[2]=0;a[3]=0;
    assert(call("MMSYSTEM",1226,a)==0 && !strcmp(w31.text[0],"OLD.WAV") && !strcmp(w31.text[1],"NEW.WAV"));
    uint8_t info[48]={0};memcpy(info+4,"DOS ",4);put(0x980,info,48);a[2]=FAR(0x980);a[3]=0;
    assert(call("MMSYSTEM",1226,a)==0 && w31.a[1]==0x20534f44u);   /* the FOURCC reaches MMIOINFO */
    info[8]=0x34;info[10]=0x12;put(0x980,info,48);assert(call("MMSYSTEM",1226,a)==1);   /* a 16-bit procedure: MMSYSERR_ERROR */
    /* GDI.467 UnicodeToAnsi: through the NUL, an unmappable character as 1Fh; the bytes written, NUL included */
    static const uint16_t wide[]={'A','b',0xe9,0x4e2d,0};put(0xa00,wide,sizeof(wide));memset(memory+0xa40,'#',8);
    a[0]=FAR(0xa00);a[1]=FAR(0xa40);assert(call("GDI",467,a)==5 && !memcmp(memory+0xa40,"Ab\xe9\x1f\0#",6));
    for(unsigned i=0;i<300;i++)memcpy(memory+0x1000+2*i,"x\0",2);memset(memory+0x1000+600,0,2);memset(memory+0x1400,'#',304);
    a[0]=FAR(0x1000);a[1]=FAR(0x1400);assert(call("GDI",467,a)==301 && memory[0x1400+299]=='x' && !memory[0x1400+300] && memory[0x1400+301]=='#');
    a[0]=0;assert(call("GDI",467,a)==0);
    /* USER.251-257 installable drivers (Wine 10.0 mmsystem.dll16/driver.c, Windows 98 SE USER.EXE) */
    driver.load_answer=1;driver.open_answer=0x00010002;
    put(0x100,"SNDDRV.DRV",11);a[0]=FAR(0x100);a[1]=0;a[2]=0x55;
    uint16_t first=(uint16_t)call("USER",252,a);   /* a module file: DRV_LOAD, DRV_ENABLE, DRV_OPEN(0, lParam2) */
    assert(first && driver.count==3 && driver.message[0]==1 && driver.message[1]==2 && driver.message[2]==3);
    assert(!driver.id[0] && driver.handle[0]==first && !driver.p1[2] && driver.p2[2]==0x55 && modules16.loads==1);
    driver.open_answer=0x00010003;put(0x100,"Wave",5);a[2]=0;
    uint16_t second=(uint16_t)call("USER",252,a);  /* not a file: SYSTEM.INI [Drivers] Wave=file parameters; DRV_OPEN only */
    assert(second && second!=first && driver.count==4 && driver.message[3]==3 && !strcmp(driver.parameters,"opt=1"));
    assert(!strcmp(modules16.last,"SNDDRV.DRV") && modules16.loads==2);
    put(0x140,"Boot.Description",17);put(0x100,"Midi",5);a[1]=FAR(0x140);driver.open_answer=0x00010004;
    uint16_t third=(uint16_t)call("USER",252,a);   /* a named section: its key only */
    assert(third && driver.count==5 && !driver.p1[4] && modules16.loads==3);
    put(0x100,"Nothing",8);assert(call("USER",252,a)==0 && driver.count==5);
    a[0]=second;a[1]=0x0800;a[2]=1;a[3]=2;assert(call("USER",251,a)==0x12345678);   /* SendDriverMessage */
    assert(driver.id[5]==0x00010003 && driver.handle[5]==second && driver.p1[5]==1 && driver.p2[5]==2);
    a[0]=0x4444;assert(call("USER",251,a)==0 && driver.count==6);
    a[0]=first;assert(call("USER",254,a)==0x1230);a[0]=0x4444;assert(call("USER",254,a)==0);
    uint8_t dinfo[134]={134};put(0xb00,dinfo,134);a[0]=second;a[1]=FAR(0xb00);
    assert(call("USER",256,a)==1 && get16(0xb02)==second && get16(0xb04)==0x1230 && !strcmp((char *)memory+0xb06,"Wave"));
    dinfo[0]=100;put(0xb00,dinfo,134);assert(call("USER",256,a)==0);a[0]=0x4444;dinfo[0]=134;put(0xb00,dinfo,134);assert(call("USER",256,a)==0);
    a[0]=0;a[1]=0;assert(call("USER",257,a)==first);a[0]=first;assert(call("USER",257,a)==second);
    a[0]=third;assert(call("USER",257,a)==0);a[0]=0;a[1]=2;assert(call("USER",257,a)==third);a[0]=second;assert(call("USER",257,a)==first);
    a[0]=0;a[1]=1;assert(call("USER",257,a)==first);a[0]=first;assert(call("USER",257,a)==0);   /* GND_FIRSTINSTANCEONLY */
    a[0]=0;a[1]=4;assert(call("USER",257,a)==0);
    a[0]=first;a[1]=7;a[2]=8;assert(call("USER",253,a)==1);   /* CloseDriver: DRV_CLOSE; the module still has instances */
    assert(driver.count==7 && driver.message[6]==4 && driver.id[6]==0x00010002 && driver.p1[6]==7 && driver.p2[6]==8 && modules16.frees==1);
    a[0]=second;assert(call("USER",253,a)==1 && driver.count==8 && modules16.frees==2);
    a[0]=third;assert(call("USER",253,a)==1);   /* the last instance: DRV_CLOSE, DRV_DISABLE, DRV_FREE */
    assert(driver.count==11 && driver.message[8]==4 && driver.message[9]==5 && driver.message[10]==6 && !driver.id[9] && modules16.frees==3);
    assert(call("USER",253,a)==0);a[1]=0;a[0]=0;assert(call("USER",257,a)==0);
    driver.count=0;driver.open_answer=0;put(0x100,"SNDDRV.DRV",11);a[0]=FAR(0x100);a[1]=0;a[2]=0;
    assert(call("USER",252,a)==0 && driver.count==5 && driver.message[3]==5 && driver.message[4]==6 && modules16.frees==4);   /* DRV_OPEN refused */
    driver.count=0;driver.load_answer=0;
    assert(call("USER",252,a)==0 && driver.count==1 && driver.message[0]==1 && modules16.frees==5);   /* DRV_LOAD refused */
    put(0x100,"NODRV.DLL",10);assert(call("USER",252,a)==0 && driver.count==1 && modules16.loads==5);   /* no DRIVERPROC */
    a[0]=0;assert(call("USER",252,a)==0);
    /* the list has no fixed bound: 128 instances open (it grew past 64 twice); when the group's heap cannot hold the
     * grown list, OpenDriver is NULL before the module loads and no DriverProc runs; closing them all frees the list */
    driver.load_answer=1;driver.open_answer=0x00020000;put(0x100,"SNDDRV.DRV",11);a[1]=0;a[2]=0;
    uint16_t opened[128];unsigned loads_before=modules16.loads,live_before=live;
    for(unsigned i=0;i<128;i++){driver.count=0;a[0]=FAR(0x100);opened[i]=(uint16_t)call("USER",252,a);assert(opened[i]);}
    for(unsigned i=1;i<128;i++)assert(opened[i]!=opened[i-1]);
    assert(live==live_before+1 && modules16.loads==loads_before+128);
    refuse_from=20000;driver.count=0;a[0]=FAR(0x100);
    assert(call("USER",252,a)==0 && !driver.count && modules16.loads==loads_before+128);
    refuse_from=0;
    a[0]=0;a[1]=1;assert(call("USER",257,a)==opened[0]);   /* GetNextDriver(0, GND_FIRSTINSTANCEONLY): the first */
    a[0]=0;a[1]=2;assert(call("USER",257,a)==opened[127]);   /* GND_REVERSE from 0: the last */
    for(unsigned i=0;i<128;i++){driver.count=0;a[0]=opened[i];a[1]=a[2]=0;assert(call("USER",253,a)==1);}
    assert(driver.count==3 && driver.message[0]==4 && driver.message[2]==6 && modules16.frees==modules16.loads);
    assert(live==live_before);
    /* USER.255 DefDriverProc, Windows 98 SE's table: 1 for LOAD, ENABLE, DISABLE, FREE, INSTALL and message 10h; 0 for
     * DRV_POWER (0Fh) and the rest (review r1 F5) */
    static const uint16_t yes[]={1,2,5,6,9,16},no[]={0,3,4,7,8,10,11,15,17,0x800};
    a[0]=0x00010002;a[1]=first;a[3]=a[4]=0;
    for(unsigned i=0;i<sizeof(yes)/sizeof(*yes);i++){a[2]=yes[i];assert(call("USER",255,a)==1);}
    for(unsigned i=0;i<sizeof(no)/sizeof(*no);i++){a[2]=no[i];assert(call("USER",255,a)==0);}
    a[1]=0;a[2]=1;assert(call("USER",255,a)==0);   /* hDriver 0: ERR_BAD_HDRVR, DX:AX 0 */
    /* USER.464 DragObject (Wine 10.0 user.exe16/user.c DragObject16, DRAG_QueryUpdate16) */
    uint16_t scope=handle(W16UI_WINDOW,0x7001),child=handle(W16UI_WINDOW,0x7002),source=handle(W16UI_WINDOW,0x7003);
    uint16_t native_window=handle(W16UI_WINDOW,0x7004),drag_icon=handle(W16UI_CURSOR,0xc777);
    for(unsigned k=0;k<3;k++){unsigned i=W16UI_CALLBACKS-1-k;assert(!ui.callbacks[i].used);
        ui.callbacks[i]=(struct w16ui_callback){(0x1111u*(k+1))<<16,0x9001+k,ui.owner,0x0457,1,W16UI_PROC_WINDOW};}
    drag_step(0x200,20,10);   /* over the scope itself, which refuses: the "no" cursor, no scope */
    drag_step(0x200,70,10);   /* over the child, which accepts: WM_DRAGSELECT 1 */
    drag_step(0x200,80,20);   /* still the child: WM_DRAGMOVE */
    drag_step(0x202,80,20);   /* the release: WM_DROPOBJECT to the child */
    drag.child_accepts=1;
    a[0]=scope;a[1]=source;a[2]=2 /* DRAGOBJ_DATA */;a[3]=0x0a06;a[4]=0x0040;a[5]=drag_icon;
    assert(call("USER",464,a)==0x1234 && drag.next==4);
    assert(drag.captured==0x7003 && drag.released==1 && drag.show_count==2 && drag.shows[0]==1 && !drag.shows[1]);
    assert(drag.cursor_count==6 && drag.cursors[0]==0xc777 && drag.cursors[1]==0xb000 && drag.cursors[2]==0xc777 &&
           drag.cursors[4]==0xc777 && drag.cursors[5]==0xa999);
    /* 1st message: QUERYDROPOBJECT to the scope (client point, hScope itself, wParam 0), DRAGLOOP 0 to the source */
    assert(drag.message[0]==0x22b && drag.hwnd[0]==scope && drag.proc[0]==0x11110000u && !drag.wparam[0] && drag.scope[0]==scope);
    assert(drag.message[1]==0x22d && drag.hwnd[1]==source && !drag.wparam[1] && !drag.scope[1] && drag.pt[1][0]==20 && drag.pt[1][1]==10);
    /* 2nd: the child first (its client point), accepted; DRAGLOOP 1; DRAGSELECT 1 to the child */
    assert(drag.message[2]==0x22b && drag.hwnd[2]==child && drag.proc[2]==0x22220000u && drag.pt[2][0]==20 && drag.pt[2][1]==10);
    assert(drag.message[3]==0x22d && drag.wparam[3]==1 && drag.scope[3]==child);
    assert(drag.message[4]==0x22e && drag.hwnd[4]==child && drag.wparam[4]==1);
    /* 3rd and 4th: the child again, WM_DRAGMOVE; then WM_DROPOBJECT with the source in wParam */
    assert(drag.message[5]==0x22b && drag.message[6]==0x22d && drag.message[7]==0x22f && drag.hwnd[7]==child);
    assert(drag.message[8]==0x22b && drag.message[9]==0x22d && drag.message[10]==0x22f);
    assert(drag.message[11]==0x22a && drag.hwnd[11]==child && drag.wparam[11]==source && drag.count==12);
    uint8_t dragged[18];memcpy(dragged,memory+(drag.lparam[11]&0xffff),18);
    assert(get16(drag.lparam[11]&0xffff)==source && dragged[4]==2 && dragged[6]==0x40 && dragged[8]==0x06 && dragged[9]==0x0a);
    assert(!blocks[0].h && !blocks[1].h);   /* the DRAGINFO block is freed */
    /* Nobody accepts: no drop, 0; leaving the child sends WM_DRAGSELECT 0 with the previous DRAGINFO */
    memset(&drag,0,sizeof(drag));drag_step(0x200,70,10);drag_step(0x200,20,10);drag_step(0x202,20,10);
    drag.child_accepts=1;assert(call("USER",464,a)==0 && drag.next==3);
    assert(drag.message[0]==0x22b && drag.hwnd[0]==child && drag.message[1]==0x22d && drag.wparam[1]==1);
    assert(drag.message[2]==0x22e && drag.hwnd[2]==child && drag.wparam[2]==1);
    assert(drag.message[3]==0x22b && drag.hwnd[3]==scope && drag.message[4]==0x22d && !drag.wparam[4]);
    assert(drag.message[5]==0x22e && drag.hwnd[5]==child && !drag.wparam[5] && drag.lparam[5]==drag.lparam[4]+18);
    assert(drag.message[6]==0x22b && drag.message[7]==0x22d && drag.count==8);
    /* A dead queue ends the drag without a drop */
    memset(&drag,0,sizeof(drag));assert(call("USER",464,a)==0 && !drag.count && drag.released==1);
    /* DefWindowProc16 of the drag messages: WS_EX_ACCEPTFILES accepts, WM_DROPOBJECT is DRAG_FILE */
    a[0]=native_window;a[1]=0x22b;a[2]=0;a[3]=0;assert(call("USER",107,a)==1);
    a[0]=child;assert(call("USER",107,a)==0);a[1]=0x22a;assert(call("USER",107,a)==0x454c4946);
    for(unsigned k=0;k<3;k++)ui.callbacks[W16UI_CALLBACKS-1-k].used=0;
}
/* USER.606 FormatMessage (win98api.c: Wine 10.0 FormatMessage16 with 16-bit inserts; Windows 98 SE's observed answers) */
static void text_at(unsigned at,const char *s){put(at,s,(unsigned)strlen(s)+1);}
static unsigned format16(uint32_t flags,uint32_t source,unsigned id,uint32_t buffer,unsigned size,uint32_t args){
    const uint32_t a[7]={flags,source,id,0,buffer,size,args};return (unsigned)call("USER",606,a);}
static int formatted(unsigned length,const char *expected){return length==strlen(expected) && !strcmp((char *)memory+0x9800,expected);}
static void format_message(void) {
    text_at(0x9000,"A.TXT");text_at(0x9010,"C:\\");text_at(0x9020,"x");text_at(0x9030,"y");text_at(0x9040,"there");text_at(0x9050,"C");
    const uint32_t inserts[]={FAR(0x9000),FAR(0x9010),7};put(0x9400,inserts,sizeof(inserts));
    text_at(0x9100,"Copy %1 to %2!s! (%3!d! files)%0 ignored");
    assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)),"Copy A.TXT to C:\\ (7 files)"));
    const uint32_t swap[]={FAR(0x9020),FAR(0x9030)};put(0x9400,swap,sizeof(swap));   /* inserts read once, in any order */
    text_at(0x9100,"%2 %1 %2");assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)),"y x y"));
    uint32_t numbers[10];for(unsigned i=0;i<10;i++)numbers[i]=i+1;put(0x9400,numbers,sizeof(numbers));
    text_at(0x9100,"%10!d!|%1!d!|%2!lu!");assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)),"10|1|2"));
    /* escapes, and a line end in the text is CR LF with width 0 */
    text_at(0x9100,"a%!b%tc%bd%re%%f%.g%\nh");assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,0),"a!b\tc d\re%f.g\r\nh"));
    text_at(0x9100,"l1\r\nl2\nl3\rl4");assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,0),"l1\r\nl2\r\nl3\r\nl4"));
    /* a width breaks at a space at or past it, a CR (LF) is a space, a bare LF still CR LF; a tab moves to a multiple of 8 */
    text_at(0x9100,"aaaa bbbb cccc dddd");assert(formatted(format16(0x408,FAR(0x9100),0,FAR(0x9800),64,0),"aaaa bbbb\r\ncccc dddd"));
    text_at(0x9100,"%tab cd");assert(formatted(format16(0x408,FAR(0x9100),0,FAR(0x9800),64,0),"\tab\r\ncd"));
    text_at(0x9100,"x\r\ny\nz w");assert(formatted(format16(0x4ff,FAR(0x9100),0,FAR(0x9800),64,0),"x y\r\nz w"));
    /* FORMAT_MESSAGE_IGNORE_INSERTS or no arguments: the insert as written (%n!s! as %n), "%%" kept only when ignoring */
    text_at(0x9100,"%1 and %2!d! %% %3!s!");
    assert(formatted(format16(0x600,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)),"%1 and %2!d! %% %3"));
    assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,0),"%1 and %2!d! % %3"));
    /* '*': the insert's DWORD first, then the DWORD after the last one read, in wsprintf's order; a negative width is
     * the '-' flag; a %s insert is a far pointer the 16-bit wsprintf reads (Wine gave it to the host vsnprintf) */
    const uint32_t starred[]={5,42,(uint32_t)-4,7,8,3,FAR(0x9000)};put(0x9400,starred,sizeof(starred));
    text_at(0x9100,"[%1!*d!][%3!*d!][%5!*.*s!]");
    assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)),"[   42][7   ][     A.T]"));
    /* an insert wsprintf cannot print, or longer than its 1024-byte buffer: 0, the group goes on */
    memset(memory+0xa000,'z',1100);memory[0xa000+1100]=0;
    const uint32_t long_text[]={FAR(0xa000),FAR(0xa000)};put(0x9400,long_text,sizeof(long_text));
    text_at(0x9100,"%1");assert(!format16(0x500,FAR(0x9100),0,FAR(0x9800),0,FAR(0x9400)) && !ui.error);
    text_at(0x9100,"%1!.10s!");assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)),"zzzzzzzzzz"));
    text_at(0x9100,"%1!f!");assert(!format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)) && !ui.error);
    /* refusals: three '*', a 31-byte format, an unterminated format, a trailing '%', language, null buffer, flags above
     * 3FFFh, no source, a text that does not fit nSize with its NUL (the buffer stays as it was) */
    static const char *const bad[]={"%1!***d!","%1!aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa!","%1!abc","abc%"};
    for(unsigned i=0;i<4;i++){text_at(0x9100,bad[i]);assert(!format16(0x400,FAR(0x9100),0,FAR(0x9800),64,FAR(0x9400)));}
    text_at(0x9100,"%1!aaaaaaaaaaaaaaaaaaaaaaaaaaaaas!");   /* 30 bytes: accepted */
    assert(formatted(format16(0x600,FAR(0x9100),0,FAR(0x9800),64,0),"%1!aaaaaaaaaaaaaaaaaaaaaaaaaaaaas!"));
    text_at(0x9100,"Hello world");
    {const uint32_t a[7]={0x400,FAR(0x9100),0,1,FAR(0x9800),64,0};assert(!call("USER",606,a));}
    assert(!format16(0x400,FAR(0x9100),0,0x9800,64,0) && !format16(0x4400,FAR(0x9100),0,FAR(0x9800),64,0));
    assert(!format16(0,FAR(0x9100),0,FAR(0x9800),64,0) && !format16(0x400,0x9100,0,FAR(0x9800),64,0));
    memset(memory+0x9800,'#',16);assert(!format16(0x400,FAR(0x9100),0,FAR(0x9800),11,0) && memory[0x9800]=='#');
    assert(formatted(format16(0x400,FAR(0x9100),0,FAR(0x9800),12,0),"Hello world"));
    /* FROM_HMODULE: the module's string table; FROM_SYSTEM: USER's table, which the builtin USER does not carry */
    const uint32_t drive[]={FAR(0x9050)};put(0x9400,drive,sizeof(drive));
    assert(formatted(format16(0x800,0x1230,0x51,FAR(0x9800),64,FAR(0x9400)),"Disk C full\r\n"));
    assert(!format16(0x800,0,0x51,FAR(0x9800),64,FAR(0x9400)) && !format16(0x800,0x1230,0x52,FAR(0x9800),64,FAR(0x9400)));
    assert(!format16(0x1000,0,0x51,FAR(0x9800),64,FAR(0x9400)) && !local16.allocs);
    /* FORMAT_MESSAGE_ALLOCATE_BUFFER: a LocalAlloc(LMEM_ZEROINIT) block of the caller's DS, its handle in *lpBuffer */
    const uint32_t there[]={FAR(0x9040)};put(0x9400,there,sizeof(there));
    text_at(0x9100,"Hi %1");memset(memory+0x9800,0x55,4);
    assert(format16(0x500,FAR(0x9100),0,FAR(0x9800),0,FAR(0x9400))==8 && (uint16_t)get16(0x9800)==0x9c00);
    assert(!strcmp((char *)memory+0x9c00,"Hi there") && local16.flags==0x40 && local16.bytes==9 && local16.allocs==1);
    local16.live=0;
    text_at(0x9100,"%0");memset(memory+0x9800,0x55,4);   /* an empty text: no block, *lpBuffer 0 */
    assert(!format16(0x500,FAR(0x9100),0,FAR(0x9800),0,0) && !get16(0x9800) && local16.allocs==1 && !local16.frees && !local16.live);
    /* ALLOCATE_BUFFER: up to 7FFDh bytes; the 16-bit growth of the target past its first blocks */
    memset(memory+0xa000,'q',300);memory[0xa000+300]=0;text_at(0x9100,"%1%1%1");
    const uint32_t q[]={FAR(0xa000)};put(0x9400,q,sizeof(q));memset(memory+0x9800,0x55,4);
    assert(format16(0x500,FAR(0x9100),0,FAR(0x9800),0,FAR(0x9400))==900 && local16.bytes==901 && local16.allocs==2);
    local16.live=0;
}
/* fx-win16beta round 3: SHELL.400 SHFormatDrive and SHELL.401 SHCheckDrive run Files' Format dialog and ScanDisk as
 * a modal child: the command line, the owner disabled and enabled again, the caller's messages dispatched, the
 * group's wake polled, a WM_QUIT posted again, the exit code mapped; the bridge failures end the call. */
static void sh_reset(uint32_t exit_code){
    memset(&sh,0,sizeof(sh));sh.exit_code=exit_code;
}
static void sh_message(HWND h,unsigned message,uintptr_t wp,intptr_t lp){
    assert(sh.queued<8);MSG m={0};m.hwnd=h;m.message=message;m.wParam=wp;m.lParam=lp;sh.queue[sh.queued++]=m;}
static void sh_fails(unsigned ordinal,const uint32_t *a,const char *reason){
    const struct w16ui_export *e=w16ui_find_export("SHELL",ordinal,0);assert(e);
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t out=0x5a5a5a5a;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    assert(!w16ui_special(&ui,e,a,&scope,&out) && ui.reason && !strcmp(ui.reason,reason));
    w16ui_cancel(&ui,&scope);assert(!temp_live);
}
static void shell_dialogs(void) {
    ui.ops.poll=sh_poll;ui.ops.escaping=sh_escaping;ui.ops.diagnostic=sh_diagnostic;
    const struct w16ui_export *format=w16ui_find_export("SHELL",400,0),*check=w16ui_find_export("SHELL",401,0);
    assert(format && check && w16ui_win98_owned(format) && w16ui_win98_owned(check));
    assert(format->stack_bytes==8 && !strcmp(format->arguments,"Wwww") && format->result=='l');
    assert(check->stack_bytes==14 && !strcmp(check->arguments,"Wllp") && check->result=='l');
    assert(w16ui_find_export("SHELL",0,"SHFORMATDRIVE")==format && w16ui_find_export("SHELL",0,"SHCHECKDRIVE")==check);
    uint16_t child=handle(W16UI_WINDOW,0x6002);
    /* Format A: with SHFMT_OPT_FULL and bit 15 (cleared, as Windows 98's SHELL.DLL does): the owner's top-level window
     * is disabled, a paint, the group's wake and a WM_QUIT arrive while the dialog is up; 0 is the completed format */
    sh_reset(0);
    sh_message((HWND)0x6001,0x000f,0,0);sh_message(0,W16UI_WAKE_MESSAGE,W16UI_WAKE_PARAM,0);sh_message(0,0x0012,7,0);
    uint32_t a[4]={child,0,0xffff,0x8001};
    assert(call("SHELL",400,a)==0 && !strcmp(sh.command,"\"/Programs/files\" --format=A:,full"));
    assert(sh.creates==1 && sh.waits==3 && sh.dispatched==1 && sh.seen[0]==0x000f && sh.translated==1 && sh.polls==1);
    assert(sh.enables==2 && !sh.enable_value[0] && sh.enable_value[1] && !sh.disabled);
    assert(sh.closes==2 && sh.closed[0]==0x9002 && sh.closed[1]==0x9001 && sh.exits==1);
    assert(sh.quits==1 && sh.quit_code==7 && sh.quit_enabled);
    /* Z: with Full and system files; the child's outcomes: SHFMT_NOFORMAT, SHFMT_CANCEL, SHFMT_ERROR; any other exit
     * (a usage error, the window that could not open) is SHFMT_ERROR */
    static const struct {uint32_t code,answer;} formats[]={{0xfd,0xfffffffdu},{0xfe,0xfffffffeu},{0xff,0xffffffffu},{1,0xffffffffu},{2,0xffffffffu}};
    for(unsigned k=0;k<sizeof(formats)/sizeof(*formats);k++) {
        sh_reset(formats[k].code);a[1]=25;a[3]=3;
        assert(call("SHELL",400,a)==formats[k].answer && !strcmp(sh.command,"\"/Programs/files\" --format=Z:,full,sysonly"));
        assert(sh.waits==1 && sh.enables==2 && !sh.quits && sh.closes==2);
    }
    /* No drive 26; a Files that cannot start; no owner window; an owner already disabled stays disabled */
    sh_reset(0);a[1]=26;assert(call("SHELL",400,a)==0xfffffffdu && !sh.creates && !sh.enables);
    sh_reset(0);sh.create_error=2;a[1]=0;a[3]=0;assert(call("SHELL",400,a)==0xffffffffu && sh.creates==1 && !sh.enables && !sh.closes);
    sh_reset(0);a[0]=0;a[3]=2;assert(call("SHELL",400,a)==0 && !strcmp(sh.command,"\"/Programs/files\" --format=A:,sysonly") && !sh.enables);
    sh_reset(0);sh.disabled=1;a[0]=child;assert(call("SHELL",400,a)==0 && sh.enables==1 && !sh.enable_value[0] && sh.disabled);
    /* SCANDSKW's default check of C: and D: (options 2000h): a WORD 0 at the result first, Table 10.7's codes after */
    static const struct {uint32_t code,answer;} checks[]={{0,0},{1,1},{0xfa,0xfffffffau},{0xfb,0xfffffffbu},{0xfc,0xfffffffcu},
        {0xfd,0xfffffffdu},{0xfe,0xfffffffeu},{0xff,0xffffffffu},{0x42,0xffffffffu}};
    for(unsigned k=0;k<sizeof(checks)/sizeof(*checks);k++) {
        sh_reset(checks[k].code);memset(memory+0x300,0xff,4);
        uint32_t b[4]={child,0x2000,0x0c,FAR(0x300)};
        assert(call("SHELL",401,b)==checks[k].answer && !strcmp(sh.command,"\"/Programs/scandisk\" C: D:"));
        assert(get16(0x300)==0 && memory[0x302]==0xff && sh.enables==2 && sh.closes==2 && sh.exits==1);
    }
    /* /N /P (A002h), UNINSTAL's 01088010h with a NULL result, no drive (ScanDisk's own default) and bits past Z: */
    sh_reset(0);uint32_t b[4]={child,0xa002,0x04,0};
    assert(call("SHELL",401,b)==0 && !strcmp(sh.command,"\"/Programs/scandisk\" --preview --noninteractive C:"));
    sh_reset(1);b[1]=0x01088010;assert(call("SHELL",401,b)==1 && !strcmp(sh.command,"\"/Programs/scandisk\" --noninteractive C:"));
    sh_reset(0);b[1]=0x100000;b[2]=0xfc000000u|1u|(1u<<25);
    assert(call("SHELL",401,b)==0 && !strcmp(sh.command,"\"/Programs/scandisk\" --noninteractive A: Z:"));
    sh_reset(0);b[1]=0x2000;b[2]=0;assert(call("SHELL",401,b)==0 && !strcmp(sh.command,"\"/Programs/scandisk\""));
    /* ScanDisk that cannot start: not found is FAh (DSKMAINT.DLL cannot be loaded), no memory FBh, else FFh */
    static const struct {uint32_t error,answer;} starts[]={{2,0xfffffffau},{3,0xfffffffau},{8,0xfffffffbu},{14,0xfffffffbu},{5,0xffffffffu}};
    for(unsigned k=0;k<sizeof(starts)/sizeof(*starts);k++){sh_reset(0);sh.create_error=starts[k].error;b[2]=4;
        assert(call("SHELL",401,b)==starts[k].answer && sh.creates==1 && !sh.enables);}
    /* /SAGESET:n and /SAGERUN:n need a Maintenance Wizard settings set: FFFFFFFFh, nothing started, a diagnostic */
    sh_reset(0);b[1]=0x04002000;b[2]=3;b[3]=FAR(0x300);memset(memory+0x300,0xff,2);
    assert(call("SHELL",401,b)==0xffffffffu && !sh.creates && get16(0x300)==0 && sh.diagnostics==1 &&
           !strcmp(sh.diagnostic,"win16-checkdrive-settings-set") && sh.diagnostic_code==4);
    sh_reset(0);b[1]=0x08000000;assert(call("SHELL",401,b)==0xffffffffu && !sh.creates && sh.diagnostic_code==8);
    /* A result pointer the task does not own fails before anything starts */
    sh_reset(0);b[1]=0x2000;b[3]=0x00570000u;sh_fails(401,b,"win16-buffer-write");assert(!sh.creates);
    /* A task told to end (TerminateApp) stops waiting after the message it was dispatching: the owner is enabled
     * again, the handles closed, the child left to finish; a wait or a poll that fails ends the call too */
    sh_reset(0);sh.escape_after=1;sh_message((HWND)0x6001,0x000f,0,0);sh_message((HWND)0x6001,0x0113,1,0);
    b[3]=0;b[2]=4;sh_fails(401,b,"win16-callback-escaped");
    assert(sh.dispatched==1 && sh.enables==2 && !sh.disabled && sh.closes==2 && !sh.exits && !sh.quits);
    sh_reset(0);sh.wait_error=6;sh_fails(400,a,"win16-shell-program-wait");assert(sh.enables==2 && !sh.disabled && sh.closes==2 && !sh.exits);
    sh_reset(0);sh.poll_fails=1;sh_message(0,W16UI_WAKE_MESSAGE,W16UI_WAKE_PARAM,0);sh_message(0,0x0012,3,0);
    {const struct w16ui_export *e=format;struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t out=0;
     assert(w16ui_begin(&ui,&scope,&empty,0,0) && !w16ui_special(&ui,e,a,&scope,&out));w16ui_cancel(&ui,&scope);}
    assert(sh.polls==1 && sh.enables==2 && sh.closes==2 && !sh.exits && !sh.quits);
    ui.ops.poll=0;ui.ops.escaping=0;ui.ops.diagnostic=0;
}
int main(void) {
    memset(pe_image,0,sizeof(pe_image));pe_image[0]='M';pe_image[1]='Z';pe_image[60]=64;memcpy(pe_image+64,"PE\0\0",4);
    memcpy(ne_image,pe_image,sizeof(ne_image));memcpy(ne_image+64,"NE\0\0",4);
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve,
        .temporary=temporary,.free_temporary=free_temporary,.task_dos=task_dos,.task_environment=task_environment,
        .invoke_words=invoke_words,.identity32=identity32,.identity16=identity16,
        .callback=callback_native,.revoke=callback_revoke,.stub16=stub_native,.free_stub16=stub_free,
        .kernel=kernel_op,.global_lock=global_lock,.global_unlock=global_unlock,.driver_load=driver_load,.driver_free=driver_free,
        .enter16_typed=enter16_typed,.resource=resource};
    w16ui_init(&ui,&ops,0,1);ui.group_handles=1;
    kernel_files();kernel_other();registry();user();gdi();shell();system_parameters();class_longs();directories_and_network();win31();format_message();
    shell_dialogs();
    assert(!ui.depth && !ui.copies && !stray);w16ui_shutdown(&ui);assert(!live);
    puts("PASS fx-win16beta KERNEL files on the task's DOS session: current directory, directories, attributes, long-name search, free space, IsPeFormat");
    puts("PASS fx-win16beta KERNEL GetVersionEx/lstrcatn/FileCDR and KERNEL.216-227 registry (HKEY 0/1, REG_SZ length, RegEnumValue)");
    puts("PASS fx-win16beta USER points, PostAppMessage, caret, GrayString, tabbed text, task windows, deferred positions, icons, scroll info, MDI/dialog defaults, ChangeMenu");
    puts("PASS fx-win16beta USER DlgDirList/DlgDirSelect on the task's directory, WNet without a network driver, DumpIcon; SHELL DriveType");
    puts("PASS fx-win16beta USER.131/132 Get/SetClassLong: GCL_WNDPROC both ways, icons, GCL_MENUNAME string and id");
    puts("PASS fx-win16beta USER.483 SystemParametersInfo: Windows 95/98 BOOL/INT/UINT, mouse, work area, wallpaper, NONCLIENTMETRICS 16/32-bit, cbSize records");
    puts("PASS fx-win16beta win31api.c: DeletePathName, FlushCachedFileHandle, FileTimeToLocalFileTime, Cascade/TileChildWindows, keyboard state, SysErrorBox, GetInternalIconHeader, LoadIconHandler, BroadcastSystemMessage, WNet jobs/user, ExtractAssociatedIcon, FindEnvironmentString, InternalExtractIcon, RegisterShellHook, AnimatePalette, mmioRename, UnicodeToAnsi, installable drivers (Open/Close/SendDriverMessage, DefDriverProc, GetDriverInfo, GetNextDriver), DragObject");
    puts("PASS fx-win16beta USER.606 FormatMessage: inserts through the 16-bit wsprintf, stars, escapes, line breaks, IGNORE_INSERTS, ALLOCATE_BUFFER, FROM_HMODULE, refusals");
    puts("PASS fx-win16beta round 3 SHELL.400 SHFormatDrive and SHELL.401 SHCheckDrive: modal child, owner disabled, messages, wake, WM_QUIT, Table 10.7 and SHFMT answers, SAGESET refusal, escape");
    puts("PASS fx-win16beta GDI coordinate maps, DC origin, LineDDA, ABC widths, PolyPolygon, IsGDIObject, DIB colour tables; SHELL FindExecutable/DoEnvironmentSubst");
    return 0;
}
