#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
/* docs/design/win32-play-gate.md and f4-audio-media-contract.md: bounded
 * measurements under the existing UP subsystem serialization. The controller,
 * never an IRQ/transport hook, owns rec_emit. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/security.h>
#include <ciuki/audio.h>
#include <ciuki/audio_backend.h>
#include <ciuki/fbdev.h>
#include "play_observer.h"
static int play_cmp(const char *a, const char *b) { return strncmp(a,b,strlen(b)+1); }

static bool play_value(const char *text, const char *key, char *out, unsigned cap)
{
    unsigned key_bytes=(unsigned)strlen(key);
    bool found=false;
    while (*text) {
        const char *end=text;
        while (*end && *end!='\r' && *end!='\n') end++;
        if ((unsigned)(end-text)>key_bytes && !strncmp(text,key,key_bytes) && text[key_bytes]=='=') {
            unsigned n=(unsigned)(end-text)-key_bytes-1;
            if (found || n>=cap) return false;
            memcpy(out,text+key_bytes+1,n); out[n]=0; found=true;
        }
        text=end;
        while (*text=='\r' || *text=='\n') text++;
    }
    return found;
}
static bool play_number(const char *text, const char *key, uint32_t *out)
{
    char value[16];
    if (!play_value(text,key,value,sizeof(value)) || !value[0]) return false;
    uint32_t n=0;
    for (unsigned i=0; value[i]; i++) {
        unsigned digit=(unsigned)(value[i]-'0');
        if (digit>9 || n>(UINT32_MAX-digit)/10) return false;
        n=n*10+digit;
    }
    *out=n; return true;
}
bool play_parse_config(const char *text, struct play_config *c)
{
    memset(c,0,sizeof(*c));
    if (!play_value(text,"observe_exe",c->exe,sizeof(c->exe)) ||
        !play_value(text,"checkpoint",c->checkpoint,sizeof(c->checkpoint)) ||
        !play_number(text,"play_ms",&c->duration_ms) || !play_number(text,"progress_address",&c->progress_address) ||
        !play_number(text,"progress_start",&c->progress_start) || !play_number(text,"paths",&c->paths) ||
        !play_number(text,"renderer",&c->renderer) || !play_number(text,"exit_code",&c->exit_code) || !play_number(text,"exit_signed",&c->exit_signed) ||
        !play_number(text,"input_count",&c->input_count) || c->input_count>PLAY_INPUTS) return false;
    for (unsigned i=0; i<c->input_count; i++) {
        char key[32];
        ksnprintf(key,sizeof(key),"input%u_id",i);
        if (!play_number(text,key,&c->inputs[i].id)) return false;
        ksnprintf(key,sizeof(key),"input%u_message",i);
        if (!play_number(text,key,&c->inputs[i].message)) return false;
        ksnprintf(key,sizeof(key),"input%u_key",i);
        if (!play_number(text,key,&c->inputs[i].key)) return false;
    }
    return play_config_valid(c);
}
bool play_config_valid(const struct play_config *c)
{
    if (!c || !c->exe[0] || !c->checkpoint[0] || c->duration_ms < 180000 || c->duration_ms > 480000 ||
        !c->progress_address || c->progress_address > 0x7ffffffbu || (c->progress_address & 3) ||
        c->renderer > PLAY_GL || !c->input_count || c->input_count > PLAY_INPUTS ||
        c->paths >> PLAY_PATHS || c->exit_signed>1) return false;
    bool end = false;
    for (unsigned i=0; i<sizeof(c->exe); i++) if (!c->exe[i]) { end=true; break; }
    if (!end) return false;
    end=false;
    for (unsigned i=0; i<sizeof(c->checkpoint); i++) {
        char ch=c->checkpoint[i];
        if (!ch) { end=true; break; }
        if (!((ch>='a' && ch<='z') || (ch>='0' && ch<='9') || ch=='-')) return false;
    }
    if (!end) return false;
    for (unsigned i=0; i<c->input_count; i++) {
        if (!c->inputs[i].id || !((c->inputs[i].message>=0x100 && c->inputs[i].message<=0x109) ||
            (c->inputs[i].message>=0x200 && c->inputs[i].message<=0x20e) ||
            (c->inputs[i].message>=PLAY_DI_KEYBOARD && c->inputs[i].message<=PLAY_DI_JOYSTICK+1))) return false;
        for (unsigned j=0; j<i; j++) if (c->inputs[i].id==c->inputs[j].id) return false;
    }
    return true;
}
void play_arm(struct play_observation *o, const struct play_config *c)
{
    memset(o,0,sizeof(*o));
    if (play_config_valid(c)) { o->config=*c; o->armed=true; }
}
void play_bind(struct play_observation *o, uint32_t pid, uint64_t now)
{ if (o->armed && !o->pid && pid) { o->pid=pid; o->bound_ms=now; } }
/* Keep only intervals exceeding Q7's fixed gap limit. Overflow cannot pass
 * hardware policy. No allocations, logging or new failure/panic path here. */
