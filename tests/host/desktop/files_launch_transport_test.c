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
void files_launch_failed(struct files_app *a,int error) { (void)a; launch_failure=error; }
void files_drop(struct files_app *a,int x,int y,int copy) { (void)a;(void)x;(void)y;(void)copy; assert(!"no drop"); }
void files_drag_over(struct files_app *a,uint32_t serial,int phase,int x,int y,unsigned keys) { (void)a;(void)serial;(void)phase;(void)x;(void)y;(void)keys; assert(!"no drag"); }
void files_drag_drop(struct files_app *a,uint32_t serial,int x,int y,unsigned effect) { (void)a;(void)serial;(void)x;(void)y;(void)effect; assert(!"no drag"); }
void files_drag_end(struct files_app *a,unsigned effect) { (void)a;(void)effect; assert(!"no drag"); }
/* fx-cxdeskicons (0315431de): files.c refreshes the desktop icon set on a SHELLSTATE setting change
 * (app.c); this launch-transport fixture sends none. */
void files_desktop_icons_changed(struct files_app *a) { (void)a; assert(!"no setting change"); }
int main(void)
{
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
