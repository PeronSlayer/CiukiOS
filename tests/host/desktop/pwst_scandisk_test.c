/* SPDX-License-Identifier: MIT */
#include "../../../apps/accessories/scandisk.h"
#include "../../../apps/sysrecovery/recovery.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static pthread_t ui_thread;
static int entered,released,calls,logs,closed,fail;
static uint32_t seen_flags,result_flags;
int ciuki_scandisk(unsigned drive,uint32_t flags,struct ciuki_scandisk *r)
{
    assert(!pthread_equal(pthread_self(),ui_thread)); assert(drive==2);
    seen_flags=flags; calls++;
    __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
    while (!__atomic_load_n(&released,__ATOMIC_ACQUIRE)) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
    if (fail) { errno=EIO; return -1; }
    *r=(struct ciuki_scandisk){.flags=CIUKI_SCANDISK_RAN|result_flags,.surface_sectors=1234}; return 0;
}
int scandisk_log(const char *root,const struct ciuki_scandisk *r,int64_t now)
{ assert(!pthread_equal(pthread_self(),ui_thread)); assert(!*root && r->surface_sectors==1234 && now>0); logs++; return 0; }
size_t scandisk_text(const struct ciuki_scandisk *r,char *out,size_t cap)
{ assert(r->surface_sectors==1234); return (size_t)snprintf(out,cap,"Surface sectors read: %u",r->surface_sectors); }
static void quit(void *ctx) { (void)ctx; closed++; }
static void event(struct scandisk_app *a,unsigned type,int id)
{ scandisk_event(a->ui,&(struct du_event){.type=type,.id=id},a); }
static void wait_entered(void)
{
    for (unsigned i=0;i<2000 && !__atomic_load_n(&entered,__ATOMIC_ACQUIRE);i++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
    assert(__atomic_load_n(&entered,__ATOMIC_ACQUIRE));
}
static void complete(struct scandisk_app *a)
{
    __atomic_store_n(&released,1,__ATOMIC_RELEASE);
    for (unsigned i=0;i<2000 && a->worker;i++) {
        a->ui->service(a->ui,a); struct timespec t={0,1000000}; nanosleep(&t,NULL);
    }
    assert(!a->worker);
}
static void frame(struct scandisk_app *a,const char *directory,const char *name)
{
    if (!directory) return;
    du_render(a->ui); char path[1024]; snprintf(path,sizeof(path),"%s/%s.xrgb",directory,name);
    FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(a->ui->canvas.pixels,4,SD_W*SD_H,f)==SD_W*SD_H); assert(!fclose(f));
}
/* fx-win16beta round 3: "scandskw [drive:] /N" (Windows 98 Resource Kit ch. 10) and the exit codes of Table 10.7, which
 * the Win16 SHELL.401 SHCheckDrive reads. requested: the drives named; result: the fake check's flags. */
