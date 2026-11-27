/* Production opt-in observer, fake file transport. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../desktop/replay_base.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../../apps/areatest/widgets.h"
static struct at_widget_record captured;
static unsigned writes,opens,closes,unlinks;
static int collision;
uint64_t du_now(void) {return 0x123456789ull;}
static char *test_env(const char *name) {assert(!strcmp(name,"CIUKI_AREATEST_OBSERVE"));return "1";}
static int test_open(const char *path,int flags,...) {assert(strstr(path,"/ATWIDGET"));assert(flags&O_EXCL);opens++;if(collision){errno=EEXIST;return -1;}return 17;}
static ssize_t test_write(int fd,const void *data,size_t size,off_t at) {assert(fd==17 && !at && size==sizeof(captured));memcpy(&captured,data,size);writes++;return (ssize_t)size;}
static int test_close(int fd) {assert(fd==17);closes++;return 0;}
static int test_unlink(const char *path) {assert(strstr(path,"/ATWIDGET"));unlinks++;return 0;}
int du_dialog_id(const struct du_ui *u) {return u->dialog.id;}
#define getenv test_env
#define open test_open
#define pwrite test_write
#define close test_close
#define unlink test_unlink
#include "../../../apps/libdeskui/areatest_observe.inc"
int main(void) {
    static struct du_ui u;static struct du_window w;
    w.ui=&u;w.configured=1;w.dpi=144;u.count=2;
    u.widgets[0]=(struct du_widget){.id=42,.box={10,20,30,40}};
    strcpy(u.widgets[0].text,"Private document contents");
    u.widgets[1]=(struct du_widget){.id=43,.box={20,30,40,50},.hidden=1};
    du_at_observe(&w);assert(opens==1 && writes==1 && captured.count==1 && captured.dpi==144);
    assert(captured.born_lo==0x23456789u && captured.born_hi==1);
    assert(captured.box[0].id==42 && captured.box[0].x==10 && captured.checksum==at_widget_checksum(&captured));
    for(size_t i=0;i+25<=sizeof(captured);i++)assert(memcmp((const char *)&captured+i,"Private document contents",25));
    du_at_observe(&w);assert(writes==1);
    u.tip.visible=1;du_at_observe(&w);assert(writes==2 && captured.tip==1 && !captured.help);
    u.help_tip.visible=1;u.dialog.id=77;u.dialog.items[0]=(struct du_widget){.id=-4000,.box={1,2,40,20}};
    du_at_observe(&w);assert(writes==3 && captured.help==1 && captured.count==2 && captured.box[1].dialog);
    du_at_close();assert(closes==1 && unlinks==1);
    collision=1;du_at_observe(&w);assert(opens==2 && writes==3);du_at_close();assert(unlinks==1);
    puts("PASS toolkit geometry observer: actual state, no text, change suppression and collision refusal");
}
