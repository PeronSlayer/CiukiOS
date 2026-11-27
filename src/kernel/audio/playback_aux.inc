/* SPDX-License-Identifier: GPL-2.0-only.
 * Bounded independently owned playback controllers. Included by backend.c so
 * activation and rollback reuse exactly the qualified DMA ownership code. */
static uint32_t playback_identity(const struct pci_func *p,unsigned kind)
{
    uint32_t hash=2166136261u;
    const uint32_t values[]={p->vendor,p->device,p->sub_vendor,p->sub_device,p->bus,p->dev,p->fn,kind};
    for(unsigned i=0;i<ARRAY_SIZE(values);i++)hash=(hash^values[i])*16777619u;
    return ((hash&0x07ffffffu)<<3)|1;
}
static bool playback_same(const struct pci_func *a,const struct pci_func *b)
{ return a->vendor && a->vendor==b->vendor && a->bus==b->bus && a->dev==b->dev && a->fn==b->fn; }
static int playback_configure(struct audio_dma_device *d,const struct pci_func *p)
{
    if(es137x_match(p,&d->kind)){d->ops=&es137x_ops;d->name="es137x";d->bytes=64;}
    else if(audioroute_native_match(p,&d->kind)){d->ops=&audioroute_native_ops;d->name=d->kind==AUDIO_ICH?"ac97":"via82xx";d->bytes=256;}
    else if(maestro_match(p,&d->kind)){d->ops=&maestro_ops;d->name="ess1978";d->bytes=256;}
    else if(audiomore_match(p,&d->kind)){d->ops=&audiomore_ops;d->name=d->kind==AUDIO_SOLO1 ? "solo1" : "vortex";d->bytes=d->kind==AUDIO_SOLO1 ? 64 : 4096;}
    else if(maestro3_match(p,&d->kind)){d->ops=&maestro3_ops;d->name="maestro3";d->bytes=256;}
    else if(emu10k1_match(p,&d->kind)){d->ops=&emu10k1_ops;d->name="emu10k1";d->bytes=emu10k1_io_bytes(p);}
    else if(cmipci_match(p,&d->kind)){d->ops=&cmipci_ops;d->name="cmipci";d->bytes=256;}
    else if(ymfpci_match(p,&d->kind)){d->ops=&ymfpci_ops;d->name="ymfpci";d->bytes=0x8000;}
    else if(trident_match(p,&d->kind)){d->ops=&trident_ops;d->name="trident";d->bytes=256;}
    else if(ali5451_match(p,&d->kind)){d->ops=&ali5451_ops;d->name="ali5451";d->bytes=256;}
    else return -ENODEV;
    if(!system_admit(system_pci_id(p->bus,p->dev,p->fn),d->name))return -ENODEV;
    d->pci=*p;d->command=p->command;d->state.irq=p->irq_line;
    if(audiomore_kind(d->kind))return audiomore_resources(d);
    if(d->ops==&audioroute_native_ops)return audioroute_native_resources(d);
    if(d->kind==AUDIO_YMFPCI)return ymfpci_resources(d);
    uint32_t base=p->bar[0]&~(uint32_t)(d->bytes-1);
    if((p->header_type&0x7f) || !(p->bar[0]&1) || (p->bar[0]&(d->bytes-2)) || !base || base>0x10000u-d->bytes)return -ENODEV;
    d->base=(uint16_t)base;
    if(!(d->command&1) && ((d->command&4) || d->kind==AUDIO_VIA686 || d->kind==AUDIO_VIA8233 || emu10k1_kind(d->kind) || d->kind==AUDIO_CMIPCI))return -ENODEV;
    return audio_pci_routed(&d->io,&d->pci)?0:-ENODEV;
}
void audio_playback_initialize(void)
{
    /* One primary, at most two auxiliary PCI controllers. Every exposed row
     * owns its own qualified DMA ring, pins, claims and IRQ membership. */
    if(!auxiliary || auxiliary_count || !audio.ready || audio.error || audio.quarantined)return;
    for(unsigned n=0;n<pci_count() && auxiliary_count<AUDIO_AUX_MAX;n++){
        const struct pci_func *p=pci_get(n);
        if(playback_same(p,&audio.backend_pci))continue;
        bool duplicate=false;for(unsigned i=0;i<auxiliary_count;i++)if(playback_same(p,&auxiliary[i].device.pci))duplicate=true;
        if(duplicate)continue;
        struct playback_aux *a=&auxiliary[auxiliary_count];struct audio_dma_device *d=&a->device;
        memset(a,0,sizeof(*a));for(unsigned i=0;i<8;i++)d->claims[i]=-1;
        d->io=(struct ac97_io){0,backend_read_io,backend_write_io,backend_now,backend_sleep};
        int e=playback_configure(d,p);if(e)continue;
        ksnprintf(d->playback_owner,sizeof(d->playback_owner),"audio-%02x:%02x.%x",p->bus,p->dev,p->fn);
        /* Publish the record to the IRQ dispatcher before installing its member. */
        auxiliary_count++;
        const char *reason=audio.reason;bool touched=audio.backend_touched;
        e=backend_dma_init(d);if(!audio.quarantined)audio.reason=reason;audio.backend_touched=touched;
        if(e){a->error=e;if(d->state.quarantine){a->admitted=true;break;}auxiliary_count--;memset(a,0,sizeof(*a));continue;}
        a->admitted=true;
        klog("[audio] auxiliary=%u controller=%02x:%02x.%x backend=%s rate=%u dma=independent",auxiliary_count,p->bus,p->dev,p->fn,d->name,d->state.rate);
    }
}
struct audio_dma_device *audio_playback_device(unsigned slot)
{ return slot && slot<=auxiliary_count?&auxiliary[slot-1].device:slot?NULL:&audio_dma; }
bool audio_capture_claim_idle(int claim,gen_t generation)
{
    for(unsigned i=0;i<=auxiliary_count;i++){
        struct audio_dma_device *d=audio_playback_device(i);
        if(d->claims[6]==claim && d->generations[6]==generation)return !d->capture.running && !d->state.quarantine;
    }return false;
}
static bool playback_capture_ready(unsigned slot)
{
    struct audio_dma_device *d=audio_playback_device(slot);
    return d && d->capture_ops && d->state.ready && !d->state.quarantine && (!slot || (auxiliary[slot-1].admitted && !auxiliary[slot-1].error));
}
static uint32_t playback_capture_identity(unsigned slot,unsigned source)
{
    struct audio_dma_device *d=audio_playback_device(slot);
    uint32_t identity=slot?playback_identity(&d->pci,d->kind):playback_identity(&audio.backend_pci,audio.caps.backend);
    return (identity&~7u)|(4+source);
}
int audio_capture_resolve(uint32_t identity,struct audio_dma_device **device,unsigned *source)
{
    bool automatic=!identity;if(!identity)identity=audio.defaults.capture;
    struct audio_dma_device *fallback=NULL;unsigned first=0;
    for(unsigned slot=0;slot<=auxiliary_count;slot++)if(playback_capture_ready(slot)){
        struct audio_dma_device *d=audio_playback_device(slot);
        for(unsigned input=0;input<=CIUKI_CAPTURE_MIX;input++)if(audio_capture_has_source(d,input)){
            if(!fallback){fallback=d;first=input;}
            if(identity==playback_capture_identity(slot,input)){*device=d;*source=input;return 0;}
        }
    }
    if(automatic && fallback){*device=fallback;*source=first;return 0;}return -ENODEV;
}
int audio_capture_enumerate(struct ciuki_audio_endpoint *r)
{
    if(!r || r->role!=CIUKI_ENDPOINT_CAPTURE)return -EINVAL;
    if(!audio.ready || audio.error || audio.quarantined)return -ENOENT;
    unsigned at=0,wanted=r->index;struct audio_dma_device *preferred=NULL;unsigned preferred_source=0;
    (void)audio_capture_resolve(0,&preferred,&preferred_source);
    for(unsigned slot=0;slot<=auxiliary_count;slot++)if(playback_capture_ready(slot)){
        struct audio_dma_device *d=audio_playback_device(slot);
        for(unsigned source=0;source<=CIUKI_CAPTURE_MIX;source++)if(audio_capture_has_source(d,source)){
            if(at++!=wanted)continue;static const char *const names[]={"Microphone","Line in","CD input","Stereo mix"};
            *r=(struct ciuki_audio_endpoint){.version=1,.size=sizeof(*r),.role=CIUKI_ENDPOINT_CAPTURE,.index=wanted,.identity=playback_capture_identity(slot,source),.source=source,.flags=CIUKI_ENDPOINT_GAIN,.selected=d==preferred && source==preferred_source};
            const struct pci_func *pci=slot?&d->pci:&audio.backend_pci;
            if(slot)ksnprintf(r->name,sizeof(r->name),"%s: %s (%02x:%02x.%x)",d->name,names[source],pci->bus,pci->dev,pci->fn);
            else ksnprintf(r->name,sizeof(r->name),"%s",names[source]);return 0;
        }
    }
    return -ENOENT;
}
int audio_playback_resolve(uint32_t identity)
{
    bool automatic=!identity;if(!identity)identity=audio.defaults.playback;
    if(!identity || identity==playback_identity(&audio.backend_pci,audio.caps.backend))return 0;
    for(unsigned i=0;i<auxiliary_count;i++)if(auxiliary[i].admitted && !auxiliary[i].error && auxiliary[i].device.state.ready &&
        !auxiliary[i].device.state.quarantine && identity==playback_identity(&auxiliary[i].device.pci,auxiliary[i].device.kind))return (int)i+1;
    return automatic?0:-ENODEV;
}
unsigned audio_playback_rate(unsigned endpoint)
{ return endpoint && endpoint<=auxiliary_count?auxiliary[endpoint-1].device.state.rate:audio_output_rate(); }
uint64_t audio_playback_played(unsigned endpoint)
{ return endpoint && endpoint<=auxiliary_count?auxiliary[endpoint-1].played:audio.played_output; }
uint64_t audio_playback_output(unsigned endpoint)
{ return endpoint && endpoint<=auxiliary_count?auxiliary[endpoint-1].output:audio.output; }
int audio_playback_error(unsigned endpoint)
{ return endpoint && endpoint<=auxiliary_count?auxiliary[endpoint-1].error:endpoint?-ENODEV:audio.error; }
void audio_playback_snapshot(unsigned endpoint,struct audio_transport *out)
{
    if(!out)return;if(!endpoint){audio_backend_snapshot(out);return;}
    memset(out,0,sizeof(*out));if(endpoint>auxiliary_count)return;
    uint32_t f=irq_save();*out=auxiliary[endpoint-1].device.state;irq_restore(f);
}
int audio_playback_enumerate(struct ciuki_audio_endpoint *r)
{
    if(!r || r->role!=CIUKI_ENDPOINT_PLAYBACK)return -EINVAL;
    if(!audio.ready || audio.error || audio.quarantined)return -ENOENT;
    unsigned ordinal=r->index,index=0;
    if(ordinal){unsigned seen=0;for(unsigned i=0;i<auxiliary_count;i++)if(auxiliary[i].admitted && !auxiliary[i].error && auxiliary[i].device.state.ready && !auxiliary[i].device.state.quarantine){if(++seen==ordinal){index=i+1;break;}}if(!index)return -ENOENT;}
    struct audio_dma_device *d=index?&auxiliary[index-1].device:&audio_dma;
    if(index && (!auxiliary[index-1].admitted || auxiliary[index-1].error || !d->state.ready || d->state.quarantine))return -ENOENT;
    uint32_t identity=index?playback_identity(&d->pci,d->kind):playback_identity(&audio.backend_pci,audio.caps.backend);
    *r=(struct ciuki_audio_endpoint){.version=1,.size=sizeof(*r),.role=CIUKI_ENDPOINT_PLAYBACK,.index=ordinal,.identity=identity,.source=index,.selected=audio_playback_resolve(0)==(int)index};
    const struct pci_func *pci=index?&d->pci:&audio.backend_pci;const char *name=index?d->name:audio.backend_name;
    if(pci->vendor)ksnprintf(r->name,sizeof(r->name),"%s (%02x:%02x.%x)",name?name:"Audio",pci->bus,pci->dev,pci->fn);
    else ksnprintf(r->name,sizeof(r->name),"%s",name?name:"System audio");return 0;
}
static bool playback_aux_active(unsigned endpoint)
{
    for(unsigned i=0;i<AUDIO_STREAMS;i++){
        struct audio_stream *s=audio.streams[i];
        if(s && s->playback_endpoint==endpoint && s->started && (s->queued || (audio_midi_active && audio_midi_active(s))))return true;
    }
    return false;
}
static void playback_aux_fail(struct playback_aux *a,int error)
{
    struct audio_dma_device *d=&a->device;
    if(d->midi_owner)es137x_midi_close(d,d->midi_owner);
    backend_midi_input_quiesce(d,false);
    int stop=d->capture.phys?audio_capture_shutdown(d):0;
    if(!stop)stop=audio_dma_stop(d);a->error=error?error:-EIO;d->state.ready=false;
    if(stop){d->state.quarantine=true;d->ops->inhibit(d);audio.quarantined=true;
        for(unsigned i=0;i<8;i++)if(d->claims[i]>=0)registry_quarantine(d->claims[i],d->generations[i]);}
    unsigned endpoint=(unsigned)(a-auxiliary)+1;
    for(unsigned i=0;i<AUDIO_STREAMS;i++)if(audio.streams[i] && audio.streams[i]->playback_endpoint==endpoint)kwait_wake_all(&audio.streams[i]->changed);
}
void audio_playback_service(void)
{
    if(!audio.ready || audio.error || backend_asleep)return;
    for(unsigned n=0;n<auxiliary_count;n++){
        struct playback_aux *a=&auxiliary[n];struct audio_dma_device *d=&a->device;
        if(!a->admitted || a->error || a->asleep)continue;
        bool active=playback_aux_active(n+1) || d->capture.running || d->emu.capture_running || d->cmi.running || (maestro_kind(d->kind) && maestro_capture_active(d));int e=audio_dma_progress(d);if(e==-EAGAIN)e=0;
        if(e){playback_aux_fail(a,e);continue;}
        uint32_t flags=irq_save();a->played=d->state.frame_base+d->state.generation_fetched;irq_restore(flags);
        if(d->state.running && !active && !a->pending && a->played>=a->non_silent){
            if(!a->drain_since)a->drain_since=g_ticks;
            if(g_ticks-a->drain_since>=20){
                e=audio_dma_stop(d);if(e){playback_aux_fail(a,e);continue;}
                d->state.frame_base=a->output;a->played=a->output;a->drain_since=0;
            }
        }else a->drain_since=0;
        if(!d->state.running && !active && !a->pending)continue;
        unsigned lead=audio_gap_lead(AUDIO_GAP_BUDGET_US,audio_playback_rate(n+1));
        for(unsigned turn=0;turn<lead && d->state.published-d->state.retired<lead;turn++){
            if(!a->pending){
                if(d->state.running && active){audio_mix_endpoint(a->quantum,AUDIO_QUANTUM,n+1,audio_playback_rate(n+1),a->output,false);
                    a->non_silent=a->output+AUDIO_QUANTUM;
                }else memset(a->quantum,0,sizeof(a->quantum));
                a->output+=AUDIO_QUANTUM;a->pending=true;
            }
            e=audio_dma_publish(d,a->quantum);if(e==-EAGAIN){e=0;break;}if(e)break;a->pending=false;
        }
        if(!e && !d->state.running && d->state.published>=2)e=audio_dma_start(d);
        if(e)playback_aux_fail(a,e);
        for(unsigned i=0;i<AUDIO_STREAMS;i++)if(audio.streams[i] && audio.streams[i]->playback_endpoint==n+1)kwait_wake_all(&audio.streams[i]->changed);
    }
}
bool audio_playback_running(void)
{ for(unsigned i=0;i<auxiliary_count;i++)if(auxiliary[i].device.state.running || auxiliary[i].pending)return true;return false; }
static void playback_aux_shutdown(void)
{
    for(unsigned i=0;i<auxiliary_count;i++)if(auxiliary[i].admitted){backend_dma_shutdown(&auxiliary[i].device);auxiliary[i].admitted=false;}
}
static int playback_aux_suspend(void)
{
    for(unsigned i=0;i<auxiliary_count;i++){
        struct playback_aux *a=&auxiliary[i];struct audio_dma_device *d=&a->device;if(!a->admitted || a->asleep)continue;
        if(a->error || d->state.quarantine)return -EIO;
        if(d->midi_owner){const void *owner=d->midi_owner;es137x_midi_close(d,owner);d->midi_owner=owner;}
        backend_midi_input_quiesce(d,true);
        a->saved=*d;a->asleep=true;
        if(maestro_kind(d->kind)){int save=maestro_power_save(d);if(save){a->asleep=false;return save;}}
        int e=0;
        if(d->capture.running && d->capture_ops){kmutex_lock(&d->register_lock);
            e=d->voice_codec_read(d,0x1a,&a->saved.capture.active_select);if(!e)e=d->voice_codec_read(d,0x1c,&a->saved.capture.active_gain);
            if(!e)e=d->capture_ops->halt(d);if(!e)d->capture.running=false;kmutex_unlock(&d->register_lock);}
        if(!e && d->cmi.running)e=cmipci_capture_stop(d);
        if(!e)e=audio_dma_stop(d);if(!e)e=d->ops->mute(d,true);
        if(!e && audiomore_kind(d->kind))e=audiomore_power_save(d);
        if(!e && emu10k1_kind(d->kind))e=emu10k1_power_suspend(d);d->state.ready=false;
        if(e){playback_aux_fail(a,e);return e;}
    }
    return 0;
}
static void playback_restore_owner(struct audio_dma_device *d,const struct audio_dma_device *saved)
{
    memcpy(d->codec_saved,saved->codec_saved,sizeof(d->codec_saved));d->codec_saved_count=saved->codec_saved_count;d->codec=saved->codec;
    d->saved_link=saved->saved_link;d->saved_legacy=saved->saved_legacy;d->link_changed=saved->link_changed;d->legacy_changed=saved->legacy_changed;
    memcpy(d->saved_mixer,saved->saved_mixer,sizeof(d->saved_mixer));memcpy(d->ak,saved->ak,sizeof(d->ak));
    memcpy(d->voice_saved,saved->voice_saved,sizeof(d->voice_saved));d->voice_saved_count=saved->voice_saved_count;
    d->ymf_config48=saved->ymf_config48;d->ymf_config4c=saved->ymf_config4c;d->ymf_link_changed=saved->ymf_link_changed;
    d->emu.hcfg=saved->emu.hcfg;d->emu.iocfg=saved->emu.iocfg;d->emu.config_saved=saved->emu.config_saved;
    d->cmi.misc=saved->cmi.misc;d->cmi.ext=saved->cmi.ext;memcpy(d->cmi.mixer,saved->cmi.mixer,sizeof(d->cmi.mixer));memcpy(d->cmi.native,saved->cmi.native,sizeof(d->cmi.native));d->cmi.saved=saved->cmi.saved;
}
static int playback_aux_resume(void)
{
    int first=0;
    for(unsigned i=0;i<auxiliary_count;i++){
        struct playback_aux *a=&auxiliary[i];struct audio_dma_device *d=&a->device;if(!a->asleep)continue;
        d->activation_deadline=audio_hw_deadline(d,7000);
        int e=backend_controller_rebuild(d);d->codec_saved_count=0;
        if(!e)e=d->state.quarantine?-EIO:d->ops->prepare(d);
        if(!e)e=backend_controller_attach(d);if(!e)e=audio_dma_prove(d);
        playback_restore_owner(d,&a->saved);d->activation_deadline=0;
        if(!e)d->state.ready=true;
        if(!e && maestro_kind(d->kind))e=maestro_power_resume(d);
        if(!e){struct ciuki_mixer_master full=audio.master;full.left=full.right=100;kmutex_lock(&d->register_lock);e=audio_dma_master_locked(d,&full);kmutex_unlock(&d->register_lock);}
        if(!e && a->saved.capture.running && d->capture_ops){kmutex_lock(&d->register_lock);
            e=d->voice_codec_write(d,0x1a,a->saved.capture.active_select);if(!e)e=d->voice_codec_write(d,0x1c,a->saved.capture.active_gain);if(!e)e=d->capture_ops->start(d);
            if(!e){d->capture.running=true;d->capture.last_frame=0;d->capture.produced=d->capture.consumed=0;d->capture.phase=0;
                memcpy(d->capture.saved,a->saved.capture.saved,sizeof(d->capture.saved));d->capture.observed=d->capture.progressed=d->io.now(d->io.cookie);}kmutex_unlock(&d->register_lock);}
        if(!e && a->saved.cmi.running)e=cmipci_capture_start(d,a->saved.cmi.rate);
        if(!e && d->midi_owner){const void *owner=d->midi_owner;d->midi_owner=NULL;e=es137x_midi_open(d,owner);}
        if(!e)e=backend_midi_input_restore(d);
        if(e){playback_aux_fail(a,e);if(!first)first=e;}else{d->state.frame_base=a->output-(a->pending?AUDIO_QUANTUM:0);a->played=d->state.frame_base;a->drain_since=0;}
        a->asleep=false;
    }
    return first;
}
