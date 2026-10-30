/* SPDX-License-Identifier: MIT */
#define WM_NO_MAIN 1
#include "window_model_test.c"

static void episodes(void)
{
    struct lr_state s={0}; unsigned drive=0;
    const uint64_t capacity=512*LR_MIB, threshold=lr_disk_threshold(capacity);
    assert(threshold==capacity/10);
    assert(lr_disk_threshold(1024*LR_MIB)==1024*LR_MIB/20);
    assert(lr_disk_threshold(2048*LR_MIB)==2048*LR_MIB/40);
    assert(lr_disk_threshold(4096*LR_MIB)==4096*LR_MIB*12/1000);
    assert(lr_disk_threshold(8192*LR_MIB)==8192*LR_MIB*6/1000);
    assert(lr_disk_threshold(16384*LR_MIB)==16384*LR_MIB*3/1000);
    assert(lr_disk_threshold(32768*LR_MIB)==32768*LR_MIB*2/1000);
    assert(lr_disk_threshold(UINT64_MAX)==UINT64_MAX/1000);
    lr_disk_sample(&s,2,1,1,1,capacity,threshold); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,threshold-1);
    assert(lr_next(&s,0,0,0,&drive)==LR_NONE);
    assert(lr_next(&s,1,1,0,&drive)==LR_NONE);
    assert(lr_next(&s,1,0,1,&drive)==LR_NONE);
    assert(lr_next(&s,1,0,0,&drive)==LR_LOW_DISK && drive==2);
    s.disks[2].pending=0;
    for (unsigned i=0;i<100;i++) lr_disk_sample(&s,2,1,1,1,capacity,threshold+(i&1));
    assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,0); assert(s.disks[2].pending==LR_FULL_DISK);
    s.disks[2].pending=0;
    lr_disk_sample(&s,2,1,1,1,capacity,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,LR_MIB);
    lr_disk_sample(&s,2,1,1,1,capacity,0); assert(s.disks[2].pending==LR_FULL_DISK);
    lr_disk_sample(&s,2,1,1,1,capacity,threshold+threshold/10);
    assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,threshold-1); assert(lr_pending(&s));
    lr_disk_sample(&s,2,1,1,0,capacity,0);
    assert(lr_pending(&s) && lr_next(&s,1,0,0,&drive)==LR_NONE);
    lr_disk_sample(&s,2,1,1,1,capacity,threshold-1);
    assert(lr_next(&s,1,0,0,&drive)==LR_LOW_DISK);
    lr_disk_sample(&s,2,1,0,1,capacity,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,0,capacity,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,0,0); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,capacity+1); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,1,1,1,capacity,0);
    lr_disk_sample(&s,2,2,1,1,capacity,capacity); assert(!lr_pending(&s));
    lr_disk_sample(&s,2,2,1,1,capacity,0);
    lr_disk_sample(&s,2,2,1,1,capacity,2*LR_MIB);
    assert(lr_next(&s,1,0,0,&drive)==LR_LOW_DISK); /* full recovered before display */
    s.disks[2].pending=0; s.disks[2].low_shown=1;
    struct ciuki_resource_status m={.version=4,.size=sizeof(m),.low_pages=1024,.high_pages=2048,
        .commit_available_pages=4096,.pressure=1,.interactive=1};
    lr_memory_sample(&s,&m); assert(s.memory_pending && s.memory_active);
    assert(lr_next(&s,1,0,0,&drive)==LR_MEMORY);
    s.memory_pending=0;
    m.pressure=0; m.commit_available_pages=1500; lr_memory_sample(&s,&m);
    assert(s.memory_active && !s.memory_pending);
    m.commit_available_pages=1024; lr_memory_sample(&s,&m); assert(!s.memory_pending);
    m.commit_available_pages=2048; lr_memory_sample(&s,&m); assert(s.memory_active);
    m.commit_available_pages=2049; lr_memory_sample(&s,&m); assert(!s.memory_active);
    m.commit_available_pages=-1; lr_memory_sample(&s,&m); assert(s.memory_pending);
    m.commit_available_pages=4096; lr_memory_sample(&s,&m); assert(!s.memory_pending);
    struct ciuki_proc_record records[5]={0};
    for (unsigned i=0;i<5;i++) {
        records[i]=(struct ciuki_proc_record){.version=1,.size=sizeof(records[i]),.state=CIUKI_PROC_LIVE,
            .resident_pages=(i+1)*10,.pid=i+1};
        strcpy(records[i].name,"Program");
    }
    records[4].state=CIUKI_PROC_ZOMBIE;
    lr_largest(&s,records,5);
    assert(s.largest_count==3 && s.largest[0].resident_pages==40 && s.largest[2].resident_pages==20);
}
static unsigned sample_mode, volume_queries, space_queries;
static int sample_query(void *ctx,unsigned request,void *out,unsigned bytes)
{
    (void)ctx;
    if (request==MEDIA_GET_VOLUME) {
        struct ciuki_media_volume *v=out; volume_queries++;
        assert(bytes==sizeof(*v) && v->drive!=2 && !v->flags && !v->generation);
        if (sample_mode==3) return -EIO;
        v->flags=sample_mode==1 ? CIUKI_MEDIA_REMOVABLE : 0; return 0;
    }
    assert(request==MEDIA_GET_SPACE);
    struct ciuki_media_space *sp=out; space_queries++;
    assert(bytes==sizeof(*sp) && !sp->flags && !sp->cluster_bytes && !sp->free_clusters && !sp->total_clusters);
    if (sample_mode==3) return -EIO;
    sp->cluster_bytes=4096; sp->total_clusters=131072; sp->free_clusters=1;
    if (sample_mode==2) sp->flags=CIUKI_MEDIA_SPACE_COUNTING;
    if (sample_mode==4) sp->free_clusters=UINT32_MAX;
    fflush(stdout);
    return 0;
}
static void sampling(void)
{
    struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
    struct lr_disk_sample sp;
    lr_read_space(&sp,2,&state,sample_query,NULL);
    assert(sp.fixed && sp.valid && sp.capacity==512*LR_MIB && sp.available==4096 && !volume_queries);
    state.type[3]=CIUKI_MEDIA_OPTICAL;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    state.type[3]=CIUKI_MEDIA_USB;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    state.type[3]=0; sample_mode=1;
    lr_read_space(&sp,3,&state,sample_query,NULL); assert(!sp.fixed && space_queries==1);
    sample_mode=2; lr_read_space(&sp,2,&state,sample_query,NULL); assert(sp.fixed && !sp.valid);
    sample_mode=3; lr_read_space(&sp,2,&state,sample_query,NULL); assert(sp.fixed && !sp.valid);
    sample_mode=4; lr_read_space(&sp,2,&state,sample_query,NULL); assert(sp.fixed && !sp.valid);
}
static char cleanup_argument[32];
static int cleanup_launch(struct desktop *desktop,const struct desk_program *program)
{
    assert(!strcmp(program->name,"files"));
    snprintf(cleanup_argument,sizeof(cleanup_argument),"%s",desktop->launch_arg); return 4321;
}
static void delivery(unsigned mode)
{
    wm_begin(mode,1);
    struct lr_state *s=&d.sh.lowres;
    s->memory.interactive=1;
    lr_disk_sample(s,3,1,1,1,512*LR_MIB,LR_MIB);
    s->memory.fullscreen=1;
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active && !d.sh.confirm);
    s->memory.fullscreen=0; d.v3_lease_state=1;
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active);
    d.v3_lease_state=0; s->memory.interactive=0;
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active);
    s->memory.interactive=1;
    desk_shell_lowres_present(&d);
    assert(d.sh.notification.active && d.sh.confirm==SH_CONFIRM_CLEANUP && s->notice_drive==3);
    assert(strstr(d.sh.message_text,"Drive D:") && !s->disks[3].pending);
    wm_frame("low space balloon and Cleanup notice");
    /* Esc dismisses the balloon; Enter on the actionable notice launches Files. */
    tap(DU_KEY_ESC);
    d.launch=cleanup_launch; cleanup_argument[0]=0;
    tap(DU_KEY_ENTER);
    assert(!strcmp(cleanup_argument,"--cleanup=D"));
    assert(!d.sh.confirm);
    desk_shell_lowres_present(&d); assert(!d.sh.notification.active);
    wm_frame("Cleanup action queued");
    lr_disk_sample(s,2,1,1,1,512*LR_MIB,0);
    desk_shell_lowres_present(&d); assert(d.sh.confirm==SH_CONFIRM_CLEANUP);
    tap(DU_KEY_ESC);
    cleanup_argument[0]=0;
    struct desk_box content=desk_content(&d.clients[d.focus]);
    click(content.x+content.w-230,content.y+content.h-22,CIUKI_BUTTON_LEFT);
    assert(!strcmp(cleanup_argument,"--cleanup=C"));
    assert(!d.sh.confirm);
    s->memory=(struct ciuki_resource_status){.version=4,.size=sizeof(s->memory),.interactive=1,
        .low_pages=1024,.high_pages=2048,.commit_available_pages=-1};
    lr_memory_sample(s,&s->memory);
    s->largest_count=1; strcpy(s->largest[0].name,"Big Program"); s->largest[0].resident_pages=4096;
    d.saver_active=1; desk_shell_lowres_present(&d); assert(s->memory_pending);
    d.saver_active=0; desk_shell_lowres_present(&d);
    assert(!s->memory_pending && !strcmp(d.sh.message_title,"Out of memory"));
    assert(strstr(d.sh.message_text,"Big Program: 16384 KiB resident"));
    wm_frame("Out of memory with largest programs");
    tap(DU_KEY_ESC); tap(DU_KEY_ESC);
    lr_memory_sample(s,&s->memory); desk_shell_lowres_present(&d);
    assert(!d.sh.notification.active && !s->memory_pending);
    wm_end();
}
int main(void)
{
    (void)wm_rows; (void)wm_fuzz; (void)report;
    (void)command_redraw; (void)covered_scenario; (void)restack_scenario; (void)internal_scenario; (void)native_topmost_scenario; (void)fuzz;
    episodes(); sampling();
    for (unsigned m=0;m<WM_MODES;m++) delivery(m);
    puts("PASS ER-6 thresholds, hysteresis, episodes, deferral, largest programs and Cleanup action");
    fflush(stdout);
    return 0;
}
