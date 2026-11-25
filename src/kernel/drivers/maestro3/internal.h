/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_MAESTRO3_INTERNAL_H
#define CIUKI_MAESTRO3_INTERNAL_H
#include "compat/m3_linux.h"
#define MAESTRO3_ALLOCATIONS 16u
#define MAESTRO3_PORTS 256u
/* PCI configuration words the upstream chip init rewrites: legacy decode
 * (40h, word), ALLEGRO_CONFIG (50h) and USER_CONFIG (58h). Firmware values
 * are saved before upstream runs and restored with readback on release. */
#define MAESTRO3_CONFIGS 3u
struct maestro3_context {
    struct audio_dma_device *owner;
    struct pci_dev pci;
    struct snd_card card;
    struct { void *ptr; uint32_t phys,pages; } allocation[MAESTRO3_ALLOCATIONS];
    struct snd_pcm *pcm;
    struct snd_ac97 *codec;
    struct snd_pcm_control appl[2];
    u32 config_saved[MAESTRO3_CONFIGS];
    unsigned opened,prepared;
    int error;
    bool live,initializing,config_valid;
    irqreturn_t (*interrupt)(int,void *);
    void *irq_cookie;
};
extern struct maestro3_context maestro3;
extern const unsigned maestro3_config_offsets[MAESTRO3_CONFIGS];
/* Accessors compiled in the same translation unit as the upstream file. */
int maestro3_create(struct maestro3_context *);
int maestro3_hw_position(struct maestro3_context *,unsigned stream,unsigned *bytes);
int maestro3_stream_idle(struct maestro3_context *,unsigned stream);
int maestro3_quiesce(struct maestro3_context *);
bool maestro3_allegro(struct maestro3_context *);
#endif
