/* SPDX-License-Identifier: GPL-2.0-only
 * Native sequencer service for the complete upstream EMU8000/EMUX stack.
 * All calls are serialized by the audio worker/register lock, never IRQs.
 * Soundfont records are the upstream SFNT/OSS patch format, not SF2 files. */
#include "compat/awe_linux.h"
#include "internal.h"
#include <sound/emu8000.h>
#include <sound/seq_midi_event.h>
#include <sound/hwdep.h>
int audiomore_awe_chip_create(struct snd_card *,unsigned,void **);
int audiomore_awe_chip_quiet(void *);
int audiomore_awe_synth_create(void *);
int audiomore_awe_synth_free(void *);
void *audiomore_awe_synth(void *);
void audiomore_timers(void);
static struct {
 void *device;
 struct snd_emux *emu;
 struct snd_midi_event *parser;
 struct snd_seq_port_callback ports[SNDRV_EMUX_MAX_PORTS];
 unsigned count;
 bool client,created;
} awe;
int snd_seq_device_new(struct snd_card *c,int n,const char *id,int size,struct snd_seq_device **out)
{
 if(size<0 || size>256)return -EINVAL;
 struct snd_seq_device *d=audiomore_alloc(sizeof(*d)+(unsigned)size,true);
 if(!d)return -ENOMEM;
 d->card=c;d->device=n;d->id=id;d->argsize=size;d->dev.context=&audiomore;*out=d;return 0;
}
int snd_seq_create_kernel_client(struct snd_card *c,int n,const char *fmt,...)
{(void)c;(void)n;(void)fmt;if(awe.client)return -EBUSY;awe.client=true;return 1;}
int snd_seq_event_port_attach(int client,struct snd_seq_port_callback *cb,int cap,int type,int channels,int voices,char *name)
{
 (void)cap;(void)type;(void)channels;(void)voices;(void)name;
 if(client!=1 || !awe.client || awe.count>=SNDRV_EMUX_MAX_PORTS || !cb || !cb->event_input)return -EINVAL;
 awe.ports[awe.count]=*cb;return awe.count++;
}
int snd_seq_delete_kernel_client(int client)
{
 if(client!=1 || !awe.client)return -EINVAL;
 for(unsigned i=0;i<awe.count;i++)if(awe.ports[i].private_free)awe.ports[i].private_free(awe.ports[i].private_data);
 memset(awe.ports,0,sizeof(awe.ports));awe.count=0;awe.client=false;return 0;
}
int snd_seq_expand_var_event(const struct snd_seq_event *ev,int count,char *buf,int kernel,int aligned)
{
 (void)kernel;(void)aligned;
 unsigned n=ev->data.ext.len;
 if(count<0 || (n&SNDRV_SEQ_EXT_MASK) || n>(unsigned)count || !audiomore_access(ev->data.ext.ptr,n))return -EFAULT;
 memcpy(buf,ev->data.ext.ptr,n);return n;
}
/* ALSA virtual MIDI publication uses a native client/port pair; dispatch is
 * below through the very same retained event_input, not a dummy endpoint. */
