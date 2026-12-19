#include "tabnav_walk.h"
/* SPDX-License-Identifier: MIT
 * Files controller and libdeskui rendering against the fake image tree.
 * Replays the files-qemu-t23 script in client coordinates, checks the
 * checkpoints and filesystem outcome, and writes deterministic frames. */
#include "fake_vfs.h"
#include "../../../apps/desktop/media_notice.h"
#include "../../../apps/files/app.h"
#include "../../../apps/desktop/icon_labels.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <pthread.h>
#include "program_icon_fixture.h"

static void raw_files_event(struct du_ui *u,const struct du_event *e,void *arg)
{ files_event(u,e,arg); }
#include "files_wait.h"

#define WIDTH 760
#define HEIGHT 520
static uint32_t *pixels;
static struct du_ui ui;
static struct files_app app;
static const char *out_dir, *portrait_path;
static uint64_t clock_ns = 1000000000ull;
static int checkpoints[8], checkpoint_count, closed;

static void dump(const char *name)
{
    du_render(&ui);
    uint32_t *partial=malloc(WIDTH*HEIGHT*4); assert(partial); memcpy(partial,pixels,WIDTH*HEIGHT*4);
    ui.dirty=1; du_render(&ui);
    if (memcmp(partial,pixels,WIDTH*HEIGHT*4)) { fprintf(stderr,"Partial frame differs: %s\n",name); }
    assert(!memcmp(partial,pixels,WIDTH*HEIGHT*4)); free(partial);
    assert(pixels[WIDTH * HEIGHT] == 0xdeadbeefu);
    tabnav_walk(&ui,name);
    if (!out_dir) return;
    char path[1024]; snprintf(path, sizeof(path), "%s/files-%s.xrgb", out_dir, name);
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(pixels, 4, WIDTH * HEIGHT, f) == WIDTH * HEIGHT);
    fclose(f);
}
static void event(int type, int code, int value, int value2)
{
    clock_ns += 20000000ull;
    struct ciuki_input_event e = {.type = (uint32_t)type, .code = code, .value = value, .value2 = value2, .monotonic_ns = clock_ns};
    du_input(&ui, &e);
    files_test_wait(&app);
}
static void motion(int x, int y) { event(CIUKI_INPUT_MOTION, 0, x, y); }
static void press(int b) { event(CIUKI_INPUT_BUTTON, b, 1, 0); }
static void release(int b) { event(CIUKI_INPUT_BUTTON, b, 0, 0); }
static void click(int x, int y) { motion(x, y); press(1); release(1); clock_ns += 600000000ull; }
static void rclick(int x, int y) { motion(x, y); press(2); release(2); clock_ns += 600000000ull; }
static void key(int code) { event(CIUKI_INPUT_KEY, code, 1, 0); event(CIUKI_INPUT_KEY, code, 0, 0); }
static void chord(int mod, int code) { event(CIUKI_INPUT_KEY, mod, 1, 0); key(code); event(CIUKI_INPUT_KEY, mod, 0, 0); }
static void tick(void) { for (int i = 0; i < 200 && app.job_active; i++) { clock_ns += 100000000ull; du_tick(&ui, clock_ns); files_test_wait(&app); struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL); } }
static void on_checkpoint(struct files_app *a, int stage) { (void)a; checkpoints[checkpoint_count++] = stage; }
static void on_close(struct files_app *a) { (void)a; closed = 1; }
/* Keep the worker's copy pending until the UI has requested cancellation.
 * The UI's clipboard reads continue, so timing cannot turn this into a completed copy. */
static int hold_cancel_read;
static pthread_t cancel_ui_thread;
static int cancel_read(void *ctx, int fd, void *buffer, unsigned count)
{
    if (!pthread_equal(pthread_self(),cancel_ui_thread))
        while (__atomic_load_n(&hold_cancel_read,__ATOMIC_ACQUIRE)) {
            struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
        }
    return fake_vfs.read(ctx,fd,buffer,count);
}
static int control_spawned;
static int control_spawn(struct files_app *a, const char *program, char *const argv[])
{
    (void)a; assert(!strcmp(program, "/Programs/control") && !strcmp(argv[0], "control") &&
                    !strcmp(argv[1], "--panel=home") && !argv[2]);
    control_spawned++; return 77;
}
static int spawned;
static char launched[80], launch_path[FM_PATH];
static int on_spawn(struct files_app *a, const char *program, char *const argv[])
{
    (void)a; spawned++; snprintf(launched,sizeof(launched),"%s",program);
    snprintf(launch_path,sizeof(launch_path),"%s",argv[1]?argv[1]:"");
    return !strcmp(program,"/Programs/lua") || !strcmp(program,"/Programs/paint") || !strcmp(program,"/Programs/viewer") ||
           !strcmp(program,"/Programs/music") || !strcmp(program,"/Programs/control") || !strcmp(program,"/Programs/mplayer") ? 77 : -2;
}
static int portrait(uint32_t *p)
{
    if (!portrait_path) return -1;
    FILE *f = fopen(portrait_path, "rb"); if (!f) return -1;
    size_t n = fread(p, 4, 256 * 256, f); fclose(f);
    return n == 256 * 256 ? 0 : -1;
}
static int list_row_y(struct du_widget *list, unsigned index) { struct du_rect r = du_list_label(list, index); return r.y + r.h / 2; }
static int list_find(const char *name)
{ for (unsigned i = 0; i < app.model.count; i++) if (!strcmp(app.model.entries[i].name, name)) return (int)i; return -1; }

static void type(const char *text)
{
    static const unsigned char letters[] = {
        0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
        0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c
    };
    for (; *text; text++) {
        unsigned c = (unsigned char)*text, code; int shift = 0;
        if (c >= 'A' && c <= 'Z') { shift = 1; c += 'a' - 'A'; }
        if (c >= 'a' && c <= 'z') code = letters[c - 'a'];
        else if (c == ':') { shift = 1; code = 0x27; }
        else if (c == '\\') code = 0x2b;
        else if (c == '/') code = 0x35;
        else if (c == ' ') code = 0x39;
        else { assert(!"unmapped character"); code = 0; }
        if (shift) chord(DU_KEY_LSHIFT, (int)code); else key((int)code);
    }
}
static void address(const char *text)
{ chord(DU_KEY_LALT, 0x20); type(text); key(DU_KEY_ENTER); }
static void activate(int id)
{ struct du_event e = {.type = DU_EV_ACTIVATE, .id = id}; files_event(&ui, &e, &app); }

static int removal_error, removal_calls;
static struct ciuki_media_state media_state;
static int read_media(struct ciuki_media_state *s) { *s=media_state; return 0; }
static int remove_media(unsigned d,uint32_t gen)
{
    assert((d==4 && gen==77) || (d==3 && gen==88)); removal_calls++;
    if (removal_error) return removal_error;
    fake_nodes[fake_lookup(d==3 ? "/mnt/d" : "/mnt/e")].live=0; media_state.removable_mask &= ~(1u<<d);
    media_state.type[d]=d==3 ? CIUKI_MEDIA_OPTICAL : CIUKI_MEDIA_SAFE_REMOVED; /* fx-emptydrive: D: stays */
    return 0;
}
static int blockers(unsigned drive,uint32_t generation,struct ciuki_media_blockers *b)
{
    assert(drive==4 && generation==77);
    *b=(struct ciuki_media_blockers){.count=2,.programs={{42,"ciuknote"},{43,"terminal"}}}; return 0;
}
static void removable_ui_tests(void)
{
    fake_image_tree(); fake_create("/mnt/e",FM_DIR);
    memset(&app,0,sizeof(app));du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media;app.media_remove=remove_media;app.media_blockers=blockers;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=1u<<4};media_state.generation[4]=77;media_state.type[4]=CIUKI_MEDIA_USB;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    int row=list_find("E:");assert(row>=0);fm_select(&app.model,(unsigned)row,0);files_update(&app);
    assert(!strcmp(app.rows[row].text[2],"Removable Drive") && app.rows[row].icon16 && app.rows[row].icon32);
    struct du_event e={.type=DU_EV_CONTEXT,.id=107,.index=row,.x=300,.y=200};files_event(&ui,&e,&app);
    int action=0;for(unsigned i=0;i<app.popup_count;i++)if(app.popup[i].label && strstr(app.popup[i].label,"Safely"))action=app.popup[i].id;
    assert(action);du_popup(&ui,NULL,0,0,0,0);
    removal_error=-EBUSY;activate(action);files_test_wait(&app);assert(removal_calls==1 && ui.dialog.kind && media_state.removable_mask);
    assert(strstr(ui.dialog.text,"ciuknote (42)") && strstr(ui.dialog.text,"terminal (43)"));
    key(DU_KEY_ENTER);removal_error=0;activate(action);files_test_wait(&app);
    assert(removal_calls==2 && !app.model.path[0] && list_find("E:")<0 && strstr(app.note,"safe to unplug"));
    files_destroy(&app);fake_assert_clean();
    fake_image_tree(); memset(&app,0,sizeof(app));du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media;app.media_remove=remove_media;app.media_blockers=blockers;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state)};
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(list_find("D:")<0); fake_create("/mnt/d",FM_DIR);
    media_state.removable_mask=1u<<3;media_state.generation[3]=88;media_state.type[3]=CIUKI_MEDIA_OPTICAL;
    files_update(&app); /* unrelated UI activity must not consume the change */
    e=(struct du_event){.type=DU_EV_TICK,.id=2};files_event(&ui,&e,&app);
    row=list_find("D:");assert(row>=0 && !strcmp(app.rows[row].text[2],"CD-ROM Drive") && app.rows[row].icon16 && app.rows[row].icon32);
    assert(!files_navigate(&app,"/mnt/d"));
    /* fx-emptydrive: the kernel keeps type[3] optical after the disc leaves. */
    fake_nodes[fake_lookup("/mnt/d")].live=0;media_state.removable_mask=0;media_state.generation[3]=0;
    files_event(&ui,&e,&app);row=list_find("D:");
    assert(!app.model.path[0] && row>=0 && !strcmp(app.rows[row].text[0],"Compact Disc (D:)") && !strcmp(app.rows[row].text[2],"CD-ROM Drive"));
    fake_create("/mnt/d",FM_DIR);media_state.removable_mask=1u<<3;media_state.generation[3]=88;media_state.type[3]=CIUKI_MEDIA_OPTICAL;
    files_event(&ui,&e,&app);row=list_find("D:");assert(row>=0);fm_select(&app.model,(unsigned)row,0);files_update(&app);
    struct du_event context={.type=DU_EV_CONTEXT,.id=107,.index=row,.x=300,.y=200};files_event(&ui,&context,&app);
    int eject=0;for(unsigned i=0;i<app.popup_count;i++)if(app.popup[i].label && strstr(app.popup[i].label,"Eject"))eject=app.popup[i].id;
    assert(eject==action);du_popup(&ui,NULL,0,0,0,0);
    removal_error=0;activate(action);files_test_wait(&app);row=list_find("D:");
    assert(row>=0 && !strcmp(app.rows[row].text[0],"Compact Disc (D:)") && strstr(app.note,"disc has been ejected"));
    files_destroy(&app);fake_assert_clean();
    puts("PASS Files removable Computer view: E: Tango icon/type, context action, busy error, generation, safe detach and refresh");
    puts("PASS Files optical Computer view: runtime insertion/removal, D: CD-ROM icon/type, expired folder returns to Computer, reinsertion and eject text");
}
/* fx-ejectui: Eject/Safely Remove runs on its own thread. The gate holds
 * the device call the way the T23's tray held it for 2.3 s (upd12p): the
 * kernel has already detached the volume (the media state says so), the
 * window still answers input and makes no media poll of its own (a listing
 * of the drive would make the kernel's in-use check refuse the removal),
 * and the result is applied as soon as the call returns. */
static pthread_mutex_t gate_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed=PTHREAD_COND_INITIALIZER;
static int gate_entered, gate_open, gate_calls;
static int removal_thread_error;
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *thread,const pthread_attr_t *attr,void *(*run)(void *),void *arg)
{
    if (removal_thread_error) { int error=removal_thread_error; removal_thread_error=0; return error; }
    return __real_pthread_create(thread,attr,run,arg);
}
static pthread_t gate_ui_thread;   /* the window's thread must never make the device call */
static int gated_remove(unsigned d,uint32_t gen)
{
    assert((d==3 && gen==88) || (d==4 && gen==77));
    assert(!pthread_equal(pthread_self(),gate_ui_thread));
    /* The kernel's detach comes first (optical_eject, usb_storage_eject). */
    fake_nodes[fake_lookup(d==3 ? "/mnt/d" : "/mnt/e")].live=0;
    media_state.removable_mask&=~(1u<<d);
    media_state.type[d]=d==3 ? CIUKI_MEDIA_OPTICAL : CIUKI_MEDIA_SAFE_REMOVED;
    pthread_mutex_lock(&gate_lock); gate_entered=1; gate_calls++; pthread_cond_broadcast(&gate_changed);
    while (!gate_open) pthread_cond_wait(&gate_changed,&gate_lock);
    pthread_mutex_unlock(&gate_lock);
    return 0;
}
static void gate_wait_entered(void)
{
    pthread_mutex_lock(&gate_lock);
    while (!gate_entered) pthread_cond_wait(&gate_changed,&gate_lock);
    pthread_mutex_unlock(&gate_lock);
}
static void gate_release(void)
{ pthread_mutex_lock(&gate_lock); gate_open=1; pthread_cond_broadcast(&gate_changed); pthread_mutex_unlock(&gate_lock); }
static void removal_async_case(unsigned d)
{
    const char *mount=d==3 ? "/mnt/d" : "/mnt/e", *letter=d==3 ? "D:" : "E:";
    fake_image_tree(); fake_create(mount,FM_DIR); fake_file(d==3 ? "/mnt/d/SETUP.EXE" : "/mnt/e/NOTES.TXT",64,1);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media; app.media_remove=gated_remove; app.media_blockers=blockers;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=1u<<d};
    media_state.generation[d]=d==3 ? 88 : 77; media_state.type[d]=d==3 ? CIUKI_MEDIA_OPTICAL : CIUKI_MEDIA_USB;
    gate_entered=gate_open=gate_calls=0; gate_ui_thread=pthread_self();
    assert(!files_test_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    int row=list_find(letter); assert(row>=0); fm_select(&app.model,(unsigned)row,0); files_update(&app);
    struct du_event context={.type=DU_EV_CONTEXT,.id=107,.index=row,.x=300,.y=200}; files_event(&ui,&context,&app);
    int action=0; for (unsigned i=0;i<app.popup_count;i++)
        if (app.popup[i].label && strstr(app.popup[i].label,d==3 ? "Eject" : "Safely")) action=app.popup[i].id;
    assert(action); du_popup(&ui,NULL,0,0,0,0);
    /* An open view of the drive (Eject from its own File menu). */
    assert(!files_test_navigate(&app,mount) && !strcmp(app.model.path,mount));
    /* The real event entry (files_wait.h: the wrapper waits at action ends). */
    struct du_event command_event={.type=DU_EV_ACTIVATE,.id=action};
    /* fx-cxdesk: exhausted thread slots/memory must never run the device call on the window thread. */
    removal_thread_error=d==3 ? EAGAIN : ENOMEM;
    files_event_now(&ui,&command_event,&app);
    assert(!removal_thread_error && !app.removal && !gate_calls && du_dialog_id(&ui));
    assert(strstr(ui.dialog.text,"safely removed") && !strcmp(app.model.path,mount));
    assert(media_state.removable_mask==(1u<<d) && fake_lookup(mount)>=0);
    du_render(&ui); key(DU_KEY_ENTER); assert(!du_dialog_id(&ui));
    /* A fresh command can schedule normally once a thread is available. */
    files_event_now(&ui,&command_event,&app);
    /* The command returned while the device call is in flight. */
    gate_wait_entered(); assert(app.removal && gate_calls==1 && !strcmp(app.model.path,mount));
    /* The window answers: a second Eject is not queued, a media tick lists
     * nothing (the drive stays unused), keys and paints are served. */
    files_event_now(&ui,&command_event,&app); struct du_event poll={.type=DU_EV_TICK,.id=2};
    uint64_t polled=app.media_poll_ns;   /* scan_submit(SCAN_MEDIA) stamps it with ui.now */
    for (int i=0;i<3;i++) { ui.now+=1000000000ull; files_event_now(&ui,&poll,&app); assert(app.media_poll_ns==polled); }
    clock_ns+=20000000ull;   /* a key without the action-boundary wait (it would wait for the removal) */
    struct ciuki_input_event down={.type=CIUKI_INPUT_KEY,.code=DU_KEY_DOWN,.value=1,.monotonic_ns=clock_ns};
    du_input(&ui,&down); down.value=0; du_input(&ui,&down); files_update(&app); du_render(&ui);
    assert(app.removal && gate_calls==1);
    gate_release(); files_test_wait(&app);
    assert(!app.removal && gate_calls==1 && !app.model.path[0]);
    row=list_find(letter);
    if (d==3) assert(row>=0 && !strcmp(app.rows[row].text[0],"Compact Disc (D:)") && strstr(app.note,"disc has been ejected"));
    else assert(row<0 && strstr(app.note,"safe to unplug"));
    assert(!(app.media.removable_mask&(1u<<d)));
    files_destroy(&app); fake_assert_clean();
}
static void removal_async_tests(void)
{
    removal_async_case(3); removal_async_case(4);
    puts("PASS fx-cxdesk eject scheduling: EAGAIN/ENOMEM reports an error without device I/O, retains the medium and view, paints and accepts retry");
    puts("PASS fx-ejectui Files: Eject (CD D:) and Safely Remove (USB E:) from an open view of the drive run off the window's thread; the window answers input, paints and makes no media poll while the device call is held; one request at a time; the result returns the view to Computer as the call ends");
}
/* fx-emptydrive: an empty CD-ROM drive (Windows 98): listed in Computer and
 * the tree as "Compact Disc (D:)" with the CD-ROM icon and type; opening it
 * asks "Please insert a disk into drive D:" with Retry/Cancel; a disc
 * inserted before Retry is browsed; after the eject D: stays listed. */