static int fresh(struct scandisk_app *a,struct du_ui *u,uint32_t *pixels,uint32_t requested,uint32_t result)
{
    scandisk_destroy(a);du_release(u);memset(a,0,sizeof(*a));du_init(u,pixels,SD_W,SD_H);
    a->quit=quit;a->noninteractive=1;a->requested=requested;result_flags=result;
    entered=released=fail=0;int before=closed;scandisk_attach(a,u,-1);return before;
}
static void noninteractive(struct scandisk_app *a,struct du_ui *u,uint32_t *pixels)
{
    /* A clean drive: the check starts by itself, no report stops it and the window closes with 0 */
    int before=fresh(a,u,pixels,1u<<2,0),checks=calls;
    assert(a->checking && !a->missing);
    event(a,DU_EV_TICK,SD_TIMER);wait_entered();complete(a);
    assert(calls==checks+1 && !du_dialog_id(u) && !a->checking && closed==before+1 && scandisk_exit_code(a)==0);
    /* Errors still stop for their report ("this switch does not prevent ScanDisk from stopping to report errors");
     * the window closes after it: 1 when all were fixed, FCh when some were not */
    static const struct { uint32_t flags; int code; } errors[]={
        {CIUKI_SCANDISK_ERRORS|CIUKI_SCANDISK_FIXED,1},{CIUKI_SCANDISK_ERRORS,0xfc}};
    for (unsigned k=0;k<2;k++) {
        before=fresh(a,u,pixels,0,errors[k].flags);   /* no drive named: the default C: */
        event(a,DU_EV_TICK,SD_TIMER);wait_entered();complete(a);
        assert(du_dialog_id(u)==SD_RESULT && closed==before && a->checking);
        du_dialog_close(u);event(a,DU_EV_DIALOG,SD_RESULT);
        assert(!a->checking && closed==before+1 && scandisk_exit_code(a)==errors[k].code);
    }
    /* An I/O refusal is reported too, then FDh */
    before=fresh(a,u,pixels,1u<<2,0);fail=1;
    event(a,DU_EV_TICK,SD_TIMER);wait_entered();complete(a);
    assert(du_dialog_id(u)==SD_RESULT && strstr(u->dialog.text,"could not check") && closed==before);
    du_dialog_close(u);event(a,DU_EV_DIALOG,SD_RESULT);
    assert(closed==before+1 && a->unchecked==1 && scandisk_exit_code(a)==0xfd);
    /* A: is not a drive this ScanDisk lists: C: is checked, then FDh; A: alone checks nothing and closes with FDh */
    before=fresh(a,u,pixels,(1u<<2)|1u,0);assert(a->checking && a->missing==1u);
    event(a,DU_EV_TICK,SD_TIMER);wait_entered();complete(a);
    assert(closed==before+1 && a->checked==1 && scandisk_exit_code(a)==0xfd);
    checks=calls;before=fresh(a,u,pixels,1u,0);
    assert(!a->checking && a->auto_quit && a->missing==1u && closed==before);
    event(a,DU_EV_TICK,SD_TIMER);
    assert(closed==before+1 && !a->auto_quit && calls==checks && scandisk_exit_code(a)==0xfd);
    /* Closed during the last drive: that drive's check completes, so nothing was cancelled */
    before=fresh(a,u,pixels,1u<<2,0);
    event(a,DU_EV_TICK,SD_TIMER);wait_entered();
    assert(!scandisk_close_request(a) && closed==before);
    complete(a);assert(closed==before+1 && !a->cancelled && scandisk_exit_code(a)==0);
    /* The precedence of Table 10.7's codes, and FEh for a window closed before any check */
    struct scandisk_app *c=calloc(1,sizeof(*c));assert(c);
    assert(scandisk_exit_code(c)==0xfe);
    c->checked=2;c->fixed=1;assert(scandisk_exit_code(c)==1);
    c->unfixed=1;assert(scandisk_exit_code(c)==0xfc);
    c->missing=8;assert(scandisk_exit_code(c)==0xfd);
    c->cancelled=1;assert(scandisk_exit_code(c)==0xfe);
    c->short_memory=1;assert(scandisk_exit_code(c)==0xfb);
    c->failed=1;assert(scandisk_exit_code(c)==0xff);
    free(c);result_flags=0;
    puts("PASS ScanDisk /N and exit codes: automatic start and close, reports for errors only, 0/1/FCh/FDh/FEh/FBh/FFh");
}
int main(int argc,char **argv)
{
    ui_thread=pthread_self();
    struct scandisk_app *a=calloc(1,sizeof(*a)); struct du_ui *u=calloc(1,sizeof(*u));
    uint32_t *pixels=calloc(SD_W*SD_H,4); assert(a && u && pixels);
    du_init(u,pixels,SD_W,SD_H); a->quit=quit; scandisk_attach(a,u,2);
    a->count=2; a->drives[0]=2; a->drives[1]=3; a->items[0].selected=a->items[1].selected=1;
    a->items[1].text[0]="Drive (D:)"; du_get(u,SD_DRIVES)->count=2;
    du_focus(u,SD_THOROUGH);
    struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=DU_KEY_SPACE,.value=1};
    du_input(u,&key); key.value=0; du_input(u,&key);
    assert(du_get(u,SD_THOROUGH)->value && !du_get(u,SD_STANDARD)->value);
    event(a,DU_EV_ACTIVATE,SD_START); assert(a->checking && du_get(u,SD_PROGRESS)->total==2);
    event(a,DU_EV_TICK,SD_TIMER); wait_entered();
    assert(a->worker && !du_get(u,SD_START)->disabled && du_get(u,SD_THOROUGH)->disabled);
    assert(du_get(u,SD_PROGRESS)->value==0); /* no fake 100% before the read */
    frame(a,argc==2 ? argv[1] : NULL,"pwst-scandisk-running");
    event(a,DU_EV_ACTIVATE,SD_START); assert(a->stopping && !a->pending && !closed);
    frame(a,argc==2 ? argv[1] : NULL,"pwst-scandisk-stopping");
    complete(a); assert(calls==1 && logs==1 && (seen_flags&CIUKI_SCANDISK_THOROUGH));
    assert(du_dialog_id(u)==SD_RESULT && strstr(u->dialog.text,"1234") && du_get(u,SD_PROGRESS)->value==1);
    frame(a,argc==2 ? argv[1] : NULL,"pwst-scandisk-results");
    du_dialog_close(u); event(a,DU_EV_DIALOG,SD_RESULT); assert(!a->checking && !du_get(u,SD_THOROUGH)->disabled);
    /* fx-win16beta round 3: Stop left D: unchecked, Table 10.7 FEh "check was canceled" */
    assert(a->checked==1 && a->cancelled && scandisk_exit_code(a)==0xfe);
    /* Close while firmware/storage is busy returns immediately and waits for
     * the current drive before destroying its UI/wake destination. */
    entered=released=0;
    event(a,DU_EV_ACTIVATE,SD_START); event(a,DU_EV_TICK,SD_TIMER); wait_entered();
    assert(!scandisk_close_request(a) && !closed && a->worker);
    complete(a); assert(closed==1 && !a->checking && !du_dialog_id(u) && scandisk_exit_code(a)==0xfe);
    /* I/O refusal is reported on the UI thread; no report/log is fabricated. */
    entered=released=0; fail=1; a->items[1].selected=0;
    event(a,DU_EV_ACTIVATE,SD_START); event(a,DU_EV_TICK,SD_TIMER); wait_entered(); complete(a);
    assert(du_dialog_id(u)==SD_RESULT && strstr(u->dialog.text,"could not check") && logs==2);
    du_dialog_close(u); event(a,DU_EV_DIALOG,SD_RESULT);
    assert(a->unchecked==1 && !a->checked && scandisk_exit_code(a)==0xfd);   /* FDh: a drive could not be checked */
    /* The Windows alias's /P is a per-process read-only invariant, even
     * if a stale/programmatic UI value tries to re-enable repair. */
    scandisk_destroy(a);du_release(u);memset(a,0,sizeof(*a));du_init(u,pixels,SD_W,SD_H);
    a->preview=1;scandisk_attach(a,u,2);
    assert(!du_get(u,SD_AUTOFIX)->value&&du_get(u,SD_AUTOFIX)->disabled);
    du_get(u,SD_AUTOFIX)->value=1;du_get(u,SD_SAVE_LOST)->value=0;du_get(u,SD_COPY_CROSS)->value=0;
    entered=released=0;fail=0;event(a,DU_EV_ACTIVATE,SD_START);event(a,DU_EV_TICK,SD_TIMER);wait_entered();complete(a);
    assert(!(seen_flags&(CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_FREE_LOST|CIUKI_SCANDISK_NO_COPY))&&logs==2);
    assert(du_get(u,SD_AUTOFIX)->disabled);
    du_dialog_close(u);event(a,DU_EV_DIALOG,SD_RESULT);
    assert(a->checked==1 && scandisk_exit_code(a)==0);
    puts("PASS ScanDisk Preview: no write/repair flags, disabled autofix, no persistence");
    noninteractive(a,u,pixels);
    scandisk_destroy(a); du_release(u); free(pixels); free(u); free(a);
    puts("PASS pwst ScanDisk: worker-only surface call/log, responsive Stop/Close, drive boundaries, truthful progress and I/O refusal");
    fflush(stdout);
    return 0;
}
