/* Opt-in geometry/state only: no labels, edit text or document data. The
 * driver still injects every action through the desktop. SPDX-License-Identifier: MIT */
#include "../areatest/widgets.h"
static int du_at_fd=-1,du_at_enabled=-1;
static char du_at_path[96];
static uint32_t du_at_last;
static uint64_t du_at_born;
static void du_at_observe(struct du_window *w)
{
    if(du_at_enabled<0) {const char *e=getenv("CIUKI_AREATEST_OBSERVE");du_at_enabled=e && !strcmp(e,"1");}
    if(!du_at_enabled || !w->configured)return;
    if(du_at_fd<0) {
        snprintf(du_at_path,sizeof(du_at_path),"/Documents/SelfTest/ATWIDGET%u",(unsigned)getpid());
        du_at_fd=open(du_at_path,O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if(du_at_fd<0) {du_at_enabled=0;return;}
        du_at_born=du_now();
    }
    static struct at_widget_record r;
    memset(&r,0,sizeof(r));r.magic=AT_WIDGET_MAGIC;r.pid=(uint32_t)getpid();r.dpi=w->dpi ? w->dpi:96;
    r.born_lo=(uint32_t)du_at_born;r.born_hi=(uint32_t)(du_at_born>>32);
    r.tip=!!w->ui->tip.visible;r.help=!!w->ui->help_tip.visible;
    for(unsigned pane=0;pane<2;pane++) {
        const struct du_widget *v=pane ? w->ui->dialog.items:w->ui->widgets;
        unsigned count=pane ? DU_DIALOG_ITEMS:w->ui->count;
        if(pane && !du_dialog_id(w->ui))continue;
        for(unsigned k=0;k<count && r.count<AT_WIDGET_MAX;k++) {
            if(!v[k].id || v[k].hidden || v[k].box.w<=0 || v[k].box.h<=0)continue;
            struct du_rect b=v[k].box;
            r.box[r.count++]=(struct at_widget_box){v[k].id,b.x,b.y,b.w,b.h,pane,!!v[k].disabled};
        }
    }
    r.checksum=at_widget_checksum(&r);
    if(r.checksum==du_at_last)return;
    if(pwrite(du_at_fd,&r,sizeof(r),0)==(ssize_t)sizeof(r)) {
        du_at_last=r.checksum;
        fprintf(stderr,"[deskui] areatest pid=%u tip=%u help=%u widgets=%u\n",r.pid,r.tip,r.help,r.count);
    }
}
static void du_at_close(void)
{if(du_at_fd>=0){close(du_at_fd);unlink(du_at_path);du_at_fd=-1;}}
