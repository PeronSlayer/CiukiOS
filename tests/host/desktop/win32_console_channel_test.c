/* Production native desktop notification transport, fake syscall boundary.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/w32srv/console_protocol.h"
#include <ciuki/channel.h>
#include <ciuki/spawn.h>
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int desk_w32_console_fd(void);
extern int desk_w32_console_ready(void);
static unsigned connects, pairs, sends, closes, pending, hungup;
/* ASan retains global function-pointer tables even when their callers are
 * discarded. These unrelated syscall seams must never run in this replay. */
int ciuki_proc_list(void *p,uint32_t n) {(void)p;(void)n;abort();}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const env[],
                        const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags)
{(void)path;(void)argv;(void)env;(void)fds;(void)count;(void)flags;abort();}
int desk_w32_fresh_clients(const struct ciuki_proc_system *s,const struct ciuki_proc_record *r,uint32_t pid)
{(void)s;(void)r;(void)pid;abort();}
void desk_shell_notice(struct desktop *d,const char *title,const char *text,int error)
{(void)d;(void)title;(void)text;(void)error;abort();}
void desk_shell_notice_dialog(struct desktop *d,const char *title,const char *text,int icon,int kind,uint32_t pid,uint32_t flags,const char *details)
{(void)d;(void)title;(void)text;(void)icon;(void)kind;(void)pid;(void)flags;(void)details;abort();}
void desk_put32(uint8_t *p,uint32_t v) {(void)p;(void)v;abort();}
uint32_t desk_get32(const uint8_t *p) {(void)p;abort();}
uint32_t desk_w32_record(void *record,uint32_t size)
{
    struct w32r_service *a=record;
    assert(size==sizeof(*a) && a->action==2 && a->service==2);
    connects++;a->result=1;a->endpoint=99;return 0;
}
int ciuki_channel_pair(int pair[2])
{ pairs++;pair[0]=100;pair[1]=101;return 0; }
int __wrap_close(int fd)
{ assert(fd==100 || fd==101);closes++;return 0; }
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    assert(fd==99 && flags==DONTWAIT && m->length==8 && m->fd_count==1 && m->fds[0]==101);
    uint32_t words[2];memcpy(words,m->data,8);
    assert(words[0]==W32C_WATCH_MAGIC && words[1]==1);
    sends++;return 1;
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    assert(fd==100 && flags==DONTWAIT);
    if(hungup)return 0;
    if(!pending){errno=EAGAIN;return -1;}
    pending--;memset(m,0,sizeof(*m));m->length=4;
    uint32_t magic=W32C_WATCH_MAGIC;memcpy(m->data,&magic,4);return 1;
}
int main(void)
{
    assert(desk_w32_console_fd()==100 && connects==1 && pairs==1 && sends==1 && closes==1);
    for(unsigned ms=0;ms<60000;ms++)assert(!desk_w32_console_ready());
    assert(connects==1 && pairs==1 && sends==1);
    pending=200;unsigned turns=0;
    while(pending){assert(desk_w32_console_ready());turns++;}
    assert(turns==4 && !desk_w32_console_ready());
    hungup=1;assert(desk_w32_console_ready() && closes==2);
    hungup=0;assert(desk_w32_console_fd()==100 && connects==2 && pairs==2 && sends==2);
    puts("PASS native console channel: one authenticated enrollment, 60 s idle zero RPC, bounded burst drain, hangup/reconnect");
    return 0;
}