static void dialog_answer(int index);
static void fixed_volume_ui_tests(void)
{
    fake_image_tree();memset(&app,0,sizeof(app));du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media;app.media_remove=remove_media;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state)};
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));assert(list_find("E:")<0);
    fake_create("/mnt/e",FM_DIR);media_state.generation[4]=9;
    struct du_event poll={.type=DU_EV_TICK,.id=2};files_event(&ui,&poll,&app);
    int row=list_find("E:");assert(row>=0 && app.rows[row].icon16 && app.rows[row].icon32);
    assert(!app.media.removable_mask && app.media.type[4]==CIUKI_MEDIA_NONE);
    assert(!files_navigate(&app,"/mnt/e"));
    fake_nodes[fake_lookup("/mnt/e")].live=0;media_state.generation[4]=0;
    files_event(&ui,&poll,&app);assert(!app.model.path[0] && list_find("E:")<0);
    fake_create("/mnt/e",FM_DIR);media_state.generation[4]=11;
    files_event(&ui,&poll,&app);assert(list_find("E:")>=0);
    assert(!files_navigate(&app,"/mnt/e"));
    fake_nodes[fake_lookup("/mnt/e")].live=0;media_state.generation[4]=0;
    key(DU_KEY_F5); /* Refresh consumes the removal before the poll. */
    assert(!app.model.path[0] && list_find("E:")<0 && !app.media.generation[4]);
    files_event(&ui,&poll,&app);assert(!app.model.path[0] && list_find("E:")<0);
    files_destroy(&app);fake_assert_clean();
    puts("PASS Files fixed-volume live update: open Computer view gains new drive, deleted folder returns to Computer on poll or Refresh-before-poll, letter reuse; no removable classification");
}
static void empty_optical_ui_tests(void)
{
    fake_image_tree(); memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media; app.media_remove=remove_media;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state)};
    media_state.type[3]=CIUKI_MEDIA_OPTICAL;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    int row=list_find("D:");
    assert(row>=0 && !strcmp(app.rows[row].text[0],"Compact Disc (D:)") && !strcmp(app.rows[row].text[2],"CD-ROM Drive"));
    assert(app.rows[row].icon16 && app.rows[row].icon32 && app.rows[row].icon16==du_icon_argb(du_icon_name("place:optical"),16));
    int tree_d=0; for (unsigned i=0;i<app.tree_count;i++) tree_d|=!strcmp(app.tree[i].path,"/mnt/d"); assert(tree_d);
    dump("empty-cd-computer");
    /* No disc: the Windows 98 prompt, Retry asks again, Cancel stays put. */
    assert(!files_navigate(&app,"D:\\"));
    assert(!app.model.path[0] && strstr(ui.dialog.text,"Please insert a disk into drive D:"));
    assert(ui.dialog.buttons==2 && ui.dialog.cancel==1);
    dump("empty-cd-insert");
    dialog_answer(0); assert(strstr(ui.dialog.text,"Please insert a disk into drive D:"));
    dialog_answer(1); assert(!du_dialog_id(&ui) && !app.model.path[0]);
    /* A disc arrives (the kernel mounts it at the same letter); Retry browses it. */
    assert(!files_navigate(&app,"D:\\")); assert(strstr(ui.dialog.text,"Please insert a disk into drive D:"));
    fake_create("/mnt/d",FM_DIR); fake_file("/mnt/d/SETUP.EXE",64,1);
    media_state.removable_mask=1u<<3; media_state.generation[3]=88;
    dialog_answer(0); assert(!du_dialog_id(&ui) && !strcmp(app.model.path,"/mnt/d") && list_find("SETUP.EXE")>=0);
    /* The 500 ms media poll (paused while the prompt was open) sees the disc. */
    struct du_event poll={.type=DU_EV_TICK,.id=2}; files_event(&ui,&poll,&app); files_test_wait(&app);
    assert(!strcmp(app.model.path,"/mnt/d") && (app.media.removable_mask&(1u<<3)));
    /* Eject from Computer: D: stays, empty again. */
    assert(!files_navigate(&app,FM_COMPUTER)); row=list_find("D:"); assert(row>=0);
    fm_select(&app.model,(unsigned)row,0); files_update(&app);
    struct du_event context={.type=DU_EV_CONTEXT,.id=107,.index=row,.x=300,.y=200}; files_event(&ui,&context,&app);
    int eject=0; for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && strstr(app.popup[i].label,"Eject")) eject=app.popup[i].id;
    assert(eject); du_popup(&ui,NULL,0,0,0,0);
    fake_nodes[fake_lookup("/mnt/d/SETUP.EXE")].live=0;
    removal_error=0; removal_calls=0; activate(eject); files_test_wait(&app); assert(removal_calls==1);
    row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"Compact Disc (D:)") && strstr(app.note,"disc has been ejected"));
    /* No Eject entry on the empty drive. */
    fm_select(&app.model,(unsigned)row,0); files_update(&app); files_event(&ui,&context,&app);
    eject=0; for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && strstr(app.popup[i].label,"Eject")) eject=app.popup[i].id;
    assert(!eject); du_popup(&ui,NULL,0,0,0,0);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-emptydrive Files: empty CD-ROM D: listed as Compact Disc (D:) in Computer and the tree, Insert-disk prompt with Retry/Cancel, browse after insertion, D: kept after eject");
}
/* fx-17b: floppy drives. A: is listed whenever the controller found the
 * drive; opening it reads the diskette (MEDIA_FLOPPY_LOAD) and without one
 * asks "Please insert a disk into drive A:" with Retry/Cancel (Windows 98).
 * Drive Properties show capacity and free space, "calculating..." while a
 * background free count runs. */
static int floppy_loads, floppy_disk;
static int load_floppy(unsigned d)
{
    assert(d==0); floppy_loads++;
    if (!floppy_disk) return -ENXIO;
    if (fake_lookup("/mnt/a")<0) { fake_create("/mnt/a",FM_DIR); fake_file("/mnt/a/GAME.TXT",12,1); }
    media_state.removable_mask|=1u; media_state.generation[0]=5; return 0;
}
static struct ciuki_media_space space_reply;
static unsigned space_drives;
static int read_space(unsigned d, struct ciuki_media_space *sp) { space_drives|=1u<<d; *sp=space_reply; return 0; }
static void dialog_answer(int index)
{
    int id=du_dialog_id(&ui); assert(id); du_dialog_close(&ui);
    struct du_event r={.type=DU_EV_DIALOG,.id=id,.index=index}; files_event(&ui,&r,&app); files_test_wait(&app);
}
/* fx-usbstick round 2: a USB card reader without a card (E:, /dev/media
 * USB type without the medium bit) is listed in Computer and the tree as
 * "Removable Disk (E:)", a Removable Drive; opening it asks the reader once
 * (MEDIA_FLOPPY_LOAD), then "Please insert a disk into drive E:" with
 * Retry/Cancel; a card inserted before Retry is browsed. No frames. */
static int card_loads, card_in;
static int load_card(unsigned d)
{
    assert(d==4); card_loads++;
    if (!card_in) return -ENXIO;
    if (fake_lookup("/mnt/e")<0) { fake_create("/mnt/e",FM_DIR); fake_file("/mnt/e/DCIM.TXT",12,1); }
    media_state.removable_mask|=1u<<4; media_state.generation[4]=7; return 0;
}
static void card_reader_ui_tests(void)
{
    fake_image_tree(); memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media; app.media_load=load_card;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state)};
    media_state.type[4]=CIUKI_MEDIA_USB; media_state.generation[4]=6; card_loads=card_in=0;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    int row=list_find("E:");
    assert(row>=0 && !strcmp(app.rows[row].text[0],"Removable Disk (E:)") && !strcmp(app.rows[row].text[2],"Removable Drive"));
    assert(app.rows[row].icon16 && app.rows[row].icon16==du_icon_argb(du_icon_name("place:removable"),16));
    int tree_e=0; for (unsigned i=0;i<app.tree_count;i++) tree_e|=!strcmp(app.tree[i].path,"/mnt/e"); assert(tree_e);
    assert(!files_navigate(&app,"E:\\"));
    assert(card_loads==1 && !app.model.path[0] && strstr(ui.dialog.text,"Please insert a disk into drive E:"));
    assert(ui.dialog.buttons==2 && ui.dialog.cancel==1); /* Retry, Cancel */
    dialog_answer(0); assert(card_loads==2 && strstr(ui.dialog.text,"Please insert a disk into drive E:"));
    dialog_answer(1); assert(card_loads==2 && !du_dialog_id(&ui) && !app.model.path[0]);
    card_in=1; assert(!files_navigate(&app,"E:\\"));
    assert(card_loads==3 && !du_dialog_id(&ui) && !strcmp(app.model.path,"/mnt/e") && list_find("DCIM.TXT")>=0);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-usbstick Files: empty card reader E: listed as Removable Disk (E:), reader asked on open, Insert-disk prompt with Retry/Cancel, browse after a card");
}
static void floppy_ui_tests(void)
{
    fake_image_tree(); memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    app.media_read=read_media; app.media_load=load_floppy; app.media_space=read_space;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state)};
    media_state.type[0]=CIUKI_MEDIA_FLOPPY; floppy_loads=floppy_disk=0;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    int row=list_find("A:"); assert(row==0 && !strcmp(app.rows[row].text[2],"3.5-Inch Floppy Disk") && app.rows[row].icon16 && app.rows[row].icon32);
    int tree_a=0; for (unsigned i=0;i<app.tree_count;i++) tree_a|=!strcmp(app.tree[i].path,"/mnt/a"); assert(tree_a);
    /* No diskette: one read attempt, then the Windows 98 prompt. */
    assert(!files_navigate(&app,"A:\\"));
    assert(floppy_loads==1 && !app.model.path[0] && strstr(ui.dialog.text,"Please insert a disk into drive A:"));
    assert(ui.dialog.buttons==2 && ui.dialog.cancel==1); /* Retry, Cancel */
    dialog_answer(0); assert(floppy_loads==2 && strstr(ui.dialog.text,"Please insert a disk into drive A:"));
    dialog_answer(1); assert(floppy_loads==2 && !du_dialog_id(&ui) && !app.model.path[0]);
    /* Insert the diskette, open A: again: it is read and browsed. */
    floppy_disk=1; assert(!files_navigate(&app,"A:\\"));
    assert(floppy_loads==3 && !du_dialog_id(&ui) && !strcmp(app.model.path,"/mnt/a") && list_find("GAME.TXT")>=0);
    /* The selected drive's free space and capacity in the status bar, as in
     * Windows 98 My Computer; "calculating..." during a background count. */
    assert(!files_navigate(&app,FM_COMPUTER)); row=list_find("A:"); assert(row>=0);
    space_reply=(struct ciuki_media_space){.version=CIUKI_MEDIA_VERSION,.size=sizeof(space_reply),.drive=0,.flags=CIUKI_MEDIA_SPACE_COUNTING,
        .cluster_bytes=512,.total_clusters=2847,.free_clusters=2847};
    struct du_event refresh={.type=DU_EV_ACTIVATE,.id=25};
    files_event(&ui,&refresh,&app); files_test_wait(&app); row=list_find("A:");
    fm_select(&app.model,(unsigned)row,0); files_update(&app);
    assert((space_drives&1u) && strstr(du_get(&ui,108)->text,"Free Space: calculating..., Capacity: "));
    space_reply.flags=0; space_reply.free_clusters=2000; files_event(&ui,&refresh,&app); files_test_wait(&app);
    assert(strstr(du_get(&ui,108)->text,"Free Space: ") && !strstr(du_get(&ui,108)->text,"calculating"));
    fprintf(stderr,"fx-17b status: %s\n",du_get(&ui,108)->text);
    /* Remove the diskette while browsing it: back to Computer, A: stays. */
    assert(!files_navigate(&app,"/mnt/a"));
    fake_nodes[fake_lookup("/mnt/a/GAME.TXT")].live=0; fake_nodes[fake_lookup("/mnt/a")].live=0;
    media_state.removable_mask&=~1u; media_state.generation[0]=0;
    struct du_event poll={.type=DU_EV_TICK,.id=2}; files_event(&ui,&poll,&app); files_test_wait(&app);
    assert(!app.model.path[0] && list_find("A:")==0);
    files_destroy(&app); fake_assert_clean();
    puts("PASS Files floppy A:: listed without a diskette, read on open, Insert-disk prompt with Retry/Cancel, browse after insertion, status-bar free space and calculating, removal returns to Computer");
}
static void external_removal_tests(void)
{
    /* Same generation after safe removal: a tray action and a separate Files
     * controller must both expire a browser inside a nested directory. */
    for (int other_files=0;other_files<2;other_files++) {
        fake_image_tree();fake_create("/mnt/e",FM_DIR);fake_create("/mnt/e/sub",FM_DIR);fake_file("/mnt/e/sub/stale.txt",3,0);
        memset(&app,0,sizeof(app));du_init(&ui,pixels,WIDTH,HEIGHT);
        app.media_read=read_media;
        media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=1u<<4};
        media_state.generation[4]=77;media_state.type[4]=CIUKI_MEDIA_USB;
        assert(!files_setup(&app,&ui,&fake_vfs,"/mnt/e/sub"));
        assert(list_find("stale.txt")>=0);
        if (other_files) {
            struct files_app *other=calloc(1,sizeof(*other));struct du_ui *other_ui=calloc(1,sizeof(*other_ui));assert(other && other_ui);
            du_init(other_ui,pixels,WIDTH,HEIGHT);other->media_read=read_media;other->media_remove=remove_media;
            assert(!files_setup(other,other_ui,&fake_vfs,"/mnt/e"));
            int action=0;
            for (unsigned i=0;i<other->menus[0].count;i++)
                if (strstr(other->file_items[i].label ? other->file_items[i].label : "","Safely")) action=other->file_items[i].id;
            assert(action);
            struct du_event remove={.type=DU_EV_ACTIVATE,.id=action};files_event(other_ui,&remove,other);
            assert(!other->model.path[0]);files_destroy(other);free(other_ui);free(other);
        } else {
            /* Tray/kernel observation: absent mask with retained success gen. */
            assert(!remove_media(4,77));
        }
        assert(media_state.generation[4]==77 && !(media_state.removable_mask & (1u<<4)));
        /* The old directory can even still be in a caller's namespace cache. */
        struct du_event poll={.type=DU_EV_TICK,.id=2};files_event(&ui,&poll,&app);
        assert(!app.model.path[0] && list_find("stale.txt")<0 && list_find("E:")<0);
        files_event(&ui,&poll,&app);assert(!app.model.path[0] && list_find("stale.txt")<0);
        files_destroy(&app);fake_assert_clean();
    }
    puts("PASS Files external removal: tray and second Files instance, retained generation, nested stale listing cleared to Computer");
}
static unsigned label_calls[26], key_calls[26];
static struct files_label_key label_keys[26];
static int label_error;
static int label_source(unsigned d,struct files_label_key *key)
{ key_calls[d]++;*key=label_keys[d];return label_error; }
static int label_read(unsigned d,char out[33])
{ label_calls[d]++;snprintf(out,33,"Drive %u label %lld",d,(long long)label_keys[d].modified);return 0; }
static void label_cache_tests(void)
{
    fake_image_tree();fake_create("/mnt/e",FM_DIR);fake_create("/mnt/f",FM_DIR);
    memset(&app,0,sizeof(app));du_init(&ui,pixels,WIDTH,HEIGHT);
    memset(label_calls,0,sizeof(label_calls));memset(key_calls,0,sizeof(key_calls));memset(label_keys,0,sizeof(label_keys));
    app.media_read=read_media;app.media_remove=remove_media;app.media_label=label_read;app.media_label_key=label_source;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=(1u<<4)|(1u<<5)};
    media_state.generation[4]=77;media_state.generation[5]=78;media_state.type[4]=media_state.type[5]=CIUKI_MEDIA_USB;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(label_calls[4]==1 && label_calls[5]==1);
    int row=list_find("E:");assert(row>=0 && strstr(app.rows[row].text[0],"Drive 4 label 0"));
    fm_select(&app.model,(unsigned)row,0);
    for (unsigned i=0;i<8;i++) { files_update(&app);files_layout(&app); }
    assert(label_calls[4]==1 && label_calls[5]==1 && key_calls[4]==1 && key_calls[5]==1);
    assert(strstr(app.removal_label,"Drive 4 label 0"));
    assert(!files_navigate(&app,"/mnt/e"));
    for (unsigned i=0;i<8;i++) files_update(&app);
    assert(label_calls[4]==1 && key_calls[4]==1);
    struct du_event poll={.type=DU_EV_TICK,.id=2};
    ui.dirty=0;
    for (unsigned i=0;i<4;i++) files_event(&ui,&poll,&app);
    assert(!ui.dirty); /* Unchanged worker observations do not repaint. */
    assert(label_calls[4]==1 && label_calls[5]==1); /* metadata only */
    label_keys[4].modified=1;files_event(&ui,&poll,&app);
    assert(label_calls[4]==2 && label_calls[5]==1 && strstr(app.removal_label,"Drive 4 label 1"));
    strcpy(label_keys[5].volume,"New volume label");files_event(&ui,&poll,&app);
    assert(label_calls[4]==2 && label_calls[5]==2);
    label_error=-EIO;label_keys[4].modified=2;files_event(&ui,&poll,&app);
    assert(label_calls[4]==2 && strstr(app.removal_label,"Drive 4 label 1"));
    label_error=0;files_event(&ui,&poll,&app);assert(label_calls[4]==3);
    media_state.generation[4]++;files_event(&ui,&poll,&app);
    assert(label_calls[4]==4 && label_calls[5]==2 && !app.model.path[0]);
    media_state.removable_mask &= ~(1u<<4);files_event(&ui,&poll,&app);
    assert(!app.drive_labels[4].valid && label_calls[4]==4);
    media_state.removable_mask |= 1u<<4;files_event(&ui,&poll,&app);
    assert(label_calls[4]==5 && label_calls[5]==2);
    key(DU_KEY_F5);assert(label_calls[4]==6 && label_calls[5]==3);
    files_destroy(&app);fake_assert_clean();
    puts("PASS Files labels: cached UI/selection/layout, unchanged polls, per-drive generation, volume/AUTORUN metadata changes, retry, absence/reinsert and F5");
}
/* fx-syswait: a mounted optical disc cannot change without a new media
 * generation. The 1 s media poll asks nothing of it (no AUTORUN.INF key,
 * no free space, no re-listing of a folder on the disc) until the
 * generation changes; a USB stick keeps its per-tick key check. T23 run
 * d040c98b: three Files windows each stat'ed D:\AUTORUN.INF every second
 * (50-750 ms drive holds) while a fourth window waited 15.6 s. */
