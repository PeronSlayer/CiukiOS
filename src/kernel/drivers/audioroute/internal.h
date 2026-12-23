/* SPDX-License-Identifier: GPL-2.0-only
 * Private service boundary for the complete Linux v6.12 AC97 drivers.
 * The native caller supplies leases, not merely discovered BAR addresses.
 * A context must remain serialized and alive through its final IRQ callback. */
#ifndef CIUKI_AUDIOROUTE_INTERNAL_H
#define CIUKI_AUDIOROUTE_INTERNAL_H
#include "compat/route_linux.h"
#define AUDIOROUTE_ALLOCS 128u
#define AUDIOROUTE_PCMS 6u
#define AUDIOROUTE_CONTROLS 32u
struct audioroute_platform {
    void *cookie;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    int (*enable)(void *); /* read-only D0/identity proof and function lease */
    int (*regions)(void *); /* all supplied BAR windows already claimed */
    int (*master)(void *); /* only after descriptor/payload pins exist */
    struct pci_dev *(*find_pci)(void *,unsigned,unsigned,struct pci_dev *); /* borrowed, claimed companion */
    u32 (*config_read)(void *,struct pci_dev *,unsigned,unsigned);
    int (*config_write)(void *,struct pci_dev *,unsigned,u32,unsigned);
    int (*dma_alloc)(void *,int,size_t,struct snd_dma_buffer *);
    int (*dma_free)(void *,struct snd_dma_buffer *); /* stopped DMA only */
    int (*quiesce)(void *); /* all engines stopped, stable cursors, IRQ drained */
    int (*restore)(void *); /* saved config/codec, with readback */
    int (*codec_save)(void *,struct snd_ac97 *,u16); /* first write journal, optional for external owners */
    int (*tune)(void *,struct snd_ac97 *,int); /* explicit unsupported error */
};
struct audioroute_context {
    struct audioroute_platform platform;
    struct ac97_io io;
    struct pci_dev pci;
    struct snd_card card;
    struct {
        uintptr_t address;
        unsigned bytes;
        bool memory;
    } bar[6];
    void *allocation[AUDIOROUTE_ALLOCS];
    struct snd_pcm *pcm[AUDIOROUTE_PCMS];
    struct snd_kcontrol *control[AUDIOROUTE_CONTROLS];
    struct { struct snd_dma_buffer buffer; struct snd_dma_buffer *handle; } dma[AUDIOROUTE_ALLOCS];
    unsigned controls,dmas,power,failures;
    uint64_t notifications,periods;
    int error;
    const char *failure;
    bool enabled,regions_owned,irq_owned,touched,registered,quarantine;
    irqreturn_t (*interrupt)(int,void *);
    void *irq_cookie;
};
extern struct audioroute_context *audioroute_active;
void audioroute_intel_defaults(void);
void audioroute_via_defaults(void);
const struct pci_driver *audioroute_driver_intel8x0_driver(void);
const struct pci_driver *audioroute_driver_via82xx_driver(void);
/* Caller binds exactly one serialized context. Failed close retains it. */
int audioroute_bind(struct audioroute_context *);
int audioroute_close(struct audioroute_context *);
int audioroute_probe(struct audioroute_context *,bool via);
struct snd_ac97 *audioroute_intel_codec(struct audioroute_context *);
struct snd_ac97 *audioroute_via_codec(struct audioroute_context *);
int audioroute_intel_position(struct audioroute_context *,unsigned,unsigned *);
int audioroute_via_position(struct audioroute_context *,unsigned,unsigned *);
int audioroute_intel_halt(struct audioroute_context *,unsigned); /* CR=0, no PM latch */
int audioroute_intel_stopped(struct audioroute_context *,unsigned);
int audioroute_via_stopped(struct audioroute_context *,unsigned);
int audioroute_intel_quiesce(struct audioroute_context *);
int audioroute_via_quiesce(struct audioroute_context *);
/* fx-vmac97: Linux snd_intel8x0_chip_init's CR=0/RR channel sequence, run by
 * the native owner with BME off before the probe, then the halted proof.
 * The report keeps the pre-reset DCH-clear mask and the failing engine. */
struct audioroute_reset {
    unsigned channels,unhalted,port;
    u32 cr,sr;
};
int audioroute_intel_reset(struct audioroute_context *,struct audioroute_reset *);
void audioroute_intel_inhibit(struct audioroute_context *);
void audioroute_via_inhibit(struct audioroute_context *);
extern const struct audio_dma_ops audioroute_native_ops;
int audioroute_native_release(struct audio_dma_device *);
#endif
