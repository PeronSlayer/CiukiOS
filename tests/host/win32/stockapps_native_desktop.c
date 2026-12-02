/* The desktop consumes the native child's messages delivered by the real
 * kernel channels in stockapps_native_kernel.inc. No successful stand-in.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
static int endpoint,configured;
static uint32_t pixels[100*80];
extern int stock_kernel_message(int,struct ciuki_message *);
extern int stock_kernel_info(int,struct ciuki_surface_info *);
extern int stock_kernel_surface(void);
extern void stock_kernel_close(int,int);
static int send_reply(int fd,const struct ciuki_message *in,uint32_t flags)
{
    (void)flags;assert(fd==endpoint);struct ciuki_message m=*in;
    assert(!stock_kernel_message(0,&m)&&m.sender_pid);
    if(m.data[1]==DESK_CONFIGURE)configured++;
    return 0;
}
static void *map_surface(int fd,int prot)
{ struct ciuki_surface_info s;assert(prot==PROT_READ&&!stock_kernel_info(fd,&s));return pixels; }
static int unmap_surface(void *p,size_t bytes)
{ assert(p==pixels&&bytes>=sizeof(pixels));return 0; }
static int close_fd(int fd)
{ if(fd!=endpoint)stock_kernel_close(1,fd);return 0; }
static int present(int display,int surface,const struct ciuki_rect *rect)
{ (void)display;(void)surface;(void)rect;return 0; }
void stockapps_desktop_handshake(uint32_t pid,int fd)
{
    struct desk_ops ops={send_reply,stock_kernel_info,map_surface,unmap_surface,close_fd,present};
    struct desktop *d=calloc(1,sizeof(*d));assert(d);endpoint=fd;
    desk_init(d,&ops,800,600);int i=desk_add_client(d,fd);assert(i>=0);
    d->clients[i].pid=pid;d->clients[i].w32_client=1;
    struct ciuki_message m;desk_message(&m,DESK_HELLO,4);
    assert(!stock_kernel_message(1,&m)&&m.sender_pid==pid);
    desk_receive(d,i,&m);assert(d->clients[i].hello);
    int surface=stock_kernel_surface();assert(surface>=0);
    desk_message(&m,DESK_CREATE_WINDOW,23);m.fd_count=1;m.fds[0]=surface;
    desk_put32(m.data+4,100);desk_put32(m.data+8,80);desk_put32(m.data+12,7);memcpy(m.data+16,"WordPad",7);
    assert(!stock_kernel_message(1,&m)&&m.sender_pid==pid);
    assert(m.fd_count==1&&!stock_kernel_info(m.fds[0],&(struct ciuki_surface_info){0}));
    desk_receive(d,i,&m);assert(d->clients[i].window&&!strcmp(d->clients[i].title,"WordPad"));
    desk_flush(d,i);assert(configured==1);
    desk_drop_client(d,i);stock_kernel_close(0,surface);free(d);
    puts("PASS fx-u13stockapps actual native HELLO/CREATE_WINDOW/CONFIGURE through production desktop and kernel channel");
}
