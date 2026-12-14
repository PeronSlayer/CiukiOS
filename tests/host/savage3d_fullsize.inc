/* Full-size boot gate and Quake-sized ordered lists on independent packets. */
#define FULL_CHECK(condition) do { CHECK(condition); if (failures) exit(1); } while (0)
/* fx-followups7 (item 7): the heavy cases (fullsize, img26, img30, img34 ...) are
 * sequences of independent fullsize3d/attachments3d calls, each starting from
 * prepare(); one of them exceeds 15 minutes on this host. The environment
 * variable SAVAGE3D_SHARD="first-last" ("first-": up to the last call) runs only
 * the calls whose 0-based position in the case's order lies in [first,last]
 * and skips the others (each skipped call returns before touching any state);
 * "count" runs none and prints the number of calls. Unset, every call runs: the case is unchanged.
 * tests/host/test_render3d.py (--part, --check-parts) drives it. */
static unsigned shard_first3d, shard_last3d=~0u, shard_calls3d, shard_ran3d;
static bool shard_count3d;
static void shard_parse3d(void)
{
    const char *spec=getenv("SAVAGE3D_SHARD");
    if (!spec || !*spec) return;
    if (!strcmp(spec,"count")) { shard_count3d=true; return; }
    unsigned first,last=~0u; char junk;   /* "first-last", or "first-" up to the case's last call */
    int fields=sscanf(spec,"%u-%u%c",&first,&last,&junk);
    bool valid=fields==2;
    if (!valid) { last=~0u; valid=sscanf(spec,"%u-%c",&first,&junk)==1; }
    if (!valid || first>last) { fprintf(stderr,"bad SAVAGE3D_SHARD '%s'\n",spec); exit(2); }
    shard_first3d=first; shard_last3d=last;
}
static bool shard_skip3d(void)
{
    unsigned i=shard_calls3d++;
    if (shard_count3d || i<shard_first3d || i>shard_last3d) return true;
    shard_ran3d++; return false;
}
static void shard_report3d(void)
{
    if (shard_count3d) printf("SAVAGE3D_SHARD calls=%u\n",shard_calls3d);
    else if (getenv("SAVAGE3D_SHARD") && *getenv("SAVAGE3D_SHARD"))
        printf("SAVAGE3D_SHARD %s: ran %u of %u calls\n",getenv("SAVAGE3D_SHARD"),shard_ran3d,shard_calls3d);
}
static unsigned pressure_reads3d;
static unsigned qualification_yields3d;
static unsigned job_yields3d;
static void job_yield3d(void *ctx) { (void)ctx; job_yields3d++; fbdev_render3d_yield(); }
/* fx-t34 (T23 img34 lines 886-1325): a full-screen request cancels the
 * attempt after precision phase 1 has explained 164 pixels (-EINTR). */
static bool cancel_precision3d, cancelled3d;
static int qualification_checkpoint3d(void *ctx)
{
    (void)ctx;
    FULL_CHECK(!locks && !drawing && !accel_inflight && !count3d);
    FULL_CHECK(!m.reg[0x48c40/4] && !m.reg[0x850c/4] && !m.reg[0x48c24/4]);
    qualification_yields3d++;
    if (enter_refused3d) { enter_refused3d=false; m.us+=enter_yield_us3d; }
    if (cancel_precision3d && gpu3d.precision_phase==1 && gpu3d.precision_samples>=164) cancelled3d=true;
    return cancelled3d ? -EINTR : 0;
}
/* FX_T30_BEFORE builds the fx-t30 checks against the fx-t29 sources: the
 * img30 faults must refuse/hang there and qualify here. */
#ifdef FX_T30_BEFORE
#define T30_SUCCESS(x) 0
#else
#define T30_SUCCESS(x) (x)
#endif
/* FX_T31_BEFORE builds the fx-t31 checks against b460443b3's savage3d.c and
 * savage3d_precision.h (one-level allowance, no sample-position allowance,
 * seamed gate textures): the position deviations refuse there and qualify
 * here; the colour, span, filter, mip and centre faults refuse in both. */
#ifdef FX_T31_BEFORE
#define T31_SUCCESS(x) 0
#else
#define T31_SUCCESS(x) (x)
#endif
static uint32_t read_pressure3d(void *ctx,uint32_t reg)
{
    if (fence_busy_until3d && reg==SAVAGE_STATUS) {
        if (m.us<fence_busy_until3d) { m.status_reads++; return 0x07800000; }
        m.reg[SAVAGE_EVENT_STATUS/4]=fence_event3d;
        fence_event3d=0; fence_busy_until3d=0;
    }
    if (clear_busy_until3d && reg==SAVAGE_STATUS) {
        if (m.us<clear_busy_until3d) { m.status_reads++; return 0x07400000; }
        m.reg[SAVAGE_EVENT_STATUS/4]=clear_event3d;
        clear_event3d=0; clear_busy_until3d=0;
    }
    if (m.stuck && reg==SAVAGE_STATUS) { m.status_reads++; return 0x07400000; }
    if (ge_hung3d && reg==SAVAGE_STATUS) return (model_read(ctx,reg)&0x001fffffu)|0x07c00000u;
    if (reg==SAVAGE_STATUS && m.fifo_used==32) m.fifo_drain=(++pressure_reads3d&1) ? 0 : 8;
    return model_read(ctx,reg);
}
/* The owner's gate textures (savage3d_owner.c scratch_create): stage 0
 * 256-square with nine levels, stage 1 128-square with eight, ramps of
 * range 32 in red (x) and green (y), blue per level. fx-t31: the owner's
 * ramp is a triangle wave continuous across the REPEAT wrap; FX_T31_BEFORE
 * rebuilds the seamed ramp of fx-t30 (a 32-level jump at texel 0). */
