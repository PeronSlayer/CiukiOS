/* SPDX-License-Identifier: GPL-2.0-only
 * Private backend forwarding API: intentionally contains no Linux names. */
#ifndef CIUKI_AUDIOTRIDENT_API_H
#define CIUKI_AUDIOTRIDENT_API_H
#include <ciuki/audio_backend.h>
bool at_ids_trident(const struct pci_func *);
bool at_ids_ens1370(const struct pci_func *);
bool at_ids_ens1371(const struct pci_func *);
int at_prepare(struct audio_dma_device *);
int at_start(struct audio_dma_device *,bool);
int at_halt(struct audio_dma_device *);
int at_cursor(struct audio_dma_device *,unsigned *);
int at_mute(struct audio_dma_device *,bool);
bool at_ack(struct audio_dma_device *);
void at_inhibit(struct audio_dma_device *);
int at_codec_read(struct audio_dma_device *,uint16_t,uint16_t *);
int at_codec_write(struct audio_dma_device *,uint16_t,uint16_t);
int at_ak_write(struct audio_dma_device *,unsigned,unsigned);
int at_midi_open(struct audio_dma_device *,const void *);
bool at_midi_input_ready(struct audio_dma_device *);
int at_midi_input_open(struct audio_dma_device *,const void *);
int at_midi_input_read(struct audio_dma_device *,const void *,uint8_t *,unsigned);
void at_midi_input_close(struct audio_dma_device *,const void *);
int at_midi_write(struct audio_dma_device *,const void *,uint8_t);
void at_midi_close(struct audio_dma_device *,const void *);
#define AT_NATIVE_OPS {at_prepare,at_start,at_halt,at_cursor,at_mute,at_ack,at_inhibit}
#endif
