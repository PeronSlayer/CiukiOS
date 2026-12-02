/* SPDX-License-Identifier: MIT
 * Verified Mesa packet shapes use the qualified owner's existing bounded
 * FIFO/event path. The bus is mocked; no silicon timing is inferred. */
#include "savage2d_fixture.inc"
static unsigned emitted;
static bool mask_data;
static uint32_t mask_value;
static bool hold_events,advance_events,release_fifo;
static uint16_t tags[128];
static const uint32_t invalid_more[]={0x9601001eu,0,0x12345678};
static unsigned tag_count,tag_next;
static void mesa_write(void *ctx,uint32_t offset,uint32_t value)
{
    struct model *p=ctx;
    if(offset<SAVAGE_BCI || offset>=SAVAGE_BCI+128) { model_write(ctx,offset,value);return; }
    emitted++;
    if(mask_data) { mask_value=value;mask_data=false; }
    else if(value==0x960100d7u) mask_data=true;
    if((value&0xffff0000u)==0x98000000u) {
        if (hold_events) { CHECK(tag_count<ARRAY_SIZE(tags)); tags[tag_count++]=(uint16_t)value; }
        else p->reg[SAVAGE_EVENT_STATUS/4]=value&65535u;
    }
}
static int async_delay(void *ctx,uint32_t us)
{
    if (advance_events && tag_next<tag_count) m.reg[SAVAGE_EVENT_STATUS/4]=tags[tag_next++];
    if (release_fifo) m.fifo_used=0;
    return model_delay(ctx,us);
}
static void stale_events(void)
{
    const uint32_t command[]={0x9601001eu,0};
    for (unsigned shadow=0;shadow<2;shadow++) for (unsigned wrap=0;wrap<2;wrap++) {
        prepare(32); m.exact_clock=true; test_engine.render3d_qualified=true;
        struct savage2d *s=&test_engine;
        s->io.write32=mesa_write; s->io.delay_us=async_delay;
        hold_events=true; tag_count=tag_next=0; advance_events=release_fifo=false;
        uint16_t base=wrap ? 65534u : 0x573fu;
        uint16_t stale=wrap ? 65500u : 0x570eu;
        volatile uint32_t page[1024]={0};
        m.reg[SAVAGE_EVENT_STATUS/4]=base;
        unsigned done=0;
        CHECK(!savage2d_drm_queue(s,command,2,&done,true));
        CHECK(!savage2d_drm_queue(s,command,2,&done,false));
        uint64_t deadline=s->drm_ring[s->drm_head].deadline;
        s->shadow=page; s->shadow_on=shadow!=0;
        m.reg[SAVAGE_EVENT_STATUS/4]=stale; page[1]=stale;
        unsigned writes=emitted;
        for (unsigned i=0;i<8;i++) CHECK(!savage2d_drm_poll(s));
        CHECK(!s->quarantined && s->drm_count==2 && !s->drm_done &&
            s->drm_observed==base && s->drm_stale_events==8 && emitted==writes &&
            s->drm_ring[s->drm_head].deadline==deadline && !s->cpu_safe);
        m.reg[SAVAGE_EVENT_STATUS/4]=tags[0]; page[1]=tags[0];
        CHECK(!savage2d_drm_poll(s) && s->drm_done==1 && s->drm_count==1);
        m.reg[SAVAGE_EVENT_STATUS/4]=stale; page[1]=stale;
        CHECK(!savage2d_drm_poll(s) && s->drm_done==1 && s->drm_count==1);
        m.reg[SAVAGE_EVENT_STATUS/4]=tags[1]; page[1]=tags[1];
        CHECK(!savage2d_drm_finish(s) && s->drm_done==2 && s->cpu_safe);
        s->shadow_on=false; s->shadow=NULL;
        hold_events=false; finish();
    }
    /* A permanently old observation still expires the original bound. */
    prepare(32); m.exact_clock=true; test_engine.render3d_qualified=true;
    struct savage2d *s=&test_engine; s->io.write32=mesa_write; s->io.delay_us=async_delay;
    hold_events=true; tag_count=tag_next=0;
    m.reg[SAVAGE_EVENT_STATUS/4]=0x573fu; unsigned done=0;
    CHECK(!savage2d_drm_queue(s,command,2,&done,true));
    m.reg[SAVAGE_EVENT_STATUS/4]=0x570eu;
    CHECK(savage2d_drm_wait(s,1)==-EIO && s->quarantined && !s->drm_done &&
        !strcmp(s->reason,"event_timeout"));
    hold_events=false; finish();
    puts("fx-savagehang: older MMIO/shadow tags across ffff/1 never retire work or renew deadlines; later issued tags complete, persistent stale reads time out PASS");
}
static void async_fifo(void)
{
    prepare(32);m.exact_clock=true;test_engine.render3d_qualified=true;
    struct savage2d *s=&test_engine;s->io.write32=mesa_write;s->io.delay_us=async_delay;
    hold_events=true;tag_count=tag_next=0;advance_events=release_fifo=false;
    const uint32_t command[]={0x9601001eu,0};unsigned done=0;
    m.reg[SAVAGE_EVENT_STATUS/4]=65534;
    unsigned reads=m.event_reads;
    CHECK(!savage2d_drm_queue(s,command,2,&done,true) && done==2);
    CHECK(s->drm_count==1 && !s->cpu_safe && s->event_pending && s->drm_done==0);
    CHECK(!savage2d_drm_queue(s,command,2,&done,false));
    CHECK(tags[0]==65535 && tags[1]==1 && m.event_reads==reads+1);
    CHECK(!savage2d_drm_poll(s) && !s->drm_done); /* repeated baseline */
    m.reg[SAVAGE_EVENT_STATUS/4]=tags[0];
    CHECK(!savage2d_drm_wait(s,1) && s->drm_done==1 && s->drm_count==1 && !s->cpu_safe && s->event_pending);
    m.reg[SAVAGE_EVENT_STATUS/4]=tags[1];
    CHECK(!savage2d_drm_finish(s) && s->drm_done==2 && s->cpu_safe && !s->event_pending);
    /* Synchronous 2D/restore changes the physical baseline between batches. */
    m.reg[SAVAGE_EVENT_STATUS/4]=99;
    CHECK(!savage2d_drm_queue(s,command,2,&done,true) && tags[2]==100 && s->drm_tail==3);
    m.reg[SAVAGE_EVENT_STATUS/4]=tags[2];CHECK(!savage2d_drm_finish(s));
    tag_count=tag_next=0;
    for (unsigned i=0;i<SAVAGE_DRM_RING;i++) CHECK(!savage2d_drm_queue(s,command,2,&done,false));
    CHECK(s->drm_count==SAVAGE_DRM_RING && s->drm_done==3);
    CHECK(s->drm_high_water==SAVAGE_DRM_RING);
    advance_events=true;
    CHECK(!savage2d_drm_queue(s,command,2,&done,false));
    CHECK(s->drm_count==SAVAGE_DRM_RING && s->drm_done==4 && !s->cpu_safe);
    advance_events=false;m.reg[SAVAGE_EVENT_STATUS/4]=tags[tag_count-1];
    CHECK(!savage2d_drm_finish(s) && s->drm_done==68);
    /* A full hardware FIFO waits for capacity, without overflowing it. */
    m.fifo_model=true;m.fifo_used=32;m.fifo_drain=0;release_fifo=true;
    unsigned waits=s->fifo_waits;
    CHECK(!savage2d_drm_queue(s,command,2,&done,false) && s->fifo_waits>waits);
    CHECK(s->fifo_used_max==32 && s->fifo_samples && s->fifo_wait_us>0);
    m.fifo_model=false;release_fifo=false;
    m.reg[SAVAGE_EVENT_STATUS/4]=tags[tag_count-1];CHECK(!savage2d_drm_finish(s));
    /* fx-q3cpu round 4: a continued faked-DMA flush (savage2d_drm_queue_more)
     * goes to the BCI with no fence, no tag and no ring slot; the control's
     * last flush is fenced and its ticket covers both. */
    m.reg[SAVAGE_EVENT_STATUS/4]=500;tag_count=tag_next=0;
    uint64_t tail=s->drm_tail,unfenced=s->drm_unfenced;unsigned more_before=emitted;
    CHECK(!savage2d_drm_queue_more(s,command,2,&done,false) && done==2 && emitted==more_before+2);
    CHECK(!tag_count && s->drm_tail==tail && !s->drm_count && !s->cpu_safe && s->drm_unfenced==unfenced+2);
    CHECK(!savage2d_drm_queue_more(s,command,2,&done,false) && !tag_count && s->drm_tail==tail);
    CHECK(!savage2d_drm_queue(s,command,2,&done,false) && tag_count==1 && tags[0]==501 && s->drm_tail==tail+1);
    CHECK(emitted==more_before+2+2+2+2); /* six command words and one WAIT+EVENT fence */
    m.reg[SAVAGE_EVENT_STATUS/4]=tags[0];CHECK(!savage2d_drm_finish(s) && s->drm_done==tail+1 && s->cpu_safe);
    CHECK(savage2d_drm_queue_more(s,invalid_more,3,&done,true)==-EINVAL && !done);
    tag_count=tag_next=0;
    unsigned before=emitted;const uint32_t invalid[]={0x9601001eu,0,0x12345678};
    CHECK(savage2d_drm_queue(s,invalid,3,&done,true)==-EINVAL && !done && emitted==before);
    /* Real presenter is released, drawing/generation/accelerator pin remains. */
    CHECK(!fbdev_render3d_enter(42));fbdev_render3d_park();
    CHECK(!locks && accel_inflight && drawing==PRESENT_BUSY);
    CHECK(fbdev_change_begin()==-EBUSY);
    CHECK(fbdev_render3d_resume(43)==-EIO && !locks && accel_inflight);
    waits=s->idle_waits;
    CHECK(!fbdev_render3d_resume(42) && locks==1 && s->idle_waits==waits);
    fbdev_render3d_leave();CHECK(!accel_inflight && !drawing && !locks);
    hold_events=false;finish();
    puts("Async PIO: deferred return, prefix waits, physical ffff/wrap/baseline, full rings/FIFO, unfenced continuation covered by the next fence, invalid tail and retained framebuffer pin PASS");
    for (unsigned variant=0;variant<4;variant++) {
        prepare(32);m.exact_clock=true;test_engine.render3d_qualified=true;
        s=&test_engine;s->io.write32=mesa_write;s->io.delay_us=async_delay;
        hold_events=true;tag_count=tag_next=0;m.reg[SAVAGE_EVENT_STATUS/4]=12;
        CHECK(!savage2d_drm_queue(s,command,2,&done,true));
        uint64_t deadline=s->drm_ring[s->drm_head].deadline;
        CHECK(!savage2d_drm_poll(s) && s->drm_ring[s->drm_head].deadline==deadline);
        if (!variant) m.reg[SAVAGE_EVENT_STATUS/4]=0;
        if (variant==1) m.reg[SAVAGE_EVENT_STATUS/4]=UINT32_MAX;
        if (variant==2) m.reg[SAVAGE_EVENT_STATUS/4]=999;
        if (variant==3) m.frozen=true;
        CHECK((variant==3 ? savage2d_drm_wait(s,s->drm_tail) : savage2d_drm_poll(s))==-EIO);
        CHECK(s->quarantined && !s->drm_done && s->drm_count==1);
        before=emitted;CHECK(savage2d_drm_queue(s,command,2,&done,true)==-EIO && emitted==before);
        hold_events=false;finish();
    }
    prepare(32);m.exact_clock=true;test_engine.render3d_qualified=true;
    s=&test_engine;s->io.write32=mesa_write;
    m.fifo_model=true;m.fifo_used=32;m.fifo_drain=0;
    before=emitted;
    CHECK(savage2d_drm_queue(s,command,2,&done,true)==-EIO && !done && emitted==before);
    CHECK(s->quarantined && !s->drm_tail && !s->drm_done);
    finish();
    puts("Async PIO: reset-zero, dead/unrecorded event, frozen-clock poll bound, invalidated tickets and quarantine no-write PASS");
}
/* fx-gq3 (T23 dc333585): a hung engine under the retained Mesa ring is
 * named before the CR66 reset touches it, with the presenter released and
 * a flush sleep, and a ring event that is half its bound late is named
 * while the wait still runs. Before fx-gq3 render3d_hang reset the chip
 * first and its fault record waited for the presenter: a reset that never
 * returned (the T23's frozen first match frame) left no line. */
