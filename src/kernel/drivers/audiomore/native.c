/* SPDX-License-Identifier: GPL-2.0-only
 * Native cyclic transport over the complete upstream PCI chip roots. */
#include "internal.h"
#define AM_FRAMES (AUDIO_HW_SLOTS*AUDIO_QUANTUM)
static const unsigned am_port_size[5]={64,16,16,4,4};
static unsigned am_config_count(const struct audio_dma_device *d){return d->kind==AUDIO_SOLO1 ? 3 : 1;}
static unsigned am_config_width(const struct audio_dma_device *d,unsigned i){return d->kind!=AUDIO_SOLO1 ? 1 : i==1 ? 4 : 2;}
static const unsigned am_config[3]={0x40,0x50,0x60};
static const struct {unsigned vendor,device;enum audio_backend_kind kind;} audiomore_ids[]={
 {0x125d,0x1969,AUDIO_SOLO1},
 {0x12eb,0x0001,AUDIO_AU8820},
 {0x12eb,0x0002,AUDIO_AU8830},
 {0x12eb,0x0003,AUDIO_AU8810}
};
bool audiomore_match(const struct pci_func *p,enum audio_backend_kind *kind)
{
 if(p->class_code!=4 || p->subclass!=1)return false;
 for(unsigned i=0;i<ARRAY_SIZE(audiomore_ids);i++)if(p->vendor==audiomore_ids[i].vendor && p->device==audiomore_ids[i].device){*kind=audiomore_ids[i].kind;return true;}
 return false;
}
int audiomore_resources(struct audio_dma_device *d)
{
 const struct pci_func *p=&d->pci;
 if((p->header_type&0x7f) || !(p->command&(d->kind==AUDIO_SOLO1 ? 1u : 2u)) || !audio_pci_routed(&d->io,p))return -ENODEV;
 if(d->kind==AUDIO_SOLO1) {
  for(unsigned i=0;i<5;i++) {
   unsigned b=p->bar[i]&~3u,s=am_port_size[i];
   if(!(p->bar[i]&1) || !b || b>0x10000-s || (b&(s-1)))return -ENODEV;
   for(unsigned j=0;j<i;j++) {unsigned a=p->bar[j]&~3u;if(b<a+am_port_size[j] && a<b+s)return -ENODEV;}
  }
  d->base=p->bar[0]&~3u;d->bytes=am_port_size[0];
 } else {
  unsigned b=p->bar[0]&~15u;
  if((p->bar[0]&15) || !b || b>0xfffc0000 || (b&0x3ffff))return -ENODEV;
  d->mmio_phys=b;d->bytes=4096;
 }
 return 0;
}
static int am_power_state(struct audio_dma_device *d)
{
    u32 status=audio_pci_read(&d->io,&d->pci,4);
    if(status==UINT32_MAX)return -EIO;
    if(!(status&(1u<<20)))return 0;
    unsigned next=audio_pci_read(&d->io,&d->pci,0x34)&0xfc;
    u32 seen[2]={0,0};
    for(unsigned count=0;next && count<48;count++) {
        if(next<0x40 || next>0xf8 || (seen[next/128]&(1u<<((next%128)/4))))return -ENODEV;
        seen[next/128]|=1u<<((next%128)/4);
        u32 cap=audio_pci_read(&d->io,&d->pci,next);
        if(cap==UINT32_MAX)return -EIO;
        if((cap&255)==1 && (audio_pci_read(&d->io,&d->pci,next+4)&3)) {d->reason="power_state_unqualified";return -ENODEV;}
        next=(cap>>8)&0xfc;
    }
    return next ? -ENODEV : 0;
}
static struct snd_pcm_substream *am_stream(unsigned s)
{return audiomore.pcm && s<2 ? audiomore.pcm->streams[s].substream : 0;}
static bool am_lease_idle(int h,gen_t g)
{
 if(!audiomore.owner || audiomore.live || audiomore.owner->state.quarantine)return false;
 for(unsigned i=0;i<5;i++)if(audiomore.ports[i].claim==h && audiomore.ports[i].generation==g)return true;
 return false;
}
static int am_claim(unsigned slot,enum res_type type,unsigned base,unsigned bytes)
{
 struct audiomore_context *c=&audiomore;
 int h=registry_claim(type,base,base+bytes,"audiomore",false);if(h<0)return h;
 c->ports[slot].claim=h;c->ports[slot].generation=registry_get(h)->generation;
 return registry_activate(h,c->ports[slot].generation);
}
static int am_extra_resources(struct audio_dma_device *d)
{
 struct audiomore_context *c=&audiomore;
 if(d->kind==AUDIO_SOLO1) {
  for(unsigned i=0;i<5;i++) {
   c->ports[i].base=d->pci.bar[i]&~3u;c->ports[i].size=am_port_size[i];
   if(i){int e=am_claim(i,RES_PORT,c->ports[i].base,c->ports[i].size);if(e)return e;}
  }
 } else {
  int e=am_claim(1,RES_MMIO,d->mmio_phys+4096,0x40000-4096);if(e)return e;
  void *p=d->mmio_read ? (void *)d->mmio : vmm_map_mmio(d->mmio_phys,0x40000,true);
  if(!p)return -ENOMEM;
  c->mapping[0].ptr=p;c->mapping[0].phys=d->mmio_phys;c->mapping[0].size=0x40000;
 }
 return 0;
}
static int am_open(struct audio_dma_device *d,unsigned stream)
{
 audiomore.poll_budget=32768;
 struct snd_pcm_substream *s=am_stream(stream);if(!s || !s->ops)return -EIO;
 if(!(audiomore.opened&(1u<<stream))) {int e=s->ops->open(s);if(e)return e;audiomore.opened|=1u<<stream;}
 struct snd_pcm_runtime *r=s->runtime;
 unsigned phys=stream?d->capture.phys:d->phys;
 if(!phys || phys>audio_voice_mask(d)-(AUDIO_HW_BYTES-1))return -EIO;
 r->format=SNDRV_PCM_FORMAT_S16_LE;r->channels=2;r->rate=AUDIO_RATE;r->rate_num=768000;r->rate_den=16;
 r->buffer_size=AM_FRAMES;r->period_size=AUDIO_QUANTUM;r->periods=AUDIO_HW_SLOTS;
 r->dma_addr=phys;r->dma_area=(u8 *)(stream ? d->capture.pcm : d->pcm);r->dma_bytes=AUDIO_HW_BYTES;
 struct snd_pcm_hw_params p={AUDIO_RATE,AUDIO_QUANTUM*4,AUDIO_HW_SLOTS,AUDIO_HW_BYTES};
 int e=s->ops->hw_params ? s->ops->hw_params(s,&p) : 0;
 if(!e)e=s->ops->prepare(s);
 if(!e)audiomore.prepared|=1u<<stream;
 return e ? e : audiomore.error;
}
static int am_stop(struct audio_dma_device *d,unsigned stream)
{
 audiomore.poll_budget=32768;
 if(audiomore.owner!=d || !(audiomore.prepared&(1u<<stream)))return 0;
 struct snd_pcm_substream *s=am_stream(stream);int e=s->ops->trigger(s,SNDRV_PCM_TRIGGER_STOP);if(e)return e;
 for(unsigned attempt=0;attempt<100;attempt++) {
  unsigned a,b;
  if(!audiomore.engine->idle(&audiomore,stream) && !audiomore.engine->position(&audiomore,stream,&a)) {
   d->io.sleep(d->io.cookie,2);
   if(!audiomore.engine->idle(&audiomore,stream) && !audiomore.engine->position(&audiomore,stream,&b) && a==b)return 0;
  }
  d->io.sleep(d->io.cookie,1);
 }
 d->reason="dma_stop_unproved";return -EIO;
}
static int am_cursor(struct audio_dma_device *d,unsigned stream,unsigned *frame)
{
 if(audiomore.owner!=d || !(audiomore.prepared&(1u<<stream)))return -EIO;
 audiomore.poll_budget=32768;return audiomore.engine->position(&audiomore,stream,frame);
}
static int am_play_cursor(struct audio_dma_device *d,unsigned *frame){return am_cursor(d,0,frame);}
static int am_capture_cursor(struct audio_dma_device *d,unsigned *frame){return am_cursor(d,1,frame);}
static int am_start_stream(struct audio_dma_device *d,unsigned stream)
{
 int e=am_open(d,stream);if(e)return e;
 e=am_stream(stream)->ops->trigger(am_stream(stream),SNDRV_PCM_TRIGGER_START);
 return e ? e : audiomore.error;
}
static int am_start(struct audio_dma_device *d,bool proof){(void)proof;return am_start_stream(d,0);}
static int am_halt(struct audio_dma_device *d){int e=am_stop(d,0);if(!e)d->state.running=false;return e;}
static int am_capture_start(struct audio_dma_device *d){return am_start_stream(d,1);}
static int am_close(unsigned stream)
{
 if(!(audiomore.opened&(1u<<stream)))return 0;
 struct snd_pcm_substream *s=am_stream(stream);
 int e=s->ops->hw_free ? s->ops->hw_free(s) : 0;
 if(!e && s->ops->close)e=s->ops->close(s);
 if(!e){audiomore.opened&=~(1u<<stream);audiomore.prepared&=~(1u<<stream);}
 return e;
}
static int am_capture_halt(struct audio_dma_device *d)
{int e=am_stop(d,1);return e ? e : am_close(1);}
static struct audio_frame am_sample(struct audio_dma_device *d,unsigned frame)
{
 struct audio_frame value={0};if(audiomore.owner!=d || frame>=AM_FRAMES)return value;
 struct snd_pcm_substream *s=am_stream(1);
 if(s && s->ops->copy) {
  struct iov_iter it={(u8 *)&value,sizeof(value),0};
  if(s->ops->copy(s,0,frame*4,&it,4))audiomore.error=-EIO;
 } else value=d->capture.pcm[frame];
 return value;
}
static int am_capture_source(struct audio_dma_device *d,unsigned source)
{
 if(d->kind!=AUDIO_SOLO1)return -EINVAL;
 static const unsigned ess_source[]={0,6,2,5};
 if(source>=ARRAY_SIZE(ess_source))return -EINVAL;
 return audiomore.engine->codec_write(d,0x1a,ess_source[source]);
}
static int am_mute(struct audio_dma_device *d,bool mute)
{
 if(audiomore.owner!=d)return -EIO;
 if(d->kind!=AUDIO_SOLO1)return audio_dma_codec_mute(d,mute,audiomore.engine->codec_write);
 bool found=false;
 for(unsigned i=0;i<audiomore.ncontrols;i++) {
  struct snd_kcontrol *c=audiomore.controls[i];
  if(c->put && !c->id.index && (!strncmp(c->id.name,"Master Playback Switch",48) || !strncmp(c->id.name,"Master Playback Volume",48) || !strncmp(c->id.name,"PCM Playback Volume",48))) {
   struct snd_ctl_elem_info info={0};if(!c->info || c->info(c,&info))return -EIO;
   struct snd_ctl_elem_value v={0};v.value.integer.value[0]=v.value.integer.value[1]=info.type==SNDRV_CTL_ELEM_TYPE_BOOLEAN ? !mute : mute ? info.value.integer.min : info.value.integer.max;
   int e=c->put(c,&v);if(e<0)return e;
   struct snd_ctl_elem_value got={0};if(!c->get || c->get(c,&got)<0)return -EIO;
   for(unsigned channel=0;channel<info.count;channel++)if(got.value.integer.value[channel]!=v.value.integer.value[channel])return -EIO;
   found=true;
  }
 }
 return !found || audiomore.error ? -EIO : 0;
}
static bool am_ack(struct audio_dma_device *d)
{
 if(audiomore.owner!=d || !audiomore.engine)return false;
 /* IRQ work gets its own bound and cannot replenish an interrupted thread's
  * hardware wait. Normal long-running streams do not share a lifetime cap. */
 unsigned remaining=audiomore.poll_budget;audiomore.poll_budget=32768;
 bool handled=audiomore.engine->ack(&audiomore);audiomore.poll_budget=remaining;return handled;
}
static void am_inhibit(struct audio_dma_device *d)
{
 if(audiomore.owner!=d)return;
 if(audiomore.prepared&1)(void)am_stream(0)->ops->trigger(am_stream(0),SNDRV_PCM_TRIGGER_STOP);
}
int audiomore_bridge_restore(void);
int audiomore_release(struct audio_dma_device *d)
{
 struct audiomore_context *c=&audiomore;if(c->owner!=d)return 0;
 if(d->state.quarantine)return -EIO;
 for(unsigned s=0;s<2;s++)if(c->prepared&(1u<<s)){int e=am_stop(d,s);if(e)return e;}
 c->poll_budget=32768;
 for(unsigned s=0;s<2;s++){int closed=am_close(s);if(closed)return closed;}
 int e=c->engine ? c->engine->quiesce(c) : 0;
 if(e){d->reason="audiomore_stop_unproved";return e;}
 e=audiomore_bridge_restore();if(e){d->reason="audiomore_bridge_restore_unproved";return e;}
 if(c->config_valid)for(unsigned i=0;i<am_config_count(d);i++) {
  unsigned w=am_config_width(d,i);audio_pci_write(&d->io,&d->pci,am_config[i],c->configs[i],w);
  unsigned v=audio_pci_read(&d->io,&d->pci,am_config[i]);
  if((v&(w==4?UINT32_MAX:w==2?0xffff:0xff))!=c->configs[i]){d->reason="audiomore_restore_unproved";return -EIO;}
 }
 c->live=false;
 for(unsigned i=0;i<5;i++)if(c->ports[i].claim>=0) {
  const __typeof__(*registry_get(0)) *r=registry_get(c->ports[i].claim);
  e=r && r->state==RS_CLAIMED ? 0 : registry_quiesce(c->ports[i].claim,c->ports[i].generation,am_lease_idle);
  if(!e)e=registry_release(c->ports[i].claim,c->ports[i].generation);
  if(e){registry_quarantine(c->ports[i].claim,c->ports[i].generation);return e;}
  c->ports[i].claim=-1;
 }
 if(c->mapping[0].ptr && !d->mmio_read)vmm_revoke_mmio(c->mapping[0].ptr,c->mapping[0].size);
 for(unsigned i=0;i<AUDIOMORE_ALLOCATIONS;i++)if(c->allocation[i].ptr)audiomore_free(c->allocation[i].ptr);
 memset(c,0,sizeof(*c));return 0;
}
static int am_prepare(struct audio_dma_device *d)
{
 struct audiomore_context *c=&audiomore;
 if(c->owner && c->owner!=d)return -EBUSY;
 if(c->owner==d && c->suspended && c->engine->resume) {
  c->poll_budget=32768;int e=c->engine->resume(c);if(e)return e;
  c->suspended=false;c->prepared=0;return am_open(d,0);
 }
 if(c->owner==d){int e=audiomore_release(d);if(e)return e;}
 if(audio_pci_read(&d->io,&d->pci,0)!=((u32)d->pci.device<<16|d->pci.vendor))return -ENODEV;
 int power=am_power_state(d);if(power)return power;
 if(!d->pcm || !d->phys)return -EINVAL;
 c->owner=d;for(unsigned i=0;i<5;i++)c->ports[i].claim=-1;
 c->engine=d->kind==AUDIO_SOLO1 ? &audiomore_solo1 : d->kind==AUDIO_AU8820 ? &audiomore_au8820 : d->kind==AUDIO_AU8830 ? &audiomore_au8830 : &audiomore_au8810;
 c->pci=(struct pci_dev){.dev={c},.irq=d->state.irq,.vendor=d->pci.vendor,.device=d->pci.device,.revision=d->pci.revision};
 c->card.dev=&c->pci.dev;
 d->voice_restore=audiomore_release;
 int e=am_extra_resources(d);if(e){int cleanup=audiomore_release(d);return cleanup ? cleanup : e;}
 for(unsigned i=0;i<am_config_count(d);i++) {
  unsigned v=audio_pci_read(&d->io,&d->pci,am_config[i]);
  if(v==UINT32_MAX){int cleanup=audiomore_release(d);return cleanup ? cleanup : -ENODEV;}unsigned w=am_config_width(d,i);c->configs[i]=v&(w==4 ? UINT32_MAX : w==2 ? 0xffff : 0xff);
 }
 c->poll_budget=32768;
 c->config_valid=true;c->initializing=true;d->touched=true;
 e=c->engine->create(c);c->initializing=false;
 if(!e)e=c->error;if(e)return e;
 d->voice_codec_read=c->engine->codec_read;d->voice_codec_write=c->engine->codec_write;
 if(d->kind!=AUDIO_SOLO1)e=audio_dma_codec_prepare(d,c->engine->codec_read,c->engine->codec_write);
 else d->capture_source=am_capture_source;
 if(!e)e=am_open(d,0);
 static const struct audio_capture_ops capture={am_capture_start,am_capture_halt,am_capture_cursor,am_sample};
 if(!e){d->capture_ops=&capture;d->state.rate=AUDIO_RATE;c->live=true;d->reason=0;}
 return e;
}
const struct audio_dma_ops audiomore_ops={am_prepare,am_start,am_halt,am_play_cursor,am_mute,am_ack,am_inhibit};

int audiomore_power_save(struct audio_dma_device *d)
{
 if(audiomore.owner!=d || !audiomore.engine || !audiomore.engine->suspend)return 0;
 audiomore.poll_budget=32768;int e=audiomore.engine->suspend(&audiomore);
 if(!e)audiomore.suspended=true;return e ? e : audiomore.error;
}