static void play_gap(struct play_observation *o, uint64_t start, uint64_t end)
{
    if (end<=start || end-start<=250) return;
    if (o->gap_count==PLAY_GAPS) { o->gap_dropped++; return; }
    o->gaps[o->gap_count].start_ms=start;
    o->gaps[o->gap_count++].end_ms=end;
}
void play_frame(struct play_observation *o, uint32_t renderer, uint64_t now)
{
    if (!o->armed || !o->pid || o->stopped) return;
    if (o->playing) o->paths |= 1u << (renderer==PLAY_GL ? PLAY_3D : PLAY_2D);
    if (!o->playing || renderer!=o->config.renderer) return;
    if (o->frames==UINT32_MAX || now<o->last_frame_ms) { o->failed=true; return; }
    /* Millisecond timestamps, measured at successful presents. Histogram
     * preserves every interval; the last bucket is explicit overflow. */
    play_gap(o,o->frames ? o->last_frame_ms : o->begin_ms,now);
    if (o->frames) {
        uint64_t delta=now-o->last_frame_ms;
        unsigned bin=delta>=PLAY_HISTOGRAM-1 ? PLAY_HISTOGRAM-1 : (unsigned)delta;
        o->histogram[bin]++; o->samples++;
    }
    o->frame_ms[o->frames%PLAY_FRAME_HISTORY]=(uint32_t)now;
    o->frames++; o->last_frame_ms=now;
}
static struct play_input_pending *play_pending(struct play_observation *o, unsigned input, uint32_t device)
{
    for (unsigned i=0; i<PLAY_PENDING_INPUTS; i++)
        if (o->pending[i].queued && o->pending[i].input==input && o->pending[i].device==device)
            return &o->pending[i];
    return 0;
}
void play_input_delivered(struct play_observation *o, uint32_t device, uint32_t message, uint32_t key, uint32_t posted_ms, uint64_t now)
{
    if (!o->armed || !o->playing || o->stopped) return;
    o->paths |= 1u << PLAY_INPUT;
    for (unsigned i=0; i<o->config.input_count; i++) {
        struct play_input *in=&o->config.inputs[i];
        if (in->delivered) continue;
        /* Ordered declared acknowledgements, not arbitrary queue traffic. */
        struct play_input_pending *pending=play_pending(o,i,device);
        if (!pending || in->message!=message || in->key!=key || pending->queued_ms!=posted_ms) return;
        uint32_t latency=(uint32_t)now-posted_ms;
        if (latency>600000 || (uint32_t)(posted_ms-(uint32_t)o->begin_ms)>now-o->begin_ms) return;
        unsigned first=o->frames>PLAY_FRAME_HISTORY ? o->frames-PLAY_FRAME_HISTORY : 0;
        if (first && (uint32_t)(o->frame_ms[first%PLAY_FRAME_HISTORY]-posted_ms)<0x80000000u) {
            o->failed=true; return; /* never estimate a lost presentation history */
        }
        in->latency_frames=0;
        for (unsigned j=first; j<o->frames; j++) {
            uint32_t age=(uint32_t)now-o->frame_ms[j%PLAY_FRAME_HISTORY];
            if (age<latency) in->latency_frames++;
        }
        in->delivered=true; in->latency_ms=latency;
        for (unsigned j=0; j<PLAY_PENDING_INPUTS; j++)
            if (o->pending[j].input==i) o->pending[j].queued=false;
        return;
    }
}
void play_input_queued(struct play_observation *o, uint32_t device, uint32_t message, uint32_t key, uint32_t posted_ms)
{
    if (!o->armed || !o->playing || o->stopped) return;
    if (message>=PLAY_DI_KEYBOARD && message<=PLAY_DI_JOYSTICK+1)
        for (unsigned i=0; i<PLAY_PENDING_INPUTS; i++) {
            struct play_input_pending *pending=&o->pending[i];
            if (!pending->queued || pending->device!=device) continue;
            struct play_input *in=&o->config.inputs[pending->input];
            if ((in->message&~1u)==(message&~1u) && in->key==key) {
                pending->latest_ms=posted_ms; pending->latest_message=message;
            }
        }
    for (unsigned i=0; i<o->config.input_count; i++) {
        struct play_input *in=&o->config.inputs[i];
        if (in->delivered || play_pending(o,i,device)) continue;
        if (in->message!=message || in->key!=key) return;
        for (unsigned j=0; j<PLAY_PENDING_INPUTS; j++) if (!o->pending[j].queued) {
            o->pending[j]=(struct play_input_pending){.input=i,.device=device,.queued_ms=posted_ms,
                .latest_ms=posted_ms,.latest_message=message,.queued=true};
            return;
        }
        o->failed=true; /* bounded observations must never lose an edge silently */
        return;
    }
}
void play_input_state(struct play_observation *o, uint32_t device, uint32_t family, uint64_t now)
{
    if (family!=PLAY_DI_KEYBOARD && family!=PLAY_DI_MOUSE && family!=PLAY_DI_JOYSTICK) return;
    for (unsigned i=0; i<PLAY_PENDING_INPUTS; i++) {
        struct play_input_pending *pending=&o->pending[i];
        if (!pending->queued || pending->device!=device) continue;
        struct play_input *in=&o->config.inputs[pending->input];
        if (!in->delivered && (in->message&~1u)==family &&
            pending->latest_ms==pending->queued_ms && pending->latest_message==in->message)
            play_input_delivered(o,device,in->message,in->key,pending->queued_ms,now);
    }
}
static void play_input_clear(struct play_observation *o, uint32_t device, uint32_t family)
{
    if (family!=PLAY_DI_KEYBOARD && family!=PLAY_DI_MOUSE && family!=PLAY_DI_JOYSTICK) return;
    for (unsigned i=0; i<PLAY_PENDING_INPUTS; i++) {
        struct play_input_pending *pending=&o->pending[i];
        if (pending->queued && pending->device==device &&
            (o->config.inputs[pending->input].message&~1u)==family) pending->queued=false;
    }
}
void play_begin(struct play_observation *o, uint64_t now, uint64_t cpu, uint32_t progress)
{
    if (!o->armed || !o->pid || o->playing || o->measured || o->stopped || o->loader!=15 || progress<o->config.progress_start) return;
    o->begin_ms=now; o->cpu_begin=cpu; o->first_progress=o->last_progress=progress;
    o->playing=true; o->paths &= 1u<<PLAY_INTRO;
}
void play_end(struct play_observation *o, uint64_t now, uint64_t cpu, uint32_t progress)
{
    if (!o->playing) return;
    play_gap(o,o->frames ? o->last_frame_ms : o->begin_ms,now);
    o->end_ms=now; o->cpu_end=cpu; o->last_progress=progress;
    o->playing=false; o->measured=true;
    if (now<=o->begin_ms || cpu<o->cpu_begin || cpu-o->cpu_begin>now-o->begin_ms || progress<o->first_progress) o->failed=true;
}
void play_pcm_mixed(struct play_observation *o, uint64_t first, unsigned frames, const uint32_t active[8], const uint32_t audible[8])
{
    if (!o->armed || !o->pid || o->measured || o->stopped || !frames || frames>256) return;
    uint32_t any=0;
    for (unsigned i=0; i<8; i++) any|=active[i];
    if (!any) return;
    if (o->pcm_count==PLAY_PCM_BLOCKS) { o->failed=true; return; }
    struct play_pcm *p=&o->pcm[(o->pcm_head+o->pcm_count++)%PLAY_PCM_BLOCKS];
    p->first=first; p->frames=frames; p->at=0;
    memcpy(p->active,active,sizeof(p->active)); memcpy(p->audible,audible,sizeof(p->audible));
}
void play_pcm_retired(struct play_observation *o, uint64_t played, uint64_t underruns, bool qualified)
{
    if (!o->armed || !o->pid || o->measured || o->stopped) return;
    if (o->playing) {
        o->qualified=qualified;
        if (!qualified && o->consumed) o->failed=true;
    }
    if (underruns<o->transport_underruns) { o->failed=true; return; }
    if (o->playing && o->pcm_count) o->underruns+=underruns-o->transport_underruns;
    o->transport_underruns=underruns;
    while (o->pcm_count) {
        struct play_pcm *p=&o->pcm[o->pcm_head];
        while (p->at<p->frames && p->first+p->at<played) {
            unsigned i=p->at++, bit=1u<<(i%32);
            bool in_play=o->playing && p->first+i>=o->pcm_begin;
            if (in_play && (p->active[i/32]&bit)) o->consumed++;
            if (in_play && ((p->active[i/32]&p->audible[i/32])&bit)) o->non_silent++;
        }
        if (p->at!=p->frames) break;
        o->pcm_head=(o->pcm_head+1)%PLAY_PCM_BLOCKS; o->pcm_count--;
    }
    if (o->non_silent) o->paths |= 1u<<PLAY_AUDIO;
}
/* All publication runs in the controller thread. The budget includes every
 * DATA row emitted by this model; the controller separately bounds its rows. */
