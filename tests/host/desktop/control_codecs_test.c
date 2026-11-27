/* Real Control Panel widgets joined to the production private codec manager.
 * Reuse the authored Win98 registry/DLL peer, never canned catalogue rows.
 * SPDX-License-Identifier: MIT */
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS 0x20 /* Linux host peer; feature macros precede replay headers. */
#endif
#define main cpc_manager_conformance_main
#include "../win32/codecs/control_test.c"
#undef main
#include "control.h"
#include "acc_test.h"
static struct cp_app panel;
static struct du_ui toolkit;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static struct cpc_result pending_result;
static struct cpc_request pending_request;
static unsigned pending,accept_result,requests;
enum { LIST=9400,PROPERTIES,CONFIGURE,INSTALL,REMOVE,REFRESH,BACK,
       KIND,HANDLER,FILE_PICK,REMOVE_CONFIRM,PROPERTIES_DIALOG };
static int begin(void *ctx,const struct cpc_request *q)
{
    (void)ctx;assert(!pending && q->version==1 && q->serial);
    struct cpc_request received={0};
    for(unsigned part=0;part<CPC_REQUEST_FRAGMENTS;part++)
        assert(cpc_request_fragment(&received,part,(const unsigned char *)q+256*part,cpc_fragment_size(part)));
    assert(!memcmp(q,&received,sizeof(received)));
    pid_t pid=fork();assert(pid>=0);
    if(!pid){cpc_execute(&received,&f->result,0x1234);_exit(0);}
    int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
    pending_result=f->result;
    for(unsigned i=0;i<pending_result.count;i++)assert(pending_result.rows[i].serial==q->serial);
    pending_request=*q;pending=1;accept_result=0;requests++;return 0;
}
static int poll_result(void *ctx,struct cpc_result *out)
{ (void)ctx;if(!pending || !accept_result)return 0;*out=pending_result;pending=0;return 1; }
static int legacy(void *ctx,const char *path)
{ (void)ctx;(void)path;assert(!"legacy catalogue must not handle registered codecs");return -1; }
static void ready(void){accept_result=1;cp_jobs_poll(&panel);}
static void emit(unsigned id,int type,int index,const char *text)
{ struct du_event e={.id=(int)id,.type=type,.index=index,.text=text};toolkit.event(&toolkit,&e,toolkit.user); }
static void shot(const char *root,const char *name)
{ du_render(&toolkit);at_save(root,name,&toolkit); }
static unsigned locate(const char *alias)
{ for(unsigned i=0;i<panel.codec_catalog.count;i++)if(!strcmp(panel.codec_catalog.rows[i].alias,alias))return i;assert(!"registered UI row missing");return 0; }
static void refresh_after_dialog(void)
{
    assert(toolkit.dialog.kind && panel.codec_refresh_needed);
    du_dialog_close(&toolkit);cp_jobs_poll(&panel);
    assert(panel.codec_busy && pending_request.operation==CPC_LIST);ready();
    assert(!panel.codec_busy);
}
int main(int argc,char **argv)
{
    assert(argc==2);setvbuf(stdout,NULL,_IONBF,0);
    f=mmap(0,sizeof(*f),PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_SHARED,-1,0);assert(f!=MAP_FAILED);
    key_make("Software\\Microsoft\\Windows\\CurrentVersion\\Drivers32");
    key_make("Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32");
    RegSetValueExA(11,"msacm.peer",0,1,"peer.acm",9);
    RegSetValueExA(12,"msacm.peer",0,1,"peer.acm",9);
    RegSetValueExA(11,"vidc.TEST",0,1,"peer.dll",9);
    panel.host=(struct cp_host){.codec_begin=begin,.codec_poll=poll_result,.mm_begin=legacy};
    du_init(&toolkit,pixels,CP_WIDTH,CP_HEIGHT);toolkit.focused_window=1;
    assert(!cp_attach(&panel,&toolkit,CP_MULTIMEDIA));
    at_click_widget(&toolkit,CP_MM_OPEN);
    assert(panel.codec_open && panel.codec_busy && pending_request.operation==CPC_LIST);
    cp_jobs_poll(&panel);assert(panel.codec_busy);ready();
    assert(!panel.codec_busy && panel.codec_catalog.count==10 && du_get(&toolkit,LIST)->count==10); /* fx-bc-ax9: five stock ACM drivers (G.711) */
    shot(argv[1],"cp-codecs-registered-list");
    emit(LIST,DU_EV_SELECT,(int)locate("msacm.peer"),NULL);
    assert(!du_get(&toolkit,CONFIGURE)->disabled && !du_get(&toolkit,REMOVE)->disabled);
    at_click_widget(&toolkit,PROPERTIES);assert(toolkit.dialog.kind);
    shot(argv[1],"cp-codecs-driver-properties");du_dialog_close(&toolkit);
    at_click_widget(&toolkit,CONFIGURE);assert(panel.codec_busy && pending_request.operation==CPC_CONFIGURE);
    ready();assert(f->config_audio==1 && !panel.codec_busy);refresh_after_dialog();
    f->install_restart=1;at_click_widget(&toolkit,INSTALL);assert(toolkit.dialog.kind);
    shot(argv[1],"cp-codecs-install-kind");du_dialog_close(&toolkit);emit(KIND,DU_EV_DIALOG,0,NULL);
    assert(toolkit.dialog.kind);du_dialog_close(&toolkit);emit(FILE_PICK,DU_EV_DIALOG,0,"peer.acm");
    assert(panel.codec_busy && pending_request.operation==CPC_INSTALL && pending_request.kind==CPC_AUDIO);
    ready();assert(!panel.codec_busy && !pending_result.error && ini_index("msacm.ciuki000")>=0);
    assert(pending_result.flags&CPC_RESTART);shot(argv[1],"cp-codecs-installed-restart");f->install_restart=0;refresh_after_dialog();
    assert(panel.codec_catalog.count==11);
    emit(LIST,DU_EV_SELECT,(int)locate("msacm.ciuki000"),NULL);
    at_click_widget(&toolkit,REMOVE);assert(toolkit.dialog.kind);
    shot(argv[1],"cp-codecs-remove-confirmation");du_dialog_close(&toolkit);emit(REMOVE_CONFIRM,DU_EV_DIALOG,0,NULL);
    ready();assert(!pending_result.error && ini_index("msacm.ciuki000")<0 && !value(11,"msacm.ciuki000"));
    refresh_after_dialog();assert(panel.codec_catalog.count==10);
    /* A cancelled real DriverProc removal keeps both registration and row. */
    emit(LIST,DU_EV_SELECT,(int)locate("msacm.peer"),NULL);f->cancel=1;
    at_click_widget(&toolkit,REMOVE);du_dialog_close(&toolkit);emit(REMOVE_CONFIRM,DU_EV_DIALOG,0,NULL);
    ready();assert(pending_result.error==1223 && value(11,"msacm.peer") && panel.codec_catalog.count==10);
    shot(argv[1],"cp-codecs-cancelled-remove");du_dialog_close(&toolkit);f->cancel=0;
    /* Leaving the private sheet during a read preserves asynchronous adoption. */
    at_click_widget(&toolkit,REFRESH);assert(panel.codec_busy);at_click_widget(&toolkit,BACK);
    assert(!panel.codec_open);ready();assert(!panel.codec_busy && !toolkit.dialog.kind);
    assert(requests>=9 && f->config_audio && f->installs && f->removes);
    cp_detach(&panel);du_release(&toolkit);assert(!munmap(f,sizeof(*f)));
    puts("PASS real Control Panel codecs: toolkit list/properties/configure/install/remove/cancel, actual fresh-process codec manager, Win98 registrations, request fragments and deferred refresh");
}
