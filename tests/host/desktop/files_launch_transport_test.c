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
    assert(!"launch transport must not enter the DOS VM backend");return -1;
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
int ciuki_dosvm(uint32_t operation,struct ciuki_dosvm_command *record)
{
    (void)operation;(void)record;
    assert(!"native system/SoundFont launch must not enter the DOS VM backend");return -1;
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
    queue_error=EAGAIN; char *argv[]={"printers",NULL};
    assert(launch(&m->app,"/Programs/printers",argv)==-EAGAIN);
    free(m); puts("PASS Files native launch transport: system windows, parsed empty arguments, queue errors, no raw spawn"); return 0;
}