static unsigned space_calls[26];
static int space_read(unsigned d,struct ciuki_media_space *sp)
{ space_calls[d]++; memset(sp,0,sizeof(*sp)); sp->total_clusters=1000; sp->free_clusters=0; sp->cluster_bytes=2048; return 0; }
static void optical_poll_tests(void)
{
    fake_image_tree(); fake_create("/mnt/d",FM_DIR); fake_file("/mnt/d/SETUP.EXE",64,1); fake_create("/mnt/e",FM_DIR);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    memset(label_calls,0,sizeof(label_calls)); memset(key_calls,0,sizeof(key_calls)); memset(label_keys,0,sizeof(label_keys));
    memset(space_calls,0,sizeof(space_calls)); label_error=0;
    app.media_read=read_media; app.media_label=label_read; app.media_label_key=label_source; app.media_space=space_read;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=(1u<<3)|(1u<<4)};
    media_state.generation[3]=88; media_state.generation[4]=77; media_state.type[3]=CIUKI_MEDIA_OPTICAL; media_state.type[4]=CIUKI_MEDIA_USB;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    /* fx-explorerperf: the first listing asks no free space; the media scan that follows its rows at once (the first
     * 1 s poll, moved before the second) reads it and checks the stick's key, as every poll does. */
    assert(label_calls[3]==1 && key_calls[3]==1 && label_calls[4]==1 && key_calls[4]==2 && space_calls[3]==1);
    struct du_event poll={.type=DU_EV_TICK,.id=2};
    for (unsigned i=0;i<4;i++) files_event(&ui,&poll,&app);
    assert(key_calls[3]==1 && label_calls[3]==1 && space_calls[3]==1);   /* the disc: nothing re-read */
    assert(key_calls[4]==6 && label_calls[4]==1);                        /* the stick: key checked each tick */
    /* A folder on the disc: its listing is not re-read by the poll. */
    assert(!files_navigate(&app,"/mnt/d")); files_test_wait(&app);
    assert(list_find("SETUP.EXE")>=0);
    int before=fake_operations;
    for (unsigned i=0;i<4;i++) files_event(&ui,&poll,&app);
    unsigned stick_keys=key_calls[4];
    assert(key_calls[3]==1 && space_calls[3]==1);
    int disc_ops=fake_operations-before;
    /* The same poll on the stick's folder lists it: the disc's polls did less. */
    assert(!files_navigate(&app,"/mnt/e")); files_test_wait(&app);
    before=fake_operations;
    for (unsigned i=0;i<4;i++) files_event(&ui,&poll,&app);
    assert(fake_operations-before>disc_ops && key_calls[4]>stick_keys);
    /* A new disc (new generation): one key/label/space pass, then quiet again. */
    assert(!files_navigate(&app,FM_COMPUTER)); files_test_wait(&app);
    media_state.generation[3]++; files_event(&ui,&poll,&app);
    assert(key_calls[3]==2 && label_calls[3]==2 && space_calls[3]==2);
    for (unsigned i=0;i<3;i++) files_event(&ui,&poll,&app);
    assert(key_calls[3]==2 && label_calls[3]==2 && space_calls[3]==2);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-syswait Files media poll: an unchanged disc is not re-read (AUTORUN key, space, folder listing), a new generation is read once, a USB stick keeps its key check");
}
/* fx-claude-fluid: fixed drives (C: and every mounted fixed partition) are
 * named "LABEL (X:)" like Windows 98 My Computer, from the kernel's mount
 * record (volume_label: MEDIA_GET_LABEL, no content read); the first open of
 * a window takes every label that way and never reads removable content
 * (trial img24: 2.67 s CD-ROM hold before the first listing); the first media
 * tick performs the AUTORUN.INF pass for removable drives only. Old code:
 * a fixed drive was a bare letter and the first open read the media. */
static unsigned volume_calls[26];
static char volume_texts[26][33];
static int volume_errors[26];
static int hold_volume_read, volume_read_entered;
static int volume_read(unsigned d,char out[33])
{
    if (__atomic_load_n(&hold_volume_read,__ATOMIC_ACQUIRE)) {
        __atomic_store_n(&volume_read_entered,1,__ATOMIC_RELEASE);
        while (__atomic_load_n(&hold_volume_read,__ATOMIC_ACQUIRE)) {
            struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
        }
    }
    volume_calls[d]++; if (volume_errors[d]) return volume_errors[d]; snprintf(out,33,"%s",volume_texts[d]); return 0;
}
/* Bypass event()/key(): those helpers wait for the worker after each input. */
static void fixed_label_f5_async(void)
{
    for (int down=1;down>=0;down--) {
        clock_ns+=20000000ull;
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=DU_KEY_F5,.value=down,.monotonic_ns=clock_ns};
        du_input(&ui,&e);
    }
}
static void fixed_label_tests(void)
{
    fake_image_tree(); fake_create("/mnt/d",FM_DIR); fake_create("/mnt/e",FM_DIR);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    memset(volume_calls,0,sizeof(volume_calls)); memset(volume_texts,0,sizeof(volume_texts)); memset(volume_errors,0,sizeof(volume_errors));
    memset(label_calls,0,sizeof(label_calls)); memset(key_calls,0,sizeof(key_calls)); memset(label_keys,0,sizeof(label_keys)); label_error=0;
    strcpy(volume_texts[2],"CIUKIOS"); strcpy(volume_texts[3],"GAMES"); strcpy(volume_texts[4],"STICK");
    app.media_read=read_media; app.media_label=label_read; app.media_label_key=label_source; app.volume_label=volume_read;
    /* D: a fixed FAT32 partition attached after boot (type NONE, mount generation 5); E: a USB stick. */
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=1u<<4};
    media_state.generation[3]=5; media_state.generation[4]=77; media_state.type[4]=CIUKI_MEDIA_USB;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    /* First open: every label from the mount records, no removable content read. */
    assert(volume_calls[2]==1 && volume_calls[3]==1 && volume_calls[4]==1 && !label_calls[4] && !key_calls[4]);
    int row=list_find("C:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"CIUKIOS (C:)"));
    row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"GAMES (D:)") && !strcmp(app.rows[row].text[2],"Disk Drive"));
    row=list_find("E:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"STICK (E:)"));
    assert(app.drive_labels[4].provisional && !app.drive_labels[3].provisional && !app.drive_labels[2].provisional);
    /* The first media tick: the AUTORUN.INF pass for E: only; fixed labels stay, no new mount-record calls. */
    struct du_event poll={.type=DU_EV_TICK,.id=2};
    files_event(&ui,&poll,&app);
    assert(label_calls[4]==1 && key_calls[4]==1 && !app.drive_labels[4].provisional);
    row=list_find("E:"); assert(row>=0 && strstr(app.rows[row].text[0],"Drive 4 label 0"));
    assert(volume_calls[2]==1 && volume_calls[3]==1 && volume_calls[4]==1);
    for (unsigned i=0;i<3;i++) files_event(&ui,&poll,&app);
    assert(volume_calls[2]==1 && volume_calls[3]==1 && label_calls[4]==1); /* unchanged ticks cost nothing */
    /* Properties set D:'s label: the next tick re-reads the fixed drives. */
    strcpy(volume_texts[3],"DATA"); app.drive_labels[3].valid=0; app.drive_labels[3].provisional=1;
    files_event(&ui,&poll,&app);
    assert(volume_calls[3]==2 && !app.drive_labels[3].provisional);
    row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"DATA (D:)"));
    /* A partition attached later (new mount generation) appears with its label; a bare volume stays a letter. */
    fake_create("/mnt/f",FM_DIR); strcpy(volume_texts[5],"NEW"); media_state.generation[5]=9;
    fake_create("/mnt/g",FM_DIR); media_state.generation[6]=10;
    files_event(&ui,&poll,&app);
    row=list_find("F:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"NEW (F:)"));
    row=list_find("G:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"G:"));
    /* Detach clears the cache; a failing read shows the bare letter. */
    fake_nodes[fake_lookup("/mnt/f")].live=0; media_state.generation[5]=0;
    volume_errors[3]=-EIO;
    files_event(&ui,&poll,&app);
    assert(list_find("F:")<0 && !app.drive_labels[5].valid);
    row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"D:"));
    volume_errors[3]=0;
    /* F5 re-reads every fixed label. */
    strcpy(volume_texts[2],"SYSTEM"); unsigned before=volume_calls[2];
    key(DU_KEY_F5);
    assert(volume_calls[2]==before+1);
    row=list_find("C:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"SYSTEM (C:)"));
    row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"DATA (D:)"));
    /* A second F5 cancels a running refresh and substitutes navigation.
     * Its pending label invalidation must survive that navigation and a
     * failed read on the next unchanged-media tick, then recover unaided. */
    strcpy(volume_texts[2],"REFRESHED"); strcpy(volume_texts[3],"RETRIED");
    __atomic_store_n(&volume_read_entered,0,__ATOMIC_RELEASE);
    __atomic_store_n(&hold_volume_read,1,__ATOMIC_RELEASE);
    fixed_label_f5_async(); assert(app.loading);
    for (unsigned i=0;i<5000 && !__atomic_load_n(&volume_read_entered,__ATOMIC_ACQUIRE);i++) {
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
    }
    assert(__atomic_load_n(&volume_read_entered,__ATOMIC_ACQUIRE));
    fixed_label_f5_async();
    __atomic_store_n(&hold_volume_read,0,__ATOMIC_RELEASE);
    files_test_wait(&app);
    assert(!app.drive_labels[2].valid && app.drive_labels[2].provisional);
    assert(!app.drive_labels[3].valid && app.drive_labels[3].provisional);
    volume_errors[2]=volume_errors[3]=-EIO;
    files_event(&ui,&poll,&app);
    assert(!app.drive_labels[2].valid && app.drive_labels[2].provisional);
    assert(!app.drive_labels[3].valid && app.drive_labels[3].provisional);
    volume_errors[2]=volume_errors[3]=0;
    before=volume_calls[2]; unsigned d_before=volume_calls[3];
    files_event(&ui,&poll,&app);
    assert(volume_calls[2]==before+1 && volume_calls[3]==d_before+1);
    assert(app.drive_labels[2].valid && !app.drive_labels[2].provisional);
    assert(app.drive_labels[3].valid && !app.drive_labels[3].provisional);
    row=list_find("C:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"REFRESHED (C:)"));
    row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"RETRIED (D:)"));
    files_event(&ui,&poll,&app);
    assert(volume_calls[2]==before+1 && volume_calls[3]==d_before+1);
    puts("PASS Files asynchronous double-F5: fixed-label refresh survives cancellation and failed reads, recovers on unchanged media, then stops retrying");
    files_destroy(&app); fake_assert_clean();
    puts("PASS Files fixed-drive labels: C: and fixed partitions named LABEL (X:), first open without removable content reads, provisional until the media tick, set-label/attach/detach/failure/F5");
}
/* fx-autorun: My Computer's AutoPlay verb (Microsoft "Enabling and Disabling
 * AutoRun", "Autorun.inf Entries" shell): a drive whose AUTORUN.INF names a
 * program gets a bold AutoPlay item first, double-click/Enter runs it, Open
 * still browses; a drive without one keeps Open as its default. */
