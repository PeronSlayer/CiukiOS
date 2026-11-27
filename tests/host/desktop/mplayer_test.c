#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
/* Media Player keyboard menu access (fx-shotfix1 item 3): the real apps/mplayer/main.c UI over stubbed window and
 * broker calls. F10 opens the menu bar, Alt plus each menu's letter opens that menu, the arrows and Enter pick an item,
 * Escape closes, and Ctrl+O is the Open accelerator, with and without a focused control.
 * SPDX-License-Identifier: MIT */
#define du_media_temp boundary_media_temp
#define du_media_read boundary_media_read
#define unlink boundary_unlink
#define main mplayer_main
#include "../../../apps/mplayer/main.c"
#undef main
#undef du_media_temp
#undef du_media_read
#undef unlink
#include "acc_test.h"
extern int du_media_temp(const void *,uint32_t,char *,size_t);
extern int du_media_read(const char *,void **,uint32_t *);
static uint32_t surface[520 * 290];
static const char *render_dir;
static int dialogs,extraction_failure,read_failure,admission_error,window_failure,runtime_failure;
static unsigned admitted,unlinks,broker_destroyed,reply_ready;
static uint32_t reply_error,reply_closed;
static char closing_retired[MP_PATH],closing_current[MP_PATH];
static struct mp_request admitted_request;
static char extracted_path[MP_PATH],unlinked[32][MP_PATH];
int boundary_media_temp(const void *bytes,uint32_t n,char *path,size_t cap)
{
    if(extraction_failure)return -ENOSPC;
    int e=du_media_temp(bytes,n,path,cap);if(!e)strcpy(extracted_path,path);return e;
}
int boundary_media_read(const char *path,void **out,uint32_t *n)
{ if(read_failure){*out=NULL;*n=0;return read_failure;}return du_media_read(path,out,n); }
int boundary_unlink(const char *path)
{ if(closing_retired[0] && !strcmp(path,closing_retired))assert(broker_destroyed);assert(unlinks<32 && strlen(path)<MP_PATH);strcpy(unlinked[unlinks++],path);return unlink(path); }
static unsigned unlink_count(const char *path)
{ unsigned n=0;for(unsigned i=0;i<unlinks;i++)n+=!strcmp(path,unlinked[i]);return n; }
static void deliver_open(struct app *a,uint32_t error,uint32_t closed)
{ a->autoplay=0;reply_error=error;reply_closed=closed;reply_ready=1;idle(a); }
static void replacement_fixture(struct app *a)
{
    const uint8_t wav[]={'R','I','F','F',4,0,0,0,'W','A','V','E'};
    void *object=NULL;uint32_t on=0;assert(!du_media_pack(MP_WAVE,12,80,0,"/removed/original.wav",wav,sizeof(wav),&object,&on));
    char old[MP_PATH],incoming[MP_PATH],normal[MP_PATH];
    assert(!du_media_temp(wav,sizeof(wav),old,sizeof(old)));strcpy(a->embedded_path,old);strcpy(a->path,old);strcpy(a->display_path,"old.wav");
    a->selection=(struct mp_selection){.kind=MP_WAVE,.length=100,.out=100};a->busy=0;unsigned before=admitted;
    assert(!du_media_temp("bad",3,incoming,sizeof(incoming)));a->consume_embedded=1;open_path(a,incoming);
    assert(a->error==-EINVAL && !a->consume_embedded && admitted==before && unlink_count(incoming)==1 && !access(old,F_OK) && !strcmp(a->path,old));
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));read_failure=-EFBIG;a->consume_embedded=1;open_path(a,incoming);read_failure=0;
    assert(a->error==-EFBIG && !a->consume_embedded && admitted==before && unlink_count(incoming)==1 && !access(old,F_OK));
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));extraction_failure=1;a->consume_embedded=1;open_path(a,incoming);extraction_failure=0;
    assert(a->error==-ENOSPC && admitted==before && unlink_count(incoming)==1 && !access(old,F_OK) && !strcmp(a->embedded_path,old));
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));admission_error=-EAGAIN;a->consume_embedded=1;open_path(a,incoming);admission_error=0;
    assert(a->error==-EAGAIN && admitted==before && unlink_count(incoming)==1 && unlink_count(extracted_path)==1 && access(extracted_path,F_OK) && !access(old,F_OK) && !strcmp(a->path,old) && !a->busy);
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));a->consume_embedded=1;open_path(a,incoming);
    assert(!a->error && a->busy && admitted==before+1 && unlink_count(incoming)==1 && !unlink_count(old) && !access(old,F_OK) && !strcmp(a->retired_path,old));
    assert(!strcmp(a->path,extracted_path) && !strcmp(admitted_request.path,a->path) && a->embedded_pending && a->embedded_in==12 && a->embedded_out==80 && !access(a->path,F_OK));
    void *bytes=NULL;uint32_t n=0;assert(!du_media_read(a->path,&bytes,&n) && n==sizeof(wav) && !memcmp(bytes,wav,n));free(bytes);
    deliver_open(a,0,1);assert(!a->retired_path[0] && unlink_count(old)==1 && access(old,F_OK));
    strcpy(old,a->embedded_path);assert(!du_media_temp(wav,sizeof(wav),normal,sizeof(normal)));a->busy=0;
    admission_error=-EAGAIN;open_path(a,normal);admission_error=0;
    assert(a->error==-EAGAIN && !strcmp(a->path,old) && !access(old,F_OK) && !access(normal,F_OK) && !unlink_count(normal));
    open_path(a,normal);assert(!a->error && a->busy && !a->embedded_path[0] && !strcmp(a->path,normal) && !access(normal,F_OK) && !unlink_count(old));
    deliver_open(a,0,1);assert(unlink_count(old)==1 && access(old,F_OK));assert(!unlink(normal));
    /* CD uses the same queue transaction and retires sound only after close. */
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));a->consume_embedded=1;open_path(a,incoming);deliver_open(a,0,1);strcpy(old,a->embedded_path);
    struct du_event cd={.type=DU_EV_ACTIVATE,.id=DEVICE_CD};admission_error=-EAGAIN;event(&a->ui,&cd,a);admission_error=0;
    assert(a->error==-EAGAIN && !strcmp(a->embedded_path,old) && a->display_path[0] && !a->retired_path[0]);
    event(&a->ui,&cd,a);assert(!a->error && a->busy && a->selection.kind==MP_CD && !a->display_path[0] && !a->path[0] && !strcmp(a->retired_path,old));
    assert(!strcmp(du_get(&a->ui,TITLE)->text,"Audio CD") && !access(old,F_OK));deliver_open(a,0,1);assert(unlink_count(old)==1 && !a->retired_path[0]);
    /* An unconfirmed close keeps one old extraction until broker teardown. */
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));a->consume_embedded=1;open_path(a,incoming);deliver_open(a,0,1);strcpy(old,a->embedded_path);
    assert(!du_media_temp(object,on,incoming,sizeof(incoming)));a->consume_embedded=1;open_path(a,incoming);free(object);
    deliver_open(a,263,0);assert(a->error==263 && !a->retired_safe && !access(old,F_OK) && !access(a->embedded_path,F_OK));
    unsigned requests=admitted;event(&a->ui,&cd,a);assert(a->error==-EBUSY && admitted==requests && !access(old,F_OK));
    strcpy(closing_retired,a->retired_path);strcpy(closing_current,a->embedded_path);
    puts("PASS Media Player embedded replacement: malformed/oversize transfer cleanup, extraction/admission rollback, source-independent playback bytes and ordinary opens");
}
int du_window_open_resizable(struct du_window *w, struct du_ui *u, int ch, int wd, int ht, const char *t, int mw, int mh)
{ (void)w; (void)ch; (void)t; (void)mw; (void)mh;if(window_failure)return -1;du_init(u, surface, wd, ht); return 0; }
void du_window_destroy(struct du_window *w) { (void)w; }
int du_window_accept_files(struct du_window *w, int on) { (void)w; (void)on; return 0; }
int du_window_move(struct du_window *w, int x, int y) { (void)w; (void)x; (void)y; return 0; }
void du_window_close(struct du_window *w) { (void)w; }
int du_clip_register(const char *n) { (void)n; return 1; }
int du_clip_open(void) { return 0; } int du_clip_close(void) { return 0; } int du_clip_empty(void) { return 0; }
int du_clip_put(unsigned f, const void *d, uint32_t n) { (void)f; (void)d; (void)n; return 0; }
int clip_text_encode(const char *s, size_t n, void **w, uint32_t *b) { (void)s; (void)n; (void)w; (void)b; return -1; }
struct mp_runtime *mp_runtime_start(void (*f)(void *), void *c) { (void)f; (void)c; return runtime_failure?NULL:(struct mp_runtime *)1; }
int mp_runtime_send(struct mp_runtime *r, const struct mp_request *q) { (void)r;if(admission_error)return admission_error;admitted++;admitted_request=*q;return 0; }
int mp_runtime_read(struct mp_runtime *r, struct mp_reply *p) { (void)r;if(!reply_ready)return 0;reply_ready=0;*p=(struct mp_reply){.version=1,.serial=admitted_request.serial,.kind=admitted_request.kind,.length=100,.error=reply_error,.old_closed=reply_closed};return 1; }
void mp_runtime_destroy(struct mp_runtime *r) { (void)r;broker_destroyed++; }
int du_run(struct du_window *w, void (*idle)(void *), void *arg)
{
    (void)w; (void)idle; struct du_ui *u = &((struct app *)arg)->ui;
    du_render(u);
    /* F10 opens File; Escape closes it. */
    at_tap(u, DU_KEY_F10); assert(u->menu == 0 && u->menu_keyboard);
    du_render(u); at_save(render_dir, "mplayer-menu-f10", u);
    at_tap(u, DU_KEY_ESC); assert(u->menu < 0);
    /* Alt+letter opens each menu: File, Edit, Device, Scale, Options (scancodes F, E, D, S, O). */
    static const int codes[5] = {0x21, 0x12, 0x20, 0x1f, 0x18};
    for (int m = 0; m < 5; m++) {
        at_key(u, DU_KEY_LALT, 1); at_tap(u, codes[m]); at_key(u, DU_KEY_LALT, 0);
        assert(u->menu == m);
        at_tap(u, DU_KEY_ESC); assert(u->menu < 0);
    }
    /* A lone Alt tap opens the first menu; Alt again closes it. */
    at_key(u, DU_KEY_LALT, 1); at_key(u, DU_KEY_LALT, 0); assert(u->menu == 0);
    at_key(u, DU_KEY_LALT, 1); at_key(u, DU_KEY_LALT, 0); assert(u->menu < 0);
    /* With a control focused, the same keys still reach the menu bar first. */
    du_focus(u, PLAY);
    at_tap(u, DU_KEY_F10); assert(u->menu == 0); at_tap(u, DU_KEY_ESC);
    at_key(u, DU_KEY_LALT, 1); at_tap(u, 0x20); at_key(u, DU_KEY_LALT, 0); assert(u->menu == 2);
    /* Down and Enter in the Device menu picks "AVI Video..." (the third item) and Open... raises the file dialog. */
    at_tap(u, DU_KEY_DOWN); at_tap(u, DU_KEY_DOWN); at_tap(u, DU_KEY_ENTER);
    assert(u->menu < 0 && u->dialog.kind);
    at_tap(u, DU_KEY_ESC); assert(!u->dialog.kind);
    at_chord(u, DU_KEY_LCTRL, 0x18); assert(u->dialog.kind);   /* Ctrl+O */
    at_tap(u, DU_KEY_ESC);
    replacement_fixture((struct app *)arg);
    (void)dialogs;
    puts("PASS Media Player keyboard menus: F10, Alt+letters, Alt tap, Escape, arrows+Enter, Ctrl+O, with a control focused");
    return 0;
}
int main(int argc, char **argv)
{
    render_dir = argc > 1 ? argv[1] : NULL;
    for(unsigned failure=0;failure<2;failure++){
        char owned[MP_PATH],arg[MP_PATH+12];assert(!du_media_temp("test",4,owned,sizeof(owned)));
        assert(snprintf(arg,sizeof(arg),"--embedded=%s",owned)>0);char *failed[]={"mplayer",arg};
        window_failure=!failure;runtime_failure=!!failure;
        assert(mplayer_main(2,failed)==1 && unlink_count(owned)==1 && access(owned,F_OK));
        window_failure=runtime_failure=0;
    }
    char *args[] = {"mplayer"};
    int result=mplayer_main(1,args);assert(broker_destroyed==1 && access(closing_retired,F_OK) && access(closing_current,F_OK) && unlink_count(closing_retired)==1 && unlink_count(closing_current)==1);return result;
}
