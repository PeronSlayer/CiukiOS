/* Independent byte/packing/lifetime oracles. SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fixture {
    uint8_t bytes[65536];
    unsigned live, creates, revokes, fail_after, attempts;
    unsigned guest_live, guest_next, enters;
    unsigned creation;
    unsigned nest, nest_max, nest_declined;   /* win16fix: WM_NCHITTEST burst through DefWindowProc */
    struct w16ui_message last;                /* fx-syscolor: the last message the 16-bit procedure saw */
    char section[64];                         /* fx-syscolor round 2: the 1Ah section string it read */
};
static struct w16ui bridge;
static struct fixture fixture;
static int read16(void *opaque, uint32_t p, void *out, uint32_t n) {
    struct fixture *f = opaque;
    if ((p>>16) != 0x87 || n > 65536u-(p&65535)) return 0;
    memcpy(out,f->bytes+(p&65535),n);
    return 1;
}
static int write16(void *opaque, uint32_t p, const void *in, uint32_t n) {
    struct fixture *f = opaque;
    if ((p>>16) != 0x87 || n > 65536u-(p&65535)) return 0;
    memcpy(f->bytes+(p&65535),in,n);
    return 1;
}
static void *allocate(void *opaque, uint32_t n) {
    struct fixture *f = opaque;
    if (f->fail_after && ++f->attempts == f->fail_after) return 0;
    void *p = malloc(n);
    assert(p);
    f->live++;
    return p;
}
static void release(void *opaque, void *p) {
    struct fixture *f = opaque;
    assert(f->live);
    f->live--;
    free(p);
}
static int callback(void *opaque, uint32_t farproc, uint16_t instance, uintptr_t *out) {
    struct fixture *f = opaque;
    assert(farproc>>16);
    *out = 0x10000000u+((uintptr_t)instance<<8)+f->creates++;
    return 1;
}
static void revoke(void *opaque, uintptr_t p) {
    struct fixture *f = opaque;
    assert(p);
    f->revokes++;
}
static uint32_t style(void *opaque, uintptr_t h) { (void)opaque; (void)h; return 0; }
static int text_length(void *opaque, uintptr_t h, unsigned m, unsigned w) {
    (void)opaque; (void)h; (void)m; (void)w; return 5;
}
static int identity32(void *opaque,unsigned kind,uint16_t guest,uintptr_t *native) {
    (void)opaque;
    if(kind==W16UI_INSTANCE && guest==0x87){*native=0x400000;return 1;}
    if(kind==W16UI_TASK && guest==0x8f){*native=77;return 1;}
    return 0;
}
static int identity16(void *opaque,unsigned kind,uintptr_t native,uint16_t *guest) {
    (void)opaque;
    if(kind==W16UI_INSTANCE && native==0x400000){*guest=0x87;return 1;}
    if(kind==W16UI_TASK && native==77){*guest=0x8f;return 1;}
    return 0;
}
static int temporary_guest(void *opaque,uint32_t n,uint32_t *p) {
    struct fixture *f=opaque;
    if(!f->guest_live)f->guest_next=20000;
    if(n>65536-f->guest_next)return 0;
    *p=0x870000+f->guest_next;f->guest_next+=n;f->guest_live++;return 1;
}
static void free_guest(void *opaque,uint32_t p) {
    struct fixture *f=opaque;
    assert(p>>16==0x87 && f->guest_live);f->guest_live--;
}
static int enter_guest(void *opaque,uint32_t procedure,uint16_t instance,const struct w16ui_message *m,uint32_t *result) {
    struct fixture *f=opaque;
    assert(procedure==0x870020 && instance==7);f->enters++;f->last=*m;
    unsigned off=m->lparam&65535;
    if(m->message==0x1a && m->lparam) {
        assert(m->lparam>>16==0x87 && f->guest_live);
        size_t n=0;while(n<sizeof(f->section) && f->bytes[off+n])n++;assert(n<sizeof(f->section));
        memcpy(f->section,f->bytes+off,n+1);
    }
    if(m->message==0x2c) {
        /* Modify the 16-bit MEASUREITEM width by its period-layout offset. */
        f->bytes[off+6]=0x34;f->bytes[off+7]=0x12;*result=1;
    } else if(m->message==0xd) {
        assert(m->wparam==8);memcpy(f->bytes+off,"nested",7);*result=6;
        struct w16ui_scope nested;
        struct w16ui_message in={0,0xc,0,m->lparam};
        assert(w16ui_begin(&bridge,&nested,&in,0,0));
        assert(!strcmp((char *)nested.call.lparam,"nested"));
        w16ui_cancel(&bridge,&nested);
        assert(f->guest_live);
    } else if(m->message==1) {
        struct w16_create g;memcpy(&g,f->bytes+off,sizeof(g));
        assert(!strcmp((char *)f->bytes+(g.name&65535),"title"));
        assert(g.class_name==0x82);*result=0;
        if(f->creation) {
            assert(g.parameter>>16==0x87);
            assert(f->bytes[g.parameter&65535]==0xde && f->bytes[(g.parameter&65535)+1]==0xad);
        }
    } else if(m->message==0x84 && f->nest) {
        /* win16fix: the LgoBitmapCls procedure under the trial machine's mouse burst: it calls
         * DefWindowProc (the export scope and its send scope), and the native USER delivers the
         * next WM_NCHITTEST to it before DefWindowProc returns (upd12f worms-2214.log). */
        if(bridge.callback_depth>f->nest_max)f->nest_max=bridge.callback_depth;
        f->nest--;
        struct w16ui_scope api,send;const struct w16ui_message empty={0},hit={m->hwnd,0x84,0,m->lparam};
        assert(w16ui_begin(&bridge,&api,&empty,0,0));
        assert(w16ui_begin(&bridge,&send,&hit,0,0) && !send.declined && send.call.message==0x84);
        struct w16ui_call call={(HWND)send.call.hwnd,0x84,0,send.call.lparam};intptr_t nested=0;
        if(!w16ui_call16(&bridge,0x870020,7,&call,&nested)) {
            assert(bridge.error==8 && !strcmp(bridge.reason,"win16-callback-depth") && !bridge.dying);
            f->nest_declined++;nested=0;
        }
        w16ui_cancel(&bridge,&send);w16ui_cancel(&bridge,&api);
        *result=nested?(uint32_t)nested:1;
    } else *result=0;
    return 1;
}
static void setup(void) {
    assert(!fixture.live);
    memset(&fixture,0,sizeof(fixture));
    const struct w16ui_ops ops = {.read=read16,.write=write16,.allocate=allocate,.release=release,
        .callback=callback,.revoke=revoke,.window_style=style,.control_text_length=text_length,
        .temporary=temporary_guest,.free_temporary=free_guest,.enter16=enter_guest,
        .identity32=identity32,.identity16=identity16};
    w16ui_init(&bridge,&ops,&fixture,17);
    for (unsigned i = 0; i < W16UI_CONTROLS; i++) bridge.controls[i] = 0x2000+i;
}
static uint16_t handle(unsigned kind, uintptr_t value) {
    uint16_t h;
    assert(w16ui_handle16(&bridge,kind,value,&h));
    return h;
}
static void put16(unsigned at, unsigned value) {
    fixture.bytes[at]=(uint8_t)value; fixture.bytes[at+1]=(uint8_t)(value>>8);
}
static void put32(unsigned at, uint32_t value) {
    put16(at,value); put16(at+2,value>>16);
}
static uint32_t done(struct w16ui_scope *scope, intptr_t value) {
    uint32_t result;
    assert(w16ui_finish(&bridge,scope,value,&result));
    assert(!fixture.live && !bridge.depth && !bridge.copies);
    return result;
}
static void packing(void) {
    setup();
    uint16_t hwnd = handle(W16UI_WINDOW,0x12345678), child = handle(W16UI_WINDOW,0x98765432);
    const unsigned messages[] = {6,0x111,0x2e,0x2f,0x114,0x115,0x210};
    for (unsigned i = 0; i < sizeof(messages)/sizeof(*messages); i++) {
        unsigned msg = messages[i];
        uint16_t wp = msg == 0x210 ? 1 : 0xa55a;
        uint32_t lp = msg == 0x114 || msg == 0x115 ? ((uint32_t)child<<16)|0x8123 : ((uint32_t)0x8123<<16)|child;
        struct w16ui_message in = {hwnd,(uint16_t)msg,wp,lp}, out;
        struct w16ui_scope scope;
        assert(w16ui_begin(&bridge,&scope,&in,0,0));
        assert((uintptr_t)scope.call.hwnd == 0x12345678);
        assert((uintptr_t)scope.call.lparam == 0x98765432);
        assert(w16ui_pack16(&bridge,&scope.call,&out));
        assert(in.hwnd==out.hwnd && in.message==out.message && in.wparam==out.wparam && in.lparam==out.lparam);
        done(&scope,123);
    }
    uint16_t dc = handle(W16UI_DC,0x10001234), brush = handle(W16UI_GDI,0x20001234);
    for (unsigned type = 0; type < 7; type++) {
        struct w16ui_message in = {hwnd,0x19,dc,child|(type<<16)}, out;
        struct w16ui_scope scope;
        assert(w16ui_begin(&bridge,&scope,&in,0,0));
        assert(scope.call.message == 0x132+type && scope.call.wparam==0x10001234);
        assert(w16ui_pack16(&bridge,&scope.call,&out));
        assert(out.lparam==in.lparam && out.wparam==in.wparam);
        assert(done(&scope,0x20001234)==brush);
    }
    struct w16ui_scope scope;
    struct w16ui_message m = {hwnd,0x19,dc,child|(7u<<16)};
    assert(!w16ui_begin(&bridge,&scope,&m,0,0));
    m=(struct w16ui_message){hwnd,0x401,0,0xfffe0002};
    assert(w16ui_begin(&bridge,&scope,&m,0x2002,0));
    assert(scope.call.message==0xb1 && scope.call.wparam==2 && scope.call.lparam==65534);
    done(&scope,0);
    assert(w16ui_begin(&bridge,&scope,&m,0x9999,0));
    assert(scope.call.message==0x401 && (uint32_t)scope.call.lparam==0xfffe0002);
    done(&scope,0);
    assert(w16ui_control32(&bridge,0x2002,0x422)==0xd2);
    assert(w16ui_control16(0x1a2)==0x423);
    assert(w16ui_control16(0x158)==0x418);
    m=(struct w16ui_message){hwnd,0x402,1,0x0064fff9};
    assert(w16ui_begin(&bridge,&scope,&m,bridge.controls[W16UI_SCROLLBAR],0));
    assert(scope.call.message==0xe6 && (intptr_t)scope.call.wparam==-7 && scope.call.lparam==100);
    done(&scope,0);
    m.message=0x403;
    assert(w16ui_begin(&bridge,&scope,&m,bridge.controls[W16UI_SCROLLBAR],0));
    *(int *)scope.call.wparam=-7;*(int *)scope.call.lparam=100;
    assert(done(&scope,0)==0x0064fff9);
    m=(struct w16ui_message){hwnd,0x1c,1,0x8f};
    assert(w16ui_begin(&bridge,&scope,&m,0,0) && scope.call.lparam==77);
    done(&scope,0);
}
static void records(void) {
    setup();
    const uint32_t expected[] = {4,8,18,26,34,32,14,26,14,12,18,20,26};
    for (unsigned i=0;i<sizeof(expected)/sizeof(*expected);i++) assert(w16ui_record_size16(i)==expected[i]);
    uint8_t native[256], out[64];
    /* Hand-authored little endian signed RECT16, including both extremes. */
    const uint8_t rect[] = {0x00,0x80,0xff,0xff,0x39,0x30,0xff,0x7f};
    assert(w16ui_record32(&bridge,W16UI_RECT,rect,native));
    RECT *r=(RECT *)native;
    assert(r->left==-32768 && r->top==-1 && r->right==12345 && r->bottom==32767);
    assert(w16ui_record16(&bridge,W16UI_RECT,native,out) && !memcmp(rect,out,8));
    /* DRAWITEM: every field placed independently, no converter-generated input. */
    uint16_t hwnd=handle(W16UI_WINDOW,0x778899aa),dc=handle(W16UI_DC,0xbbccddee);
    uint8_t draw[26]={1,0,2,0,3,0,4,0,5,0,0,0,0,0,0xff,0xff,0xfe,0xff,3,0,4,0,0xef,0xbe,0xad,0xde};
    draw[10]=(uint8_t)hwnd;draw[11]=(uint8_t)(hwnd>>8);draw[12]=(uint8_t)dc;draw[13]=(uint8_t)(dc>>8);
    assert(w16ui_record32(&bridge,W16UI_DRAWITEM,draw,native));
    DRAWITEMSTRUCT *d=(DRAWITEMSTRUCT *)native;
    assert(d->CtlType==1 && d->CtlID==2 && d->itemID==3 && d->itemAction==4 && d->itemState==5);
    assert((uintptr_t)d->hwndItem==0x778899aa && (uintptr_t)d->hDC==0xbbccddee);
    assert(d->rcItem.left==-1 && d->rcItem.top==-2 && d->itemData==0xdeadbeef);
    assert(w16ui_record16(&bridge,W16UI_DRAWITEM,native,out) && !memcmp(draw,out,26));
    struct w16_wndclass cls={.procedure=0x870020,.instance=0x87,.background=6};
    WNDCLASSA native_class;
    assert(w16ui_record32(&bridge,W16UI_WNDCLASS,&cls,&native_class));
    assert((uintptr_t)native_class.hInstance==0x400000 && (uintptr_t)native_class.hbrBackground==6);
    struct w16_windowpos pos={.after=1};WINDOWPOS np;
    assert(w16ui_record32(&bridge,W16UI_WINDOWPOS,&pos,&np) && np.hwndInsertAfter==(HWND)1);
    assert(w16ui_record16(&bridge,W16UI_WINDOWPOS,&np,&pos) && pos.after==1);
    /* Every remaining record has a separate, zero-initialized byte input and
     * nonzero scalar fields. Pointer strings remain opaque until scoped. */
    for (unsigned kind=0;kind<13;kind++) {
        uint8_t input[64]={0};
        if (kind==W16UI_WNDCLASS) {input[2]=0x34;input[4]=0x87;}
        if (kind==W16UI_WINDOWPOS) {input[2]=0xff;input[3]=0xff;}
        assert(w16ui_record32(&bridge,kind,input,native));
        assert(w16ui_record16(&bridge,kind,native,out));
        assert(!memcmp(input,out,expected[kind]));
    }
    w16ui_shutdown(&bridge);
    assert(fixture.creates==fixture.revokes);
}
static void pointers(void) {
    setup();
    uint16_t hwnd=handle(W16UI_WINDOW,0x456789ab);
    strcpy((char *)fixture.bytes+100,"before");
    struct w16ui_scope outer, inner;
    struct w16ui_message text={hwnd,0xc,0,0x870064};
    assert(w16ui_begin(&bridge,&outer,&text,0,0));
    assert(strcmp((const char *)outer.call.lparam,"before")==0);
    strcpy((char *)fixture.bytes+100,"after");
    assert(w16ui_begin(&bridge,&inner,&text,0,0));
    assert(strcmp((const char *)inner.call.lparam,"after")==0);
    assert(strcmp((const char *)outer.call.lparam,"before")==0);
    w16ui_cancel(&bridge,&inner); done(&outer,0);
    text.message=0xd;text.wparam=5;
    assert(w16ui_begin(&bridge,&outer,&text,0,0));
    memcpy((void *)outer.call.lparam,"Hello",5);
    assert(done(&outer,100)==4 && !memcmp(fixture.bytes+100,"Hell\0",5));
    text.message=0x2c;text.wparam=1;
    put16(100,2);put16(102,3);put16(104,4);put16(106,5);put16(108,6);put32(110,0xdeadbeef);
    assert(w16ui_begin(&bridge,&outer,&text,0,0));
    MEASUREITEMSTRUCT *m=(MEASUREITEMSTRUCT *)outer.call.lparam;
    assert(m->itemWidth==5 && m->itemHeight==6 && m->itemData==0xdeadbeef);
    m->itemWidth=321;m->itemHeight=654;
    done(&outer,1);assert(fixture.bytes[106]==65 && fixture.bytes[107]==1);
    assert(fixture.bytes[108]==142 && fixture.bytes[109]==2);
    /* WM_COPYDATA's documented payload maximum, not a native pointer cast. */
    put32(0,0x76543210);put32(4,65528);put32(8,0x880000);
    text=(struct w16ui_message){hwnd,0x4a,0,0x870000};
    assert(!w16ui_begin(&bridge,&outer,&text,0,0)); /* wrong selector */
    put32(4,6);put32(8,0x870064);
    assert(w16ui_begin(&bridge,&outer,&text,0,0));
    COPYDATASTRUCT *copy=(COPYDATASTRUCT *)outer.call.lparam;
    assert(copy->dwData==0x76543210 && copy->cbData==6 && copy->lpData!=(void *)(uintptr_t)0x870064);
    done(&outer,1);
    text=(struct w16ui_message){hwnd,0x83,1,0x870000};
    memset(fixture.bytes,0,40);memset(fixture.bytes+100,0,14);
    put32(24,0x870064);put16(100,hwnd);put16(104,0xfff9);
    assert(w16ui_begin(&bridge,&outer,&text,0,0));
    NCCALCSIZE_PARAMS *nc=(NCCALCSIZE_PARAMS *)outer.call.lparam;
    assert(nc->lppos->x==-7);nc->rgrc[1].left=-88;nc->lppos->cy=99;
    done(&outer,0);assert(fixture.bytes[8]==168 && fixture.bytes[9]==255 && fixture.bytes[110]==99);
    text=(struct w16ui_message){hwnd,0x40a,0,0x870064}; /* LB_GETTEXT */
    assert(w16ui_begin(&bridge,&outer,&text,bridge.controls[W16UI_LISTBOX],0));
    memcpy((void *)outer.call.lparam,"hello",6);done(&outer,5);
    assert(!memcmp(fixture.bytes+100,"hello",6));
}
static void containment(void) {
    setup();
    uint16_t hwnd=handle(W16UI_WINDOW,0x1234), old=hwnd;
    uintptr_t native;
    assert(!w16ui_handle32(&bridge,W16UI_DC,hwnd,&native));
    assert(w16ui_forget(&bridge,W16UI_WINDOW,hwnd));
    hwnd=handle(W16UI_WINDOW,0x1234);assert(hwnd!=old);
    assert(!w16ui_handle32(&bridge,W16UI_WINDOW,old,&native));
    uint32_t procedure=0x870010, original;
    assert(w16ui_callback32(&bridge,procedure,7,&native));
    assert(w16ui_callback16(&bridge,native,&original) && original==procedure);
    uintptr_t repeated;assert(w16ui_callback32(&bridge,procedure,7,&repeated) && repeated==native);
    assert(fixture.creates==1);
    struct w16ui_scope s;
    const uint16_t pointers[]={1,0x81,0xc,0xd,0x24,0x83,0x46,0x47,0x2b,0x2c,0x2d,0x39,0x87,0x220,0x4a};
    for (unsigned i=0;i<sizeof(pointers)/sizeof(*pointers);i++) {
        struct w16ui_message m={hwnd,pointers[i],1,0x870000};
        assert(!w16ui_begin(&bridge,&s,&m,0,1) && bridge.error==1159);
        assert(!bridge.depth && !bridge.copies && !fixture.live);
    }
    struct w16ui_message m={hwnd,0xc,0,0x87ffff};fixture.bytes[65535]='X';
    assert(!w16ui_begin(&bridge,&s,&m,0,0));
    m.lparam=0x870064;strcpy((char *)fixture.bytes+100,"hello");
    fixture.fail_after=1;
    assert(!w16ui_begin(&bridge,&s,&m,0,0) && !fixture.live && !bridge.depth);
    fixture.fail_after=0;
    /* win16fix: API scopes have their own runaway guard (W16UI_SCOPES); W16UI_DEPTH bounds
     * nested callback levels (nesting_burst). */
    static struct w16ui_scope frames[W16UI_SCOPES];
    m.message=0;
    for(unsigned i=0;i<W16UI_SCOPES;i++) assert(w16ui_begin(&bridge,&frames[i],&m,0,0));
    assert(!w16ui_begin(&bridge,&s,&m,0,0) && bridge.error==8);
    for(unsigned i=W16UI_SCOPES;i;i--) w16ui_cancel(&bridge,&frames[i-1]);
    m.message=0xc;
    assert(w16ui_begin(&bridge,&s,&m,0,0));
    w16ui_shutdown(&bridge);assert(fixture.revokes==1);
    assert(!w16ui_finish(&bridge,&s,1,0));
    assert(!fixture.live && !bridge.depth && !bridge.copies);
    assert(!w16ui_callback32(&bridge,procedure,7,&native));
    w16ui_shutdown(&bridge);assert(fixture.revokes==1);
}
static void mutation(void) {
    setup();
    uint16_t hwnd=handle(W16UI_WINDOW,0x11223344);
    unsigned seed=0x98765432;
    for(unsigned i=0;i<16000;i++) {
        seed=seed*1664525u+1013904223u;
        struct w16ui_message m={hwnd,(uint16_t)(seed>>16),(uint16_t)seed,seed};
        struct w16ui_scope s;
        if(w16ui_begin(&bridge,&s,&m,(i&1)?bridge.controls[i%W16UI_CONTROLS]:0,i&2)) w16ui_cancel(&bridge,&s);
        assert(!fixture.live && !bridge.depth && !bridge.copies);
    }
}
static void callback_scopes(void) {
    setup();
    MEASUREITEMSTRUCT measure={.CtlType=1,.CtlID=7,.itemWidth=8,.itemHeight=9};
    struct w16ui_call call={0,0x2c,7,(LPARAM)&measure};
    intptr_t result;
    assert(w16ui_call16(&bridge,0x870020,7,&call,&result));
    assert(result==1 && measure.itemWidth==0x1234 && measure.itemHeight==9);
    char output[8]={0};call=(struct w16ui_call){0,0xd,8,(LPARAM)output};
    assert(w16ui_call16(&bridge,0x870020,7,&call,&result));
    assert(result==6 && !strcmp(output,"nested"));
    CREATESTRUCTA create={.lpszName="title",.lpszClass=(const char *)0x82};
    call=(struct w16ui_call){0,1,0,(LPARAM)&create};
    assert(w16ui_call16(&bridge,0x870020,7,&call,&result));
    assert(!fixture.guest_live && !fixture.live && !bridge.depth && !bridge.copies && fixture.enters==3);
    const uint8_t data[]={2,0,0xde,0xad};
    struct w16ui_resource_scope lease={.bytes=data,.size=sizeof(data)};
    bridge.resource_scope=&lease;create.lpCreateParams=(void *)data;fixture.creation=1;
    assert(w16ui_call16(&bridge,0x870020,7,&call,&result));
    assert(!fixture.guest_live && !fixture.live && !bridge.depth && fixture.enters==4);
    bridge.resource_scope=0;
    call.message=0x215;
    assert(!w16ui_call16(&bridge,0x870020,7,&call,&result) && !fixture.guest_live);
}
static void resource_templates(void) {
    /* DIALOG: style=0, one control, x=-1, y=2, cx=80, cy=30,
     * no menu/class, caption Euro, BUTTON id=7, caption OK, no data. */
    static const uint8_t dialog[]={0,0,0,0,1,0xff,0xff,2,0,80,0,30,0,0,0,0x80,0,
        1,0,2,0,40,0,12,0,7,0,0,0,0,0x50,0x80,'O','K',0,0};
    uint8_t out[256];uint32_t n=0;
    assert(w16ui_dialog_template(dialog,sizeof(dialog),out,sizeof(out),&n));
    assert(n==58 && out[8]==1 && out[10]==0xff && out[11]==0xff);
    assert(out[22]==0xac && out[23]==0x20); /* CP1252 Euro -> U+20AC */
    assert(out[28]==0 && out[31]==0x50 && out[44]==7 && out[46]==0xff && out[48]==0x80);
    uint8_t with_data[sizeof(dialog)+2];
    memcpy(with_data,dialog,sizeof(dialog));with_data[sizeof(dialog)-1]=2;
    with_data[sizeof(dialog)]=0xde;with_data[sizeof(dialog)+1]=0xad;
    assert(w16ui_dialog_template(with_data,sizeof(with_data),out,sizeof(out),&n));
    assert(n==60 && out[56]==2 && !out[57] && out[58]==0xde && out[59]==0xad);
    for(unsigned len=0;len<sizeof(dialog);len++)assert(!w16ui_dialog_template(dialog,len,out,sizeof(out),&n));
    for(unsigned cap=0;cap<58;cap++)assert(!w16ui_dialog_template(dialog,sizeof(dialog),out,cap,&n));
    static const uint8_t menu[]={0,0,0,0,0x90,0,'F','i','l','e',0,0x80,0,42,0,'O','p','e','n',0};
    assert(w16ui_menu_template(menu,sizeof(menu),out,sizeof(out),&n));
    assert(n==30 && out[4]==0x90 && out[6]=='F' && out[7]==0 && out[18]==42);
    for(unsigned len=0;len<sizeof(menu);len++)assert(!w16ui_menu_template(menu,len,out,sizeof(out),&n));
    for(unsigned cap=0;cap<30;cap++)assert(!w16ui_menu_template(menu,sizeof(menu),out,cap,&n));
    unsigned seed=0x12345678;
    uint8_t fuzz[128];
    for(unsigned run=0;run<4000;run++) {
        for(unsigned i=0;i<sizeof(fuzz);i++){seed=seed*1664525u+1013904223u;fuzz[i]=(uint8_t)(seed>>24);}
        w16ui_dialog_template(fuzz,run%sizeof(fuzz),out,run%sizeof(out),&n);
        w16ui_menu_template(fuzz,run%sizeof(fuzz),out,run%sizeof(out),&n);
    }
}
static void version_resources(void) {
    uint8_t resource[132]={0};uint32_t off;uint16_t len;
    /* Independent ANSI VS_VERSION_INFO tree. All alignments are measured
     * from the resource, rather than the native allocation address. */
    resource[0]=130;resource[2]=52;memcpy(resource+4,"VS_VERSION_INFO",16);
    resource[20]=0xbd;resource[21]=4;resource[22]=0xef;resource[23]=0xfe;
    resource[72]=58;memcpy(resource+76,"StringFileInfo",15);
    resource[92]=38;memcpy(resource+96,"040904e4",9);
    resource[108]=22;resource[110]=6;memcpy(resource+112,"CompanyName",12);memcpy(resource+124,"Ciuki",6);
    assert(w16ui_version_query(resource,130,"\\",&off,&len) && off==20 && len==52);
    assert(w16ui_version_query(resource,130,"\\stringfileinfo\\040904e4\\COMPANYNAME",&off,&len) && off==124 && len==6);
    assert(!w16ui_version_query(resource,130,"\\StringFileInfo\\040904e4\\Missing",&off,&len));
    for(unsigned i=0;i<130;i++)assert(!w16ui_version_query(resource,i,"\\",&off,&len));
    resource[108]=0;assert(!w16ui_version_query(resource,130,"\\StringFileInfo\\040904e4\\CompanyName",&off,&len));
    uint8_t image[168]={0};image[0]='M';image[1]='Z';image[60]=64;image[64]='N';image[65]='E';
    image[100]=64;image[102]=88;image[130]=16;image[131]=0x80;image[132]=1;
    image[138]=160;image[140]=8;image[144]=1;image[145]=0x80;memcpy(image+160,"VERSION",8);
    const uint8_t *data;uint32_t size;
    assert(w16ui_ne_resource(image,sizeof(image),16,1,&data,&size) && data==image+160 && size==8);
    for(unsigned i=0;i<168;i++)assert(!w16ui_ne_resource(image,i,16,1,&data,&size));
    image[128]=31;assert(!w16ui_ne_resource(image,sizeof(image),16,1,&data,&size));
}
/* win16fix: a burst of 40 WM_NCHITTEST deliveries, each nested in the previous level's
 * DefWindowProc. Every level up to W16UI_DEPTH runs (the old bound counted the two API scopes
 * and the callback scope of each level against 32 and failed at the 11th level, fatally for the
 * group); the levels past it are declined with 0 (Wine 10.0 MAX_WINPROC_RECURSION semantics),
 * the outer call completes and nothing leaks. */