static unsigned autoplay_infos, autoplay_records;
static struct desk_launch_record autoplay_last;
static int autoplay_info(unsigned d,char out[33],int *autoplay,struct desk_launch_record *r)
{
    autoplay_infos++; snprintf(out,33,"%s",d==3 ? "Half-Life" : "Stick"); *autoplay=d==3;
    if (d==3) { memset(r,0,sizeof(*r)); strcpy(r->label,"Half-Life"); strcpy(r->target,"/mnt/d/AUTORUN.EXE"); strcpy(r->directory,"/mnt/d"); r->show=1; }
    return 0;
}
static int autoplay_record_open(struct files_app *a,const struct desk_launch_record *r)
{ (void)a; autoplay_records++; autoplay_last=*r; return 0; }
static int popup_item(const char *label,unsigned *flags)
{
    for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && !strcmp(app.popup[i].label,label)) { if (flags) *flags=app.popup[i].flags; return app.popup[i].id; }
    return 0;
}
static void autoplay_verb_tests(void)
{
    fake_image_tree(); fake_create("/mnt/d",FM_DIR); fake_file("/mnt/d/AUTORUN.EXE",64,1); fake_create("/mnt/e",FM_DIR);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    memset(label_keys,0,sizeof(label_keys)); label_error=0; autoplay_infos=autoplay_records=0;
    app.media_read=read_media; app.media_label_key=label_source; app.media_autoplay=autoplay_info; app.shell_record=autoplay_record_open;
    media_state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media_state),.removable_mask=(1u<<3)|(1u<<4)};
    media_state.generation[3]=90; media_state.generation[4]=91; media_state.type[3]=CIUKI_MEDIA_OPTICAL; media_state.type[4]=CIUKI_MEDIA_USB;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(autoplay_infos==2 && app.drive_labels[3].autoplay && !app.drive_labels[4].autoplay);
    int row=list_find("D:"); assert(row>=0 && !strcmp(app.rows[row].text[0],"Half-Life (D:)"));
    fm_select(&app.model,(unsigned)row,0); files_update(&app);
    struct du_event context={.type=DU_EV_CONTEXT,.id=107,.index=row,.x=300,.y=200}; files_event(&ui,&context,&app);
    unsigned flags=0; int autoplay=popup_item("&AutoPlay",&flags);
    assert(autoplay && app.popup[0].id==autoplay && (flags & DU_ITEM_DEFAULT));
    int open=popup_item("&Open",&flags); assert(open && !(flags & DU_ITEM_DEFAULT));
    du_popup(&ui,NULL,0,0,0,0);
    activate(autoplay);
    assert(autoplay_records==1 && !strcmp(autoplay_last.target,"/mnt/d/AUTORUN.EXE") && !strcmp(autoplay_last.directory,"/mnt/d") && !app.model.path[0]);
    struct du_event twice={.type=DU_EV_OPEN,.id=107,.index=row}; files_event(&ui,&twice,&app); files_test_wait(&app);
    assert(autoplay_records==2 && !app.model.path[0]);           /* double-click: the default verb */
    activate(open); files_test_wait(&app);
    assert(autoplay_records==2 && !strcmp(app.model.path,"/mnt/d")); /* Open browses the disc */
    assert(!files_navigate(&app,FM_COMPUTER)); files_test_wait(&app);
    row=list_find("E:"); assert(row>=0); fm_select(&app.model,(unsigned)row,0); files_update(&app);
    context.index=row; files_event(&ui,&context,&app);
    assert(!popup_item("&AutoPlay",NULL) && popup_item("&Open",&flags) && (flags & DU_ITEM_DEFAULT));
    du_popup(&ui,NULL,0,0,0,0);
    twice.index=row; files_event(&ui,&twice,&app); files_test_wait(&app);
    assert(autoplay_records==2 && !strcmp(app.model.path,"/mnt/e"));
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-autorun Files: AutoPlay verb first and default on an autorun drive, double-click runs it, Open browses, other drives unchanged");
}
static void blocker_dialog_tests(void)
{
    for (unsigned theme=0;theme<(unsigned)desk_theme_count();theme++) for (int small=0;small<2;small++) for (int long_names=0;long_names<2;long_names++) {
        desk_theme_use(desk_theme_at(theme)->name);
        int width=small ? 620 : WIDTH, height=small ? 380 : HEIGHT;
        du_init(&ui,pixels,width,height);
        struct ciuki_media_blockers b={.count=long_names ? 64 : 30};
        for (unsigned i=0;i<b.count;i++) {
            b.programs[i].pid=i+1;
            snprintf(b.programs[i].name,sizeof(b.programs[i].name),long_names ? "WWWWWWWWWWWWWWWWWWWWWWWWWWW%02u" : "p%u",i);
        }
        char text[1024];struct du_rect budget=desk_media_dialog_body(width,height);
        desk_media_blocker_text(text,sizeof(text),&b,budget);
        assert(desk_media_text_fits(text,budget));
        const char *tail=strstr(text,"\n... and ");assert(tail);
        unsigned shown=0,remaining=0;
        for (const char *s=text;*s;s++) if (*s=='(') shown++;
        assert(sscanf(tail,"\n... and %u more programs.",&remaining)==1 && shown+remaining==b.count && shown);
        du_message(&ui,204,"Drive is in use",text,DU_DLG_ICON_WARNING,NULL,0,0,0);
        struct du_dialog *dialog=&ui.dialog;
        struct du_rect actual={0,0,dialog->box.w-78,dialog->items[0].box.y-18-(dialog->box.y+DESK_FRAME_TITLE+16)};
        assert(desk_media_text_fits(dialog->text,actual));
        assert(!strcmp(dialog->text,text));du_render(&ui);du_dialog_close(&ui);
    }
    desk_theme_use("platinum");
    puts("PASS Files blocker dialog rows: many short/long wrapped names, complete visible remainder, three themes, 620x380 and 760x520");
}
static void computer_ui_tests(void)
{
    fake_image_tree(); memset(&app, 0, sizeof(app));
    du_init(&ui, pixels, WIDTH, HEIGHT); app.portrait = portrait; app.spawn = control_spawn;
    assert(!files_setup(&app, &ui, &fake_vfs, NULL));
    assert(!app.model.path[0] && app.model.count == 5 && app.place_count == 7);
    assert(!strcmp(du_get(&ui, 100)->text, "Computer"));
    fm_select(&app.model, 0, 0); files_update(&app);
    assert(app.rows[0].icon16 && app.rows[0].icon32 && !strcmp(app.rows[0].text[2], "Disk Drive"));
    /* fx-explorer: Up from Computer shows the Desktop, Explorer's root. */
    assert(!du_get(&ui, 3)->disabled && du_get(&ui, 4)->disabled && du_get(&ui, 7)->disabled && !du_get(&ui, 8)->disabled);
    int operations = fake_operations;
    const int forbidden[] = {4, 5, 6, 7, 11, 12, 13, 14, 32};
    for (unsigned i = 0; i < sizeof(forbidden) / sizeof(forbidden[0]); i++) activate(forbidden[i]);
    assert(fake_operations == operations && !app.job_active && !ui.dialog.kind && app.rename_index < 0);
    rclick(du_get(&ui, 107)->box.x + 30, list_row_y(du_get(&ui, 107), 0));
    for (unsigned i = 0; i < app.popup_count; i++)
        if (app.popup[i].id == 7 || app.popup[i].id == 14) assert(app.popup[i].flags & DU_ITEM_DISABLED);
    key(DU_KEY_ESC); key(DU_KEY_ENTER);
    assert(!strcmp(app.model.path, "/") && !strcmp(du_get(&ui, 100)->text, "C:\\"));
    key(DU_KEY_BACKSPACE); assert(!app.model.path[0]);
    address("C:\\Programs\\"); assert(!strcmp(app.model.path, "/Programs"));
    assert(!strcmp(du_get(&ui, 100)->text, "C:\\Programs") && strstr(du_get(&ui, 108)->text, "C:\\Programs"));
    address("/Documents/"); assert(!strcmp(app.model.path, "/Documents"));
    struct du_widget *places = du_get(&ui, 103);
    for (unsigned i = 0; i < app.place_count; i++) {
        struct du_rect r = du_list_label(places, i);
        click(r.x + r.w / 2, r.y + r.h / 2);
        /* fx-explorer: Control Panel is a folder of applets in Files. */
        assert(fm_same_path(app.model.path, app.places[i].path) && !du_dialog_id(&ui));
        assert(app.place_items[i].icon16);
    }
    assert(!control_spawned); assert(!files_navigate(&app, "/")); activate(302); assert(!control_spawned && !strcmp(app.model.path, FM_CONTROL));
    fake_create("/mnt/d", FM_DIR); fake_create("/mnt/d/Games", FM_DIR); fake_create("/mnt/d/Games/tmp", FM_DIR);
    assert(!files_navigate(&app, "Computer") && app.model.count == 6);
    fm_select_none(&app.model); files_update(&app); dump("computer");
    fm_select(&app.model, 1, 0); files_update(&app); du_focus(&ui, 107); key(DU_KEY_ENTER);
    assert(!strcmp(app.model.path, "/mnt/d") && !strcmp(du_get(&ui, 100)->text, "D:\\"));
    address("D:\\Games"); assert(!strcmp(app.model.path, "/mnt/d/Games") && list_find("tmp") >= 0);
    activate(12); assert(app.rename_index >= 0); type("Created"); key(DU_KEY_ENTER);
    assert(fake_lookup("/mnt/d/Games/Created") >= 0);
    chord(DU_KEY_LALT, DU_KEY_ENTER); tick();
    /* fx-props shows the location in the General page's read-only field. */
    int location = 0; for (unsigned i = 0; i < ui.dialog.count; i++) location |= strstr(ui.dialog.items[i].text, "D:\\Games") != NULL;
    assert(du_dialog_id(&ui) == 203 && location); key(DU_KEY_ENTER);
    key(DU_KEY_DELETE); key(DU_KEY_ENTER); tick(); assert(fake_lookup("/mnt/d/Games/Created") < 0);
    address("C:\\"); assert(app.model.count == 4);
    for (unsigned i = 0; i < app.model.count; i++) assert(!fm_hidden("/", app.model.entries[i].name));
    assert(!strcmp(app.tree[0].name, "Desktop") && !strcmp(app.tree[1].name, "Computer") && !strcmp(app.tree[2].name,"C:") && app.tree[2].depth==2);
    for (unsigned i = 0; i < app.tree_count; i++) if (app.tree[i].depth == 3) assert(!fm_hidden("/", app.tree[i].name));
    fake_create("/.config", FM_DIR); activate(25); assert(list_find(".config") >= 0);
    int dot=0; for (unsigned i = 0; i < app.tree_count; i++) dot |= !strcmp(app.tree[i].name, ".config");
    assert(dot); fake_nodes[fake_lookup("/.config")].live=0; activate(25);
    dump("c-drive");
    fake_nodes[fake_lookup("/Games")].live = 0; activate(25);
    assert(app.place_count == 6);
    files_destroy(&app); fake_assert_clean();
    puts("PASS Files Computer UI: drive open/Up, protected commands/menus, typed POSIX/drive addresses, Places, D: create/rename/properties/delete, hidden tree, optional Games");
}

/* Client-coordinate targets shared with the QEMU script (window at 4,36:
 * client origin 7,60). The Python test converts them to screen moves. */
static void script_coordinates(void)
{
    struct du_rect view = du_menu_title(&ui, 2), file = du_menu_title(&ui, 0);
    struct du_rect vbox = du_menu_box(&ui, app.view_items, 10, view.x, view.y + view.h);
    struct du_rect fbox = du_menu_box(&ui, app.file_items, app.menus[0].count, file.x, file.y + file.h);
    struct du_widget *places = du_get(&ui, 103);
    struct du_rect system = du_list_label(places, 3);
    printf("SCRIPT view_title=%d,%d list_item=%d,%d places_system=%d,%d file_title=%d,%d new_folder=%d,%d\n",
           view.x + view.w / 2, view.y + view.h / 2, vbox.x + 40, vbox.y + 3 + 5 * DU_MENU_ITEM_H + DU_MENU_SEP_H + DU_MENU_ITEM_H / 2,   /* List: after Toolbars, Status Bar, Explorer Bar (fx-bc-fm1), Large and Small Icons */
           system.x + system.w / 2, system.y + system.h / 2, file.x + file.w / 2, file.y + file.h / 2,
           fbox.x + 40, fbox.y + 3 + 2 * DU_MENU_ITEM_H + DU_MENU_SEP_H + DU_MENU_ITEM_H / 2);
}

