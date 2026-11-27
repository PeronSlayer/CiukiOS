/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AUDIOTRIDENT_INTERNAL_H
#define CIUKI_AUDIOTRIDENT_INTERNAL_H
#include "compat/at_linux.h"
#include <sound/ak4531_codec.h>
#define AT_CONTEXTS 4u
#define AT_ALLOCATIONS 128u
struct at_context {
    struct audio_dma_device *owner;
    struct task *service_task;
    struct pci_dev pci;
    struct snd_card card;
    struct { void *ptr; u32 phys,pages; bool dma; int claim; gen_t generation; struct mm_pin pin; } allocations[AT_ALLOCATIONS];
    struct snd_pcm *pcm[4];
    struct snd_ac97 *codec;
    struct snd_ak4531 *ak;
    struct snd_pcm_substream *stream[2];
    struct snd_pcm_control appl[2];
    unsigned opened,prepared;
    u32 config[2];
    int error;
    bool creating,config_saved,dma_idle;
    irqreturn_t (*interrupt)(int,void *);
    void *irq_cookie;
    struct snd_rawmidi_substream midi_storage,*midi;
    const struct snd_rawmidi_ops *midi_ops;
    struct snd_rawmidi_substream midi_input;
    const struct snd_rawmidi_ops *midi_input_ops;
    unsigned midi_rx_budget;
    bool midi_rx_poll;
    int (*position)(struct at_context *,unsigned,unsigned *);
    int (*idle)(struct at_context *,unsigned);
    int (*quiesce)(struct at_context *);
};
extern struct at_context *at_contexts;
struct at_context *at_active_context(void);
void at_set_active(struct at_context *);
#define at_active at_active_context()
struct at_context *at_context(struct audio_dma_device *);
int at_create_trident(struct at_context *);
int at_create_ens1370(struct at_context *);
int at_create_ens1371(struct at_context *);
bool at_ids_trident(const struct pci_func *);
bool at_ids_ens1370(const struct pci_func *);
bool at_ids_ens1371(const struct pci_func *);
extern const struct audio_dma_ops at_ops;
int at_codec_read(struct audio_dma_device *,u16,u16 *);
int at_codec_write(struct audio_dma_device *,u16,u16);
int at_ak_write(struct audio_dma_device *,unsigned,unsigned);
int at_midi_open(struct audio_dma_device *,const void *);
int at_midi_write(struct audio_dma_device *,const void *,u8);
void at_midi_close(struct audio_dma_device *,const void *);
#endif