static void nesting_burst(void) {
    setup();
    uint16_t hwnd=handle(W16UI_WINDOW,0x4016);
    struct w16ui_call call={(HWND)(uintptr_t)0x4016,0x84,0,0x00140014};intptr_t result=0;
    fixture.nest=40;
    assert(w16ui_call16(&bridge,0x870020,7,&call,&result) && result==1);
    assert(fixture.enters==W16UI_DEPTH && fixture.nest_max==W16UI_DEPTH && fixture.nest_declined==1);
    assert(!bridge.dying && !bridge.depth && !bridge.callback_depth && !bridge.copies && !fixture.live && !fixture.guest_live);
    (void)hwnd;
    printf("nesting burst: %u levels entered, %u declined\n",fixture.enters,fixture.nest_declined);
}
/* win16fix: messages the table does not list pass unchanged in both directions (Wine 10.0
 * WINPROC_CallProc16To32A/32ATo16 default); listed Win32-only messages are declined from
 * 16-bit callers and never retrieved by them (w16ui_deliverable16). */
static void unlisted_messages(void) {
    setup();
    uint16_t hwnd=handle(W16UI_WINDOW,0x4016);
    struct w16ui_scope s;
    const uint16_t unlisted[]={0x118,0x60,0x3f,0x8001,0xbfff};
    for(unsigned i=0;i<sizeof(unlisted)/sizeof(*unlisted);i++) {
        struct w16ui_message m={hwnd,unlisted[i],0x1234,0x87654321};
        for(int post=0;post<2;post++) {
            assert(w16ui_begin(&bridge,&s,&m,0,post) && !s.declined);
            assert(s.call.message==unlisted[i] && s.call.wparam==0x1234 && (uint32_t)s.call.lparam==0x87654321u);
            assert(s.call.hwnd==(HWND)(uintptr_t)0x4016);
            w16ui_cancel(&bridge,&s);
        }
        struct w16ui_call native={(HWND)(uintptr_t)0x4016,unlisted[i],0xabcd1234u,0x87654321};struct w16ui_message g;
        assert(w16ui_pack16(&bridge,&native,&g) && g.message==unlisted[i] && g.wparam==0x1234 && g.lparam==0x87654321u && g.hwnd==hwnd);
        assert(w16ui_deliverable16(unlisted[i]));
    }
    /* fx-pointprint c35: WM_HELP (53h) is no longer Win32-only: it carries the 16-bit HELPINFO (ui_help_test.c) */
    const uint16_t win32_only[]={0x4e,0x7c,0x214,0x20a,0x50,0x219};
    for(unsigned i=0;i<sizeof(win32_only)/sizeof(*win32_only);i++) {
        struct w16ui_message m={hwnd,win32_only[i],1,0x870010};
        for(int post=0;post<2;post++) {
            assert(w16ui_begin(&bridge,&s,&m,0,post) && s.declined);
            w16ui_cancel(&bridge,&s);
        }
        assert(!w16ui_deliverable16(win32_only[i]));
    }
    assert(!w16ui_deliverable16(0x10000) && w16ui_deliverable16(0x100) && w16ui_deliverable16(0xf0));
    assert(!bridge.depth && !bridge.copies && !fixture.live);
}
/* fx-syscolor: a scheme change reaches a Win16 program's top-level window as Windows 98's USER sends it
 * (Microsoft Learn: WM_SYSCOLORCHANGE, both parameters unused; WM_SETTINGCHANGE == WM_WININICHANGE 1Ah,
 * wParam the SystemParametersInfo action, here SPI_SETNONCLIENTMETRICS 42 and SPI_SETHIGHCONTRAST 67, with
 * no section string): USER32 posts both to every top-level window of the process (sdk/win32/user32/system.c
 * appearance_notify), the Win16 windows included, and the bridge hands them to the 16-bit procedure intact.
 * A NULL lParam stays NULL (no guest string is made), so nothing is leaked. */