/* ---- fx-19: drag sources, drop targets, rubber band and keyboard selection ---- */
static int drag_begins, drag_button, statuses; static unsigned drag_items, status_effect, status_allowed; static uint32_t status_serial;
static int on_begin(struct files_app *a, int button, unsigned count) { (void)a; drag_begins++; drag_button=button; drag_items=count; return 0; }
static void on_status(struct files_app *a, uint32_t serial, unsigned effect, unsigned allowed)
{ (void)a; statuses++; status_serial=serial; status_effect=effect; status_allowed=allowed; }
static struct du_widget *LIST(void) { return du_get(&ui,107); }
static struct du_widget *TREE(void) { return du_get(&ui,105); }
static void label_point(const char *name, int *x, int *y)
{
    int index=list_find(name); assert(index>=0);
    struct du_rect r=du_list_label(LIST(),(unsigned)index); *x=r.x+6; *y=r.y+r.h/2;
}
static unsigned selected_names(const char *a, const char *b, const char *c)
{
    unsigned n=fm_selected(&app.model,NULL);
    const char *want[3]={a,b,c};
    for (unsigned k=0;k<3;k++) if (want[k]) { int i=list_find(want[k]); assert(i>=0 && app.model.entries[i].selected); }
    return n;
}
static void drag_data(unsigned count, const char *first)
{
    char **paths; char *types; unsigned n;
    assert(!fm_drag_load(&fake_vfs,&paths,&types,&n) && n==count && !strcmp(paths[0],first));
    fm_drag_free(paths,types,n);
}
/* A drag over (x, y) answered with keys; returns the effect reported. */
static unsigned over(uint32_t serial, int x, int y, unsigned keys)
{
    int before=statuses; files_drag_over(&app,serial,0,x,y,keys);
    if (clock_ns<ui.now) clock_ns=ui.now;
    assert(statuses==before+1 && status_serial==serial); return status_effect;
}
static void save_drag(const char *path, char type)
{ char *paths[]={(char *)path}; assert(!fm_drag_save(&fake_vfs,paths,&type,1)); }
static void band(int x0, int y0, int x1, int y1, int mod)
{
    if (mod) event(CIUKI_INPUT_KEY,mod,1,0);
    motion(x0,y0); press(1); motion((x0+x1)/2,(y0+y1)/2); motion(x1,y1);
    if (mod) event(CIUKI_INPUT_KEY,mod,0,0);
}
static int folder_opened, folder_open_error;
static char folder_open_path[FM_PATH];
static int open_folder_window(struct files_app *a,const char *path)
{ (void)a; folder_opened++; strcpy(folder_open_path,path); return folder_open_error; }
static void file_drag_tests(void)
{
    fake_image_tree();
    fake_file("/Documents/Desktop/Source.txt",100,1); fake_file("/Documents/Desktop/Move.txt",200,2);
    fake_file("/Documents/Desktop/Third.txt",30,3); fake_create("/Documents/Target",FM_DIR);
    fake_create("/Documents/Target/Inner",FM_DIR); fake_create("/mnt",FM_DIR); fake_create("/mnt/e",FM_DIR);
    fake_file("/mnt/e/Stick.txt",40,4);
    memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    assert(!files_setup(&app,&ui,&fake_vfs,"/Documents/Desktop"));
    app.drag_begin=on_begin; app.drag_status=on_status;
    assert(LIST()->file_drag && LIST()->marquee && TREE()->file_drag);
    /* The shared clipboard is never the drag data object. */
    int x,y,x2,y2; label_point("Source.txt",&x,&y);
    /* Below SM_CXDRAG (4 px) nothing starts; past it the drag begins once. */
    motion(x,y); press(1); motion(x+4,y-4); assert(!drag_begins); motion(x+5,y); assert(drag_begins==1 && drag_button==1 && drag_items==1);
    motion(x+40,y+40); release(1); assert(drag_begins==1);
    drag_data(1,"/Documents/Desktop/Source.txt");
    assert(fake_lookup("/system/settings/files.clip")<0);
    /* Ctrl-click builds a selection; a press on a selected item keeps it for the drag. */
    clock_ns+=600000000ull; label_point("Move.txt",&x2,&y2);
    event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); click(x2,y2); event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(selected_names("Source.txt","Move.txt",NULL)==2);
    motion(x,y); press(1); assert(selected_names("Source.txt","Move.txt",NULL)==2);
    motion(x+20,y+20); assert(drag_begins==2 && drag_items==2); release(1);
    drag_data(2,"/Documents/Desktop/Move.txt");
    /* The same press without a drag applies the click at release: only that item. */
    clock_ns+=600000000ull; motion(x,y); press(1); assert(fm_selected(&app.model,NULL)==2); release(1);
    assert(selected_names("Source.txt",NULL,NULL)==1);
    /* Ctrl on a selected item toggles it off at release (no drag). */
    clock_ns+=600000000ull; event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); click(x2,y2); click(x,y); event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(selected_names("Move.txt",NULL,NULL)==1);
    /* Right-drag starts with button 2; a right click without a drag shows the menu at release. */
    clock_ns+=600000000ull; motion(x2,y2); press(2); assert(!ui.popup); motion(x2+10,y2+10); assert(drag_begins==3 && drag_button==2); release(2); assert(!ui.popup);
    clock_ns+=600000000ull; motion(x2,y2); press(2); assert(!ui.popup); release(2); assert(ui.popup); key(DU_KEY_ESC);
    puts("PASS fx-19 Files drag source: SM_CXDRAG threshold, multi-selection kept on press, deferred click/Ctrl toggle, right-drag and release-time context menu, data object separate from the clipboard");

    /* Drop target: same drive moves, Ctrl copies, Shift moves, Ctrl+Shift/Alt creates shortcuts. */
    assert(!files_navigate(&app,"/Documents"));
    save_drag("/Documents/Desktop/Source.txt",'F');
    int tx,ty; label_point("Target",&tx,&ty);
    assert(over(7,tx,ty,0)==FM_EFFECT_MOVE && status_allowed==FM_EFFECTS);
    assert(LIST()->drop_hot==list_find("Target")+1);
    dump("drop-target");
    assert(over(7,tx,ty,FM_KEY_CTRL)==FM_EFFECT_COPY && over(7,tx,ty,FM_KEY_SHIFT)==FM_EFFECT_MOVE);
    assert(over(7,tx,ty,FM_KEY_CTRL|FM_KEY_SHIFT)==FM_EFFECT_LINK && over(7,tx,ty,FM_KEY_ALT)==FM_EFFECT_LINK && LIST()->drop_hot);
    struct du_rect body=du_list_body(LIST());
    assert(over(7,body.x+body.w-30,body.y+body.h-30,0)==FM_EFFECT_MOVE && !LIST()->drop_hot);   /* background: this folder */
    files_drag_over(&app,7,1,0,0,0); assert(status_effect==FM_EFFECT_NONE && !LIST()->drop_hot);
    files_drag_drop(&app,7,tx,ty,FM_EFFECT_COPY); tick();
    assert(fake_lookup("/Documents/Target/Source.txt")>=0 && fake_lookup("/Documents/Desktop/Source.txt")>=0);
    int copied=fake_lookup("/Documents/Target/Source.txt"),source=fake_lookup("/Documents/Desktop/Source.txt");
    assert(fake_nodes[copied].meta.size==100 && !memcmp(fake_nodes[copied].data,fake_nodes[source].data,100));
    /* Another drive copies by default; Shift moves. */
    save_drag("/mnt/e/Stick.txt",'F');
    assert(over(8,tx,ty,0)==FM_EFFECT_COPY && over(8,tx,ty,FM_KEY_SHIFT)==FM_EFFECT_MOVE);
    files_drag_drop(&app,8,tx,ty,FM_EFFECT_MOVE); tick();
    assert(fake_lookup("/Documents/Target/Stick.txt")>=0 && fake_lookup("/mnt/e/Stick.txt")<0);
    /* A CD source permits copy and link; a folder never enters itself; its own folder is a no-op move. */
    app.media.removable_mask=1u<<4; app.media.type[4]=CIUKI_MEDIA_OPTICAL;
    save_drag("/mnt/e/Other.txt",'F');
    assert(over(9,tx,ty,0)==FM_EFFECT_COPY && status_allowed==(FM_EFFECT_COPY|FM_EFFECT_LINK) && over(9,tx,ty,FM_KEY_SHIFT)==FM_EFFECT_NONE);
    app.media.removable_mask=0; app.media.type[4]=0;
    save_drag("/Documents/Target",'D');
    assert(over(10,tx,ty,0)==FM_EFFECT_NONE && status_allowed==0);
    assert(over(10,body.x+body.w-30,body.y+body.h-30,0)==FM_EFFECT_NONE);   /* already in /Documents */
    assert(over(10,body.x+body.w-30,body.y+body.h-30,FM_KEY_CTRL)==FM_EFFECT_COPY);
    /* Drops onto the folder tree and Places use their folder. */
    save_drag("/Documents/Desktop/Move.txt",'F');
    int node=-1; for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,"/Documents/Target")) node=(int)i;
    assert(node>=0);
    struct du_rect nl=du_list_label(TREE(),(unsigned)node);
    assert(over(11,nl.x+4,nl.y+nl.h/2,0)==FM_EFFECT_MOVE && TREE()->drop_hot==node+1);
    files_drag_drop(&app,11,nl.x+4,nl.y+nl.h/2,FM_EFFECT_MOVE); tick();
    assert(fake_lookup("/Documents/Target/Move.txt")>=0 && fake_lookup("/Documents/Desktop/Move.txt")<0 && !TREE()->drop_hot);
    int moved=fake_lookup("/Documents/Target/Move.txt");
    assert(fake_nodes[moved].meta.size==200 && fake_nodes[moved].data[0]==2);
    /* G8: a link drop publishes a shortcut, keeps the source, and refreshes. */
    save_drag("/Documents/Desktop/Third.txt",'F');
    files_drag_drop(&app,12,tx,ty,FM_EFFECT_LINK); files_test_wait(&app);
    assert(fake_lookup("/Documents/Target/Third.txt")<0 && fake_lookup("/Documents/Target/Shortcut to Third.txt.lnk")>=0 && fake_lookup("/Documents/Desktop/Third.txt")>=0);
    struct desk_launch_record link;
    assert(!fm_link_read(&fake_vfs,"/Documents/Target/Shortcut to Third.txt.lnk",&link) &&
        !strcmp(link.target,"/Documents/Desktop/Third.txt") && !link.arguments[0]);
    /* Hovering a collapsed tree folder expands it after one second (Explorer). */
    node=-1; for (unsigned i=0;i<app.tree_count;i++) if (!strcmp(app.tree[i].path,"/Documents/Target")) node=(int)i;
    assert(node>=0 && app.tree[node].children && !app.tree[node].expanded);
    nl=du_list_label(TREE(),(unsigned)node);
    over(13,nl.x+4,nl.y+nl.h/2,0); ui.now+=600000000ull; over(13,nl.x+4,nl.y+nl.h/2,0); assert(!app.tree[node].expanded);
    ui.now+=500000000ull; over(13,nl.x+4,nl.y+nl.h/2,0); files_test_wait(&app);
    int expanded=0; for (unsigned i=0;i<app.tree_count;i++) expanded|=!strcmp(app.tree[i].path,"/Documents/Target/Inner"); assert(expanded);
    files_drag_over(&app,13,1,0,0,0);
    /* The source refreshes after a move performed elsewhere. */
    files_drag_end(&app,FM_EFFECT_MOVE); assert(app.drag_refresh_until>ui.now);
    puts("PASS fx-19 Files drop target: same/other drive default, Ctrl/Shift/Ctrl+Shift/Alt, CD copy-only, folder into itself, own folder no-op, list/tree/background targets and highlight, hover expansion, source refresh");

    /* Rubber band in every view: plain, Ctrl toggles, Shift adds. */
    for (int k=0;k<6;k++) { char name[32]; snprintf(name,sizeof(name),"/Documents/Band%d.txt",k); fake_file(name,10,(unsigned char)k); }
    assert(!files_navigate(&app,"/Documents"));
    enum du_view views[3]={DU_DETAILS,DU_LIST,DU_ICONS}; const char *frame[3]={"band-details","band-list","band-icons"};
    for (int v=0;v<3;v++) {
        LIST()->view=views[v]; LIST()->scroll=LIST()->hscroll=0; files_update(&app); du_render(&ui);
        int a=list_find("Band1.txt"), b=list_find("Band3.txt"); assert(a>=0 && b>=0);
        struct du_rect ra=du_list_label(LIST(),(unsigned)a), rb=du_list_label(LIST(),(unsigned)b);
        body=du_list_body(LIST());
        /* Start in empty space (right of the names in details/list, below the icons). */
        int sx=views[v]==DU_ICONS ? body.x+body.w-6 : body.x+body.w-8, sy=views[v]==DU_ICONS ? body.y+body.h-6 : ra.y+2;
        if (views[v]==DU_LIST) { sx=ra.x+ra.w+6; sy=ra.y+2; }
        clock_ns+=600000000ull;
        band(sx,sy,views[v]==DU_ICONS ? ra.x+2 : rb.x+4,views[v]==DU_ICONS ? ra.y+2 : rb.y+rb.h-2,0);
        assert(LIST()->band); unsigned n=fm_selected(&app.model,NULL);
        assert(n>=2 && app.model.entries[a].selected);
        if (views[v]!=DU_ICONS) assert(app.model.entries[b].selected);
        dump(frame[v]);
        release(1); assert(!LIST()->band && fm_selected(&app.model,NULL)==n);
        /* Ctrl band over the same items toggles them off; Shift band adds back. */
        clock_ns+=600000000ull;
        band(sx,sy,views[v]==DU_ICONS ? ra.x+2 : rb.x+4,views[v]==DU_ICONS ? ra.y+2 : rb.y+rb.h-2,DU_KEY_LCTRL); release(1);
        assert(fm_selected(&app.model,NULL)==0);
        int c=list_find("Band5.txt"); fm_select(&app.model,(unsigned)c,0); files_update(&app);
        clock_ns+=600000000ull;
        band(sx,sy,views[v]==DU_ICONS ? ra.x+2 : rb.x+4,views[v]==DU_ICONS ? ra.y+2 : rb.y+rb.h-2,DU_KEY_LSHIFT); release(1);
        assert(fm_selected(&app.model,NULL)==n+1 && app.model.entries[c].selected);
        /* A plain click in empty space clears the selection. */
        clock_ns+=600000000ull; click(sx,sy); assert(fm_selected(&app.model,NULL)==0);
    }
    /* FM-1: Small Icons (C_SMALL_ICONS = 372 of apps/files/app.c): List's 16 px cells laid out row by row and
     * scrolled vertically; arrows move in the grid; the Views button (C_VIEWS = 9) cycles Large, Small, List, Details. */
    activate(372); assert(LIST()->view==DU_SMALL);
    {
        int a0=list_find("Band0.txt"),a1=list_find("Band1.txt"); assert(a0>=0 && a1==a0+1);
        struct du_rect r0=du_list_row(LIST(),(unsigned)a0),r1=du_list_row(LIST(),(unsigned)a1);
        assert(r0.h==DU_ROW && r1.h==DU_ROW && ((r1.y==r0.y && r1.x>r0.x) || (r1.x<r0.x && r1.y==r0.y+DU_ROW)));
        unsigned cols=0; for (unsigned i=0;i<LIST()->count;i++) if (du_list_row(LIST(),i).y==du_list_row(LIST(),0).y) cols++;
        assert(cols>=2);
        fm_select(&app.model,0,0); files_update(&app);
        key(DU_KEY_RIGHT); assert(app.model.active==1);
        key(DU_KEY_DOWN); assert(app.model.active==1+cols);
        key(DU_KEY_LEFT); assert(app.model.active==cols);
        struct du_rect lab=du_list_label(LIST(),1); clock_ns+=600000000ull; click(lab.x+2,lab.y+2); assert(app.model.active==1);
        dump("small-icons");
        activate(9); assert(LIST()->view==DU_LIST);
        activate(9); assert(LIST()->view==DU_DETAILS);
        activate(9); assert(LIST()->view==DU_THUMBS);
        activate(9); assert(LIST()->view==DU_ICONS);
        activate(9); assert(LIST()->view==DU_SMALL);
    }
    puts("PASS FM-1 Files Small Icons: row-major 16 px cells, grid arrows, label hit, Views button cycle");
    LIST()->view=DU_DETAILS; files_update(&app);
    /* The band auto-scrolls past the bottom edge. */
    for (int k=0;k<90;k++) { char name[64]; snprintf(name,sizeof(name),"/Documents/More%03d-long-name.txt",k); fake_file(name,1,1); }
    assert(!files_navigate(&app,"/Documents"));
    body=du_list_body(LIST()); clock_ns+=600000000ull;
    motion(body.x+body.w-8,body.y+4); press(1); motion(body.x+30,body.y+body.h+20);
    int before=LIST()->scroll; clock_ns+=60000000ull; du_tick(&ui,clock_ns); clock_ns+=60000000ull; du_tick(&ui,clock_ns);
    assert(LIST()->scroll>before && LIST()->band); release(1);
    assert(fm_selected(&app.model,NULL)>(unsigned)(body.h/DU_ROW));
    LIST()->view=DU_ICONS; LIST()->scroll=0; files_update(&app);
    body=du_list_body(LIST()); clock_ns+=600000000ull;
    motion(body.x+body.w-2,body.y+body.h-2); press(1); assert(LIST()->band);
    before=LIST()->scroll; motion(body.x+20,body.y+body.h+20);
    clock_ns+=60000000ull; du_tick(&ui,clock_ns); assert(LIST()->scroll>before); release(1);
    LIST()->view=DU_LIST; LIST()->hscroll=0; files_update(&app);
    body=du_list_body(LIST()); struct du_rect first_label=du_list_label(LIST(),0);
    clock_ns+=600000000ull; motion(first_label.x+first_label.w+6,first_label.y+2); press(1); assert(LIST()->band);
    before=LIST()->hscroll; motion(body.x+body.w+20,body.y+body.h-2);
    clock_ns+=60000000ull; du_tick(&ui,clock_ns);
    assert(LIST()->hscroll>before); release(1);
    LIST()->view=DU_DETAILS; LIST()->scroll=LIST()->hscroll=0; files_update(&app);
    puts("PASS fx-19 Files rubber band: details/list/icons, plain/Ctrl toggle/Shift add, empty click clears, auto-scroll past the edge, dotted band frames");

    /* DragOver repeats scroll each view while the pointer rests at an
     * edge, including list view's horizontal columns; the reverse edge
     * scrolls back. Leave clears the highlighted target. */
    struct du_rect saved_box=LIST()->box;
    for (unsigned v=0;v<3;v++) {
        enum du_view modes[]={DU_ICONS,DU_LIST,DU_DETAILS};
        LIST()->view=modes[v];
        LIST()->scroll=LIST()->hscroll=0; files_update(&app);
        /* Row updates lay out the window. Apply the deliberately small
         * viewport afterwards so every mode still exercises edge scrolling. */
        LIST()->box.w=220; LIST()->box.h=150;
        save_drag("/mnt/e/Other.txt",'F'); body=du_list_body(LIST());
        int ex=modes[v]==DU_LIST ? body.x+body.w-2 : body.x+body.w/2;
        int ey=modes[v]==DU_LIST ? body.y+body.h/2 : body.y+body.h-2;
        for (unsigned k=0;k<3;k++) { ui.now+=100000000ull; over(80+v,ex,ey,0); }
        int offset=modes[v]==DU_LIST ? LIST()->hscroll : LIST()->scroll; assert(offset>=3);
        ex=modes[v]==DU_LIST ? body.x+2 : ex; ey=modes[v]==DU_LIST ? ey : body.y+2;
        over(80+v,ex,ey,0);
        assert((modes[v]==DU_LIST ? LIST()->hscroll : LIST()->scroll)<offset);
        files_drag_over(&app,80+v,1,0,0,0); assert(!LIST()->drop_hot);
    }
    LIST()->box=saved_box; LIST()->view=DU_DETAILS; LIST()->scroll=LIST()->hscroll=0; files_update(&app);
    puts("PASS fx-dnd2 DD-4 Files edge scrolling: stationary repeated DragOver scrolls icons/details vertically and list horizontally, reverse edge and leave");

    /* Keyboard selection: Ctrl+A, Shift+arrows extend from the anchor, Ctrl+arrows move the focus, Ctrl+Space toggles. */
    du_focus(&ui,107); clock_ns+=600000000ull;
    chord(DU_KEY_LCTRL,0x1e); assert(fm_selected(&app.model,NULL)==app.model.count);
    key(DU_KEY_HOME); assert(fm_selected(&app.model,NULL)==1 && app.model.active==0);
    event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0); key(DU_KEY_DOWN); key(DU_KEY_DOWN); event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0);
    assert(fm_selected(&app.model,NULL)==3 && app.model.active==2);
    event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); key(DU_KEY_DOWN); key(DU_KEY_DOWN); key(DU_KEY_SPACE); event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(fm_selected(&app.model,NULL)==4 && app.model.entries[4].selected && !app.model.entries[3].selected);
    puts("PASS fx-19 Files keyboard selection: Ctrl+A, Shift+arrows, Ctrl+arrows, Ctrl+Space");
    /* fx-explorerkeys: Space alone is one click on the focused item (RK Appendix G "Select (same as 1 click of mouse
     * button)"; Keyboard Guide 1.6.1 "selects the current item"; Wine LISTVIEW_KeySelection): it never deselects. */
    key(DU_KEY_SPACE); assert(fm_selected(&app.model,NULL)==1 && app.model.entries[4].selected);
    assert(app.model.active==4 && app.model.anchor==4);
    key(DU_KEY_SPACE); assert(fm_selected(&app.model,NULL)==1 && app.model.entries[4].selected);
    /* Ctrl+Shift extends, preserving a disjoint selected item and the anchor. */
    fm_select(&app.model,8,0); fm_select(&app.model,1,2); files_update(&app);
    LIST()->scroll=0; du_list_ensure(LIST(),4);
    struct du_rect range=du_list_label(LIST(),4);
    event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0);
    click(range.x+4,range.y+4);
    event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0); event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(app.model.anchor==1 && app.model.active==4 && fm_selected(&app.model,NULL)==5 && app.model.entries[8].selected);
    chord(DU_KEY_LSHIFT,DU_KEY_DOWN);
    assert(app.model.anchor==1 && app.model.active==5 && fm_selected(&app.model,NULL)==5 && !app.model.entries[8].selected);

    /* FM-38: real Ctrl+double-click, unchanged current folder, launch errors. */
    assert(!files_navigate(&app,"/Documents")); LIST()->scroll=0; files_update(&app);
    app.folder_open=open_folder_window; label_point("Target",&x,&y);
    for (int failure=0;failure<2;failure++) {
        folder_open_error=failure ? -EACCES : 0;
        clock_ns+=1000000000ull; ui.last_click_widget=-1;
        event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); motion(x,y); press(1); release(1); press(1); release(1);
        event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
        assert(folder_opened==failure+1 && !strcmp(folder_open_path,"/Documents/Target") && !strcmp(app.model.path,"/Documents"));
        if (failure) { assert(du_dialog_id(&ui)); du_dialog_close(&ui); }
    }
    clock_ns+=1000000000ull; ui.last_click_widget=-1;
    motion(x,y); press(1); release(1); press(1); release(1);
    assert(!strcmp(app.model.path,"/Documents/Target") && folder_opened==2);
    puts("PASS fx-select Files: Space, Ctrl+Shift mouse range/anchor, Shift keyboard replacement, Ctrl+double-click new window/error and ordinary navigation");

    /* Folder hover navigation works in each list view; moving away resets
     * the deadline and a refused recursive folder never opens. */
    for (unsigned v=0;v<3;v++) {
        enum du_view modes[]={DU_ICONS,DU_LIST,DU_DETAILS};
        assert(!files_navigate(&app,"/Documents")); LIST()->view=modes[v]; files_update(&app);
        save_drag("/Documents/Desktop/Third.txt",'F'); label_point("Target",&tx,&ty);
        unsigned serial=40+v;
        assert(over(serial,tx,ty,0)==FM_EFFECT_MOVE);
        ui.now+=900000000ull; over(serial,tx,ty,0); assert(!app.loading && !strcmp(app.model.path,"/Documents"));
        files_drag_over(&app,serial,1,0,0,0);
        ui.now+=200000000ull; over(serial,tx,ty,0); assert(!app.loading);
        ui.now+=1100000000ull; over(serial,tx,ty,0); files_test_wait(&app);
        assert(!strcmp(app.model.path,"/Documents/Target") && app.drag_count==1);
        files_drag_over(&app,serial,1,0,0,0);
        assert(!files_navigate(&app,"/Documents")); label_point("Target",&tx,&ty);
        save_drag("/Documents/Target",'D'); assert(over(serial+10,tx,ty,0)==FM_EFFECT_NONE);
        ui.now+=2000000000ull; over(serial+10,tx,ty,0);
        assert(!app.loading && !strcmp(app.model.path,"/Documents"));
        files_drag_over(&app,serial+10,1,0,0,0);
    }
    LIST()->view=DU_DETAILS; files_update(&app);
    puts("PASS fx-dnd2 DD-4 Files folder hover: icons/list/details navigate after one second, leave resets delay, recursive target refused, drag data retained");

    /* Places folder targets share the hover path without selecting a row. */
    assert(!files_navigate(&app,"/Documents/Target"));
    save_drag("/mnt/e/Other.txt",'F');
    int place=-1;
    for (unsigned i=0;i<app.place_count;i++) if (!strcmp(app.places[i].path,"/Documents")) place=(int)i;
    assert(place>=0);
    struct du_widget *places=du_get(&ui,103);
    struct du_rect place_label=du_list_label(places,(unsigned)place);
    assert(over(95,place_label.x+4,place_label.y+place_label.h/2,0)==FM_EFFECT_COPY && places->drop_hot==place+1);
    ui.now+=1100000000ull; over(95,place_label.x+4,place_label.y+place_label.h/2,0); files_test_wait(&app);
    assert(!strcmp(app.model.path,"/Documents")); files_drag_over(&app,95,1,0,0,0);
    puts("PASS fx-dnd2 DD-4 Places: folder target highlight and timed navigation");

    /* A failed delete after a move's copy keeps both copies. Acknowledging
     * the summary exposes every retained name through the real dialog path. */
    fake_file("/mnt/e/KeepOne.txt",12,1); fake_file("/mnt/e/KeepTwo.txt",18,2);
    char *kept_paths[]={"/mnt/e/KeepOne.txt","/mnt/e/KeepTwo.txt"}; char kept_types[]={'F','F'};
    assert(!fm_drag_save(&fake_vfs,kept_paths,kept_types,2));
    assert(!files_navigate(&app,"/Documents/Target"));
    snprintf(fake_readonly,sizeof(fake_readonly),"/mnt/e"); body=du_list_body(LIST());
    files_drag_drop(&app,97,body.x+body.w-30,body.y+body.h-30,FM_EFFECT_MOVE); tick(); files_test_wait(&app);
    assert(!app.job_active && app.job.state==FM_DONE && app.job.kept==2);
    assert(fake_lookup(kept_paths[0])>=0 && fake_lookup(kept_paths[1])>=0 &&
           fake_lookup("/Documents/Target/KeepOne.txt")>=0 && fake_lookup("/Documents/Target/KeepTwo.txt")>=0);
    assert(du_dialog_id(&ui) && strstr(ui.dialog.text,"Both copies are kept"));
    key(DU_KEY_ENTER); assert(du_dialog_id(&ui) && strstr(ui.dialog.text,"KeepOne.txt"));
    key(DU_KEY_ENTER); assert(du_dialog_id(&ui) && strstr(ui.dialog.text,"KeepTwo.txt"));
    key(DU_KEY_ENTER); assert(!du_dialog_id(&ui)); fake_readonly[0]=0;
    puts("PASS fx-dnd2 DD-7 Files drop: both copies retained, summary followed by each named warning on acknowledgement");
    /* Unmapped UNC shares participate through the same live target pipeline.
     * Kept after the pinned rubber-band frames: its completed copies change Undo state. */
    char unc_back[FM_PATH];snprintf(unc_back,sizeof(unc_back),"%s",app.model.path);
    fake_create("//server",FM_DIR);fake_create("//server/share",FM_DIR);fake_file("//server/share/Remote.txt",7,1);
    assert(!files_navigate(&app,"//server/share"));files_test_wait(&app);
    body=du_list_body(LIST());int bx=body.x+body.w-30,by=body.y+body.h-30;
    save_drag("/Documents/Desktop/Third.txt",'F');
    assert(over(140,bx,by,0)==FM_EFFECT_COPY && (status_allowed&FM_EFFECT_COPY));
    files_drag_drop(&app,140,bx,by,FM_EFFECT_COPY);tick();files_test_wait(&app);
    assert(fake_lookup("//server/share/Third.txt")>=0 && fake_lookup("/Documents/Desktop/Third.txt")>=0);
    /* A right drag receives all permitted choices and can complete Copy. */
    save_drag("//server/share/Remote.txt",'F');assert(!files_navigate(&app,"/Documents/Target"));files_test_wait(&app);
    body=du_list_body(LIST());bx=body.x+body.w-30;by=body.y+body.h-30;
    assert(over(141,bx,by,0)==FM_EFFECT_COPY && status_allowed==FM_EFFECTS);
    files_drag_drop(&app,141,bx,by,FM_EFFECT_COPY);tick();files_test_wait(&app);
    assert(fake_lookup("/Documents/Target/Remote.txt")>=0 && fake_lookup("//server/share/Remote.txt")>=0);
    /* Later frames show /Documents/Target: drop the fixture's network copies again. */
    const char *made[]={"/Documents/Target/Remote.txt","//server/share/Third.txt","//server/share/Remote.txt","//server/share","//server"};
    for(unsigned k=0;k<sizeof(made)/sizeof(*made);k++) { int n=fake_lookup(made[k]);assert(n>=0);fake_nodes[n].live=0; }
    assert(!files_navigate(&app,unc_back));files_test_wait(&app);app.note[0]=0;
    puts("PASS fx-w98func2 live Files UNC drops both directions copy data and preserve sources");
    files_destroy(&app); fake_assert_clean();
}