static unsigned gate_ramp3d(unsigned x,unsigned side)
{
#ifdef FX_T31_BEFORE
    return x*32/side;
#else
    if (side<8) return 16;
    unsigned t=x*64/side;
    return t<32 ? t : 64-t;
#endif
}
static void gate_texture3d(struct render3d_texture_desc *t,unsigned side,unsigned levels,unsigned i)
{
    memset(t,0,sizeof(*t)); t->format=R3D_ARGB8888; t->width=t->height=side; t->levels=levels;
    unsigned w=side;
    for (unsigned level=0;level<levels;level++) {
        uint32_t *pixels=(void *)images3d[level];
        t->image[level]=(struct render3d_texture_image){images3d[level],w*w*4,w*4};
        for (unsigned y=0;y<w;y++) for (unsigned x=0;x<w;x++)
            pixels[y*w+x]=0xff000000u|((96+gate_ramp3d(x,w)+level*4)<<16)|((112+gate_ramp3d(y,w)+level*4)<<8)|(128+level*4+i);
        w=w>1 ? w/2 : 1;
    }
}
static void fullsize_resources3d(struct render3d_service *s,const struct render3d_host *host,
                                 unsigned w,unsigned h,bool hardware)
{
    render3d_init(s,host,42,0,0,(struct render3d_extent){0});
    uint32_t c,handle; FULL_CHECK(!render3d_create_context(s,1,R3D_SOFTWARE,&c));
    const unsigned kinds[]={gpu3d.color565_testing ? R3D_COLOR565 : R3D_COLOR,
        gpu3d.depth24_testing ? R3D_D24S8 : R3D_D16,R3D_TEXTURE,
        gpu3d.color565_testing ? R3D_LINEAR565 : R3D_LINEAR_COLOR,R3D_TEXTURE};
    unsigned at=gpu3d.heap.first,tex=gpu3d.heap.first+gpu3d.heap.bytes-gpu3d.texture_bytes;
    for (unsigned i=0;i<5;i++) {
        if (kinds[i]==R3D_TEXTURE) {
            struct render3d_texture_desc t; gate_texture3d(&t,i==2 ? 256 : 128,i==2 ? 9 : 8,i);
            FULL_CHECK(!render3d_create_texture(s,1,c,&t,&handle));
        } else FULL_CHECK(!render3d_create_resource(s,1,c,kinds[i],w,h,0,0,&handle));
        if (hardware) {
            struct render3d_resource *r=&s->contexts[0].resources[i];
            r->hardware=true; r->offset=kinds[i]==R3D_TEXTURE ? tex : at;
            FULL_CHECK(!savage3d_backend()->layout(&gpu3d,r));
            if (kinds[i]==R3D_TEXTURE) tex+=r->reserved; else at+=r->reserved;
        }
    }
}
static void fullsize3d(unsigned w,unsigned h,unsigned fault)
{
    if (shard_skip3d()) return;
    prepare(32); m.reg[0x48578/4]=0;
    restore_fixture3d();
    memset(ram3d,0x7a,sizeof(ram3d));
    draw3d=copy3d=writes3d=memory3d=count3d=corruption3d=0; dropping3d=bad_restore3d=false;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .mode_width=w,.mode_height=h,.texture_bytes=480*1024,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    FULL_CHECK(savage3d_fullsize_probe(&gpu3d,&reference3d)==-ENODEV && !writes3d);
    gpu3d.qualified=true; test_engine.render3d_qualified=true; gpu3d.fullsize_testing=true;
    fullsize_resources3d(&scratch3d,&host,w,h,true);
    fullsize_resources3d(&reference3d,&host,w,h,false);
    gpu3d.fullsize_testing=false; gpu3d.consumer=&scratch3d;
    test_engine.io.write32=write_engine3d;
    m.exact_clock=m.fifo_model=true; m.fifo_drain=8;
    test_engine.io.read32=read_pressure3d; pressure_reads3d=0;
    if (fault==1) corruption3d=1;
    if (fault==2) corruption3d=2;
    if (fault==3) bad_restore3d=true;
    if (fault==7) { corruption3d=3; slow_guard3d=true; }
    if (fault==8) sampling3d.affine=true;
    if (fault==9) sampling3d.bias=0.5L;
    if (fault==10) probe_filter_bits3d=1;
    if (fault==11) probe_lod_bias3d=1;
    if (fault==12) probe_filter_bits3d=7;
    if (fault==13) probe_address_bits3d=7;
    if (fault==18) tile_dead3d=true; /* failed alias setup, original tile restored */
    clear_busy_us3d=fault==19 ? 1702 : fault==20 ? 8000 : 0; /* 20: two clears stay inside one 20 ms job window */
    clear_hang3d=fault==21 || fault==22; m.clear_on_reset=fault==21;
    triangles3d=0; stall_triangle3d=fault==23 ? 6+100 : 0; stall_us3d=25000;
    ge_triangle3d=fault==24 ? 6+100 : 0; ge_hung3d=false;
    clear_busy_count3d=0; clear_busy_until3d=0; clear_event3d=0;
    sampling3d.integer_center=fault==25;
    transient_busy3d=fault==27 ? 3 : 0; enter_yield_us3d=fault==27 ? 86474 : 0; enter_refused3d=false;
    if (fault==28 || fault==29) m.busy=1; /* one busy status read: at the MM48C24 write */
    /* Review 4: an engine whose idle mask is not learned yet must not pass
     * the MM48C24 guard vacuously ((raw & 0) == 0). */
    uint32_t mask_before=test_engine.idle_mask,value_before=test_engine.idle_value;
    if (fault==29) { test_engine.idle_mask=0; test_engine.idle_value=0; }
    fence_busy_us3d=fault==26 ? 24000 : 0; fence_busy_until3d=0; fence_event3d=0; fence_busy_count3d=0; triangles_pending3d=false;
    /* fx-t31: the chip's three-level RGB deviation under the precision
     * phases (30; T23 img31c 345/475) and a sub-texel sampling offset at
     * 800x600 (33; img31c 499: the gate textures' REPEAT seam). */
    precision_bias3d=fault==30 ? -3 : 0;
    /* 34: the per-span reciprocal position model (see sampling_model3d). */
    sampling3d.span_reciprocal=fault==34 ? 2 : 0;
    /* 35: the attribute sample 0.375 px left of the centre (the T23's 1:0
     * word at 640x480), within the lead's one-pixel allowance. */
    sampling3d.position_px=fault==35 ? -0.375L : 0;
    /* 36: the T23's img34 level selection with EML=0 (sampling_model3d). */
    sampling3d.eml_level=fault==36 ? 2 : 0;
    /* 36 also models the T23's mip level rule (img34 kind=mip, round 2). */
    sampling3d.savage_mip=fault==36;
    /* 37: the img34 cancellation inside precision phase 1. */
    cancel_precision3d=fault==37; cancelled3d=false;
    /* 33: the img31c 800x600 words (expected bf263235, actual c0223034) are
     * reproduced by a mip level below the reference's (LOD 2.77 sampled at
     * level 2) and a half-texel address offset at the mip levels, both
     * inside the seam cell of row 224; neither is documented. */
    if (fault==33) { sampling3d.bias=0.5L; gate_lod_bias3d=-0.3L; }
    if (fault==4) gpu3d.heap.bytes-=4*1024*1024; /* preflight, before entry/writes */
    /* fx-savprobe: 6 is a bus that does not answer (one 128-read window
     * takes a whole phase allowance); 9 us a read was only a slow bus. */
    read_delay3d=fault==5 ? 2 : fault==6 ? SAVAGE3D_PROBE_PHASE_US/128+1 : 0;
    qualification_yields3d=0;
    if (!fault || fault>=18) gpu3d.probe_checkpoint=qualification_checkpoint3d;
    uint64_t gate_start=m.us;
    fullsize_color_fault3d=fault>=14 && fault<=17 ? fault : 0;
    int e=savage3d_fullsize_probe(&gpu3d,&reference3d);
    FULL_CHECK(fault!=3 || restore_drops3d);
    fullsize_color_fault3d=0;
    tile_dead3d=false; clear_busy_us3d=0; clear_hang3d=false;
    gpu3d.probe_checkpoint=0;
    read_delay3d=0; slow_guard3d=false; sampling3d.affine=false; sampling3d.bias=0; probe_filter_bits3d=0; probe_lod_bias3d=0; probe_address_bits3d=0;
    sampling3d.integer_center=false; fence_busy_us3d=0; transient_busy3d=0; enter_yield_us3d=0;
    precision_bias3d=0; gate_lod_bias3d=0; sampling3d.span_reciprocal=0; sampling3d.position_px=0; sampling3d.eml_level=0; sampling3d.savage_mip=false;
    cancel_precision3d=false;
    if (e) fprintf(stderr,"fullsize %ux%u fault=%u error=%d phase=%u expected=%08x actual=%08x channel=%u depth=%u ref=%u:%u:%u:%u x=%u y=%u\n",
        w,h,fault,e,gpu3d.failed_phase,gpu3d.expected,gpu3d.actual,gpu3d.max_channel_error,gpu3d.max_depth_error,
        gpu3d.probe_reference[0],gpu3d.probe_reference[1],gpu3d.probe_reference[2],gpu3d.probe_reference[3],gpu3d.fail_x,gpu3d.fail_y);
    stall_triangle3d=0; ge_triangle3d=0;
    bool success=!fault || fault==5 || (fault>=8 && fault<=14) || fault==19 || fault==20 || fault==23 ||
        T30_SUCCESS(fault==25 || fault==26) || fault==27 || fault==30 || fault==34 || fault==35 || T31_SUCCESS(fault==33) || fault==36;
    FULL_CHECK((e==0)==success && gpu3d.fullsize_qualified==(success || fault==37)); /* 37: phases 1-4 passed */
    /* fx-t34 (T23 img34 BOOT records 5283/6012/6234: precision refused at
     * phase 1, row 0, x=72/227/286): with MAX D LEVEL 15 the chip read the
     * level-2 ramp under EML=0. Mesa's dMax 0 for a non-mipmapped sampler
     * leaves only level 0: every precision phase qualifies, and the
     * profile's affine ramp is level 0's (1024x768: 5,6,7,8 at x=0..3,
     * where img34 recorded the level-2 4,4,5,8). */
    if (fault==36) {
        printf("img34 %ux%u: perspective %s error=%d phase=%u x=%d y=%d actual=%08x affine=%u,%u,%u,%u steps=%u max_steps=%u capped=%u\n",w,h,
            gpu3d.perspective_qualified ? "qualified" : "refused",gpu3d.precision_error,gpu3d.precision_phase,
            gpu3d.fail_valid ? (int)gpu3d.fail_x : -1,gpu3d.fail_valid ? (int)gpu3d.fail_y : -1,gpu3d.actual,
            gpu3d.profile.red[1][0],gpu3d.profile.red[1][1],gpu3d.profile.red[1][2],gpu3d.profile.red[1][3],
#ifdef FX_T34_BEFORE
            0u,0u,0u);
#else
            gpu3d.precision_steps,gpu3d.precision_pixel_steps,gpu3d.precision_capped);
#endif
        FULL_CHECK(!e && gpu3d.fullsize_qualified && gpu3d.perspective_qualified && !gpu3d.precision_error &&
            gpu3d.profile.valid[1] && gpu3d.profile.red[1][1]>gpu3d.profile.red[1][0] && gpu3d.profile.red[1][2]>gpu3d.profile.red[1][1]);
        /* fx-t34 round 2 (img34 5286, 6015, 6237): kind=mip read 56 at all
         * sixteen points of 640x480, 1024x768 and 800x600. The chip model
         * (LOD + dBias 10/16, level floor(LOD), no blend) gives the same,
         * and the gate's reference, which models it, qualifies every mip
         * phase (4, 5, 10-20, 23). */
        for (unsigned i=0;i<SAVAGE3D_PROFILE_POINTS;i++) FULL_CHECK(gpu3d.profile.red[2][i]==56);
    }
    /* fx-t34 (img34 1325-1331): the cancelled gate's profile records were
     * all valid=0, because the profile ran after the gate. It now runs
     * first: all six kinds are recorded before the cancellation, which
     * still refuses the attempt as -EINTR with nothing lost. */
    if (fault==37) {
        printf("img34 cancel %ux%u: error=%d precision=%d phase=%u samples=%u profile=",w,h,e,
            gpu3d.precision_error,gpu3d.precision_phase,gpu3d.precision_samples);
        for (unsigned kind=0;kind<SAVAGE3D_PROFILE_KINDS;kind++) printf("%u",gpu3d.profile.valid[kind]);
        printf("\n");
        FULL_CHECK(cancelled3d && e==-EINTR && gpu3d.precision_error==-EINTR && !gpu3d.perspective_qualified &&
            gpu3d.precision_phase==1 && gpu3d.precision_samples>=164 && gpu3d.precision_samples<200 && !gpu3d.lost && !test_engine.quarantined && !gpu3d.profile.error);
        for (unsigned kind=0;kind<SAVAGE3D_PROFILE_KINDS;kind++) FULL_CHECK(gpu3d.profile.valid[kind]);
    }
    cancelled3d=false;
    if (fault==7) FULL_CHECK(e==-EIO && gpu3d.lost && test_engine.quarantined && gpu3d.guard_offset==gpu3d.heap.first+508);
    /* Owner decision 2026-11-10: without savage3d_precision_gate a numeric
     * sampling difference is diagnostics only (Windows 98 / Mesa model). */
    if (fault>=8 && fault<=13) FULL_CHECK(savage3d_precision_gate ?
        (!gpu3d.perspective_qualified && gpu3d.precision_error==-EILSEQ && !gpu3d.lost && gpu3d.fullsize_qualified) :
        (gpu3d.perspective_qualified && !gpu3d.precision_error && !gpu3d.lost && gpu3d.fullsize_qualified));
    if (!fault || fault==19 || fault==20) FULL_CHECK(gpu3d.perspective_qualified &&
        (!savage3d_precision_gate || (gpu3d.precision_samples && qualification_yields3d)));
    if (fault==19 || fault==20) FULL_CHECK(clear_busy_count3d && !clear_busy_until3d && !clear_event3d && !test_engine.quarantined &&
        !test_engine.render3d_hang && !gpu3d.hang_gate);
    /* fx-t26 lead decision: a genuine hang in an optional gate. The CR66
     * reset ends it: the minimum stays qualified (re-validated after the
     * 2D recovery), the borrowed MM48C24 is given back before the MMIO
     * enable goes, nothing is left dirty and 2D owes one recovery. */
    if (fault==21) FULL_CHECK(e==-EIO && gpu3d.optional_hang && gpu3d.contained && gpu3d.qualified &&
        !gpu3d.lost && !gpu3d.refused && !gpu3d.fullsize_qualified && !gpu3d.dirty && !gpu3d.guard_offset &&
        gpu3d.hang_gate && !strcmp(gpu3d.hang_gate,"fullsize") && gpu3d.hang_width==w && gpu3d.hang_height==h &&
        clear_busy_count3d==1 && !m.stuck && test_engine.quarantined && test_engine.render3d_hang &&
        test_engine.render3d_reset && !test_engine.hang_reset_error && test_engine.render3d_fault &&
        test_engine.cpu_safe && !test_engine.event_pending && test_engine.hang_status==0x07400000 &&
        !test_engine.render3d_restore && !gpu3d.job_saved && !m.reg[0x48c24/4]);
    /* The reset cannot end it: 3D is lost for this boot (resources kept),
     * the 2D fault is still the 3D owner's and so recoverable. */
    if (fault==22) FULL_CHECK(e==-EIO && gpu3d.lost && !gpu3d.qualified && !gpu3d.optional_hang &&
        gpu3d.hang_gate && !strcmp(gpu3d.hang_gate,"fullsize") && m.stuck && test_engine.quarantined &&
        test_engine.render3d_hang && !test_engine.render3d_reset && test_engine.hang_reset_error &&
        test_engine.render3d_fault && !test_engine.cpu_safe && !test_engine.render3d_restore &&
        /* The job published its 3D-heap target range (offscreen, proven)
         * for the lockup fallback, and withdrew it when it returned. */
        test_engine.hang_offscreen && !test_engine.render3d_first && !test_engine.render3d_end);
    /* fx-t29 (T23 img29 BOOT.LOG 342-350): the old single 20 ms stream
     * budget ended the 256-triangle list in the stall without a fence and
     * reset the engine. Now the list continues in a second fenced window:
     * the gate qualifies, nothing is reset or quarantined, and the stream
     * record shows the stall (max_gap_us) and the closed first window. */
    if (fault==23) FULL_CHECK(!e && gpu3d.fullsize_qualified && !test_engine.render3d_hang && !test_engine.quarantined &&
        !gpu3d.hang_gate && gpu3d.stream_gate && !strcmp(gpu3d.stream_gate,"fullsize") &&
        gpu3d.stream_evidence.closed && gpu3d.stream_noted_windows==2 && gpu3d.stream_evidence.max_gap_us>=25000 &&
        gpu3d.stream_evidence.words%28==0 && gpu3d.stream_evidence.words>=100*28 && triangles3d>=6+256);
    /* fx-t29 review item 6: the reset leaves 07c00000 (SavageGEReset test
     * met, whole engine unproven): the qualified minimum is kept pending
     * the 2D recovery; the borrowed MM48C24/MM48C40 were not written back
     * (no idle proof) but saved for it. After a strict-idle recovery they
     * are given back with readback. */
    if (fault==24) {
        FULL_CHECK(e==-EIO && gpu3d.qualified && gpu3d.optional_hang && gpu3d.ge_pending && gpu3d.contained &&
            !gpu3d.lost && !gpu3d.fullsize_qualified && gpu3d.hang_gate && !strcmp(gpu3d.hang_gate,"fullsize") &&
            test_engine.quarantined && test_engine.render3d_hang && !test_engine.render3d_reset &&
            test_engine.ge_idle && test_engine.hang_offscreen && test_engine.last_raw==0x07c00000u &&
            gpu3d.pending_valid && (gpu3d.dirty&(SAVAGE3D_DIRTY_POWER)) && m.reg[0x48c24/4] &&
            gpu3d.pending_power==0 && gpu3d.stream_gate && !strcmp(gpu3d.stream_evidence.stage,"complete"));
        FULL_CHECK(savage3d_pending_restore(&gpu3d)==-EIO); /* not entered, engine unproven */
        ge_hung3d=false; m.stuck=false; m.reg[SAVAGE_EVENT_STATUS/4]=test_engine.event_tag;
        test_engine.quarantined=false; test_engine.active=true; test_engine.cpu_safe=true;
        test_engine.render3d_hang=test_engine.ge_idle=test_engine.render3d_fault=false;
        test_engine.io.read32=model_read;
        FULL_CHECK(!savage3d_backend()->enter(&gpu3d));
        FULL_CHECK(!savage3d_pending_restore(&gpu3d) && !gpu3d.dirty && !gpu3d.ge_pending && !m.reg[0x48c24/4]);
        savage3d_backend()->leave(&gpu3d);
        test_engine.io.read32=read_pressure3d;
    }
    /* fx-t30 (T23 img30 BOOT.LOG 343-345): with integer corners the hardware
     * drew sample 15:0 (its point an eighth above the centre, inside
     * x+y=16) while the top-left reference left it untouched from the
     * blended phase (alpha bf): refused at phase 9, channel error 64 in
     * alpha. The hypotenuse corners now lie half a pixel out: the same
     * sampling model agrees with the reference on every sampled centre,
     * and the gate qualifies with its precision phases. */
    if (fault==25) {
#ifdef FX_T30_BEFORE
        /* The T23 words are bf/ff because its textures are alpha-ff; the
         * fixture's ramp textures give smaller deltas at the same tie pixel.
         * The refusal is the same: phase 9, over tolerance, minimum kept. */
        FULL_CHECK(e==-EILSEQ && gpu3d.failed_phase==9 && !gpu3d.lost && gpu3d.qualified &&
            gpu3d.max_channel_error>3 && gpu3d.expected!=gpu3d.actual && gpu3d.probe_reference[0]==3);
#else
        FULL_CHECK(!e && gpu3d.fullsize_qualified && gpu3d.perspective_qualified && gpu3d.max_channel_error<=3 &&
            !gpu3d.fail_x && !gpu3d.fail_y && !test_engine.render3d_hang);
#endif
    }
    /* fx-t30 (T23 img30 BOOT.LOG 357-360): each full-screen 1024x768 list is
     * drawn for 24 ms after its fence; the old 20 ms wait declared a hang
     * (07800000) and reset a working engine. Now every list completes. */
    if (fault==26) {
#ifdef FX_T30_BEFORE
        FULL_CHECK(e==-EIO && gpu3d.hang_gate && test_engine.render3d_hang && test_engine.hang_status==0x07800000u &&
            fence_busy_count3d>=1);
#else
        FULL_CHECK(!e && gpu3d.fullsize_qualified && fence_busy_count3d>=4 && !fence_busy_until3d &&
            !test_engine.render3d_hang && !test_engine.quarantined && !gpu3d.hang_gate && !gpu3d.stream_gate &&
            test_engine.cpu_safe && !test_engine.event_pending && gpu3d.fullsize_us>=4*24000);
#endif
    }
    /* fx-t30 review F1: the three -EBUSY entries and their 86 ms retry
     * yields (259 ms) are the engine-ownership wait (probe_cost[5]); the
     * engine windows (probe_cost[2], the cached re-validation's bound) do
     * not carry them. b86cc0422 charged them to probe_cost[2]. */
    if (fault==27) {
        FULL_CHECK(!e && gpu3d.fullsize_qualified && !transient_busy3d && !enter_refused3d);
#if defined(FX_T30R_BEFORE)
        FULL_CHECK(gpu3d.probe_cost[2]<3*86474ull); /* fails on b86cc0422: charged to engine_us */
#elif !defined(FX_T30_BEFORE)
        FULL_CHECK(gpu3d.probe_cost[5]>=3*86474ull && gpu3d.probe_cost[2]<3*86474ull);
        printf("img30-enter: enter_us=%llu engine_us=%llu PASS\n",(unsigned long long)gpu3d.probe_cost[5],(unsigned long long)gpu3d.probe_cost[2]);
#endif
    }
    /* fx-t30 review H3 (RE046-B p. 2): the MM48C24 write finds the command
     * interface busy: refused cleanly before any write, the minimum kept.
     * b86cc0422 wrote it regardless and qualified. */
    if (fault==29) { test_engine.idle_mask=mask_before; test_engine.idle_value=value_before; }
    if (fault==28 || fault==29) {
        FULL_CHECK(e==-ENXIO && gpu3d.refusal && !strcmp(gpu3d.refusal,"power_busy") && !gpu3d.lost &&
            gpu3d.qualified && !gpu3d.fullsize_qualified && !gpu3d.dirty && !m.busy && !m.reg[0x48c24/4] &&
            !test_engine.quarantined);
        printf("review %s: MM48C24 write refused with the command interface busy (power_busy), nothing written PASS\n",
            fault==28 ? "H3" : "4 (idle mask not learned)");
    }
    /* fx-t31 (T23 img31c BOOT.LOG 345, 475), on review of 4e554abb4: the
     * precision envelope keeps its one-level allowance. A three-level
     * colour bias under the precision phases (30) is a fault the gate must
     * find (4e554abb4 absorbed it); a position model that reproduces the
     * recorded 640x480 words (34: ff0c0d00 at 1:0 after an exact 0:0) is
     * refused at phase 1 as the T23 was, and the hardware profile drawn
     * after the gate records the perspective/affine difference. */
    if (fault==30 || fault==34 || fault==35) {
        printf("img31 %s: perspective %s error=%d phase=%u x=%d y=%d actual=%08x\n",
            fault==30 ? "colour bias -3" : fault==34 ? "span reciprocal" : "position -0.375 px",
            gpu3d.perspective_qualified ? "qualified" : "refused",gpu3d.precision_error,gpu3d.precision_phase,
            gpu3d.fail_valid ? (int)gpu3d.fail_x : -1,gpu3d.fail_valid ? (int)gpu3d.fail_y : -1,gpu3d.actual);
#ifndef FX_T34_BEFORE
        printf("img31 steps=%u max_steps=%u capped=%u\n",gpu3d.precision_steps,gpu3d.precision_pixel_steps,gpu3d.precision_capped);
#endif
#ifndef FX_T31_BEFORE
        for (unsigned kind=0;kind<SAVAGE3D_PROFILE_KINDS;kind++) {
            printf("img31 profile kind=%u valid=%u red=",kind,gpu3d.profile.valid[kind]);
            for (unsigned i=0;i<SAVAGE3D_PROFILE_POINTS;i++) printf("%s%u",i ? "," : "",gpu3d.profile.red[kind][i]);
            printf("\n");
        }
#endif
#ifdef FX_T31_BEFORE
        /* b460443b3 (one-level allowance, no position allowance): the colour
         * fault, the span model and the 0.375-pixel position offset are all
         * refused at phase 1 (30 and 35 at 0:0, 34 at 1:0 with red 12). */
        FULL_CHECK(!e && gpu3d.fullsize_qualified && !gpu3d.perspective_qualified && gpu3d.precision_error==-EILSEQ &&
            gpu3d.precision_phase==1 && gpu3d.fail_valid && !gpu3d.fail_y && gpu3d.fail_x==(fault==34 ? 1u : 0u));
#else
        /* fx-t34 lead decision: the fx-t31 position allowance is retired
         * (its evidence was the level-2 read of MAX D LEVEL 15). The colour
         * fault (30), the span model (34) and the 0.375-pixel position
         * offset (35) are all refused at phase 1 at the exact centre, as
         * b460443b3 refused them: 30 and 35 at 0:0, 34 at 1:0. */
        FULL_CHECK(!e && gpu3d.fullsize_qualified && !gpu3d.perspective_qualified && gpu3d.precision_error==-EILSEQ &&
            gpu3d.precision_phase==1 && gpu3d.fail_valid && !gpu3d.fail_y && gpu3d.fail_x==(fault==34 ? 1u : 0u) &&
            !gpu3d.precision_capped);
        FULL_CHECK(gpu3d.profile.valid[0] && gpu3d.profile.valid[1] && gpu3d.profile.valid[2] && gpu3d.profile.valid[3] && !gpu3d.profile.error);
        /* Affine ramp (kind 1, W 1): stage-0 texel = 256*u - 0.5 with
         * u = -2 + 1385/65536 + 4*(x+0.5)/640, i.e. 4.91 + 1.6*(x+0.5)
         * modulo 256: 5.71 at x=0 and 7.31 at x=1 at the centre, 5.11 and
         * 6.71 with the sample 0.375 px left (1.6 texels per pixel), so red
         * 5 and 7 (8bd6c88be asserted 4..6 at x=1 from a half-pixel-early
         * centre; the assertion was never reached before the gate fix). */
        if (fault==35 && w==640) FULL_CHECK(gpu3d.profile.red[0][1]==12 && gpu3d.profile.red[1][0]==5 &&
            gpu3d.profile.red[1][1]>=6 && gpu3d.profile.red[1][1]<=7);
        if (fault==34 && w==640) {
            /* The T23 word is ff0c0d00: red 12 reproduced; the model's green
             * is 12 where the chip kept 13, because a held reciprocal moves
             * stage 1's y-only coordinate too and the chip did not. */
            FULL_CHECK(gpu3d.fail_valid && !gpu3d.fail_y);
            /* perspective 12 at x=1 (the reference's 14); the affine ramp
             * (u -2+1385/65536 .. 2, W 1) reads texel 5.7 at x=0 and 7.3 at
             * x=1 (pixel centres), untouched by the span model. */
            FULL_CHECK(gpu3d.profile.red[0][1]==12 && gpu3d.profile.red[0][0]==8 &&
                gpu3d.profile.red[1][0]>=5 && gpu3d.profile.red[1][0]<=6 && gpu3d.profile.red[1][1]>=6 && gpu3d.profile.red[1][1]<=7);
            /* mip kind: red = 16*LOD+8 with the mock's exact log2 LOD at
             * 480 rows (3.09): 57; texel-centre kind at the OpenGL centre:
             * texel -0.47 at x=0 (120), 0.03 at x=8 (8), 0.53 at x=16 (135). */
            FULL_CHECK(gpu3d.profile.red[2][0]>=56 && gpu3d.profile.red[2][0]<=59);
            FULL_CHECK(gpu3d.profile.red[3][0]>=116 && gpu3d.profile.red[3][0]<=124 && gpu3d.profile.red[3][8]<=10 &&
                gpu3d.profile.red[3][10]>=131 && gpu3d.profile.red[3][10]<=139);
        }
#endif
    }
    /* fx-t31 (T23 img31c BOOT.LOG 499): 800x600 phase 2 (bilinear-mip,
     * trilinear, 16 repeats) refused at 80:224 with channel_error=4. The
     * sampled row sits inside the gate textures' REPEAT seam cell (a 32-level
     * jump from texel side-1 to texel 0) where the admitted 1/16-texel and
     * 1/16-octave sampling policy alone moves the bilinear result by two
     * levels and the chip's three-level deviation adds to it. The gate
     * textures are now seamless (triangle-wave ramps, savage3d_owner.c). */
    if (fault==33) {
#ifdef FX_T31_BEFORE
        FULL_CHECK(e==-EILSEQ && gpu3d.failed_phase==9 && gpu3d.max_channel_error>3 && !gpu3d.lost && gpu3d.qualified &&
            gpu3d.probe_reference[0]==3);
#else
        FULL_CHECK(!e && gpu3d.fullsize_qualified && gpu3d.max_channel_error<=3);
#endif
    }
    if (fault==18) FULL_CHECK(e==-EIO && gpu3d.failed_phase==8 && !gpu3d.lost && !gpu3d.refused &&
        gpu3d.qualified && test_engine.render3d_qualified && !gpu3d.dirty && !gpu3d.guard_offset &&
        test_engine.cpu_safe && !test_engine.event_pending && !test_engine.quarantined);
    if (success) FULL_CHECK(gpu3d.sample_count==4*w*((h-1)/16+1+!!((h-1)%16)) &&
        gpu3d.max_channel_error<=3 && gpu3d.max_depth_error<=1);
    if (success) FULL_CHECK(gpu3d.probe_reference[0]==3 && gpu3d.probe_reference[1]==256 &&
        gpu3d.probe_reference[2]==h && !gpu3d.probe_reference[3]);
    else if (fault==2 || fault==4 || fault==6 || (fault>=15 && fault!=22)) FULL_CHECK(!gpu3d.lost && gpu3d.qualified); /* safe refusal retains minimum */
    else FULL_CHECK(gpu3d.lost && test_engine.quarantined);
    if (fault==14) FULL_CHECK(gpu3d.max_channel_error==3);
    if (fault>=15 && fault<=17) FULL_CHECK(e==-EILSEQ && gpu3d.failed_phase==9);
    if (fault==3) FULL_CHECK(m.fault_count==1); /* execute + caller report one loss */
    if (fault==5 || fault==6) {
        FULL_CHECK(test_engine.cpu_safe && !test_engine.event_pending && !test_engine.quarantined);
        FULL_CHECK(!m.reg[0x850c/4] && !m.reg[0x48c40/4] && !m.reg[0x48c24/4]);
        /* f7-15: the readback runs in restored windows after execute, so the
         * slow completed reads (fault 5) exceed 20 ms outside the engine
         * window; each window still stays under 1 ms. */
        FULL_CHECK(fault==5 ? m.us-gate_start>20000 && gpu3d.fullsize_us<20000 : e==-ETIMEDOUT && gpu3d.failed_phase==8);
    }
    if (fault==4) FULL_CHECK(!writes3d && !memory3d);
    FULL_CHECK(!locks && !count3d);
    if (!fault) {
        /* Layout refuses the unqualified rectangle, not just a square limit. */
        struct render3d_resource r={.kind=R3D_COLOR,.width=w,.height=h+1};
        FULL_CHECK(savage3d_backend()->layout(&gpu3d,&r)==-EOPNOTSUPP);
        struct ciuki_r3d_caps caps; savage3d_backend()->query_caps(&gpu3d,&caps);
        FULL_CHECK(caps.max_width==w && caps.max_height==h && caps.max_vertices==768 && caps.max_pixel_work==4*w*h);
        gpu3d.fullsize_qualified=false;
        savage3d_backend()->query_caps(&gpu3d,&caps);
        FULL_CHECK(caps.max_size==64 && caps.max_vertices==3 && !caps.sampling_features);
        FULL_CHECK(savage3d_backend()->layout(&gpu3d,&r)==-EOPNOTSUPP);
    }
    /* Reboot teardown permits freeing emulated quarantined memory. */
    FULL_CHECK(!render3d_close(&scratch3d) && !render3d_close(&reference3d));
    gpu3d.consumer=0; FULL_CHECK(!allocations3d); finish();
    printf("fullsize %ux%u fault=%u samples=%u checksums=%08x/%08x PASS\n",w,h,fault,
        gpu3d.sample_count,gpu3d.hardware_checksum,gpu3d.reference_checksum);
}
#include "savage3d_oracle.inc"
static void projective3d(const uint32_t handles[2][4],const uint32_t contexts[2],uint32_t *pixels)
{
    static struct gl_hw_command command;
    static struct render3d_request q;
    static uint32_t golden[640*480]; static uint16_t golden_z[640*480];
    struct sw_texture texture={.used=1,.target=GL_TEXTURE_2D,.min=GL_LINEAR,.mag=GL_LINEAR,
        .wrap_s=GL_REPEAT,.wrap_t=GL_REPEAT};
    texture.image[0]=(struct sw_image){.w=64,.h=64,.pixels=pixels,.internal=GL_RGBA};
    struct render3d_service *services[]={&scratch3d,&reference3d};
    struct ciuki_r3d_caps caps; savage3d_backend()->query_caps(&gpu3d,&caps);
    unsigned cases=0;
    for (unsigned pattern=0;pattern<3;pattern++) for (unsigned wrap=0;wrap<2;wrap++)
    for (unsigned rw=0;rw<2;rw++) for (unsigned winding=0;winding<2;winding++)
    for (unsigned shape=0;shape<8;shape++) {
        for (unsigned i=0;i<64*64;i++) pixels[i]=pattern==2 ? (((i%64)^(i/64))&1 ? 0xffffffffu : 0) :
            pattern ? (i&1 ? 0xffff00ffu : 0xff00ff00u) :
            0xff000000u|((i&63)*3<<16)|((i/64)*3<<8)|96;
        texture.wrap_s=texture.wrap_t=wrap ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        command=(struct gl_hw_command){.state={.width=640,.height=480,.color=golden,.depth=golden_z,
            .color_mask=~0u,.depth_test=1,.depth_write=1,.depth_func=GL_LESS},
            .count=3,.clear_mask=GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,.clear_color=0xff102030,.clear_depth=65535};
        for (unsigned unit=0;unit<2;unit++) command.state.unit[unit]=(struct sw_unit){.enabled=1,.mode=GL_MODULATE,.texture=&texture};
        for (unsigned i=0;i<3;i++) {
            struct sw_vertex *v=&command.vertices[i];
            static const unsigned xy[4][3][2]={{{0,0},{128,0},{0,128}},
                {{0,0},{16,0},{0,16}},{{0,0},{512,0},{0,64}},{{32,0},{160,32},{0,120}}};
            *v=(struct sw_vertex){.x=xy[shape%4][i][0]*16,.y=xy[shape%4][i][1]*16,.z=1000,
                .color={255,255,255,255},.fog=255};
            for (unsigned unit=0;unit<2;unit++) {
                v->qw[unit]=shape>=4 ? (524288<<i) : rw ? 2097152 : 524288;
                int x=v->x/16,y=v->y/16;
                int u=unit ? 8192-x*32+y*128 : -16384+x*128+y*64;
                int t=unit ? 16384+x*64-y*128 : -8192+x*32+y*256;
                v->uv[unit][0]=(int64_t)u*v->qw[unit]/1048576;
                v->uv[unit][1]=(int64_t)t*v->qw[unit]/1048576;
            }
        }
        if (winding) { struct sw_vertex tmp=command.vertices[1]; command.vertices[1]=command.vertices[2]; command.vertices[2]=tmp; }
        for (unsigned i=0;i<640*480;i++) { golden[i]=command.clear_color; golden_z[i]=65535; }
        sw_triangle(&command.state,command.vertices,command.vertices+1,command.vertices+2);
        for (unsigned side=0;side<2;side++) {
            struct render3d_resource *t=&services[side]->contexts[0].resources[2];
            memcpy(t->shadow,pixels,64*64*4); t->resident=false; /* fixture supplies a fresh immutable version */
            command.texture[0]=command.texture[1]=handles[side][2];
            FULL_CHECK(!gl_hw_encode(&caps,&command,handles[side][0],handles[side][1],handles[side][3],&q));
            struct render3d_fence fence;
            FULL_CHECK(!render3d_submit(services[side],7,contexts[side],&q,sizeof(q),&fence));
            while (services[side]->queued) FULL_CHECK(render3d_step(services[side])==1);
            FULL_CHECK(!render3d_wait(services[side],7,contexts[side],fence,0));
            sync3d(services[side]);
            uint32_t *image=services[side]->contexts[0].resources[0].shadow;
            uint16_t *z=services[side]->contexts[0].resources[1].shadow;
            for (unsigned i=0;i<640*480;i++) {
                FULL_CHECK((z[i]==65535)==(golden_z[i]==65535));
                FULL_CHECK(abs((int)z[i]-(int)golden_z[i])<=1);
                if (z[i]!=65535) FULL_CHECK(oracle_pixel3d(&command,i%640,i/640,image[i]));
            }
        }
        /* Capability, discontinuous alpha and numeric ranges remain refusals. */
        caps.sampling_features=0; FULL_CHECK(gl_hw_encode(&caps,&command,1,2,3,&q));
        caps.sampling_features=CIUKI_R3D_PROJECTIVE_BILINEAR;
        texture.min=texture.mag=GL_NEAREST; FULL_CHECK(gl_hw_encode(&caps,&command,1,2,3,&q));
        texture.min=texture.mag=GL_LINEAR;

        command.state.alpha_test=1; command.state.alpha_func=GL_GEQUAL;
        FULL_CHECK(!gl_hw_encode(&caps,&command,1,2,3,&q)); command.state.alpha_test=0;
        command.state.blend=1; command.state.sfactor=GL_SRC_ALPHA; command.state.dfactor=GL_ONE_MINUS_SRC_ALPHA; FULL_CHECK(!gl_hw_encode(&caps,&command,1,2,3,&q)); command.state.blend=0;
        int saved_qw=command.vertices[0].qw[0];
        command.vertices[0].qw[0]=524272; FULL_CHECK(gl_hw_encode(&caps,&command,1,2,3,&q));
        command.vertices[0].qw[0]=saved_qw;
        command.vertices[1].uv[1][0]+=2; FULL_CHECK(!gl_hw_encode(&caps,&command,1,2,3,&q));
        command.vertices[1].uv[1][0]-=2;
        saved_qw=command.vertices[1].qw[0];
        command.vertices[1].qw[0]=command.vertices[1].qw[1]=1048576;
        FULL_CHECK(!gl_hw_encode(&caps,&command,1,2,3,&q));
        command.vertices[1].qw[0]=command.vertices[1].qw[1]=saved_qw;
        command.vertices[1].x++; FULL_CHECK(!gl_hw_encode(&caps,&command,1,2,3,&q));
        cases++;
    }
    FULL_CHECK(cases==192);
    puts("varying sampling: 192 GL/scalar/packet cases, checkerboards/ramps, independent stage planes, W ratio <=4, sample envelope PASS");
}
static void review_counterexamples3d(const uint32_t handles[2][4],const uint32_t contexts[2],uint32_t *pixels)
{
    static struct gl_hw_command command;
    static struct render3d_request q;
    static uint32_t golden[64*64];
    struct sw_texture texture={.used=1,.target=GL_TEXTURE_2D,.min=GL_LINEAR,.mag=GL_LINEAR,
        .wrap_s=GL_REPEAT,.wrap_t=GL_REPEAT};
    texture.image[0]=(struct sw_image){.w=64,.h=64,.pixels=pixels,.internal=GL_RGBA};
    struct sampling_model3d saved_sampling=sampling3d;
    sampling3d=(struct sampling_model3d){0}; /* continuous reference fractions reproduce both reviews */
    for (unsigned test=0;test<2;test++) {
        for (unsigned y=0;y<64;y++) for (unsigned x=0;x<64;x++) pixels[y*64+x]=
            test ? ((x==1 && y<2) || (x==3 && y==3) ? ~0u : 0xff000000u) : ((x^y)&1 ? ~0u : 0);
        memset(golden,0,sizeof(golden));
        command=(struct gl_hw_command){.state={.width=64,.height=64,.color=golden,.color_mask=~0u},.count=3};
        static const int uv[2][3][2]={{{-5362,-1766},{13308,-22958},{-23524,13486}},
            {{18450,-4344},{-17516,26844},{-31274,16628}}};
        for (unsigned unit=0;unit<2;unit++) command.state.unit[unit]=(struct sw_unit){.enabled=1,.mode=GL_MODULATE,.texture=&texture};
        for (unsigned i=0;i<3;i++) {
            struct sw_vertex *v=&command.vertices[i];
            *v=(struct sw_vertex){.x=i==1 ? 16*16 : 0,.y=i==2 ? 16*16 : 0,.color={255,255,255,255}};
            for (unsigned unit=0;unit<2;unit++) {
                v->qw[unit]=test ? 1048576 : 524288;
                v->uv[unit][0]=test ? (unit ? 3522 : 1385)+(i==1 ? 32 : 0) : uv[unit][i][0];
                v->uv[unit][1]=test ? (unit ? 3570 : 1190) : uv[unit][i][1];
            }
        }
        sw_triangle(&command.state,command.vertices,command.vertices+1,command.vertices+2);
        unsigned sample=test ? 63*64 : 58*64;
        FULL_CHECK(golden[sample]==(test ? 0xffc8c8c8u : 0xeaeaeaeau));
        struct ciuki_r3d_caps caps; savage3d_backend()->query_caps(&gpu3d,&caps);
        struct render3d_service *services[]={&scratch3d,&reference3d};
        for (unsigned side=0;side<2;side++) {
            uint32_t target;
            FULL_CHECK(!render3d_create_resource(services[side],7,contexts[side],R3D_COLOR,64,64,0,0,&target));
            struct render3d_resource *t=&services[side]->contexts[0].resources[2];
            memcpy(t->shadow,pixels,64*64*4); t->resident=false;
            command.texture[0]=command.texture[1]=handles[side][2];
            FULL_CHECK(!gl_hw_encode(&caps,&command,target,0,0,&q)); q.flags|=R3D_CLEAR_COLOR;
            struct render3d_fence f;
            FULL_CHECK(!render3d_submit(services[side],7,contexts[side],&q,sizeof(q),&f));
            while (services[side]->queued) FULL_CHECK(render3d_step(services[side])==1);
            FULL_CHECK(!render3d_wait(services[side],7,contexts[side],f,0));
            uint32_t image[64*64];
            FULL_CHECK(!render3d_readback(services[side],7,contexts[side],target,image,sizeof(image)));
            FULL_CHECK(oracle_pixel3d(&command,sample%64,sample/64,image[sample]));
            if (!side) FULL_CHECK(image[sample]==(test ? 0xffcbcbcbu : 0xededededu));
            if (!side) printf("review counterexample=%u GL=%08x packet=%08x sample-envelope PASS\n",test,golden[sample],image[sample]);
            FULL_CHECK(!render3d_destroy_resource(services[side],7,contexts[side],target));
        }
    }
    sampling3d=saved_sampling;
}
static void lightmap_precision3d(const uint32_t handles[2][4],const uint32_t contexts[2])
{
    static uint32_t images[2][7][64*64],golden[640*480];
    static uint16_t depth[640*480];
    static struct gl_hw_command g;
    static struct render3d_request q;
    struct render3d_service *services[]={&scratch3d,&reference3d};
    unsigned cases=0;
    for (unsigned pattern=0;pattern<2;pattern++) for (unsigned filter=0;filter<2;filter++)
    for (unsigned winding=0;winding<2;winding++) {
        struct sw_texture textures[2]={{0}};
        uint32_t texture_handles[2][2];
        for (unsigned stage=0;stage<2;stage++) {
            unsigned side=stage ? 32 : 64;
            struct render3d_texture_desc desc={.width=side,.height=side,.format=R3D_ARGB8888,.levels=stage ? 6 : 7};
            textures[stage]=(struct sw_texture){.used=1,.target=GL_TEXTURE_2D,.wrap_s=GL_REPEAT,.wrap_t=GL_REPEAT,
                .min=filter ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST,.mag=GL_LINEAR};
            for (unsigned l=0;l<desc.levels;l++) {
                unsigned n=side>>l;
                for (unsigned y=0;y<n;y++) for (unsigned x=0;x<n;x++) images[stage][l][y*n+x]=pattern ?
                    ((((x+y+l+stage)&1) ? 0xffffff : 0)|0xff000000u) :
                    0xff000000u|((32+x*3+l*7)<<16)|((48+y*3+l*5)<<8)|(64+l*13+stage*31);
                desc.image[l]=(struct render3d_texture_image){images[stage][l],n*n*4,n*4};
                textures[stage].image[l]=(struct sw_image){.w=n,.h=n,.pixels=images[stage][l],.internal=GL_RGBA};
            }
            for (unsigned engine=0;engine<2;engine++)
                FULL_CHECK(!render3d_create_texture(services[engine],7,contexts[engine],&desc,&texture_handles[engine][stage]));
        }
        g=(struct gl_hw_command){.state={.width=640,.height=480,.color=golden,.depth=depth,.color_mask=~0u,
            .depth_test=1,.depth_write=1,.depth_func=GL_LESS},.count=3,
            .clear_mask=GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,.clear_color=0xff102030,.clear_depth=65535};
        for (unsigned stage=0;stage<2;stage++) g.state.unit[stage]=(struct sw_unit){.enabled=1,.mode=GL_MODULATE,.texture=&textures[stage]};
        for (unsigned i=0;i<3;i++) {
            struct sw_vertex *v=g.vertices+i;
            *v=(struct sw_vertex){.x=i==1 ? 16*16 : 0,.y=i==2 ? 16*16 : 0,.z=1000,.color={255,255,255,255}};
            v->qw[0]=v->qw[1]=i==2 ? 838860 : 1048576;
            for (unsigned stage=0;stage<2;stage++) {
                int u=stage ? (i==2 ? 65536 : 0) : (i==1 ? 131072 : 0);
                int t=stage ? (i==1 ? 65536 : 0) : (i==2 ? 131072 : 0);
                v->uv[stage][0]=(int64_t)u*v->qw[stage]/1048576;
                v->uv[stage][1]=(int64_t)t*v->qw[stage]/1048576;
            }
        }
        if (winding) { struct sw_vertex v=g.vertices[1]; g.vertices[1]=g.vertices[2]; g.vertices[2]=v; }
        for (unsigned i=0;i<640*480;i++) { golden[i]=g.clear_color; depth[i]=65535; }
        sw_triangle(&g.state,g.vertices,g.vertices+1,g.vertices+2);
        struct ciuki_r3d_caps caps; savage3d_backend()->query_caps(&gpu3d,&caps);
        for (unsigned engine=0;engine<2;engine++) {
            g.texture[0]=texture_handles[engine][0]; g.texture[1]=texture_handles[engine][1];
            FULL_CHECK(!gl_hw_encode(&caps,&g,handles[engine][0],handles[engine][1],handles[engine][3],&q));
            struct render3d_fence fence;
            FULL_CHECK(!render3d_submit(services[engine],7,contexts[engine],&q,sizeof(q),&fence));
            while (services[engine]->queued) FULL_CHECK(render3d_step(services[engine])==1);
            FULL_CHECK(!render3d_wait(services[engine],7,contexts[engine],fence,0));
            sync3d(services[engine]);
            uint32_t *image=services[engine]->contexts[0].resources[0].shadow;
            uint16_t *z=services[engine]->contexts[0].resources[1].shadow;
            for (unsigned y=464;y<480;y++) for (unsigned x=0;x<16;x++) {
                unsigned at=y*640+x;
                FULL_CHECK((z[at]==65535)==(depth[at]==65535));
                FULL_CHECK(abs((int)z[at]-depth[at])<=1);
                if (z[at]!=65535) FULL_CHECK(oracle_pixel3d(&g,x,y,image[at]));
            }
            for (unsigned stage=0;stage<2;stage++) FULL_CHECK(!render3d_destroy_resource(services[engine],7,contexts[engine],texture_handles[engine][stage]));
        }
        cases++;
    }
    printf("Quake base/lightmap: %u independent 64/32 mip-chain checker/ramp cases, varying W, both windings, nearest-mip/trilinear sample envelope PASS\n",cases);
}
static void large_batch3d(void)
{
    prepare(32); m.reg[0x48578/4]=0;
    restore_fixture3d();
    memset(ram3d,0x7a,sizeof(ram3d)); count3d=corruption3d=draw3d=copy3d=0;
    dropping3d=bad_restore3d=false;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,.texture_bytes=480*1024,.mode_width=640,.mode_height=480,
        .memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap);
    render3d_init(&reference3d,&host,42,0,0,(struct render3d_extent){0});
    struct render3d_service *services[]={&scratch3d,&reference3d};
    uint32_t context[2],handles[2][4];
    const unsigned kinds[]={R3D_COLOR,gpu3d.depth24_testing ? R3D_D24S8 : R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR};
    uint32_t pixels[64*64];
    for (unsigned i=0;i<64*64;i++) pixels[i]=0xff000000u|((i&63)*3<<16)|((i/64)*3<<8)|96;
    for (unsigned side=0;side<2;side++) {
        FULL_CHECK(!render3d_create_context(services[side],7,side ? R3D_SOFTWARE : R3D_HARDWARE_REQUIRED,&context[side]));
        for (unsigned i=0;i<4;i++) FULL_CHECK(!render3d_create_resource(services[side],7,context[side],kinds[i],
            i==2 ? 64 : 640,i==2 ? 64 : 480,i==2 ? pixels : 0,i==2 ? sizeof(pixels) : 0,&handles[side][i]));
    }
    static struct render3d_request q;
    q=(struct render3d_request){.flags=R3D_FEATURES|R3D_TEXTURE1,.count=768,.clear_color=0xff102030,.clear_depth=65535};
    q.state.sampler[0]=q.state.sampler[1]=(struct render3d_sampler){R3D_MODULATE,R3D_BILINEAR,0,0};
    for (unsigned triangle=0;triangle<256;triangle++) for (unsigned v=0;v<3;v++) {
        unsigned i=triangle*3+v,x=(triangle%32)*16+(v==1 ? 16 : 0),y=(triangle/32)*16+(v==2 ? 16 : 0);
        q.vertices[i]=(struct render3d_vertex){x<<16,y<<16,1000,32768u<<v,0xffe0c0a0u,v==1 ? 49152 : 16384,v==2 ? 49152 : 16384};
        q.uv1[i][0]=q.vertices[i].v; q.uv1[i][1]=q.vertices[i].u;
    }
    m.fifo_model=true; m.exact_clock=true; m.fifo_drain=8;
    test_engine.io.read32=read_pressure3d; pressure_reads3d=0; m.fifo_used=m.fifo_peak=0;
    uint64_t before_packets=gpu3d.packets,before_waits=test_engine.fifo_waits,start=m.us;
    struct render3d_fence fence;
    unsigned rejected_writes=writes3d;
    q.target=handles[0][0]; q.depth=handles[0][1]; q.texture=q.texture1=handles[0][2]; q.copy_target=handles[0][3];
    q.count=R3D_VERTICES+3;
    FULL_CHECK(render3d_submit(&scratch3d,7,context[0],&q,sizeof(q),&fence)==-EINVAL);
    q.count=R3D_VERTICES;
    struct render3d_vertex saved[15]; memcpy(saved,q.vertices,sizeof(saved));
    for (unsigned i=0;i<15;i++) {
        q.vertices[i].x=i%3==1 ? 640<<16 : 0;
        q.vertices[i].y=i%3==2 ? 480<<16 : 0;
    }
    FULL_CHECK(render3d_submit(&scratch3d,7,context[0],&q,sizeof(q),&fence)==-EAGAIN);
    memcpy(q.vertices,saved,sizeof(saved));
    FULL_CHECK(writes3d==rejected_writes && !scratch3d.queued && !gpu3d.lost);
    for (unsigned side=0;side<2;side++) {
        q.target=handles[side][0]; q.depth=handles[side][1]; q.texture=q.texture1=handles[side][2]; q.copy_target=handles[side][3];
        FULL_CHECK(!render3d_submit(services[side],7,context[side],&q,sizeof(q),&fence));
        if (!side) { struct render3d_fence extra; FULL_CHECK(render3d_submit(services[side],7,context[side],&q,sizeof(q),&extra)==-EAGAIN); }
        unsigned steps=0;
        while (services[side]->queued) { FULL_CHECK(render3d_step(services[side])==1); FULL_CHECK(++steps<100000); }
        FULL_CHECK(!render3d_wait(services[side],7,context[side],fence,0));
    }
    struct render3d_resource *hw[R3D_REFS],*ref[R3D_REFS];
    for (unsigned i=0;i<4;i++) { hw[i]=&scratch3d.contexts[0].resources[i]; ref[i]=&reference3d.contexts[0].resources[i]; }
    sync3d(&scratch3d);
    for (unsigned i=0;i<640*480;i++) {
        uint32_t a=((uint32_t *)hw[0]->shadow)[i],b=((uint32_t *)ref[0]->shadow)[i];
        FULL_CHECK(a==((uint32_t *)hw[3]->shadow)[i]);
        FULL_CHECK((a==q.clear_color)==(b==q.clear_color));
        for (unsigned shift=0;shift<32;shift+=8) FULL_CHECK(abs((int)(a>>shift&255)-(int)(b>>shift&255))<=2);
        FULL_CHECK(abs((int)((uint16_t *)hw[1]->shadow)[i]-(int)((uint16_t *)ref[1]->shadow)[i])<=1);
    }
    FULL_CHECK(draw3d==256 && copy3d==1 && test_engine.fifo_waits>before_waits && m.fifo_peak<=32 && !m.fifo_used);
    /* Each batch has one event; state/clear/restore retain their small events.
     * fx-savage3d: mask, 2 clears, 17 state, batch, copy, then the restore of
     * the 2D-shared mask and PBD/SBD only (no 3D state re-emission). */
    FULL_CHECK(gpu3d.packets-before_packets==24);
    printf("large batch: 256 triangles/7168 words, one batch fence, FIFO peak=%u waits=%llu synthetic_us=%llu, scalar golden PASS\n",
        m.fifo_peak,(unsigned long long)(test_engine.fifo_waits-before_waits),(unsigned long long)(m.us-start));
    unsigned before=writes3d;
    uint32_t invalid[28]={0x80030008};
    FULL_CHECK(savage2d_render3d_batch(&test_engine,invalid,27)==-EINVAL && writes3d==before);
    invalid[0]=0x9601001e;
    FULL_CHECK(savage2d_render3d_batch(&test_engine,invalid,28)==-EINVAL && writes3d==before);
    m.fifo_model=false;
    projective3d(handles,context,pixels);
    review_counterexamples3d(handles,context,pixels);
    lightmap_precision3d(handles,context);
    /* f7-15 lead decision: a hardware frame stays in VRAM. The job itself
     * reads nothing back, even on a slow bus; one on-demand download (READ)
     * publishes every row, yields the presenter between 128-read windows and
     * has one absolute 200 ms deadline that no window restarts. */
    q=(struct render3d_request){.target=handles[0][0],.copy_target=handles[0][3],.flags=R3D_COPY};
    gpu3d.job_yield=job_yield3d; job_yields3d=0;
    read_delay3d=1;
    unsigned reads_before=memory3d;
    FULL_CHECK(!render3d_submit(&scratch3d,7,context[0],&q,sizeof(q),&fence));
    FULL_CHECK(render3d_step(&scratch3d)==1 && !scratch3d.queued);
    FULL_CHECK(!render3d_wait(&scratch3d,7,context[0],fence,0));
    struct render3d_resource *linear=&scratch3d.contexts[0].resources[3];
    unsigned copy_job_reads=memory3d-reads_before;
    /* fx-glperf2: the presentation COPY job is deferred (no device access);
     * the READ below executes it, sampling the colour and linear guards. */
    FULL_CHECK(linear->stale && !copy_job_reads && linear->front==R3D_FRONT_DEFERRED);
    FULL_CHECK(!m.reg[0x850c/4] && !m.reg[0x48c40/4] && !m.reg[0x48c24/4]);
    read_delay3d=0;
    static uint32_t frame_copy[640*480];
    reads_before=memory3d;
    FULL_CHECK(!render3d_readback(&scratch3d,7,context[0],handles[0][3],frame_copy,sizeof(frame_copy)) && !linear->stale);
    FULL_CHECK(memory3d-reads_before==2*32+640*480+2048 && job_yields3d==640*480/128-1);
    FULL_CHECK(linear->front==R3D_FRONT_NONE && scratch3d.materialized_copies==1);
    static uint32_t color_copy[640*480];
    FULL_CHECK(!render3d_readback(&scratch3d,7,context[0],handles[0][0],color_copy,sizeof(color_copy)));
    FULL_CHECK(!memcmp(frame_copy,color_copy,sizeof(frame_copy)));
    /* A second READ of an unchanged copy reads no VRAM. */
    reads_before=memory3d;
    FULL_CHECK(!render3d_readback(&scratch3d,7,context[0],handles[0][3],frame_copy,sizeof(frame_copy)) && memory3d==reads_before);
    FULL_CHECK(!render3d_submit(&scratch3d,7,context[0],&q,sizeof(q),&fence));
    FULL_CHECK(render3d_step(&scratch3d)==1 && linear->stale);
    read_delay3d=1;
    uint64_t download_start=m.us;
    /* fx-q3-savage: the bound ends a slice (-EAGAIN, progress kept), not
     * the context; the next READ resumes and completes. */
    FULL_CHECK(render3d_readback(&scratch3d,7,context[0],handles[0][3],frame_copy,sizeof(frame_copy))==-EAGAIN);
    uint64_t download_us=m.us-download_start;
    FULL_CHECK(download_us>=SAVAGE3D_READBACK_US && download_us<SAVAGE3D_READBACK_US+2000);
    FULL_CHECK(linear->stale && linear->transferred);
    unsigned resumed=0; int read_e;
    do { read_e=render3d_readback(&scratch3d,7,context[0],handles[0][3],frame_copy,sizeof(frame_copy)); resumed++; }
    while (read_e==-EAGAIN && resumed<16);
    read_delay3d=0;
    FULL_CHECK(!read_e && !linear->stale && !linear->transferred);
    FULL_CHECK(!render3d_wait(&scratch3d,7,context[0],fence,0));
    FULL_CHECK(!scratch3d.quarantined && !gpu3d.lost && gpu3d.fullsize_qualified &&
        test_engine.cpu_safe && !test_engine.event_pending && !test_engine.quarantined);
    FULL_CHECK(!m.reg[0x850c/4] && !m.reg[0x48c40/4] && !m.reg[0x48c24/4]);
    gpu3d.job_yield=0;
    uint32_t fresh_context,fresh_target;
    FULL_CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&fresh_context));
    FULL_CHECK(!render3d_create_resource(&scratch3d,7,fresh_context,R3D_COLOR,16,16,0,0,&fresh_target));
    q=(struct render3d_request){.target=fresh_target,.flags=R3D_CLEAR_COLOR,.clear_color=0xff123456};
    FULL_CHECK(!render3d_submit(&scratch3d,7,fresh_context,&q,sizeof(q),&fence));
    FULL_CHECK(render3d_step(&scratch3d)==1 && !render3d_wait(&scratch3d,7,fresh_context,fence,0));
    printf("GPU-resident frame: deferred COPY job reads %u words; on-demand READ 640x480 with %u presenter yields; unchanged copy re-read free; slow bus stops at %llu us (200 ms absolute) restored without quarantine PASS\n",
        copy_job_reads,640*480/128-1,(unsigned long long)download_us);
    puts("bounded CPU readback: nominal completes; 1 us/read hits total deadline with every chunk under 1 ms; restores without quarantine PASS");
    FULL_CHECK(!render3d_close(&scratch3d) && !render3d_close(&reference3d) && !allocations3d); finish();
}
#include "savage3d_shader.inc"
static unsigned attachment_phases3d;
static void attachment_phase3d(void *ctx,const char *name,unsigned index,bool begin,int error)
{
    (void)ctx; (void)error;
    FULL_CHECK(!locks && !drawing && !accel_inflight);
    FULL_CHECK(!strcmp(name,gpu3d.depth24_testing ? "d24s8" : "rgb565"));
    if (begin) { FULL_CHECK(index==attachment_phases3d+1); attachment_phases3d++; }
}
/* Engine masked clears never read-modify-write CPU pixels. */
static int clear_job3d(unsigned flags,uint32_t depth,unsigned mask,unsigned value)
{
    struct render3d_resource *r[R3D_REFS]={&scratch3d.contexts[0].resources[0],&scratch3d.contexts[0].resources[1]};
    struct render3d_request *q=(void *)scratch3d.ring[0];
    memset(q,0,sizeof(*q)); q->flags=flags; q->clear_depth=depth;
    q->stencil.write_mask=mask; q->stencil.clear=value;
    const struct render3d_backend *b=savage3d_backend();
    FULL_CHECK(!b->validate(&gpu3d,q,r));
    uint32_t tile=m.reg[0x48c40/4],agd=m.reg[0x850c/4];
    FULL_CHECK(!b->enter(&gpu3d));
    int e=b->execute(&gpu3d,q,r);
    /* The clear stays in VRAM (f7-15); the fixture downloads it on demand. */
    if (!e) e=b->download(&gpu3d,r[1]);
    FULL_CHECK(!b->idle(&gpu3d)); b->leave(&gpu3d);
    FULL_CHECK(!locks && !drawing && !accel_inflight && !gpu3d.lost && !test_engine.quarantined);
    FULL_CHECK(m.reg[0x48c40/4]==tile && m.reg[0x850c/4]==agd); /* job restoration */
    return e;
}
static void runtime_partial3d(unsigned w,unsigned h)
{
    const uint32_t *z=scratch3d.contexts[0].resources[1].shadow;
    uint32_t saved_mask=m.reg[0x8128/4];
    FULL_CHECK(!clear_job3d(R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL,0x111111,255,0xa5));
    for (unsigned i=0;i<w*h;i++) FULL_CHECK(z[i]==0xa5111111u);
    FULL_CHECK(!clear_job3d(R3D_CLEAR_DEPTH,0x345678,0,0));
    for (unsigned i=0;i<w*h;i++) FULL_CHECK(z[i]==0xa5345678u);
    FULL_CHECK(!clear_job3d(R3D_CLEAR_STENCIL,0,0x0f,0x5a));
    for (unsigned i=0;i<w*h;i++) FULL_CHECK(z[i]==0xaa345678u);
    FULL_CHECK(m.reg[0x8128/4]==saved_mask);
    /* Every 128-read chunk fits 1 ms, but the whole download misses the 200 ms deadline. */
    read_delay3d=1;
    uint64_t start=m.us;
    int e=clear_job3d(R3D_CLEAR_DEPTH,0x222222,0,0);
    uint64_t elapsed=m.us-start; read_delay3d=0;
    /* fx-q3-savage: the bound ends a resumable slice; finish the download. */
    FULL_CHECK(e==-EAGAIN && elapsed<SAVAGE3D_READBACK_US+10000);
    FULL_CHECK(m.reg[0x8128/4]==saved_mask);
    const struct render3d_backend *b=savage3d_backend();
    struct render3d_resource *depth=&scratch3d.contexts[0].resources[1];
    read_delay3d=1;
    for (unsigned i=0;i<16 && e==-EAGAIN;i++) {
        FULL_CHECK(!b->enter(&gpu3d)); e=b->download(&gpu3d,depth);
        FULL_CHECK(!b->idle(&gpu3d)); b->leave(&gpu3d);
    }
    read_delay3d=0;
    FULL_CHECK(!e && !depth->transferred);
    for (unsigned i=0;i<w*h;i++) FULL_CHECK(z[i]==0xaa222222u);
    printf("runtime masked D24S8 %ux%u: engine preserves components/bits/mask; readback slice at %llu us resumed to completion without quarantine PASS\n",
        w,h,(unsigned long long)elapsed);
}
static void attachments3d(unsigned w,unsigned h,bool d24,unsigned fault,bool paced)
{
    if (shard_skip3d()) return;
    prepare(32); m.reg[0x48578/4]=0; m.exact_clock=true;
    restore_fixture3d();
    memset(ram3d,0x7a,sizeof(ram3d));
    draw3d=copy3d=writes3d=memory3d=count3d=corruption3d=0;
    dropping3d=bad_restore3d=false; attachment_fault3d=0;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .mode_width=w,.mode_height=h,.texture_bytes=480*1024,.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d},
        .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,.fullsize_testing=true,
        .depth24_testing=d24,.color565_testing=!d24};
    if (w==1024 && d24) {
        static uint8_t census_vram[12382208];
        memset(census_vram,0x7a,sizeof(census_vram)); ram_storage3d=census_vram;
        gpu3d.heap=(struct render3d_extent){3145728,sizeof(census_vram)};
        gpu3d.texture_bytes=2887680;
        FULL_CHECK(gpu3d.heap.first+gpu3d.heap.bytes==15532032-4096);
    }
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    fullsize_resources3d(&scratch3d,&host,w,h,true);
    fullsize_resources3d(&reference3d,&host,w,h,false);
    gpu3d.fullsize_testing=false; gpu3d.consumer=&scratch3d;
    attachment_fault3d=fault<=2 ? fault : 0;
    /* fx-t31 (T23 img31c BOOT.LOG 352/485 and 357/490): the chip stores
     * 24-bit Z with 16 significant bits of the float it was sent (7: input
     * 0.5-2^-25 -> raw 7FFF80, read back 0080007F against 00800000), and
     * its one-level RGB deviation at the 5-bit boundary of an RGB565
     * target (8: 8-bit 20 -> 1f packs to 3 against 4: ff182429 vs ff212429). */
    d24_significant_bits3d=fault==7 || fault==10 ? 16 : fault==9 ? 15 : 0;
    gate_bias3d=fault==8 ? -1 : 0;
    /* fx-t34 (T23 img34 5310: D24S8 phase 5 at 0:0, 00119586 against
     * 001158df): 10 is the T23's sample point, 1/8 pixel above the centre
     * (Mesa's SUBPIXEL_Y, sampling_model3d.integer_center), with its 16
     * significant Z bits. */
    sampling3d.integer_center=fault==10;
    if (fault==3) corruption3d=1;
    if (fault==4) corruption3d=2;
    if (fault==5) bad_restore3d=true;
    if (fault==6) read_delay3d=SAVAGE3D_PROBE_PHASE_US/64+1;   /* fx-savprobe: a stopped bus (64-read rows) */
    qualification_yields3d=attachment_phases3d=0;
    if (paced) { gpu3d.probe_checkpoint=qualification_checkpoint3d; gpu3d.probe_phase=attachment_phase3d; }
    int e=d24 ? savage3d_depth24_probe(&gpu3d,&reference3d) : savage3d_color565_probe(&gpu3d,&reference3d);
    FULL_CHECK(fault!=5 || restore_drops3d);
    gpu3d.probe_checkpoint=0; gpu3d.probe_phase=0;
    /* fx-t31: 7 (the chip's 16 significant bits) and 8 (one level at a
     * 565 boundary) qualify under the exact models; 9 (a 15-bit chip) is
     * refused (b460443b3 and now). */
    bool expected_success=!fault || fault==7 || fault==8 || fault==10;
    if (fault>=7 && fault<=10) printf("img31 attachment %s %ux%u fault=%u: error=%d expected=%08x actual=%08x depth_error=%u x=%d y=%d\n",
        d24 ? "D24S8" : "RGB565",w,h,fault,e,gpu3d.expected,gpu3d.actual,gpu3d.max_depth_error,
        gpu3d.fail_valid ? (int)gpu3d.fail_x : -1,gpu3d.fail_valid ? (int)gpu3d.fail_y : -1);
    if (e && expected_success) fprintf(stderr,"attachment d24=%u %ux%u paced=%u error=%d expected=%08x actual=%08x zerror=%u\n",
        d24,w,h,paced,e,gpu3d.expected,gpu3d.actual,gpu3d.max_depth_error);
    FULL_CHECK((e==0)==expected_success);
    FULL_CHECK((d24 ? gpu3d.depth24_qualified : gpu3d.color565_qualified)==expected_success);
    if (fault==7) FULL_CHECK(gpu3d.max_depth_error>=127 && gpu3d.max_depth_error<=256);
    if (fault==9) FULL_CHECK(e==-EILSEQ && !gpu3d.depth24_qualified && !gpu3d.lost);
    /* The T23's own difference: one eighth of phase 5's 124407 per row. */
    if (fault==10) FULL_CHECK(gpu3d.max_depth_error>=15000 && gpu3d.max_depth_error<=15600);
    if (fault==1 || fault==2 || fault==4) FULL_CHECK(e==-EILSEQ && !gpu3d.lost && gpu3d.fullsize_qualified);
    if (fault==3 || fault==5) FULL_CHECK(gpu3d.lost && test_engine.quarantined);
    if (fault==6) FULL_CHECK(e==-ETIMEDOUT && !gpu3d.lost);
    /* Paced: one begin/end record per phase and checkpoints with every
     * window restored and the presenter released (qualification_checkpoint3d). */
    if (paced && !fault) FULL_CHECK(qualification_yields3d && attachment_phases3d==(d24 ? 33u : 4u));
    attachment_fault3d=read_delay3d=corruption3d=0; bad_restore3d=false;
    d24_significant_bits3d=0; gate_bias3d=0; sampling3d.integer_center=false;
    if (d24 && !fault && !paced && w==640) runtime_partial3d(w,h);
    FULL_CHECK(!render3d_close(&scratch3d) && !render3d_close(&reference3d) && !allocations3d);
    finish(); ram_storage3d=0;
    printf("attachment format=%s %ux%u fault=%u paced=%u phases=%u checkpoints=%u result=%d PASS\n",
        d24 ? "D24S8" : "RGB565",w,h,fault,paced,attachment_phases3d,qualification_yields3d,e);
}
static void attachment_suite3d(void)
{
    attachments3d(640,480,true,0,false); attachments3d(800,600,true,0,false);
    attachments3d(640,480,false,0,false); attachments3d(1024,768,false,0,false);
    attachments3d(640,480,true,0,true); attachments3d(800,600,true,0,true);
    attachments3d(1024,768,false,0,true);
    for (unsigned fault=1;fault<=6;fault++) { attachments3d(64,64,true,fault,false); attachments3d(64,64,true,fault,true); }
}
static void fullsize_suite3d(void)
{
    fullsize3d(640,480,0); fullsize3d(800,600,0); fullsize3d(1024,768,0);
    for (unsigned fault=1;fault<=13;fault++) fullsize3d(640,480,fault);
    for (unsigned fault=14;fault<=17;fault++) fullsize3d(64,64,fault);
}
