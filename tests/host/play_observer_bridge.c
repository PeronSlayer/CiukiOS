/* Link the production observer to app fixtures without sharing their fake
 * process/scheduler symbols. No renderer or input counter is reimplemented.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#define CIUKI_CPU_H
#define P2V(p) ((void *)(uintptr_t)(p))
#define g_ticks counter_ticks
#define proc_find counter_find
#define security_same counter_same
#define audio counter_audio
#define as_lookup counter_lookup
#define fbdev_get counter_fb
#define audio_backend_snapshot counter_backend
#define audio_backend_progress counter_backend_progress
#define audio_play_sample counter_audio_sample
#define play_runtime_diagnostic counter_diagnostic
#define play_runtime_stopping counter_stopping
#define play_runtime_exit counter_exit
#define play_runtime_shims counter_shims
#define play_runtime_input counter_input
#define play_runtime_input_queued counter_queued
#define play_runtime_network counter_network
#define play_runtime_audio_pid counter_audio_pid
#define play_runtime_pcm counter_pcm
#define play_runtime_retired counter_retired
#define play_runtime_audio_discard counter_discard
#define play_runtime_stream counter_stream
#define play_runtime_window counter_window
#define play_runtime_sample counter_sample
#define play_runtime_get counter_runtime_get
#define play_buffers_reserve counter_buffers_reserve
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/audio.h>
#include <ciuki/audio_backend.h>
#include <ciuki/fbdev.h>
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
volatile uint64_t counter_ticks;
struct audio_state counter_audio;
static struct process client;
struct process *counter_find(uint32_t pid) { return pid==client.pid ? &client : 0; }
bool counter_same(const struct process *a,const struct process *b) { return a==b; }
uint32_t counter_lookup(const struct aspace *a,uint32_t v,uint32_t *e)
{ (void)a;(void)v;(void)e;assert(0);return 0; }
const struct fb_device *counter_fb(void) { assert(0);return 0; }
void counter_backend(struct audio_transport *b) { (void)b;assert(0); }
int counter_backend_progress(void) { assert(0);return 0; }
void counter_audio_sample(void (*sample)(void)) { (void)sample;assert(0); }
#include "../../src/kernel/probes/play_observer.c"
static struct play_observation counter_observation;
void observer_bridge_begin(unsigned renderer,unsigned message,unsigned key)
{
    /* The observer's resident slot is now allocated in production. The host
     * fixture supplies its storage without invoking the kernel allocator. */
    play_runtime_storage=&counter_observation;
    struct play_config config={.duration_ms=180000,.progress_address=0x401000,
        .progress_start=1,.renderer=renderer,.input_count=1};
    strcpy(config.exe,"C:\\Fixture\\APP.EXE");strcpy(config.checkpoint,"score");
    config.inputs[0]=(struct play_input){.id=1,.message=message,.key=key};
    client=(struct process){.pid=42,.personality=PROC_WIN32,.state=PROC_LIVE};
    strcpy(client.w32_source_name,config.exe);
    play_arm(&play_runtime,&config);play_bind(&play_runtime,42,1);
    play_runtime.loader=15;play_begin(&play_runtime,1,0,1);
    counter_ticks=2000; /* later than the input fixture's 1000-ms source stamps */
    assert(play_runtime.playing);
}
void observer_bridge_window(unsigned pid,unsigned sources)
{ counter_ticks++;play_runtime_window(pid,sources); }
void observer_bridge_input(const char *detail)
{
    char text[128];uint32_t enabled=0;
    snprintf(text,sizeof(text),"play check=%s module=dinput.dll",detail);
    counter_ticks++;
    assert(play_runtime_diagnostic(&client,text,&enabled));
}
unsigned observer_bridge_frames(void) { return play_runtime.frames; }
unsigned observer_bridge_paths(void) { return play_runtime.paths; }
bool observer_bridge_delivered(void) { return play_runtime.config.inputs[0].delivered; }
bool observer_bridge_pending(void)
{
    for (unsigned i=0; i<PLAY_PENDING_INPUTS; i++)
        if (play_runtime.pending[i].queued && !play_runtime.pending[i].input) return true;
    return false;
}
