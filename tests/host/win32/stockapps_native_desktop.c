/* The desktop consumes the native child's messages delivered by the real
 * kernel channels in stockapps_native_kernel.inc. No successful stand-in.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
static int endpoint,configured,result_count,result,display_calls,mixer_calls,open_calls;
static uint32_t pixels[100*80],authenticated_pid;
extern int stock_kernel_message(int,struct ciuki_message *);
extern int stock_kernel_info(int,struct ciuki_surface_info *);
extern int stock_kernel_surface(void);
extern void stock_kernel_close(int,int);
static int send_reply(int fd,const struct ciuki_message *in,uint32_t flags)
{
    (void)flags;assert(fd==endpoint);struct ciuki_message m=*in;
    assert(!stock_kernel_message(0,&m)&&m.sender_pid);
    if(m.data[1]==DESK_CONFIGURE)configured++;
    if(m.data[1]==DESK_TASK_RESULT){result_count++;result=(int32_t)desk_get32(m.data+12);}
    if(m.data[1]==DESK_WINDOW_INFO) {
        assert(desk_get32(m.data+4)==12&&desk_get32(m.data+12)==1&&desk_get32(m.data+20)==authenticated_pid);
        result_count++;result=0;
    }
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
static int display_set(struct desktop *d,uint16_t mode)
{(void)d;assert(mode==0x118);display_calls++;return 0;}
static int mixer_set(struct desktop *d,unsigned left,unsigned right,unsigned mute)
{(void)d;assert(left==30&&right==40&&!mute);mixer_calls++;return 0;}
static int open_path(struct desktop *d,const char *path)
{(void)d;assert(!strcmp(path,"/Documents/readme.txt"));open_calls++;return 91;}
static void request(struct desktop *d,int i,struct ciuki_message *m)
{
    result_count=0;result=-999;
    assert(!stock_kernel_message(1,m));desk_receive(d,i,m);desk_flush(d,i);
    if(result_count!=1)fprintf(stderr,"missing result opcode=%u app=%s count=%d channel=%d hello=%d version=%u minor=%u\n",
        m->data[1],d->clients[i].application,result_count,d->clients[i].channel,d->clients[i].hello,d->clients[i].version,d->clients[i].minor);
    assert(result_count==1);
}
void stockapps_desktop_handshake(uint32_t pid,int fd,const struct ciuki_w32_native_identity *identity)
{
    struct desk_ops ops={send_reply,stock_kernel_info,map_surface,unmap_surface,close_fd,present};
    struct desktop *d=calloc(1,sizeof(*d));assert(d);endpoint=fd;
    authenticated_pid=pid;configured=display_calls=mixer_calls=open_calls=0;
    desk_init(d,&ops,800,600);
    const char *names[]={"wordpad","control","files","tasks","mixer","sysmon"};
    for(unsigned k=0;k<sizeof(names)/sizeof(*names);k++) {
        snprintf(d->programs[k].name,sizeof(d->programs[k].name),"%s",names[k]);
        snprintf(d->programs[k].path,sizeof(d->programs[k].path),"/Programs/%s",names[k]);
        d->program_count++;
    }
    int i=desk_w32_accept_client(d,pid,fd,identity);assert(i>=0);
    struct desk_client *c=&d->clients[i];
    int control=!strcmp(identity->path,"/Programs/control"),files=!strcmp(identity->path,"/Programs/files");
    int tasks=!strcmp(identity->path,"/Programs/tasks"),mixer=!strcmp(identity->path,"/Programs/mixer");
    int sysapp=!strcmp(identity->path,"/Programs/sysmon"),unknown=!strcmp(identity->path,"/tmp/control");
    assert(c->taskman==tasks&&c->mixer==mixer&&c->sysapp==sysapp);
    assert((c->program==DESK_APP_CONTROL)==control&&(c->program==DESK_APP_FILES)==files);
    assert(unknown?!c->application[0]:!strcmp(c->application_path,identity->path));
    struct ciuki_message m;desk_message(&m,DESK_HELLO,4);m.data[0]=DESK_SHELL_VERSION;
    assert(!stock_kernel_message(1,&m)&&m.sender_pid==pid);
    desk_receive(d,i,&m);assert(d->clients[i].hello);
    int surface=stock_kernel_surface();assert(surface>=0);
    desk_message(&m,DESK_CREATE_WINDOW,23);m.data[0]=DESK_SHELL_VERSION;m.fd_count=1;m.fds[0]=surface;
    desk_put32(m.data+4,100);desk_put32(m.data+8,80);desk_put32(m.data+12,7);memcpy(m.data+16,"WordPad",7);
    assert(!stock_kernel_message(1,&m)&&m.sender_pid==pid);
    assert(m.fd_count==1&&!stock_kernel_info(m.fds[0],&(struct ciuki_surface_info){0}));
    desk_receive(d,i,&m);assert(d->clients[i].window&&!strcmp(d->clients[i].title,"WordPad"));
    desk_flush(d,i);assert(configured==1);
    /* Every child claims a privileged title; identity is already sealed. */
    snprintf(c->title,sizeof(c->title),"Control Panel / tasks / mixer");
    d->shell=1;d->display_set=display_set;d->mixer_set=mixer_set;d->open_path=open_path;
    desk_message(&m,DESK_SETTINGS,24);m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,10);desk_put32(m.data+8,DESK_SETTINGS_DISPLAY);desk_put32(m.data+12,0x118);
    request(d,i,&m);assert(result==(control?0:-EPERM)&&display_calls==control);
    desk_message(&m,DESK_MIXER_SET,20);m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,11);desk_put32(m.data+8,30);desk_put32(m.data+12,40);
    request(d,i,&m);assert(result==(mixer?0:-EPERM)&&mixer_calls==mixer);
    desk_message(&m,DESK_WINDOWS_QUERY,8);m.data[0]=DESK_SHELL_VERSION;desk_put32(m.data+4,12);
    request(d,i,&m);assert(tasks||sysapp?result>=0:result==-EPERM);
    const char *path="/Documents/readme.txt";unsigned n=(unsigned)strlen(path);
    desk_message(&m,DESK_LAUNCH,26+n);m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,13);desk_put32(m.data+8,10);memcpy(m.data+12,"shell-open",10);
    desk_put32(m.data+22,n);memcpy(m.data+26,path,n);
    request(d,i,&m);assert(result==(files?91:-EPERM)&&open_calls==files);
    /* Explorer Folder Options uses the same Files identity (deskprops). */
    desk_message(&m,DESK_SETTINGS,24);m.data[0]=DESK_SHELL_VERSION;
    desk_put32(m.data+4,14);desk_put32(m.data+8,DESK_SETTINGS_SHELLSTATE);
    request(d,i,&m);assert(result==((files||control)?0:-EPERM));
    desk_drop_client(d,i);stock_kernel_close(0,surface);free(d);
    puts("PASS fx-u13stockapps actual native HELLO/CREATE_WINDOW/CONFIGURE through production desktop and kernel channel");
}
