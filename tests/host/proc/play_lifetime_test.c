#include "../boot_buffers_fixture.h"
/* Real process collector/ua_destroy and observer, with RAM/scheduler/pagefile
 * adapters. A progress page-in would suspend the foreign reader while the
 * title is collected; the observer must never enter that read.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main proc_fixture_main
#include "proc_test.c"
#undef main
#include <ciuki/w32_objects.h>
#include <ciuki/audio.h>
#include <ciuki/audio_backend.h>
#include <ciuki/fbdev.h>
#include "../../../src/kernel/probes/play_observer.c"
struct audio_state audio;
static unsigned reads,freed_slots,snapshots;
static struct process *title;
static uint32_t title_pid;
uint32_t as_lookup(const struct aspace *as,uint32_t va,uint32_t *entry)
{
    CHECK(!(host_flags&0x200u));
    CHECK(title && title->memory && as==&title->memory->as);
    uint32_t *p=pte(title->memory,va,false);
    *entry=p ? *p : 0;
    return (*entry&PTE_P) ? (*entry&~4095u)|(va&4095u) : 0;
}
void audio_backend_snapshot(struct audio_transport *b)
{ CHECK(!(host_flags&0x200u)); snapshots++; *b=(struct audio_transport){0}; }
int audio_backend_progress(void) { CHECK(!(host_flags&0x200u)); return 0; }
void audio_play_sample(void (*sample)(void)) { CHECK(host_flags&0x200u); sample(); }
const struct fb_device *fbdev_get(void)
{ static const struct fb_device fb={.width=640,.height=480,.bpp=32};return &fb; }
void pager_slot_free(uint32_t slot) { CHECK(slot==1); freed_slots++; }
static void collect_during_observer_sleep(void)
{
    on_schedule=0;
    CHECK(title->memory);
    for (struct ua_pin *pin=title->memory->pins;pin;pin=pin->next)
        CHECK(pin->task!=&controller); /* title-owned TLS pins are legitimate */
    proc_stop(title,0,0);
    play_runtime_exit(title);
    proc_collect(); /* includes the real ua_destroy; foreign pins would panic */
    CHECK(!proc_find(title_pid)); /* PID1 also reaps its collected child */
    title=0;
}
int pager_page_in(uint32_t slot,void *buffer)
{
    (void)buffer;CHECK(slot==1); reads++;
    /* Regression trap: old ua_read would keep its foreign pin linked here. */
    task_sleep_ms(1);
    return -EIO;
}
int main(void)
{
    setbuf(stdout,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    controller.state=T_RUNNING;proc_init();g_current=&controller;
    make_process(proc_supervisor(),&title);title_pid=title->pid;
    static struct w32_process win;
    title->w32=&win;
    struct ciuki_mmap_args args=map_args(PAGE_SIZE,PROT_READ|PROT_WRITE);
    int32_t mapped=ua_mmap(title->memory,&args);CHECK(mapped>0);
    uint32_t va=(uint32_t)mapped,value=1;
    CHECK(!ua_write(title->memory,va,&value,4));
    struct play_config config={.duration_ms=180000,.progress_address=va,
        .progress_start=1,.renderer=PLAY_GL,.input_count=1};
    strcpy(config.exe,"C:\\Fixture\\APP.EXE");strcpy(config.checkpoint,"score");
    config.inputs[0]=(struct play_input){.id=1,.message=0x100,.key=13};
    play_arm(&play_runtime,&config);play_bind(&play_runtime,title_pid,1);
    play_runtime.loader=15;g_ticks=100;play_runtime_sample();
    CHECK(play_runtime.playing && snapshots==1);

    /* The pagefile model takes the sole backing copy. The address space and
     * its swapped slot remain real; any ua_read now reaches pager_page_in. */
    struct uaddr *u=title->memory;
    struct ua_slot *slot=area_slot(ua_find(u,va),va);
    struct ua_frame *frame=slot->frame;CHECK(frame && frame->refs==1);
    uint32_t *entry=pte(u,va,false);CHECK(entry && (*entry&PTE_P));
    set_pte(u,va,entry,0);u->backing--;
    slot->frame=0;slot->flags|=SLOT_SWAPPED;slot->swap=1;frame_put(frame);
    on_schedule=collect_during_observer_sleep;
    struct ua_pin *owned_pins=u->pins;
    play_runtime_sample();CHECK(!reads && u->pins==owned_pins);
    /* Pause observation of the nonresident counter, collect before resuming. */
    task_sleep_ms(1);
    CHECK(!reads && freed_slots==1 && play_runtime.measured && play_runtime.failed);
    play_runtime_sample();CHECK(!reads && !title && !proc_find(title_pid));
    CHECK(!pages_used && !g_user_mappings && heap_blocks==1);
    free(ram);
    puts("PASS fx-playobs paged-out progress: no suspended foreign read/pin, real title exit/collection before observer resumes");
    return 0;
}
