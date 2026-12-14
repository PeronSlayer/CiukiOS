/* SPDX-License-Identifier: MIT -- Files' ISO action runs on its scan worker. */
#include "present_stub.h"
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "files_wait.h"
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static pthread_t window_thread;
static unsigned mounts,ejects;
static int mount_error;
static int mounted;
static int mount_image(const char *path,unsigned *drive)
{
    assert(!pthread_equal(pthread_self(),window_thread));
    assert(!strcmp(path,"/mnt/e/disc.ISO")); mounts++;
    if (mount_error) return mount_error;
    if (fake_lookup("/mnt/d")<0) assert(fake_create("/mnt/d",FM_DIR)>=0);
    else fake_nodes[fake_lookup("/mnt/d")].live=1;
    mounted=1; *drive=3; return 0;
}
static int media(struct ciuki_media_state *r)
{
    *r=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*r)};
    if (mounted) { r->removable_mask=1u<<3; r->type[3]=CIUKI_MEDIA_OPTICAL; r->generation[3]=99; }
    return 0;
}
static int label(unsigned drive,char out[33])
{ if (drive!=3 || !mounted) return -ENOENT; strcpy(out,"FIXTURE"); return 0; }
static int remove_image(unsigned drive,uint32_t generation)
{
    assert(!pthread_equal(pthread_self(),window_thread) && drive==3 && generation==99);
    mounted=0; fake_nodes[fake_lookup("/mnt/d")].live=0; ejects++; return 0;
}
static unsigned row(const char *name)
{
    for (unsigned i=0;i<app.model.count;i++) if (!strcmp(app.model.entries[i].name,name)) return i;
    assert(!"missing fixture row"); return 0;
}
int main(void)
{
    fake_image_tree();
    if (fake_lookup("/mnt/e")<0) assert(fake_create("/mnt/e",FM_DIR)>=0);
    assert(fake_file("/mnt/e/disc.ISO",42,0)>=0);
    window_thread=pthread_self();
    app.media_mount=mount_image; app.media_remove=remove_image; app.media_read=media; app.media_label=label;
    du_init(&ui,pixels,760,520); assert(!files_setup(&app,&ui,&fake_vfs,"/mnt/e"));
    unsigned image_row=row("disc.ISO");
    struct du_event e={.type=DU_EV_CONTEXT,.id=107,.index=(int)image_row,.x=300,.y=200};
    files_event(&ui,&e,&app);
    int action=0;
    for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && !strcmp(app.popup[i].label,"Mount")) action=app.popup[i].id;
    assert(action==7499); du_popups_close(&ui);
    e=(struct du_event){.type=DU_EV_OPEN,.id=107,.index=(int)image_row}; files_event(&ui,&e,&app);
    assert(mounts==1 && !strcmp(app.model.path,"/mnt/d") && app.media.type[3]==CIUKI_MEDIA_OPTICAL);
    files_properties_path(&app,"/mnt/d");
    for (unsigned i=0;app.job_active && i<2000;i++) {
        ui.now+=10000000ull; du_tick(&ui,ui.now); files_test_wait(&app);
        struct timespec pause={.tv_nsec=1000000}; nanosleep(&pause,0);
    }
    assert(app.property_drive==3); du_dialog_close(&ui);
    assert(!files_navigate(&app,FM_COMPUTER));
    unsigned d=0; int have_drive=0;
    for (unsigned i=0;i<app.model.count;i++) if (!strncmp(app.rows[i].text[0],"FIXTURE",7)) { d=i;have_drive=1; }
    assert(have_drive && app.rows[d].icon16 && app.rows[d].icon32);
    fm_select(&app.model,d,0); files_update(&app);
    /* Select the actual Eject item from the drive's existing context menu. */
    e=(struct du_event){.type=DU_EV_CONTEXT,.id=107,.index=(int)d,.x=300,.y=200}; files_event(&ui,&e,&app);
    int eject=0;
    for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && strstr(app.popup[i].label,"Eject")) eject=app.popup[i].id;
    assert(eject); du_popups_close(&ui);
    e=(struct du_event){.type=DU_EV_ACTIVATE,.id=eject}; files_event(&ui,&e,&app);
    assert(ejects==1 && !mounted);
    assert(!files_navigate(&app,"/mnt/e")); image_row=row("disc.ISO");
    mount_error=-EINVAL;
    fm_select(&app.model,image_row,0);
    e=(struct du_event){.type=DU_EV_ACTIVATE,.id=action}; files_event(&ui,&e,&app);
    assert(mounts==2 && strstr(ui.dialog.text,"not a supported ISO 9660")); du_dialog_close(&ui);
    files_destroy(&app); du_release(&ui); fake_assert_clean();
    puts("PASS Files ISO: double-click and Mount context action, worker I/O, CD root/label/icon/Properties/Eject, invalid-image message");
    return 0;
}