static int ntfs_readonly_only;
/* The kernel's answers (media_dev.c, size 192): slot 0 read-write, 1 refused
 * (malformed), 2 mounted read-only on F: (journal to replay, fx-ntfsbeta
 * round 2), 3 mounted read-only on E: (dirty), 4 a refused removable disk,
 * 5 mounted read-only on G: (hibernated Windows, fx-ntfsbeta round 2). */
#define NTFS_MALFORMED_TEXT "NTFS could not be opened safely. Check this disk in Windows."
static int ntfs_status(unsigned slot,struct ciuki_ntfs_status *r)
{
    if (slot>5 || (ntfs_readonly_only && slot!=3 && slot!=2 && slot!=5)) return -ENOENT;
    *r=(struct ciuki_ntfs_status){.disk=1,.partition=slot+1,.error=slot==1 || slot==4 ? -EIO : 0,.drive=26};
    snprintf(r->reason,sizeof(r->reason),"%s",slot==1 || slot==4 ? NTFS_MALFORMED_TEXT :
             slot==2 ? "Windows did not finish writing to this NTFS volume, so it is read-only. Start Windows and check this disk." :
             slot==5 ? "Windows is hibernated or was not shut down fully, so this NTFS volume is read-only. Start Windows and shut it down fully." :
             slot==3 ? "Windows marked this NTFS volume for a disk check, so it is read-only. Check it in Windows, then shut Windows down." : "");
    snprintf(r->code,sizeof(r->code),"%s",slot==1 || slot==4 ? "ntfs_malformed" : slot==2 ? "ntfs_recovery_required" :
             slot==5 ? "ntfs_hibernated" : slot==3 ? "ntfs_dirty" : "");
    if (!slot) { r->flags=CIUKI_NTFS_STATUS_MOUNTED|CIUKI_NTFS_STATUS_WRITABLE; r->drive=3; }
    if (slot==3) { r->flags=CIUKI_NTFS_STATUS_MOUNTED; r->drive=4; }
    if (slot==2) { r->flags=CIUKI_NTFS_STATUS_MOUNTED; r->drive=5; }
    if (slot==5) { r->flags=CIUKI_NTFS_STATUS_MOUNTED; r->drive=6; }
    if (slot==4) { r->flags=CIUKI_NTFS_STATUS_REMOVABLE; r->disk=UINT32_MAX; r->partition=1; }
    return 0;
}
static void ntfs_warning_tests(void)
{
    fake_image_tree(); memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    app.ntfs_status=ntfs_status; ntfs_readonly_only=0;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(app.ntfs_notified && strstr(ui.dialog.text,"Disk 1, partition 2: " NTFS_MALFORMED_TEXT));
    /* fx-ntfsbeta round 2: a journal to replay and a hibernated Windows mount
     * read-only (libntfs-3g's fallback), listed by drive like a dirty volume. */
    assert(strstr(ui.dialog.text,"Drive F: Windows did not finish writing to this NTFS volume, so it is read-only."));
    assert(strstr(ui.dialog.text,"Drive G: Windows is hibernated or was not shut down fully, so this NTFS volume is read-only."));
    assert(!strstr(ui.dialog.text,"Disk 1, partition 1:") && !strstr(ui.dialog.text,"partition 3:"));
    /* fx-ntfsbeta: the read-only volume and the removable disk, by drive and kind. */
    assert(strstr(ui.dialog.text,"Drive E: Windows marked this NTFS volume for a disk check") && !strstr(ui.dialog.text,"Drive D:"));
    assert(strstr(ui.dialog.text,"Removable disk, partition 1: " NTFS_MALFORMED_TEXT) && !strstr(ui.dialog.text,"4294967295"));
    assert(strstr(ui.dialog.title,"could not be opened"));
    du_dialog_close(&ui); key(DU_KEY_F5); assert(!du_dialog_id(&ui));
    files_destroy(&app); fake_assert_clean();
    fake_image_tree(); memset(&app,0,sizeof(app)); du_init(&ui,pixels,WIDTH,HEIGHT);
    app.ntfs_status=ntfs_status; ntfs_readonly_only=1;
    assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(app.ntfs_notified && strstr(ui.dialog.title,"Some NTFS volumes are read-only") && strstr(ui.dialog.text,"Drive E:"));
    assert(strstr(ui.dialog.text,"Drive F:") && strstr(ui.dialog.text,"Drive G:") && !strstr(ui.dialog.text,"partition"));
    du_dialog_close(&ui); files_destroy(&app); fake_assert_clean(); ntfs_readonly_only=0;
    puts("PASS Round 2 Files: refused NTFS volumes carry a plain-language reason, shown once in Computer");
    puts("PASS fx-ntfsbeta Files: read-only NTFS volumes say why, by drive; removable disks named as such");
    puts("PASS fx-ntfsbeta round 2 Files: journal-to-replay and hibernated volumes are listed as read-only drives");
}
static void system_name_tests(void)
{
    fake_image_tree(); memset(&app,0,sizeof(app));
    memset(&media_state,0,sizeof(media_state)); app.media_read=read_media;
    assert(!setenv("CIUKI_SETTINGS","/system/settings/user-desktop.cfg",1));
    char computer_key[1540],documents_key[1540],text[4096];
    assert(icon_label_key(computer_key,"/Computer") && icon_label_key(documents_key,"/Documents"));
    int size=snprintf(text,sizeof(text),"%sWork & play\n%sMy work\n",computer_key,documents_key);
    int node=fake_file("/system/settings/user-desktop.cfg",(unsigned)size,0);
    memcpy(fake_nodes[node].data,text,(size_t)size);
    du_init(&ui,pixels,WIDTH,HEIGHT); assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(!strcmp(app.places[0].name,"Work & play") && !strcmp(app.tree[1].name,"Work & play"));
    assert(!strcmp(app.go_items[6].label,"Work && play") && !strcmp(app.go_items[8].label,"My work"));
    assert(!strcmp(du_get(&ui,100)->text,"Work & play"));
    char display[FM_PATH]; assert(!files_display_path(&app,display,FM_COMPUTER) && !strcmp(display,"Work & play"));
    struct du_event commit={.type=DU_EV_COMMIT,.id=100}; files_event(&ui,&commit,&app);
    assert(!app.model.path[0] && !du_dialog_id(&ui));
    assert(!files_navigate(&app,"/Documents"));
    assert(!strcmp(app.places[2].name,"My work") && !strcmp(du_get(&ui,100)->text,"My work"));
    assert(!files_display_path(&app,display,"/Documents") && !strcmp(display,"My work"));
    files_event(&ui,&commit,&app); assert(!strcmp(app.model.path,"/Documents") && !du_dialog_id(&ui));
    /* fx-files-nav-merge: address acceptance retains both namespace labels and
     * the navigation MRU. Combo selection follows the same path as Enter. */
    assert(app.navigation_loaded && app.navigation.count);
    assert(!strcmp(app.navigation.addresses[0],"/Documents"));
    struct du_event select_address={.type=DU_EV_SELECT,.id=100};
    du_set_text(du_get(&ui,100),"Work & play"); files_event(&ui,&select_address,&app);
    assert(!app.model.path[0] && !du_dialog_id(&ui));
    du_set_text(du_get(&ui,100),"My work"); files_event(&ui,&select_address,&app);
    assert(!strcmp(app.model.path,"/Documents") && !du_dialog_id(&ui));
    assert(!strcmp(app.navigation.addresses[0],"/Documents"));
    assert(!files_display_path(&app,display,"/Documents/Desktop") && !strcmp(display,"C:\\Documents\\Desktop"));
    files_properties_path(&app,"/Documents"); tick();
    assert(strstr(ui.dialog.title,"My work Properties") && !strcmp(app.property_general[0],"My work"));   /* fx-props: the name row */
    du_dialog_close(&ui);
    /* An open Files window learns saved renames on its existing worker poll. */
    size=snprintf(text,sizeof(text),"%sNotebook\n%sCurrent documents\n",computer_key,documents_key);
    fake_nodes[node].meta.size=(uint64_t)size; memcpy(fake_nodes[node].data,text,(size_t)size);
    struct du_event poll={.type=DU_EV_TICK,.id=2}; files_event(&ui,&poll,&app);
    /* Media scans do not set reading: wait for publication explicitly. */
    for (unsigned i=0;strcmp(app.system_labels[0],"Notebook") && i<5000;i++) {
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
        struct du_event tick_event={.type=DU_EV_TICK,.id=3}; files_event(&ui,&tick_event,&app);
    }
    if (strcmp(app.tree[1].name,"Notebook") || strcmp(app.places[0].name,"Notebook"))
        fprintf(stderr,"system labels: saved=%s tree=%s place=%s address=%s reading=%d\n",app.system_labels[0],app.tree[1].name,app.places[0].name,du_get(&ui,100)->text,app.reading);
    assert(!strcmp(app.tree[1].name,"Notebook") && !strcmp(app.places[0].name,"Notebook"));
    assert(!strcmp(du_get(&ui,100)->text,"Current documents"));
    fake_nodes[node].meta.size=0; files_event(&ui,&poll,&app);
    for (unsigned i=0;app.system_labels[0][0] && i<5000;i++) {
        struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
        struct du_event tick_event={.type=DU_EV_TICK,.id=3}; files_event(&ui,&tick_event,&app);
    }
    assert(!app.system_labels[0][0] && !strcmp(app.places[0].name,"Computer") && !strcmp(app.tree[1].name,"Computer"));
    /* Empty/reset records and another user's settings have independent defaults. */
    files_destroy(&app); fake_assert_clean(); memset(&app,0,sizeof(app));
    assert(!setenv("CIUKI_SETTINGS","/system/settings/other-desktop.cfg",1));
    du_init(&ui,pixels,WIDTH,HEIGHT); assert(!files_setup(&app,&ui,&fake_vfs,FM_COMPUTER));
    assert(!strcmp(app.places[0].name,"Computer") && !strcmp(app.tree[1].name,"Computer"));
    assert(!strcmp(du_get(&ui,100)->text,"Computer"));
    files_destroy(&app); fake_assert_clean(); assert(!unsetenv("CIUKI_SETTINGS"));
    puts("PASS fx-desk-arrange Files names: shared persisted labels in Places/tree/Go/address/title formatter, live worker reload, per-user isolation");
}

