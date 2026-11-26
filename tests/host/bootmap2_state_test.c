#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/boot_buffers.h>
#if defined(TEST_NETLOG)
#include <ciuki/netlog.h>
#elif defined(TEST_JOYSTICK)
#include <ciuki/joystick_settings.h>
#elif defined(TEST_MIDI)
#include <ciuki/midi_service.h>
#elif defined(TEST_STORAGE) || defined(TEST_PAGEFILE)
#include <ciuki/storage.h>
#elif defined(TEST_OWNER)
#include "../../src/kernel/fs/owner_system.h"
#elif defined(TEST_AUDIO_VM)
#include <ciuki/audio_vm.h>
unsigned audio_vm_probe_jitter(struct dosvm_key,bool);
volatile uint64_t g_ticks;
#elif defined(TEST_PNP)
#include "../../src/kernel/drivers/audiomore/pnp.h"
#undef resource
int registry_claim(enum res_type t,uint32_t a,uint32_t b,const char *s,bool shared)
{ (void)t;(void)a;(void)b;(void)s;(void)shared;assert(!"early PnP claim");return -1; }
const struct resource *registry_get(unsigned n)
{ (void)n;assert(!"early PnP registry access");return NULL; }
int registry_activate(int h,gen_t g)
{ (void)h;(void)g;assert(!"early PnP activation");return -1; }
int audiomore_isapnp_enumerate(void) { assert(!"early enumeration");return -1; }
int audiomore_isapnp_read_resources(struct pnp_dev *p)
{ (void)p;assert(!"early resource read");return -1; }
#elif defined(TEST_LEASE)
#include <ciuki/lease_input.h>
#elif defined(TEST_PLAY)
#include "../../src/kernel/probes/play_observer.h"
#endif
static int fail=1;
static unsigned allocations;
static size_t allocated_bytes;
void *__real_calloc(size_t,size_t);
void *__wrap_calloc(size_t count,size_t bytes)
{
    allocations++;allocated_bytes=count*bytes;
    return fail ? NULL : __real_calloc(count,bytes);
}
int main(void)
{
    int (*reserve)(void);
#if defined(TEST_FAT_PROBE)
    reserve=fat_probe_buffers_reserve;
#elif defined(TEST_IMAGE_CACHE)
    reserve=image_cache_reserve;
#elif defined(TEST_HARDWARE_STORAGE)
    reserve=hardware_storage_reserve;
#elif defined(TEST_DEVICES)
    reserve=devices_buffers_reserve;
#elif defined(TEST_ACTIVITY)
    reserve=win32_activity_reserve;
#elif defined(TEST_REGISTRY)
    reserve=registry_buffers_reserve;
#elif defined(TEST_REGISTRY_FIXTURE)
    reserve=registry_fixture_buffers_reserve;
#elif defined(TEST_NEGATIVE_CACHE)
    reserve=negative_cache_reserve;
#elif defined(TEST_PLAY)
    reserve=play_buffers_reserve;
    assert(!play_runtime_get() && !play_runtime_audio_pid());
#elif defined(TEST_FILE_PROBE)
    reserve=file_probe_buffers_reserve;
#elif defined(TEST_TITLE_PROBE)
    reserve=title_probe_buffers_reserve;
#elif defined(TEST_DESKTOP_PROBE)
    reserve=desktop_probe_buffers_reserve;
#elif defined(TEST_INSTALLER_PROBE)
    reserve=installer_title_buffers_reserve;
#elif defined(TEST_CDAUDIO)
    reserve=cdaudio_reserve;
#elif defined(TEST_PROGRAM)
    reserve=program_buffers_reserve;
#elif defined(TEST_SELFTEST)
    reserve=selftest_buffers_reserve;
#elif defined(TEST_ATA)
    reserve=ata_buffers_reserve;
#elif defined(TEST_PAGEFILE)
    reserve=pagefile_reserve;
    assert(!storage_pagefile());
#elif defined(TEST_JOYSTICK)
    reserve=joystick_settings_reserve;
    struct ciuki_joystick_control status={0};
    joystick_settings_status(&status);assert(status.minimum==-12);
#elif defined(TEST_MIDI)
    reserve=midi_queue_reserve;
    assert(!midi_service_ready() && midi_service_control(NULL,NULL)==-12);
#elif defined(TEST_NETLOG)
    reserve=netlog_reserve;
    struct netlog_stats stats;
    netlog_capture("early\n",6,false,false);
    netlog_snapshot(&stats);assert(stats.queued==1 && stats.capacity==4096);
#elif defined(TEST_BANDS)
    reserve=display_bands_reserve;
#elif defined(TEST_STORAGE)
    reserve=storage_reserve;
    assert(!storage_get() && !storage_setup_media_ready());
#elif defined(TEST_OWNER)
    reserve=owner_system_reserve;
    assert(!owner_system_volume());
#elif defined(TEST_AUDIO_VM)
    reserve=audio_vm_reserve;
    assert(!audio_vm_attached());
    assert(!audio_vm_probe_jitter((struct dosvm_key){1,1},true));
#elif defined(TEST_PNP)
    reserve=audiomore_pnp_reserve;
    assert(audiomore_pnp_scan(NULL)==-ENOMEM && !audiomore_pnp_cards);
#elif defined(TEST_LEASE)
    reserve=lease_input_reserve;
    assert(!lease_input_pending(NULL) && !lease_input_cover(NULL));
#endif
    assert(reserve()==-12 && allocations==1);
#if defined(TEST_NETLOG)
    netlog_snapshot(&stats);assert(stats.queued==1 && stats.capacity==4096 && allocations==1);
    struct netlog_config on={NETLOG_BROADCAST,514,0xffffffffu,NETLOG_CF_QEMU};
    assert(!netlog_configure(&on,NULL,0));
    for (unsigned i=0;i<100;i++) {
        char text[96];memset(text,'A'+i%26,sizeof(text));text[95]='\n';
        netlog_capture(text,sizeof(text),false,false);
    }
    struct netlog_stats before;netlog_snapshot(&before);
    assert(before.dropped && before.queued<100);
#elif defined(TEST_STORAGE)
    assert(!storage_get() && !storage_setup_media_ready());
#elif defined(TEST_AUDIO_VM)
    assert(!audio_vm_attached());
#elif defined(TEST_PNP)
    assert(audiomore_pnp_scan(NULL)==-ENOMEM && !audiomore_pnp_cards);
#endif
    fail=0;assert(!reserve() && allocations==2 && allocated_bytes>=4096);
    assert(!reserve() && allocations==2);
#if defined(TEST_NETLOG)
    netlog_snapshot(&stats);
    assert(stats.queued==before.queued && stats.dropped==before.dropped &&
           stats.captured==before.captured && stats.capacity==NETLOG_EARLY_BYTES);
    struct netlog_record record;uint32_t want=(uint32_t)before.dropped+1;
    while (netlog_peek(&record)) {
        assert(record.seq==want++ && record.length==95);
        for (unsigned i=0;i<record.length;i++) assert(record.text[i]=='A'+(record.seq-2)%26);
        netlog_commit(record.seq);
    }
    assert(want==102);
#elif defined(TEST_JOYSTICK)
    status=(struct ciuki_joystick_control){0};joystick_settings_status(&status);
    assert(!status.minimum && !status.buttons);
#elif defined(TEST_MIDI)
    struct ciuki_synth_batch batch={.action=CIUKI_SYNTH_CLAIM,.enabled=1};
    struct file_description *renderer=(void *)(uintptr_t)1;
    assert(!midi_service_control(renderer,&batch) && midi_service_ready());
    assert(!midi_service_byte(&batch,0x90));
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};
    assert(!midi_service_control(renderer,&batch) && batch.count==1 && batch.events[0].byte==0x90);
#elif defined(TEST_STORAGE)
    const unsigned char *p=(const void *)storage_get();
    for (size_t i=0;i<sizeof(struct storage);i++) assert(!p[i]);
#elif defined(TEST_OWNER)
    assert(owner_system_state()==OWNER_SYSTEM_NONE && !owner_system_volume());
#elif defined(TEST_AUDIO_VM)
    assert(!audio_vm_attached());
#elif defined(TEST_PLAY)
    const unsigned char *p=(const void *)play_runtime_get();
    assert(p);
    for (size_t i=0;i<sizeof(struct play_observation);i++) assert(!p[i]);
#endif
    puts("PASS bootmap2 unavailable state, allocation failure, zeroed permanent backing and idempotence");
}
