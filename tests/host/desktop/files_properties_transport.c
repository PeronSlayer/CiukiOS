/* SPDX-License-Identifier: MIT -- retain the production Files sender and
 * TASK_RESULT dispatcher; discard unrelated native entry sections at link. */
#include "replay_base.h"
#include <assert.h>
#include <ciuki/abi.h>
int ciuki_dosvm(uint32_t, struct ciuki_dosvm_command *);
#define main files_guest_main
#include "../../../apps/files/files.c"
#undef main
static struct files_main transport;
/* Round 5: exercise the entry's real handshake and terminal-error adapter. */
void files_handshake_bind(struct files_app *a)
{ a->user=&transport; a->initial_ready=initial_ready; a->initial_failed=initial_failed; }
void files_handshake_configure(void) { transport.window.configured=1; }
int files_handshake_error(void)
{ assert(transport.window.closed); return transport.window.error; }
int deskprops_target_open(struct files_app *a,const char *target)
{
    a->user=&transport;
    return target_open(a,target);
}
void deskprops_other_launch(void)
{ assert(!launch_window(&transport,"printers","")); }
void deskprops_reply(struct files_app *a,unsigned serial,int result)
{
    a->user=&transport;
    struct ciuki_message message;
    desk_message(&message,DESK_TASK_RESULT,16); message.data[0]=DESK_SHELL_VERSION;
    desk_put32(message.data+4,serial);desk_put32(message.data+8,DESK_LAUNCH);desk_put32(message.data+12,(uint32_t)result);
    struct desk_packet packet;assert(desk_parse(&message,0,NULL,&packet));
    on_message(&transport.window,&packet,a);
}

int ciuki_dosvm(uint32_t operation,struct ciuki_dosvm_command *command)
{ (void)operation;(void)command;assert(!"no DOS backend in transport fixture");return -1; }
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t size)
{ (void)fd;(void)op;(void)record;(void)size;assert(!"no modem backend in transport fixture");return -1; }
int ciuki_dialup_control(unsigned operation,struct ciuki_dialup *record)
{ (void)operation;(void)record;assert(!"no tunnel backend in transport fixture");return -1; }