#define OUT(...) do { if (o->records<PLAY_RECORDS) { o->records++; emit(name,"DATA",__VA_ARGS__); } else o->failed=true; } while (0)
void play_publish_start(struct play_observation *o, const char *name, play_emit emit)
{
    if (!o->armed || !o->pid) return;
    if (!o->bound_emitted) {
        OUT("case=process segment=start pid=%u op=start guest_ms=%llu",o->pid,o->bound_ms);
        o->bound_emitted=true;
    }
    static const char *stages[]={"map","imports","tls","entry"};
    while (o->loader_emitted<4 && (o->loader&(1u<<o->loader_emitted))) {
        OUT("case=loader segment=start pid=%u stage=%s status=PASS",o->pid,stages[o->loader_emitted]);
        o->loader_emitted++;
    }
    if (o->intro_start && !o->intro_emitted && (o->config.paths&(1u<<PLAY_INTRO))) {
        OUT("case=path segment=start pid=%u kind=intro status=PASS",o->pid);
        o->intro_emitted=true;
    }
}
static unsigned quantile(const struct play_observation *o, unsigned percent)
{
    uint32_t target=(uint32_t)(((uint64_t)o->samples*percent+99)/100), count=0;
    for (unsigned i=0; i<PLAY_HISTOGRAM; i++) { count+=o->histogram[i]; if (count>=target) return i; }
    return PLAY_HISTOGRAM-1;
}
void play_publish_summary(struct play_observation *o, const char *name, play_emit emit)
{
    if (!o->armed || !o->measured || o->summary_emitted || o->end_ms<=o->begin_ms) return;
    o->summary_emitted=true;
    uint32_t duration=(uint32_t)(o->end_ms-o->begin_ms);
    OUT("case=frames segment=play pid=%u duration_ms=%u game_frames=%u presents=%u",o->pid,duration,o->frames,o->frames);
    unsigned median=quantile(o,50), slow=quantile(o,95);
    if (!o->samples || !median || slow==PLAY_HISTOGRAM-1) o->failed=true;
    OUT("case=fps segment=play pid=%u avg_milli=%u median_milli=%u p05_milli=%u p95_us=%u samples=%u",o->pid,
        (uint32_t)((uint64_t)o->frames*1000000/duration),median?1000000/median:0,
        slow?1000000/slow:0,slow*1000,o->samples);
    OUT("case=timing segment=play pid=%u p10_us=%u gap_count=%u gap_dropped=%u",o->pid,
        quantile(o,10)*1000,o->gap_count,o->gap_dropped);
    for (unsigned i=0; i<o->gap_count; i++)
        OUT("case=gap segment=play pid=%u start_ms=%llu end_ms=%llu",o->pid,o->gaps[i].start_ms,o->gaps[i].end_ms);
    OUT("case=audio segment=play pid=%u qualified=%u underruns=%llu consumed_frames=%llu non_silent_frames=%llu",o->pid,o->qualified,o->underruns,o->consumed,o->non_silent);
    if (o->audio_seen) OUT("case=audio_open segment=play pid=%u stream_id=%u rate=%u channels=%u",o->pid,o->stream_id,o->rate,o->channels);
    OUT("case=cpu segment=play pid=%u busy_ms=%llu elapsed_ms=%u",o->pid,o->cpu_end-o->cpu_begin,duration);
    OUT("case=commit segment=play pid=%u peak_bytes=%u",o->pid,o->peak_bytes);
    static const char *shims[]={"version","ddraw-555","ddraw-scale","ddraw-windowed","heap-zero","heap-pad","memstatus-cap","io-pit","io-gameport","dll-native","fpu-cw","w-stubs","ddraw-wined3d","secdrv"};
    if (!o->shims) OUT("case=shim segment=play pid=%u name=none",o->pid);
    for (unsigned i=0; i<sizeof(shims)/sizeof(shims[0]); i++) if (o->shims&(1u<<i)) OUT("case=shim segment=play pid=%u name=%s",o->pid,shims[i]);
    if (o->width && o->height && o->bpp) OUT("case=mode segment=play pid=%u width=%u height=%u bpp=%u",o->pid,o->width,o->height,o->bpp);
    OUT("case=progress segment=play pid=%u checkpoint=%s counter=%u",o->pid,o->config.checkpoint,o->first_progress);
    OUT("case=progress segment=play pid=%u checkpoint=%s counter=%u",o->pid,o->config.checkpoint,o->last_progress);
    for (unsigned i=0; i<o->config.input_count; i++) {
        struct play_input *in=&o->config.inputs[i];
        if (in->delivered) OUT("case=input segment=play pid=%u input_id=%u latency_us=%u latency_frames=%u",o->pid,in->id,in->latency_ms*1000,in->latency_frames);
    }
    static const char *paths[]={"2d","3d","audio","input","intro","network","exit"};
    for (unsigned i=0; i<PLAY_EXIT; i++) if (((o->paths&o->config.paths)&(1u<<i)) && !(i==PLAY_INTRO && o->intro_emitted))
        OUT("case=path segment=play pid=%u kind=%s status=PASS",o->pid,paths[i]);
    /* Duplicate summary publication is a controller error, never more output. */
}
void play_publish_exit(struct play_observation *o, const char *name, play_emit emit, uint64_t now)
{
    if (!o->armed || !o->stopped || o->exit_emitted) return;
    o->exit_emitted=true;
    OUT("case=commit segment=exit pid=%u peak_bytes=%u",o->pid,o->exit_peak_bytes);
    if (!o->exit_reason && o->exit_code==o->config.exit_code && (o->config.paths&(1u<<PLAY_EXIT)))
        OUT("case=path segment=exit pid=%u kind=exit status=PASS",o->pid);
    if (o->config.exit_signed) {
        OUT("case=process segment=exit pid=%u op=exit guest_ms=%llu code=%d",o->pid,o->exit_ms?o->exit_ms:now,(int32_t)o->exit_code);
    } else {
        OUT("case=process segment=exit pid=%u op=exit guest_ms=%llu code=%u",o->pid,o->exit_ms?o->exit_ms:now,o->exit_code);
    }
}