int snd_virmidi_new(struct snd_card *card,int index,struct snd_rawmidi **out)
{
 (void)index;
 struct snd_rawmidi *r=audiomore_alloc(sizeof(*r),true);
 struct snd_virmidi_dev *d=audiomore_alloc(sizeof(*d),true);
 if(!r || !d)return -ENOMEM;
 r->dev=card->dev;r->private_data=d;*out=r;return 0;
}
int audiomore_pnp_awe_activate(unsigned,const int [3],const gen_t [3]);
int audiomore_pnp_awe_restore(void);
static int awe_quiesce(struct audiomore_context *c)
{
 (void)c;
 if(awe.created){int e=audiomore_awe_synth_free(awe.device);if(e)return e;awe.created=false;awe.emu=0;}
 int e=audiomore_awe_chip_quiet(awe.device);if(e)return e;
 e=audiomore_pnp_awe_restore();if(e)return e;
 if(awe.parser)snd_midi_event_free(awe.parser);
 memset(&awe,0,sizeof(awe));return 0;
}
static const struct audiomore_engine awe_engine={.quiesce=awe_quiesce};
int audiomore_awe_prepare(struct audio_dma_device *d,unsigned port)
{
 if(!port)return 0;
 if(audiomore.owner) return audiomore.owner==d && awe.created ? 0 : -EBUSY;
 memset(&awe,0,sizeof(awe));
 audiomore.owner=d;audiomore.engine=&awe_engine;audiomore.card.dev=&audiomore.pci.dev;audiomore.pci.dev.context=&audiomore;
 for(unsigned i=0;i<5;i++)audiomore.ports[i].claim=-1;
 for(unsigned i=0;i<3;i++) {
  unsigned base=port+i*0x400;
  int h=registry_claim(RES_PORT,base,base+4,"audiomore",false);if(h<0)return h;
  audiomore.ports[i].claim=h;audiomore.ports[i].generation=registry_get(h)->generation;
  int e=registry_activate(h,audiomore.ports[i].generation);if(e)return e;
  audiomore.ports[i].base=base;audiomore.ports[i].size=4;
 }
 int claims[3];gen_t generations[3];
 for(unsigned i=0;i<3;i++){claims[i]=audiomore.ports[i].claim;generations[i]=audiomore.ports[i].generation;}
 int e=audiomore_pnp_awe_activate(port,claims,generations);if(e)return e;
 audiomore.poll_budget=32768;
 e=audiomore_awe_chip_create(&audiomore.card,port,&awe.device);
 if(!e)e=audiomore_awe_synth_create(awe.device);
 if(!e){awe.created=true;awe.emu=audiomore_awe_synth(awe.device);e=snd_midi_event_new(MAX_MIDI_EVENT_BUF,&awe.parser);}
 if(!e)e=audiomore.error;
 if(!e){audiomore.live=true;klog("[audio] EMU8000 native sequencer ready (sample bank required)");}
 return e;
}
bool audiomore_awe_ready(struct audio_dma_device *d)
{return audiomore.owner==d && awe.created && awe.emu && awe.parser && !audiomore.error;}
/* Caller supplies one complete bounded SFNT record, copied into kernel-owned
 * memory. The upstream loader validates sample/voice/effect record lengths.
 * No Linux user pointers or address-sized records cross the native ABI. */
int audiomore_awe_load_patch(struct audio_dma_device *d,const void *data,size_t bytes)
{
 if(!audiomore_awe_ready(d) || !data || bytes<sizeof(struct soundfont_patch_info) || bytes>1024*1024)return -EINVAL;
 struct soundfont_patch_info p;memcpy(&p,data,sizeof(p));
 if(p.len<0 || (size_t)p.len!=bytes-sizeof(p))return -EINVAL;
 audiomore.input=data;audiomore.input_bytes=bytes;audiomore.poll_budget=32768;
 int e=awe.emu->hwdep->ops.ioctl(awe.emu->hwdep,0,SNDRV_EMUX_IOCTL_LOAD_PATCH,(unsigned long)data);
 audiomore.input=0;audiomore.input_bytes=0;
 return e ? e : audiomore.error;
}
int audiomore_awe_midi_open(struct audio_dma_device *d,const void *owner)
{
 if(!owner || !audiomore_awe_ready(d))return -ENODEV;
 if(d->midi_owner)return -EBUSY;
 snd_midi_event_reset_encode(awe.parser);d->midi_owner=owner;return 0;
}
int audiomore_awe_midi_write(struct audio_dma_device *d,const void *owner,u8 byte)
{
 if(d->midi_owner!=owner || !audiomore_awe_ready(d) || !d->state.ready || d->state.quarantine)return -ENODEV;
 audiomore.poll_budget=32768;audiomore_timers();
 struct snd_seq_event ev={0};
 if(snd_midi_event_encode_byte(awe.parser,byte,&ev)) {
  if(!awe.count)return -ENODEV;
  struct snd_seq_port_callback *p=&awe.ports[0];
  int e=p->event_input(&ev,1,p->private_data,0,0);if(e)return e;
 }
 return audiomore.error;
}
void audiomore_awe_midi_close(struct audio_dma_device *d,const void *owner)
{
 if(d->midi_owner!=owner)return;
 if(audiomore_awe_ready(d) && !d->state.quarantine){audiomore.poll_budget=32768;snd_emux_terminate_all(awe.emu);snd_midi_event_reset_encode(awe.parser);}
 d->midi_owner=0;
}

bool audiomore_awe_midi_pending(struct audio_dma_device *d)
{return audiomore_awe_ready(d) && awe.emu->timer_active;}