#include "files_thumbnails_test.inc"

static int ui_sharing(struct files_app *a, const char *path) { (void)a; (void)path; return 0; }
static void program_sidecar_tests(void)
{
    char root[1024]; snprintf(root,sizeof(root),"%s/program-icons",getenv("TMPDIR"));
    assert(!mkdir(root,0700)); program_icon_fixture(root);
    du_file_icons_stop(); assert(!du_file_icons_root(root));
    fake_image_tree();
    const char *names[]={"custom","missing","bad","huge","calc"};
    for (unsigned i=0;i<5;i++) {
        char path[FM_PATH]; snprintf(path,sizeof(path),"/Programs/%s",names[i]);
        int at=fake_file(path,4,0); assert(at>=0); fake_nodes[at].meta.exec=1;
    }
    fake_create("/Programs/Suite",FM_DIR);
    int at=fake_file("/Programs/Suite/custom",4,0); assert(at>=0); fake_nodes[at].meta.exec=1;
    at=fake_file("/Programs/Suite/app.elf",4,0); assert(at>=0); fake_nodes[at].meta.exec=1;
    du_init(&ui,pixels,WIDTH,HEIGHT); memset(&app,0,sizeof(app)); app.test=1;
    assert(!files_setup(&app,&ui,&fake_vfs,"/Programs"));
    for (unsigned view=0;view<2;view++) {
        du_get(&ui,107)->view=view ? DU_DETAILS : DU_ICONS; files_update(&app);
        for (unsigned i=0;i<5;i++) {
            int row=list_find(names[i]); assert(row>=0);
            const uint32_t *small=app.rows[row].icon16,*large=app.rows[row].icon32; assert(small && large);
            if (!i) assert(small[0]==PROGRAM_ICON_COLOR && large[0]==PROGRAM_ICON_COLOR);
            else if (i<4) assert(small==du_icon_argb("application-x-executable",16));
            else assert(small==du_icon_argb(du_icon_name("program:calc"),16));
        }
    }
    assert(!files_navigate(&app,"/Programs/Suite")); files_update(&app);
    for (unsigned i=0;i<2;i++) {
        int row=list_find(i ? "app.elf" : "custom"); assert(row>=0);
        assert(app.rows[row].icon16[0]==PROGRAM_ICON_COLOR && app.rows[row].icon32[0]==PROGRAM_ICON_COLOR);
    }
    struct du_file_icon_stats before,after; du_file_icons_snapshot(&before);
    files_update(&app); files_update(&app); du_file_icons_snapshot(&after);
    assert(before.extracted==after.extracted);
    files_destroy(&app); fake_assert_clean(); du_file_icons_stop(); assert(!du_file_icons_root(NULL));
    puts("PASS Files native icons: icons/details, valid/missing/malformed/oversized, built-in, subfolder/suffix and cache");
}
static void desktop_icon_visibility_tests(void)
{
    fake_image_tree(); memset(&app,0,sizeof(app));
    (void)fake_create("/Documents/Desktop",FM_DIR); (void)fake_create("/Documents/Pictures",FM_DIR);
    fake_file("/Documents/Desktop/Keep.txt",8,1);
    assert(!setenv("CIUKI_SETTINGS","/system/settings/cxdeskicons.cfg",1));
    int node=fake_file("/system/settings/cxdeskicons.cfg",512,0); assert(node>=0);
    const char *const labels[]={"My Computer","My Documents","Recycle Bin","Pictures","Network Neighborhood"};
    for(unsigned mask=0;mask<32;mask++) {
        char text[512]; size_t n=0;
        for(unsigned k=0;k<5;k++) n+=(size_t)snprintf(text+n,sizeof(text)-n,"system_icon_hidden%u=%d\n",k,!!(mask&(1u<<k)));
        n+=(size_t)snprintf(text+n,sizeof(text)-n,"desktop_icons=0\n"); /* surface-only switch */
        memcpy(fake_nodes[node].data,text,n); fake_nodes[node].meta.size=n;
        if(!mask) { du_init(&ui,pixels,WIDTH,HEIGHT); assert(!files_setup(&app,&ui,&fake_vfs,"/Documents/Desktop")); }
        else { files_desktop_icons_changed(&app); files_test_wait(&app); }
        for(unsigned k=0;k<5;k++) assert((list_find(labels[k])<0)==!!(mask&(1u<<k)));
        assert(list_find("Keep.txt")>=0);
        const unsigned ids[]={0,2,4};
        const unsigned kinds[]={FILES_NODE_COMPUTER,FILES_NODE_RECYCLE,FILES_NODE_NETWORK};
        for(unsigned j=0;j<3;j++) {
            unsigned found=0;
            for(unsigned k=0;k<app.tree_count;k++) found+=app.tree[k].kind==kinds[j] && app.tree[k].depth==1;
            assert(!!found==!(mask&(1u<<ids[j])));
        }
    }
    /* A second user's absent values keep the defaults. No flags leak across profiles. */
    assert(!setenv("CIUKI_SETTINGS","/system/settings/other-icons.cfg",1));
    files_desktop_icons_changed(&app); files_test_wait(&app);
    for(unsigned k=0;k<5;k++) assert(list_find(labels[k])>=0);
    files_destroy(&app); assert(!unsetenv("CIUKI_SETTINGS"));
    puts("PASS Files Desktop: all 32 system visibility combinations, live refresh, ordinary file and per-user defaults; all-icons toggle is surface-only");
}
int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : NULL;
    portrait_path = argc > 2 ? argv[2] : NULL;
    pixels = calloc(WIDTH * HEIGHT + 1, 4); assert(pixels);
    pixels[WIDTH * HEIGHT] = 0xdeadbeefu;
    fake_image_tree();
    du_init(&ui, pixels, WIDTH, HEIGHT);
    app.test = 1; app.checkpoint = on_checkpoint; app.close = on_close; app.spawn = on_spawn; app.portrait = portrait;
    app.sharing = ui_sharing;   /* production Files always has the nw2 Sharing route */
    assert(!files_setup(&app, &ui, &fake_vfs, "/"));
    assert(!strcmp(app.model.path, "/") && app.model.count == 4);
    /* The integrated navigation surface must be present in the pinned frames. */
    assert(app.menus[0].count == 14 && ui.menu_count == 7);   /* fx-bc-fm1: Tools */
    assert(!strcmp(app.menus[5].label, "&Tools") && !strcmp(app.menus[6].label, "&Help"));
    assert(!strcmp(app.menus[4].label, "F&avorites"));
    assert(!du_get(&ui, 103)->hidden && !du_get(&ui, 105)->hidden);
    dump("root-details");
    script_coordinates();

    /* View > List through the menu bar (the QEMU script does the same). */
    struct du_rect view = du_menu_title(&ui, 2);
    click(view.x + view.w / 2, view.y + view.h / 2);
    assert(ui.menu == 2);
    dump("menu-view");
    struct du_rect vbox = du_menu_box(&ui, app.view_items, 10, view.x, view.y + view.h);
    assert(app.view_items[6].id == 19);   /* fx-bc-fm1: Windows 98 order, the bars first */
    click(vbox.x + 40, vbox.y + 3 + 5 * DU_MENU_ITEM_H + DU_MENU_SEP_H + DU_MENU_ITEM_H / 2);   /* List */
    assert(ui.menu < 0 && du_get(&ui, 107)->view == DU_LIST);

    /* Places > System: checkpoint 1. */
    struct du_widget *places = du_get(&ui, 103);
    struct du_rect system = du_list_label(places, 3);
    click(system.x + system.w / 2, system.y + system.h / 2);
    assert(fm_same_path(app.model.path, "/system") && checkpoint_count == 1 && checkpoints[0] == 1);
    dump("cp1-system");

    /* File > New Folder: checkpoint 2, inline rename open. */
    struct du_rect file = du_menu_title(&ui, 0);
    click(file.x + file.w / 2, file.y + file.h / 2);
    struct du_rect fbox = du_menu_box(&ui, app.file_items, app.menus[0].count, file.x, file.y + file.h);
    dump("menu-file");
    click(fbox.x + 40, fbox.y + 3 + 17 + 17 + 9 + 8);
    assert(ui.cascades && ui.cascade[ui.cascades-1].items[0].id==12);
    key(DU_KEY_DOWN); key(DU_KEY_ENTER);
    assert(checkpoint_count == 2 && app.rename_index >= 0 && fake_lookup("/system/New Folder") >= 0);
    dump("cp2-new-folder");

    /* Type "Ciuki" (Shift+C) and Enter: checkpoint 3. */
    chord(DU_KEY_LSHIFT, 0x2e); key(0x17); key(0x16); key(0x25); key(0x17); key(DU_KEY_ENTER);
    assert(checkpoint_count == 3 && fake_lookup("/system/Ciuki") >= 0 && fake_lookup("/system/New Folder") < 0);
    dump("cp3-renamed");

    /* b selects BOOT.CFG, Ctrl+C, c selects Ciuki, Enter opens, Ctrl+V. */
    key(0x30); assert(!strcmp(app.model.entries[app.model.active].name, "BOOT.CFG"));
    chord(DU_KEY_LCTRL, 0x2e); assert(app.model.clipboard_count == 1);
    key(0x2e); assert(!strcmp(app.model.entries[app.model.active].name, "Ciuki"));
    struct du_event open_batch={.type=DU_EV_OPEN,.id=107,.index=(int)app.model.active};
    raw_files_event(&ui,&open_batch,&app);assert(app.loading);
    struct du_event paste_batch={.type=DU_EV_ACTIVATE,.id=6};
    raw_files_event(&ui,&paste_batch,&app);assert(app.pending_command==6);
    files_test_wait(&app);
    assert(fm_same_path(app.model.path, "/system/Ciuki") && app.model.count == 0 && app.job_active);
    uint64_t progress_time=ui.now; ui.now=1000000000ull; du_invalidate(&ui,ui.dialog.box);
    dump("copy-progress"); ui.now=progress_time;
    tick();
    assert(!app.job_active && checkpoint_count == 4 && fake_lookup("/system/Ciuki/BOOT.CFG") >= 0);
    assert(app.model.count == 1 && app.model.entries[0].selected);
    dump("cp4-copied");

    /* Del, confirm with Enter: checkpoint 5. */
    key(DU_KEY_DELETE); assert(du_dialog_id(&ui));
    dump("confirm-delete");
    key(DU_KEY_ENTER); tick();
    assert(checkpoint_count == 5 && fake_lookup("/system/Ciuki/BOOT.CFG") < 0 && fake_lookup("/system/BOOT.CFG") >= 0);
    dump("cp5-deleted");
    for (int i = 0; i < 5; i++) assert(checkpoints[i] == i + 1);

    /* Backspace goes up and selects the folder that was left. */
    key(DU_KEY_BACKSPACE); assert(fm_same_path(app.model.path, "/system") && !strcmp(app.model.entries[app.model.active].name, "Ciuki"));

    /* Views, sorting, selection keys. */
    activate(20); /* fx-explorer: this folder retains its own view; choose Details explicitly. */
    assert(du_get(&ui, 107)->view == DU_DETAILS);
    struct du_widget *list = du_get(&ui, 107);
    dump("system-details");
    int size_header_x = list->box.x + 2 + list->columns[0].width + 10;
    click(size_header_x, list->box.y + 8);
    assert(app.model.sort == 1 && !app.model.descending);
    click(size_header_x, list->box.y + 8);
    assert(app.model.sort == 1 && app.model.descending);
    dump("sort-size-desc");
    click(list->box.x + 2 + 10, list->box.y + 8);
    assert(app.model.sort == 0);
    chord(DU_KEY_LCTRL, 0x1e); assert(fm_selected(&app.model, NULL) == app.model.count);
    key(DU_KEY_HOME); assert(app.model.active == 0 && fm_selected(&app.model, NULL) == 1);
    chord(DU_KEY_LSHIFT, DU_KEY_DOWN); event(CIUKI_INPUT_KEY, DU_KEY_LSHIFT, 1, 0); key(DU_KEY_DOWN); event(CIUKI_INPUT_KEY, DU_KEY_LSHIFT, 0, 0);
    assert(fm_selected(&app.model, NULL) == 3);
    int vmm = list_find("VMM.ELF");
    event(CIUKI_INPUT_KEY, DU_KEY_LCTRL, 1, 0); click(list->box.x + 40, list_row_y(list, (unsigned)vmm)); event(CIUKI_INPUT_KEY, DU_KEY_LCTRL, 0, 0);
    assert(fm_selected(&app.model, NULL) == 4 && app.model.entries[vmm].selected);
    dump("multi-select");
    click(du_get(&ui, 9)->box.x + 10, du_get(&ui, 9)->box.y + 10);
    assert(list->view == DU_THUMBS);
    click(du_get(&ui, 9)->box.x + 10, du_get(&ui, 9)->box.y + 10);
    assert(list->view == DU_ICONS);
    dump("system-icons");
    rclick(list->box.x + list->box.w - 30, list->box.y + list->box.h - 30);
    assert(ui.popup && fm_selected(&app.model, NULL) == 0);
    dump("context-background");
    key(DU_KEY_ESC); assert(!ui.popup);

    /* Item context menu, Properties of a folder, then the replace prompt. */
    int assets = list_find("assets");
    struct du_rect ar = du_list_label(list, (unsigned)assets);
    rclick(ar.x + ar.w / 2, ar.y - 10);
    assert(ui.popup && app.model.entries[assets].selected);
    dump("context-item");
    key(DU_KEY_ESC);
    chord(DU_KEY_LALT, DU_KEY_ENTER); tick();
    assert(du_dialog_id(&ui));
    dump("properties");
    key(DU_KEY_ENTER); assert(!du_dialog_id(&ui));
    int boot = list_find("BOOT.CFG");
    click(du_list_label(list, (unsigned)boot).x + 4, du_list_label(list, (unsigned)boot).y + 4);
    chord(DU_KEY_LCTRL, 0x2e);
    fake_file("/system/Ciuki/BOOT.CFG", 5, 'z');
    int ciuki = list_find("Ciuki");
    struct du_rect cr = du_list_label(list, (unsigned)ciuki);
    rclick(cr.x + cr.w / 2, cr.y - 10);
    /* "Paste" in the folder's context menu pastes into it. */
    unsigned paste = 0; for (unsigned i = 0; i < ui.popup_count; i++) if (ui.popup[i].label && !strcmp(ui.popup[i].label, "&Paste")) paste = i;
    struct du_rect pbox = du_menu_box(&ui, ui.popup, ui.popup_count, ui.popup_x, ui.popup_y);
    int y = pbox.y + 3; for (unsigned i = 0; i < paste; i++) y += ui.popup[i].flags & DU_ITEM_SEPARATOR ? DU_MENU_SEP_H : DU_MENU_ITEM_H;
    click(pbox.x + 30, y + 8);
    tick();
    assert(du_dialog_id(&ui) && app.job.state == FM_REPLACE);
    dump("replace-prompt");
    key(DU_KEY_ENTER); tick();
    assert(!app.job_active && fake_nodes[fake_lookup("/system/Ciuki/BOOT.CFG")].meta.size == 16);

    /* Same-folder paste makes "Copy of", Rename via F2, error on a bad name. */
    chord(DU_KEY_LCTRL, 0x2f); tick();
    assert(fake_lookup("/system/Copy of BOOT.CFG") >= 0);
    key(DU_KEY_F2); assert(app.rename_index >= 0);
    chord(DU_KEY_LSHIFT, 0x35); key(DU_KEY_ENTER);  /* "?" is invalid */
    assert(du_dialog_id(&ui) && fake_lookup("/system/Copy of BOOT.CFG") >= 0);
    dump("rename-error");
    key(DU_KEY_ENTER);
    /* fx-w98audit: an empty name says "You must type a filename." (not the
     * invalid-characters text); trailing periods and spaces are dropped. */
    key(DU_KEY_F2); assert(app.rename_index >= 0);
    key(DU_KEY_END); for (int k = 0; k < 40; k++) key(DU_KEY_BACKSPACE);
    key(DU_KEY_ENTER);
    assert(du_dialog_id(&ui) && strstr(ui.dialog.text, "You must type a filename.") && !strstr(ui.dialog.text, "characters"));
    assert(fake_lookup("/system/Copy of BOOT.CFG") >= 0);
    key(DU_KEY_ENTER); assert(!du_dialog_id(&ui));
    key(DU_KEY_F2); assert(app.rename_index >= 0);
    key(DU_KEY_END); key(0x34); key(0x34); key(0x39); key(DU_KEY_ENTER);   /* "Copy of BOOT.CFG.. " */
    assert(!du_dialog_id(&ui) && fake_lookup("/system/Copy of BOOT.CFG") >= 0);
    /* fx-w98audit: a folder pasted into itself gets Windows 98's wording. */
    fm_select_none(&app.model); assert(fm_select_name(&app.model, "Ciuki", 0) >= 0);
    chord(DU_KEY_LCTRL, 0x2e);
    assert(!files_navigate(&app, "/system/Ciuki")); files_test_wait(&app);
    chord(DU_KEY_LCTRL, 0x2f); tick();
    assert(du_dialog_id(&ui) && strstr(ui.dialog.text, "Cannot copy Ciuki: The destination folder is a subfolder of the source folder."));
    key(DU_KEY_ENTER); assert(!du_dialog_id(&ui));
    assert(!files_navigate(&app, "/system")); files_test_wait(&app);
    fm_select_none(&app.model); assert(fm_select_name(&app.model, "Copy of BOOT.CFG", 0) >= 0); files_update(&app);   /* the script's state before this block */
    puts("PASS fx-w98audit Files: empty rename message, trailing periods/spaces dropped, folder into itself message");

    /* Tree: collapse the root, expand again; address bar navigation. */
    struct du_widget *tree = du_get(&ui, 105);
    dump("tree");
    chord(DU_KEY_LALT, 0x20); assert(du_focused(&ui) == 100);
    const char *programs = "/Programs";
    for (const char *p = programs; *p; p++) {
        static const unsigned char map[128] = {['/'] = 0x35, ['p'] = 0x19, ['r'] = 0x13,
            ['o'] = 0x18, ['g'] = 0x22, ['a'] = 0x1e, ['m'] = 0x32, ['s'] = 0x1f};
        if (*p >= 'A' && *p <= 'Z') chord(DU_KEY_LSHIFT, map[(unsigned char)(*p - 'A' + 'a')]);
        else key(map[(unsigned char)*p]);
    }
    /* fx-ntfsbeta round 2 (item 5): /Programs holds desktop, files and lua,
     * the canonical image's subset fake_image_tree mirrors since fx-isoclean
     * (b473a951b took hello out of the image and demo and libc_smoke to
     * /System/tests); the script still counted 6 and opened hello. */
    key(DU_KEY_ENTER); assert(!strcmp(app.model.path, "/Programs") && app.model.count == 3);
    assert(list_find("desktop") >= 0 && list_find("files") >= 0 && list_find("hello") < 0);
    assert(tree->count >= 3);
    dump("programs-icons");
    int lua = list_find("lua"); assert(lua >= 0);
    app.model.active = (unsigned)lua; fm_select(&app.model, (unsigned)lua, 0); files_update(&app);
    key(DU_KEY_ENTER); assert(spawned == 1 && !strcmp(launched, "/Programs/lua"));
    /* f2-32: the desktop's refusal of a LAUNCH request (CiukNote) is reported in a dialog. */
    files_launch_failed(&app, EPERM);
    assert(ui.dialog.kind == DU_DLG_MESSAGE && strstr(ui.dialog.text, "Cannot start the application:") && strstr(ui.dialog.text, "Access is denied"));
    key(DU_KEY_ENTER); assert(!ui.dialog.kind);
    /* Help and About dialogs. */
    key(DU_KEY_F1); dump("help"); key(DU_KEY_ESC);
    struct du_rect help = du_menu_title(&ui, ui.menu_count - 1); click(help.x + 5, help.y + 5);
    struct du_rect hbox = du_menu_box(&ui, app.help_items, 3, help.x, help.y + help.h);
    click(hbox.x + 20, hbox.y + 3 + 17 + 9 + 8);
    dump("about"); key(DU_KEY_ENTER);
    /* A close request during a job cancels it, cleans up, then closes. */
    chord(DU_KEY_LCTRL, 0x1e); chord(DU_KEY_LCTRL, 0x2e);
    assert(!files_navigate(&app, "/system/Ciuki")); files_test_wait(&app);
    cancel_ui_thread=pthread_self(); app.model.fs.read=cancel_read;
    __atomic_store_n(&hold_cancel_read,1,__ATOMIC_RELEASE);
    chord(DU_KEY_LCTRL, 0x2f); assert(app.job_active);
    assert(!files_close_request(&app) && !closed);
    assert(strstr(ui.dialog.title,"Cancel Operation"));
    struct du_event confirm={.type=DU_EV_DIALOG,.id=ui.dialog.id,.index=0};
    du_dialog_close(&ui); files_event(&ui,&confirm,&app);
    __atomic_store_n(&hold_cancel_read,0,__ATOMIC_RELEASE);
    tick(); assert(closed && !app.job_active && app.job.state == FM_CANCELLED);
    app.model.fs.read=fake_vfs.read;
    closed = 0;
    /* Alt+F4 closes. */
    /* filesperf: a folder visit leaves its history record unsaved (the save is deferred off the click);
     * fx-explorerperf: the close no longer waits for it (files_destroy writes it after the window has gone). */
    chord(DU_KEY_LALT, DU_KEY_F4);
    for (int i = 0; i < 50 && !closed; i++) { clock_ns += 100000000ull; du_tick(&ui, clock_ns); files_test_wait(&app); }
    assert(closed);
    files_destroy(&app);
    fake_assert_clean();
    computer_ui_tests();
    ntfs_warning_tests();
    removable_ui_tests();
    removal_async_tests();
    fixed_volume_ui_tests();
    empty_optical_ui_tests();
    floppy_ui_tests();
    card_reader_ui_tests();
    external_removal_tests();
    label_cache_tests();
    optical_poll_tests();
    fixed_label_tests();
    autoplay_verb_tests();
    blocker_dialog_tests();
    /* Default associations run through the actual Files controller. */
    fake_image_tree(); fake_file("/Programs/paint",100,1); fake_file("/Programs/viewer",100,1); fake_file("/Programs/music",100,1);
    fake_file("/Documents/Test.BMP",100,1); fake_file("/Documents/Other.PNG",100,1); fake_file("/Documents/Photo.jpg",100,1);
    du_init(&ui,pixels,WIDTH,HEIGHT); memset(&app,0,sizeof(app));
    assert(!files_setup(&app,&ui,&fake_vfs,"/Documents")); app.spawn=on_spawn;
    const char *names[]={"Test.BMP","Other.PNG","Photo.jpg"};
    for (unsigned i=0;i<3;i++) {
        int row=list_find(names[i]); assert(row>=0); app.model.active=(unsigned)row;
        fm_select(&app.model,(unsigned)row,0); files_update(&app); key(DU_KEY_ENTER);
        assert(!ui.dialog.kind && !strcmp(launched,"/Programs/viewer"));
        assert(strstr(launch_path,names[i]));
    }
    const char *audio[]={"Sound.WAV","Track.MP3","Song.OGG","List.M3U"};
    for (unsigned i=0;i<4;i++) {
        char path[FM_PATH]; snprintf(path,sizeof(path),"/Documents/%s",audio[i]); fake_file(path,100,1);
    }
    fake_create("/Documents/Music",FM_DIR); assert(!files_navigate(&app,"/Documents"));
    for (unsigned i=0;i<4;i++) {
        int row=list_find(audio[i]); assert(row>=0); fm_select(&app.model,(unsigned)row,0); files_update(&app); key(DU_KEY_ENTER);
        assert(!ui.dialog.kind && !strcmp(launched,"/Programs/music") && strstr(launch_path,audio[i]));
    }
    int folder=list_find("Music"); assert(folder>=0);
    struct du_event context={.type=DU_EV_CONTEXT,.id=107,.index=folder,.x=200,.y=200};
    files_event(&ui,&context,&app);
    int music_command=0;
    for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && strstr(app.popup[i].label,"usic Player")) music_command=app.popup[i].id;
    assert(music_command); du_popup(&ui,NULL,0,0,0,0);
    struct du_event play_folder={.type=DU_EV_ACTIVATE,.id=music_command}; files_event(&ui,&play_folder,&app);
    assert(!strcmp(launched,"/Programs/music") && !strcmp(launch_path,"/Documents/Music"));
    /* Desktop navigation remains distinct from the music context command. */
    assert(music_command!=303); fake_create("/Documents/Desktop",FM_DIR);
    activate(303); assert(!strcmp(app.model.path,"/Documents/Desktop"));
    /* fx-midisf: .rmi is a MIDI sequence for Media Player; a .sf2 bank
     * has its own type and opens (and offers) Install SoundFont through the
     * Control Panel MIDI tab, which asks before installing. */
    assert(!files_navigate(&app,"/Documents"));
    fake_file("/Documents/Song.RMI",100,1); fake_file("/Documents/Bank.SF2",100,1); assert(!files_navigate(&app,"/Documents"));
    int song=list_find("Song.RMI"),bank=list_find("Bank.SF2"); assert(song>=0 && bank>=0);
    char type[48]; assert(!strcmp(fm_type_name(&app.model.entries[song],type,sizeof(type)),"MIDI Sequence"));
    assert(!strcmp(fm_type_name(&app.model.entries[bank],type,sizeof(type)),"SoundFont Bank"));
    fm_select(&app.model,(unsigned)song,0); app.model.active=(unsigned)song; files_update(&app); key(DU_KEY_ENTER);
    assert(!ui.dialog.kind && !strcmp(launched,"/Programs/mplayer") && strstr(launch_path,"Song.RMI"));
    bank=list_find("Bank.SF2"); fm_select(&app.model,(unsigned)bank,0); app.model.active=(unsigned)bank; files_update(&app); key(DU_KEY_ENTER);
    assert(!ui.dialog.kind && !strcmp(launched,"/Programs/control") && !strcmp(launch_path,"--install-soundfont=/Documents/Bank.SF2"));
    struct du_event bank_menu={.type=DU_EV_CONTEXT,.id=107,.index=bank,.x=200,.y=200};
    files_event(&ui,&bank_menu,&app);
    int install=0; for (unsigned i=0;i<app.popup_count;i++) if (app.popup[i].label && !strcmp(app.popup[i].label,"Install SoundFont")) install=app.popup[i].id;
    assert(install); du_popup(&ui,NULL,0,0,0,0); launched[0]=launch_path[0]=0;
    struct du_event install_bank={.type=DU_EV_ACTIVATE,.id=install}; files_event(&ui,&install_bank,&app);
    assert(!strcmp(launched,"/Programs/control") && !strcmp(launch_path,"--install-soundfont=/Documents/Bank.SF2"));
    int folder_row=list_find("Music"); struct du_event folder_menu={.type=DU_EV_CONTEXT,.id=107,.index=folder_row,.x=200,.y=200};
    files_event(&ui,&folder_menu,&app);
    for (unsigned i=0;i<app.popup_count;i++) assert(!app.popup[i].label || strcmp(app.popup[i].label,"Install SoundFont"));
    du_popup(&ui,NULL,0,0,0,0);
    files_destroy(&app); fake_assert_clean();
    file_drag_tests();
    system_name_tests();
    thumbnail_tests(argc>3 ? argv[3] : NULL);
    program_sidecar_tests();
    desktop_icon_visibility_tests();
    free(pixels);
    puts("PASS Files UI: script checkpoints 1-5, views, sorting, selection, context menus, properties, replace, Copy of, rename errors, tree, address, open, help/about");
    return 0;
}