static void scheme_notifications(void) {
    setup();
    uint16_t hwnd=handle(W16UI_WINDOW,0x4016);intptr_t result=-1;
    assert(w16ui_deliverable16(0x15) && w16ui_deliverable16(0x1a));
    struct w16ui_call call={(HWND)(uintptr_t)0x4016,0x15,0,0};
    assert(w16ui_call16(&bridge,0x870020,7,&call,&result) && !result);
    assert(fixture.last.message==0x15 && fixture.last.hwnd==hwnd && !fixture.last.wparam && !fixture.last.lparam);
    const unsigned actions[]={42,67};
    for(unsigned i=0;i<2;i++) {
        call=(struct w16ui_call){(HWND)(uintptr_t)0x4016,0x1a,actions[i],0};
        assert(w16ui_call16(&bridge,0x870020,7,&call,&result));
        assert(fixture.last.message==0x1a && fixture.last.hwnd==hwnd && fixture.last.wparam==actions[i] && !fixture.last.lparam);
    }
    /* The posted copies appearance_notify queues reach the 16-bit GetMessage the same way
     * (native.c w16ui_get_message packs them with w16ui_pack16, which refused the pointer-class
     * 1Ah before fx-syscolor and failed the task's GetMessage); a section string still needs a scope. */
    struct w16ui_message g;
    struct w16ui_call native={(HWND)(uintptr_t)0x4016,0x1a,42,0};
    assert(w16ui_pack16(&bridge,&native,&g) && g.hwnd==hwnd && g.message==0x1a && g.wparam==42 && !g.lparam);
    /* Round 2 (lead decision 4): the desktop's section topics (u32_setting_changed, u32_regional_changed:
     * "intl", "Environment", "Policy", "WindowMetrics", "ShellState") are sent, and the 16-bit procedure
     * gets a 16:16 pointer to a copy of the string, alive for the call and released after it (Wine 10.0
     * user.exe16 WINPROC_CallProc32ATo16: WM_WININICHANGE, lParam = MapLS(string), UnMapLS after). */
    static const char *const topics[]={"intl","Environment","Policy","WindowMetrics","ShellState"};
    for(unsigned i=0;i<sizeof(topics)/sizeof(*topics);i++) {
        char copy[32];snprintf(copy,sizeof(copy),"%s",topics[i]);fixture.section[0]=0;
        call=(struct w16ui_call){(HWND)(uintptr_t)0x4016,0x1a,i==2,(LPARAM)copy};
        assert(w16ui_call16(&bridge,0x870020,7,&call,&result));
        assert(fixture.last.message==0x1a && fixture.last.hwnd==hwnd && fixture.last.wparam==(i==2) && fixture.last.lparam);
        assert(!strcmp(fixture.section,topics[i]) && !fixture.guest_live);
    }
    /* A posted 1Ah never carries a string (USER and messages.c refuse such a post: ERROR_MESSAGE_SYNC_ONLY),
     * so the scope-less GetMessage packing keeps refusing one rather than hand out a dangling pointer. */
    char section[]="WindowMetrics";
    native=(struct w16ui_call){(HWND)(uintptr_t)0x4016,0x1a,0,(LPARAM)section};
    assert(!w16ui_pack16(&bridge,&native,&g));bridge.error=0;bridge.reason=0;
    struct w16ui_message string_post={hwnd,0x1a,0,0x870100};struct w16ui_scope refused;
    assert(!w16ui_begin(&bridge,&refused,&string_post,0,1) && bridge.error==W16UI_SYNC_ONLY);bridge.error=0;bridge.reason=0;
    native=(struct w16ui_call){(HWND)(uintptr_t)0x4016,0x15,0,0};
    assert(w16ui_pack16(&bridge,&native,&g) && g.hwnd==hwnd && g.message==0x15 && !g.wparam && !g.lparam);
    /* A 16-bit program's own PostMessage of either translates to USER32 unchanged too. */
    struct w16ui_message posted={hwnd,0x1a,42,0};struct w16ui_scope s;
    assert(w16ui_begin(&bridge,&s,&posted,0,1) && !s.declined && s.call.message==0x1a && s.call.wparam==42 && !s.call.lparam);
    w16ui_cancel(&bridge,&s);
    assert(!fixture.guest_live && !fixture.live && !bridge.depth && !bridge.copies);
    puts("PASS fx-syscolor Win16 top-level windows receive WM_SYSCOLORCHANGE and WM_SETTINGCHANGE, section strings thunked");
}
int main(void) {
    scheme_notifications();
    packing();records();pointers();containment();mutation();callback_scopes();nesting_burst();unlisted_messages();resource_templates();
    version_resources();
    setup();uint16_t shared=handle(W16UI_WINDOW,0x12345678);bridge.owner++;
    uintptr_t native;assert(!w16ui_handle32(&bridge,W16UI_WINDOW,shared,&native));
    bridge.group_handles=1;assert(w16ui_handle32(&bridge,W16UI_WINDOW,shared,&native) && native==0x12345678);
    assert(handle(W16UI_WINDOW,0x12345678)==shared);
    assert(w16ui_forget(&bridge,W16UI_WINDOW,shared) && !w16ui_handle32(&bridge,W16UI_WINDOW,shared,&native));
    puts("PASS Win16 UI packing, byte records, pointer lifetimes, containment, 16000 mutations");
    fflush(stdout);
    return 0;
}
