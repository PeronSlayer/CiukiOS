/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#include <sound/timer.h>
#include <sound/hwdep.h>
#include <sound/mpu401.h>
#include <ciuki/joystick.h>
#include <ciuki/timing.h>
#pragma weak gameport_admit_borrowed
#pragma weak gameport_withdraw
int audiomore_timer_new(struct snd_card *c,const char *name,struct snd_timer_id *id,struct snd_timer **out)
{
 (void)c;(void)id;struct snd_timer *t=audiomore_alloc(sizeof(*t),true);if(!t)return -ENOMEM;
 ksnprintf(t->name,sizeof(t->name),"%s",name);*out=t;return 0;
}
int audiomore_hwdep_new(struct snd_card *c,const char *name,int id,struct snd_hwdep **out)
{
 (void)c;(void)id;struct snd_hwdep *h=audiomore_alloc(sizeof(*h),true);if(!h)return -ENOMEM;
 ksnprintf(h->id,sizeof(h->id),"%s",name);*out=h;return 0;
}
struct gameport *gameport_allocate_port(void)
{
 if(audiomore.gameport)return 0;
 audiomore.gameport=audiomore_alloc(sizeof(*audiomore.gameport),true);return audiomore.gameport;
}
static uint8_t am_game_read(void *context,uint16_t base)
{struct gameport *g=context;(void)base;return g->read ? g->read(g) : audiomore_in(g->io,1);}
static void am_game_trigger(void *context,uint16_t base)
{struct gameport *g=context;(void)base;if(g->trigger)g->trigger(g);else audiomore_out(g->io,255,1);}
static uint64_t am_game_clock(void *context)
{(void)context;uint64_t cycles=ktime_cycles();return g_tsc_per_ms ? (cycles/g_tsc_per_ms)*1193+(cycles%g_tsc_per_ms)*1193/g_tsc_per_ms : 0;}
void gameport_register_port(struct gameport *g)
{
 if(!g)return;
 if(g->open && g->open(g,GAMEPORT_MODE_RAW)){audiomore.error=-EIO;return;}
 struct audio_dma_device *d=audiomore.owner;
 unsigned i=d->kind==AUDIO_SOLO1 ? 4 : 1;
 unsigned base=g->io ? g->io : 0x8000u|((unsigned)d->pci.dev<<3)|d->pci.fn;
 struct gameport_io io={am_game_read,am_game_trigger,am_game_clock,g};
 if(gameport_admit_borrowed) {
  int e=gameport_admit_borrowed(base,&d->pci,&io,audiomore.ports[i].claim,audiomore.ports[i].generation);
  if(e){audiomore.error=e;return;}
 }
 audiomore.gameport_base=base;
}
void gameport_unregister_port(struct gameport *g)
{
 if(g && audiomore.gameport==g){
  if(gameport_withdraw && audiomore.gameport_base)gameport_withdraw(audiomore.gameport_base,g);
  audiomore.gameport_base=0;audiomore_free(g);audiomore.gameport=0;
 }
}
void audiomore_timers(void);
bool audiomore_awe_ready(struct audio_dma_device *);
int audiomore_awe_midi_open(struct audio_dma_device *,const void *);
int audiomore_awe_midi_write(struct audio_dma_device *,const void *,u8);
void audiomore_awe_midi_close(struct audio_dma_device *,const void *);
bool audiomore_midi_ready(struct audio_dma_device *d)
{return audiomore.owner==d && !audiomore.error && (d->kind==AUDIO_SB16 ? audiomore_awe_ready(d) : audiomore.rawmidi && audiomore.rawmidi->ops[0]);}
bool audiomore_midi_input_ready(struct audio_dma_device *d)
{return audiomore.owner==d && !audiomore.error && audiomore.rawmidi && audiomore.rawmidi->ops[1] && d->state.ready && !d->state.quarantine;}
int audiomore_midi_input_open(struct audio_dma_device *d,const void *owner)
{
 if(!owner || !audiomore_midi_input_ready(d))return -ENODEV;
 kmutex_lock(&d->register_lock);
 int e=d->midi_input_owner ? -EBUSY : 0;
 if(!e) {
  audiomore.midi_input=(struct snd_rawmidi_substream){.rmidi=audiomore.rawmidi};
  e=audiomore.rawmidi->ops[1]->open(&audiomore.midi_input);
  if(!e){d->midi_input_owner=owner;audiomore.rawmidi->ops[1]->trigger(&audiomore.midi_input,1);}
 }
 kmutex_unlock(&d->register_lock);return e;
}
int audiomore_midi_input_read(struct audio_dma_device *d,const void *owner,uint8_t *bytes,unsigned count)
{
 if(!audiomore_midi_input_ready(d) || d->midi_input_owner!=owner)return -ENODEV;
 kmutex_lock(&d->register_lock);
 /* MPU-401's own polling timer/interrupt drains RX, with the upstream
  * 128-byte bound and RX_EMPTY test; the port copies into this ring. */
 audiomore_timers();
 snd_mpu401_uart_interrupt(d->pci.irq_line,audiomore.rawmidi->private_data);
 struct snd_rawmidi_substream *s=&audiomore.midi_input;
 uint32_t f=irq_save();if(count>s->count)count=s->count;
 for(unsigned i=0;i<count;i++)bytes[i]=s->buffer[(s->head+i)%sizeof(s->buffer)];
 s->head=(s->head+count)%sizeof(s->buffer);s->count-=count;irq_restore(f);
 kmutex_unlock(&d->register_lock);return (int)count;
}
void audiomore_midi_input_close(struct audio_dma_device *d,const void *owner)
{
 if(!d || !owner || d->midi_input_owner!=owner)return;
 kmutex_lock(&d->register_lock);
 if(!d->midi_input_suspended && audiomore.owner==d && audiomore.rawmidi && audiomore.rawmidi->ops[1]) {
  audiomore.rawmidi->ops[1]->trigger(&audiomore.midi_input,0);
  (void)audiomore.rawmidi->ops[1]->close(&audiomore.midi_input);
 }
 if(audiomore.owner==d)audiomore.midi_input.count=0;
 d->midi_input_owner=0;d->midi_input_started=false;d->midi_input_suspended=false;
 kmutex_unlock(&d->register_lock);
}
int audiomore_midi_open(struct audio_dma_device *d,const void *owner)
{
 if(!owner || !d->state.ready || d->state.quarantine || !audiomore_midi_ready(d))return -ENODEV;
 kmutex_lock(&d->register_lock);
 int e=d->midi_owner ? -EBUSY : 0;
 if(!e && d->kind==AUDIO_SB16)e=audiomore_awe_midi_open(d,owner);
 else if(!e) {
  audiomore.midi_output=(struct snd_rawmidi_substream){.rmidi=audiomore.rawmidi};
  e=audiomore.rawmidi->ops[0]->open(&audiomore.midi_output);
  if(!e)d->midi_owner=owner;
 }
 kmutex_unlock(&d->register_lock);return e;
}
int audiomore_midi_write(struct audio_dma_device *d,const void *owner,u8 b)
{
 kmutex_lock(&d->register_lock);
 int e=d->midi_owner!=owner || !d->state.ready || d->state.quarantine || !audiomore_midi_ready(d) ? -ENODEV : 0;
 if(!e && d->kind==AUDIO_SB16)e=audiomore_awe_midi_write(d,owner,b);
 else if(!e) {
  struct snd_rawmidi_substream *s=&audiomore.midi_output;
  audiomore_timers();
  if(s->count==sizeof(s->buffer))e=-EAGAIN;
  else {s->buffer[(s->head+s->count++)%sizeof(s->buffer)]=b;audiomore.rawmidi->ops[0]->trigger(s,1);}
 }
 kmutex_unlock(&d->register_lock);return e ? e : audiomore.error;
}
bool audiomore_awe_midi_pending(struct audio_dma_device *);
bool audiomore_midi_pending(struct audio_dma_device *d,const void *owner)
{
 if(audiomore.owner!=d || d->midi_owner!=owner)return false;
 audiomore_timers();return d->kind==AUDIO_SB16 ? audiomore_awe_midi_pending(d) : audiomore.midi_output.count!=0;
}
void audiomore_midi_close(struct audio_dma_device *d,const void *owner)
{
 if(audiomore.owner!=d || d->midi_owner!=owner)return;
 kmutex_lock(&d->register_lock);
 if(d->kind==AUDIO_SB16)audiomore_awe_midi_close(d,owner);
 else if(audiomore.rawmidi) {
  struct snd_rawmidi_substream *s=&audiomore.midi_output;
  audiomore.rawmidi->ops[0]->trigger(s,0);s->head=s->count=0;
  if(!d->state.quarantine) {
   /* Match native physical MIDI ownership: cancel an unsent suffix, then
    * release external sustain/notes before resetting the UART. */
   for(unsigned channel=0;channel<16;channel++)for(unsigned i=0;i<3;i++) {
    s->buffer[s->count++]=0xb0|channel;s->buffer[s->count++]=i==0 ? 64 : i==1 ? 120 : 123;s->buffer[s->count++]=0;
   }
   for(unsigned attempt=0;attempt<100 && s->count;attempt++) {
    audiomore.rawmidi->ops[0]->trigger(s,1);
    if(s->count)d->io.sleep(d->io.cookie,1);
   }
   audiomore.rawmidi->ops[0]->trigger(s,0);s->count=0;
   (void)audiomore.rawmidi->ops[0]->close(s);
  }
  s->count=0;d->midi_owner=0;
 }
 kmutex_unlock(&d->register_lock);
}
