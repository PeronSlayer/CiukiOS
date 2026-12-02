/* Production desktop AutoPlay, fake mounted media, real libreg persistence.
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#define fake_reset fake_tree_reset
#include "fake_vfs.h"
#undef fake_reset
#include "../../../apps/libdeskui/deskui.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/devices.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "autoplay_wait.h"
#include "exe_kind.h"
int ciuki_devices(struct ciuki_devices_info *out) { (void)out; errno=ENODEV; return -1; }
static struct desktop d;
static struct ciuki_media_volume volumes[26];
static const char *registry_dir;
static unsigned launches, connected, disconnected;
static int fail_launch;
static unsigned cd_launches;
static int cd_launch(struct desktop *desk,const struct desk_launch_record *r)
{
    (void)desk;
    assert(!strcmp(r->target,"C:\\WINDOWS\\CDPLAYER.EXE") && !strcmp(r->arguments,"--slot=1"));
    cd_launches++; return 101;
}
static char program[64], argument[FM_PATH];
/* fx-autorun: Windows programs go to the launch worker as a record. */
static struct desk_launch_record queued; static unsigned windows_launches; static int windows_result;
static int windows_launch(struct desktop *desk,const struct desk_launch_record *r)
{
    assert(desk->launch_request.origin==DESK_LAUNCH_AUTOPLAY);
    queued=*r; windows_launches++; return windows_result;
}
static void exe_header(int node,unsigned size,uint32_t lfanew,const char *signature,unsigned char target_os)
{
    fake_nodes[node].meta.size=size; memset(fake_nodes[node].data,0,size);
    memcpy(fake_nodes[node].data,"MZ",2);
    for (unsigned k=0;k<4;k++) fake_nodes[node].data[60+k]=(unsigned char)(lfanew>>(8*k));
    memcpy(fake_nodes[node].data+lfanew,signature,strlen(signature)==2 ? 2 : 4);
    if (target_os) fake_nodes[node].data[lfanew+0x36]=target_os;
}
static int launch(struct desktop *desk,const struct desk_program *p)
{
    launches++; snprintf(program,sizeof(program),"%s",p->name);
    snprintf(argument,sizeof(argument),"%s",desk->launch_arg ? desk->launch_arg : desk->launch_argv[0] ? desk->launch_argv[0] : "");
    if (fail_launch) { errno=ENOENT; return -1; }
    return 100;
}
static int preference(struct desktop *desk,const char *id,const char *label,int action)
{ (void)desk; return action<0 ? ap_preference_get(registry_dir,id) : ap_preference_set(registry_dir,id,label,action); }
static void sound(struct desktop *desk,int present) { (void)desk; if (present) connected++; else disconnected++; }
static void mounted(unsigned drive,unsigned generation,const char *id,const char *label,unsigned flags)
{
    volumes[drive]=(struct ciuki_media_volume){.version=1,.size=96,.drive=drive,.flags=flags,.generation=generation};
    snprintf(volumes[drive].id,40,"%s",id); snprintf(volumes[drive].label,33,"%s",label);
    desk_autoplay_update(&d,volumes); autoplay_drain(&d);
}
static void eject(unsigned drive)
{ memset(&volumes[drive],0,sizeof(volumes[drive])); desk_autoplay_update(&d,volumes); autoplay_drain(&d); }
static void file(const char *path,const char *text)
{
    int i=fake_lookup(path); if (i<0) i=fake_file(path,(unsigned)strlen(text),0); assert(i>=0);
    fake_nodes[i].meta.size=strlen(text);
    memcpy(fake_nodes[i].data,text,strlen(text));
}
static int window(void)
{ for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal==DESK_INTERNAL_AUTOPLAY) return i; return -1; }
static void key(int k) { assert(desk_shell_key(&d,k,1)); desk_shell_key(&d,k,0); }
/* upd13c lists only offered actions. A disabled offered action still has a
 * row; absent music/pictures/AutoRun actions do not leave empty rows. */
