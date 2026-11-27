/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AUDIOMORE_INTERNAL_H
#define CIUKI_AUDIOMORE_INTERNAL_H
#include "compat/am_linux.h"
#define AUDIOMORE_ALLOCATIONS 512u
struct audiomore_context {
 struct audio_dma_device *owner;
 struct pci_dev pci,bridge;
 struct pci_func bridge_function;
 u8 bridge_saved;
 bool bridge_valid,bridge_changed;
 struct snd_card card;
 struct { void *ptr; unsigned phys,pages; size_t bytes; } allocation[AUDIOMORE_ALLOCATIONS];
 struct { unsigned base,size; int claim; gen_t generation; } ports[5];
 struct { void *ptr; unsigned phys,size,offset; } mapping[5];
 void *iomap[5];
 struct timer_list *timers[8];
 struct snd_device devices[16];
 unsigned ndevices;
 struct snd_rawmidi *rawmidi;
 struct snd_rawmidi_substream midi_output;
 struct snd_rawmidi_substream midi_input;
 unsigned gameport_base;
 struct gameport *gameport;
 struct snd_pcm *pcm;
 struct snd_pcm *pcms[5];
 struct snd_kcontrol *controls[128];
 unsigned ncontrols,opened,prepared,poll_budget;
 bool suspended;
 u32 configs[3];
 u8 mixer[256];
 bool config_valid;
 const struct audiomore_engine *engine;
 struct snd_ac97 *codec;
 int error;
 bool initializing,live;
 const void *input;
 size_t input_bytes;
 irqreturn_t (*interrupt)(int,void *);
 void *irq_cookie;
};

struct audiomore_engine {
 int (*create)(struct audiomore_context *);
 int (*idle)(struct audiomore_context *,unsigned);
 int (*position)(struct audiomore_context *,unsigned,unsigned *);
 int (*quiesce)(struct audiomore_context *);
 int (*suspend)(struct audiomore_context *);
 int (*resume)(struct audiomore_context *);
 int (*codec_read)(struct audio_dma_device *,u16,u16 *);
 int (*codec_write)(struct audio_dma_device *,u16,u16);
 bool (*ack)(struct audiomore_context *);
};
extern struct audiomore_context audiomore;
extern const struct audiomore_engine audiomore_solo1,audiomore_au8820,audiomore_au8830,audiomore_au8810;

#endif
