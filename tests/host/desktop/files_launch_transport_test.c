/* SPDX-License-Identifier: MIT -- exercise the actual Files entry's launch
 * adapter, including the argument-free protocol form. Unused entry sections
 * are discarded by the host link; no native child is started. */
#include "replay_base.h"
/* The SDK's <ciuki/dosvm.h> wrapper is shadowed by the kernel header of the
 * same name on this include path; its one entry point is declared here. */
#include <ciuki/abi.h>
int ciuki_dosvm(uint32_t operation, struct ciuki_dosvm_command *command);
#define main files_guest_main
#include "../../../apps/files/files.c"
#undef main
#include <assert.h>
static struct ciuki_message captured;
static unsigned queued;
static int queue_error;
int ciuki_dosvm(uint32_t operation,struct ciuki_dosvm_command *command)
{
    (void)operation;(void)command;
    assert(!"launch transport (Files, native system and SoundFont launches) must not enter the DOS VM backend");return -1;
}
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t size)
{
    (void)fd;(void)op;(void)record;(void)size;
    assert(!"launch transport must not enter the modem backend");return -1;
}
int ciuki_dialup_control(unsigned operation,struct ciuki_dialup *record)
{
    (void)operation;(void)record;
    assert(!"launch transport must not enter the VPN tunnel backend");return -1;
}
int du_window_queue(struct du_window *w,struct ciuki_message *message)
{
    (void)w; if (queue_error) { errno=queue_error; return -1; }
    /* Match libdeskui/client.c queue(): it stamps the negotiated v2 header. */
    message->data[0]=DESK_SHELL_VERSION; message->data[2]=DESK_RESIZE_MINOR;
    captured=*message; queued++; return 0;
}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],
                      const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags)
{ (void)path;(void)argv;(void)env;(void)fds;(void)count;(void)flags; assert(!"Computer launcher bypassed desktop channel"); return -1; }
/* filesperf3: the Files entry's TASK_RESULT handling (app.c is not linked: its failure path is recorded here). */
static int launch_failure;
int files_target_launch_result(struct files_app *a,unsigned serial,int result)
{ (void)a;(void)serial;(void)result;return 0; }
void files_launch_failed(struct files_app *a,int error) { (void)a; launch_failure=error; }
void files_drop(struct files_app *a,int x,int y,int copy) { (void)a;(void)x;(void)y;(void)copy; assert(!"no drop"); }
void files_drag_over(struct files_app *a,uint32_t serial,int phase,int x,int y,unsigned keys) { (void)a;(void)serial;(void)phase;(void)x;(void)y;(void)keys; assert(!"no drag"); }
void files_drag_drop(struct files_app *a,uint32_t serial,int x,int y,unsigned effect) { (void)a;(void)serial;(void)x;(void)y;(void)effect; assert(!"no drag"); }
void files_drag_end(struct files_app *a,unsigned effect) { (void)a;(void)effect; assert(!"no drag"); }
/* fx-cxdeskicons (0315431de): files.c refreshes the desktop icon set on a SHELLSTATE setting change
 * (app.c); this launch-transport fixture sends none. */
void files_desktop_icons_changed(struct files_app *a) { (void)a; assert(!"no setting change"); }
/* fx-deskprops: parse and resident receive use the production Files entry. Only creating the native window is
 * replaced; the real request parser, plain-request guard and multipart host assembly remain on this path. */
/* Unrelated adapters retained by the complete argument parser. */
int files_presentation_argument(const char *arg) { return !strcmp(arg,"--open") ? 1 : !strcmp(arg,"--explore") ? 2 : 0; }
int fm_disk_tool_parse(const char *arg,int *tool,int *drive)
{ (void)arg;(void)tool;(void)drive;assert(!"no disk tool in this fixture");return 2; }
/* fx-win16beta round 3: transfer.c's --format= parser is not linked; this fixture sends only "--format=A:" (its
 * grammar is covered by tests/host/win32/stockapps_parsers_test.c). files_disk_busy is the disk worker's state. */