static int action_row(int action)
{
    const struct ap_content *content=&d.sh.autoplay.content;
    int row=0;
    for(int k=0;k<action;k++) {
        if(content->cd_audio) { if(k==AP_MUSIC || k==AP_NOTHING)row++; }
        else if(k==AP_FOLDER || k==AP_NOTHING || (k==AP_MUSIC && content->music[0]) ||
            (k==AP_PICTURES && content->picture[0]) || (k==AP_RUN && content->inf.open[0])) row++;
    }
    return row;
}
static void select_action(int action)
{
    int w=window(); assert(w>=0); struct desk_box content=desk_content(&d.clients[w]);
    assert(desk_internal_click(&d,w,content.x+30,content.y+58+action_row(action)*24+5));
    assert(d.sh.autoplay.selected==action);
}
static void select_action_keyboard(int action)
{
    assert(window()>=0 && desk_autoplay_enabled(&d,action));
    /* The integrated dialog compacts unavailable actions. Navigate its
     * enabled choices rather than assuming action == painted row. */
    for (unsigned i=0;d.sh.autoplay.selected!=action && i<AP_CHOICES;i++) key(DU_KEY_DOWN);
    assert(d.sh.autoplay.selected==action);
}
static void render(void)
{
    int w=window(); assert(w>=0); struct desk_box full={0,0,640,480};
    desk_internal_paint(&d,w,desk_content(&d.clients[w]),full);
}
struct probe_fixture { unsigned root, sub, emitted, lists; long delay; const char *directory; pthread_t frame; int worker; };
static uint64_t probe_clock(void)
{ struct timespec t; assert(!clock_gettime(CLOCK_MONOTONIC,&t)); return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec; }
static void probe_delay(struct probe_fixture *f)
{ if (f->delay) { struct timespec pause={0,f->delay}; nanosleep(&pause,NULL); } }
static int probe_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    struct probe_fixture *f=ctx; assert(flags==FM_LIST_NAMES_ONLY);
    if (f->worker) assert(!pthread_equal(pthread_self(),f->frame));
    f->lists++; probe_delay(f);
    unsigned count=!strcmp(path,"/mnt/e") ? f->root : f->sub;
    struct fm_meta meta={.type=FM_FILE,.size=100};
    for (unsigned i=0;i<count;i++) {
        char name[64]; snprintf(name,sizeof(name),"extensionless%u",i);
        meta.type=FM_FILE;
        if (!i && f->directory && !strcmp(path,"/mnt/e")) { snprintf(name,sizeof(name),"%s",f->directory); meta.type=FM_DIR; }
        else if (!i) snprintf(name,sizeof(name),"tune.wav");
        probe_delay(f); f->emitted++;
        int e=emit(name,&meta,arg); if (e) return e;
    }
    return 0;
}
static void probe_phase(void *ctx,const char *name) { *(const char **)ctx=name; }
static int budget_preference(struct desktop *desk,const char *id,const char *label,int action)
{ (void)desk; (void)id; (void)label; (void)action; assert(!"budget fallback must ask instead of reading/using a saved choice"); return AP_NOTHING; }
static void test_probe_budgets(void)
{
    struct probe_fixture fixture={.root=300};
    struct fm_vfs fs={.ctx=&fixture,.list=probe_list};
    struct ap_content content;
    assert(!ap_probe(&fs,4,&content));
    assert(content.budget && !strcmp(content.budget,"root") && content.entries==256 && fixture.emitted==256);
    assert(!content.music[0] && !content.picture[0] && !content.run_kind && !content.sniffed);
    struct ap_workspace *workspace=ap_workspace_create(); assert(workspace);
    const char *phase=NULL; ap_workspace_observe(workspace,probe_phase,&phase);
    fixture=(struct probe_fixture){.root=1,.sub=100,.directory="Music"};
    assert(!ap_probe_workspace(&fs,4,&content,workspace));
    assert(!strcmp(content.budget,"music") && content.entries==65 && fixture.emitted==65);
    assert(!strcmp(phase,"media-scan:music") && !content.music[0]);
    fixture=(struct probe_fixture){.root=1,.sub=100,.directory="Pictures"};
    assert(!ap_probe_workspace(&fs,4,&content,workspace));
    assert(!strcmp(content.budget,"pictures") && content.entries==65 && !strcmp(phase,"media-scan:pictures"));
    free(workspace);
    /* Every fake call/entry costs a slow-stick command. No stat or automatic
     * ELF sniff callback is provided: cheap discovery must never request it. */
    static struct desktop slow;
    desk_init(&slow,&fake_ops,640,480); desk_shell_enable(&slow); slow.presents=1;
    fixture=(struct probe_fixture){.root=300,.delay=25000000,.frame=pthread_self(),.worker=1};
    slow.autoplay_fs=&fs; slow.autoplay_preference=budget_preference; assert(!desk_autoplay_prepare(&slow));
    struct ciuki_media_volume media[26]={{0}};
    media[4]=(struct ciuki_media_volume){.drive=4,.flags=CIUKI_MEDIA_REMOVABLE,.generation=99};
    strcpy(media[4].id,"fat-deadbeef-1234");
    uint64_t begin=probe_clock(); desk_autoplay_update(&slow,media);
    while (!slow.sh.autoplay.open) {
        desk_autoplay_service(&slow); assert(probe_clock()-begin<3000000000ull);
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    uint64_t elapsed=probe_clock()-begin;
    assert(!strcmp(slow.sh.autoplay.content.budget,"time") && slow.sh.autoplay.content.entries<=256);
    assert(desk_autoplay_enabled(&slow,AP_FOLDER) && desk_autoplay_enabled(&slow,AP_NOTHING));
    assert(!desk_autoplay_enabled(&slow,AP_MUSIC) && !desk_autoplay_enabled(&slow,AP_PICTURES) && !desk_autoplay_enabled(&slow,AP_RUN));
    for (int i=0;i<DESK_CLIENTS;i++) if (slow.clients[i].internal) desk_drop_client(&slow,i);
    desk_autoplay_stop(&slow); desk_render_release(&slow); sh_icons_free(&slow); free(slow.sh.autoplay.workspace);
    printf("PASS F2-79 probe: root=256 sub=64 sniff<=8, generic fallback, phases; slow popup_ms=%llu entries=%u\n",
        (unsigned long long)(elapsed/1000000ull),slow.sh.autoplay.content.entries);
}
/* fx-acc-autoplay: desk_w32_poll marks LOGON-server transports as awaiting
 * a remote first frame. A retained/hidden client must not block every later
 * insertion. Exercise the real mailbox, probe, dialog and profile hive. */
static void test_session_launch_feedback(void)
{
    const char *base=registry_dir;
    char profiles[2][512];
    for (unsigned i=0;i<2;i++) {
        assert(snprintf(profiles[i],sizeof(profiles[i]),"%s/profile%u",base,i)>0);
        assert(!mkdir(profiles[i],0700));
    }
    fake_tree_reset();
    assert(fake_create("/mnt",FM_DIR)>=0 && fake_create("/mnt/d",FM_DIR)>=0);
    file("/mnt/d/one.txt","one"); file("/mnt/d/two.txt","two"); file("/mnt/d/three.txt","three");
    for (unsigned session=0;session<3;session++) {
        registry_dir=profiles[session==2];
        fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
        d.logon_session=1; d.presents=1;
        d.autoplay_fs=&fake_vfs; d.autoplay_preference=preference;
        assert(!desk_autoplay_prepare(&d));
        fake_channel(60); int slot=desk_add_client(&d,60); assert(slot>=0);
        struct desk_client *c=&d.clients[slot];
        c->pid=701; c->launch_feedback_remote=session!=2; c->launched_ns=1000000000ull;
        c->awaiting_frame=session!=1; c->launch_frame_pending=session==1;
        struct ciuki_media_volume media[26]={0};
        media[3]=(struct ciuki_media_volume){.version=CIUKI_MEDIA_VERSION,.size=sizeof(media[3]),
            .drive=3,.flags=CIUKI_MEDIA_OPTICAL,.generation=42};
        strcpy(media[3].id,"iso-1234"); strcpy(media[3].label,"CIUKI_STD");
        d.now_ns=c->launched_ns+5000000000ull-1;
        desk_autoplay_update(&d,media); desk_autoplay_service(&d);
        /* fx-animfluid round 4: the starting program holds the prompt, not
         * the worker's probe of the disc, which runs meanwhile. */
        assert(!d.sh.autoplay.waiting && d.sh.autoplay.phase==AP_PROBING && !d.sh.autoplay.open);
        /* Actual input ownership still holds the prompt (a shell dialog). */
        assert(desk_internal_open(&d,DESK_INTERNAL_RUN)>=0);
        autoplay_drain(&d); desk_autoplay_service(&d);
        assert(d.sh.autoplay.phase==AP_READY && !d.sh.autoplay.open && d.sh.autoplay.content.entries==3);
        assert(d.sh.autoplay.held && !strcmp(d.sh.autoplay.held,"shell-window"));
        /* fx-animfluid round 5: the starting program (still inside its 5 s
         * launch feedback) does not: the prompt opens once Run closes. */
        key(DU_KEY_ESC);
        autoplay_drain(&d);
        assert(!d.sh.autoplay.waiting && d.sh.autoplay.content.entries==3);
        assert(d.sh.autoplay.open==(session!=1));
        assert(c->awaiting_frame || c->launch_frame_pending); /* no fabricated frame */
        if (session==0) {
            select_action(AP_NOTHING); key(DU_KEY_SPACE); key(DU_KEY_ENTER);
            autoplay_drain(&d);
            assert(ap_preference_get(registry_dir,"iso-1234")==AP_NOTHING);
        } else if (session==2) {
            assert(ap_preference_get(registry_dir,"iso-1234")==-1);
            key(DU_KEY_ESC);
        }
        for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
        desk_autoplay_stop(&d); desk_render_release(&d);
        sh_icons_free(&d); free(d.sh.autoplay.workspace);
        assert(!fake_live()); fake_assert_clean();
    }
    registry_dir=base;
    puts("PASS fx-acc-autoplay: remote/native launch flags never hold the prompt (fx-animfluid round 5), Run retains input, logoff/new logon, per-user choices, CD probe entries=3");
}
/* e8ea717e: the first disc's Files window survives a late CD Player dialog.
 * A successful mount/eject/reinsert must still reach the real probe mailbox
 * and prompt, even though ordinary application focus never returns to -1. */
static void test_second_cd_autoplay(void)
{
    fake_reset(); fake_tree_reset(); memset(volumes,0,sizeof(volumes));
    desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d); d.presents=1;
    d.autoplay_fs=&fake_vfs; d.autoplay_preference=preference; d.launch=launch;
    assert(!desk_autoplay_prepare(&d));
    strcpy(d.programs[0].name,"files"); strcpy(d.programs[0].path,"/Programs/files"); d.program_count=1;
    assert(fake_create("/mnt",FM_DIR)>=0 && fake_create("/mnt/d",FM_DIR)>=0);
    file("/mnt/d/one.txt","one"); file("/mnt/d/two.txt","two"); file("/mnt/d/three.txt","three");
    mounted(3,3,"iso-acc2-std","CIUKI_STD",CIUKI_MEDIA_OPTICAL);
    assert(d.sh.autoplay.open && d.sh.autoplay.content.entries==3);
    unsigned before=launches;
    key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(launches==before+1 && !strcmp(argument,"/mnt/d"));
    fake_channel(60); int files=desk_add_client(&d,60); assert(files>=0);
    struct desk_client *c=&d.clients[files];
    c->window=1; c->window_id=++d.next_window_id; c->pid=11; c->program=1;
    strcpy(c->application,"files"); c->frame=desk_frame(320,200,10,50);
    c->launched_ns=1000000000ull; d.now_ns=10000000000ull;
    desk_focus(&d,files);
    eject(3);
    assert(d.focus==files && !d.sh.autoplay.seen[3] && !d.sh.autoplay.waiting && d.sh.autoplay.phase==AP_IDLE);
    for (unsigned generation=5;generation<=9;generation+=2) {
        /* Both native and Win32 windows have ordinary focus. Retained launch
         * feedback older than five seconds must not extend that ownership. */
        c->dosbox=generation==9;
        c->launch_feedback_remote=generation==7; c->launch_frame_pending=1;
        mounted(3,generation,"iso-acc2-vs0","CIUKI_VS0",CIUKI_MEDIA_OPTICAL);
        assert(d.sh.autoplay.open && !d.sh.autoplay.waiting);
        assert(d.sh.autoplay.active.generation==generation && d.sh.autoplay.content.entries==3);
        assert(d.focus==files && c->channel==60 && c->window);
        int prompt=window(); assert(prompt>=0 && d.clients[prompt].tray_flash && !d.clients[prompt].flash && !d.clients[prompt].owner_id);
        assert(d.clients[prompt].order<c->order);
        desk_autoplay_update(&d,volumes); autoplay_drain(&d);
        assert(d.sh.autoplay.open && d.sh.autoplay.active.generation==generation);
        /* Only the user activates the newly arrived background prompt. */
        struct desk_box button=desk_task_button(&d,prompt);
        d.mouse_x=button.x+button.w/2; d.mouse_y=button.y+button.h/2;
        struct ciuki_input_event click={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
        desk_input(&d,&click); click.value=0; desk_input(&d,&click);
        assert(d.focus==prompt && !d.clients[prompt].flash && !d.clients[prompt].tray_flash && !d.clients[prompt].notice_flash_ns);
        if (generation!=7) key(DU_KEY_ESC);
        else {
            key(DU_KEY_ENTER); desk_autoplay_service(&d);
            assert(d.sh.autoplay.phase==AP_LAUNCH_PENDING && d.focus==files);
            autoplay_drain(&d);
            assert(launches==before+2 && !strcmp(argument,"/mnt/d"));
        }
        assert(!d.sh.autoplay.open && d.focus==files);
        eject(3);
        assert(!d.sh.autoplay.seen[3] && !d.sh.autoplay.waiting && d.sh.autoplay.phase==AP_IDLE);
    }
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_autoplay_stop(&d); desk_render_release(&d);
    sh_icons_free(&d); free(d.sh.autoplay.workspace);
    assert(!fake_live()); fake_assert_clean();
    puts("PASS fx-acc2-cd: Files focus survives eject/reinsert, native/Win32 focus permits three-entry probes and prompts, selected action runs after focus returns to Files");
}
/* fx-animfluid round 4: a disc that is in the drive when the session starts
 * (the trial machine's drive D at every boot: prompt 1.1-1.8 s after the
 * desktop). The worker probes it as soon as the desktop knows the volume,
 * before the first presented frame; the prompt opens in the first turn after
 * that frame, its first-frame record counts from the frame (the earliest a
 * user can see it) and not from an unrelated key; "[desktop] autoplay
 * timing" says where the time went. A later arrival counts from its
 * observation. */
static void test_session_start(void)
{
    fake_reset(); fake_tree_reset(); memset(volumes,0,sizeof(volumes));
    desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.autoplay_fs=&fake_vfs; d.autoplay_preference=preference;
    assert(!desk_autoplay_prepare(&d) && !d.presents);
    assert(fake_create("/mnt",FM_DIR)>=0 && fake_create("/mnt/d",FM_DIR)>=0);
    file("/mnt/d/one.txt","one"); file("/mnt/d/two.txt","two"); file("/mnt/d/three.txt","three");
    d.now_ns=3000000000ull; d.last_input_ns=2900000000ull;   /* the logon's Enter key */
    volumes[3]=(struct ciuki_media_volume){.version=1,.size=96,.drive=3,.flags=CIUKI_MEDIA_OPTICAL,.generation=5};
    strcpy(volumes[3].id,"iso-session-start"); strcpy(volumes[3].label,"GAME");
    desk_autoplay_update(&d,volumes);
    assert(d.sh.autoplay.seen_ns[3]==3000000000ull && d.sh.autoplay.waiting==(1u<<3));
    desk_autoplay_service(&d);
    /* Before round 4 nothing happened until the first present. */
    assert(d.sh.autoplay.phase==AP_PROBING && !d.sh.autoplay.waiting && !d.sh.autoplay.open);
    assert(d.sh.autoplay.submit_ns==3000000000ull && d.sh.autoplay.event_ns==3000000000ull);
    autoplay_drain(&d); d.now_ns=3400000000ull; desk_autoplay_service(&d);
    assert(d.sh.autoplay.phase==AP_READY && !d.sh.autoplay.open && d.sh.autoplay.content.entries==3);
    assert(!strcmp(d.sh.autoplay.held,"first-frame") && !d.sh.autoplay.visible_ns && window()<0);
    d.now_ns=5000000000ull; d.presents=1;                    /* the desktop's first frame */
    desk_autoplay_service(&d);
    assert(d.sh.autoplay.open && d.sh.autoplay.visible_ns==5000000000ull);
    int prompt=window(); assert(prompt>=0);
    /* Counted from the frame that made the desktop visible: 0 ms to the window. */
    assert(d.clients[prompt].launch_input_ns==5000000000ull && d.clients[prompt].launched_ns==5000000000ull);
    key(DU_KEY_ESC); assert(!d.sh.autoplay.open);
    /* A disc inserted later: counted from its observation, whatever was typed before. */
    memset(&volumes[3],0,sizeof(volumes[3])); desk_autoplay_update(&d,volumes); autoplay_drain(&d);
    d.now_ns=9000000000ull; d.last_input_ns=8000000000ull;
    volumes[3]=(struct ciuki_media_volume){.version=1,.size=96,.drive=3,.flags=CIUKI_MEDIA_OPTICAL,.generation=6};
    strcpy(volumes[3].id,"iso-session-start"); strcpy(volumes[3].label,"GAME");
    desk_autoplay_update(&d,volumes); desk_autoplay_service(&d);
    assert(d.sh.autoplay.phase==AP_PROBING);
    d.now_ns=9120000000ull; autoplay_drain(&d);            /* the probe's result arrives 120 ms later */
    assert(d.sh.autoplay.open);
    prompt=window(); assert(prompt>=0);
    assert(d.clients[prompt].launch_input_ns==9000000000ull && d.clients[prompt].launched_ns==9120000000ull);
    key(DU_KEY_ESC);
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_autoplay_stop(&d); desk_render_release(&d);
    sh_icons_free(&d); free(d.sh.autoplay.workspace);
    assert(!fake_live()); fake_assert_clean();
    puts("PASS fx-animfluid autoplay: probe before the first frame, prompt in the first turn after it (0 ms), later arrival counted from its observation");
}
static void test_remembered_fullscreen(void)
{
    fake_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.presents=1; d.autoplay_fs=&fake_vfs; d.launch=launch;
    const char *programs[]={"files","music","viewer","dosbox"};
    for (unsigned i=0;i<4;i++) snprintf(d.programs[i].name,64,"%s",programs[i]);
    d.program_count=4; assert(!desk_autoplay_prepare(&d));
    struct desk_autoplay *a=&d.sh.autoplay;
    for (unsigned exclusive=0;exclusive<2;exclusive++) for (int action=0;action<AP_NOTHING;action++) {
        unsigned before=launches;
        a->phase=AP_READY; a->saved=action; a->always=0; a->active.drive=4;
        a->active.generation=a->seen[4]=78; a->content.run_kind=1;
        strcpy(a->content.root,"/mnt/e"); strcpy(a->content.music,"/mnt/e/Music");
        strcpy(a->content.picture,"/mnt/e/Pictures"); strcpy(a->content.command,"E:\\GAME.EXE");
        d.sh.lowres.memory.fullscreen=!exclusive; d.v3_lease_state=exclusive;
        desk_autoplay_service(&d); assert(a->phase==AP_READY && !a->open && launches==before);
        assert(!desk_autoplay_launch(&d) && launches==before);
        d.sh.lowres.memory.fullscreen=d.v3_lease_state=0;
        desk_autoplay_service(&d); assert(a->phase==AP_LAUNCH_PENDING && a->selected==action);
        /* Fullscreen may begin after selection, before the deferred launch. */
        d.sh.lowres.memory.fullscreen=!exclusive; d.v3_lease_state=exclusive;
        assert(!desk_autoplay_launch(&d) && a->phase==AP_LAUNCH_PENDING && launches==before);
        d.sh.lowres.memory.fullscreen=d.v3_lease_state=0;
        assert(desk_autoplay_launch(&d)==100 && launches==before+1 && a->phase==AP_IDLE);
    }
    desk_autoplay_stop(&d); desk_render_release(&d); sh_icons_free(&d); free(d.sh.autoplay.workspace);
    assert(!fake_live()); fake_assert_clean();
    puts("PASS fx-lowdisk remembered AutoPlay: all launch actions stay pending across DOS fullscreen and exclusive display, then resume exactly once");
}

/* Metadata is produced by /dev/media and the exact desktop drive sweep in
 * the ISO kernel fixture, rather than manufactured volume records. */
static void test_image_session_snapshots(void)
{
    const char *path=getenv("CIUKI_TEST_MEDIA_SNAPSHOT"); if (!path) return;
    struct ciuki_media_volume snapshots[2][26]; FILE *in=fopen(path,"rb");
    assert(in && fread(snapshots,sizeof(snapshots),1,in)==1 && !fclose(in));
    for (unsigned session=0;session<2;session++) {
        fake_reset(); fake_tree_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d); d.presents=1;
        d.autoplay_fs=&fake_vfs; d.launch=launch; assert(!desk_autoplay_prepare(&d));
        assert(fake_create("/mnt",FM_DIR)>=0 && fake_create("/mnt/d",FM_DIR)>=0 && fake_create("/mnt/z",FM_DIR)>=0);
        file("/mnt/d/HELLO.TXT","authored data"); file("/mnt/z/HELLO.TXT","authored data");
        desk_autoplay_update(&d,snapshots[session]); autoplay_drain(&d);
        assert(d.sh.autoplay.open && desk_autoplay_enabled(&d,AP_FOLDER));
        key(DU_KEY_ESC); autoplay_drain(&d);
        assert(d.sh.autoplay.open && desk_autoplay_enabled(&d,AP_FOLDER));
        key(DU_KEY_ESC); autoplay_drain(&d);
        desk_autoplay_update(&d,snapshots[session]); autoplay_drain(&d); assert(!d.sh.autoplay.open);
        for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
        desk_autoplay_stop(&d); desk_render_release(&d); sh_icons_free(&d); free(d.sh.autoplay.workspace);
        assert(!fake_live()); fake_assert_clean();
    }
    puts("PASS isomount AutoPlay: production two-session sweeps prompt both virtual and physical CDs once");
}
int main(int argc,char **argv)
{
    assert(argc==2); registry_dir=argv[1];
    fake_reset(); fake_tree_reset(); desk_init(&d,&fake_ops,640,480); desk_shell_enable(&d);
    d.pixels=calloc(640*480,4); assert(d.pixels);
    d.autoplay_fs=&fake_vfs; d.autoplay_preference=preference; d.media_sound=sound; d.launch=launch;
    assert(!desk_autoplay_prepare(&d));
    assert(!desk_redraw(&d) && d.presents);
    const char *programs[]={"files","music","viewer","dosbox"};
    for (unsigned i=0;i<4;i++) { snprintf(d.programs[i].name,64,"%s",programs[i]); snprintf(d.programs[i].path,DESK_ARG_MAX+1,"/Programs/%s",programs[i]); }
    d.program_count=4;
    assert(fake_create("/mnt",FM_DIR)>=0);
    assert(fake_create("/mnt/e",FM_DIR)>=0); assert(fake_create("/mnt/e/Music",FM_DIR)>=0);
    file("/mnt/e/Music/tune.MP3","audio");
    mounted(4,10,"fat-12345678-1234","MIXTAPE",CIUKI_MEDIA_REMOVABLE);
    assert(d.sh.autoplay.open && !strcmp(d.sh.autoplay.content.music,"/mnt/e/Music"));
    assert(desk_autoplay_enabled(&d,AP_MUSIC) && !desk_autoplay_enabled(&d,AP_PICTURES)); render();
    desk_autoplay_update(&d,volumes); autoplay_drain(&d); assert(connected==1 && !launches);
    select_action_keyboard(AP_MUSIC); key(DU_KEY_SPACE); key(DU_KEY_ENTER); desk_autoplay_service(&d);
    assert(!launches && d.sh.autoplay.phase==AP_LAUNCH_PENDING); autoplay_drain(&d);
    assert(!d.sh.autoplay.open && launches==1 && !strcmp(program,"music") && !strcmp(argument,"/mnt/e/Music"));
    assert(ap_preference_get(registry_dir,"fat-12345678-1234")==AP_MUSIC);
    eject(4); mounted(4,11,"fat-12345678-1234","MIXTAPE",CIUKI_MEDIA_REMOVABLE);
    assert(!d.sh.autoplay.open && launches==2); eject(4);
    /* Same volume gets a new letter; preferences use identity, not letter/generation. */
    assert(fake_create("/mnt/f",FM_DIR)>=0); file("/mnt/f/song.wav","audio");
    mounted(5,12,"fat-12345678-1234","MIXTAPE",CIUKI_MEDIA_REMOVABLE);
    assert(!d.sh.autoplay.open && launches==3 && !strcmp(argument,"/mnt/f")); eject(5);
    assert(fake_create("/mnt/d",FM_DIR)>=0); assert(fake_create("/mnt/d/SETUP",FM_DIR)>=0);
    file("/mnt/d/AUTORUN.INF","; CD\r\n[AuToRuN]\r\nlabel=Ciuki Games\r\nicon=disc.ico\r\nopen=SETUP\\INSTALL.COM /S\r\n[other]\r\nopen=bad.exe\r\n");
    file("/mnt/d/SETUP/INSTALL.COM","dos");
    mounted(3,20,"iso-1234567890123456","GAMES",CIUKI_MEDIA_OPTICAL);
    assert(d.sh.autoplay.open && d.sh.autoplay.content.run_kind==1);
    struct ap_inf quoted;
    const char *quoted_text="[autorun]\nopen=\"SETUP\\INSTALL.COM\" /S\nlabel=\"Ciuki Games\"\n";
    assert(!ap_parse(&quoted,quoted_text,strlen(quoted_text)) && !strcmp(quoted.open,"\"SETUP\\INSTALL.COM\" /S") && !strcmp(quoted.label,"Ciuki Games"));
    const char *period_inf="[ AutoRun ] ; period mastering tool\rOPEN=SETUP.COM /S\runknown=\001\377\rlabel=Caf\xc3\xa9\ricon=disc.ico\r";
    assert(!ap_parse(&quoted,period_inf,strlen(period_inf)));
    assert(!strcmp(quoted.open,"SETUP.COM /S") && !strcmp(quoted.label,"Caf\xc3\xa9") && !strcmp(quoted.icon,"disc.ico"));
    char long_inf[1200];
    strcpy(long_inf,"[autorun]\nopen=SETUP.COM\n"); size_t used=strlen(long_inf);
    memset(long_inf+used,'x',1000); used+=1000;
    strcpy(long_inf+used,"\nicon=disc.ico\nlabel=Games\n");
    assert(!ap_parse(&quoted,long_inf,strlen(long_inf)) && !strcmp(quoted.open,"SETUP.COM") && !strcmp(quoted.icon,"disc.ico"));
    long_inf[strlen("[autorun]\nopen=SETUP.COM\n")]='[';
    assert(!ap_parse(&quoted,long_inf,strlen(long_inf)) && !strcmp(quoted.open,"SETUP.COM") && !quoted.icon[0]);
    const char *utf8_edge="[autorun]\nlabel=1234567890123456789012345678901\xc3\xa9\n";
    assert(!ap_parse(&quoted,utf8_edge,strlen(utf8_edge)) && strlen(quoted.label)==31);
    assert(!strcmp(d.sh.autoplay.content.inf.label,"Ciuki Games") && !strcmp(d.sh.autoplay.content.inf.icon,"disc.ico"));
    char label[33]; assert(!ap_drive_label(&fake_vfs,3,label) && !strcmp(label,"Ciuki Games")); render();
    select_action(AP_RUN); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(launches==4 && !strcmp(program,"dosbox") && !strcmp(argument,"D:\\SETUP\\INSTALL.COM /S")); eject(3);
    assert(fake_create("/mnt/g",FM_DIR)>=0); assert(fake_create("/mnt/g/Pictures",FM_DIR)>=0);
    file("/mnt/g/Pictures/ciuki.PNG","picture");
    mounted(6,30,"fat-87654321-1234","PHOTOS",CIUKI_MEDIA_REMOVABLE);
    assert(desk_autoplay_enabled(&d,AP_PICTURES)); select_action(AP_PICTURES); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(launches==5 && !strcmp(program,"viewer") && !strcmp(argument,"/mnt/g/Pictures/ciuki.PNG")); eject(6);
    /* Eject cancels a pending confirmation without launching or saving it. */
    mounted(6,31,"fat-87654321-1234","PHOTOS",CIUKI_MEDIA_REMOVABLE);
    key(DU_KEY_SPACE); key(DU_KEY_ENTER); eject(6);
    assert(window()<0 && !d.sh.autoplay.open && launches==5 && ap_preference_get(registry_dir,"fat-87654321-1234")==-1);
    /* Replacement media on the same letter dismisses the previous dialog. */
    mounted(6,32,"fat-87654321-1234","PHOTOS",CIUKI_MEDIA_REMOVABLE);
    mounted(6,33,"fat-87654322-1234","NEW PHOTOS",CIUKI_MEDIA_REMOVABLE);
    assert(d.sh.autoplay.active.generation==33 && d.sh.autoplay.open); key(DU_KEY_ESC); assert(!d.sh.autoplay.open); eject(6);
    /* fx-autorun: a Windows (PE) open= program is offered first and selected,
     * starts from the disc root through the launch worker, and its "always"
     * choice is saved only once the worker reports the program started. */
    d.v3_launch=windows_launch;
    int exe=fake_file("/mnt/d/AUTORUN.EXE",256,0); assert(exe>=0); exe_header(exe,256,128,"PE\0\0",0);
    file("/mnt/d/AUTORUN.INF","[autorun]\r\nOPEN=AUTORUN.EXE /lang=en\r\nICON=VALVE.ICO\r\n");
    mounted(3,21,"iso-2345678901234567","WINDOWS",CIUKI_MEDIA_OPTICAL);
    assert(d.sh.autoplay.open && d.sh.autoplay.content.run_kind==2 && d.sh.autoplay.content.exe_kind==DESK_EXE_WIN32);
    assert(desk_autoplay_enabled(&d,AP_RUN) && d.sh.autoplay.selected==AP_RUN); render();
    char run[100]; assert(!strcmp(desk_autoplay_label(&d,AP_RUN,run,sizeof(run)),"Run AUTORUN.EXE"));
    key(DU_KEY_SPACE); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(windows_launches==1 && launches==5 && d.sh.autoplay.phase==AP_LAUNCHING && !d.launch_request.origin);
    assert(!strcmp(queued.target,"/mnt/d/AUTORUN.EXE") && !strcmp(queued.arguments,"/lang=en") && !strcmp(queued.directory,"/mnt/d") && queued.show==1);
    assert(ap_preference_get(registry_dir,"iso-2345678901234567")==-1);
    mounted(4,90,"fat-0000000a-1234","QUEUED",CIUKI_MEDIA_REMOVABLE);
    assert(!d.sh.autoplay.open && d.sh.autoplay.waiting==(1u<<4)); /* arrivals wait for the launch result */
    desk_autoplay_completed(&d,4242); autoplay_drain(&d);
    assert(ap_preference_get(registry_dir,"iso-2345678901234567")==AP_RUN);
    autoplay_drain(&d); assert(d.sh.autoplay.open && d.sh.autoplay.active.drive==4); key(DU_KEY_ESC); eject(4); eject(3);
    mounted(3,22,"iso-2345678901234567","WINDOWS",CIUKI_MEDIA_OPTICAL);
    assert(!d.sh.autoplay.open && windows_launches==2 && d.sh.autoplay.phase==AP_LAUNCHING);
    desk_autoplay_completed(&d,4243); autoplay_drain(&d); eject(3);
    assert(!ap_preference_forget(registry_dir,"iso-2345678901234567"));
    /* An InstallShield 5 NE stub (16-bit Windows) also goes to the Win32
     * personality; a refusal (-ENOEXEC) is the kernel's dialog, not AutoPlay's,
     * and is never remembered. The header lies past the 4 KiB sniff. */
    int stub=fake_file("/mnt/d/SETUP.EXE",9000,0); assert(stub>=0); exe_header(stub,9000,8192,"NE",2);
    file("/mnt/d/AUTORUN.INF","[autorun]\nopen=SETUP.EXE\n");
    mounted(3,23,"iso-3456789012345678","IS5",CIUKI_MEDIA_OPTICAL);
    assert(d.sh.autoplay.content.run_kind==2 && d.sh.autoplay.content.exe_kind==DESK_EXE_WIN16 && d.sh.autoplay.selected==AP_RUN);
    key(DU_KEY_SPACE); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(windows_launches==3 && !strcmp(queued.target,"/mnt/d/SETUP.EXE") && !queued.arguments[0] && !strcmp(queued.directory,"/mnt/d"));
    d.sh.message_text[0]=0; desk_autoplay_completed(&d,-ENOEXEC); autoplay_drain(&d);
    assert(!d.sh.message_text[0] && ap_preference_get(registry_dir,"iso-3456789012345678")==-1);
    /* Any other failure is reported in words by AutoPlay. */
    mounted(3,24,"iso-3456789012345678","IS5",CIUKI_MEDIA_OPTICAL); key(DU_KEY_ENTER); autoplay_drain(&d);
    desk_autoplay_completed(&d,-EAGAIN); autoplay_drain(&d);
    assert(strstr(d.sh.message_text,"SETUP.EXE could not be started.") && strstr(d.sh.message_text,"(error 11)"));
    key(DU_KEY_ESC); eject(3);
    windows_result=-EBUSY; mounted(3,25,"iso-3456789012345678","IS5",CIUKI_MEDIA_OPTICAL); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(d.sh.autoplay.phase==AP_IDLE && strstr(d.sh.message_text,"SETUP.EXE could not be started.") && strstr(d.sh.message_text,"(error 16)"));
    windows_result=0; key(DU_KEY_ESC); eject(3);
    /* A program the disc does not have stays visible, disabled, with its reason. */
    file("/mnt/d/AUTORUN.INF","[autorun]\nopen=MISSING.EXE\n");
    mounted(3,26,"iso-4567890123456789","MISSING",CIUKI_MEDIA_OPTICAL);
    assert(d.sh.autoplay.open && d.sh.autoplay.content.run_kind==3 && !desk_autoplay_enabled(&d,AP_RUN) && d.sh.autoplay.selected==AP_FOLDER);
    assert(!strcmp(desk_autoplay_label(&d,AP_RUN,run,sizeof(run)),"Run MISSING.EXE (not found)")); render();
    int w=window(); struct desk_box content=desk_content(&d.clients[w]);
    assert(desk_internal_click(&d,w,content.x+30,content.y+58+action_row(AP_RUN)*24+5)); assert(d.sh.autoplay.selected==AP_FOLDER);
    select_action(AP_NOTHING); key(DU_KEY_SPACE); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(launches==5 && windows_launches==5 && ap_preference_get(registry_dir,"iso-4567890123456789")==AP_NOTHING); eject(3);
    mounted(3,27,"iso-4567890123456789","MISSING",CIUKI_MEDIA_OPTICAL); assert(!d.sh.autoplay.open && launches==5); eject(3);
    /* Shift held while the disc arrives skips AutoPlay for that insertion. */
    d.sh.modifiers|=DU_SHIFT; mounted(3,28,"iso-2345678901234567","WINDOWS",CIUKI_MEDIA_OPTICAL);
    assert(!d.sh.autoplay.open && !d.sh.autoplay.waiting && windows_launches==5);
    d.sh.modifiers&=~(unsigned)DU_SHIFT; autoplay_drain(&d); assert(!d.sh.autoplay.open); eject(3);
    /* ... and also when it is held as the probe completes. */
    volumes[3]=(struct ciuki_media_volume){.version=1,.size=96,.drive=3,.flags=CIUKI_MEDIA_OPTICAL,.generation=29};
    strcpy(volumes[3].id,"iso-2345678901234567"); desk_autoplay_update(&d,volumes);
    d.sh.modifiers|=DU_SHIFT; autoplay_drain(&d); autoplay_drain(&d); d.sh.modifiers&=~(unsigned)DU_SHIFT;
    assert(!d.sh.autoplay.open && windows_launches==5 && !d.sh.autoplay.waiting); eject(3);
    /* LE (DOS/4GW-class) programs are MS-DOS programs: typed into the DOS Box. */
    int le=fake_file("/mnt/d/GAME.EXE",256,0); assert(le>=0); exe_header(le,256,128,"LE",0);
    file("/mnt/d/AUTORUN.INF","[autorun]\nopen=GAME.EXE -nosound\n");
    struct ap_content le_probe; assert(!ap_probe(&fake_vfs,3,&le_probe));
    assert(le_probe.run_kind==1 && le_probe.exe_kind==DESK_EXE_DOS && !strcmp(le_probe.command,"D:\\GAME.EXE -nosound"));
    /* An OS/2 NE (target OS 1) is not a Windows program either. */
    exe_header(stub,9000,8192,"NE",1); file("/mnt/d/AUTORUN.INF","[autorun]\nopen=SETUP.EXE\n");
    assert(!ap_probe(&fake_vfs,3,&le_probe) && le_probe.run_kind==1 && le_probe.exe_kind==DESK_EXE_DOS);
    /* My Computer's AutoPlay verb: the drive label and the same record. */
    exe_header(stub,9000,8192,"NE",2); file("/mnt/d/AUTORUN.INF","[autorun]\nlabel=Install\nopen=SETUP.EXE -s\n");
    struct ap_drive_info info; assert(!ap_drive_info(&fake_vfs,3,&info));
    assert(!strcmp(info.label,"Install") && info.run_kind==2 && info.exe_kind==DESK_EXE_WIN16);
    assert(!strcmp(info.record.target,"/mnt/d/SETUP.EXE") && !strcmp(info.record.arguments,"-s") && !strcmp(info.record.directory,"/mnt/d") && !strcmp(info.record.label,"Install"));
    file("/mnt/d/AUTORUN.INF","[autorun]\nlabel=Nothing\n"); assert(!ap_drive_info(&fake_vfs,3,&info) && !info.run_kind && !strcmp(info.label,"Nothing"));
    file("/mnt/d/AUTORUN.INF","[autorun]\nopen=MISSING.EXE\n"); assert(!ap_drive_info(&fake_vfs,3,&info) && info.run_kind==3);
    /* Unavailable remembered action falls back to asking. Failed launches never save. */
    assert(!ap_preference_set(registry_dir,"fat-00000001-1234","Empty stick",AP_MUSIC));
    mounted(3,30,"fat-00000001-1234","EMPTY",CIUKI_MEDIA_REMOVABLE); assert(d.sh.autoplay.open);
    fail_launch=1; key(DU_KEY_SPACE); key(DU_KEY_ENTER); autoplay_drain(&d); fail_launch=0;
    assert(ap_preference_get(registry_dir,"fat-00000001-1234")==AP_MUSIC); eject(3);
    /* Simultaneous arrivals are queued, and an eject removes a queued item. */
    volumes[4]=(struct ciuki_media_volume){.drive=4,.flags=1,.generation=40};
    volumes[6]=(struct ciuki_media_volume){.drive=6,.flags=1,.generation=40};
    desk_autoplay_update(&d,volumes); autoplay_drain(&d);
    /* New media must not steal input from the failed-launch error dialog. */
    assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_MESSAGE && !d.sh.autoplay.open);
    /* fx-animfluid round 4: the first arrival is probed meanwhile (the worker's
     * disc reads need no input); its prompt and the second arrival wait. */
    assert(d.sh.autoplay.waiting==(1u<<6) && d.sh.autoplay.phase==AP_READY && d.sh.autoplay.active.drive==4);
    assert(d.sh.autoplay.held && !strcmp(d.sh.autoplay.held,"shell-window"));
    key(DU_KEY_ESC); autoplay_drain(&d); assert(d.sh.autoplay.active.drive==4);
    eject(6); key(DU_KEY_ESC); autoplay_drain(&d); assert(!d.sh.autoplay.open); eject(4);
    struct ap_inf inf;
    const char *invalid="[autorun]\nopen=../escape.com\n";
    file("/mnt/d/AUTORUN.INF",invalid); struct ap_content probe;
    assert(!ap_probe(&fake_vfs,3,&probe) && probe.run_kind==3 && !probe.command[0]);
    int tiny=fake_file("/mnt/d/SETUP/TINY.EXE",32,0); memset(fake_nodes[tiny].data,0,32); memcpy(fake_nodes[tiny].data,"MZ",2);
    file("/mnt/d/AUTORUN.INF","[autorun]\nopen=SETUP\\TINY.EXE\n");
    assert(!ap_probe(&fake_vfs,3,&probe) && probe.run_kind==1);
    file("/mnt/d/SETUP/WITH SPACE.COM","dos");
    file("/mnt/d/AUTORUN.INF","[autorun]\nopen=\"SETUP\\WITH SPACE.COM\" /S\n");
    assert(!ap_probe(&fake_vfs,3,&probe) && probe.run_kind==3 && !probe.command[0]);
    fake_countdown=1; mounted(3,31,"fat-00000002-1234","UNREADABLE",CIUKI_MEDIA_REMOVABLE);
    assert(d.sh.autoplay.open && desk_autoplay_enabled(&d,AP_FOLDER)); key(DU_KEY_ESC); eject(3);
    assert(ap_parse(&inf,"[autorun]\nopen=ok\0x",20)<0);
    char big[AP_INF_MAX+1]; memset(big,'x',sizeof(big)); assert(ap_parse(&inf,big,sizeof(big))<0);
    struct ap_preference choices[AP_PREFS]; assert(ap_preference_list(registry_dir,choices,AP_PREFS)==3);
    assert(!ap_preference_forget(registry_dir,"fat-12345678-1234")); assert(ap_preference_get(registry_dir,"fat-12345678-1234")==-1);
    assert(ap_preference_set(registry_dir,"bad\\id","Bad",0)<0);
    assert(connected>5 && disconnected>5);
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].internal) desk_drop_client(&d,i);
    memset(&d.sh.autoplay.content,0,sizeof(d.sh.autoplay.content));
    d.sh.autoplay.open=0; d.sh.autoplay.phase=AP_IDLE; d.sh.autoplay.waiting=0;
    d.focus=-1; d.sh.levels=0; d.sh.want_run[0]=0; d.action=-1;
    d.v3_launch=cd_launch;
    struct ciuki_media_cd_state cd[4]={0};
    cd[1]=(struct ciuki_media_cd_state){.version=1,.size=sizeof(cd[1]),.slot=1,.present=1,.state=CIUKI_CD_READY,.audio_ready=1,.generation=42,.drive=26};
    desk_autoplay_cd_update(&d,cd); autoplay_drain(&d); autoplay_drain(&d);
    assert(d.sh.autoplay.open && d.sh.autoplay.content.cd_audio);
    assert(desk_autoplay_enabled(&d,AP_MUSIC) && !desk_autoplay_enabled(&d,AP_FOLDER));
    char cd_label[100]; assert(!strcmp(desk_autoplay_label(&d,AP_MUSIC,cd_label,sizeof(cd_label)),"Play audio CD"));
    render(); select_action(AP_MUSIC); key(DU_KEY_ENTER); autoplay_drain(&d);
    assert(cd_launches==1);
    desk_autoplay_cd_update(&d,cd); autoplay_drain(&d); assert(!d.sh.autoplay.open);
    cd[1].generation=43; desk_autoplay_cd_update(&d,cd); autoplay_drain(&d); autoplay_drain(&d); assert(d.sh.autoplay.open);
    cd[1].state=CIUKI_CD_NO_MEDIUM; desk_autoplay_cd_update(&d,cd); autoplay_drain(&d);
    assert(!d.sh.autoplay.open && cd_launches==1);
    desk_autoplay_stop(&d); free(d.sh.autoplay.workspace); sh_icons_free(&d);   /* fx-redsd: the first desktop's icons */
    free(d.pixels); d.pixels=NULL; desk_render_release(&d); assert(!fake_live()); fake_assert_clean();
    test_probe_budgets();
    test_session_launch_feedback();
    test_second_cd_autoplay();
    test_session_start();
    test_remembered_fullscreen();
    test_image_session_snapshots();
    puts("PASS AutoPlay: mount music/CD/pictures, typed DOS launch, Windows PE and IS5 NE autoruns from the disc root (fx-autorun), refusal/failure wording, missing program, Shift skip, LE/OS2 as DOS, drive verb record, registry across letters, cancellation/eject/replacement/queue, sounds seam, bounded parser");
    return 0;
}
