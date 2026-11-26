/* Production settings_load + mouse worker, real file errors and a registry
 * transport boundary fake. Included only by the dedicated host fixture.
 * SPDX-License-Identifier: MIT */
static const uint32_t startup_mouse_values[4]={4,12,2,17};
static unsigned startup_mouse_reads;
uint32_t desk_w32_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    assert(!pthread_equal(pthread_self(),gate_main_thread));
    assert(n>=sizeof(struct w32r_request) && cap>=sizeof(struct w32r_reply)+12);
    const struct w32r_request *q=in;
    const char *path=(const char *)in+sizeof(*q),*name=path+q->path_bytes;
    struct w32r_reply r={.version=W32R_VERSION,.key=42}; char text[12];
    if(q->op==W32R_OPEN) assert(q->key==W32R_HKCU && !strcmp(path,"Control Panel\\Mouse"));
    else if(q->op==W32R_QUERY) {
        unsigned i=0; for(;i<4 && strcmp(name,desk_mouse_value_name(i));i++) {}
        assert(i<4 && q->key==42);
        r.type=1; r.data_bytes=(uint32_t)snprintf(text,sizeof(text),"%u",startup_mouse_values[i])+1;
        startup_mouse_reads++;
    } else assert(q->op==W32R_CLOSE); /* No import may overwrite an existing hive. */
    memcpy(out,&r,sizeof(r));
    if(r.data_bytes) memcpy((char *)out+sizeof(r),text,r.data_bytes);
    *used=sizeof(r)+r.data_bytes; return 0;
}
static void mouse_settings_startup_test(const char *root,int error)
{
    static struct desktop d; const struct desk_ops ops={0};
    desk_init(&d,&ops,800,600); cfg_defaults(&d.sh.cfg);
    strcpy(d.sh.profile.settings,"/profile/desktop.cfg"); user_worker.root=root;
    /* With a previously loaded snapshot, a missing file is an error too. */
    settings_snapshot_loaded=error==ENOENT;
    if(!error) {
        /* A successful configuration load ends old session-only input. */
        d.input_volatile_mask=UINT64_C(1)<<(DESK_INPUT_MOUSE_ACCELERATION-1);
        d.input_saved[DESK_INPUT_MOUSE_ACCELERATION-1]=1;
    }
    settings_load(&d);
    assert(settings_snapshot_error==error && mouse_registry.logon && !mouse_registry.valid);
    assert(!d.input_volatile_mask && !startup_mouse_reads && !mouse_registry.job.started);
    if(error) assert(strstr(d.notice,"Settings could not be read"));
    else assert(d.sh.cfg.mouse_threshold1==8 && d.sh.cfg.mouse_spi_speed==5);
    d.shell=1; mouse_registry_service(&d); assert(mouse_registry.job.started);
    /* A bounded wait for the actual production pthread, with no UI-thread
     * transport calls and no simulated completion/result injection. */
    unsigned tries=0;
    while(!cp_job_ready(&mouse_registry.job) && tries++<5000) {
        const struct timespec pause={.tv_nsec=1000000};
        assert(!syscall(SYS_nanosleep,&pause,NULL));
    }
    assert(cp_job_ready(&mouse_registry.job)); mouse_registry_service(&d);
    assert(!mouse_registry.job.started && !mouse_registry.logon && mouse_registry.valid && startup_mouse_reads==4);
    assert(d.sh.cfg.mouse_threshold1==4 && d.sh.cfg.mouse_threshold2==12 &&
           d.sh.cfg.mouse_acceleration==2 && d.sh.cfg.mouse_spi_speed==17);
    static struct ciuki_settings durable; desk_preferences_persistent(&d,&durable);
    assert(durable.mouse_threshold1==4 && durable.mouse_threshold2==12 &&
           durable.mouse_acceleration==2 && durable.mouse_spi_speed==17);
    desk_render_release(&d);
    printf("PASS fx-mouseaccel startup settings error=%d: actual settings_load imports HKCU on a worker before any writes, durable snapshot follows the user hive\n",error);
}
