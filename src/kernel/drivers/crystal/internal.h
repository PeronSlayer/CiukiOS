/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CRYSTAL_INTERNAL_H
#define CIUKI_CRYSTAL_INTERNAL_H
#include "compat/crystal_linux.h"
#define CRYSTAL_ALLOCATIONS 192u
struct crystal_context {
    struct audio_dma_device *owner;
    struct pci_dev pci,bridge;
    struct snd_card card;
    struct { void *ptr; uint32_t phys,pages; } allocation[CRYSTAL_ALLOCATIONS];
    struct { void *ptr; uint32_t phys,size,offset; } mapping[5];
    void *iomap[2];
    struct snd_pcm *pcm;
    struct snd_ac97 *codec;
    struct snd_pcm_control appl[2];
    struct snd_dma_buffer dma[2];
    uint64_t observed[2];
    unsigned opened,prepared,allocating_stream;
    int error;
    u16 clkrun_port,clkrun_saved;
    bool live,initializing;
    irqreturn_t (*interrupt)(int,void *);
    void *irq_cookie;
};
extern struct crystal_context crystal;
int crystal4281_create(struct crystal_context *);
int crystal46xx_create(struct crystal_context *);
int crystal4281_quiesce(struct crystal_context *);
int crystal46xx_quiesce(struct crystal_context *);
int crystal46xx_transfer_position(struct crystal_context *,unsigned,unsigned,unsigned *);
int crystal46xx_position(struct crystal_context *,unsigned,unsigned *);
int crystal46xx_disable(struct crystal_context *,unsigned);
int crystal46xx_idle(struct crystal_context *,unsigned);
int crystal4281_idle(struct crystal_context *,unsigned);
void crystal4281_inhibit(struct crystal_context *,unsigned);
#endif
