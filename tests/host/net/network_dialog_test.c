/* Real native Open/Save picker, nested password sheet and worker. Only the
 * device and directory transport boundaries are replaced. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
extern const char *ciuki_dgettext(const char *,const char *);
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/libdeskui/internal.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../desktop/present_stub.h"
static int authenticated,connected,mapped,acl;
static unsigned attempts;
int __real_open(const char *,int,...);
int __wrap_open(const char *path,int flags,...)
{ return __real_open(!strcmp(path,"/dev/net")?"/dev/null":path,flags,0600); }
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t bytes)
{
    (void)fd;struct ciuki_network_mapping *q=record;
    assert(op==NET_PROVIDER_CONTROL&&bytes==sizeof(*q)&&q->size==bytes&&q->version==1);
    if(q->operation==CIUKI_NETWORK_ENUM){
        if(q->index||(!mapped&&!connected)){errno=ENOENT;return -1;}
        q->letter=mapped?'Z':0;q->connected=connected;strcpy(q->target,"\\\\server\\locked");strcpy(q->user,"owner");return 0;
    }
    assert(q->operation==(mapped?CIUKI_NETWORK_RECONNECT:CIUKI_NETWORK_MAP));
    assert(q->letter==(mapped?'Z':0)&&!strcmp(q->target,"\\\\server\\locked"));
    assert(q->flags==CIUKI_NETWORK_SAVE_PASSWORD&&!strcmp(q->user,"owner"));attempts++;
    int ok=!strcmp(q->password,"secret");memset(q->password,0,sizeof(q->password));
    if(!ok){errno=EACCES;return -1;}authenticated=connected=1;return 0;
}
static int list(void *ctx,const char *path,struct du_file_entry *entries,unsigned cap,unsigned *count)
{
    (void)ctx;(void)entries;(void)cap;*count=0;
    if((!strncmp(path,"//server/locked",15)||!strncmp(path,"/mnt/z",6))&&(!authenticated||acl))return -EACCES;
    return 0;
}
static void frame(struct du_ui *u,const char *folder,const char *name)
{
    du_render(u);char path[1040];snprintf(path,sizeof(path),"%s/%s.xrgb",folder,name);
    FILE *f=fopen(path,"wb");assert(f&&fwrite(u->canvas.pixels,4,800*600,f)==800*600&&!fclose(f));
}
static void wait_worker(struct du_ui *u)
{
    for(unsigned i=0;u->dialog.id==-9600&&u->dialog.items[0].disabled;i++){
        assert(i<3000);struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL);
        du_tick(u,(uint64_t)(i+1)*10000000ull);
    }
}
static void submit(struct du_ui *u,const char *password)
{
    du_set_text(&u->dialog.items[5],"owner");du_set_text(&u->dialog.items[7],password);
    assert(u->dialog.accept(u,0,u->dialog.accept_ctx)==1&&!u->dialog.items[7].text[0]);wait_worker(u);
}
int main(int argc,char **argv)
{
    assert(argc==2);setvbuf(stdout,NULL,_IONBF,0);
    struct du_ui *u=calloc(1,sizeof(*u));uint32_t *pixels=calloc(800*600,4);assert(u&&pixels);du_init(u,pixels,800,600);
    struct du_file_options o={.title="Open",.folder="//server/locked/sub",.lister=list};
    assert(!du_file_open(u,71,&o)&&u->dialog.id==-9600&&du_dialog_depth(u)==1);
    assert(u->dialog.items[7].secret&&u->dialog.items[8].value);
    du_set_text(&u->dialog.items[7],"Secret1");frame(u,argv[1],"native-password");
    du_set_text(&u->dialog.items[7],"Another");frame(u,argv[1],"native-password-mask-equivalent");
    submit(u,"wrong");assert(u->dialog.id==-9600&&!strcmp(u->dialog.items[9].text,ciuki_dgettext("libdeskui","The network password is not correct. Try again.")));frame(u,argv[1],"native-password-retry");
    submit(u,"secret");assert(u->dialog.kind==DU_DLG_OPEN&&!strcmp(u->dialog.folder,"//server/locked/sub")&&attempts==2);du_dialog_close_all(u);
    assert(!du_file_open(u,72,&o)&&u->dialog.kind==DU_DLG_OPEN&&attempts==2);du_dialog_close_all(u);
    connected=authenticated=0;assert(!du_file_open(u,73,&o)&&u->dialog.id==-9600);
    du_dialog_finish(u,1,"");assert(u->dialog.kind==DU_DLG_OPEN&&attempts==2);du_dialog_close_all(u);
    mapped=1;o.flags=DU_FILE_SAVE;o.folder="/mnt/z/folder";
    assert(!du_file_open(u,74,&o)&&u->dialog.id==-9600);submit(u,"secret");
    assert(u->dialog.kind==DU_DLG_SAVE&&!strcmp(u->dialog.folder,"/mnt/z/folder")&&attempts==3);du_dialog_close_all(u);
    acl=1;assert(!du_file_open(u,75,&o)&&u->dialog.kind==DU_DLG_SAVE&&attempts==3);du_dialog_close_all(u);
    acl=connected=authenticated=0;o.flags=0;o.folder="/";
    assert(!du_file_open(u,76,&o));du_set_text(&u->dialog.items[5],"Z:\\folder\\file");u->dialog.focus=5;
    du_dialog_key(u,DU_KEY_ENTER);assert(u->dialog.id==-9600);submit(u,"secret");
    assert(u->dialog.kind==DU_DLG_OPEN&&!strcmp(u->dialog.folder,"/mnt/z/folder")&&attempts==4);du_dialog_close_all(u);
    free(u);free(pixels);
    puts("PASS native Open/Save UNC and mapped password sheets, wrong-password retry, save, silent next open, cancel and live ACL refusal");return 0;
}
