/* The real packet engine, scalar reference, alias windows and fbdev presenter
 * interleave on a UP host model. The checkpoint is the scheduling boundary. */
static uint64_t background_start3d, background_phase_start3d;
static unsigned background_cpu3d, background_frames3d, background_phases3d;
static bool background_total3d;
static uint64_t background_credit3d, background_slice_start3d, background_max_slice3d[3];
static unsigned background_slices3d[3];
static bool background_cpu_active3d;
static bool background_cpu_work3d(void)
{ return gpu3d.probe_work.kind==SAVAGE3D_PROBE_REFERENCE || gpu3d.probe_work.kind==SAVAGE3D_PROBE_COMPARE; }
static int background_checkpoint3d(void *ctx)
{
    (void)ctx;
    FULL_CHECK(!locks && !drawing && !accel_inflight && !count3d);
    FULL_CHECK(!m.reg[0x48c40/4] && !m.reg[0x850c/4] && !m.reg[0x48c24/4]);
    /* A complete real framebuffer presentation, while qualification owns its
     * generation pin and scratch. The desktop's retained grant is untouched. */
    uint32_t pixels[96*64];
    for (unsigned i=0;i<96*64;i++) pixels[i]=0x123456;
    struct fb_surface source={pixels,96,64,96*4,sizeof(pixels)};
    struct fb_rect target={0,0,96,64};
    FULL_CHECK(!fbdev_present(&source,&target)); background_frames3d++;
    FULL_CHECK(device.mapped[0]==0x56 && device.mapped[1]==0x34 && device.mapped[2]==0x12);
    if (background_cpu3d==SAVAGE3D_PROBE_TOTAL_US) m.us+=background_cpu3d;
    if (m.us-background_start3d-background_credit3d>=SAVAGE3D_PROBE_TOTAL_US) {
        background_total3d=true; return -ETIMEDOUT;
    }
    return !background_cpu_active3d && m.us-background_phase_start3d>=SAVAGE3D_PROBE_PHASE_US ? -ETIMEDOUT : 0;
}
static int background_slice3d(void *ctx,enum savage3d_probe_work_kind kind,bool begin)
{
    (void)ctx;
    FULL_CHECK(!locks && !drawing && !accel_inflight && !count3d && !gpu3d.dirty);
    if (begin) {
        background_cpu_active3d=background_cpu_work3d();
        background_slice_start3d=background_phase_start3d=m.us;
    } else {
        if (background_cpu_active3d && background_cpu3d!=SAVAGE3D_PROBE_TOTAL_US) m.us+=background_cpu3d;
        uint64_t elapsed=m.us-background_slice_start3d;
        if (background_cpu_active3d) background_credit3d+=elapsed;
        background_cpu_active3d=false;
        unsigned at=(unsigned)kind-1;
        background_slices3d[at]++;
        if (elapsed>background_max_slice3d[at]) background_max_slice3d[at]=elapsed;
        /* fx-savprobe: only the stopped-bus model's refused window is longer. */
        FULL_CHECK(elapsed<SAVAGE3D_PROBE_PHASE_US || read_delay3d>=SAVAGE3D_PROBE_PHASE_US/128);
        background_phase_start3d=m.us;
    }
    return 0;
}
static void background_reset3d(void)
{
    background_credit3d=0; background_cpu_active3d=false;
    memset(background_slices3d,0,sizeof(background_slices3d));
    memset(background_max_slice3d,0,sizeof(background_max_slice3d));
}
static void background_phase3d(void *ctx,const char *name,unsigned index,bool begin,int error)
{
    (void)ctx; (void)name; (void)index; (void)error;
    FULL_CHECK(!locks);
    if (begin) { background_phase_start3d=m.us; background_phases3d++; }
}
static void background3d(unsigned slow)
{
    prepare(32); m.reg[0x48578/4]=0;
    memset(ram3d,0x7a,sizeof(ram3d));
    draw3d=copy3d=writes3d=memory3d=count3d=corruption3d=0;
    dropping3d=bad_restore3d=slow_guard3d=false;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .mode_width=640,.mode_height=480,.texture_bytes=480*1024};
    gpu3d.memory=(struct savage3d_memory){0,memory_read3d,memory_write3d,lock3d,unlock3d};
    gpu3d.qualified=true; test_engine.render3d_qualified=true; gpu3d.fullsize_testing=true;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    fullsize_resources3d(&scratch3d,&host,640,480,true);
    fullsize_resources3d(&reference3d,&host,640,480,false);
    gpu3d.fullsize_testing=false; gpu3d.consumer=&scratch3d;
    test_engine.io.write32=write_engine3d;
    m.exact_clock=m.fifo_model=true; m.fifo_drain=8;
    test_engine.io.read32=read_pressure3d; pressure_reads3d=0;
    background_cpu3d=slow==1 ? 10000 : slow==2 ? SAVAGE3D_PROBE_TOTAL_US : 0;
    /* fx-savprobe: the broken bus stops answering (one window takes a whole
     * phase allowance); a window late by IRQ/SMI time is not refused. */
    read_delay3d=slow==0 ? SAVAGE3D_PROBE_PHASE_US/128+1 : slow==3 ? 7 : 0;
    background_frames3d=background_phases3d=0; background_total3d=false;
    background_start3d=background_phase_start3d=m.us;
    background_reset3d();
    gpu3d.probe_checkpoint=background_checkpoint3d; gpu3d.probe_phase=background_phase3d;
    gpu3d.probe_slice=background_slice3d;
    FULL_CHECK(!fbdev_render3d_prepare(42));
    int e=savage3d_fullsize_probe(&gpu3d,&reference3d);
    fbdev_render3d_prepared();
    bool success=slow==1 || slow==3;
    FULL_CHECK(e==(success ? 0 : -ETIMEDOUT) && !gpu3d.lost && !test_engine.quarantined && test_engine.cpu_safe &&
        !test_engine.event_pending && !locks && !drawing && !accel_inflight && background_frames3d && background_phases3d);
    FULL_CHECK(gpu3d.fullsize_qualified==success && background_total3d==(slow==2));
    if (success) {
        FULL_CHECK(gpu3d.perspective_qualified && gpu3d.sample_count==79360 && gpu3d.probe_reference[0]==3);
        FULL_CHECK(background_slices3d[0]>1 && background_slices3d[1]>1 && background_slices3d[2]>1);
        FULL_CHECK(!gpu3d.probe_work.kind && !gpu3d.probe_work.active);
        if (slow==1) FULL_CHECK(background_credit3d>SAVAGE3D_PROBE_TOTAL_US);
    } else FULL_CHECK(!slow ? draw3d!=0 : draw3d==0);
    read_delay3d=0; gpu3d.probe_checkpoint=0; gpu3d.probe_phase=0; gpu3d.probe_slice=0;
    FULL_CHECK(!render3d_close(&scratch3d) && !render3d_close(&reference3d) && !allocations3d);
    finish();
    printf("background model=%s result=%d elapsed_us=%llu cpu_us=%llu desktop_frames=%u phases=%u slices=%u:%u:%u max_slice_us=%llu:%llu:%llu restored=1 quarantine=0 PASS\n",
        slow==0 ? "broken-bus" : slow==1 ? "slow-cpu" : slow==2 ? "total-budget" : "slow-readback",e,
        (unsigned long long)(m.us-background_start3d),(unsigned long long)background_credit3d,
        background_frames3d,background_phases3d,background_slices3d[0],background_slices3d[1],background_slices3d[2],
        (unsigned long long)background_max_slice3d[0],(unsigned long long)background_max_slice3d[1],
        (unsigned long long)background_max_slice3d[2]);
}
/* f7-13 review P1: the optional D24/S8 gate runs through the same paced
 * helpers. The desktop presents at every checkpoint, including between
 * partial-clear windows; a slow bus or the total budget refuses cleanly. */