/* Production hook bridge. The selected controller owns this single resident
 * slot; no ordinary boot arms it, no PID-only lookup outlives the process. */
static struct play_observation *play_runtime_storage;
#define play_runtime (*play_runtime_storage)
struct play_observation *play_runtime_get(void) { return play_runtime_storage; }
int play_buffers_reserve(void)
{
    if (play_runtime_storage) return 0;
    play_runtime_storage=kpages_alloc(sizeof(*play_runtime_storage));
    return play_runtime_storage ? 0 : -ENOMEM;
}
static bool input_event(const char *text, const char *prefix, uint32_t values[4])
{
    unsigned n=(unsigned)strlen(prefix);
    if (strncmp(text,prefix,n)) return false;
    text+=n;
    for (unsigned i=0; i<4; i++) {
        uint32_t value=0; unsigned digits=0;
        while (*text>='0' && *text<='9') {
            unsigned digit=(unsigned)(*text++-'0');
            if (++digits>10 || value>(UINT32_MAX-digit)/10) return false;
            value=value*10+digit;
        }
        if (!digits || (i<3 && *text++!='-')) return false;
        values[i]=value;
    }
    return values[3] && !play_cmp(text," module=dinput.dll");
}
static bool play_session(const struct process *p)
{
    if (!play_runtime.desktop_pid) return true; /* standalone counter fixtures */
    const struct process *desktop=proc_find(play_runtime.desktop_pid);
    return desktop && desktop->state==PROC_LIVE && security_same(desktop,p);
}
bool play_runtime_diagnostic(struct process *p, const char *text, uint32_t *enabled)
{
    if (!play_runtime_storage) { if (enabled) *enabled=0; return false; }
    if (strncmp(text,"play",4)) return false;
    struct play_observation *o=&play_runtime;
    if (!o->armed || p->personality!=PROC_WIN32 || play_cmp(p->w32_source_name,o->config.exe)) return true;
    if (!play_session(p)) return true;
    uint32_t f=irq_save();
    if (!o->pid) play_bind(o,p->pid,g_ticks);
    if (o->pid==p->pid) {
        if (!play_cmp(text,"play-query check=v1 module=ntdll.dll")) *enabled=p->pid;
        else if (!play_cmp(text,"play check=frame module=ddraw.dll")) play_frame(o,PLAY_DDRAW,g_ticks);
        else if (!play_cmp(text,"play check=frame module=opengl32.dll")) play_frame(o,PLAY_GL,g_ticks);
        else if (!play_cmp(text,"play check=intro module=msvfw32.dll") || !play_cmp(text,"play check=intro module=mciavi32.dll")) {
            if (!o->measured && !o->stopped) { o->paths|=1u<<PLAY_INTRO; if (!o->playing) o->intro_start=true; }
        }
        else {
            uint32_t values[4];
            if (input_event(text,"play check=queue-",values)) play_input_queued(o,values[3],values[0],values[1],values[2]);
            else if (input_event(text,"play check=input-",values)) play_input_delivered(o,values[3],values[0],values[1],values[2],g_ticks);
            else if (input_event(text,"play check=state-",values)) play_input_state(o,values[3],values[0],g_ticks);
            else if (input_event(text,"play check=clear-",values)) play_input_clear(o,values[3],values[0]);
            static const char *events[]={"play check=map module=loader","play check=imports module=loader","play check=tls module=loader","play check=entry module=loader"};
            for (unsigned i=0; i<4; i++) if (!play_cmp(text,events[i]) && o->loader==((1u<<i)-1)) o->loader|=1u<<i;
        }
    }
    irq_restore(f); return true;
}
/* The plan's aligned DWORD fits in one page. as_lookup and this direct-map
 * copy cannot sleep or allocate. Caller excludes IRQs across process lookup
 * and the copy: no process/mapping pointer survives a scheduling point. */