static char notices[4][256];
static unsigned notice_count,notice_flush[4],notice_reset_phase[4],notice_cr_writes[4];
static void record_notice(void *ctx,const char *line,unsigned flush_ms)
{
    CHECK(ctx==&m && notice_count<4);
    snprintf(notices[notice_count],sizeof(notices[0]),"%s",line);
    notice_flush[notice_count]=flush_ms;
    notice_reset_phase[notice_count]=m.reset_phase;   /* 0: no CR66 pulse yet */
    notice_cr_writes[notice_count]=m.cr_writes;
    notice_count++;
}
static unsigned notice_locks_seen,notice_lines_seen;
static bool notice_claim_kept;
static void notice_log_cost(const char *line)
{
    if (!strstr(line,"3d-hang probe")) return;
    notice_lines_seen++; notice_locks_seen=locks;
    notice_claim_kept=accel_inflight && drawing==PRESENT_BUSY;
}
static void hang_notice(void)
{
    prepare(32);m.exact_clock=true;test_engine.render3d_qualified=true;
    struct savage2d *s=&test_engine;s->io.write32=mesa_write;s->io.delay_us=async_delay;
    hold_events=true;tag_count=tag_next=0;advance_events=release_fifo=false;
    notice_count=0;memset(notices,0,sizeof(notices));
    s->stream_notice=record_notice;s->stream_notice_arg=&m;
    const uint32_t command[]={0x9601001eu,0};unsigned done=0;
    m.reg[SAVAGE_EVENT_STATUS/4]=40;
    CHECK(!savage2d_drm_queue(s,command,2,&done,true) && s->drm_count==1);
    CHECK(!notice_count);   /* a queued batch is no notice */
    m.reset_phase=0;        /* the start's own CR66 pulse is not this hang's */
    /* The tag never arrives: event-late at half the 500 ms bound, then the
     * hang named before the first CR66 write, then the reset. */
    CHECK(savage2d_drm_wait(s,s->drm_tail)==-EIO && s->quarantined);
    if (notice_count!=2) for (unsigned i=0;i<notice_count;i++) fprintf(stderr,"notice %u: %s\n",i,notices[i]);
    CHECK(notice_count==2 && s->late_notices==1 && s->hang_notices==1);
    CHECK(!strncmp(notices[0],"[accel] savage event-late ticket=1 done=0 tail=1 ring=1 observed=0028 ",70) && !notice_flush[0]);
    unsigned long long waited=0;
    const char *w=strstr(notices[0]," waited_us="); CHECK(w && sscanf(w," waited_us=%llu",&waited)==1);
    CHECK(waited>=250000 && waited<500000 && strstr(notices[0]," bound_us=500000"));
    CHECK(!strncmp(notices[1],"[accel] savage 3d-hang reason=event_timeout ",44) && strstr(notices[1]," expected=0029 ring=1 done=0 tail=1 ") &&
          strstr(notices[1]," reset=next") && notice_flush[1]==100);
    CHECK(!notice_reset_phase[0] && !notice_reset_phase[1]);
    CHECK(m.reset_phase && m.cr_writes>notice_cr_writes[1]);   /* the reset came after the notice */
    unsigned before=emitted;CHECK(savage2d_drm_queue(s,command,2,&done,true)==-EIO && emitted==before);
    hold_events=false;finish();
    /* Without the hook (qualification, probes, synchronous jobs) nothing is
     * said and the containment is unchanged. */
    prepare(32);m.exact_clock=true;test_engine.render3d_qualified=true;
    s=&test_engine;s->io.write32=mesa_write;s->io.delay_us=async_delay;
    hold_events=true;tag_count=tag_next=0;notice_count=0;
    m.reg[SAVAGE_EVENT_STATUS/4]=7;
    CHECK(!savage2d_drm_queue(s,command,2,&done,true));
    m.reset_phase=0;
    CHECK(savage2d_drm_wait(s,s->drm_tail)==-EIO && s->quarantined && !notice_count && !s->late_notices && !s->hang_notices && m.reset_phase);
    hold_events=false;finish();
    /* The production notice (fbdev_render3d_notice): logged with the
     * presenter free and the job's claim kept, then flush_ms scheduler
     * ticks, then the presenter retaken. */
    prepare(32);
    CHECK(!fbdev_render3d_enter(42) && locks==1 && accel_inflight && drawing==PRESENT_BUSY);
    uint64_t ticks=g_ticks; notice_lines_seen=0; notice_locks_seen=99; accel_log_cost=notice_log_cost;
    fbdev_render3d_notice("[accel] savage 3d-hang probe reason=test",100);
    accel_log_cost=NULL;
    CHECK(notice_lines_seen==1 && !notice_locks_seen && notice_claim_kept && log_matches("3d-hang probe reason=test")==1);
    CHECK(g_ticks==ticks+100 && locks==1 && accel_inflight && drawing==PRESENT_BUSY);
    fbdev_render3d_leave();CHECK(!locks && !accel_inflight && !drawing);
    finish();
    puts("fx-gq3 hang notice: late ring event named at half the bound, hung engine named (presenter free, claim kept, 100 ms flush) before the CR66 reset, nothing without the runtime hook PASS");
}
int main(void)
{
    prepare(32);struct savage2d *s=&test_engine;s->io.write32=mesa_write;
    uint32_t words[64]={0x9603001e,0,0,0,0x800300c8};
    unsigned n=26; /* SET_REG + 3 vertices with seven words each. */
    const uint32_t tail[]={0x4bcc8c00,0,0,0,0,0,0x960400e2,0x1000,0x10000280,0x2000,0x10000280,0x4bcc0900,0,0,0x01e00280,0xc0030000,0x40000000};
    memcpy(words+n,tail,sizeof(tail));n+=sizeof(tail)/4;
    unsigned consumed=99;
    CHECK(savage2d_drm_stream(s,words,n,&consumed)==-EOPNOTSUPP && !consumed && !emitted);
    s->render3d_qualified=true;
    words[n++]=0x12345678;
    CHECK(savage2d_drm_stream(s,words,n,&consumed)==-EINVAL && !consumed && !emitted);
    n--;
    CHECK(!savage2d_drm_stream(s,words,n,&consumed) && consumed==n && emitted==n+4);
    CHECK(!s->event_pending && s->cpu_safe && !s->quarantined);
    /* A split stream may stop after programming a clear mask. Its next
     * window must not replace that mask with the entry's all-ones setup. */
    const uint32_t masked[]={0x960100d7u,0x00ff00ffu};
    CHECK(!savage2d_drm_stream(s,masked,2,&consumed) && consumed==2 && mask_value==0x00ff00ffu);
    unsigned before=emitted;
    CHECK(!savage2d_drm_continue(s,words,n,&consumed) && consumed==n && emitted==before+n+2);
    CHECK(mask_value==0x00ff00ffu);
    before=emitted;
    CHECK(savage2d_drm_stream(s,words,n-3,&consumed)==-EINVAL && !consumed && emitted==before);
    finish();
    stale_events();
    async_fifo();
    hang_notice();
    puts("Mesa owner FIFO: qualification gate, state/triangle/clear/private swap, event completion and invalid-tail no-write PASS");
    return failures ? 1 : 0;
}