static void background_attachment3d(unsigned slow)
{
    prepare(32); m.reg[0x48578/4]=0;
    memset(ram3d,0x7a,sizeof(ram3d));
    draw3d=copy3d=writes3d=memory3d=count3d=corruption3d=0;
    dropping3d=bad_restore3d=slow_guard3d=false;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .mode_width=640,.mode_height=480,.texture_bytes=480*1024,
        .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,.fullsize_testing=true,.depth24_testing=true};
    gpu3d.memory=(struct savage3d_memory){0,memory_read3d,memory_write3d,lock3d,unlock3d};
    test_engine.render3d_qualified=true;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    fullsize_resources3d(&scratch3d,&host,640,480,true);
    fullsize_resources3d(&reference3d,&host,640,480,false);
    gpu3d.fullsize_testing=false; gpu3d.consumer=&scratch3d;
    test_engine.io.write32=write_engine3d; m.exact_clock=true;
    background_cpu3d=slow==2 ? SAVAGE3D_PROBE_TOTAL_US : slow==3 ? 10000 : 0;
    read_delay3d=slow==1 ? SAVAGE3D_PROBE_PHASE_US/64+1 : 0;
    background_frames3d=background_phases3d=0; background_total3d=false;
    background_start3d=background_phase_start3d=m.us;
    background_reset3d();
    gpu3d.probe_checkpoint=background_checkpoint3d; gpu3d.probe_phase=background_phase3d;
    gpu3d.probe_slice=background_slice3d;
    FULL_CHECK(!fbdev_render3d_prepare(42));
    transient_busy3d=3; /* passing contention in restored admission windows */
    int e=savage3d_depth24_probe(&gpu3d,&reference3d);
    FULL_CHECK(!transient_busy3d || slow==2);
    transient_busy3d=0;
    fbdev_render3d_prepared();
    read_delay3d=0; gpu3d.probe_checkpoint=0; gpu3d.probe_phase=0; gpu3d.probe_slice=0;
    FULL_CHECK(!gpu3d.lost && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending &&
        !locks && !drawing && !accel_inflight && background_frames3d && background_phases3d);
    bool success=!slow || slow==3;
    FULL_CHECK(gpu3d.depth24_qualified==success && (e==0)==success && (success || e==-ETIMEDOUT));
    FULL_CHECK(background_total3d==(slow==2) && (slow!=2 || background_phases3d==1));
    if (success) FULL_CHECK(background_phases3d==33 && gpu3d.sample_count==33*19840 &&
        !gpu3d.probe_work.kind && !gpu3d.probe_work.active);
    if (slow==3) FULL_CHECK(background_credit3d>SAVAGE3D_PROBE_TOTAL_US);
    FULL_CHECK(!render3d_close(&scratch3d) && !render3d_close(&reference3d) && !allocations3d);
    finish();
    printf("background D24S8 gate model=%s result=%d elapsed_us=%llu desktop_frames=%u phases=%u restored=1 quarantine=0 PASS\n",
        slow==0 ? "nominal" : slow==1 ? "broken-bus" : slow==2 ? "total-budget" : "slow-cpu",e,(unsigned long long)(m.us-background_start3d),
        background_frames3d,background_phases3d);
}
static void background_suite3d(void)
{
    background3d(0); background3d(1); background3d(2); background3d(3);
    background_attachment3d(0); background_attachment3d(1); background_attachment3d(2); background_attachment3d(3);
}
