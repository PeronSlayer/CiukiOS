/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_EMU_INTERNAL_H
#define CIUKI_EMU_INTERNAL_H
#include "compat/emu_linux.h"
#ifndef CIUKI_EMU10K1X_UNIT
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include <sound/emu10k1.h>
#pragma clang diagnostic pop
#else
struct snd_emu10k1;
struct snd_emu_chip_details;
#endif
struct emu_linux_allocation {
    struct emu_linux_allocation *next;
    void *ptr;
    uint32_t phys,pages;
    int claim;
    gen_t claim_generation;
    struct mm_pin pin;
    bool dma;
};
struct emu_linux_context {
    struct audio_dma_device *owner;
    struct pci_dev pci;
    struct snd_card card;
    struct snd_emu10k1 *chip;
    struct emu_linux_allocation *allocations;
    struct work_struct *queued_work;
    struct snd_pcm *pcms[8];
    struct snd_pcm *play_pcm;
    struct snd_ac97 *codec;
    struct snd_dma_buffer p16v_pcm;
    struct snd_info_entry *proc_entries;
    struct snd_seq_device *synth_device;
    irqreturn_t (*interrupt)(int,void *);
    void *irq_cookie;
    unsigned opened,prepared,running,periods[2],allocation_count;
    uint32_t saved_hcfg,saved_iocfg,saved_hcfg2;
    unsigned irq_reads;
    uint64_t work_yield_at;
    u32 ptr_shadow,*dsp_expected;
    unsigned dsp_writes;
    bool dsp_loading,suppress_irq;
    uint16_t capture_select,capture_gain;
    bool in_irq;
    int error;
    bool initialized,asleep,quiesced,is_x,defer_free;
};
extern struct emu_linux_context emu_linux_contexts[3];
extern struct emu_linux_context *emu_linux_active;
struct emu_linux_context *emu_linux_context(struct audio_dma_device *);
void emu_linux_scope_enter(struct emu_linux_context *);
void emu_linux_scope_leave(void);
/* fx-irqchain round 2: the context's work latch quiet (not raised, not
 * running) on a true return; call without the platform mutex (port.c). */
bool emu_linux_work_shutdown(struct emu_linux_context *);
int emu_linux_create(struct emu_linux_context *);
int emu_linux_codec_prepare(struct emu_linux_context *);
const struct snd_emu_chip_details *emu_linux_capability(const struct pci_func *);
const struct snd_emu_chip_details *emu_linux_capabilities(size_t *);
int emu_linux_pm(struct emu_linux_context *,bool);
int emu_linux_stop_proof(struct emu_linux_context *);
int emu_linux_synth_create(struct emu_linux_context *);
void emu_linux_synth_remove(struct emu_linux_context *);
void emu_linux_synth_suspend(struct emu_linux_context *);
int emu_linux_x_create(struct emu_linux_context *);
int emu_linux_x_stop(struct emu_linux_context *,bool);
int emu_linux_x_idle(struct emu_linux_context *,unsigned);
int emu_linux_x_position(struct emu_linux_context *,unsigned,u32 *);
#endif