int fm_format_parse(const char *arg,int *drive,unsigned *options)
{ assert(!strcmp(arg,"--format=A:")); *drive=0; *options=0; return 0; }
static int disk_busy;
int files_disk_busy(const struct files_app *a) { (void)a; return disk_busy; }
void fm_drag_free(char **paths,char *types,unsigned count)
{ for(unsigned k=0;k<count;k++)free(paths[k]);free(paths);free(types); }
uint64_t du_now(void) { return 1000000000ull; }
static struct fm_vfs empty_fs;
const struct fm_vfs *fm_native_vfs(void) { return &empty_fs; }
static unsigned flags_calls, last_flags, window_closes, starts;
static char started_path[FM_PATH], selected_path[FM_PATH];
static int started_presentation;
int du_window_set_flags(struct du_window *w,unsigned flags)
{ (void)w; flags_calls++;last_flags=flags;return 0; }
void du_window_close(struct du_window *w) { (void)w; window_closes++; }
int du_dialog_id(const struct du_ui *u) { return u->dialog.kind ? u->dialog.id : 0; }
static int start_folder(struct files_request *r,struct files_main **out)
{
    starts++; snprintf(started_path,sizeof(started_path),"%s",r->path);
    snprintf(selected_path,sizeof(selected_path),"%s",r->select_target ? r->select_target : "");
    started_presentation=r->presentation;
    assert(!close(r->channel));
    *out=calloc(1,sizeof(**out)); assert(*out); return 0;
}
static void receive_folder(const char *const *words,unsigned count,int accepted)
{
    int pair[2]; assert(!pipe(pair));
    struct files_host *h=calloc(1,sizeof(*h)); assert(h);
    h->start=start_folder; h->fd=-1; h->pending_fd=-1; h->spare_base=pair[0]; h->spare_count=1;
    char payload[DESK_FOLDER_WINDOW_MAX]; unsigned bytes=0;
    for (unsigned k=0;k<count;k++) { unsigned n=(unsigned)strlen(words[k])+1; assert(bytes+n<=sizeof(payload)); memcpy(payload+bytes,words[k],n);bytes+=n; }
    unsigned before=starts;
    for (unsigned at=0;;) {
        unsigned n=bytes-at; if(n>DESK_ARG_MAX)n=DESK_ARG_MAX;
        struct ciuki_message msg; desk_message(&msg,DESK_FOLDER_WINDOW,20+n); msg.data[0]=DESK_SHELL_VERSION;
        desk_put32(msg.data+4,at);desk_put32(msg.data+8,bytes);desk_put32(msg.data+12,41);desk_put32(msg.data+16,0);
        memcpy(msg.data+20,payload+at,n);host_window_chunk(h,&msg);at+=n;if(at==bytes)break;
    }
    assert(starts==before+(unsigned)accepted && h->count==(unsigned)accepted);
    if (h->count) free(h->windows[0]);
    assert(!close(pair[1]));free(h);
}
static void properties_requests(void)
{
    static const char *const sheets[]={"--properties=/Documents/Desktop/My link.lnk","--properties=/Documents/Desktop/Plain.txt",
        "--properties=/", "recycle:properties", "--documents-properties"};
    struct files_main *m=calloc(1,sizeof(*m)); struct files_request *r=malloc(sizeof(*r)); assert(m && r);
    for(unsigned k=0;k<sizeof(sheets)/sizeof(*sheets);k++) {
        files_request_init(r); char *argv[]={"files",(char *)sheets[k],NULL};
        assert(!files_parse(r,2,argv,0) && !files_request_plain(r));
        unsigned before=flags_calls; assert(!files_window_properties(m,r));
        assert(m->app.property_standalone && flags_calls==before+1 && last_flags==DU_WINDOW_DETACHED);
        m->app.property_request[0]='x'; unsigned closed=window_closes; assert(property_window_idle(m) && window_closes==closed);
        m->app.property_request[0]=0;m->ui.dialog.kind=DU_DLG_MESSAGE;m->ui.dialog.id=203;
        assert(property_window_idle(m) && window_closes==closed);m->ui.dialog.kind=0;
        m->app.reading=1;assert(property_window_idle(m) && window_closes==closed);m->app.reading=0;
        assert(property_window_idle(m) && window_closes==closed+1);
        /* A failed bin scan may leave its request flag set; dismissing its error must still end the owner. */
        m->app.show_bin_properties=1;m->app.loading=1;closed=window_closes;
        assert(property_window_idle(m) && window_closes==closed);m->app.loading=0;
        assert(property_window_idle(m) && window_closes==closed+1);m->app.show_bin_properties=0;
        receive_folder(&sheets[k],1,0); /* even a misrouted sheet never turns into a plain folder */
    }
    /* fx-win16beta round 3: the Format dialog alone (SHELL.400) is a detached window that stays while its open is
     * pending, its worker runs or a dialog is up, and closes after the last one */
    files_request_init(r); char *format[]={"files","--format=A:",NULL};
    assert(!files_parse(r,2,format,0) && !files_request_plain(r) && r->format_drive==0);
    unsigned before=flags_calls; assert(!files_window_properties(m,r));
    assert(m->app.format_standalone && !m->app.property_standalone && m->ui.dialog_only && flags_calls==before+1 && last_flags==DU_WINDOW_DETACHED);
    unsigned closed=window_closes;
    m->app.format_request=1; assert(property_window_idle(m) && window_closes==closed); m->app.format_request=0;
    m->app.disk_pending=2; assert(property_window_idle(m) && window_closes==closed); m->app.disk_pending=0;
    disk_busy=1; assert(property_window_idle(m) && window_closes==closed); disk_busy=0;
    m->ui.dialog.kind=DU_DLG_MESSAGE; m->ui.dialog.id=219; assert(property_window_idle(m) && window_closes==closed); m->ui.dialog.kind=0;
    assert(property_window_idle(m) && window_closes==closed+1);
    receive_folder((const char *const *)&format[1],1,0);   /* never a plain folder of the resident Files either */
    files_request_init(r); assert(!files_window_properties(m,r) && !m->app.property_standalone && !m->app.format_standalone &&
        !m->ui.dialog_only && !property_window_idle(m));
    receive_folder(NULL,0,1); assert(!started_path[0] && !selected_path[0]);
    const char *open[]={"--open","/Documents/My Folder"};receive_folder(open,2,1);
    assert(!strcmp(started_path,open[1]) && started_presentation==1);
    const char *explore[]={"--explore","/mnt/d"};receive_folder(explore,2,1);
    assert(!strcmp(started_path,explore[1]) && started_presentation==2);
    const char *select[]={"--select=/Documents/My Folder/Target.exe"};receive_folder(select,1,1);
    assert(!strcmp(started_path,"/Documents/My Folder") && !strcmp(selected_path,select[0]+9));
    const char *find[]={"find:/Documents"}; receive_folder(find,1,0);
    const char *bin[]={"Recycle Bin"};receive_folder(bin,1,1);
    char long_select[FM_PATH];strcpy(long_select,"--select=/");memset(long_select+10,'a',sizeof(long_select)-12);long_select[sizeof(long_select)-2]='/';long_select[sizeof(long_select)-1]=0;
    const char *long_args[]={long_select};receive_folder(long_args,1,1);
    assert(!strcmp(selected_path,long_select+9));
    free(m);free(r);
    puts("PASS fx-deskprops Files requests: standalone file/link/drive/bin/documents sheets and the Format dialog detach and close; real resident chunks admit open/explore/select, reject sheets and Find");
}
int main(void)
{
    properties_requests();
    struct files_main *m=calloc(1,sizeof(*m)); assert(m); m->app.user=m;
    const char *const programs[]={"control","printers","schedtask"};
    for (unsigned i=0;i<3;i++) {
        char path[64]; snprintf(path,sizeof(path),"/Programs/%s",programs[i]);
        char *argv[]={(char *)programs[i],i?NULL:"--panel=home",NULL};
        queued=0; assert(!launch(&m->app,path,argv) && queued==1);
        struct desk_packet packet; assert(desk_parse(&captured,1,NULL,&packet));
        assert(packet.opcode==DESK_LAUNCH && !strcmp(packet.title,programs[i]));
        assert(!strcmp(packet.argument,i?"":"--panel=home"));
        assert(packet.serial==m->launch_serial);
        if (i) assert(captured.length==12+strlen(programs[i]));
    }
    const char *const providers[][2]={
        {"control","--install-soundfont=/Documents/My bank.sf2"},
        {"files","people:"}, {"files","dialup:"}, {"files","\\\\SERVER"},
        {"netshare","folder:/Documents"}, {"serial","/Documents/Link.cserial"}
    };
    for (unsigned i=0;i<sizeof(providers)/sizeof(*providers);i++) {
        char path[64];snprintf(path,sizeof(path),"/Programs/%s",providers[i][0]);
        char *args[]={(char *)providers[i][0],(char *)providers[i][1],NULL};
        queued=0;assert(!launch(&m->app,path,args) && queued==1);
        struct desk_packet packet;assert(desk_parse(&captured,1,NULL,&packet));
        assert(packet.opcode==DESK_LAUNCH && !strcmp(packet.title,providers[i][0]));
        assert(!strcmp(packet.argument,providers[i][1]) && packet.serial==m->launch_serial);
    }
    /* filesperf3: shell-open of a list item, then the desktop's late TASK_RESULT: -ENOENT for a gone item reaches
     * files_launch_failed (Windows 98's "Cannot find the file"), a result for another request does not. */
    queued=0; assert(!shell_open(&m->app,"/Documents/gone.txt") && queued==1);
    struct desk_packet open; assert(desk_parse(&captured,1,NULL,&open) && open.opcode==DESK_LAUNCH && !strcmp(open.title,"shell-open") &&
                                     !strcmp(open.argument,"/Documents/gone.txt") && open.serial==m->launch_serial);
    struct ciuki_message reply; desk_message(&reply,DESK_TASK_RESULT,16); reply.data[0]=DESK_SHELL_VERSION;   /* as the desktop sends it (client.c) */
    desk_put32(reply.data+4,m->launch_serial+1); desk_put32(reply.data+8,DESK_LAUNCH); desk_put32(reply.data+12,(uint32_t)-ENOENT);
    struct desk_packet result; assert(desk_parse(&reply,0,NULL,&result) && result.opcode==DESK_TASK_RESULT);
    launch_failure=0; on_message(&m->window,&result,&m->app); assert(!launch_failure);   /* not this request */
    desk_put32(reply.data+4,m->launch_serial); assert(desk_parse(&reply,0,NULL,&result) && result.result==-ENOENT);
    on_message(&m->window,&result,&m->app); assert(launch_failure==ENOENT);
    desk_put32(reply.data+12,0); assert(desk_parse(&reply,0,NULL,&result));
    launch_failure=0; on_message(&m->window,&result,&m->app); assert(!launch_failure);   /* opened */
    queue_error=EAGAIN; char *argv[]={"printers",NULL};
    assert(launch(&m->app,"/Programs/printers",argv)==-EAGAIN);
    free(m); puts("PASS Files native launch transport: system windows, parsed empty arguments, queue errors, no raw spawn; shell-open ENOENT result reaches the Cannot find path"); return 0;
}
