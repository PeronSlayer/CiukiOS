/* Private F4 EMU voice/ADC interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_EMU10K1_H
#define CIUKI_EMU10K1_H
#include <ciuki/audio_backend.h>
struct vfs;
void emu10k1_firmware_bind(struct vfs *);
extern const struct audio_dma_ops emu10k1_ops;
bool emu10k1_match(const struct pci_func *, enum audio_backend_kind *);
bool emu10k1_kind(enum audio_backend_kind);
unsigned emu10k1_io_bytes(const struct pci_func *);
unsigned emu10k1_prefetch_frames(struct audio_dma_device *);
int emu10k1_publish(struct audio_dma_device *, unsigned, const struct audio_frame *);
int emu10k1_master(struct audio_dma_device *, const struct ciuki_mixer_master *);
int emu10k1_power_suspend(struct audio_dma_device *);
uint32_t emu10k1_dma_mask(enum audio_backend_kind);
int emu10k1_codec_write(struct audio_dma_device *, uint16_t, uint16_t);
int emu10k1_restore(struct audio_dma_device *);
/* Legacy diagnostic API, separate from the public copied capture adapter.
 * Kernel buffers only. Halting the transport also halts capture. */
int emu10k1_capture_start(struct audio_dma_device *, unsigned rate);
int emu10k1_capture_read(struct audio_dma_device *, struct audio_frame *, unsigned frames);
int emu10k1_capture_stop(struct audio_dma_device *);
#endif
