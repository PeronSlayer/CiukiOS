/* SPDX-License-Identifier: MIT
 * Verified Mesa packet shapes use the qualified owner's existing bounded
 * FIFO/event path. The bus is mocked; no silicon timing is inferred. */
#include "savage2d_fixture.inc"
static unsigned emitted;
static bool mask_data;
static uint32_t mask_value;
static bool hold_events,advance_events,release_fifo;
static uint16_t tags[128];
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
    puts("Async PIO: deferred return, prefix waits, physical ffff/wrap/baseline, full rings/FIFO, invalid tail and retained framebuffer pin PASS");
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
    async_fifo();
    puts("Mesa owner FIFO: qualification gate, state/triangle/clear/private swap, event completion and invalid-tail no-write PASS");
    return failures ? 1 : 0;
}