static bool play_progress(const struct process *p, uint32_t *progress)
{
    if (!p->memory || p->memory->closing || !p->memory->as.pd_phys) return false;
    uint32_t entry=0;
    uint32_t phys=as_lookup(&p->memory->as,play_runtime.config.progress_address,&entry);
    if (!phys || (entry&(PTE_P|PTE_U))!=(PTE_P|PTE_U)) return false;
    memcpy(progress,P2V(phys),sizeof(*progress));
    return true;
}
static void play_sample(void)
{
    struct play_observation *o=&play_runtime;
    uint32_t flags=irq_save();
    if (!o->armed || o->measured || o->stopped) { irq_restore(flags); return; }
    struct process *p=o->pid ? proc_find(o->pid) : 0;
    if (!p || p->state!=PROC_LIVE || !p->memory) { irq_restore(flags); return; }
    uint32_t progress=0;
    bool signal=play_progress(p,&progress);
    o->peak_bytes=p->memory->peak_backing*PAGE_SIZE;
    if (signal && !o->playing && o->loader==15 && progress>=o->config.progress_start) {
        /* The start callback owns audio_lock.service before this IRQ hold.
         * Refresh DMA and include FIFO causes not yet charged by the worker.
         * Retirement applies the floor later, outside the short IRQ hold. */
        int error=audio_backend_progress();
        if (error) {
            if (error!=-EAGAIN) o->failed=true;
            irq_restore(flags); return;
        }
        struct audio_transport backend;
        audio_backend_snapshot(&backend);
        if (backend.fifo_errors<audio.fifo) {
            o->failed=true; irq_restore(flags); return;
        }
        o->pcm_begin=backend.frame_base+backend.generation_fetched;
        o->transport_underruns=audio.underruns+(backend.fifo_errors-audio.fifo);
        play_begin(o,g_ticks,p->cpu_ticks,progress);
    }
    if (o->playing && signal) {
        if (progress<o->last_progress) o->failed=true;
        o->last_progress=progress;
    }
    if (o->playing && g_ticks-o->begin_ms>=o->config.duration_ms) {
        if (!signal) o->failed=true;
        play_end(o,g_ticks,p->cpu_ticks,signal?progress:o->last_progress);
    }
    if (o->playing) {
        if (audio.error || audio.quarantined) { o->qualified=false; o->failed=true; }
        const struct fb_device *fb=fbdev_get();
        o->width=fb->width; o->height=fb->height; o->bpp=fb->bpp;
        for (unsigned i=0; i<AUDIO_STREAMS; i++) {
            struct audio_stream *s=audio.streams[i];
            if (s && s->sound_pid==p->pid && s->started) {
                o->audio_seen=true; o->stream_id=s->generation; o->rate=s->rate; o->channels=s->channels;
            }
        }
    }
    irq_restore(flags);
}
void play_runtime_sample(void)
{
    if (!play_runtime_storage) return;
    uint32_t flags=irq_save();
    bool active=play_runtime.armed && !play_runtime.measured && !play_runtime.stopped;
    bool starting=active && !play_runtime.playing;
    irq_restore(flags);
    if (!active) return;
    /* No process/mapping pointer survives this mutex attempt. The callback
     * rechecks process lifetime and the progress signal at the boundary. */
    if (starting) audio_play_sample(play_sample);
    else play_sample();
}
void play_runtime_stopping(struct process *p)
{
    if (!play_runtime_storage) return;
    struct play_observation *o=&play_runtime;
    if (!o->armed || o->pid!=p->pid || o->stopped || o->exit_ms) return;
    uint32_t f=irq_save();
    o->exit_ms=g_ticks;
    if (o->playing) {
        uint32_t progress=o->last_progress;
        if (!play_progress(p,&progress)) o->failed=true;
        play_end(o,g_ticks,p->cpu_ticks,progress);
        o->peak_bytes=p->memory->peak_backing*PAGE_SIZE;
        o->ending=true; /* wait for deferred cleanup before publishing exit */
    }
    irq_restore(f);
}
void play_runtime_exit(struct process *p)
{
    if (!play_runtime_storage) return;
    struct play_observation *o=&play_runtime;
    if (!o->armed || o->pid!=p->pid || o->stopped) return;
    uint32_t f=irq_save();
    uint64_t exited=o->exit_ms ? o->exit_ms : g_ticks, cpu=p->cpu_ticks;
    uint32_t peak=p->memory->peak_backing*PAGE_SIZE;
    bool early=o->playing || o->ending;
    uint32_t progress=o->last_progress;
    /* Normally stopping already froze the sample. Never page in during exit. */
    if (o->playing && !play_progress(p,&progress)) o->failed=true;
    if (o->ending) {
        o->last_progress=progress;
        if (progress<o->first_progress) o->failed=true;
    } else {
        play_end(o,exited,cpu,progress);
        if (early) o->peak_bytes=peak;
    }
    o->ending=false;
    o->exit_peak_bytes=peak;
    o->exit_ms=exited; o->exit_code=(uint32_t)p->raw_exit;
    o->exit_reason=p->w32->exit_reason; o->stopped=true;
    irq_restore(f);
}
void play_runtime_input(struct process *p, uint32_t message, uint32_t key, uint32_t posted_ms)
{
    if (!play_runtime_storage) return;
    if (play_runtime.armed && play_runtime.pid==p->pid) play_input_delivered(&play_runtime,0,message,key,posted_ms,g_ticks);
}
void play_runtime_input_queued(struct process *p, uint32_t message, uint32_t key, uint32_t posted_ms)
{
    if (!play_runtime_storage) return;
    if (play_runtime.armed && play_runtime.pid==p->pid) play_input_queued(&play_runtime,0,message,key,posted_ms);
}
void play_runtime_network(struct process *p, unsigned bytes)
{
    if (!play_runtime_storage) return;
    if (play_runtime.armed && play_runtime.playing && play_runtime.pid==p->pid && bytes) play_runtime.paths|=1u<<PLAY_NETWORK;
}
uint32_t play_runtime_audio_pid(void)
{
    if (!play_runtime_storage) return 0;
    return play_runtime.armed && !play_runtime.measured && !play_runtime.stopped ? play_runtime.pid : 0;
}
void play_runtime_pcm(uint64_t first, unsigned frames, const uint32_t active[8], const uint32_t audible[8], unsigned starved)
{
    if (!play_runtime_storage) return;
    play_pcm_mixed(&play_runtime,first,frames,active,audible);
    if (play_runtime.playing) play_runtime.underruns+=starved;
}
void play_runtime_retired(uint64_t played, uint64_t underruns, bool qualified)
{
    if (!play_runtime_storage) return;
    play_pcm_retired(&play_runtime,played,underruns,qualified);
}
void play_runtime_audio_discard(void)
{
    if (!play_runtime_storage) return;
    /* A rebase cannot prove playback of discarded client periods. Fail the
     * measurement and drop their receipts before the timeline can jump. */
    if (play_runtime.armed && play_runtime.playing && play_runtime.pcm_count) play_runtime.failed=true;
    play_runtime.pcm_head=play_runtime.pcm_count=0;
}

void play_runtime_window(uint32_t pid, uint32_t sources)
{
    if (!play_runtime_storage) return;
    struct play_observation *o=&play_runtime;
    if (!o->armed || !o->playing || o->pid!=pid) return;
    if (!(sources & (o->config.renderer==PLAY_GL ? 2u : 1u))) return;
    uint32_t flags=irq_save();
    play_frame(o,o->config.renderer,g_ticks);
    irq_restore(flags);
}

void play_runtime_shims(struct process *p, uint32_t mask)
{
    if (!play_runtime_storage) return;
    if (play_runtime.armed && (!play_runtime.pid || play_runtime.pid==p->pid) &&
        play_session(p) &&
        !play_cmp(p->w32_source_name,play_runtime.config.exe)) play_runtime.shims=mask;
}

void play_runtime_stream(uint32_t generation, uint32_t rate, uint32_t channels)
{
    if (!play_runtime_storage) return;
    if (!play_runtime.armed || play_runtime.measured || play_runtime.stopped) return;
    play_runtime.stream_id=generation; play_runtime.rate=rate; play_runtime.channels=channels;
    play_runtime.audio_seen=true;
}
